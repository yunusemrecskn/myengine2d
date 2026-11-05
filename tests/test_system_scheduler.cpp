#include "TestHarness.h"
#include "Core/JobSystem.h"
#include "Scene/Scene.h"
#include "Systems/SpriteAnimationSystem.h"
#include "Systems/ParticleSystem.h"
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <thread>

namespace {
void schedulerChecks() {
    Scene scene("scheduler"); SystemPipeline p;
    const auto owner=std::this_thread::get_id();
    std::atomic<int> running{0},peak{0},finished{0};
    bool ownerPhases=true; std::vector<int> commits;
    auto prepare=[&](int id) {
        return [&,id](Scene&,float) {
            ownerPhases &= std::this_thread::get_id()==owner;
            SystemPipeline::Work w; w.items=2;w.minGrain=1;
            w.execute=[&](std::size_t begin,std::size_t end) {
                const int active=++running;int old=peak.load();
                while(old<active && !peak.compare_exchange_weak(old,active)) {}
                // Bounded overlap probe: a serial execution can never deadlock.
                const auto until=std::chrono::steady_clock::now()+std::chrono::milliseconds(20);
                while(peak<2 && std::chrono::steady_clock::now()<until) std::this_thread::yield();
                finished+=static_cast<int>(end-begin); --running;
            };
            w.complete=[&,id] {
                ownerPhases &= std::this_thread::get_id()==owner;
                CHECK(finished==4,"all independent work joins before any commit");
                commits.push_back(id);
            };return w;
        };
    };
    p.addPrepared("a",{{},{"a"}},prepare(1));
    p.addPrepared("b",{{},{"b"}},prepare(2));
    std::vector<std::string> trace;p.run(scene,0,&trace);
    CHECK(ownerPhases && commits==std::vector<int>({1,2}),"owner phases and deterministic commit order");
    CHECK(trace==std::vector<std::string>({"a","b"}),"trace stays in logical registration order");
    CHECK(JobSystem::get().workerCount()==1 || peak>=2,"independent work actually overlaps");
    CHECK(p.lastParallelJobs()==(JobSystem::get().workerCount()>1?2u:0u),"parallel submission diagnostics");

    for(int conflict=0;conflict<3;++conflict) {
        SystemPipeline q;int value=0;
        q.addPrepared("write", conflict==2 ? SystemPipeline::Access{{"x"},{}} : SystemPipeline::Access{{},{"x"}},
            [&](Scene&,float){ SystemPipeline::Work w;w.items=4;w.minGrain=1;
                w.execute=[](std::size_t,std::size_t){};w.complete=[&]{value=1;};return w;});
        q.addPrepared("dependent",conflict==0 ? SystemPipeline::Access{{"x"},{}} : SystemPipeline::Access{{},{"x"}},
            [&](Scene&,float){CHECK(value==1,"RAW, WAW and WAR conflicts enforce a full phase barrier");return SystemPipeline::Work{};});
        q.run(scene,0,nullptr);
    }
    SystemPipeline errors;std::atomic<int> joined{0};bool caught=false;
    errors.addPrepared("throws",{{},{"x"}},[](Scene&,float){SystemPipeline::Work w;w.items=4;w.minGrain=1;
        w.execute=[](std::size_t,std::size_t){throw std::runtime_error("worker");};return w;});
    errors.addPrepared("sibling",{{},{"y"}},[&](Scene&,float){SystemPipeline::Work w;w.items=4;w.minGrain=1;
        w.execute=[&](std::size_t a,std::size_t b){joined+=static_cast<int>(b-a);};return w;});
    try { errors.run(scene,0,nullptr); } catch(const std::runtime_error&) {caught=true;}
    CHECK(caught && joined==4,"worker errors propagate only after sibling jobs join");
    errors.clear();errors.add("usable",[](Scene&,float){});errors.run(scene,0,nullptr);
    bool rejected=false;SystemPipeline mutation;
    mutation.addPrepared("bad",{},[&](Scene&,float){mutation.clear();return SystemPipeline::Work{};});
    try {mutation.run(scene,0,nullptr);} catch(const std::logic_error&) {rejected=true;}
    CHECK(rejected,"prepared phases reject pipeline mutations");
}
void build(Scene& scene,int sprites,int emitters,int particles) {
    for(int i=0;i<sprites;++i) {
        auto e=scene.createEntity("sprite"); e.addComponent<SpriteComponent>();
        auto& a=e.addComponent<SpriteAnimationComponent>();a.columns=4;a.rows=4;a.frameCount=16;a.fps=12;
        if(i%7==0) scene.getRegistry().emplace<FrozenTag>(e.getHandle());
        if(i%11==0) scene.getRegistry().emplace<DisabledTag>(e.getHandle());
    }
    for(int i=0;i<emitters;++i) {
        auto e=scene.createEntity("emitter");auto& em=e.addComponent<ParticleEmitterComponent>();
        em.emitting=false;em.gravity=-10;em.autoDestroy=i==0;em.hasEmitted=true;
        em.pool.resize(particles);
        for(int j=0;j<particles;++j) {auto& p=em.pool[j];p.life=(j%3==0 || i==0)?0.001f:100.f;p.maxLife=100;p.pos={float(j),float(i)};p.vel={2,3};}
    }
    auto& p=scene.systems();p.clear();
    p.addPrepared("sprites",{{},{"sprite"}},&SpriteAnimationSystem::prepare);
    p.addPrepared("particles",{{},{"particles"}},[](Scene& s,float dt){return ParticleSystem::prepare(s,dt);});
}
void parityChecks() {
    Scene a("serial"),b("parallel");build(a,2048,8,2048);build(b,2048,8,2048);
    a.systems().setParallelEnabled(false);
    for(int i=0;i<12;++i) {a.systems().run(a,1.f/60,nullptr);b.systems().run(b,1.f/60,nullptr);}
    bool equal=true;auto& ar=a.getRegistry();auto& br=b.getRegistry();
    ar.view<SpriteAnimationComponent,SpriteComponent>().each([&](entt::entity e,auto& anim,auto& sprite){
        const auto& other=br.get<SpriteAnimationComponent>(e);const auto& os=br.get<SpriteComponent>(e);
        equal &= anim.currentFrame==other.currentFrame && anim.timer==other.timer && sprite.uvOffset==os.uvOffset;
    });
    ar.view<ParticleEmitterComponent>().each([&](entt::entity e,auto& em){
        const auto& other=br.get<ParticleEmitterComponent>(e);equal &= em.pool.size()==other.pool.size();
        for(std::size_t j=0;j<em.pool.size() && j<other.pool.size();++j)
            equal &= em.pool[j].pos==other.pool[j].pos && em.pool[j].vel==other.pool[j].vel && em.pool[j].life==other.pool[j].life;
    });
    CHECK(equal,"serial and parallel animation/particle results match exactly");
    CHECK(ar.view<ParticleEmitterComponent>().size()==7 && br.view<ParticleEmitterComponent>().size()==7,"autoDestroy commits after all worker access ends");
    CHECK(JobSystem::get().workerCount()==1 || b.systems().lastParallelJobs()==2,"both built-in systems use scheduler");
}
void benchmark() {
    Scene scene("benchmark");build(scene,40000,32,8192);
    auto& reg=scene.getRegistry();reg.clear<DisabledTag>();reg.clear<FrozenTag>();
    reg.view<ParticleEmitterComponent>().each([](auto& em) {
        em.autoDestroy=false;
        for(auto& particle:em.pool) particle.life=100.f;
    });
    for(int i=0;i<10;++i) scene.systems().run(scene,0,nullptr);
    double serial=0,parallel=0;
    for(int round=0;round<6;++round) for(int mode=0;mode<2;++mode) {
        bool enabled=(mode+round)%2;scene.systems().setParallelEnabled(enabled);
        const auto start=std::chrono::steady_clock::now();
        for(int i=0;i<600;++i) scene.systems().run(scene,0,nullptr);
        const double ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count()/600;
        (enabled?parallel:serial)+=ms;
    }
    std::printf("BENCH workers=%u serial_ms=%.3f parallel_ms=%.3f speedup=%.2fx (CPU systems only)\n",JobSystem::get().workerCount(),serial/6,parallel/6,serial/parallel);
}
}
int main(int argc,char**) {
    const TestHarness::Init harness("System scheduler");schedulerChecks();parityChecks();if(argc>1) benchmark();
    return TestHarness::finish("System scheduler");
}

#include "TestHarness.h"
#include "Core/SessionScope.h"
#include "Runtime/DefaultSystems.h"
#include "Runtime/SceneManager.h"
#include "Scene/Scene.h"
#include "Gameplay/ScriptRegistry.h"
#include "Gameplay/ScriptSystem.h"
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
struct Counts {int created=0,ready=0,updated=0,late=0,fixed=0,destroyed=0;};
Counts replacementCounts;
struct Replacement final : NativeScriptComponent::ScriptBase {
    void onCreate() override {++replacementCounts.created;}
    void onReady() override {++replacementCounts.ready;}
    void onUpdate(float) override {++replacementCounts.updated;}
};
struct CallbackScript final : NativeScriptComponent::ScriptBase {
    Counts& counts;
    std::function<void()> create,ready,enable,late,fixed,destroy,apply;
    explicit CallbackScript(Counts& value):counts(value) {}
    void onCreate() override {++counts.created;if(create) create();}
    void onReady() override {++counts.ready;if(ready) ready();}
    void onEnable() override {if(enable) enable();}
    void onUpdate(float) override {++counts.updated;}
    void onLateUpdate(float) override {++counts.late;if(late) late();}
    void onFixedUpdate(float) override {++counts.fixed;if(fixed) fixed();}
    void onDestroy() override {++counts.destroyed;if(destroy) destroy();}
    void properties(ScriptProperties&) override {if(apply) apply();}
};
CallbackScript* attach(Scene& scene,entt::entity entity,Counts& counts) {
    auto* instance=new CallbackScript(counts);
    auto& ns=scene.getRegistry().emplace<NativeScriptComponent>(entity);
    ns.scriptName="audit.callback";
    ns.instantiate=[instance]{return instance;};
    ns.destroy=[](auto* value){delete value;};
    return instance;
}
void pipelineChecks() {
    Scene scene("pipeline mutations");SystemPipeline pipeline;std::vector<std::string> ran;
    pipeline.add("self",[&](Scene&,float){ran.push_back("self");pipeline.remove("self");});
    pipeline.add("next",[&](Scene&,float){ran.push_back("next");});
    pipeline.run(scene,0,nullptr);
    CHECK((ran==std::vector<std::string>{"self","next"}),"self-removal does not skip the next system");
    pipeline.clear();ran.clear();bool inserted=false;
    pipeline.add("current",[&](Scene&,float){
        ran.push_back("current");
        if(!inserted) {inserted=true;pipeline.insertBefore("current","new",[&](Scene&,float){ran.push_back("new");});}
    });
    pipeline.add("last",[&](Scene&,float){ran.push_back("last");});
    pipeline.run(scene,0,nullptr);
    CHECK((ran==std::vector<std::string>{"current","last"}),"insertion before the running system neither repeats it nor runs the new stage early");
    ran.clear();pipeline.run(scene,0,nullptr);
    CHECK((ran==std::vector<std::string>{"new","current","last"}),"new systems enter at their configured position on the next frame");
    pipeline.clear();ran.clear();
    pipeline.add("first",[&](Scene&,float){ran.push_back("first");});
    pipeline.add("remove-first",[&](Scene&,float){ran.push_back("remove-first");pipeline.remove("first");});
    pipeline.add("last",[&](Scene&,float){ran.push_back("last");});
    pipeline.run(scene,0,nullptr);
    CHECK((ran==std::vector<std::string>{"first","remove-first","last"}),"removing a previous stage does not skip a later one");
    pipeline.clear();ran.clear();
    pipeline.add("reset",[&](Scene&,float){
        ran.push_back("reset");pipeline.clear();pipeline.add("later",[&](Scene&,float){ran.push_back("later");});
    });
    pipeline.add("removed",[&](Scene&,float){ran.push_back("removed");});
    pipeline.run(scene,0,nullptr);
    CHECK((ran==std::vector<std::string>{"reset"}),"clearing and rebuilding the pipeline cannot run replacement stages in the old frame");
}
void scriptChecks() {
    ScriptRegistry::registerScript<Replacement>("audit.replacement",false);
    for(bool onEnable:{false,true}) {
        Counts counts;Scene scene("script replacement");replacementCounts={};
        const auto e=scene.createEntity().getHandle();auto* script=attach(scene,e,counts);
        const auto rebind=[&]{CHECK(ScriptRegistry::bindTo(scene.getRegistry(),e,"audit.replacement"),"callback rebind succeeds");};
        if(onEnable) {script->enable=rebind;scene.getRegistry().get<NativeScriptComponent>(e).runtimeEnabled=false;}
        else script->ready=rebind;
        ScriptSystem::update(scene,1.f/60);
        CHECK(counts.destroyed==1 && counts.updated==0,"replaced callback instance cannot run onUpdate after onDestroy");
        ScriptSystem::update(scene,1.f/60);
        CHECK(replacementCounts.created==1 && replacementCounts.ready==1 && replacementCounts.updated==1,"replacement script gets its own complete startup lifecycle");
    }
    {
        Counts counts;Scene scene("disable on create");const auto e=scene.createEntity().getHandle();
        auto* script=attach(scene,e,counts);script->create=[&]{scene.setEnabled(e,false);};
        ScriptSystem::update(scene,1.f/60);
        CHECK(counts.created==1 && counts.ready==0 && counts.updated==0,"onCreate disabling its entity prevents onReady and onUpdate");
    }
    {
        Counts counts;Scene scene("remove on enable");const auto e=scene.createEntity().getHandle();
        auto* script=attach(scene,e,counts);script->enable=[&]{scene.getRegistry().remove<NativeScriptComponent>(e);};
        scene.getRegistry().get<NativeScriptComponent>(e).runtimeEnabled=false;
        ScriptSystem::update(scene,0);
        CHECK(counts.destroyed==1 && counts.ready==0 && counts.updated==0,"onEnable may remove its own component without accessing a retired binding");
    }
    {
        Counts counts;Scene scene("replacement survives startup failure");replacementCounts={};
        const auto e=scene.createEntity().getHandle();auto* script=attach(scene,e,counts);
        script->create=[&]{ScriptRegistry::bindTo(scene.getRegistry(),e,"audit.replacement");throw std::runtime_error("retired startup");};
        ScriptSystem::update(scene,0);ScriptSystem::update(scene,0);
        CHECK(counts.destroyed==1 && replacementCounts.created==1 && replacementCounts.ready==1,
              "a retired script's startup exception cannot poison its replacement");
    }
    {
        Counts counts;Scene scene("properties may remove script");const auto e=scene.createEntity().getHandle();
        auto* script=attach(scene,e,counts);script->apply=[&]{scene.getRegistry().remove<NativeScriptComponent>(e);};
        scene.getRegistry().get<NativeScriptComponent>(e).propertyValues["fixture"].number.x=1;
        ScriptSystem::update(scene,0);
        CHECK(counts.destroyed==1 && counts.created==0 && counts.updated==0,"property application pins the instance and rechecks its binding before onCreate");
    }
    for(bool fixed:{false,true}) {
        Counts a,b;Scene scene("cross-script state changes");
        const auto ea=scene.createEntity().getHandle(),eb=scene.createEntity().getHandle();
        auto* sa=attach(scene,ea,a);auto* sb=attach(scene,eb,b);
        ScriptSystem::update(scene,0);
        auto view=scene.getRegistry().view<NativeScriptComponent>();const auto first=*view.begin();
        auto* leader=first==ea?sa:sb;const auto follower=first==ea?eb:ea;auto& followerCounts=first==ea?b:a;
        auto disable=[&]{scene.setEnabled(follower,false);};
        if(fixed) {leader->fixed=disable;ScriptSystem::fixedUpdate(scene,1.f/60);}
        else {leader->late=disable;ScriptSystem::lateUpdate(scene,1.f/60);}
        CHECK(fixed?followerCounts.fixed==0:followerCounts.late==0,"later callbacks recheck entity state changed by an earlier script");
    }
}
void sceneFactoryChecks() {
    auto session=SceneManager::beginSession();
    auto initial=std::make_shared<Scene>("initial");SceneManager::pushScene(initial);SceneManager::processPending();
    SceneManager::registerScene("audit.null",[]{return std::shared_ptr<Scene>{};});
    SceneManager::registerScene("audit.throw",[]()->std::shared_ptr<Scene>{throw std::runtime_error("fixture failure");});
    SceneManager::registerScene("audit.good",[]{return std::make_shared<Scene>("good");});
    for(const char* name:{"audit.null","audit.throw"}) {
        bool escaped=false;
        try {SceneManager::replace(name);SceneManager::processPending();} catch(...) {escaped=true;}
        CHECK(!escaped && SceneManager::getCurrent()==initial.get() && SceneManager::getStackSize()==1 && !initial->isCovered(),
              "failed scene construction preserves the current stack and does not escape the transition processor");
        SceneManager::clear();SceneManager::processPending();SceneManager::pushScene(initial);SceneManager::processPending();
    }
    SceneManager::clear();SceneManager::processPending();
    Counts counts;
    {
        auto scene=std::make_shared<Scene>("teardown transition");const auto e=scene->createEntity().getHandle();
        auto* script=attach(*scene,e,counts);script->destroy=[]{SceneManager::clear();};ScriptSystem::start(*scene,e);
        SceneManager::pushScene(std::move(scene));SceneManager::processPending();
    }
    SceneManager::replace("audit.good");SceneManager::processPending();SceneManager::processPending();
    CHECK(counts.destroyed==1 && SceneManager::getCurrent() && SceneManager::getCurrent()->getName()=="good",
          "onDestroy cannot queue a clear which erases the replacement scene on the next frame");
    SceneManager::registerScene("audit.self",[name=std::string(256,'s')] {
        SceneManager::registerScene("audit.self",[]{return std::make_shared<Scene>("next factory");});
        return std::make_shared<Scene>(name);
    });
    SceneManager::replace("audit.self");SceneManager::processPending();
    CHECK(SceneManager::getCurrent() && SceneManager::getCurrent()->getName()==std::string(256,'s'),
          "a factory can replace its own registration without destroying its running callable");
}
}
int main() {
    const TestHarness::Init harness("Runtime lifecycle and module boundaries");
    Runtime::useDefaultSystems();
    pipelineChecks();scriptChecks();sceneFactoryChecks();
    return TestHarness::finish("Runtime lifecycle");
}

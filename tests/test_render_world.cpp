#include "Renderer/V2/RenderWorld.h"
#include "TestHarness.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <iostream>
#include <random>
#include <thread>
#include <tuple>

using namespace RenderV2;
namespace {
ItemData quad(float x,float y,float size=4) {
    ItemData result;result.transform.center={x,y,0};result.transform.axes={size,0,0,size};
    result.appearance.color=0xff765432;return result;
}
FrameSnapshot::Query area(float x0,float y0,float x1,float y1) {return {{{x0,y0},{x1,y1}}};}
bool has(const FrameSnapshot::VisibleList& list,ItemId id) {return std::find(list.items.begin(),list.items.end(),id)!=list.items.end();}
}
int main(int argc,char** argv) {
    const TestHarness::Init harness("render world");
    {
        RenderWorld world,other;auto value=quad(0,0);const auto [id,error]=world.create(value);
        CHECK(error==WorldError::None && id && world.size()==1,"world publishes a typed stable item");
        const auto before=world.freeze(.25);const auto versions=before.pageVersions(0);const auto counters=world.counters();
        value.transform.center.x=100;CHECK(world.update(id,value,Dirty::Transform)==WorldError::None,"transform update succeeds");
        const auto after=world.freeze(.75);const auto changed=after.pageVersions(0);
        CHECK(before.get(id)->transform->center.x==0 && after.get(id)->transform->center.x==100,"old snapshot is immutable after world writes");
        CHECK(before.interpolationTime()==.25 && after.interpolationTime()==.75,"snapshot timing belongs to the snapshot");
        CHECK(versions.transform!=changed.transform && versions.visibility!=changed.visibility &&
              versions.appearance==changed.appearance && versions.material==changed.material && versions.order==changed.order,
              "motion versions only transform and bounds streams");
        CHECK(world.counters().copiedPages==counters.copiedPages+2 && world.counters().refitPages==counters.refitPages+1,
              "motion clones two pages and refits one spatial leaf");
        CHECK(has(before.visible(area(-5,-5,5,5)),id) && !has(after.visible(area(-5,-5,5,5)),id),"snapshot spatial index preserves its own bounds");
        CHECK(other.update(id,value)==WorldError::InvalidId && other.erase(id)==WorldError::InvalidId,"foreign world IDs rejected");
        CHECK(world.erase(id)==WorldError::None && !world.get(id),"erase invalidates world ID");
        const auto next=world.create(quad(1,1)).first;
        CHECK(next.slot==id.slot && next.generation!=id.generation && before.get(id) && !world.get(id),"slot reuse cannot revive stale snapshot IDs");
        CHECK(!world.freeze().get(id) && world.get(next),"new snapshot resolves only new generation");
        const auto current=world.freeze();const auto unchanged=world.counters();world.freeze();
        CHECK(world.counters().copiedPages==unchanged.copiedPages && world.counters().refitPages==unchanged.refitPages,"static snapshot does not copy stream pages or refit bounds");
        SceneDelta invalid;invalid.changes.push_back({next,Dirty::Transform,quad(555,0),false});invalid.changes.push_back({id,Dirty::All,{},true});
        CHECK(world.apply(invalid)==WorldError::InvalidId && world.get(next)->transform->center.x==1,"invalid delta is rejected before valid changes are applied");
        invalid.changes.back().id=next;
        CHECK(world.apply(invalid)==WorldError::DuplicateId && world.get(next)->transform->center.x==1,"conflicting delta ID rejected atomically");
        WorldError foreign=WorldError::None;std::atomic<bool> readerGood{true};
        std::thread reader([&]{
            foreign=world.erase(next);
            for(int i=0;i<1000;++i) if(current.get(next)->transform->center.x!=1 || current.visible(area(-5,-5,5,5)).items.size()!=1) readerGood=false;
        });
        for(int i=0;i<1000;++i) world.update(next,quad(float(i),0),Dirty::Transform);
        reader.join();CHECK(foreign==WorldError::WrongThread && readerGood,"world has one writer and snapshots support concurrent readers");
    }
    {
        FrameSnapshot kept;ItemId id;
        auto geometry=std::make_shared<Geometry>();std::weak_ptr<const Geometry> lifetime=geometry;
        {RenderWorld world;auto value=quad(0,0);value.geometry=geometry;id=world.create(value).first;kept=world.freeze();}
        geometry.reset();CHECK(!lifetime.expired() && kept.get(id),"snapshot outlives world and retains immutable content");
        kept={};CHECK(lifetime.expired(),"content is released after final snapshot reader");
    }
    {
        RenderWorld world;std::vector<ItemId> ids;
        const float values[]={-0.f,0.f,4.f,4.f,-std::numeric_limits<float>::infinity(),
            std::numeric_limits<float>::infinity(),std::numeric_limits<float>::quiet_NaN()};
        for(float y:values) {auto data=quad(0,0);data.order.ySort=true;data.order.y=y;ids.push_back(world.create(data).first);}
        const auto list=world.freeze().visible(area(-10,-10,10,10)).items;
        const std::vector<ItemId> expected{ids[5],ids[2],ids[3],ids[0],ids[1],ids[4],ids[6]};
        CHECK(list==expected,"Y sorting has defined infinity, equal, signed-zero and NaN ordering");
        world.erase(ids[2]);auto data=quad(0,0);data.order.ySort=true;data.order.y=4;
        const auto reused=world.create(data).first;const auto after=world.freeze().visible(area(-10,-10,10,10)).items;
        CHECK(after[1]==ids[3] && after[2]==reused,"recycled slots keep insertion tie-break order");
        auto hidden=quad(0,0);hidden.visibility.visible=false;const auto hiddenId=world.create(hidden).first;
        auto masked=quad(0,0);masked.visibility.mask=2;const auto maskedId=world.create(masked).first;
        auto unbounded=quad(10000,10000);unbounded.visibility.cullable=false;const auto unboundedId=world.create(unbounded).first;
        auto bad=quad(std::numeric_limits<float>::quiet_NaN(),0);const auto badId=world.create(bad).first;
        auto query=area(-1,-1,1,1);query.mask=1;const auto visible=world.freeze().visible(query);
        CHECK(!has(visible,hiddenId) && !has(visible,maskedId) && has(visible,unboundedId) && has(visible,badId) && visible.invalidBounds==1,
              "visibility masks, uncullable shaders and invalid bounds remain conservative");
    }
    {
        // Differential test: the independent reference scans current scalar
        // records. It does not use world bounds helpers or spatial traversal.
        RenderWorld world;std::mt19937 random(0x72fa9);std::vector<ItemId> ids;
        struct Reference {float x,y;bool alive=true;};std::vector<Reference> reference;
        for(int i=0;i<8192;++i) {
            const float x=float(random()%2000)-1000,y=float(random()%2000)-1000;
            ids.push_back(world.create(quad(x,y)).first);reference.push_back({x,y,true});
        }
        auto previous=world.freeze();
        for(int step=0;step<120;++step) {
            for(int j=0;j<50;++j) {
                const auto index=random()%ids.size();auto& ref=reference[index];
                if(!ref.alive) continue;
                if(random()%10==0) {world.erase(ids[index]);ref.alive=false;}
                else {ref.x=float(random()%2000)-1000;ref.y=float(random()%2000)-1000;world.update(ids[index],quad(ref.x,ref.y),Dirty::Transform);}
            }
            const float x=float(random()%1900)-1000,y=float(random()%1900)-1000;
            const auto current=world.freeze();const auto actual=current.visible(area(x,y,x+100,y+100));std::vector<ItemId> expected;
            for(std::size_t i=0;i<ids.size();++i) {const auto& r=reference[i];if(r.alive && r.x+2>=x && r.y+2>=y && r.x-2<=x+100 && r.y-2<=y+100) expected.push_back(ids[i]);}
            CHECK(actual.items==expected,"incremental spatial results match brute-force bounds and insertion order");
            CHECK(previous.revision()<current.revision(),"snapshot revisions advance across updates");previous=current;
        }
    }
    {
        RenderWorld world;std::mt19937 random(13911);
        struct Reference {ItemId id;Order order;std::uint64_t insertion;};std::vector<Reference> reference;
        for(std::uint32_t i=0;i<60000;++i) {
            auto value=quad(0,0);value.order.domain=i%2;value.order.layer=(i/2)%2;value.order.z=i%7==0;
            value.order.ySort=i%11!=0;const std::uint32_t bits=random();std::memcpy(&value.order.y,&bits,4);
            if(i%13==0) value.order.sequence=42;
            if(i%97==0) value.order.sequence=0;
            const auto id=world.create(value).first;auto expected=value.order;
            if(expected.sequence==UINT64_MAX) expected.sequence=i+1;
            if(i%17==0) world.erase(id);else reference.push_back({id,expected,i+1});
        }
        // Recycled low slots must still sort after older equal-sequence items.
        for(std::uint32_t i=0;i<2048;++i) {
            auto value=quad(0,0);value.order.ySort=true;value.order.y=0;value.order.sequence=42;
            reference.push_back({world.create(value).first,value.order,60001ull+i});
        }
        std::sort(reference.begin(),reference.end(),[](const auto& a,const auto& b) {
            const auto x=std::make_tuple(a.order.domain,a.order.layer,a.order.z,a.order.ySort);
            const auto y=std::make_tuple(b.order.domain,b.order.layer,b.order.z,b.order.ySort);
            if(x!=y) return x<y;
            if(a.order.ySort) {
                const auto an=std::isnan(a.order.y),bn=std::isnan(b.order.y);
                if(an!=bn) return !an;
                if(!an && a.order.y!=b.order.y) return a.order.y>b.order.y;
            }
            return std::tie(a.order.sequence,a.insertion)<std::tie(b.order.sequence,b.insertion);
        });
        FrameSnapshot::Query query;query.cull=false;const auto actual=world.freeze().visible(query);
        bool correct=actual.items.size()==reference.size();
        for(std::size_t i=0;correct && i<reference.size();++i) correct=actual.items[i]==reference[i].id;
        CHECK(correct,"mixed domain/layer/Z/Y sort matches independent total order across 60k IEEE keys and recycled slots");
    }
    if(argc>1) {
        const auto count=std::max(1,std::atoi(argv[1]));RenderWorld world;ItemId last;
        for(int i=0;i<count;++i) last=world.create(quad(float(i%1000)*8,float(i/1000)*8)).first;
        const auto snapshot=world.freeze();const auto view=snapshot.visible(area(-2,-2,7998,797));
        CHECK(snapshot.size()==std::size_t(count) && snapshot.get(last),"capacity run registers every item with stable identity");
        CHECK(view.items.size()==std::min<std::size_t>(count,100000),"million-item world selects exactly the first 100k visible items");
        CHECK(view.itemsTested<std::size_t(count) || count<=100000,"spatial hierarchy avoids scanning every registered item");
        std::cout<<"capacity="<<count<<" visible="<<view.items.size()<<" tested="<<view.itemsTested<<" pages="<<view.pagesVisited<<'\n';
    }
    return TestHarness::finish("render world");
}

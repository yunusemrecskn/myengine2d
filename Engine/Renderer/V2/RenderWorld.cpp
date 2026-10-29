#include "Renderer/V2/RenderWorld.h"
#include "RHI/GraphicsDevice.h"
#include "Core/StableYSort.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <unordered_set>

namespace RenderV2 {
bool Bounds::valid() const {
    return std::isfinite(min.x) && std::isfinite(min.y) && std::isfinite(max.x) &&
        std::isfinite(max.y) && min.x<=max.x && min.y<=max.y;
}
bool Bounds::intersects(const Bounds& other) const {
    // Invalid data is conservative, including invalid camera matrices.
    return !valid() || !other.valid() ||
        !(max.x<other.min.x || max.y<other.min.y || min.x>other.max.x || min.y>other.max.y);
}
Bounds Bounds::quad(const SpriteTransform& transform) {
    const auto extent=(glm::abs(glm::vec2(transform.axes))+
        glm::abs(glm::vec2(transform.axes.z,transform.axes.w)))*.5f;
    return {glm::vec2(transform.center)-extent,glm::vec2(transform.center)+extent};
}
namespace Detail {
template<class T> struct Stream {
    std::array<T,FrameSnapshot::pageSize> values{};
    std::uint64_t revision=0;
};
struct Topology {
    std::uint32_t generation=1;
    bool alive=false;
    ItemKind kind=ItemKind::Sprite;
    std::uint64_t insertion=0;
    std::shared_ptr<const Geometry> geometry;
};
struct Page {
    std::shared_ptr<Stream<SpriteTransform>> transforms=std::make_shared<Stream<SpriteTransform>>();
    std::shared_ptr<Stream<SpriteAppearance>> appearances=std::make_shared<Stream<SpriteAppearance>>();
    std::shared_ptr<Stream<MaterialBinding>> materials=std::make_shared<Stream<MaterialBinding>>();
    std::shared_ptr<Stream<Visibility>> visibility=std::make_shared<Stream<Visibility>>();
    std::shared_ptr<Stream<Order>> orders=std::make_shared<Stream<Order>>();
    std::shared_ptr<Stream<Topology>> topology=std::make_shared<Stream<Topology>>();
};
struct Extent {
    Bounds bounds{};
    bool empty=true,unbounded=false;
};
struct SpatialNode {
    Extent extent{};
    std::shared_ptr<const SpatialNode> left,right;
};
struct WorldState {
    std::uint64_t owner=0,revision=0;
    double interpolationTime=0;
    std::size_t size=0,treeCapacity=1;
    std::vector<Page> pages;
    std::shared_ptr<const SpatialNode> spatial;
};
}
namespace {
template<class T> void writable(std::shared_ptr<Detail::Stream<T>>& stream,std::uint64_t revision,
                                RenderWorld::Counters& counters) {
    if(stream.use_count()!=1) {stream=std::make_shared<Detail::Stream<T>>(*stream);++counters.copiedPages;}
    stream->revision=revision;
}
template<class T> void prepare(std::shared_ptr<Detail::Stream<T>>& stream,RenderWorld::Counters& counters) {
    if(stream.use_count()!=1) {stream=std::make_shared<Detail::Stream<T>>(*stream);++counters.copiedPages;}
}
const Detail::Topology* topology(const Detail::WorldState& state,ItemId id) {
    if(id.owner!=state.owner || id.slot/FrameSnapshot::pageSize>=state.pages.size()) return nullptr;
    const auto& value=state.pages[id.slot/FrameSnapshot::pageSize].topology->values[id.slot%FrameSnapshot::pageSize];
    return value.alive && value.generation==id.generation?&value:nullptr;
}
std::optional<FrameSnapshot::ItemView> view(const Detail::WorldState& state,ItemId id) {
    const auto* meta=topology(state,id);if(!meta) return std::nullopt;
    const auto& page=state.pages[id.slot/FrameSnapshot::pageSize];const auto offset=id.slot%FrameSnapshot::pageSize;
    return FrameSnapshot::ItemView{id,&page.transforms->values[offset],&page.appearances->values[offset],
        &page.materials->values[offset],&page.visibility->values[offset],&page.orders->values[offset],meta->kind,&meta->geometry};
}
Detail::Extent unite(Detail::Extent a,const Detail::Extent& b) {
    if(a.empty) return b;
    if(b.empty) return a;
    a.unbounded|=b.unbounded;
    a.bounds.min=glm::min(a.bounds.min,b.bounds.min);a.bounds.max=glm::max(a.bounds.max,b.bounds.max);
    return a;
}
Detail::Extent extent(const Detail::Page& page) {
    Detail::Extent result;
    for(std::size_t i=0;i<FrameSnapshot::pageSize;++i) {
        const auto& item=page.visibility->values[i];
        if(!page.topology->values[i].alive || !item.visible || !item.mask) continue;
        Detail::Extent part;part.empty=false;
        part.unbounded=!item.cullable || !item.bounds.valid();
        if(!part.unbounded) part.bounds=item.bounds;
        result=unite(result,part);
    }
    return result;
}
std::shared_ptr<const Detail::SpatialNode> refit(const Detail::WorldState& state,
    const std::shared_ptr<const Detail::SpatialNode>& old,std::size_t first,std::size_t count,
    const std::vector<std::size_t>& prefix,RenderWorld::Counters& counters) {
    const auto end=std::min(first+count,state.pages.size());
    if(first>=end) return {};
    if(old && prefix[first]==prefix[end]) return old;
    auto node=std::make_shared<Detail::SpatialNode>();
    if(count==1) {node->extent=extent(state.pages[first]);++counters.refitPages;return node;}
    node->left=refit(state,old?old->left:nullptr,first,count/2,prefix,counters);
    node->right=refit(state,old?old->right:nullptr,first+count/2,count/2,prefix,counters);
    if(node->left) node->extent=node->left->extent;
    if(node->right) node->extent=unite(node->extent,node->right->extent);
    return node;
}
bool baseOrderBefore(const Order& a,const Order& b) {
    if(a.domain!=b.domain) return a.domain<b.domain;
    if(a.layer!=b.layer) return a.layer<b.layer;
    if(a.z!=b.z) return a.z<b.z;
    // ySort is a property of an order domain, but a mixed domain still has
    // a strict total order (no non-transitive comparator on malformed input).
    if(a.ySort!=b.ySort) return a.ySort<b.ySort;
    return a.sequence<b.sequence;
}
}

RenderWorld::RenderWorld():m_state(std::make_unique<Detail::WorldState>()),m_thread(std::this_thread::get_id()) {
    m_state->owner=RHI::nextResourceOwnerEpoch();
}
RenderWorld::~RenderWorld()=default;
WorldError RenderWorld::checkThread() const {return m_thread==std::this_thread::get_id()?WorldError::None:WorldError::WrongThread;}
bool RenderWorld::valid(ItemId id) const {return topology(*m_state,id)!=nullptr;}
std::uint64_t RenderWorld::owner() const {return m_state->owner;}
std::uint64_t RenderWorld::revision() const {return m_state->revision;}
std::size_t RenderWorld::size() const {return m_state->size;}
std::optional<FrameSnapshot::ItemView> RenderWorld::get(ItemId id) const {
    if(checkThread()!=WorldError::None) return std::nullopt;
    return view(*m_state,id);
}
std::pair<ItemId,WorldError> RenderWorld::create(const ItemData& value) {
    if(auto error=checkThread();error!=WorldError::None) return {{},error};
    if(m_sequence==std::numeric_limits<std::uint64_t>::max() || m_state->revision==std::numeric_limits<std::uint64_t>::max() ||
        (m_free.empty() && m_next==ItemId::invalidSlot)) return {{},WorldError::Exhausted};
    const auto slot=m_free.empty()?m_next:m_free.back();const auto page=slot/FrameSnapshot::pageSize;
    if(page==m_state->pages.size()) {
        m_spatialDirty.reserve(m_spatialDirty.size()+1);
        m_state->pages.emplace_back();m_spatialDirty.push_back(1);
    }
    prepareWrite(slot,value,Dirty::All);
    auto& target=m_state->pages[page];
    // Allocate all written pages before publishing the new live item.
    const auto revision=++m_state->revision;
    writable(target.topology,revision,m_counters);
    const auto offset=slot%FrameSnapshot::pageSize;
    auto& meta=target.topology->values[offset];meta.alive=true;meta.insertion=++m_sequence;
    ItemData initial=value;if(initial.order.sequence==std::numeric_limits<std::uint64_t>::max()) initial.order.sequence=meta.insertion;
    write(slot,initial,Dirty::All);++m_state->size;
    if(m_free.empty()) ++m_next;else m_free.pop_back();
    return {{m_state->owner,slot,meta.generation},WorldError::None};
}
void RenderWorld::prepareWrite(std::uint32_t slot,const ItemData& value,Dirty dirty) {
    auto& page=m_state->pages[slot/FrameSnapshot::pageSize];const auto offset=slot%FrameSnapshot::pageSize;
    if(contains(dirty,Dirty::Transform)) prepare(page.transforms,m_counters);
    if(contains(dirty,Dirty::Appearance)) prepare(page.appearances,m_counters);
    if(contains(dirty,Dirty::Material)) prepare(page.materials,m_counters);
    if(contains(dirty,Dirty::Order)) prepare(page.orders,m_counters);
    if(contains(dirty,Dirty::Topology|Dirty::Layout|Dirty::Shadow)) prepare(page.topology,m_counters);
    const bool autoBounds=contains(dirty,Dirty::Bounds|Dirty::Visibility)?value.visibility.automaticQuadBounds:page.visibility->values[offset].automaticQuadBounds;
    if(contains(dirty,Dirty::Bounds|Dirty::Visibility) || (autoBounds && contains(dirty,Dirty::Transform))) prepare(page.visibility,m_counters);
}
void RenderWorld::write(std::uint32_t slot,const ItemData& value,Dirty dirty) {
    auto& page=m_state->pages[slot/FrameSnapshot::pageSize];const auto offset=slot%FrameSnapshot::pageSize;
    const auto revision=m_state->revision;
    if(contains(dirty,Dirty::Transform)) {writable(page.transforms,revision,m_counters);page.transforms->values[offset]=value.transform;}
    if(contains(dirty,Dirty::Appearance)) {writable(page.appearances,revision,m_counters);page.appearances->values[offset]=value.appearance;}
    if(contains(dirty,Dirty::Material)) {writable(page.materials,revision,m_counters);page.materials->values[offset]=value.material;}
    if(contains(dirty,Dirty::Order)) {
        writable(page.orders,revision,m_counters);page.orders->values[offset]=value.order;
        if(value.order.sequence==std::numeric_limits<std::uint64_t>::max()) page.orders->values[offset].sequence=page.topology->values[offset].insertion;
    }
    if(contains(dirty,Dirty::Topology|Dirty::Layout|Dirty::Shadow)) {
        writable(page.topology,revision,m_counters);auto& meta=page.topology->values[offset];
        meta.kind=value.kind;meta.geometry=value.geometry;
    }
    const bool autoBounds=contains(dirty,Dirty::Bounds|Dirty::Visibility)?value.visibility.automaticQuadBounds:
        page.visibility->values[offset].automaticQuadBounds;
    if(contains(dirty,Dirty::Bounds|Dirty::Visibility) || (autoBounds && contains(dirty,Dirty::Transform))) {
        writable(page.visibility,revision,m_counters);auto& visibility=page.visibility->values[offset];
        if(contains(dirty,Dirty::Visibility)) {
            const auto oldBounds=visibility.bounds;visibility=value.visibility;
            if(!contains(dirty,Dirty::Bounds)) visibility.bounds=oldBounds;
        }
        if(contains(dirty,Dirty::Bounds)) visibility.bounds=value.visibility.bounds;
        visibility.automaticQuadBounds=autoBounds;
        if(autoBounds && contains(dirty,Dirty::Transform|Dirty::Bounds)) visibility.bounds=Bounds::quad(page.transforms->values[offset]);
        m_spatialDirty[slot/FrameSnapshot::pageSize]=1;
    }
    if(contains(dirty,Dirty::Topology)) m_spatialDirty[slot/FrameSnapshot::pageSize]=1;
}
WorldError RenderWorld::update(ItemId id,const ItemData& value,Dirty dirty) {
    if(auto error=checkThread();error!=WorldError::None) return error;
    if(!valid(id)) return WorldError::InvalidId;
    if(dirty==Dirty::None) return WorldError::None;
    if(m_state->revision==std::numeric_limits<std::uint64_t>::max()) return WorldError::Exhausted;
    prepareWrite(id.slot,value,dirty);
    ++m_state->revision;write(id.slot,value,dirty);return WorldError::None;
}
WorldError RenderWorld::erase(ItemId id) {
    if(auto error=checkThread();error!=WorldError::None) return error;
    if(!valid(id)) return WorldError::InvalidId;
    if(m_state->revision==std::numeric_limits<std::uint64_t>::max()) return WorldError::Exhausted;
    m_free.reserve(m_free.size()+1);
    auto& page=m_state->pages[id.slot/FrameSnapshot::pageSize];
    // Dead slots must release their material versions, while old snapshots keep
    // their own COW page. Finish both allocations before changing the revision.
    prepare(page.topology,m_counters);prepare(page.materials,m_counters);
    writable(page.topology,++m_state->revision,m_counters);
    writable(page.materials,m_state->revision,m_counters);
    page.materials->values[id.slot%FrameSnapshot::pageSize]={};
    auto& meta=page.topology->values[id.slot%FrameSnapshot::pageSize];
    meta.alive=false;meta.geometry.reset();--m_state->size;
    if(meta.generation!=std::numeric_limits<std::uint32_t>::max()) {++meta.generation;m_free.push_back(id.slot);}
    m_spatialDirty[id.slot/FrameSnapshot::pageSize]=1;
    return WorldError::None;
}
WorldError RenderWorld::apply(const SceneDelta& delta) {
    if(auto error=checkThread();error!=WorldError::None) return error;
    std::unordered_set<std::uint32_t> touched;touched.reserve(delta.changes.size());
    for(const auto& change:delta.changes) {
        if(!valid(change.id)) return WorldError::InvalidId;
        if(!touched.insert(change.id.slot).second) return WorldError::DuplicateId;
    }
    if(delta.changes.size()>std::numeric_limits<std::uint64_t>::max()-m_state->revision) return WorldError::Exhausted;
    // Finish every potentially throwing COW allocation before publishing any
    // scalar change. Failed allocation leaves all values and versions intact.
    std::size_t erases=0;
    for(const auto& change:delta.changes) {
        if(change.erase) {
            auto& page=m_state->pages[change.id.slot/FrameSnapshot::pageSize];
            prepare(page.topology,m_counters);prepare(page.materials,m_counters);++erases;
        }
        else prepareWrite(change.id.slot,change.value,change.dirty);
    }
    m_free.reserve(m_free.size()+erases);
    for(const auto& change:delta.changes) {
        if(change.erase) erase(change.id);else update(change.id,change.value,change.dirty);
    }
    return WorldError::None;
}
FrameSnapshot RenderWorld::freeze(double interpolationTime) {
    if(checkThread()!=WorldError::None) throw std::logic_error("RenderWorld::freeze requires the writer thread");
    while(m_state->treeCapacity<m_state->pages.size()) {
        auto root=std::make_shared<Detail::SpatialNode>();root->left=m_state->spatial;
        if(root->left) root->extent=root->left->extent;
        m_state->spatial=std::move(root);m_state->treeCapacity*=2;
    }
    std::vector<std::size_t> prefix(m_spatialDirty.size()+1,0);
    for(std::size_t i=0;i<m_spatialDirty.size();++i) prefix[i+1]=prefix[i]+m_spatialDirty[i];
    m_state->spatial=refit(*m_state,m_state->spatial,0,m_state->treeCapacity,prefix,m_counters);
    std::fill(m_spatialDirty.begin(),m_spatialDirty.end(),0);
    m_state->interpolationTime=interpolationTime;
    FrameSnapshot result;result.m_state=std::make_shared<Detail::WorldState>(*m_state);return result;
}

std::optional<FrameSnapshot::ItemView> FrameSnapshot::get(ItemId id) const {return m_state?view(*m_state,id):std::nullopt;}
std::size_t FrameSnapshot::size() const {return m_state?m_state->size:0;}
std::size_t FrameSnapshot::pageCount() const {return m_state?m_state->pages.size():0;}
std::uint64_t FrameSnapshot::owner() const {return m_state?m_state->owner:0;}
std::uint64_t FrameSnapshot::revision() const {return m_state?m_state->revision:0;}
double FrameSnapshot::interpolationTime() const {return m_state?m_state->interpolationTime:0;}
FrameSnapshot::PageVersions FrameSnapshot::pageVersions(std::size_t page) const {
    if(!m_state || page>=m_state->pages.size()) return {};
    const auto& p=m_state->pages[page];return {p.transforms->revision,p.appearances->revision,p.materials->revision,
        p.visibility->revision,p.orders->revision,p.topology->revision};
}
FrameSnapshot::VisibleList FrameSnapshot::visible(const Query& query) const {
    VisibleList result;if(!m_state || !query.mask) return result;
    const auto walk=[&](auto&& self,const std::shared_ptr<const Detail::SpatialNode>& node,std::size_t first,std::size_t count)->void {
        if(!node || node->extent.empty) return;
        if(query.cull && !node->extent.unbounded && !node->extent.bounds.intersects(query.bounds)) return;
        if(count>1) {
            self(self,node->left,first,count/2);self(self,node->right,first+count/2,count/2);return;
        }
        ++result.pagesVisited;const auto& page=m_state->pages[first];
        for(std::size_t offset=0;offset<pageSize;++offset) {
            const auto& meta=page.topology->values[offset];const auto& visibility=page.visibility->values[offset];
            if(!meta.alive || !visibility.visible || !(visibility.mask&query.mask)) continue;
            ++result.itemsTested;
            if(!visibility.bounds.valid()) ++result.invalidBounds;
            if(query.cull && visibility.cullable && !visibility.bounds.intersects(query.bounds)) continue;
            result.items.push_back({m_state->owner,static_cast<std::uint32_t>(first*pageSize+offset),meta.generation});
        }
    };
    walk(walk,m_state->spatial,0,m_state->treeCapacity);
    const auto before=[&](ItemId a,ItemId b) {
        const auto& aa=m_state->pages[a.slot/pageSize].orders->values[a.slot%pageSize];
        const auto& bb=m_state->pages[b.slot/pageSize].orders->values[b.slot%pageSize];
        if(baseOrderBefore(aa,bb)) return true;
        if(baseOrderBefore(bb,aa)) return false;
        const auto ai=m_state->pages[a.slot/pageSize].topology->values[a.slot%pageSize].insertion;
        const auto bi=m_state->pages[b.slot/pageSize].topology->values[b.slot%pageSize].insertion;
        return ai<bi;
    };
    if(!std::is_sorted(result.items.begin(),result.items.end(),before)) std::sort(result.items.begin(),result.items.end(),before);
    // Stable base ordering is independent of moving Y keys. Sort only Y within
    // each compatible order domain using the same validated float/radix rules
    // as the legacy path. This avoids O(n log n) full composite comparisons on
    // every moving view, while preserving sequence ties and signed-zero/NaN.
    std::vector<YSort::Entry> entries,scratch;std::vector<ItemId> reordered;
    const auto itemOrder=[&](ItemId id)->const Order& {return m_state->pages[id.slot/pageSize].orders->values[id.slot%pageSize];};
    const auto mode=YSort::configuredMode();
    for(std::size_t first=0;first<result.items.size();) {
        const auto& base=itemOrder(result.items[first]);auto end=first+1;
        while(end<result.items.size()) {
            const auto& next=itemOrder(result.items[end]);
            if(next.domain!=base.domain || next.layer!=base.layer || next.z!=base.z || next.ySort!=base.ySort) break;
            ++end;
        }
        if(base.ySort && end-first>1) {
            entries.resize(end-first);reordered.resize(end-first);
            for(auto i=first;i<end;++i) entries[i-first]={itemOrder(result.items[i]).y,static_cast<std::uint32_t>(i)};
            YSort::sort(entries,scratch,mode);
            for(std::size_t i=0;i<entries.size();++i) reordered[i]=result.items[entries[i].index];
            std::copy(reordered.begin(),reordered.end(),result.items.begin()+first);
        }
        first=end;
    }
    return result;
}
} // namespace RenderV2

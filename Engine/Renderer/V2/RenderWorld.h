#pragma once
#include "Renderer/V2/ResourcePool.h"
#include "Renderer/V2/ResourceLease.h"
#include "RHI/RHITypes.h"
#include <array>
#include <memory>
#include <optional>
#include <thread>
#include <vector>

namespace RenderV2 {
struct ItemTag;
using ItemId=ResourceId<ItemTag>;

enum class ItemKind : std::uint8_t { Sprite, Mesh, TileChunk, Particles, Text, UI, Path };
enum class Dirty : std::uint16_t {
    None=0, Transform=1, Appearance=2, Material=4, Bounds=8, Order=16,
    Visibility=32, Topology=64, Shadow=128, Layout=256, All=511
};
constexpr Dirty operator|(Dirty a,Dirty b) {return Dirty(std::uint16_t(a)|std::uint16_t(b));}
constexpr bool contains(Dirty value,Dirty mask) {return (std::uint16_t(value)&std::uint16_t(mask))!=0;}

struct Bounds {
    glm::vec2 min{},max{};
    bool valid() const;
    bool intersects(const Bounds& other) const;
    static Bounds quad(const SpriteTransform& transform);
};

// Immutable content is shared by snapshots. A resource lease, when supplied by
// an adapter, keeps the corresponding resource version alive until its readers
// finish. A snapshot never stores component pointers.
struct Geometry {
    std::vector<MeshVertex> vertices;
    std::vector<std::uint32_t> indices;
    std::uint64_t revision=0;
    std::shared_ptr<const void> resourceLease;
};
struct MaterialBinding {
    TextureHandle texture=0,normal=0;
    ShaderHandle shader=0;
    std::uint32_t clip=0;
    SamplerCode sampler=0;
    BlendMode blend=BlendMode::Mix;
    bool unshaded=false,readsScreen=false;
    std::uint64_t revision=0;
    // V2 adapters pin immutable versions here. Numeric handles remain only for
    // the legacy bridge; when both are supplied they must identify that version.
    TextureLease textureVersion{},normalVersion{};
    ShaderLease shaderVersion{};
    friend bool operator==(const MaterialBinding& a,const MaterialBinding& b) {
        return a.texture==b.texture && a.normal==b.normal && a.shader==b.shader &&
            a.clip==b.clip && a.sampler==b.sampler && a.blend==b.blend &&
            a.unshaded==b.unshaded && a.readsScreen==b.readsScreen && a.revision==b.revision &&
            a.textureVersion==b.textureVersion && a.normalVersion==b.normalVersion && a.shaderVersion==b.shaderVersion;
    }
};
struct Order {
    // UINT64_MAX requests insertion order; explicit zero is a valid legacy key.
    std::uint64_t domain=0,sequence=std::numeric_limits<std::uint64_t>::max();
    std::int32_t layer=0,z=0;
    float y=0;
    bool ySort=false;
};
struct Visibility {
    Bounds bounds{};
    std::uint32_t mask=~0u;
    bool visible=true,cullable=true,automaticQuadBounds=true;
};
struct ItemData {
    SpriteTransform transform{};
    SpriteAppearance appearance{};
    MaterialBinding material{};
    Visibility visibility{};
    Order order{};
    ItemKind kind=ItemKind::Sprite;
    std::shared_ptr<const Geometry> geometry;
};
struct ItemChange {ItemId id{};Dirty dirty=Dirty::All;ItemData value{};bool erase=false;};
struct SceneDelta {std::vector<ItemChange> changes;};
enum class WorldError : std::uint8_t { None, WrongThread, InvalidId, DuplicateId, Exhausted };

namespace Detail {struct WorldState;struct SpatialNode;}
class FrameSnapshot {
public:
    static constexpr std::size_t pageSize=256;
    struct PageVersions {
        std::uint64_t transform=0,appearance=0,material=0,visibility=0,order=0,topology=0;
    };
    struct ItemView {
        ItemId id;
        const SpriteTransform* transform;
        const SpriteAppearance* appearance;
        const MaterialBinding* material;
        const Visibility* visibility;
        const Order* order;
        ItemKind kind;
        const std::shared_ptr<const Geometry>* geometry;
    };
    struct Query {
        Bounds bounds{};
        std::uint32_t mask=~0u;
        bool cull=true;
    };
    struct VisibleList {
        std::vector<ItemId> items;
        std::size_t pagesVisited=0,itemsTested=0,invalidBounds=0;
    };
    FrameSnapshot()=default;
    std::optional<ItemView> get(ItemId id) const;
    VisibleList visible(const Query& query) const;
    std::size_t size() const;
    std::size_t pageCount() const;
    std::uint64_t owner() const;
    std::uint64_t revision() const;
    double interpolationTime() const;
    PageVersions pageVersions(std::size_t page) const;
private:
    friend class RenderWorld;
    std::shared_ptr<const Detail::WorldState> m_state;
};

// One writer; snapshots may be read concurrently and may outlive this world.
// Each SoA stream uses independent copy-on-write pages. freeze() copies only
// the page table and refits changed spatial leaves; it never copies the world.
class RenderWorld {
public:
    RenderWorld();
    ~RenderWorld();
    RenderWorld(const RenderWorld&)=delete;
    RenderWorld& operator=(const RenderWorld&)=delete;
    std::pair<ItemId,WorldError> create(const ItemData& value);
    WorldError update(ItemId id,const ItemData& value,Dirty dirty=Dirty::All);
    WorldError erase(ItemId id);
    // Invalid/duplicate IDs reject the whole delta before any change is made.
    WorldError apply(const SceneDelta& delta);
    FrameSnapshot freeze(double interpolationTime=0);
    std::optional<FrameSnapshot::ItemView> get(ItemId id) const;
    std::size_t size() const;
    std::uint64_t owner() const;
    std::uint64_t revision() const;
    struct Counters {std::size_t copiedPages=0,refitPages=0;};
    Counters counters() const {return m_counters;}
private:
    bool valid(ItemId id) const;
    WorldError checkThread() const;
    void write(std::uint32_t slot,const ItemData& value,Dirty dirty);
    void prepareWrite(std::uint32_t slot,const ItemData& value,Dirty dirty);
    std::unique_ptr<Detail::WorldState> m_state;
    std::thread::id m_thread;
    std::vector<std::uint32_t> m_free;
    std::vector<std::uint8_t> m_spatialDirty;
    std::uint32_t m_next=0;
    std::uint64_t m_sequence=0;
    Counters m_counters{};
};
} // namespace RenderV2

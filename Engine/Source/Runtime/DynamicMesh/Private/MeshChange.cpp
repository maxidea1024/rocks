#include "DynamicMeshStorage.h"

#include <Core/Assert.h>
#include <Core/Move.h>
#include <DynamicMesh/MeshChange.h>
#include <Platform/Memory.h>

namespace rocks {

// 한쪽 상태의 값이다. 다른 쪽과 다른 것만 든다.
struct MeshChange::Side {
    // 번호와 그 번호의 값이다. 목록은 번호의 차례다.
    template <typename Value>
    struct Slot {
        uint32 id = InvalidMeshId;
        Value value;
    };

    template <typename Value>
    using Slots = Array<Slot<Value>>;

    struct Element {
        uint32 vertex = InvalidMeshId;
        uint32 useCount = 0;
        float components[detail::MaxMeshComponents] = {};
    };

    struct Overlay {
        explicit Overlay(Allocator& allocator) noexcept : elements(allocator), corners(allocator) {
        }

        Slots<Element> elements;
        Slots<MeshIndexTriple> corners;
    };

    // 이름이 있는 층의 이름이다. 스킨 층 뒤에 morph 층이 온다.
    using Names = Array<String>;

    explicit Side(Allocator& allocator) noexcept
        : vertices(allocator), edges(allocator), triangles(allocator), overlays(allocator),
          triangleLayers(allocator), weightLayers(allocator), skinLayers(allocator),
          morphLayers(allocator), names(allocator) {
    }

    Slots<DynamicMesh::Vertex> vertices;
    Slots<DynamicMesh::Edge> edges;
    Slots<DynamicMesh::Triangle> triangles;
    MeshAttributes::LayerSet layers;
    // MeshAttributes::OverlayAt과 TriangleLayerAt의 차례다. 두 상태의 길이가 같다.
    Array<Overlay> overlays;
    Array<Slots<uint32>> triangleLayers;
    Array<Slots<float>> weightLayers;
    Array<Slots<MeshBoneWeights>> skinLayers;
    Array<Slots<Vec3>> morphLayers;
    Names names;
};

struct MeshChange::State {
    explicit State(Allocator& allocator) noexcept : before(allocator), after(allocator) {
    }

    Side before;
    Side after;
    bool changesTopology = false;
};

// 메시의 저장소를 "번호마다 값이 있거나 없는" 한 꼴로 본다.
struct MeshChange::Views {
    using Element = Side::Element;

    template <typename Item>
    struct Items {
        const SparseArray<Item>& items;

        uint32 Limit() const noexcept {
            return static_cast<uint32>(items.MaxIndex());
        }

        bool Has(uint32 id) const noexcept {
            return items.IsValidIndex(id);
        }

        Item Get(uint32 id) const noexcept {
            return items[id];
        }
    };

    template <typename Item>
    Items(const SparseArray<Item>&) -> Items<Item>;

    // 층이 없으면 overlay가 nullptr이고 값도 없다.
    struct Elements {
        const MeshOverlayBase* overlay;

        uint32 Limit() const noexcept {
            return overlay != nullptr ? overlay->ElementIdLimit() : 0;
        }

        bool Has(uint32 id) const noexcept {
            return overlay != nullptr && overlay->IsElement(id);
        }

        Element Get(uint32 id) const noexcept {
            Element element{overlay->ElementVertex(id), overlay->ElementUseCount(id), {}};
            const float* const components = overlay->Components(id);
            for (uint32 component = 0; component < overlay->componentCount_; ++component) {
                element.components[component] = components[component];
            }

            return element;
        }
    };

    // 요소마다 값 하나를 두는 층이다. 요소가 있는 번호에만 값이 있다. 지운 요소의 자리에 남은 값은
    // 정해지지 않으므로 보지 않는다.
    template <typename Value, typename Item>
    struct Values {
        const detail::MeshIdTable<Value>* values;
        const SparseArray<Item>& owners;
        // 비교하는 다른 쪽에 층이 없다. 새로 켠 층의 값은 모두 기본값이므로 기본값은 담지 않는다.
        bool skipsDefaults = false;

        uint32 Limit() const noexcept {
            return values != nullptr ? static_cast<uint32>(owners.MaxIndex()) : 0;
        }

        bool Has(uint32 id) const noexcept {
            return values != nullptr && owners.IsValidIndex(id) &&
                   !(skipsDefaults && IsSame(values->Get(id), Value{}));
        }

        Value Get(uint32 id) const noexcept {
            return values->Get(id);
        }
    };

    static Values<MeshIndexTriple, DynamicMesh::Triangle> Corners(const DynamicMesh& mesh,
                                                                  uint32 slot) noexcept {
        const MeshOverlayBase* const overlay = mesh.attributes_.OverlayAt(slot);
        return {overlay != nullptr ? &overlay->corners_ : nullptr, mesh.triangles_};
    }

    static Values<uint32, DynamicMesh::Triangle> TriangleLayer(const DynamicMesh& mesh,
                                                               uint32 slot) noexcept {
        const MeshTriangleLayer* const layer = mesh.attributes_.TriangleLayerAt(slot);
        return {layer != nullptr ? &layer->values_ : nullptr, mesh.triangles_};
    }

    static Values<float, DynamicMesh::Vertex> WeightLayer(const DynamicMesh& mesh,
                                                          uint32 slot) noexcept {
        const MeshVertexLayer* const layer = mesh.attributes_.WeightLayer(slot);
        return {layer != nullptr ? &layer->values_ : nullptr, mesh.vertices_};
    }

    static Values<MeshBoneWeights, DynamicMesh::Vertex> SkinLayer(const DynamicMesh& mesh,
                                                                  uint32 slot) noexcept {
        const MeshSkinLayer* const layer = mesh.attributes_.SkinLayer(slot);
        return {layer != nullptr ? &layer->values_ : nullptr, mesh.vertices_};
    }

    static Values<Vec3, DynamicMesh::Vertex> MorphLayer(const DynamicMesh& mesh,
                                                        uint32 slot) noexcept {
        const MeshMorphLayer* const layer = mesh.attributes_.MorphLayer(slot);
        return {layer != nullptr ? &layer->values_ : nullptr, mesh.vertices_};
    }

    // 이름이 있는 층마다 visit(차례, 층)을 부른다.
    template <typename Attributes, typename Visit>
    static void ForEachNamed(Attributes& attributes, Visit&& visit) noexcept {
        usize index = 0;
        for (auto& layer : attributes.skins_) {
            visit(index++, *layer);
        }

        for (auto& layer : attributes.morphs_) {
            visit(index++, *layer);
        }
    }

    static Result<void> ReadNames(const MeshAttributes& attributes, Side::Names& names) noexcept {
        auto result = names.TryReserve(attributes.skins_.Size() + attributes.morphs_.Size());
        ForEachNamed(attributes, [&](usize, const auto& layer) noexcept {
            auto name = result ? layer.name_.TryClone(names.GetAllocator())
                               : Result<String>::Failure(result.Error());
            result =
                name ? names.TryPushBack(Move(name.Value())) : Result<void>::Failure(name.Error());
        });
        return result;
    }

    // 층의 수가 같을 때만 부른다. 이름은 대소문자까지 견준다.
    static bool HasNames(const MeshAttributes& attributes, const Side::Names& names) noexcept {
        bool same = true;
        ForEachNamed(attributes, [&](usize index, const auto& layer) noexcept {
            same = same && layer.Name() == names[index].View();
        });
        return same;
    }

    static bool IsSame(const Side::Names& left, const Side::Names& right) noexcept {
        bool same = left.Size() == right.Size();
        for (usize index = 0; same && index < left.Size(); ++index) {
            same = left[index].View() == right[index].View();
        }

        return same;
    }

    // ---- 비교. 되돌린 값이 비트까지 같게 -0과 0을 가린다 ----

    static bool IsSame(float left, float right) noexcept {
        return platform::BitCast<uint32>(left) == platform::BitCast<uint32>(right);
    }

    static bool IsSame(double left, double right) noexcept {
        return platform::BitCast<uint64>(left) == platform::BitCast<uint64>(right);
    }

    static bool IsSame(uint32 left, uint32 right) noexcept {
        return left == right;
    }

    static bool IsSame(const Vec3& left, const Vec3& right) noexcept {
        return IsSame(left.x, right.x) && IsSame(left.y, right.y) && IsSame(left.z, right.z);
    }

    static bool IsSame(const MeshBoneWeights& left, const MeshBoneWeights& right) noexcept {
        return left == right;
    }

    static bool IsSame(const MeshIndexTriple& left, const MeshIndexTriple& right) noexcept {
        return left == right;
    }

    static bool IsSameLinks(const DynamicMesh::Vertex& left,
                            const DynamicMesh::Vertex& right) noexcept {
        return left.firstEdge == right.firstEdge && left.edgeCount == right.edgeCount &&
               left.triangleCount == right.triangleCount;
    }

    static bool IsSame(const DynamicMesh::Vertex& left, const DynamicMesh::Vertex& right) noexcept {
        return IsSame(left.position.x, right.position.x) &&
               IsSame(left.position.y, right.position.y) &&
               IsSame(left.position.z, right.position.z) && IsSameLinks(left, right);
    }

    static bool IsSame(const DynamicMesh::Edge& left, const DynamicMesh::Edge& right) noexcept {
        return left.vertices == right.vertices && left.triangles == right.triangles &&
               left.next[0] == right.next[0] && left.next[1] == right.next[1] &&
               left.previous[0] == right.previous[0] && left.previous[1] == right.previous[1];
    }

    static bool IsSame(const DynamicMesh::Triangle& left,
                       const DynamicMesh::Triangle& right) noexcept {
        return left.vertices == right.vertices && left.edges == right.edges;
    }

    static bool IsSame(const Element& left, const Element& right) noexcept {
        bool same = left.vertex == right.vertex && left.useCount == right.useCount;
        for (uint32 component = 0; component < detail::MaxMeshComponents; ++component) {
            same = same && IsSame(left.components[component], right.components[component]);
        }

        return same;
    }

    // ---- 만들기 ----

    // force(id)가 참이면 값이 같아도 담는다.
    template <typename View, typename Value, typename Force>
    static Result<void> Compare(const View& before, const View& after,
                                Side::Slots<Value>& beforeSlots, Side::Slots<Value>& afterSlots,
                                const Force& force) noexcept {
        const uint32 limit = before.Limit() > after.Limit() ? before.Limit() : after.Limit();
        for (uint32 id = 0; id < limit; ++id) {
            const bool hasBefore = before.Has(id);
            const bool hasAfter = after.Has(id);
            if (hasBefore && hasAfter && !force(id) && IsSame(before.Get(id), after.Get(id))) {
                continue;
            }

            if (hasBefore) {
                if (auto added = beforeSlots.TryPushBack({id, before.Get(id)}); !added) {
                    return Result<void>::Failure(added.Error());
                }
            }

            if (hasAfter) {
                if (auto added = afterSlots.TryPushBack({id, after.Get(id)}); !added) {
                    return Result<void>::Failure(added.Error());
                }
            }
        }

        // 되돌리기 기록은 오래 쌓이므로 늘리며 생긴 여유를 돌려준다.
        auto shrunk = beforeSlots.TryShrink();
        return shrunk ? afterSlots.TryShrink() : Move(shrunk);
    }

    template <typename View, typename Value>
    static Result<void> Compare(const View& before, const View& after,
                                Side::Slots<Value>& beforeSlots,
                                Side::Slots<Value>& afterSlots) noexcept {
        return Compare(before, after, beforeSlots, afterSlots,
                       [](uint32) noexcept { return false; });
    }

    template <typename Value, typename Item>
    static Result<void> CompareValues(Values<Value, Item> before, Values<Value, Item> after,
                                      Side::Slots<Value>& beforeSlots,
                                      Side::Slots<Value>& afterSlots) noexcept {
        before.skipsDefaults = after.values == nullptr;
        after.skipsDefaults = before.values == nullptr;
        return Compare(before, after, beforeSlots, afterSlots);
    }

    // 코너는 삼각형의 정점에 딸린다. 정점이 바뀐 삼각형은 코너가 같아도 담아 두어, 그 사이 코너가
    // 달라진 메시에 적용하지 않게 한다.
    static Result<void> CompareCorners(const DynamicMesh& before, const DynamicMesh& after,
                                       uint32 slot, Side::Overlay& beforeSide,
                                       Side::Overlay& afterSide) noexcept {
        auto left = Corners(before, slot);
        auto right = Corners(after, slot);
        left.skipsDefaults = right.values == nullptr;
        right.skipsDefaults = left.values == nullptr;
        return Compare(left, right, beforeSide.corners, afterSide.corners, [&](uint32 id) noexcept {
            return before.TriangleVertices(id) != after.TriangleVertices(id);
        });
    }

    // 정점의 자리와 이웃이 그대로인지다. 위치는 다를 수 있다.
    static bool KeepsLinks(const Side& before, const Side& after) noexcept {
        if (!before.edges.IsEmpty() || !after.edges.IsEmpty() || !before.triangles.IsEmpty() ||
            !after.triangles.IsEmpty() || before.vertices.Size() != after.vertices.Size()) {
            return false;
        }

        for (usize index = 0; index < before.vertices.Size(); ++index) {
            if (before.vertices[index].id != after.vertices[index].id ||
                !IsSameLinks(before.vertices[index].value, after.vertices[index].value)) {
                return false;
            }
        }

        return true;
    }

    static bool IsEmpty(const Side& side) noexcept {
        bool empty = side.vertices.IsEmpty() && side.edges.IsEmpty() && side.triangles.IsEmpty();
        for (const Side::Overlay& overlay : side.overlays) {
            empty = empty && overlay.elements.IsEmpty() && overlay.corners.IsEmpty();
        }

        const auto check = [&](const auto& layers) noexcept {
            for (const auto& layer : layers) {
                empty = empty && layer.IsEmpty();
            }
        };
        check(side.triangleLayers);
        check(side.weightLayers);
        check(side.skinLayers);
        check(side.morphLayers);
        return empty;
    }

    // ---- 크기 ----

    template <typename Item>
    static usize SizeOf(const Array<Item>& items) noexcept {
        return items.Capacity() * sizeof(Item);
    }

    static usize SizeOf(const Side& side) noexcept {
        usize size = SizeOf(side.vertices) + SizeOf(side.edges) + SizeOf(side.triangles) +
                     SizeOf(side.overlays) + SizeOf(side.names);
        for (const Side::Overlay& overlay : side.overlays) {
            size += SizeOf(overlay.elements) + SizeOf(overlay.corners);
        }

        const auto add = [&](const auto& layers) noexcept {
            size += SizeOf(layers);
            for (const auto& layer : layers) {
                size += SizeOf(layer);
            }
        };
        add(side.triangleLayers);
        add(side.weightLayers);
        add(side.skinLayers);
        add(side.morphLayers);
        for (const String& name : side.names) {
            size += name.ByteCapacity();
        }

        return size;
    }

    // ---- 적용 ----

    // slots에만 있고 others에 없는 번호를 큰 것부터 방문한다.
    template <typename Value, typename Visit>
    static void ForEachMissing(const Side::Slots<Value>& slots, const Side::Slots<Value>& others,
                               Visit&& visit) noexcept {
        usize other = others.Size();
        for (usize index = slots.Size(); index-- > 0;) {
            const uint32 id = slots[index].id;
            while (other != 0 && others[other - 1].id > id) {
                --other;
            }

            if (other == 0 || others[other - 1].id != id) {
                visit(id);
            }
        }
    }

    // view가 from의 값을 모두 갖고, to에서 새로 생길 번호는 비어 있는지다.
    template <typename View, typename Value>
    static bool Matches(const View& view, const Side::Slots<Value>& from,
                        const Side::Slots<Value>& to) noexcept {
        for (const Side::Slot<Value>& slot : from) {
            if (!view.Has(slot.id) || !IsSame(view.Get(slot.id), slot.value)) {
                return false;
            }
        }

        bool free = true;
        ForEachMissing(to, from, [&](uint32 id) noexcept { free = free && !view.Has(id); });
        return free;
    }

    // 새로 잇거나 끝이 바뀔 모서리마다, 같은 두 정점을 잇는 다른 모서리가 메시에 남지 않는지다.
    // 합친 정점의 모서리는 다른 끝의 칸을 그대로 둔 채 옮겨 오므로, 두 편집이 같은 칸을 고치지
    // 않고도 같은 두 정점을 이을 수 있다.
    static bool KeepsEdgesUnique(const DynamicMesh& mesh, const Side& from,
                                 const Side& to) noexcept {
        for (const Side::Slot<DynamicMesh::Edge>& slot : to.edges) {
            const DynamicMesh::Edge* const old = Find(from.edges, slot.id);
            if (old != nullptr && old->vertices == slot.value.vertices) {
                continue;
            }

            const uint32 existing = mesh.FindEdge(slot.value.vertices[0], slot.value.vertices[1]);
            if (existing != InvalidMeshId && Find(from.edges, existing) == nullptr) {
                return false;
            }
        }

        return true;
    }

    // 번호로 찾는 값이다. 없으면 nullptr이다.
    template <typename Value>
    static const Value* Find(const Side::Slots<Value>& slots, uint32 id) noexcept {
        usize low = 0;
        usize high = slots.Size();
        while (low < high) {
            const usize middle = low + (high - low) / 2;
            if (slots[middle].id < id) {
                low = middle + 1;
            } else {
                high = middle;
            }
        }

        return low < slots.Size() && slots[low].id == id ? &slots[low].value : nullptr;
    }

    // to가 담은 코너마다, 적용한 뒤 그 삼각형의 정점과 원소의 정점이 맞는지다. 기록하지 않은
    // 삼각형이나 원소가 그 사이 바뀌었으면 어긋난다.
    static bool FitsTriangles(const DynamicMesh& mesh, const MeshOverlayBase* overlay,
                              const Side& to, const Side::Overlay& layer) noexcept {
        for (const Side::Slot<MeshIndexTriple>& slot : layer.corners) {
            if (slot.value[0] == InvalidMeshId) {
                continue;
            }

            const DynamicMesh::Triangle* const written = Find(to.triangles, slot.id);
            if (written == nullptr && !mesh.IsTriangle(slot.id)) {
                return false;
            }

            const MeshIndexTriple vertices =
                written != nullptr ? written->vertices : mesh.TriangleVertices(slot.id);
            for (uint32 corner = 0; corner < 3; ++corner) {
                const uint32 id = slot.value[corner];
                const Element* const element = Find(layer.elements, id);
                if (element == nullptr && (overlay == nullptr || !overlay->IsElement(id))) {
                    return false;
                }

                const uint32 vertex =
                    element != nullptr ? element->vertex : overlay->ElementVertex(id);
                if (vertex != vertices[corner]) {
                    return false;
                }
            }
        }

        return true;
    }

    // 층을 새로 켜거나 없앨 때 기록이 그 층의 전부인지다. 켤 때는 담은 값마다 요소가 있어야 하고,
    // 없앨 때는 담지 않은 값이 모두 기본값이어야 한다.
    template <typename Value, typename Item>
    static bool FitsLayer(const Values<Value, Item>& layer, bool kept,
                          const Side::Slots<Value>& from, const Side::Slots<Value>& to,
                          const Side::Slots<Item>& toOwners) noexcept {
        if (layer.values == nullptr) {
            for (const Side::Slot<Value>& slot : to) {
                if (!layer.owners.IsValidIndex(slot.id) && Find(toOwners, slot.id) == nullptr) {
                    return false;
                }
            }

            return true;
        }

        usize next = 0;
        for (uint32 id = 0; !kept && id < layer.Limit(); ++id) {
            if (next < from.Size() && from[next].id == id) {
                ++next;
            } else if (layer.Has(id) && !IsSame(layer.Get(id), Value{})) {
                return false;
            }
        }

        return true;
    }

    static bool Matches(const DynamicMesh& mesh, const Side& from, const Side& to) noexcept {
        const MeshAttributes& attributes = mesh.attributes_;
        if (attributes.Layers() != from.layers || !HasNames(attributes, from.names) ||
            !Matches(Items(mesh.vertices_), from.vertices, to.vertices) ||
            !Matches(Items(mesh.edges_), from.edges, to.edges) ||
            !Matches(Items(mesh.triangles_), from.triangles, to.triangles) ||
            !KeepsEdgesUnique(mesh, from, to)) {
            return false;
        }

        for (uint32 slot = 0; slot < from.overlays.Size(); ++slot) {
            const MeshOverlayBase* const overlay = attributes.OverlayAt(slot);
            const Side::Overlay& mine = from.overlays[slot];
            const Side::Overlay& theirs = to.overlays[slot];
            if (!Matches(Elements{overlay}, mine.elements, theirs.elements) ||
                !Matches(Corners(mesh, slot), mine.corners, theirs.corners) ||
                !FitsTriangles(mesh, overlay, to, theirs)) {
                return false;
            }

            // 없앨 층에 기록하지 않은 원소가 있으면 되돌릴 길이 없다. 원소가 모두 같으면 코너도
            // 같다.
            if (overlay != nullptr && !HasOverlay(to.layers, slot) &&
                mine.elements.Size() != overlay->ElementCount()) {
                return false;
            }
        }

        for (uint32 slot = 0; slot < from.triangleLayers.Size(); ++slot) {
            const auto layer = TriangleLayer(mesh, slot);
            const auto& mine = from.triangleLayers[slot];
            const auto& theirs = to.triangleLayers[slot];
            if (!Matches(layer, mine, theirs) ||
                !FitsLayer(layer, HasTriangleLayer(to.layers, slot), mine, theirs, to.triangles)) {
                return false;
            }
        }

        // 정점 값 층들이다. view(slot)이 층을, kept가 남길 층의 수를 준다.
        const auto fits = [&](const auto& mine, const auto& theirs, uint32 kept,
                              const auto& view) noexcept {
            for (uint32 slot = 0; slot < mine.Size(); ++slot) {
                const auto layer = view(slot);
                if (!Matches(layer, mine[slot], theirs[slot]) ||
                    !FitsLayer(layer, slot < kept, mine[slot], theirs[slot], to.vertices)) {
                    return false;
                }
            }

            return true;
        };
        return fits(from.weightLayers, to.weightLayers, to.layers.weights,
                    [&](uint32 slot) noexcept { return WeightLayer(mesh, slot); }) &&
               fits(from.skinLayers, to.skinLayers, to.layers.skins,
                    [&](uint32 slot) noexcept { return SkinLayer(mesh, slot); }) &&
               fits(from.morphLayers, to.morphLayers, to.layers.morphs,
                    [&](uint32 slot) noexcept { return MorphLayer(mesh, slot); });
    }

    static bool HasOverlay(const MeshAttributes::LayerSet& layers, uint32 slot) noexcept {
        if (slot < MeshAttributes::MaxUvLayers) {
            return slot < layers.uvs;
        }

        const bool others[] = {layers.normals, layers.tangents, layers.colors};
        return others[slot - MeshAttributes::MaxUvLayers];
    }

    static bool HasTriangleLayer(const MeshAttributes::LayerSet& layers, uint32 slot) noexcept {
        return slot == 0 ? layers.materials : slot <= layers.groups;
    }

    template <typename Value>
    static usize LimitOf(const Side::Slots<Value>& slots) noexcept {
        return slots.IsEmpty() ? 0 : usize{slots.Last().id} + 1;
    }

    static MeshEditStatus Reserve(DynamicMesh& mesh, const Side& to, MeshAttributes& added,
                                  Side::Names& names) noexcept {
        MeshEditStatus status =
            mesh.ReserveLimits(LimitOf(to.vertices), LimitOf(to.edges), LimitOf(to.triangles));
        if (status == MeshEditStatus::Ok) {
            status = mesh.attributes_.PrepareLayers(to.layers, added);
        }

        if (status == MeshEditStatus::Ok) {
            status = detail::ReserveStatus(names.TryReserve(to.names.Size()));
        }

        for (const String& name : to.names) {
            if (status != MeshEditStatus::Ok) {
                break;
            }

            auto copied = name.TryClone(mesh.GetAllocator());
            status = detail::ReserveStatus(copied ? names.TryPushBack(Move(copied.Value()))
                                                  : Result<void>::Failure(copied.Error()));
        }

        for (uint32 slot = 0; slot < to.overlays.Size() && status == MeshEditStatus::Ok; ++slot) {
            if (const auto& elements = to.overlays[slot].elements; !elements.IsEmpty()) {
                status = mesh.attributes_.PreparedOverlayAt(slot, added)
                             ->ReserveElementIds(LimitOf(elements));
            }
        }

        return status;
    }

    template <typename Item, typename Value, typename Convert>
    static void Write(SparseArray<Item>& items, const Side::Slots<Value>& from,
                      const Side::Slots<Value>& to, Convert&& convert) noexcept {
        // 큰 번호부터 비우면 다음 편집이 작은 번호부터 다시 쓴다.
        ForEachMissing(from, to, [&](uint32 id) noexcept { detail::RemoveExisting(items, id); });
        for (const Side::Slot<Value>& slot : to) {
            if (items.IsValidIndex(slot.id)) {
                items[slot.id] = convert(slot.value);
            } else {
                const bool added = items.TryEmplaceAt(slot.id, convert(slot.value)).IsOk();
                ROCKS_ASSERT(added);
            }
        }
    }

    template <typename Item>
    static void Write(SparseArray<Item>& items, const Side::Slots<Item>& from,
                      const Side::Slots<Item>& to) noexcept {
        Write(items, from, to, [](const Item& item) noexcept { return item; });
    }

    template <typename Value>
    static void Write(detail::MeshIdTable<Value>& values, const Side::Slots<Value>& from,
                      const Side::Slots<Value>& to) noexcept {
        ForEachMissing(from, to, [&](uint32 id) noexcept { values.Set(id, Value{}); });
        for (const Side::Slot<Value>& slot : to) {
            values.Set(slot.id, slot.value);
        }
    }

    static void Write(MeshOverlayBase& overlay, const Side::Overlay& from,
                      const Side::Overlay& to) noexcept {
        if (from.elements.IsEmpty() && to.elements.IsEmpty() && from.corners.IsEmpty() &&
            to.corners.IsEmpty()) {
            return;
        }

        Write(overlay.elements_, from.elements, to.elements, [](const Element& element) noexcept {
            return MeshOverlayBase::Element{element.vertex, element.useCount};
        });
        for (const Side::Slot<Element>& slot : to.elements) {
            float* const components = overlay.MutableComponents(slot.id);
            for (uint32 component = 0; component < overlay.componentCount_; ++component) {
                components[component] = slot.value.components[component];
            }
        }

        Write(overlay.corners_, from.corners, to.corners);
        ++overlay.version_;
    }

    template <typename Layer, typename Value>
    static void WriteLayer(Layer* layer, const Side::Slots<Value>& from,
                           const Side::Slots<Value>& to) noexcept {
        if (layer != nullptr && (!from.IsEmpty() || !to.IsEmpty())) {
            Write(layer->values_, from, to);
            ++layer->version_;
        }
    }

    // names를 층의 이름과 맞바꾼다. 층의 수는 이미 같다.
    static void WriteNames(MeshAttributes& attributes, Side::Names& names) noexcept {
        ForEachNamed(attributes, [&](usize index, auto& layer) noexcept {
            layer.version_ += layer.Name() != names[index].View() ? 1 : 0;
            layer.name_.Swap(names[index]);
        });
    }
};

MeshChange::MeshChange(Allocator& allocator) noexcept : allocator_(&allocator) {
}

MeshChange::MeshChange(MeshChange&& other) noexcept = default;
MeshChange& MeshChange::operator=(MeshChange&& other) noexcept = default;
MeshChange::~MeshChange() noexcept = default;

bool MeshChange::ChangesTopology() const noexcept {
    return state_ != nullptr && state_->changesTopology;
}

usize MeshChange::ByteSize() const noexcept {
    return state_ == nullptr
               ? 0
               : sizeof(State) + Views::SizeOf(state_->before) + Views::SizeOf(state_->after);
}

Result<void> MeshChange::Capture(const DynamicMesh& before, const DynamicMesh& after) noexcept {
    auto made = UniquePtr<State>::TryMake(*allocator_, *allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    Side& from = made.Value()->before;
    Side& to = made.Value()->after;
    from.layers = before.attributes_.Layers();
    to.layers = after.attributes_.Layers();
    Result<void> result = Result<void>::Success();
    // 처음 난 오류를 남긴다.
    const auto keep = [&](const auto& next) noexcept {
        if (result && !next) {
            result = Result<void>::Failure(next.Error());
        }
    };
    keep(Views::Compare(Views::Items(before.vertices_), Views::Items(after.vertices_),
                        from.vertices, to.vertices));
    keep(Views::Compare(Views::Items(before.edges_), Views::Items(after.edges_), from.edges,
                        to.edges));
    keep(Views::Compare(Views::Items(before.triangles_), Views::Items(after.triangles_),
                        from.triangles, to.triangles));
    const auto addLayer = [&](auto& fromLayers, auto& toLayers) noexcept {
        keep(fromLayers.TryEmplaceBack(*allocator_));
        keep(toLayers.TryEmplaceBack(*allocator_));
        return result.IsOk();
    };
    for (uint32 slot = 0; slot < MeshAttributes::OverlaySlots; ++slot) {
        if (!addLayer(from.overlays, to.overlays)) {
            return result;
        }

        keep(Views::Compare(Views::Elements{before.attributes_.OverlayAt(slot)},
                            Views::Elements{after.attributes_.OverlayAt(slot)},
                            from.overlays[slot].elements, to.overlays[slot].elements));
        keep(Views::CompareCorners(before, after, slot, from.overlays[slot], to.overlays[slot]));
    }

    const uint32 groups =
        from.layers.groups > to.layers.groups ? from.layers.groups : to.layers.groups;
    // 0은 머티리얼 번호다.
    for (uint32 slot = 0; slot <= groups; ++slot) {
        if (!addLayer(from.triangleLayers, to.triangleLayers)) {
            return result;
        }

        keep(Views::CompareValues(Views::TriangleLayer(before, slot),
                                  Views::TriangleLayer(after, slot), from.triangleLayers[slot],
                                  to.triangleLayers[slot]));
    }

    const auto compareVertexLayers = [&](uint32 mine, uint32 theirs, auto& fromLayers,
                                         auto& toLayers, const auto& view) noexcept {
        for (uint32 slot = 0; slot < mine || slot < theirs; ++slot) {
            if (!addLayer(fromLayers, toLayers)) {
                return;
            }

            keep(Views::CompareValues(view(before, slot), view(after, slot), fromLayers[slot],
                                      toLayers[slot]));
        }
    };
    compareVertexLayers(from.layers.weights, to.layers.weights, from.weightLayers, to.weightLayers,
                        Views::WeightLayer);
    compareVertexLayers(from.layers.skins, to.layers.skins, from.skinLayers, to.skinLayers,
                        Views::SkinLayer);
    compareVertexLayers(from.layers.morphs, to.layers.morphs, from.morphLayers, to.morphLayers,
                        Views::MorphLayer);
    keep(Views::ReadNames(before.attributes_, from.names));
    keep(Views::ReadNames(after.attributes_, to.names));
    if (!result) {
        return result;
    }

    made.Value()->changesTopology = !Views::KeepsLinks(from, to);
    const bool empty = from.layers == to.layers && Views::IsSame(from.names, to.names) &&
                       Views::IsEmpty(from) && Views::IsEmpty(to);
    state_ = empty ? UniquePtr<State>() : Move(made.Value());
    return Result<void>::Success();
}

Result<void> MeshChange::Apply(DynamicMesh& mesh) const noexcept {
    return state_ == nullptr
               ? Result<void>::Success()
               : Replace(mesh, state_->before, state_->after, state_->changesTopology);
}

Result<void> MeshChange::Revert(DynamicMesh& mesh) const noexcept {
    return state_ == nullptr
               ? Result<void>::Success()
               : Replace(mesh, state_->after, state_->before, state_->changesTopology);
}

Result<void> MeshChange::Replace(DynamicMesh& mesh, const Side& from, const Side& to,
                                 bool changesTopology) noexcept {
    if (!Views::Matches(mesh, from, to)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    MeshAttributes& attributes = mesh.attributes_;
    MeshAttributes added(mesh.GetAllocator());
    Side::Names names(mesh.GetAllocator());
    if (const MeshEditStatus reserved = Views::Reserve(mesh, to, added, names);
        reserved != MeshEditStatus::Ok) {
        return Result<void>::Failure(ToErrorCode(reserved));
    }

    // 여기부터는 실패하지 않는다.
    attributes.AdoptLayers(added);
    attributes.DropLayers(to.layers);
    Views::WriteNames(attributes, names);
    Views::Write(mesh.vertices_, from.vertices, to.vertices);
    Views::Write(mesh.edges_, from.edges, to.edges);
    Views::Write(mesh.triangles_, from.triangles, to.triangles);
    for (uint32 slot = 0; slot < to.overlays.Size(); ++slot) {
        if (MeshOverlayBase* const overlay = attributes.OverlayAt(slot); overlay != nullptr) {
            Views::Write(*overlay, from.overlays[slot], to.overlays[slot]);
        }
    }

    for (uint32 slot = 0; slot < to.triangleLayers.Size(); ++slot) {
        Views::WriteLayer(attributes.TriangleLayerAt(slot), from.triangleLayers[slot],
                          to.triangleLayers[slot]);
    }

    for (uint32 slot = 0; slot < to.weightLayers.Size(); ++slot) {
        Views::WriteLayer(attributes.WeightLayer(slot), from.weightLayers[slot],
                          to.weightLayers[slot]);
    }

    for (uint32 slot = 0; slot < to.skinLayers.Size(); ++slot) {
        Views::WriteLayer(attributes.SkinLayer(slot), from.skinLayers[slot], to.skinLayers[slot]);
    }

    for (uint32 slot = 0; slot < to.morphLayers.Size(); ++slot) {
        Views::WriteLayer(attributes.MorphLayer(slot), from.morphLayers[slot],
                          to.morphLayers[slot]);
    }

    if (changesTopology) {
        mesh.MarkTopologyChanged();
    } else if (!to.vertices.IsEmpty()) {
        mesh.MarkShapeChanged();
    }

    return Result<void>::Success();
}

} // namespace rocks

// 메시를 byte로 쓴다(Docs/Design/DynamicMesh 6.2절).
#include "DynamicMeshByteFormat.h"

#include <Base/Endian.h>
#include <Core/Assert.h>
#include <DynamicMesh/DynamicMeshBytes.h>
#include <Platform/Memory.h>

namespace rocks {
namespace {

using WriteAccess = detail::DynamicMeshAccess;

// 크기를 앞에서 세어 잡은 자리에 차례로 쓴다.
class MeshByteCursor {
public:
    explicit MeshByteCursor(Span<uint8> bytes) noexcept
        : at_(bytes.Data()), end_(bytes.Data() + bytes.Size()) {
    }

    void Put(uint8 value) noexcept {
        PutInteger(value);
    }

    void Put(uint16 value) noexcept {
        PutInteger(value);
    }

    void Put(uint32 value) noexcept {
        PutInteger(value);
    }

    void Put(float value) noexcept {
        PutInteger(platform::BitCast<uint32>(value));
    }

    void Put(double value) noexcept {
        PutInteger(platform::BitCast<uint64>(value));
    }

    void Put(StringView text) noexcept {
        for (usize index = 0; index < text.ByteCount(); ++index) {
            Put(static_cast<uint8>(text.Data()[index]));
        }
    }

    bool IsFull() const noexcept {
        return at_ == end_;
    }

private:
    template <typename Integer>
    void PutInteger(Integer value) noexcept {
        ROCKS_ASSERT(static_cast<usize>(end_ - at_) >= sizeof(Integer));
        if constexpr (sizeof(Integer) == 1) {
            *at_ = value;
        } else {
            StoreLittleEndian<Integer>(at_, value);
        }

        at_ += sizeof(Integer);
    }

    uint8* at_;
    uint8* end_;
};

// 끝에 남은 빈 번호는 뺀다. 지우고 남은 자리의 수가 달라도 같은 메시는 같은 byte가 된다.
template <typename Item>
uint32 UsedIdLimit(const SparseArray<Item>& items) noexcept {
    usize limit = items.MaxIndex();
    while (limit != 0 && !items.IsValidIndex(limit - 1)) {
        --limit;
    }

    return static_cast<uint32>(limit);
}

template <typename Item>
usize IdTableBytes(const SparseArray<Item>& items) noexcept {
    const uint32 limit = UsedIdLimit(items);
    return detail::MeshIdTableSize + (limit == items.Size() ? 0 : detail::MeshIdMaskBytes(limit));
}

template <typename Item>
void PutIdTable(MeshByteCursor& out, const SparseArray<Item>& items) noexcept {
    const uint32 limit = UsedIdLimit(items);
    out.Put(limit);
    out.Put(static_cast<uint32>(items.Size()));
    if (limit == items.Size()) {
        return;
    }

    for (usize first = 0; first < limit; first += 8) {
        uint8 mask = 0;
        for (usize bit = 0; bit < 8 && first + bit < limit; ++bit) {
            mask = static_cast<uint8>(mask | (items.IsValidIndex(first + bit) ? 1u << bit : 0u));
        }

        out.Put(mask);
    }
}

void PutPair(MeshByteCursor& out, uint32 first, uint32 second) noexcept {
    out.Put(first);
    out.Put(second);
}

void PutTriple(MeshByteCursor& out, const MeshIndexTriple& triple) noexcept {
    for (const uint32 id : triple.ids) {
        out.Put(id);
    }
}

detail::MeshLayerCounts CountLayers(const MeshAttributes& attributes) noexcept {
    detail::MeshLayerCounts counts;
    for (uint32 slot = 0; slot < WriteAccess::OverlaySlots; ++slot) {
        counts.overlays += WriteAccess::OverlayAt(attributes, slot) != nullptr ? 1 : 0;
    }

    counts.triangleLayers =
        uint64{attributes.GroupLayerCount()} + (attributes.MaterialIds() != nullptr ? 1 : 0);
    counts.vertexLayers = attributes.WeightLayerCount();
    counts.skinLayers = attributes.SkinLayerCount();
    counts.morphLayers = attributes.MorphLayerCount();
    return counts;
}

usize OverlayBytes(const MeshOverlayBase& overlay, usize triangles) noexcept {
    const usize element =
        detail::MeshElementLinkBytes + WriteAccess::ComponentCount(overlay) * sizeof(float);
    return IdTableBytes(WriteAccess::Elements(overlay)) + overlay.ElementCount() * element +
           triangles * detail::MeshCornerBytes;
}

void PutOverlay(MeshByteCursor& out, const DynamicMesh& mesh,
                const MeshOverlayBase& overlay) noexcept {
    PutIdTable(out, WriteAccess::Elements(overlay));
    for (const uint32 element : overlay.Elements()) {
        PutPair(out, overlay.ElementVertex(element), overlay.ElementUseCount(element));
    }

    const uint32 components = WriteAccess::ComponentCount(overlay);
    for (const uint32 element : overlay.Elements()) {
        const float* const values = WriteAccess::Components(overlay, element);
        for (uint32 component = 0; component < components; ++component) {
            out.Put(values[component]);
        }
    }

    for (const uint32 triangle : mesh.Triangles()) {
        PutTriple(out, overlay.TriangleElements(triangle));
    }
}

bool HasNamedLayers(const MeshAttributes& attributes) noexcept {
    return attributes.SkinLayerCount() != 0 || attributes.MorphLayerCount() != 0;
}

// 판 2가 더 쓰는 크기다.
usize NamedLayerBytes(const DynamicMesh& mesh) noexcept {
    const MeshAttributes& attributes = mesh.Attributes();
    if (!HasNamedLayers(attributes)) {
        return 0;
    }

    const usize vertices = mesh.VertexCount();
    usize size = detail::MeshBytesNamedCountsSize;
    for (uint32 index = 0; index < attributes.SkinLayerCount(); ++index) {
        size += detail::MeshNamedLayerHeaderSize + attributes.SkinLayer(index)->Name().ByteCount() +
                vertices * detail::MeshSkinValueBytes;
    }

    for (uint32 index = 0; index < attributes.MorphLayerCount(); ++index) {
        size += detail::MeshNamedLayerHeaderSize +
                attributes.MorphLayer(index)->Name().ByteCount() +
                vertices * detail::MeshMorphValueBytes;
    }

    return size;
}

usize MeshBytesSize(const DynamicMesh& mesh) noexcept {
    const MeshAttributes& attributes = mesh.Attributes();
    const usize vertices = mesh.VertexCount();
    const usize triangles = mesh.TriangleCount();
    usize size = detail::MeshBytesHeaderSize + IdTableBytes(WriteAccess::Vertices(mesh)) +
                 IdTableBytes(WriteAccess::Edges(mesh)) +
                 IdTableBytes(WriteAccess::Triangles(mesh));
    size += vertices * (detail::MeshPositionBytes + detail::MeshVertexLinkBytes) +
            mesh.EdgeCount() * detail::MeshEdgeBytes + triangles * detail::MeshTriangleBytes;
    for (uint32 slot = 0; slot < WriteAccess::OverlaySlots; ++slot) {
        const MeshOverlayBase* const overlay = WriteAccess::OverlayAt(attributes, slot);
        size += overlay != nullptr ? OverlayBytes(*overlay, triangles) : 0;
    }

    const detail::MeshLayerCounts layers = CountLayers(attributes);
    size += layers.triangleLayers *
            (detail::MeshLayerHeaderSize + triangles * detail::MeshLayerValueBytes);
    size += layers.vertexLayers *
            (detail::MeshLayerHeaderSize + vertices * detail::MeshLayerValueBytes);
    return size + NamedLayerBytes(mesh);
}

void PutHeader(MeshByteCursor& out, const MeshAttributes& attributes) noexcept {
    uint8 layers = 0;
    layers |= attributes.Normals() != nullptr ? detail::MeshBytesNormals : 0;
    layers |= attributes.Tangents() != nullptr ? detail::MeshBytesTangents : 0;
    layers |= attributes.Colors() != nullptr ? detail::MeshBytesColors : 0;
    layers |= attributes.MaterialIds() != nullptr ? detail::MeshBytesMaterials : 0;
    out.Put(detail::MeshBytesSignature);
    out.Put(HasNamedLayers(attributes) ? detail::MeshBytesNamedVersion : detail::MeshBytesVersion);
    out.Put(static_cast<uint8>(attributes.UvLayerCount()));
    out.Put(layers);
    out.Put(uint16{0});
    out.Put(attributes.GroupLayerCount());
    out.Put(attributes.WeightLayerCount());
    if (HasNamedLayers(attributes)) {
        PutPair(out, attributes.SkinLayerCount(), attributes.MorphLayerCount());
    }
}

void PutElements(MeshByteCursor& out, const DynamicMesh& mesh) noexcept {
    const auto& vertices = WriteAccess::Vertices(mesh);
    const auto& edges = WriteAccess::Edges(mesh);
    PutIdTable(out, vertices);
    PutIdTable(out, edges);
    PutIdTable(out, WriteAccess::Triangles(mesh));
    for (const uint32 vertex : mesh.Vertices()) {
        const Vec3d& position = vertices[vertex].position;
        out.Put(position.x);
        out.Put(position.y);
        out.Put(position.z);
    }

    for (const uint32 vertex : mesh.Vertices()) {
        out.Put(vertices[vertex].firstEdge);
        PutPair(out, vertices[vertex].edgeCount, vertices[vertex].triangleCount);
    }

    for (const uint32 edge : mesh.Edges()) {
        const auto& item = edges[edge];
        PutPair(out, item.vertices[0], item.vertices[1]);
        PutPair(out, item.triangles[0], item.triangles[1]);
        PutPair(out, item.next[0], item.next[1]);
        PutPair(out, item.previous[0], item.previous[1]);
    }

    for (const uint32 triangle : mesh.Triangles()) {
        PutTriple(out, mesh.TriangleVertices(triangle));
        PutTriple(out, mesh.TriangleEdges(triangle));
    }
}

void PutLayers(MeshByteCursor& out, const DynamicMesh& mesh) noexcept {
    const MeshAttributes& attributes = mesh.Attributes();
    for (uint32 slot = 0; slot < WriteAccess::OverlaySlots; ++slot) {
        if (const MeshOverlayBase* const overlay = WriteAccess::OverlayAt(attributes, slot);
            overlay != nullptr) {
            PutOverlay(out, mesh, *overlay);
        }
    }

    for (uint32 slot = 0; slot <= attributes.GroupLayerCount(); ++slot) {
        const MeshTriangleLayer* const layer = WriteAccess::TriangleLayerAt(attributes, slot);
        if (layer == nullptr) {
            continue;
        }

        out.Put(mesh.TriangleCount());
        for (const uint32 triangle : mesh.Triangles()) {
            out.Put(layer->Get(triangle));
        }
    }

    for (uint32 index = 0; index < attributes.WeightLayerCount(); ++index) {
        const MeshVertexLayer& layer = *attributes.WeightLayer(index);
        out.Put(mesh.VertexCount());
        for (const uint32 vertex : mesh.Vertices()) {
            out.Put(layer.Get(vertex));
        }
    }

    const auto putNamed = [&](const auto& layer, const auto& putValue) noexcept {
        out.Put(static_cast<uint32>(layer.Name().ByteCount()));
        out.Put(layer.Name());
        out.Put(mesh.VertexCount());
        for (const uint32 vertex : mesh.Vertices()) {
            putValue(layer.Get(vertex));
        }
    };
    for (uint32 index = 0; index < attributes.SkinLayerCount(); ++index) {
        putNamed(*attributes.SkinLayer(index), [&](const MeshBoneWeights& weights) noexcept {
            const Span<const MeshBoneWeight> items = weights.Items();
            for (usize slot = 0; slot < MeshBoneWeights::MaxCount; ++slot) {
                const MeshBoneWeight item = slot < items.Size() ? items[slot] : MeshBoneWeight();
                out.Put(item.bone);
                out.Put(item.weight);
            }
        });
    }

    for (uint32 index = 0; index < attributes.MorphLayerCount(); ++index) {
        putNamed(*attributes.MorphLayer(index), [&](const Vec3& delta) noexcept {
            out.Put(delta.x);
            out.Put(delta.y);
            out.Put(delta.z);
        });
    }
}

} // namespace

Result<void> WriteDynamicMesh(const DynamicMesh& mesh, Array<uint8>& bytes) noexcept {
    const auto& vertices = WriteAccess::Vertices(mesh);
    const auto& triangles = WriteAccess::Triangles(mesh);
    if (!detail::AreEmptyLayerSlotsAllowed(CountLayers(mesh.Attributes()),
                                           UsedIdLimit(triangles) - mesh.TriangleCount(),
                                           UsedIdLimit(vertices) - mesh.VertexCount())) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    const usize size = MeshBytesSize(mesh);
    if (auto reserved = bytes.TryReserve(size); !reserved) {
        return reserved;
    }

    bytes.Clear();
    // 자리를 앞에서 잡았으므로 실패하지 않는다.
    auto tail = bytes.TryAppendUninitialized(size);
    ROCKS_ASSERT(tail.IsOk());
    MeshByteCursor out(tail.Value());
    PutHeader(out, mesh.Attributes());
    PutElements(out, mesh);
    PutLayers(out, mesh);
    ROCKS_ASSERT(out.IsFull());
    return Result<void>::Success();
}

} // namespace rocks

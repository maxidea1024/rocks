// WriteDynamicMesh가 쓴 byte를 읽는다(Docs/Design/DynamicMesh 6.2절). byte를 믿지 않으므로 값을
// 쓰기 전에 길이와 수를 견준다.
#include "DynamicMeshByteFormat.h"
#include "DynamicMeshStorage.h"

#include <Base/Endian.h>
#include <Core/Encoding/ByteReader.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <DynamicMesh/DynamicMeshBytes.h>
#include <DynamicMesh/DynamicMeshCheck.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>

namespace rocks {
namespace {

using ReadAccess = detail::DynamicMeshAccess;

Result<void> Corrupt() noexcept {
    return Result<void>::Failure(ErrorCode::CorruptData);
}

// 길이를 이미 확인한 byte에서 값을 차례로 꺼낸다.
class MeshValueCursor {
public:
    explicit MeshValueCursor(Span<const uint8> bytes) noexcept : at_(bytes.Data()) {
    }

    uint32 Index() noexcept {
        const uint32 value = LoadLittleEndian<uint32>(at_);
        at_ += sizeof(uint32);
        return value;
    }

    float Float() noexcept {
        return platform::BitCast<float>(Index());
    }

    double Double() noexcept {
        const uint64 value = LoadLittleEndian<uint64>(at_);
        at_ += sizeof(uint64);
        return platform::BitCast<double>(value);
    }

    MeshIndexPair Pair() noexcept {
        const uint32 first = Index();
        return {{first, Index()}};
    }

    MeshIndexTriple Triple() noexcept {
        const uint32 first = Index();
        const uint32 second = Index();
        return {{first, second, Index()}};
    }

private:
    const uint8* at_;
};

// 읽은 번호 표다. mask가 비었으면 limit 미만의 번호를 모두 쓴다.
struct MeshIdSet {
    uint32 limit = 0;
    uint32 count = 0;
    Span<const uint8> mask;

    template <typename Visit>
    void ForEach(Visit&& visit) const noexcept {
        for (uint32 id = 0; id < limit; ++id) {
            if (mask.IsEmpty() || (mask[id / 8] >> (id % 8) & 1) != 0) {
                visit(id);
            }
        }
    }
};

// 표를 읽는다. 맞지 않으면 bytes를 실패로 표시한다.
MeshIdSet ReadIdSet(ByteReader& bytes) noexcept {
    MeshIdSet ids;
    ids.limit = bytes.ReadU32LE();
    ids.count = bytes.ReadU32LE();
    if (ids.limit > SparseArray<uint32>::MaxSlots || ids.count > ids.limit) {
        bytes.MarkFailed();
    }

    if (bytes.Failed() || ids.count == ids.limit) {
        return ids;
    }

    ids.mask = bytes.Take(detail::MeshIdMaskBytes(ids.limit));
    if (bytes.Failed()) {
        return ids;
    }

    usize used = 0;
    for (const uint8 byte : ids.mask) {
        used += platform::PlatformMath::PopCount32(byte);
    }

    // 마지막 번호는 쓰는 번호이고, 그 위의 비트는 0이다. 그래서 마지막 byte의 값은 그 비트 이상이고
    // 두 배보다 작다.
    const uint32 lastBit = 1u << ((ids.limit - 1) % 8);
    const uint32 last = ids.mask[ids.mask.Size() - 1];
    if (used != ids.count || last < lastBit || last >= lastBit * 2) {
        bytes.MarkFailed();
    }

    return ids;
}

struct MeshBytesHeader {
    uint32 uvs = 0;
    uint32 layers = 0;
    uint32 groups = 0;
    uint32 weights = 0;
    uint32 skins = 0;
    uint32 morphs = 0;

    bool Has(uint32 bit) const noexcept {
        return (layers & bit) != 0;
    }
};

Result<MeshBytesHeader> ReadHeader(ByteReader& bytes) noexcept {
    using Read = Result<MeshBytesHeader>;
    const uint32 signature = bytes.ReadU32LE();
    const uint32 version = bytes.ReadU32LE();
    if (bytes.Failed() || signature != detail::MeshBytesSignature) {
        return Read::Failure(ErrorCode::CorruptData);
    }

    const bool named = version == detail::MeshBytesNamedVersion;
    if (version != detail::MeshBytesVersion && !named) {
        return Read::Failure(ErrorCode::Unsupported);
    }

    MeshBytesHeader header;
    header.uvs = bytes.ReadU8();
    header.layers = bytes.ReadU8();
    const uint16 reserved = bytes.ReadU16LE();
    header.groups = bytes.ReadU32LE();
    header.weights = bytes.ReadU32LE();
    if (named) {
        header.skins = bytes.ReadU32LE();
        header.morphs = bytes.ReadU32LE();
        // 이름이 있는 층이 없으면 판 1로 쓴다.
        if (header.skins == 0 && header.morphs == 0) {
            bytes.MarkFailed();
        }
    }

    if (bytes.Failed() || header.uvs > MeshAttributes::MaxUvLayers ||
        (header.layers & ~uint32{detail::MeshBytesAllLayers}) != 0 || reserved != 0) {
        return Read::Failure(ErrorCode::CorruptData);
    }

    return Read::Success(header);
}

struct MeshIdSets {
    MeshIdSet vertices;
    MeshIdSet edges;
    MeshIdSet triangles;
};

template <typename Item>
void PlaceItem(SparseArray<Item>& items, uint32 id, const Item& item) noexcept {
    const bool placed = items.TryEmplaceAt(id, item).IsOk();
    ROCKS_ASSERT(placed);
}

Result<void> ReadElements(ByteReader& bytes, const MeshIdSets& ids, DynamicMesh& mesh) noexcept {
    const Span<const uint8> positions = bytes.Take(ids.vertices.count * detail::MeshPositionBytes);
    const Span<const uint8> links = bytes.Take(ids.vertices.count * detail::MeshVertexLinkBytes);
    const Span<const uint8> edges = bytes.Take(ids.edges.count * detail::MeshEdgeBytes);
    const Span<const uint8> triangles = bytes.Take(ids.triangles.count * detail::MeshTriangleBytes);
    if (bytes.Failed()) {
        return Corrupt();
    }

    if (auto reserved = detail::ToResult(ReadAccess::ReserveLimits(
            mesh, ids.vertices.limit, ids.edges.limit, ids.triangles.limit));
        !reserved) {
        return reserved;
    }

    MeshValueCursor position(positions);
    MeshValueCursor link(links);
    ids.vertices.ForEach([&](uint32 id) noexcept {
        ReadAccess::Vertex vertex;
        vertex.position.x = position.Double();
        vertex.position.y = position.Double();
        vertex.position.z = position.Double();
        vertex.firstEdge = link.Index();
        vertex.edgeCount = link.Index();
        vertex.triangleCount = link.Index();
        PlaceItem(ReadAccess::Vertices(mesh), id, vertex);
    });
    MeshValueCursor edgeValues(edges);
    ids.edges.ForEach([&](uint32 id) noexcept {
        ReadAccess::Edge edge;
        edge.vertices = edgeValues.Pair();
        edge.triangles = edgeValues.Pair();
        for (uint32& next : edge.next) {
            next = edgeValues.Index();
        }

        for (uint32& previous : edge.previous) {
            previous = edgeValues.Index();
        }

        PlaceItem(ReadAccess::Edges(mesh), id, edge);
    });
    MeshValueCursor triangleValues(triangles);
    ids.triangles.ForEach([&](uint32 id) noexcept {
        ReadAccess::Triangle triangle;
        triangle.vertices = triangleValues.Triple();
        triangle.edges = triangleValues.Triple();
        PlaceItem(ReadAccess::Triangles(mesh), id, triangle);
    });
    return Result<void>::Success();
}

// 층의 값이 남은 byte에 들어가고 빈 자리도 정한 양 안인지다. 층을 만들기 전에 본다.
bool HasRoomForLayers(const MeshBytesHeader& header, const MeshIdSets& ids,
                      usize remaining) noexcept {
    detail::MeshLayerCounts layers;
    layers.overlays = header.uvs + (header.Has(detail::MeshBytesNormals) ? 1 : 0) +
                      (header.Has(detail::MeshBytesTangents) ? 1 : 0) +
                      (header.Has(detail::MeshBytesColors) ? 1 : 0);
    layers.triangleLayers =
        uint64{header.groups} + (header.Has(detail::MeshBytesMaterials) ? 1 : 0);
    layers.vertexLayers = header.weights;
    layers.skinLayers = header.skins;
    layers.morphLayers = header.morphs;
    detail::MeshByteBudget budget(remaining);
    budget.Spend(layers.overlays,
                 detail::MeshIdTableSize + uint64{ids.triangles.count} * detail::MeshCornerBytes);
    budget.Spend(layers.triangleLayers,
                 detail::MeshLayerHeaderSize +
                     uint64{ids.triangles.count} * detail::MeshLayerValueBytes);
    budget.Spend(layers.vertexLayers, detail::MeshLayerHeaderSize +
                                          uint64{ids.vertices.count} * detail::MeshLayerValueBytes);
    budget.Spend(layers.skinLayers, detail::MeshNamedLayerHeaderSize +
                                        uint64{ids.vertices.count} * detail::MeshSkinValueBytes);
    budget.Spend(layers.morphLayers, detail::MeshNamedLayerHeaderSize +
                                         uint64{ids.vertices.count} * detail::MeshMorphValueBytes);
    return budget.IsEnough() &&
           detail::AreEmptyLayerSlotsAllowed(layers, ids.triangles.limit - ids.triangles.count,
                                             ids.vertices.limit - ids.vertices.count);
}

Result<void> EnableLayers(const MeshBytesHeader& header, MeshAttributes& attributes) noexcept {
    auto enabled = attributes.SetUvLayerCount(header.uvs);
    if (enabled && header.Has(detail::MeshBytesNormals)) {
        enabled = attributes.EnableNormals();
    }

    if (enabled && header.Has(detail::MeshBytesTangents)) {
        enabled = attributes.EnableTangents();
    }

    if (enabled && header.Has(detail::MeshBytesColors)) {
        enabled = attributes.EnableColors();
    }

    if (enabled && header.Has(detail::MeshBytesMaterials)) {
        enabled = attributes.EnableMaterialIds();
    }

    if (enabled) {
        enabled = attributes.SetGroupLayerCount(header.groups);
    }

    if (enabled) {
        enabled = attributes.SetWeightLayerCount(header.weights);
    }

    return enabled;
}

Result<void> ReadOverlay(ByteReader& bytes, const MeshIdSet& triangles,
                         MeshOverlayBase& overlay) noexcept {
    const uint32 components = ReadAccess::ComponentCount(overlay);
    const MeshIdSet elements = ReadIdSet(bytes);
    const Span<const uint8> links = bytes.Take(elements.count * detail::MeshElementLinkBytes);
    const Span<const uint8> values = bytes.Take(usize{elements.count} * components * sizeof(float));
    const Span<const uint8> corners = bytes.Take(triangles.count * detail::MeshCornerBytes);
    if (bytes.Failed()) {
        return Corrupt();
    }

    if (auto reserved = detail::ToResult(ReadAccess::ReserveElementIds(overlay, elements.limit));
        !reserved) {
        return reserved;
    }

    bool finite = true;
    MeshValueCursor link(links);
    MeshValueCursor value(values);
    elements.ForEach([&](uint32 id) noexcept {
        ReadAccess::Element element;
        element.vertex = link.Index();
        element.useCount = link.Index();
        PlaceItem(ReadAccess::Elements(overlay), id, element);
        float* const target = ReadAccess::Components(overlay, id);
        for (uint32 component = 0; component < components; ++component) {
            target[component] = value.Float();
            finite = finite && math::IsFinite(target[component]);
        }
    });
    if (!finite) {
        return Corrupt();
    }

    MeshValueCursor corner(corners);
    triangles.ForEach([&](uint32 triangle) noexcept {
        ReadAccess::Corners(overlay).Set(triangle, corner.Triple());
    });
    return Result<void>::Success();
}

// 삼각형 층이나 정점 층 하나의 값이다. 수가 요소의 수와 달라도 실패다.
Span<const uint8> TakeLayer(ByteReader& bytes, uint32 count) noexcept {
    if (bytes.ReadU32LE() != count) {
        bytes.MarkFailed();
    }

    return bytes.Take(count * detail::MeshLayerValueBytes);
}

// 이름이 있는 층 하나의 머리를 읽는다. add(이름)이 준 번호가 index여야 한다. 값의 byte를 준다.
template <typename Add>
Result<Span<const uint8>> ReadNamedLayer(ByteReader& bytes, uint32 vertices, usize valueBytes,
                                         uint32 index, const Add& add) noexcept {
    using Read = Result<Span<const uint8>>;
    const uint32 length = bytes.ReadU32LE();
    if (bytes.Failed() || length > MeshAttributes::MaxLayerNameBytes) {
        return Read::Failure(ErrorCode::CorruptData);
    }

    const Span<const uint8> text = bytes.Take(length);
    const StringView name(reinterpret_cast<const char*>(text.Data()), text.Size());
    if (bytes.Failed() || !name.IsValidUtf8()) {
        return Read::Failure(ErrorCode::CorruptData);
    }

    auto added = add(name);
    if (!added) {
        return Read::Failure(added.Error() == ErrorCode::InvalidArgument ? ErrorCode::CorruptData
                                                                         : added.Error());
    }

    // 같은 이름이 또 나오면 앞의 번호를 준다.
    if (added.Value() != index || bytes.ReadU32LE() != vertices) {
        return Read::Failure(ErrorCode::CorruptData);
    }

    const Span<const uint8> values = bytes.Take(usize{vertices} * valueBytes);
    return bytes.Failed() ? Read::Failure(ErrorCode::CorruptData) : Read::Success(values);
}

Result<void> ReadSkinLayer(ByteReader& bytes, const MeshIdSet& vertices, uint32 index,
                           MeshAttributes& attributes) noexcept {
    const auto values =
        ReadNamedLayer(bytes, vertices.count, detail::MeshSkinValueBytes, index,
                       [&](StringView name) noexcept { return attributes.AddSkinLayer(name); });
    if (!values) {
        return Result<void>::Failure(values.Error());
    }

    bool valid = true;
    MeshValueCursor value(values.Value());
    vertices.ForEach([&](uint32 vertex) noexcept {
        MeshBoneWeight items[MeshBoneWeights::MaxCount];
        for (MeshBoneWeight& item : items) {
            const uint32 packed = value.Index();
            item = {static_cast<uint16>(packed & 0xFFFFu), static_cast<uint16>(packed >> 16)};
        }

        // 쓰는 쪽은 맞춘 값만 쓴다. 다시 맞춰서 달라지면 쓴 적이 없는 값이다.
        const MeshBoneWeights weights = MeshBoneWeights::From(items);
        const Span<const MeshBoneWeight> kept = weights.Items();
        for (usize slot = 0; slot < MeshBoneWeights::MaxCount; ++slot) {
            valid = valid && items[slot] == (slot < kept.Size() ? kept[slot] : MeshBoneWeight());
        }

        (void)attributes.SkinLayer(index)->Set(vertex, weights);
    });
    return valid ? Result<void>::Success() : Corrupt();
}

Result<void> ReadMorphLayer(ByteReader& bytes, const MeshIdSet& vertices, uint32 index,
                            MeshAttributes& attributes) noexcept {
    const auto values =
        ReadNamedLayer(bytes, vertices.count, detail::MeshMorphValueBytes, index,
                       [&](StringView name) noexcept { return attributes.AddMorphLayer(name); });
    if (!values) {
        return Result<void>::Failure(values.Error());
    }

    bool valid = true;
    MeshValueCursor value(values.Value());
    vertices.ForEach([&](uint32 vertex) noexcept {
        Vec3 delta;
        delta.x = value.Float();
        delta.y = value.Float();
        delta.z = value.Float();
        // 유한하지 않으면 거부한다.
        valid = attributes.MorphLayer(index)->Set(vertex, delta) == MeshEditStatus::Ok && valid;
    });
    return valid ? Result<void>::Success() : Corrupt();
}

Result<void> ReadLayers(ByteReader& bytes, const MeshIdSets& ids, const MeshBytesHeader& header,
                        MeshAttributes& attributes) noexcept {
    for (uint32 slot = 0; slot < ReadAccess::OverlaySlots; ++slot) {
        MeshOverlayBase* const overlay = ReadAccess::OverlayAt(attributes, slot);
        if (overlay == nullptr) {
            continue;
        }

        if (auto read = ReadOverlay(bytes, ids.triangles, *overlay); !read) {
            return read;
        }
    }

    for (uint32 slot = 0; slot <= attributes.GroupLayerCount(); ++slot) {
        MeshTriangleLayer* const layer = ReadAccess::TriangleLayerAt(attributes, slot);
        if (layer == nullptr) {
            continue;
        }

        const Span<const uint8> values = TakeLayer(bytes, ids.triangles.count);
        if (bytes.Failed()) {
            return Corrupt();
        }

        MeshValueCursor value(values);
        ids.triangles.ForEach([&](uint32 triangle) noexcept {
            ReadAccess::Values(*layer).Set(triangle, value.Index());
        });
    }

    for (uint32 index = 0; index < attributes.WeightLayerCount(); ++index) {
        const Span<const uint8> values = TakeLayer(bytes, ids.vertices.count);
        if (bytes.Failed()) {
            return Corrupt();
        }

        bool finite = true;
        MeshValueCursor value(values);
        ids.vertices.ForEach([&](uint32 vertex) noexcept {
            const float weight = value.Float();
            finite = finite && math::IsFinite(weight);
            ReadAccess::Values(*attributes.WeightLayer(index)).Set(vertex, weight);
        });
        if (!finite) {
            return Corrupt();
        }
    }

    for (uint32 index = 0; index < header.skins; ++index) {
        if (auto read = ReadSkinLayer(bytes, ids.vertices, index, attributes); !read) {
            return read;
        }
    }

    for (uint32 index = 0; index < header.morphs; ++index) {
        if (auto read = ReadMorphLayer(bytes, ids.vertices, index, attributes); !read) {
            return read;
        }
    }

    return bytes.AtEnd() ? Result<void>::Success() : Corrupt();
}

} // namespace

Result<void> ReadDynamicMesh(Span<const uint8> source, DynamicMesh& mesh) noexcept {
    ByteReader bytes(source);
    const auto header = ReadHeader(bytes);
    if (!header) {
        return Result<void>::Failure(header.Error());
    }

    MeshIdSets ids;
    ids.vertices = ReadIdSet(bytes);
    ids.edges = ReadIdSet(bytes);
    ids.triangles = ReadIdSet(bytes);
    DynamicMesh read(mesh.GetAllocator());
    if (auto elements = ReadElements(bytes, ids, read); !elements) {
        return elements;
    }

    if (!HasRoomForLayers(header.Value(), ids, bytes.Remaining())) {
        return Corrupt();
    }

    if (auto enabled = EnableLayers(header.Value(), read.Attributes()); !enabled) {
        return enabled;
    }

    if (auto layers = ReadLayers(bytes, ids, header.Value(), read.Attributes()); !layers) {
        return layers;
    }

    MeshCheckIssue issue;
    auto sound = CheckMesh(read, MeshCheckOptions{}, issue);
    if (!sound) {
        return Result<void>::Failure(sound.Error());
    }

    if (!sound.Value()) {
        return Corrupt();
    }

    mesh = Move(read);
    return Result<void>::Success();
}

} // namespace rocks

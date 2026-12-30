// component 편집 소스의 byte 형식(Docs/Design/Terrain 2.3절 "byte 형식(판 8)").
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Encoding/ByteReader.h>
#include <Core/Encoding/ByteWriter.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Terrain/Edit/TerrainEditDataFormat.h>
#include <Terrain/Grass/TerrainGrassMapFormat.h>
#include <Terrain/TerrainSizing.h>

#include "../TerrainLog.h"

namespace rocks {

namespace {

constexpr usize EditDataMagicSize = 4;
constexpr uint8 EditDataMagic[EditDataMagicSize] = {'T', 'N', 'E', 'D'};

// 평면 마커 bit다(edit layer: height alpha 있음, 칠 layer: alpha 있음).
constexpr uint8 EditPlaneHasAlpha = 1u << 0;
constexpr uint8 EditPlaneKnownFlags = EditPlaneHasAlpha;

// 이웃 줄마다 소스 지형 GUID를 적기 시작한 판이다.
constexpr uint16 EditNeighborGuidVersion = 3;

// 끝에 grass map을 적기 시작한 판이다.
constexpr uint16 EditGrassMapVersion = 4;

// 끝에 적용한 패치를 적기 시작한 판이다.
constexpr uint16 EditAppliedPatchVersion = 5;

// grass map 뒤에 충돌 map을 적기 시작한 판이다.
constexpr uint16 EditCollisionMapVersion = 6;

// 앞에 주인(지형 GUID와 sectionBase)을 적기 시작한 판이다.
constexpr uint16 EditOwnerVersion = 7;

// 끝에 스크립트 brush의 결과를 적기 시작한 판이다.
constexpr uint16 EditBrushStageVersion = 8;

// 충돌 map의 마커 bit다.
constexpr uint8 EditCollisionHasOffsets = 1u << 0;
constexpr uint8 EditCollisionHasNumbers = 1u << 1;
constexpr uint8 EditCollisionKnownFlags = EditCollisionHasOffsets | EditCollisionHasNumbers;

// 패치 행 마커 bit다(로드되지 않은 레벨의 패치가 빠짐).
constexpr uint8 EditPatchMissing = 1u << 0;
constexpr uint8 EditPatchKnownFlags = EditPatchMissing;

// brush 결과 행의 마커 bit다. 평면이 없으면 입력과 같은 결과다.
constexpr uint8 EditStageOldHeightInput = 1u << 0;
constexpr uint8 EditStageOldWeightInput = 1u << 1;
constexpr uint8 EditStageHasHeights = 1u << 2;
constexpr uint8 EditStageOldHeightState = 1u << 3;
constexpr uint8 EditStageOldWeightState = 1u << 4;
constexpr uint8 EditStageKnownFlags = EditStageOldHeightInput | EditStageOldWeightInput |
                                      EditStageHasHeights | EditStageOldHeightState |
                                      EditStageOldWeightState;
constexpr uint8 EditStageHasWeights = 1u << 0;

bool EditDataCountFits(usize count) noexcept {
    return count <= static_cast<usize>(NumericLimits<uint32>::Max());
}

void WriteEditDataGuid(ByteWriter& writer, const Guid& value) noexcept {
    writer.WriteU64LE(value.high);
    writer.WriteU64LE(value.low);
}

Guid ReadEditDataGuid(ByteReader& reader) noexcept {
    Guid value;
    value.high = reader.ReadU64LE();
    value.low = reader.ReadU64LE();
    return value;
}

void WriteEditPlane16(ByteWriter& writer, const Array<uint16>& plane) noexcept {
    for (const uint16 value : plane) {
        writer.WriteU16LE(value);
    }
}

void WriteEditPlane8(ByteWriter& writer, const Array<uint8>& plane) noexcept {
    writer.WriteBytes(plane.View());
}

// count개의 uint16을 plane에 읽는다. 모자라면 CorruptData, 할당 실패는 OutOfMemory다.
Result<void> ReadEditPlane16(ByteReader& reader, usize count, Array<uint16>& plane) noexcept {
    if (!reader.CanRead(count * sizeof(uint16))) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (auto resized = plane.TryResize(count); !resized) {
        return resized;
    }

    for (usize index = 0; index < count; ++index) {
        plane[index] = reader.ReadU16LE();
    }

    return Result<void>::Success();
}

Result<void> ReadEditPlane8(ByteReader& reader, usize count, Array<uint8>& plane) noexcept {
    if (!reader.CanRead(count)) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (auto resized = plane.TryResize(count); !resized) {
        return resized;
    }

    reader.ReadInto(plane.View());
    return Result<void>::Success();
}

// 평면 마커 byte를 읽는다. 알 수 없는 bit가 있으면 CorruptData다.
Result<bool> ReadEditPlaneFlags(ByteReader& reader) noexcept {
    const uint8 flags = reader.ReadU8();
    if (reader.Failed() || (flags & ~EditPlaneKnownFlags) != 0) {
        return Result<bool>::Failure(ErrorCode::CorruptData);
    }

    return Result<bool>::Success((flags & EditPlaneHasAlpha) != 0);
}

Result<void> ReadEditLayerWeights(ByteReader& reader, usize vertexCount,
                                  TerrainEditLayerData& layer) noexcept {
    const uint32 count = reader.ReadU32LE();
    for (uint32 index = 0; index < count && !reader.Failed(); ++index) {
        TerrainEditLayerWeights entry;
        entry.layerInfo.value = ReadEditDataGuid(reader);
        auto hasAlpha = ReadEditPlaneFlags(reader);
        if (!hasAlpha) {
            return Result<void>::Failure(hasAlpha.Error());
        }

        if (auto read = ReadEditPlane8(reader, vertexCount, entry.weights); !read) {
            return read;
        }

        if (hasAlpha.Value()) {
            if (auto read = ReadEditPlane16(reader, vertexCount, entry.alpha); !read) {
                return read;
            }
        }

        if (auto pushed = layer.weights.TryPushBack(Move(entry)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> ReadEditLayers(ByteReader& reader, usize vertexCount,
                            TerrainComponentEditData& data) noexcept {
    const uint32 count = reader.ReadU32LE();
    for (uint32 index = 0; index < count && !reader.Failed(); ++index) {
        TerrainEditLayerData layer;
        layer.layerGuid = ReadEditDataGuid(reader);
        auto hasAlpha = ReadEditPlaneFlags(reader);
        if (!hasAlpha) {
            return Result<void>::Failure(hasAlpha.Error());
        }

        if (auto read = ReadEditPlane16(reader, vertexCount, layer.heights); !read) {
            return read;
        }

        if (hasAlpha.Value()) {
            if (auto read = ReadEditPlane16(reader, vertexCount, layer.heightAlpha); !read) {
                return read;
            }
        }

        if (auto read = ReadEditLayerWeights(reader, vertexCount, layer); !read) {
            return read;
        }

        if (auto pushed = data.layers.TryPushBack(Move(layer)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> ReadEditMerged(ByteReader& reader, usize vertexCount,
                            TerrainMergedData& merged) noexcept {
    if (auto read = ReadEditPlane16(reader, vertexCount, merged.heights); !read) {
        return read;
    }

    if (auto read = ReadEditPlane8(reader, vertexCount, merged.normalX); !read) {
        return read;
    }

    if (auto read = ReadEditPlane8(reader, vertexCount, merged.normalY); !read) {
        return read;
    }

    const uint32 count = reader.ReadU32LE();
    for (uint32 index = 0; index < count && !reader.Failed(); ++index) {
        TerrainMergedWeights entry;
        entry.layerInfo.value = ReadEditDataGuid(reader);
        if (auto read = ReadEditPlane8(reader, vertexCount, entry.weights); !read) {
            return read;
        }

        if (auto pushed = merged.weights.TryPushBack(Move(entry)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> ReadEditNeighbors(ByteReader& reader, uint16 version, int32 componentSizeQuads,
                               TerrainNeighborEdges& edges) noexcept {
    const uint8 mask = reader.ReadU8();
    for (usize direction = 0; direction < TerrainNeighborEdges::DirectionCount; ++direction) {
        if ((mask & (1u << direction)) == 0) {
            continue;
        }

        TerrainNeighborEdge& edge = edges.directions[direction];
        if (version >= EditNeighborGuidVersion) {
            edge.terrainGuid = ReadEditDataGuid(reader);
        }

        const usize length = TerrainNeighborEdges::EdgeLength(direction, componentSizeQuads);
        if (auto read = ReadEditPlane16(reader, length, edge.heights); !read) {
            return read;
        }
    }

    return Result<void>::Success();
}

// 충돌 map의 byte다: 마커, 차이, 물리 머티리얼 목록, 번호. map이 null이면 아무것도 적지 않는다.
Result<void> WriteCollisionMap(const TerrainCollisionMap* map, Array<uint8>& output) noexcept {
    if (map == nullptr) {
        return Result<void>::Success();
    }

    ByteWriter writer(output);
    const bool hasOffsets = map->HeightOffsets().Size() != 0;
    const bool hasNumbers = map->MaterialNumbers().Size() != 0;
    writer.WriteU8(static_cast<uint8>((hasOffsets ? EditCollisionHasOffsets : 0u) |
                                      (hasNumbers ? EditCollisionHasNumbers : 0u)));
    for (const int16 offset : map->HeightOffsets()) {
        writer.WriteU16LE(static_cast<uint16>(offset));
    }

    if (hasNumbers) {
        writer.WriteU32LE(static_cast<uint32>(map->Materials().Size()));
        for (const AssetId& material : map->Materials()) {
            WriteEditDataGuid(writer, material.value);
        }

        writer.WriteBytes(map->MaterialNumbers());
    }

    return writer.Status();
}

// bytes 전체를 충돌 map 하나로 읽는다. 빈 bytes는 null이다. 오류: 어긋난 값 CorruptData, 할당 실패.
Result<SharedPtr<const TerrainCollisionMap>> ReadCollisionMap(Span<const uint8> bytes,
                                                              int32 componentSizeQuads) noexcept {
    using MapResult = Result<SharedPtr<const TerrainCollisionMap>>;
    if (bytes.Size() == 0) {
        return MapResult::Success(SharedPtr<const TerrainCollisionMap>{});
    }

    ByteReader reader(bytes);
    const uint8 flags = reader.ReadU8();
    if ((flags & ~EditCollisionKnownFlags) != 0 || flags == 0) {
        return MapResult::Failure(ErrorCode::CorruptData);
    }

    const usize side = static_cast<usize>(componentSizeQuads) + 1;
    const usize vertices = side * side;
    Array<int16> offsets(TerrainAllocator());
    if ((flags & EditCollisionHasOffsets) != 0) {
        if (!reader.CanRead(vertices * sizeof(uint16))) {
            return MapResult::Failure(ErrorCode::CorruptData);
        }

        if (auto sized = offsets.TryResize(vertices); !sized) {
            return MapResult::Failure(sized.Error());
        }

        for (int16& offset : offsets) {
            offset = static_cast<int16>(reader.ReadU16LE());
        }
    }

    Array<AssetId> materials(TerrainAllocator());
    Array<uint8> numbers(TerrainAllocator());
    if ((flags & EditCollisionHasNumbers) != 0) {
        const uint32 count = reader.ReadU32LE();
        if (reader.Failed() || count == 0 || count > TerrainCollisionMaxOutputMaterials) {
            return MapResult::Failure(ErrorCode::CorruptData);
        }

        for (uint32 index = 0; index < count; ++index) {
            if (auto added = materials.TryPushBack(AssetId{ReadEditDataGuid(reader)}); !added) {
                return MapResult::Failure(added.Error());
            }
        }

        if (auto read = ReadEditPlane8(reader, vertices, numbers); !read) {
            return MapResult::Failure(read.Error());
        }
    }

    if (reader.Failed() || !reader.AtEnd()) {
        return MapResult::Failure(ErrorCode::CorruptData);
    }

    auto map = TerrainCollisionMap::TryCreate(componentSizeQuads, Move(offsets), Move(numbers),
                                              Move(materials));
    return map || map.Error() == ErrorCode::OutOfMemory
               ? Move(map)
               : MapResult::Failure(ErrorCode::CorruptData);
}

// grass map이 없으면 0 한 byte, 있으면 1과 생성 키, 자리의 해시, map의 byte 수, map, 충돌 map의
// byte 수, 충돌 map이다.
Result<void> WriteEditGrass(ByteWriter& writer, const TerrainStoredGrassMap& grass,
                            const Array<uint8>& mapBytes,
                            const Array<uint8>& collisionBytes) noexcept {
    writer.WriteU8(grass.map ? uint8{1} : uint8{0});
    if (grass.map) {
        writer.WriteBytes(Span<const uint8>(grass.key.bytes));
        writer.WriteBytes(Span<const uint8>(grass.placement.bytes));
        writer.WriteU32LE(static_cast<uint32>(mapBytes.Size()));
        writer.WriteBytes(mapBytes.View());
        writer.WriteU32LE(static_cast<uint32>(collisionBytes.Size()));
        writer.WriteBytes(collisionBytes.View());
    }

    return writer.Status();
}

// 안의 grass map이나 충돌 map만 읽을 수 없으면 둘 다 없음으로 읽고 알린다: 다시 만들 수 있는 값이
// 손으로 만든 높이와 weight를 막지 않는다. 바깥의 길이가 어긋난 것은 손상이다.
Result<void> ReadEditGrass(ByteReader& reader, uint16 version, int32 componentSizeQuads,
                           TerrainStoredGrassMap& grass) noexcept {
    const uint8 present = reader.ReadU8();
    if (reader.Failed() || present > 1) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (present == 0) {
        return Result<void>::Success();
    }

    const Span<const uint8> key = reader.Take(ContentHash::Bytes);
    const Span<const uint8> placement = reader.Take(ContentHash::Bytes);
    const uint32 size = reader.ReadU32LE();
    const Span<const uint8> mapBytes = reader.Take(size);
    const uint32 collisionSize = version >= EditCollisionMapVersion ? reader.ReadU32LE() : 0;
    const Span<const uint8> collisionBytes = reader.Take(collisionSize);
    if (reader.Failed()) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    auto map = TerrainGrassMapFormat::TryRead(mapBytes);
    if (!map && map.Error() == ErrorCode::OutOfMemory) {
        return Result<void>::Failure(map.Error());
    }

    auto collision = ReadCollisionMap(collisionBytes, componentSizeQuads);
    if (!collision && collision.Error() == ErrorCode::OutOfMemory) {
        return Result<void>::Failure(collision.Error());
    }

    const bool usable = map && map.Value()->ComponentSizeQuads() == componentSizeQuads && collision;
    if (!usable) {
        Log::Warning(terrain::LogTerrain,
                     "The stored grass map of a terrain component could not be read and has to be "
                     "built again: {Error}",
                     ErrorCodeName(map ? ErrorCode::CorruptData : map.Error()));
        return Result<void>::Success();
    }

    for (usize index = 0; index < ContentHash::Bytes; ++index) {
        grass.key.bytes[index] = key[index];
        grass.placement.bytes[index] = placement[index];
    }

    grass.map = Move(map.Value());
    grass.collision = Move(collision.Value());
    return Result<void>::Success();
}

void WriteEditPatches(ByteWriter& writer, const Array<TerrainAppliedPatch>& patches) noexcept {
    writer.WriteU32LE(static_cast<uint32>(patches.Size()));
    for (const TerrainAppliedPatch& patch : patches) {
        WriteEditDataGuid(writer, patch.key);
        WriteEditDataGuid(writer, patch.layer);
        WriteEditDataGuid(writer, patch.level.value);
        WriteEditDataGuid(writer, patch.levelInstance);
        writer.WriteU8(patch.missing ? EditPatchMissing : uint8{0});
        writer.WriteBytes(Span<const uint8>(patch.heightState.bytes));
        writer.WriteBytes(Span<const uint8>(patch.weightState.bytes));
    }
}

Result<void> ReadEditPatches(ByteReader& reader, Array<TerrainAppliedPatch>& patches) noexcept {
    const uint32 count = reader.ReadU32LE();
    for (uint32 index = 0; index < count && !reader.Failed(); ++index) {
        TerrainAppliedPatch patch;
        patch.key = ReadEditDataGuid(reader);
        patch.layer = ReadEditDataGuid(reader);
        patch.level.value = ReadEditDataGuid(reader);
        patch.levelInstance = ReadEditDataGuid(reader);
        const uint8 flags = reader.ReadU8();
        reader.ReadInto(Span<uint8>(patch.heightState.bytes));
        reader.ReadInto(Span<uint8>(patch.weightState.bytes));
        if (reader.Failed() || (flags & ~EditPatchKnownFlags) != 0) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        patch.missing = (flags & EditPatchMissing) != 0;
        if (auto added = patches.TryPushBack(patch); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

ContentHash ReadEditDataHash(ByteReader& reader) noexcept {
    ContentHash hash;
    reader.ReadInto(Span<uint8>(hash.bytes));
    return hash;
}

// 낡은 종류를 비트 둘로 적는다.
uint8 EditStageStaleFlags(TerrainMergeKind kinds, uint8 heights, uint8 weights) noexcept {
    const uint8 first = HasTerrainMergeKind(kinds, TerrainMergeKind::Heightmap) ? heights : 0;
    const uint8 second = HasTerrainMergeKind(kinds, TerrainMergeKind::Weightmap) ? weights : 0;
    return static_cast<uint8>(first | second);
}

TerrainMergeKind EditStageStaleKinds(uint8 flags, uint8 heights, uint8 weights) noexcept {
    const TerrainMergeKind first =
        (flags & heights) != 0 ? TerrainMergeKind::Heightmap : TerrainMergeKind::None;
    const TerrainMergeKind second =
        (flags & weights) != 0 ? TerrainMergeKind::Weightmap : TerrainMergeKind::None;
    return first | second;
}

uint8 EditStageFlags(const TerrainBrushStageData& stage) noexcept {
    const uint8 plane = stage.heights.IsEmpty() ? uint8{0} : EditStageHasHeights;
    const uint8 inputs =
        EditStageStaleFlags(stage.staleInputs, EditStageOldHeightInput, EditStageOldWeightInput);
    const uint8 states =
        EditStageStaleFlags(stage.staleStates, EditStageOldHeightState, EditStageOldWeightState);
    return static_cast<uint8>(plane | inputs | states);
}

void WriteEditBrushStages(ByteWriter& writer, const Array<TerrainBrushStageData>& stages) noexcept {
    writer.WriteU32LE(static_cast<uint32>(stages.Size()));
    for (const TerrainBrushStageData& stage : stages) {
        WriteEditDataGuid(writer, stage.layer);
        writer.WriteU8(EditStageFlags(stage));
        writer.WriteBytes(Span<const uint8>(stage.heightState.bytes));
        writer.WriteBytes(Span<const uint8>(stage.weightState.bytes));
        writer.WriteBytes(Span<const uint8>(stage.heightInput.bytes));
        WriteEditPlane16(writer, stage.heights);
        writer.WriteU32LE(static_cast<uint32>(stage.weights.Size()));
        for (const TerrainBrushStageWeights& entry : stage.weights) {
            WriteEditDataGuid(writer, entry.layerInfo.value);
            writer.WriteU8(entry.weights.IsEmpty() ? uint8{0} : EditStageHasWeights);
            writer.WriteBytes(Span<const uint8>(entry.input.bytes));
            WriteEditPlane8(writer, entry.weights);
        }
    }
}

Result<void> ReadEditStageWeights(ByteReader& reader, usize vertexCount,
                                  TerrainBrushStageData& stage) noexcept {
    const uint32 count = reader.ReadU32LE();
    for (uint32 index = 0; index < count && !reader.Failed(); ++index) {
        TerrainBrushStageWeights entry;
        entry.layerInfo.value = ReadEditDataGuid(reader);
        const uint8 flags = reader.ReadU8();
        entry.input = ReadEditDataHash(reader);
        if (reader.Failed() || flags > EditStageHasWeights) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        if (flags != 0) {
            if (auto read = ReadEditPlane8(reader, vertexCount, entry.weights); !read) {
                return read;
            }
        }

        if (auto added = stage.weights.TryPushBack(Move(entry)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> ReadEditBrushStages(ByteReader& reader, usize vertexCount,
                                 Array<TerrainBrushStageData>& stages) noexcept {
    const uint32 count = reader.ReadU32LE();
    for (uint32 index = 0; index < count && !reader.Failed(); ++index) {
        TerrainBrushStageData stage;
        stage.layer = ReadEditDataGuid(reader);
        const uint8 flags = reader.ReadU8();
        stage.heightState = ReadEditDataHash(reader);
        stage.weightState = ReadEditDataHash(reader);
        stage.heightInput = ReadEditDataHash(reader);
        if (reader.Failed() || (flags & ~EditStageKnownFlags) != 0) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        stage.staleInputs =
            EditStageStaleKinds(flags, EditStageOldHeightInput, EditStageOldWeightInput);
        stage.staleStates =
            EditStageStaleKinds(flags, EditStageOldHeightState, EditStageOldWeightState);
        if ((flags & EditStageHasHeights) != 0) {
            if (auto read = ReadEditPlane16(reader, vertexCount, stage.heights); !read) {
                return read;
            }
        }

        if (auto read = ReadEditStageWeights(reader, vertexCount, stage); !read) {
            return read;
        }

        if (auto added = stages.TryPushBack(Move(stage)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 편집 소스의 앞부분이다.
struct EditDataHeader {
    uint16 version = 0;
    TerrainMergeKind pending = TerrainMergeKind::None;
    int32 componentSizeQuads = 0;
    TerrainEditDataOwner owner;
};

// 앞부분을 읽고 검사한다. 앞선 판에는 주인이 없다(빈 값).
Result<EditDataHeader> ReadEditHeader(ByteReader& reader) noexcept {
    using HeaderResult = Result<EditDataHeader>;
    const Span<const uint8> magic = reader.Take(EditDataMagicSize);
    if (reader.Failed()) {
        return HeaderResult::Failure(ErrorCode::CorruptData);
    }

    for (usize index = 0; index < EditDataMagicSize; ++index) {
        if (magic[index] != EditDataMagic[index]) {
            return HeaderResult::Failure(ErrorCode::CorruptData);
        }
    }

    EditDataHeader header;
    header.version = reader.ReadU16LE();
    const uint16 pending = reader.ReadU16LE();
    header.componentSizeQuads = static_cast<int32>(reader.ReadU32LE());
    if (reader.Failed() || header.version == 0) {
        return HeaderResult::Failure(ErrorCode::CorruptData);
    }

    if (header.version > TerrainEditDataFormat::Version) {
        return HeaderResult::Failure(ErrorCode::Unsupported);
    }

    if (!IsKnownTerrainMergeKind(pending) ||
        !TerrainSizing::IsValidComponentSizeQuads(header.componentSizeQuads)) {
        return HeaderResult::Failure(ErrorCode::CorruptData);
    }

    header.pending = static_cast<TerrainMergeKind>(pending);
    if (header.version >= EditOwnerVersion) {
        header.owner.terrainGuid = ReadEditDataGuid(reader);
        header.owner.sectionBase.x = static_cast<int32>(reader.ReadU32LE());
        header.owner.sectionBase.y = static_cast<int32>(reader.ReadU32LE());
        if (reader.Failed()) {
            return HeaderResult::Failure(ErrorCode::CorruptData);
        }
    }

    return HeaderResult::Success(header);
}

} // namespace

Result<void> TerrainEditDataFormat::TryWrite(const TerrainComponentEditData& data,
                                             Array<uint8>& output, TerrainMergeKind pending,
                                             const TerrainEditDataOwner& owner) noexcept {
    const uint16 pendingBits = static_cast<uint16>(data.merged.pending | pending);
    if (!IsKnownTerrainMergeKind(pendingBits)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto valid = data.Validate(); !valid) {
        return valid;
    }

    // 모든 수를 쓰기 전에 검사해 실패해도 output이 그대로 남게 한다.
    if (!EditDataCountFits(data.layers.Size()) || !EditDataCountFits(data.merged.weights.Size()) ||
        !EditDataCountFits(data.merged.patches.Size()) ||
        !EditDataCountFits(data.merged.brushStages.Size())) {
        return Result<void>::Failure(ErrorCode::Overflow);
    }

    for (const TerrainBrushStageData& stage : data.merged.brushStages) {
        if (!EditDataCountFits(stage.weights.Size())) {
            return Result<void>::Failure(ErrorCode::Overflow);
        }
    }

    for (const TerrainEditLayerData& layer : data.layers) {
        if (!EditDataCountFits(layer.weights.Size())) {
            return Result<void>::Failure(ErrorCode::Overflow);
        }
    }

    Array<uint8> grassBytes(TerrainAllocator());
    if (data.grass.map) {
        if (auto written = TerrainGrassMapFormat::TryWrite(*data.grass.map, grassBytes); !written) {
            return written;
        }

        if (!EditDataCountFits(grassBytes.Size())) {
            return Result<void>::Failure(ErrorCode::Overflow);
        }
    }

    // component 하나의 충돌 map은 크기가 정해져 있어 uint32를 넘지 않는다.
    Array<uint8> collisionBytes(TerrainAllocator());
    if (auto written = WriteCollisionMap(data.grass.collision.Get(), collisionBytes); !written) {
        return written;
    }

    ByteWriter writer(output);
    writer.WriteBytes(Span<const uint8>(EditDataMagic));
    writer.WriteU16LE(Version);
    writer.WriteU16LE(pendingBits);
    writer.WriteU32LE(static_cast<uint32>(data.componentSizeQuads));
    WriteEditDataGuid(writer, owner.terrainGuid);
    writer.WriteU32LE(static_cast<uint32>(owner.sectionBase.x));
    writer.WriteU32LE(static_cast<uint32>(owner.sectionBase.y));
    writer.WriteU32LE(static_cast<uint32>(data.layers.Size()));
    for (const TerrainEditLayerData& layer : data.layers) {
        WriteEditDataGuid(writer, layer.layerGuid);
        const bool hasHeightAlpha = !layer.heightAlpha.IsEmpty();
        writer.WriteU8(hasHeightAlpha ? EditPlaneHasAlpha : uint8{0});
        WriteEditPlane16(writer, layer.heights);
        if (hasHeightAlpha) {
            WriteEditPlane16(writer, layer.heightAlpha);
        }

        writer.WriteU32LE(static_cast<uint32>(layer.weights.Size()));
        for (const TerrainEditLayerWeights& entry : layer.weights) {
            WriteEditDataGuid(writer, entry.layerInfo.value);
            const bool hasAlpha = !entry.alpha.IsEmpty();
            writer.WriteU8(hasAlpha ? EditPlaneHasAlpha : uint8{0});
            WriteEditPlane8(writer, entry.weights);
            if (hasAlpha) {
                WriteEditPlane16(writer, entry.alpha);
            }
        }
    }

    WriteEditPlane16(writer, data.merged.heights);
    WriteEditPlane8(writer, data.merged.normalX);
    WriteEditPlane8(writer, data.merged.normalY);
    writer.WriteU32LE(static_cast<uint32>(data.merged.weights.Size()));
    for (const TerrainMergedWeights& entry : data.merged.weights) {
        WriteEditDataGuid(writer, entry.layerInfo.value);
        WriteEditPlane8(writer, entry.weights);
    }

    uint8 mask = 0;
    for (usize direction = 0; direction < TerrainNeighborEdges::DirectionCount; ++direction) {
        if (!data.neighborEdges.directions[direction].IsEmpty()) {
            mask = static_cast<uint8>(mask | (1u << direction));
        }
    }

    writer.WriteU8(mask);
    for (const TerrainNeighborEdge& edge : data.neighborEdges.directions) {
        if (!edge.IsEmpty()) {
            WriteEditDataGuid(writer, edge.terrainGuid);
            WriteEditPlane16(writer, edge.heights);
        }
    }

    if (auto written = WriteEditGrass(writer, data.grass, grassBytes, collisionBytes); !written) {
        return written;
    }

    WriteEditPatches(writer, data.merged.patches);
    WriteEditBrushStages(writer, data.merged.brushStages);
    return writer.Status();
}

Result<TerrainComponentEditData> TerrainEditDataFormat::TryRead(Span<const uint8> bytes) noexcept {
    using ReadResult = Result<TerrainComponentEditData>;
    ByteReader reader(bytes);
    auto header = ReadEditHeader(reader);
    if (!header) {
        return ReadResult::Failure(header.Error());
    }

    const uint16 version = header.Value().version;
    const int32 componentSizeQuads = header.Value().componentSizeQuads;
    TerrainComponentEditData data;
    data.componentSizeQuads = componentSizeQuads;
    const usize vertexCount = data.VertexCount();
    if (auto read = ReadEditLayers(reader, vertexCount, data); !read) {
        return ReadResult::Failure(read.Error());
    }

    if (auto read = ReadEditMerged(reader, vertexCount, data.merged); !read) {
        return ReadResult::Failure(read.Error());
    }

    if (auto read = ReadEditNeighbors(reader, version, componentSizeQuads, data.neighborEdges);
        !read) {
        return ReadResult::Failure(read.Error());
    }

    if (version >= EditGrassMapVersion) {
        if (auto read = ReadEditGrass(reader, version, componentSizeQuads, data.grass); !read) {
            return ReadResult::Failure(read.Error());
        }
    }

    if (version >= EditAppliedPatchVersion) {
        if (auto read = ReadEditPatches(reader, data.merged.patches); !read) {
            return ReadResult::Failure(read.Error());
        }
    }

    if (version >= EditBrushStageVersion) {
        if (auto read = ReadEditBrushStages(reader, vertexCount, data.merged.brushStages); !read) {
            return ReadResult::Failure(read.Error());
        }
    }

    if (reader.Failed() || !reader.AtEnd()) {
        return ReadResult::Failure(ErrorCode::CorruptData);
    }

    data.merged.pending = header.Value().pending;
    // 길이는 위에서 맞췄으므로 남는 위반은 null·겹친 GUID·layerInfo다. 겹침 검사의 할당 실패는
    // 데이터 손상이 아니므로 OutOfMemory 그대로 낸다.
    if (auto valid = data.Validate(); !valid) {
        return ReadResult::Failure(valid.Error() == ErrorCode::OutOfMemory
                                       ? ErrorCode::OutOfMemory
                                       : ErrorCode::CorruptData);
    }

    return ReadResult::Success(Move(data));
}

Result<TerrainEditDataHeader>
TerrainEditDataFormat::TryReadHeader(Span<const uint8> bytes) noexcept {
    using HeaderResult = Result<TerrainEditDataHeader>;
    ByteReader reader(bytes);
    auto header = ReadEditHeader(reader);
    return header ? HeaderResult::Success(TerrainEditDataHeader{header.Value().componentSizeQuads,
                                                                header.Value().owner})
                  : HeaderResult::Failure(header.Error());
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

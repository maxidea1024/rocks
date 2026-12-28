// 지형 충돌 데이터의 byte 형식(Docs/Design/Terrain 4.6절 1).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainBodyMaterialBytes.h"

#include <Core/Encoding/ByteReader.h>
#include <Core/Encoding/ByteWriter.h>
#include <Core/Move.h>
#include <Terrain/Components/TerrainCollisionDataFormat.h>
#include <World/Physics/HeightfieldData.h>

namespace rocks {

namespace {

constexpr usize CollisionDataMagicSize = 4;
constexpr uint8 CollisionDataMagic[CollisionDataMagicSize] = {'T', 'N', 'C', 'D'};
constexpr uint16 CollisionDataReserved = 0;

// 마커 bit다(우세 layer 평면 있음).
constexpr uint8 CollisionDataHasDominantLayers = 1u << 0;
constexpr uint8 CollisionDataKnownFlags = CollisionDataHasDominantLayers;

// 끝에 머티리얼 출력의 번호와 충돌 map의 해시를 적기 시작한 판이다.
constexpr uint16 CollisionDataOutputVersion = 2;

usize CollisionDataVertexCount(int32 sizeQuads) noexcept {
    const usize side = static_cast<usize>(sizeQuads) + 1;
    return side * side;
}

void WriteCollisionGuid(ByteWriter& writer, const Guid& value) noexcept {
    writer.WriteU64LE(value.high);
    writer.WriteU64LE(value.low);
}

Guid ReadCollisionGuid(ByteReader& reader) noexcept {
    Guid value;
    value.high = reader.ReadU64LE();
    value.low = reader.ReadU64LE();
    return value;
}

void WriteCollisionVector(ByteWriter& writer, const Vec3d& value) noexcept {
    writer.WriteF64LE(value.x);
    writer.WriteF64LE(value.y);
    writer.WriteF64LE(value.z);
}

Vec3d ReadCollisionVector(ByteReader& reader) noexcept {
    Vec3d value;
    value.x = reader.ReadF64LE();
    value.y = reader.ReadF64LE();
    value.z = reader.ReadF64LE();
    return value;
}

void WriteCollisionPlane16(ByteWriter& writer, const Array<uint16>& plane) noexcept {
    for (const uint16 value : plane) {
        writer.WriteU16LE(value);
    }
}

// count개의 uint16을 plane에 읽는다. 모자라면 CorruptData, 할당 실패는 OutOfMemory다.
Result<void> ReadCollisionPlane16(ByteReader& reader, usize count, Array<uint16>& plane) noexcept {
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

Result<void> ReadCollisionPlane8(ByteReader& reader, usize count, Array<uint8>& plane) noexcept {
    if (!reader.CanRead(count)) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (auto resized = plane.TryResize(count); !resized) {
        return resized;
    }

    reader.ReadInto(plane.View());
    return Result<void>::Success();
}

// 크기·테이블·평면을 읽는다(마커·판 다음부터 끝 전까지).
Result<void> ReadCollisionBody(ByteReader& reader, TerrainCollisionData& data) noexcept {
    data.collisionSizeQuads = static_cast<int32>(reader.ReadU32LE());
    data.collisionScale = reader.ReadF32LE();
    data.simpleCollisionSizeQuads = static_cast<int32>(reader.ReadU32LE());
    data.cachedLocalBox.min = ReadCollisionVector(reader);
    data.cachedLocalBox.max = ReadCollisionVector(reader);
    // 크기를 먼저 막아야 손상 byte가 큰 할당을 부르지 않는다(나머지는 Validate가 본다).
    const int32 maxSizeQuads = static_cast<int32>(HeightfieldMaxSampleCount) - 1;
    if (reader.Failed() || data.collisionSizeQuads < 1 || data.collisionSizeQuads > maxSizeQuads ||
        data.simpleCollisionSizeQuads < 0 ||
        data.simpleCollisionSizeQuads >= data.collisionSizeQuads) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    const uint32 layerCount = reader.ReadU32LE();
    if (reader.Failed() || layerCount > TerrainCollisionMaxLayerInfos) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (auto reserved = data.componentLayerInfos.TryReserve(layerCount); !reserved) {
        return reserved;
    }

    for (uint32 index = 0; index < layerCount; ++index) {
        AssetId layerInfo;
        layerInfo.value = ReadCollisionGuid(reader);
        // 용량을 앞에서 잡았으므로 실패하지 않는다.
        (void)data.componentLayerInfos.TryPushBack(layerInfo);
    }

    const uint8 flags = reader.ReadU8();
    if (reader.Failed() || (flags & ~CollisionDataKnownFlags) != 0) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    const bool hasDominant = (flags & CollisionDataHasDominantLayers) != 0;
    const usize vertices = CollisionDataVertexCount(data.collisionSizeQuads);
    const usize simpleVertices = data.simpleCollisionSizeQuads > 0
                                     ? CollisionDataVertexCount(data.simpleCollisionSizeQuads)
                                     : 0;
    if (auto read = ReadCollisionPlane16(reader, vertices, data.heights); !read) {
        return read;
    }

    if (hasDominant) {
        if (auto read = ReadCollisionPlane8(reader, vertices, data.dominantLayers); !read) {
            return read;
        }
    }

    if (auto read = ReadCollisionPlane16(reader, simpleVertices, data.simpleHeights); !read) {
        return read;
    }

    if (hasDominant) {
        if (auto read = ReadCollisionPlane8(reader, simpleVertices, data.simpleDominantLayers);
            !read) {
            return read;
        }
    }

    const usize cells = data.ComplexCellCount() + data.SimpleCellCount();
    if (auto read = ReadCollisionPlane8(reader, cells, data.cellMaterials); !read) {
        return read;
    }

    const uint32 materialCount = reader.ReadU32LE();
    if (reader.Failed() || materialCount > TerrainCollisionMaxMaterials) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (auto reserved = data.materials.TryReserve(materialCount); !reserved) {
        return reserved;
    }

    for (uint32 index = 0; index < materialCount; ++index) {
        auto material = terrain::ReadBodyMaterial(reader);
        if (!material) {
            return Result<void>::Failure(material.Error());
        }

        // 용량을 앞에서 잡았으므로 실패하지 않는다.
        (void)data.materials.TryPushBack(material.Value());
    }

    return Result<void>::Success();
}

// 머티리얼 출력의 물리 머티리얼 목록(0이면 번호가 없다), 번호, 충돌 map의 해시를 읽는다.
Result<void> ReadCollisionOutputs(ByteReader& reader, TerrainCollisionData& data) noexcept {
    const uint32 count = reader.ReadU32LE();
    if (reader.Failed() || count > TerrainCollisionMaxOutputMaterials) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    for (uint32 index = 0; index < count; ++index) {
        if (auto added = data.outputMaterials.TryPushBack(AssetId{ReadCollisionGuid(reader)});
            !added) {
            return added;
        }
    }

    if (count != 0) {
        if (auto read = ReadCollisionPlane8(reader, data.heights.Size(), data.outputNumbers);
            !read) {
            return read;
        }

        if (auto read =
                ReadCollisionPlane8(reader, data.simpleHeights.Size(), data.simpleOutputNumbers);
            !read) {
            return read;
        }
    }

    reader.ReadInto(Span<uint8>(data.mapHash.bytes));
    return reader.Failed() ? Result<void>::Failure(ErrorCode::CorruptData)
                           : Result<void>::Success();
}

} // namespace

Result<void> TerrainCollisionDataFormat::TryWrite(const TerrainCollisionData& data,
                                                  Array<uint8>& output) noexcept {
    if (auto valid = data.Validate(); !valid) {
        return valid;
    }

    ByteWriter writer(output);
    writer.WriteBytes(Span<const uint8>(CollisionDataMagic));
    writer.WriteU16LE(Version);
    writer.WriteU16LE(CollisionDataReserved);
    writer.WriteU32LE(static_cast<uint32>(data.collisionSizeQuads));
    writer.WriteF32LE(data.collisionScale);
    writer.WriteU32LE(static_cast<uint32>(data.simpleCollisionSizeQuads));
    WriteCollisionVector(writer, data.cachedLocalBox.min);
    WriteCollisionVector(writer, data.cachedLocalBox.max);
    writer.WriteU32LE(static_cast<uint32>(data.componentLayerInfos.Size()));
    for (const AssetId& layerInfo : data.componentLayerInfos) {
        WriteCollisionGuid(writer, layerInfo.value);
    }

    const bool hasDominant = !data.dominantLayers.IsEmpty();
    writer.WriteU8(hasDominant ? CollisionDataHasDominantLayers : uint8{0});
    WriteCollisionPlane16(writer, data.heights);
    if (hasDominant) {
        writer.WriteBytes(data.dominantLayers.View());
    }

    WriteCollisionPlane16(writer, data.simpleHeights);
    if (hasDominant) {
        writer.WriteBytes(data.simpleDominantLayers.View());
    }

    writer.WriteBytes(data.cellMaterials.View());
    writer.WriteU32LE(static_cast<uint32>(data.materials.Size()));
    for (const BodyMaterial& material : data.materials) {
        terrain::WriteBodyMaterial(writer, material);
    }

    writer.WriteU32LE(static_cast<uint32>(data.outputMaterials.Size()));
    for (const AssetId& material : data.outputMaterials) {
        WriteCollisionGuid(writer, material.value);
    }

    writer.WriteBytes(data.outputNumbers.View());
    writer.WriteBytes(data.simpleOutputNumbers.View());
    writer.WriteBytes(Span<const uint8>(data.mapHash.bytes));
    return writer.Status();
}

Result<TerrainCollisionData> TerrainCollisionDataFormat::TryRead(Span<const uint8> bytes,
                                                                 Allocator& allocator) noexcept {
    using ReadResult = Result<TerrainCollisionData>;
    ByteReader reader(bytes);
    const Span<const uint8> magic = reader.Take(CollisionDataMagicSize);
    if (reader.Failed()) {
        return ReadResult::Failure(ErrorCode::CorruptData);
    }

    for (usize index = 0; index < CollisionDataMagicSize; ++index) {
        if (magic[index] != CollisionDataMagic[index]) {
            return ReadResult::Failure(ErrorCode::CorruptData);
        }
    }

    const uint16 version = reader.ReadU16LE();
    const uint16 reserved = reader.ReadU16LE();
    if (reader.Failed() || version == 0) {
        return ReadResult::Failure(ErrorCode::CorruptData);
    }

    if (version > Version) {
        return ReadResult::Failure(ErrorCode::Unsupported);
    }

    if (reserved != CollisionDataReserved) {
        return ReadResult::Failure(ErrorCode::CorruptData);
    }

    TerrainCollisionData data(allocator);
    if (auto read = ReadCollisionBody(reader, data); !read) {
        return ReadResult::Failure(read.Error());
    }

    if (version >= CollisionDataOutputVersion) {
        if (auto read = ReadCollisionOutputs(reader, data); !read) {
            return ReadResult::Failure(read.Error());
        }
    }

    if (reader.Failed() || !reader.AtEnd()) {
        return ReadResult::Failure(ErrorCode::CorruptData);
    }

    if (auto valid = data.Validate(); !valid) {
        return ReadResult::Failure(ErrorCode::CorruptData);
    }

    return ReadResult::Success(Move(data));
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

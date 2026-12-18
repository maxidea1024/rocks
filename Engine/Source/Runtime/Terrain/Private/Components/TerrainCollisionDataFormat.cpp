// 지형 충돌 데이터의 byte 형식(Docs/Design/Terrain 4.6절 1).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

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

// 표지 bit다(우세 layer 평면 있음).
constexpr uint8 CollisionDataHasDominantLayers = 1u << 0;
constexpr uint8 CollisionDataKnownFlags = CollisionDataHasDominantLayers;

// 재질 combine 값의 상한이다(CombineMode::Max).
constexpr uint8 CollisionDataMaxCombineMode = static_cast<uint8>(CombineMode::Max);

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

void WriteCollisionMaterial(ByteWriter& writer, const BodyMaterial& material) noexcept {
    writer.WriteF64LE(material.friction);
    writer.WriteF64LE(material.staticFriction);
    writer.WriteF64LE(material.restitution);
    writer.WriteF64LE(material.density);
    writer.WriteF64LE(material.raiseMassToPower);
    writer.WriteU8(static_cast<uint8>(material.frictionCombineMode));
    writer.WriteU8(static_cast<uint8>(material.restitutionCombineMode));
    writer.WriteU8(material.surfaceType);
    WriteCollisionGuid(writer, material.source.value);
}

// 재질 하나를 읽는다. 모르는 combine 값은 CorruptData다(나머지 범위는 Validate가 본다).
Result<BodyMaterial> ReadCollisionMaterial(ByteReader& reader) noexcept {
    BodyMaterial material;
    material.friction = reader.ReadF64LE();
    material.staticFriction = reader.ReadF64LE();
    material.restitution = reader.ReadF64LE();
    material.density = reader.ReadF64LE();
    material.raiseMassToPower = reader.ReadF64LE();
    const uint8 frictionCombine = reader.ReadU8();
    const uint8 restitutionCombine = reader.ReadU8();
    material.surfaceType = reader.ReadU8();
    material.source.value = ReadCollisionGuid(reader);
    if (reader.Failed() || frictionCombine > CollisionDataMaxCombineMode ||
        restitutionCombine > CollisionDataMaxCombineMode) {
        return Result<BodyMaterial>::Failure(ErrorCode::CorruptData);
    }

    material.frictionCombineMode = static_cast<CombineMode>(frictionCombine);
    material.restitutionCombineMode = static_cast<CombineMode>(restitutionCombine);
    return Result<BodyMaterial>::Success(material);
}

// 크기·표·평면을 읽는다(표지·판 다음부터 끝 전까지).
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
        auto material = ReadCollisionMaterial(reader);
        if (!material) {
            return Result<void>::Failure(material.Error());
        }

        // 용량을 앞에서 잡았으므로 실패하지 않는다.
        (void)data.materials.TryPushBack(material.Value());
    }

    return Result<void>::Success();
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
        WriteCollisionMaterial(writer, material);
    }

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

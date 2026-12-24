// 쿠킹한 지형 충돌의 byte 형식(Docs/Design/Terrain 9.7.4절).
#include <Terrain/Components/TerrainCookedCollisionData.h>

#include "TerrainBodyMaterialBytes.h"
#include "TerrainPackedHeights.h"

#include <Base/NumericLimits.h>
#include <Core/Encoding/ByteReader.h>
#include <Core/Encoding/ByteWriter.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <World/Physics/HeightfieldData.h>

namespace rocks {

namespace {

constexpr usize CookedCollisionMagicSize = 4;
constexpr uint8 CookedCollisionMagic[CookedCollisionMagicSize] = {'T', 'N', 'C', 'C'};

usize CookedCollisionSide(int32 sizeQuads) noexcept {
    return static_cast<usize>(sizeQuads) + 1;
}

void CookedCollisionWriteVector(ByteWriter& writer, const Vec3d& value) noexcept {
    writer.WriteF64LE(value.x);
    writer.WriteF64LE(value.y);
    writer.WriteF64LE(value.z);
}

Vec3d CookedCollisionReadVector(ByteReader& reader) noexcept {
    Vec3d value;
    value.x = reader.ReadF64LE();
    value.y = reader.ReadF64LE();
    value.z = reader.ReadF64LE();
    return value;
}

// heightfield 쿠킹은 재질 slot 테이블을 쓰지 않는다. 있으면 다른 종류의 형상이다.
bool CookedCollisionUsableShape(const SharedPtr<CookedShape>& shape) noexcept {
    return shape && !shape->bytes.IsEmpty() && shape->materialSlots.IsEmpty();
}

void CookedCollisionWriteShape(ByteWriter& writer, const CookedShape& shape) noexcept {
    writer.WriteU64LE(shape.format.libraryVersion);
    writer.WriteU64LE(shape.format.libraryCommit);
    writer.WriteU32LE(shape.format.libraryPatch);
    writer.WriteU32LE(shape.format.schema);
    writer.WriteU32LE(shape.format.axisMapping);
    writer.WriteU32LE(shape.format.unitConversion);
    writer.WriteF32LE(shape.format.collisionMarginFraction);
    writer.WriteF32LE(shape.format.collisionMarginMax);
    writer.WriteBytes(Span<const uint8>(shape.hash.bytes, ContentHash::Bytes));
    writer.WriteU32LE(static_cast<uint32>(shape.bytes.Size()));
    writer.WriteBytes(shape.bytes.View());
}

Result<SharedPtr<CookedShape>> CookedCollisionReadShape(ByteReader& reader) noexcept {
    using ShapeResult = Result<SharedPtr<CookedShape>>;
    CookedShapeFormat format;
    format.libraryVersion = reader.ReadU64LE();
    format.libraryCommit = reader.ReadU64LE();
    format.libraryPatch = reader.ReadU32LE();
    format.schema = reader.ReadU32LE();
    format.axisMapping = reader.ReadU32LE();
    format.unitConversion = reader.ReadU32LE();
    format.collisionMarginFraction = reader.ReadF32LE();
    format.collisionMarginMax = reader.ReadF32LE();
    ContentHash hash;
    (void)reader.ReadInto(Span<uint8>(hash.bytes, ContentHash::Bytes));
    const uint32 byteCount = reader.ReadU32LE();
    const Span<const uint8> bytes = reader.Take(byteCount);
    if (reader.Failed() || bytes.Size() == 0) {
        return ShapeResult::Failure(ErrorCode::CorruptData);
    }

    Allocator& allocator = TerrainAllocator();
    auto made = SharedPtr<CookedShape>::TryMake(allocator, allocator);
    if (!made) {
        return ShapeResult::Failure(made.Error());
    }

    CookedShape& shape = *made.Value();
    shape.format = format;
    shape.hash = hash;
    if (auto copied = shape.bytes.TryAppend(bytes); !copied) {
        return ShapeResult::Failure(copied.Error());
    }

    return ShapeResult::Success(Move(made.Value()));
}

// 헤더 다음부터 높이, 칸 재질, 재질 테이블까지 읽는다.
Result<void> CookedCollisionReadValues(ByteReader& reader, TerrainCollisionData& values) noexcept {
    values.collisionSizeQuads = static_cast<int32>(reader.ReadU32LE());
    values.collisionScale = reader.ReadF32LE();
    values.simpleCollisionSizeQuads = static_cast<int32>(reader.ReadU32LE());
    values.cachedLocalBox.min = CookedCollisionReadVector(reader);
    values.cachedLocalBox.max = CookedCollisionReadVector(reader);
    // 손상된 크기가 큰 할당을 부르지 않게 먼저 본다. 나머지는 Validate가 본다.
    const int32 maxSizeQuads = static_cast<int32>(HeightfieldMaxSampleCount) - 1;
    if (reader.Failed() || values.collisionSizeQuads < 1 ||
        values.collisionSizeQuads > maxSizeQuads || values.simpleCollisionSizeQuads < 0 ||
        values.simpleCollisionSizeQuads >= values.collisionSizeQuads) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (auto read = terrain::ReadPackedHeights(
            reader, CookedCollisionSide(values.collisionSizeQuads), values.heights);
        !read) {
        return read;
    }

    if (values.simpleCollisionSizeQuads > 0) {
        if (auto read = terrain::ReadPackedHeights(
                reader, CookedCollisionSide(values.simpleCollisionSizeQuads), values.simpleHeights);
            !read) {
            return read;
        }
    }

    const Span<const uint8> cells =
        reader.Take(values.ComplexCellCount() + values.SimpleCellCount());
    const uint32 materialCount = reader.ReadU32LE();
    if (reader.Failed() || materialCount > TerrainCollisionMaxMaterials) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (auto copied = values.cellMaterials.TryAppend(cells); !copied) {
        return copied;
    }

    for (uint32 index = 0; index < materialCount; ++index) {
        auto material = terrain::ReadBodyMaterial(reader);
        if (!material) {
            return Result<void>::Failure(material.Error());
        }

        if (auto added = values.materials.TryPushBack(material.Value()); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> TerrainCookedCollisionData::TryWrite(Array<uint8>& out) const noexcept {
    if (auto valid = values.Validate(); !valid) {
        return valid;
    }

    const bool hasSimple = values.simpleCollisionSizeQuads > 0;
    if (!values.componentLayerInfos.IsEmpty() || !values.dominantLayers.IsEmpty() ||
        !CookedCollisionUsableShape(complexShape) || hasSimple != static_cast<bool>(simpleShape) ||
        (hasSimple && !CookedCollisionUsableShape(simpleShape))) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    constexpr usize maxShapeBytes = NumericLimits<uint32>::Max();
    if (complexShape->bytes.Size() > maxShapeBytes ||
        (hasSimple && simpleShape->bytes.Size() > maxShapeBytes)) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    ByteWriter writer(out);
    writer.WriteBytes(Span<const uint8>(CookedCollisionMagic, CookedCollisionMagicSize));
    writer.WriteU16LE(Version);
    writer.WriteU16LE(0);
    writer.WriteU32LE(static_cast<uint32>(values.collisionSizeQuads));
    writer.WriteF32LE(values.collisionScale);
    writer.WriteU32LE(static_cast<uint32>(values.simpleCollisionSizeQuads));
    CookedCollisionWriteVector(writer, values.cachedLocalBox.min);
    CookedCollisionWriteVector(writer, values.cachedLocalBox.max);
    if (auto written = terrain::WritePackedHeights(writer, values.heights.View(),
                                                   CookedCollisionSide(values.collisionSizeQuads));
        !written) {
        return written;
    }

    if (hasSimple) {
        if (auto written =
                terrain::WritePackedHeights(writer, values.simpleHeights.View(),
                                            CookedCollisionSide(values.simpleCollisionSizeQuads));
            !written) {
            return written;
        }
    }

    writer.WriteBytes(values.cellMaterials.View());
    writer.WriteU32LE(static_cast<uint32>(values.materials.Size()));
    for (const BodyMaterial& material : values.materials) {
        terrain::WriteBodyMaterial(writer, material);
    }

    CookedCollisionWriteShape(writer, *complexShape);
    if (hasSimple) {
        CookedCollisionWriteShape(writer, *simpleShape);
    }

    return writer.Status();
}

Result<TerrainCookedCollisionData>
TerrainCookedCollisionData::TryRead(Span<const uint8> bytes) noexcept {
    using ReadResult = Result<TerrainCookedCollisionData>;
    ByteReader reader(bytes);
    for (const uint8 expected : CookedCollisionMagic) {
        if (reader.ReadU8() != expected) {
            return ReadResult::Failure(ErrorCode::CorruptData);
        }
    }

    const uint16 version = reader.ReadU16LE();
    const uint16 reserved = reader.ReadU16LE();
    if (!reader.Failed() && version > Version) {
        return ReadResult::Failure(ErrorCode::Unsupported);
    }

    if (reader.Failed() || version != Version || reserved != 0) {
        return ReadResult::Failure(ErrorCode::CorruptData);
    }

    TerrainCookedCollisionData data;
    if (auto read = CookedCollisionReadValues(reader, data.values); !read) {
        return ReadResult::Failure(read.Error());
    }

    if (!data.values.Validate()) {
        return ReadResult::Failure(ErrorCode::CorruptData);
    }

    auto complex = CookedCollisionReadShape(reader);
    if (!complex) {
        return ReadResult::Failure(complex.Error());
    }

    data.complexShape = Move(complex.Value());
    if (data.values.simpleCollisionSizeQuads > 0) {
        auto simple = CookedCollisionReadShape(reader);
        if (!simple) {
            return ReadResult::Failure(simple.Error());
        }

        data.simpleShape = Move(simple.Value());
    }

    return reader.AtEnd() ? ReadResult::Success(Move(data))
                          : ReadResult::Failure(ErrorCode::CorruptData);
}

} // namespace rocks

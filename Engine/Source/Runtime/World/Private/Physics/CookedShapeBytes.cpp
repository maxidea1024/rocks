#include <World/Physics/CookedShapeBytes.h>

#include <Base/NumericLimits.h>
#include <Core/Move.h>

// 쿠킹 형상의 byte 배치다(헤더 설명 참고).
namespace rocks {

Result<void> WriteCookedShape(ByteWriter& writer, const CookedShape& shape) noexcept {
    if (shape.bytes.IsEmpty() || shape.materialSlots.Size() > CookedShapeMaxMaterialSlots) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (shape.bytes.Size() > NumericLimits<uint32>::Max()) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    writer.WriteU64LE(shape.format.libraryVersion);
    writer.WriteU64LE(shape.format.libraryCommit);
    writer.WriteU32LE(shape.format.libraryPatch);
    writer.WriteU32LE(shape.format.schema);
    writer.WriteU32LE(shape.format.axisMapping);
    writer.WriteU32LE(shape.format.unitConversion);
    writer.WriteF32LE(shape.format.collisionMarginFraction);
    writer.WriteF32LE(shape.format.collisionMarginMax);
    writer.WriteBytes(Span<const uint8>(shape.hash.bytes, ContentHash::Bytes));
    writer.WriteU32LE(static_cast<uint32>(shape.materialSlots.Size()));
    for (const uint16 slot : shape.materialSlots) {
        writer.WriteU16LE(slot);
    }

    writer.WriteU32LE(static_cast<uint32>(shape.bytes.Size()));
    writer.WriteBytes(shape.bytes.View());
    return writer.Status();
}

Result<SharedPtr<CookedShape>> ReadCookedShape(ByteReader& reader, Allocator& allocator) noexcept {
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
    const uint32 slotCount = reader.ReadU32LE();
    if (reader.Failed() || slotCount > CookedShapeMaxMaterialSlots) {
        return ShapeResult::Failure(ErrorCode::CorruptData);
    }

    auto made = SharedPtr<CookedShape>::TryMake(allocator, allocator);
    if (!made) {
        return made;
    }

    CookedShape& shape = *made.Value();
    shape.format = format;
    shape.hash = hash;
    if (auto reserved = shape.materialSlots.TryReserve(slotCount); !reserved) {
        return ShapeResult::Failure(reserved.Error());
    }

    for (uint32 index = 0; index < slotCount; ++index) {
        // 용량을 앞에서 잡았으므로 실패하지 않는다.
        (void)shape.materialSlots.TryPushBack(reader.ReadU16LE());
    }

    const uint32 byteCount = reader.ReadU32LE();
    const Span<const uint8> bytes = reader.Take(byteCount);
    if (reader.Failed() || bytes.IsEmpty()) {
        return ShapeResult::Failure(ErrorCode::CorruptData);
    }

    if (auto copied = shape.bytes.TryAppend(bytes); !copied) {
        return ShapeResult::Failure(copied.Error());
    }

    return made;
}

} // namespace rocks

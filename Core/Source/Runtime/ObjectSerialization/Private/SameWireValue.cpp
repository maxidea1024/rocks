#include "WireWalk.h"

#include <Meta/TypeSchema.h>
#include <ObjectSerialization/ObjectRecord.h>
#include <Platform/Memory.h>

// 저장된 값 둘을 형식 차이(묶음과 RecordList)를 넘어 견준다(Docs/Design/PackedStructArray.ko.md
// 4.5절).
namespace rocks {
namespace same_wire_value_file {
namespace {

using namespace wire_walk;

using Same = Result<bool>;

struct WireValue {
    uint32 wire = 0;
    Span<const uint8> payload;
};

Same Failed(ErrorCode code) noexcept {
    return Same::Failure(WalkError(code));
}

bool SameBytes(Span<const uint8> left, Span<const uint8> right) noexcept {
    return left.Size() == right.Size() &&
           (left.IsEmpty() || platform::MemoryCompare(left.Data(), right.Data(), left.Size()) == 0);
}

Same CompareValue(Allocator& scratch, WireValue left, WireValue right, uint32 depth) noexcept;

// 두 Record다. 필드는 저장한 순서로 맞춰 걷는다(같은 schema의 writer는 순서가 같다).
Same CompareRecord(Allocator& scratch, Span<const uint8> left, Span<const uint8> right,
                   uint32 depth) noexcept {
    if (depth > MaxStructDepth) {
        return Same::Failure(ErrorCode::CapacityExceeded);
    }

    auto leftHeader = ReadRecordHeader(left);
    auto rightHeader = ReadRecordHeader(right);
    if (!leftHeader || !rightHeader) {
        return Failed(leftHeader ? rightHeader.Error() : leftHeader.Error());
    }

    if (!(leftHeader.Value().schema == rightHeader.Value().schema) ||
        leftHeader.Value().schemaVersion != rightHeader.Value().schemaVersion ||
        leftHeader.Value().fieldCount != rightHeader.Value().fieldCount) {
        return Same::Success(false);
    }

    auto leftReader = OpenWalk(scratch, left);
    if (!leftReader) {
        return Failed(leftReader.Error());
    }

    auto rightReader = OpenWalk(scratch, right);
    if (!rightReader) {
        return Failed(rightReader.Error());
    }

    for (;;) {
        auto leftField = leftReader.Value().Next();
        auto rightField = rightReader.Value().Next();
        if (!leftField || !rightField) {
            const ErrorCode code = leftField ? rightField.Error() : leftField.Error();
            // 필드 수가 같으므로 둘이 함께 끝난다.
            return code == ErrorCode::NotFound ? Same::Success(true) : Failed(code);
        }

        if (!(leftField.Value().id == rightField.Value().id)) {
            return Same::Success(false);
        }

        auto same =
            CompareValue(scratch, {leftField.Value().wireType, leftField.Value().payload},
                         {rightField.Value().wireType, rightField.Value().payload}, depth + 1);
        if (!same || !same.Value()) {
            return same;
        }
    }
}

// 비어 있을 수 있는 Record 내용이다(InstancedStruct·PropertyBag).
Same CompareContent(Allocator& scratch, Span<const uint8> left, Span<const uint8> right,
                    uint32 depth) noexcept {
    if (left.IsEmpty() || right.IsEmpty()) {
        return Same::Success(left.IsEmpty() && right.IsEmpty());
    }

    return CompareRecord(scratch, left, right, depth);
}

Same ComparePropertyBag(Allocator& scratch, Span<const uint8> left, Span<const uint8> right,
                        uint32 depth) noexcept {
    auto leftRecord = PropertyBagRecordOf(left);
    auto rightRecord = PropertyBagRecordOf(right);
    if (!leftRecord || !rightRecord) {
        return Failed(leftRecord ? rightRecord.Error() : leftRecord.Error());
    }

    // Record는 내용의 끝까지다. 그 앞의 버전과 서술은 byte로 견준다.
    const auto head = [](Span<const uint8> content, Span<const uint8> record) noexcept {
        return content.Slice(0, content.Size() - record.Size());
    };
    if (!SameBytes(head(left, leftRecord.Value()), head(right, rightRecord.Value()))) {
        return Same::Success(false);
    }

    return CompareContent(scratch, leftRecord.Value(), rightRecord.Value(), depth);
}

// 컨테이너 한쪽의 읽기 상태다.
struct SlotSource {
    ArchiveReader reader;
    Span<const uint8> payload;
};

Result<SlotSource> OpenSlots(Span<const uint8> payload) noexcept {
    auto created = ArchiveReader::Create(payload, WalkLimits(payload.Size()));
    if (!created) {
        return Result<SlotSource>::Failure(WalkError(created.Error()));
    }

    return Result<SlotSource>::Success(SlotSource{Move(created.Value()), payload});
}

// 두 컨테이너의 머리 칸(u32) 하나가 같은지 본다. 같으면 out에 넣는다.
Same CompareHead(SlotSource& left, SlotSource& right, uint32& out) noexcept {
    auto leftValue = left.reader.ReadU32();
    auto rightValue = right.reader.ReadU32();
    if (!leftValue || !rightValue) {
        return Failed(leftValue ? rightValue.Error() : leftValue.Error());
    }

    out = leftValue.Value();
    return Same::Success(leftValue.Value() == rightValue.Value());
}

// 자리 값 count개다(keyWire가 0이 아니면 항목마다 키가 앞에 있다).
Same CompareSlots(Allocator& scratch, SlotSource& left, SlotSource& right, uint32 keyWire,
                  uint32 valueWire, uint32 count, uint32 depth) noexcept {
    const uint32 wires[] = {keyWire, valueWire};
    for (uint32 index = 0; index < count; ++index) {
        for (const uint32 wire : wires) {
            if (wire == 0) {
                continue;
            }

            auto leftSlot = SliceSlotValue(left.reader, left.payload, wire);
            auto rightSlot = SliceSlotValue(right.reader, right.payload, wire);
            if (!leftSlot || !rightSlot) {
                const ErrorCode code = leftSlot ? rightSlot.Error() : leftSlot.Error();
                // 자를 수 없는 값은 byte로만 견줄 수 있고 그 byte가 이미 달랐다.
                return code == ErrorCode::Unsupported ? Same::Success(false) : Failed(code);
            }

            auto same =
                CompareValue(scratch, {wire, leftSlot.Value()}, {wire, rightSlot.Value()}, depth);
            if (!same || !same.Value()) {
                return same;
            }
        }
    }

    return Same::Success(true);
}

Same CompareContainer(Allocator& scratch, WireType wire, Span<const uint8> left,
                      Span<const uint8> right, uint32 depth) noexcept {
    auto leftSource = OpenSlots(left);
    auto rightSource = OpenSlots(right);
    if (!leftSource || !rightSource) {
        return Same::Failure(leftSource ? rightSource.Error() : leftSource.Error());
    }

    SlotSource& a = leftSource.Value();
    SlotSource& b = rightSource.Value();
    if (wire == WireType::Optional) {
        auto leftPresent = a.reader.ReadBool();
        auto rightPresent = b.reader.ReadBool();
        if (!leftPresent || !rightPresent) {
            return Failed(leftPresent ? rightPresent.Error() : leftPresent.Error());
        }

        if (leftPresent.Value() != rightPresent.Value() || !leftPresent.Value()) {
            return Same::Success(leftPresent.Value() == rightPresent.Value());
        }

        uint32 inner = 0;
        auto same = CompareHead(a, b, inner);
        if (!same || !same.Value()) {
            return same;
        }

        // Optional 내부 값은 길이 없이 남은 byte 전부다(필드 값 배치).
        const auto rest = [](const SlotSource& source) noexcept {
            const usize at = source.reader.Position();
            return source.payload.Slice(at, source.payload.Size() - at);
        };
        return CompareValue(scratch, {inner, rest(a)}, {inner, rest(b)}, depth);
    }

    uint32 keyWire = 0;
    uint32 valueWire = static_cast<uint32>(WireType::Record);
    uint32 count = 0;
    Same same = Same::Success(true);
    if (wire == WireType::Map) {
        same = CompareHead(a, b, keyWire);
        if (same && same.Value() && keyWire == 0) {
            return Same::Failure(ErrorCode::CorruptData);
        }
    }

    if (same && same.Value() && wire != WireType::RecordList) {
        same = CompareHead(a, b, valueWire);
    }

    if (same && same.Value()) {
        same = CompareHead(a, b, count);
    }

    if (!same || !same.Value()) {
        return same;
    }

    return CompareSlots(scratch, a, b, keyWire, valueWire, count, depth);
}

// 같은 배열을 한쪽은 묶음, 다른 쪽은 RecordList로 저장한 값이다.
Same ComparePacked(Allocator& scratch, Span<const uint8> packedBytes,
                   Span<const uint8> listBytes) noexcept {
    auto opened = OpenPackedWalk(scratch, packedBytes);
    if (!opened) {
        return Same::Failure(opened.Error());
    }

    auto list = OpenSlots(listBytes);
    if (!list) {
        return Same::Failure(list.Error());
    }

    auto count = list.Value().reader.ReadU32();
    if (!count) {
        return Failed(count.Error());
    }

    const PackedRecordsReader& packed = opened.Value();
    if (count.Value() != packed.ItemCount()) {
        return Same::Success(false);
    }

    const ArchiveLimits limits = WalkLimits(NumericLimits<usize>::Max());
    ArchiveWriter item(scratch, limits);
    for (uint32 index = 0; index < packed.ItemCount(); ++index) {
        auto slot =
            SliceSlotValue(list.Value().reader, listBytes, static_cast<uint32>(WireType::Record));
        if (!slot) {
            return Failed(slot.Error());
        }

        item.Clear();
        if (auto written = packed.WriteItemRecord(index, item, {limits, WalkMaxFields}); !written) {
            return Failed(written.Error());
        }

        // 펼친 원소는 태그형 저장과 같은 byte다.
        if (!SameBytes(item.View(), slot.Value())) {
            return Same::Success(false);
        }
    }

    return Same::Success(true);
}

Same CompareValue(Allocator& scratch, WireValue left, WireValue right, uint32 depth) noexcept {
    constexpr uint32 Packed = static_cast<uint32>(WireType::PackedRecords);
    constexpr uint32 List = static_cast<uint32>(WireType::RecordList);
    if (left.wire != right.wire) {
        if (left.wire == Packed && right.wire == List) {
            return ComparePacked(scratch, left.payload, right.payload);
        }

        if (left.wire == List && right.wire == Packed) {
            return ComparePacked(scratch, right.payload, left.payload);
        }

        return Same::Success(false);
    }

    if (SameBytes(left.payload, right.payload)) {
        return Same::Success(true);
    }

    switch (static_cast<WireType>(left.wire)) {
    case WireType::Record:
        return CompareRecord(scratch, left.payload, right.payload, depth);
    case WireType::InstancedStruct:
        return CompareContent(scratch, left.payload, right.payload, depth);
    case WireType::PropertyBag:
        return ComparePropertyBag(scratch, left.payload, right.payload, depth);
    case WireType::RecordList:
    case WireType::ValueArray:
    case WireType::Map:
    case WireType::Optional:
        return CompareContainer(scratch, static_cast<WireType>(left.wire), left.payload,
                                right.payload, depth);
    default:
        // 안에 배열을 담지 않는 값이다. 묶음끼리도 같은 값이면 byte가 같다.
        return Same::Success(false);
    }
}

} // namespace
} // namespace same_wire_value_file

Result<bool> SameWireValue(Allocator& scratch, uint32 leftWire, Span<const uint8> left,
                           uint32 rightWire, Span<const uint8> right) noexcept {
    return same_wire_value_file::CompareValue(scratch, {leftWire, left}, {rightWire, right}, 0);
}

} // namespace rocks

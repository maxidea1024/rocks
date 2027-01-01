#pragma once

#include <Base/Types.h>
#include <SparksVm/Opcode.h>
#include <SparksVm/VmBuffer.h>

// 컨테이너 표지와 struct 버퍼의 배치를 읽는 도구다(Docs/Design/SparksVm.ko.md 2.2절).
namespace rocks::sparks::detail {

// 컨테이너 명령의 표지(EXTRA)를 푼 값이다.
struct VmLayout {
    uint32 valueBank = 0;
    uint32 valueSlots = 0;
    uint32 keyBank = 0;
    uint32 keySlots = 0;
};

inline VmLayout VmDecodeMarker(uint32 marker) noexcept {
    VmLayout layout;
    layout.valueSlots = marker & 0x1F;
    layout.valueBank = (marker >> 5) & 0x3;
    layout.keySlots = (marker >> 8) & 0x1F;
    layout.keyBank = (marker >> 13) & 0x3;
    return layout;
}

// 필드가 struct 버퍼의 자기 bank 구역 안인지다(Buf 필드는 끝의 capacity slot, 그 밖은 앞쪽) —
// 다른 struct의 필드 참조가 버퍼 밖이나 다른 bank를 읽지 않게 한다(SparksVm 2.2절).
inline bool VmFieldFits(const VmBuffer* buffer, const BytecodeTypeField& field) noexcept {
    // struct 버퍼: count = 전체 slot, capacity = Buf slot 수, indexCapacity = Scalar slot 수
    // (LC5d2 리뷰 B3 — Scalar 값을 Ref handle로 읽지 않게 bank 구역을 정확히 대조한다).
    const uint64 scalars = buffer->indexCapacity;
    const uint64 split = uint64(buffer->count) - buffer->capacity;
    const uint64 end = uint64(field.offset) + field.slots;
    if (field.bank == static_cast<uint32>(BytecodeBank::Buf)) {
        return field.offset >= split && end <= buffer->count;
    }

    return field.bank == static_cast<uint32>(BytecodeBank::Scalar)
               ? end <= scalars
               : field.offset >= scalars && end <= split;
}

} // namespace rocks::sparks::detail

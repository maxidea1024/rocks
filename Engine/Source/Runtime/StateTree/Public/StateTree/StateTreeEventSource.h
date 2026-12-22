#pragma once

#include <Base/Guid.h>

namespace rocks {

// 상태의 필요 event 또는 OnEvent 전환의 event를 가리키는 binding 소스 id다(UE
// FStateTreeStateEditorNode GetEventID — Docs/Design/StateTree 9.4절, SRD64). owner는 상태 id나
// 전환 id다. 서로 다른 owner는 서로 다른 값을 받는다. root 형식은 StateTreeEvent다.
//
// 사용 예:
//   StateTreePropertyBinding binding(allocator);
//   binding.source.structId = StateTreeEventSourceId(state->id);
constexpr Guid StateTreeEventSourceId(const Guid& owner) noexcept {
    constexpr uint64 HighMask = 0x5354457665'6E7400ull;
    constexpr uint64 LowMask = 0x536F757263'654964ull;
    return Guid{owner.high ^ HighMask, owner.low ^ LowMask};
}

} // namespace rocks

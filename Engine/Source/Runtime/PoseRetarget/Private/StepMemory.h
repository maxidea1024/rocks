#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/UniquePtr.h>
#include <PoseRetarget/RetargetStepWork.h>

namespace rocks {

// 앞 연결의 step의 기억을, 에셋의 번호와 종류가 같은 새 연결의 step으로 옮긴다
// (Docs/Design/PoseRetarget 5.2절). Entry는 index와 step이 있는 것이다. works는 step과 같은 차례다.
template <class Entry>
void CarryStepMemory(Span<const Entry> before,
                     const Array<UniquePtr<RetargetStepWork>>& beforeWorks, Span<const Entry> after,
                     const Array<UniquePtr<RetargetStepWork>>& works) noexcept {
    for (usize index = 0; index < after.Size(); ++index) {
        const auto& step = *after[index].step;
        const void* const kind = step.MemoryKind();
        if (kind == nullptr) {
            continue;
        }

        for (usize old = 0; old < before.Size(); ++old) {
            if (before[old].index == after[index].index && before[old].step->MemoryKind() == kind) {
                step.CarryMemory(*before[old].step, *beforeWorks[old], *works[index]);
            }
        }
    }
}

} // namespace rocks

#include "ControlRigInputWriter.h"

#include <ControlRig/RigHierarchy.h>
#include <Core/Algorithms.h>

namespace rocks::detail {

void WriteRigInputs(RigHierarchy& rig, Span<ControlRigElementInput> inputs) noexcept {
    // 앞 프레임에 쓴 값이 남아 있으면 부모와 자식의 바탕이 섞인다.
    for (ControlRigElementInput& input : inputs) {
        if (input.base != nullptr) {
            const ControlRigElementValue current = ReadRigElement(rig, input.element);
            const ControlRigElementValue base = input.base->Take(current);
            if (!(base == current)) {
                WriteRigElement(rig, input.element, base);
            }
        }

        input.rank = rig.ParentRank(input.element);
        input.isRefused = false;
    }

    algo::Sort(inputs,
               [](const ControlRigElementInput& left,
                  const ControlRigElementInput& right) noexcept { return left.rank < right.rank; });
    for (ControlRigElementInput& input : inputs) {
        if (input.weight > 0.0f) {
            input.isRefused = !MoveRigElement(rig, input.element,
                                              {.target = input.target, .weight = input.weight});
        }

        if (input.base != nullptr) {
            input.base->Remember(ReadRigElement(rig, input.element));
        }
    }
}

} // namespace rocks::detail

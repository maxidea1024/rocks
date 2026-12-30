#pragma once

#include "RigElementAccess.h"
#include "RigElementWriter.h"
#include "RigTransformWrite.h"

#include <ControlRig/RigElementRef.h>
#include <ControlRig/RigExecutionContext.h>
#include <Core/Containers/Span.h>

namespace rocks::rig_nodes {

// 목록의 요소마다 지금 local 회전 뒤에 회전 하나를 곱하고 weight만큼 섞는다. 목표를 모두 정한 뒤에
// 쓰므로 목록의 차례는 상관없다. 없는 요소는 알리고 뺀다. writes의 길이는 items와 같다.
//
// turnOf(번호, out)는 bool을 준다. 거짓이면 그 항목을 뺀다. 번호가 커지는 차례로 부른다.
template <typename TurnOf>
void TurnItems(RigExecutionContext& context, Span<const RigElementRef> items, double weight,
               RigChildMotion children, Span<RigTransformWrite> writes, TurnOf turnOf) noexcept {
    const RigElementWriter writer(context, RigSpace::Local, RigPoseKind::Current, children);
    usize used = 0;
    for (usize item = 0; item < items.Size(); ++item) {
        const uint32 element = FindPlacedElement(context, items[item]);
        Quatd turn;
        if (element == RigHierarchy::NoElement || !turnOf(item, turn)) {
            continue;
        }

        const Transform3d before = writer.Read(element);
        Transform3d target = before;
        target.rotation = before.rotation * turn;
        if (NormalizeTarget(context, element, target)) {
            writes[used++] =
                RigTransformWrite{weight < 1.0 ? BlendTransforms(before, target, weight) : target,
                                  Rotator<double>(), element, static_cast<uint32>(item), 0};
        }
    }

    WriteAll(context.Hierarchy(), writer, writes.Left(used));
}

// count개를 고르게 놓을 때 index의 비율이다. 하나뿐이면 0이다.
inline double EvenRatio(usize index, usize count) noexcept {
    return count > 1 ? static_cast<double>(index) / static_cast<double>(count - 1) : 0.0;
}

} // namespace rocks::rig_nodes

#pragma once

#include <Base/Types.h>
#include <ControlRig/RigNodeContext.h>
#include <ControlRig/RigParentChange.h>
#include <ControlRig/RigValueView.h>
#include <Core/Result.h>

// 부모를 바꾸는 노드가 함께 쓰는 것이다(Docs/Design/ControlRig 9.5, 9.9절).
namespace rocks::rig_nodes {

// 부모를 여럿 갖고 바꿀 수 있는 요소의 번호다. 아니면 WrongElementKind를 알리고 NoElement다.
uint32 FindParentedElement(RigNodeContext& context, const RigValueView& child) noexcept;

// 다른 요소가 따를 수 있는 요소면 parent다. 아니면 WrongElementKind를 알리고 NoElement다.
uint32 RequireParent(RigNodeContext& context, uint32 parent) noexcept;

// Keep Global 핀이다.
inline RigParentChange ReadParentChange(const RigValueView& isKept) noexcept {
    return isKept.Get<bool>() ? RigParentChange::KeepGlobal : RigParentChange::KeepLocal;
}

// 부모를 바꾸지 못한 까닭을 child의 것으로 알린다. 종류와 수는 먼저 확인했어야 한다.
void ReportParentChange(RigNodeContext& context, uint32 child,
                        const Result<void>& changed) noexcept;

} // namespace rocks::rig_nodes

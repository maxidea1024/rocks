#pragma once

#include "RigAim.h"

#include <Base/Types.h>
#include <ControlRig/RigNodePin.h>
#include <ControlRig/RigNodePinList.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>

// 목표를 자리나 방향으로 받고, 다른 요소를 기준으로도 받는 핀이다(Docs/Design/ControlRig 13.3절).
namespace rocks::rig_nodes {

// value 핀과, isInSpace면 space 핀을 더한다.
Result<void> AddGoalPins(RigNodePinList& pins, const RigNodePin& value, const RigNodePin& space,
                         bool isInSpace) noexcept;

// AddGoalPins가 더한 핀 하나나 둘을 읽고 next를 그 다음으로 옮긴다. 거짓이면 오류를 알렸다.
bool ReadGoalPins(RigNodeContext& context, Span<const RigValueView> inputs, uint32& next,
                  RigTargetKind kind, bool isInSpace, RigAimGoal& out) noexcept;

} // namespace rocks::rig_nodes

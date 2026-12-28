#pragma once

#include <Base/Types.h>
#include <ControlRig/RigElementKey.h>
#include <ControlRig/RigExecutionContext.h>
#include <ControlRig/RigValueView.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>

// 요소를 더하고 빼는 노드가 함께 쓰는 것이다(Docs/Design/ControlRig 9.9절).
namespace rocks::rig_nodes {

// 새 요소나 바꿀 요소의 부모를 읽는다. 빈 이름이면 부모가 없는 것이고 out은 NoElement다. 거짓이면
// 적은 부모가 없거나 부모가 될 수 없고, 까닭을 알렸다.
bool ReadBuildParent(RigNodeContext& context, const RigValueView& value, uint32& out) noexcept;

// 새 요소의 이름이다. 같은 종류에 그 이름이 있으면 번호를 2부터 붙여 빈 것을 찾는다(UE
// GetUniqueName). 이미 붙은 번호는 뗀다: hand_5가 겹치면 hand_2다. 빈 이름이면 InvalidValue를
// 알리고 빈 이름이다.
Name FindFreeName(RigExecutionContext& context, const RigElementKey& wanted) noexcept;

// RigHierarchyBuilder의 오류를 element의 것으로 알린다. 종류와 값은 먼저 확인했어야 한다.
void ReportBuild(RigNodeContext& context, const RigElementKey& element, ErrorCode error) noexcept;

} // namespace rocks::rig_nodes

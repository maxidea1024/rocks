#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

namespace rocks {

// IK Rig 노드의 키다(AnimationNodeType::key).
inline constexpr StringView IkRigNodeKey = "IkRig.Solve";

// 노드 하나가 핀으로 받는 목표 수의 상한이다. 목표마다 핀이 넷까지이고, 노드의 핀은 모두
// AnimationNodePinList::MaxPins(256)개까지다.
inline constexpr uint32 MaxIkGoalPins = 60;

} // namespace rocks

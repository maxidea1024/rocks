#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

namespace rocks {

// Control Rig 노드의 키다(AnimationNodeType::key).
inline constexpr StringView ControlRigNodeKey = "ControlRig.Run";

// 노드 하나가 핀으로 내는 변수와 컨트롤의 상한이다. 하나에 핀이 셋까지이고, 노드의 핀은 모두
// AnimationNodePinList::MaxPins(256)개까지다.
inline constexpr uint32 MaxControlRigPins = 40;

// 노드 하나가 차례로 실행하는 이벤트의 상한이다.
inline constexpr uint32 MaxControlRigEvents = 8;

} // namespace rocks

#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

namespace rocks {

// Pose Retarget 노드의 키다(AnimationNodeType::key).
inline constexpr StringView PoseRetargetNodeKey = "PoseRetarget.Run";

// 노드 하나가 핀으로 받는 게임 값 수의 상한이다.
inline constexpr uint32 MaxRetargetValuePins = 64;

} // namespace rocks

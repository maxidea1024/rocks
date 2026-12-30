#pragma once

#include "FlyCamera.h"

#include <Base/Types.h>

namespace rocks::input {

class InputState;

} // namespace rocks::input

namespace rocks::detail {

// input과 gamepad번째 패드에서 자유 카메라의 조작을 읽는다(Docs/Design/GameplayDebugger 5.2절의
// 표). 둘레 돌기를 켜는 O는 읽지 않는다.
ROCKS_GAMEPLAYDEBUGGER_API FlyCameraInput ReadFlyCameraInput(const input::InputState& input,
                                                             uint32 gamepad) noexcept;

} // namespace rocks::detail

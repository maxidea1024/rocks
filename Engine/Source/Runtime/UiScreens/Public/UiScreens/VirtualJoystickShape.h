#pragma once

#include <Core/Math/Vector2.h>

namespace rocks::ui {

// 컨트롤 하나를 그릴 자리다(VirtualJoystickState::Shape — 화면과 같은 단위). 배경을 먼저, 엄지를
// 그 위에 그린다.
struct VirtualJoystickShape {
    Vec2 backgroundCenter;
    Vec2 backgroundSize;
    Vec2 thumbCenter;
    Vec2 thumbSize;
    // 손가락이 닿으면 잡는 상자다. 제자리에 있고 그림을 따라 옮겨 가지 않는다.
    Vec2 touchCenter;
    Vec2 touchSize;
    // 손가락이 잡고 있는지다(시작 지연 중은 거짓).
    bool held = false;

    bool operator==(const VirtualJoystickShape&) const noexcept = default;
};

} // namespace rocks::ui

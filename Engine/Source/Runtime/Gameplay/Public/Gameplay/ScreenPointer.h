#pragma once

#include <Core/Math/Vector2.h>
#include <World/Pointer/PointerHitSource.h>

namespace rocks {

// 이번 프레임의 마우스나 손가락 하나다(ScreenHitTarget이 받는다).
struct ScreenPointer {
    PointerHitSource source = PointerHitSource::Mouse;
    // 손가락 번호다(0부터 — 마우스면 0).
    uint8 finger = 0;
    // 게임 viewport의 픽셀이다(PlayerSceneView::rectMin과 같은 좌표).
    Vec2 position{};
    // 화면을 가리키고 있다. 커서가 숨었거나, 화면 밖이거나, UI가 가리거나, 손가락을 뗐으면
    // 거짓이다.
    bool isOver = false;
};

} // namespace rocks

#pragma once

#include <Core/Math/Vector2.h>
#include <Core/Text/StringView.h>
#include <InputActions/InputKey.h>
#include <Object/ObjectHandle.h>
#include <World/Pointer/PointerHitSource.h>

namespace rocks {

// 눌림 영역에 일어난 일이다.
enum class ScreenHitEventKind : uint8 {
    Pressed,
    // 누른 영역에 온다. 밖에서 놓아도 온다(inside가 거짓).
    Released,
    Entered,
    Left
};

// ScreenCanvasSource::OnHitArea가 받는 값이다. 그 호출 동안만 쓴다.
struct ScreenHitEvent {
    ScreenHitEventKind kind = ScreenHitEventKind::Pressed;
    // AddHitArea에 준 이름이다.
    StringView name;
    // 이 입력을 낸 플레이어와 그 PlayerController다.
    ObjectHandle player;
    ObjectHandle controller;
    PointerHitSource source = PointerHitSource::Mouse;
    // 손가락 번호다(0부터 — 마우스면 0). 마우스와 손가락마다 따로 누르고 들어온다.
    uint8 finger = 0;
    // 누르거나 놓은 단추다. 손가락과 들어옴·나감이면 비어 있다(IsValid가 거짓).
    input::InputKey key;
    // ScreenCanvas와 같은 좌표의 포인터 자리다.
    Vec2 position{};
    // Pressed와 Entered는 늘 참이고 Left는 거짓이다. Released면 영역 안에서 놓았는지다. 단추처럼
    // 쓰려면 참일 때만 동작한다.
    bool inside = false;
    // Released일 때, 사람이 놓은 것이 아니다: 창이 포인터를 잃었거나, 영역이 없어졌거나, 화면이
    // 가려졌다.
    bool cancelled = false;
};

} // namespace rocks

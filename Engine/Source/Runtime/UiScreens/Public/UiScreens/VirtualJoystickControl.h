#pragma once

#include <Core/Math/Vector2.h>
#include <InputActions/InputKey.h>

namespace rocks::ui {

// 화면 터치 조작의 컨트롤 하나다(UE SVirtualJoystick::FControlInfo에서 그림을 뺀 것 —
// Docs/Design/TouchInput.ko.md 5.3절). TouchControlsAsset::BuildControls가 만든다.
//
// 위치와 크기 값: 음수면 오른쪽·아래 가장자리 기준이고, 절댓값이 1 이하면 화면에 대한 비율, 1을
// 넘으면 길이(1024 기준 — 화면 긴 변 / 1024를 곱한다)다.
struct VirtualJoystickControl {
    // 참이면 잡은 동안 mainKey가 눌리는 버튼이다. 거짓이면 스틱이다.
    bool treatAsButton = false;
    Vec2 center;
    Vec2 visualSize;
    Vec2 thumbSize;
    Vec2 interactionSize;
    Vec2 inputScale{1.0f, 1.0f};
    // 보낼 키다(패드 버튼·패드 1D 축·키보드). None이면 보내지 않는다. 스틱은 mainKey가 가로,
    // altKey가 세로(위가 +)다. 버튼은 altKey를 쓰지 않는다.
    input::InputKey mainKey;
    input::InputKey altKey;
};

} // namespace rocks::ui

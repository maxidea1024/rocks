#pragma once

namespace rocks::ui {

// 화면 터치 조작 전체의 설정이다(UE SVirtualJoystick::SetGlobalParameters —
// Docs/Design/TouchInput.ko.md 5.3절). 기본값은 UE UTouchInterface와 같다.
struct VirtualJoystickSettings {
    // 조작 중과 쉬는 중의 불투명도(0–1)다.
    float activeOpacity = 1.0f;
    float inactiveOpacity = 0.1f;
    // 손을 뗀 뒤 불투명도를 내리기까지의 시간이다.
    float timeUntilDeactiveMs = 500.0f;
    // 그 뒤 컨트롤이 제자리로 돌아가기까지의 시간이다. 0이면 돌아가지 않는다.
    float timeUntilResetMs = 2000.0f;
    // 닿고 나서 조작이 시작되기까지의 시간이다. 0이면 바로 시작한다.
    float activationDelayMs = 0.0f;
    // 처음 보이기까지의 시간이다. preventRecenter면 듣지 않는다(UE와 같다).
    float startupDelayMs = 0.0f;
    // 참이면 누른 자리로 중심을 옮기지 않고, 늘 조작 중으로 본다.
    bool preventRecenter = false;
};

} // namespace rocks::ui

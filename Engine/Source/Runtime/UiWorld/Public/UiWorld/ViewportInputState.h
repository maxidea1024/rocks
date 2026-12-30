#pragma once

#include <UiScreens/MouseCaptureMode.h>
#include <UiScreens/MouseLockMode.h>

namespace rocks {

// viewport 하나의 입력 상태다(UE UGameViewportClient의 입력 무시·capture·잠금·capture 중 커서
// 숨김 — Docs/Design/UiToolkit 51.5·51.6절). 첫 값은 UE 엔진 입력 설정 기본값(InputSettings.cpp
// 50–51행)이다. PlayerScreenUi::SetInputMode와 화면 입력 설정 적용이 바꾼다. 상대 이동(UE high
// precision)은 상태가 아니라 capture를 거는 쪽이 정한다(GameViewportUi::CaptureNow는 늘 상대 이동,
// 누름 capture는 커서 숨김에 따라 — 51.6절 UG2a 3항).
struct ViewportInputState {
    // 게임 입력을 무시한다(UE SetIgnoreInput — UiOnly).
    bool ignoreInput = false;
    ui::MouseCaptureMode captureMode =
        ui::MouseCaptureMode::CapturePermanentlyIncludingInitialMouseDown;
    ui::MouseLockMode lockMode = ui::MouseLockMode::LockOnCapture;
    // capture 동안 커서를 숨긴다(UE SetHideCursorDuringCapture). PC 커서가 보일 때만 뜻이 있다.
    bool hideCursorDuringCapture = false;
};

} // namespace rocks

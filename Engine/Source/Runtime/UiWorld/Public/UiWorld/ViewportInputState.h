#pragma once

#include <UiWorld/MouseCaptureMode.h>
#include <UiWorld/MouseLockMode.h>

namespace rocks {

// viewport 하나의 입력 상태다(UE UGameViewportClient의 입력 무시·capture·잠금·capture 중 커서
// 숨김과 FSceneViewport의 high precision — Docs/Design/UiToolkit 51.5절). 첫 값은 UE 엔진 입력 설정
// 기본값(InputSettings.cpp 50–51행)이다. PlayerScreenUi::SetInputMode가 모드 구조체로 바꾼다.
struct ViewportInputState {
    // 게임 입력을 무시한다(UE SetIgnoreInput — UiOnly).
    bool ignoreInput = false;
    MouseCaptureMode captureMode = MouseCaptureMode::CapturePermanentlyIncludingInitialMouseDown;
    MouseLockMode lockMode = MouseLockMode::LockOnCapture;
    // capture 동안 커서를 숨긴다(UE SetHideCursorDuringCapture).
    bool hideCursorDuringCapture = false;
    // capture 동안 상대 이동을 쓴다(UE UseHighPrecisionMouseMovement — GameOnly).
    bool relativeMovement = false;
};

} // namespace rocks

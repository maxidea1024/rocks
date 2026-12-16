#pragma once

#include <UiScreens/MouseCaptureMode.h>
#include <UiScreens/MouseLockMode.h>
#include <UiScreens/ScreenInputMode.h>

namespace rocks::ui {

// 활성 화면의 입력 설정이다(UE FUIInputConfig — Docs/Design/UiToolkit 21.3·51.6절). 기본값은 UE
// 기본 생성자와 같다: Menu·NoCapture·DoNotLock(UIActionRouterTypes.cpp 684–688행), capture 중 커서
// 숨김 참·이동·시선 무시 거짓(UIActionBindingHandle.h 123·126·145행). 라우터가 바뀔 때마다
// ScreenInputHost에 적용한다.
//
// 사용 예(영구 capture로 마우스 시선을 쓰는 게임 화면 — 잠금은 LockOnCapture로 고른다):
//   screen.SetInputConfig(ScreenInputConfig::WithCapture(
//       ScreenInputMode::Game, MouseCaptureMode::CapturePermanently, true));
ROCKS_STRUCT()
struct ScreenInputConfig {
    ROCKS_GENERATED_BODY()

    // capture 모드에 맞는 잠금 모드를 고른 설정이다(UE 세 인자 생성자 — UIActionRouterTypes.cpp
    // 690–704행): 영구 capture면 LockOnCapture, 아니면 DoNotLock. 영구 capture 화면이 모르고 잠금
    // 없이 남지 않게 한다. 이동·시선 무시는 기본값(거짓)이다.
    static ScreenInputConfig WithCapture(ScreenInputMode inputMode, MouseCaptureMode capture,
                                         bool hideCursor) noexcept {
        ScreenInputConfig config;
        config.mode = inputMode;
        config.captureMode = capture;
        config.lockMode =
            IsPermanentCapture(capture) ? MouseLockMode::LockOnCapture : MouseLockMode::DoNotLock;
        config.hideCursorDuringCapture = hideCursor;
        return config;
    }

    ROCKS_PROPERTY(Edit, Category = "Input", DisplayName = "Input Mode")
    ScreenInputMode mode = ScreenInputMode::Menu;
    ROCKS_PROPERTY(Edit, Category = "Input", DisplayName = "Mouse Capture Mode")
    MouseCaptureMode captureMode = MouseCaptureMode::NoCapture;
    ROCKS_PROPERTY(Edit, Category = "Input", DisplayName = "Mouse Lock Mode")
    MouseLockMode lockMode = MouseLockMode::DoNotLock;
    ROCKS_PROPERTY(Edit, Category = "Input", DisplayName = "Hide Cursor During Viewport Capture")
    bool hideCursorDuringCapture = true;
    ROCKS_PROPERTY(Edit, Category = "Input", DisplayName = "Ignore Move Input")
    bool ignoreMove = false;
    ROCKS_PROPERTY(Edit, Category = "Input", DisplayName = "Ignore Look Input")
    bool ignoreLook = false;

    bool operator==(const ScreenInputConfig&) const noexcept = default;
};

} // namespace rocks::ui

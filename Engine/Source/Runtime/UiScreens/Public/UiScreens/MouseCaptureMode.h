#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::ui {

// 게임 viewport의 마우스 capture 모드다(UE EMouseCaptureMode — EngineBaseTypes.h 40–52행,
// Docs/Design/UiToolkit 51.5·51.6절). capture 중 포인터는 UI를 거치지 않고 게임으로 간다. 화면 입력
// 설정(ScreenInputConfig::captureMode)에 저장되므로 리플렉션 열거다.
ROCKS_ENUM()
enum class MouseCaptureMode : uint8 {
    // capture하지 않는다.
    NoCapture,
    // UI가 처리하지 않은 누름에서 영구 capture한다. capture를 건 누름은 게임에 주지 않는다.
    CapturePermanently,
    // 영구 capture하고 capture를 건 누름도 게임에 준다(UE 엔진 기본).
    CapturePermanentlyIncludingInitialMouseDown,
    // 누르는 동안만 capture한다(놓으면 푼다).
    CaptureDuringMouseDown,
    // 오른쪽 버튼을 누르는 동안만 capture한다.
    CaptureDuringRightMouseDown
};

// 영구 capture 모드인지다(포커스를 되찾거나 설정을 적용할 때 바로 capture한다).
constexpr bool IsPermanentCapture(MouseCaptureMode mode) noexcept {
    return mode == MouseCaptureMode::CapturePermanently ||
           mode == MouseCaptureMode::CapturePermanentlyIncludingInitialMouseDown;
}

} // namespace rocks::ui

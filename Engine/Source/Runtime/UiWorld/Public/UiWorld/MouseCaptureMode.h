#pragma once

#include <Base/Types.h>

namespace rocks {

// 게임 viewport의 마우스 capture 모드다(UE EMouseCaptureMode — EngineBaseTypes.h 40–52행,
// Docs/Design/UiToolkit 51.5절). capture 중 포인터는 UI를 거치지 않고 게임으로 간다.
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

} // namespace rocks

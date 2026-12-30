#pragma once

#include <Base/Types.h>

namespace rocks {

// GameViewportUi::RouteInput의 결과다(Docs/Design/UiToolkit 51.5절).
enum class InputRoute : uint8 {
    // UI가 처리했거나 게임 입력을 무시하는 모드다. 게임에 주지 않는다.
    ToUi,
    // 게임에 준다.
    ToGame,
    // viewport가 capture를 거는 데 썼다(CapturePermanently의 첫 누름 — UE
    // bConsumeCaptureMouseDown). 게임에도 UI에도 주지 않는다.
    Consumed
};

} // namespace rocks

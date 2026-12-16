#pragma once

#include <Object/ObjectRegistry.h>
#include <UiScreens/MouseLockMode.h>

namespace rocks {

// UI가 먼저 받고 처리하지 않은 입력은 게임에 주는 모드다(UE FInputModeGameAndUI, Docs/Design/
// UiToolkit 51.5절). 누르는 동안 capture하고, 걸린 capture를 푼다.
struct InputModeGameAndUi {
    // focus를 줄 Widget handle(엔진 Registry)이다. 비면 focus를 바꾸지 않는다.
    ObjectHandle focus{};
    ui::MouseLockMode lockMode = ui::MouseLockMode::DoNotLock;
    bool hideCursorDuringCapture = true;
};

} // namespace rocks

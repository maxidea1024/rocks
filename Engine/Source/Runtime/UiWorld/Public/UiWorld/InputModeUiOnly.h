#pragma once

#include <Object/ObjectRegistry.h>
#include <UiScreens/MouseLockMode.h>

namespace rocks {

// UI만 입력을 받는 모드다(UE FInputModeUIOnly — PlayerController.h 126행대, Docs/Design/UiToolkit
// 51.5절). 게임 입력을 무시하고 capture하지 않으며, 걸린 capture를 푼다.
struct InputModeUiOnly {
    // focus를 줄 Widget handle(엔진 Registry)이다. 비면 focus를 바꾸지 않는다(UE
    // SetFocusAndLocking).
    ObjectHandle focus{};
    // UE 기본은 전체 화면일 때만 가둔다.
    ui::MouseLockMode lockMode = ui::MouseLockMode::LockInFullscreen;
};

} // namespace rocks

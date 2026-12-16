#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::ui {

// 화면이 활성일 때 입력이 어디로 가는지다(UE ECommonInputMode). Menu는 게임 입력을 막고, Game은
// 화면 동작을 처리하지 않고, GameAndMenu는 둘 다다(Docs/Design/UiToolkit 21.3·51.6절).
ROCKS_ENUM()
enum class ScreenInputMode : uint8 {
    Game,
    Menu,
    GameAndMenu
};

} // namespace rocks::ui

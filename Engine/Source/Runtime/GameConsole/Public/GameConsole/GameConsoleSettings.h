#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>

namespace rocks {

// 게임 안 콘솔 창의 설정이다(설정 branch Game, 섹션 GameConsole — Docs/Design/GameConsole.ko.md
// 4장).
//
// 사용 예(Game.json5):
//   { "GameConsole": { "keys": ["F9", "Tilde"] } }
ROCKS_STRUCT(Settings(Branch = "Game", Section = "GameConsole"), DisplayName = "Game Console",
             Help = "Keys and size of the in-game console window.")
struct GameConsoleSettings {
    ROCKS_GENERATED_BODY()

    explicit GameConsoleSettings(Allocator& allocator) noexcept : keys(allocator) {
    }

    // 여닫는 키다(UE ConsoleKeys). 입력 액션과 같은 이름으로 적는다. 비었으면 F9다. 모르는 이름은
    // Warning을 남기고 뺀다.
    ROCKS_PROPERTY(Edit, Category = "Input",
                   Help = "Keys that open and close the console. Empty means F9.")
    Array<String> keys;
    // 창 높이가 화면에서 차지하는 몫이다(0.2–1, 벗어나면 가까운 끝으로 맞춘다). 창의 아래 테두리를
    // 끌면 사용자 설정에 적는다.
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Window",
                   Help = "Share of the screen height that the console covers, from 0.2 to 1.")
    float heightRatio = 0.45f;
};

} // namespace rocks

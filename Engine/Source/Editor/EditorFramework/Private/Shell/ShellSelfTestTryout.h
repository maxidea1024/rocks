#pragma once

#include <Core/Memory/Allocator.h>

namespace rocks::ui {

class UiWindowSet;

} // namespace rocks::ui

namespace rocks::editor {

class ShellAssets;
class ShellLevels;
class ShellTryout;

// 셸 Tryout self-test다(Docs/Design/RocksStrata 35.13절 6 — ST10b3, self-test 프로젝트에서만): 레벨
// 없이는 Play·Stop이 꺼져 있고 Esc가 지나간다. 레벨을 만들어 열고 Actor 둘을 Spawn한 뒤 Play
// 단축키(Alt+P)를 처리하면 다음 셸 프레임에 세션이 Running이고 편입 Actor가 둘이며 Play는 꺼지고
// Stop이 켜진다. Stop 단축키(Esc) 뒤 다음 프레임에 세션이 없고 Play가 다시 켜진다. 다시 Play한 뒤
// 레벨을 닫으면 다음 프레임에 세션이 끝난다. 고정 프레임 delta로 돈다. 실패한 검사마다 Error 로그를
// 남기고 거짓이다. 끝나면 레벨이 닫혀 있다.
bool RunTryoutSelfTest(Allocator& allocator, ui::UiWindowSet& windows, ShellAssets& assets,
                       ShellLevels& levels, ShellTryout& tryout) noexcept;

} // namespace rocks::editor

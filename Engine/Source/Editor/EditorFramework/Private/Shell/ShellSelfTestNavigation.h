#pragma once

#include <Core/Memory/Allocator.h>

namespace rocks::ui {

class UiWindowSet;

} // namespace rocks::ui

namespace rocks::editor {

class MenuRegistry;
class ShellAssets;
class ShellLevels;
class ShellNavigationBuild;
class ShellNavigationPreferences;

// navmesh 짓기 검사가 보는 셸의 것이다.
struct ShellNavigationParts {
    MenuRegistry* menus = nullptr;
    ShellNavigationBuild* build = nullptr;
    ShellNavigationPreferences* preferences = nullptr;
};

// 셸의 navmesh 짓기 self-test다(Docs/Design/Navigation 15.8절, self-test 프로젝트에서만): Build
// 메뉴의 항목과 레벨이 없을 때 꺼짐. 레벨에 바닥과 경계 volume을 놓으면 저절로 지어진다. 자동
// 갱신을 끄고 바닥을 옮기면 다시 지으라고 알리고(화면을 찍는다), Build Paths가 새 자리에 지으며
// 레벨이 dirty가 된다. 저장하고 다시 열면 짓지 않고도 navmesh가 있다. 설정은 돌려놓는다. 실패한
// 검사마다 Error 로그를 남기고 거짓이다. 끝나면 레벨이 닫혀 있다.
bool RunNavigationSelfTest(Allocator& allocator, ui::UiWindowSet& windows, ShellAssets& assets,
                           ShellLevels& levels, const ShellNavigationParts& navigation) noexcept;

} // namespace rocks::editor

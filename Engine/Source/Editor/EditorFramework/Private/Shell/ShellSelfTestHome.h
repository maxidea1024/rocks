#pragma once

#include <Core/Memory/Allocator.h>

namespace rocks::ui {

class UiWindow;
class UiWindowSet;

} // namespace rocks::ui

namespace rocks::editor {

class PanelRegistry;
class RecentProjects;
class ShellExtensions;
class ShellLevels;
class ShellMajorTabs;
class ShellMenuBar;
class ShellSceneRendering;
struct ShellContent;

// Home 탭 검사가 보는 주 창 부품이다. 모두 셸 실행 수명이다.
struct ShellHomeParts {
    ShellMajorTabs& majorTabs;
    ShellMenuBar& levelBar;
    ShellMenuBar& homeBar;
};

// 주 창 Home 탭 self-test다(Docs/Design/RocksStrata 43.4.4절 8). 레벨 탭으로 시작했는지 본 뒤 Home
// 탭 머리를 눌러 화면·메뉴 막대·레벨 단축키가 듣지 않음을 보고 HomeTab.ppm에 캡처한다. 이어서
// Output Log를 열면 레벨 탭이 앞에 오고 단축키가 다시 듣는지 본다. 열린 레벨이 없을 때 부른다.
// 끝나면 레벨 탭이 앞이고 Output Log는 닫혀 있다. 실패는 Error 로그와 거짓이다.
bool RunHomeTabSelfTest(Allocator& allocator, ui::UiWindowSet& windows, ui::UiWindow& primary,
                        const ShellContent& content, PanelRegistry& panels, ShellLevels& levels,
                        const ShellHomeParts& home) noexcept;

// 레벨 탭 이름 검사다: 열린 레벨 이름이 보이고, 편집하면 `*`가 붙는다. 넣은 Actor는 undo로 뺀다.
// 레벨이 열려 있을 때 부른다. 실패는 Error 로그와 거짓이다.
bool RunLevelTabTitleSelfTest(Allocator& allocator, ui::UiWindowSet& windows, ShellLevels& levels,
                              const ShellMajorTabs& majorTabs) noexcept;

// 프로젝트 썸네일 검사다(43.4.5절 7): 지금 레벨 viewport를 self-test 프로젝트의 썸네일로 찍고, 그
// 프로젝트를 최근 목록에 넣어 Home 탭 타일에 그림이 보이는지 HomeTabPicture.ppm에 캡처한다. 레벨이
// 열려 있고 viewport가 그려진 뒤에, self-test 프로젝트에서만 부른다. 끝나면 레벨 탭이 앞이다.
// recent는 self-test 폴더에서 읽은 목록이어야 한다. 실패는 Error 로그와 거짓이다.
bool RunProjectPictureSelfTest(Allocator& allocator, ui::UiWindowSet& windows,
                               ui::UiWindow& primary, const ShellLevels& levels,
                               const ShellExtensions& extensions, ShellSceneRendering& scenes,
                               RecentProjects& recent, ShellMajorTabs& majorTabs) noexcept;

} // namespace rocks::editor

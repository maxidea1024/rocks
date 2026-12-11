#pragma once

#include <EditorFramework/Menus/MenuRegistry.h>

#include <Core/Text/StringView.h>

namespace rocks::platform {
class Window;
} // namespace rocks::platform

namespace rocks::editor {

class PanelRegistry;
class RecentProjects;
class ShellFileNotices;
class ShellLayout;
class ShellLevels;
class ShellProjectSwitch;

// 셸 주 메뉴 이름이다(Docs/Design/RocksStrata 25장 STD81 — UE MainFrame.MainMenu.*). 기능 모듈이
// 이 이름으로 묶음·항목을 더한다.
inline constexpr StringView ShellMainMenuName = "Shell.MainMenu";
inline constexpr StringView ShellFileMenuName = "Shell.MainMenu.File";
inline constexpr StringView ShellEditMenuName = "Shell.MainMenu.Edit";
inline constexpr StringView ShellWindowMenuName = "Shell.MainMenu.Window";
inline constexpr StringView ShellHelpMenuName = "Shell.MainMenu.Help";
// File › Recent Projects 하위 메뉴다(30.4절 8 ST7c3).
inline constexpr StringView ShellRecentProjectsMenuName = "Shell.MainMenu.File.RecentProjects";
// 셸 묶음 이름이다(자리 대상).
inline constexpr StringView ShellFileProjectSection = "FileProject";
inline constexpr StringView ShellFileLevelSection = "FileLevel";
inline constexpr StringView ShellExitSection = "Exit";
inline constexpr StringView ShellEditHistorySection = "EditHistory";
inline constexpr StringView ShellWindowPanelsSection = "WindowPanels";
inline constexpr StringView ShellWindowLayoutSection = "WindowLayout";
inline constexpr StringView ShellHelpAboutSection = "HelpAbout";
// 셸 항목 이름이다(막대 메뉴 항목은 하위 메뉴 이름의 끝 이름).
inline constexpr StringView ShellExitEntry = "Exit";
inline constexpr StringView ShellSaveLevelEntry = "SaveCurrentLevel";
inline constexpr StringView ShellOpenProjectEntry = "OpenProject";
inline constexpr StringView ShellRecentProjectsEntry = "RecentProjects";
inline constexpr StringView ShellRecentProjectsSection = "RecentProjectsList";

// 셸 주 메뉴 등록이다(STD81). 셸 소유자로 막대 `Shell.MainMenu`와 File·Edit·Window·Help 메뉴, 셸
// 묶음(레벨 몫은 동적 묶음 — 글이 기록부 제목을 따른다)과 File의 프로젝트 묶음(Open Project...·
// Recent Projects — 30.4절 8 ST7c3)을 올린다. 메뉴 글자는 Loc이라 그 창의
// 언어로 보인다. 소멸·Reset이 소유자를 놓는다. 재료(등록부·패널 등록부·배치·레벨)는 이 객체보다
// 오래 산다. 소유 스레드 전용이다.
class ShellMenus {
public:
    ShellMenus(MenuRegistry& registry, PanelRegistry& panels, ShellLayout& layout,
               ShellLevels& levels, ShellFileNotices& fileNotices, RecentProjects& recent,
               ShellProjectSwitch& projects) noexcept;

    ShellMenus(const ShellMenus&) = delete;
    ShellMenus& operator=(const ShellMenus&) = delete;

    // 셸 메뉴를 등록한다(두 번 부르면 AlreadyExists). 오류는 등록부의 것이다.
    Result<void> Register() noexcept;
    // Exit가 닫기를 요청할 주 창이다(창 조립 뒤). 없으면 Exit는 Warning만 남긴다.
    void AttachWindow(platform::Window& window) noexcept;
    // 소유자를 놓는다(셸 메뉴가 모두 빠진다).
    void Reset() noexcept;

private:
    Result<void> RegisterFile() noexcept;
    Result<void> RegisterProjectEntries() noexcept;
    Result<void> RegisterEdit() noexcept;
    Result<void> RegisterWindow() noexcept;
    Result<void> RegisterHelp() noexcept;
    void RequestExit() const noexcept;

    MenuRegistry& registry_;
    PanelRegistry& panels_;
    ShellLayout& layout_;
    ShellLevels& levels_;
    ShellFileNotices& fileNotices_;
    RecentProjects& recent_;
    ShellProjectSwitch& projects_;
    MenuOwnerToken owner_;
    platform::Window* window_ = nullptr;
};

} // namespace rocks::editor

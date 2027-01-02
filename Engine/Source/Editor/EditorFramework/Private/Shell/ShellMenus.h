#pragma once

#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Panels/PanelMenuPlace.h>
#include <EditorFramework/Shell/ShellMenuNames.h>

#include <Core/Text/StringView.h>

namespace rocks::platform {
class Window;
} // namespace rocks::platform

namespace rocks::ui {
class CommandList;
} // namespace rocks::ui

namespace rocks::editor {

class PanelRegistry;
class ProjectsWindow;
class RecentProjects;
class ShellFileNotices;
class ShellLayout;
class ShellLevels;
class ShellAboutWindow;
class ShellProjectSwitch;

// 셸 항목 이름이다(막대 메뉴 항목은 하위 메뉴 이름의 끝 이름).
inline constexpr StringView ShellExitEntry = "Exit";
inline constexpr StringView ShellNewLevelEntry = "NewLevel";
inline constexpr StringView ShellOpenLevelEntry = "OpenLevel";
inline constexpr StringView ShellSaveLevelEntry = "SaveCurrentLevel";
inline constexpr StringView ShellSaveAllEntry = "SaveAll";
inline constexpr StringView ShellChooseFilesToSaveEntry = "ChooseFilesToSave";
inline constexpr StringView ShellNewProjectEntry = "NewProject";
inline constexpr StringView ShellOpenProjectEntry = "OpenProject";
inline constexpr StringView ShellRecentProjectsEntry = "RecentProjects";
inline constexpr StringView ShellRecentProjectsSection = "RecentProjectsList";

// 셸 주 메뉴 등록이다(STD81). 셸 소유자로 막대 `Shell.MainMenu`와 File·Edit·Window·Help 메뉴, 셸
// 묶음(레벨 몫은 동적 묶음 — 글이 기록부 제목을 따른다)과 File의 프로젝트 묶음(New Project...·
// Open Project...·Recent Projects — 30.4절 8 ST7c3, 43.4.3절 8), Home 탭의 막대
// `Shell.HomeMenu`(43.4.4절)를 올린다. 메뉴 글자는 Loc이라 그 창의 언어로 보인다. 소멸·Reset이
// 소유자를 놓는다. 재료(등록부·패널 등록부·배치·레벨)는 이 객체보다 오래 산다. 소유 스레드
// 전용이다.
class ShellMenus {
public:
    ShellMenus(MenuRegistry& registry, PanelRegistry& panels, ShellLayout& layout,
               ShellLevels& levels, ShellFileNotices& fileNotices, RecentProjects& recent,
               ShellProjectSwitch& projects, ProjectsWindow& projectsWindow,
               ShellAboutWindow& about) noexcept;

    ShellMenus(const ShellMenus&) = delete;
    ShellMenus& operator=(const ShellMenus&) = delete;

    // 셸 메뉴를 등록한다(두 번 부르면 AlreadyExists). 오류는 등록부의 것이다.
    Result<void> Register() noexcept;
    // Exit가 닫기를 요청할 주 창이다(창 조립 뒤). 없으면 Exit는 Warning만 남긴다.
    void AttachWindow(platform::Window& window) noexcept;
    // Enable Fullscreen을 commands에 잇는다. 이 객체보다 commands가 오래 살면 부른 쪽이 먼저 푼다.
    Result<void> MapFullscreenCommand(ui::CommandList& commands) noexcept;
    // 소유자를 놓는다(셸 메뉴가 모두 빠진다).
    void Reset() noexcept;

private:
    Result<void> RegisterFile() noexcept;
    // Home 탭의 막대와 File·Edit 메뉴다(43.4.4절 STD394).
    Result<void> RegisterHome() noexcept;
    // menu 맨 앞에 New Project...·Open Project...·Recent Projects를 더한다.
    Result<void> RegisterProjectEntries(StringView menu) noexcept;
    // 두 File 메뉴가 함께 여는 Recent Projects 하위 메뉴다.
    Result<void> RegisterRecentProjects() noexcept;
    // menu 맨 끝에 Exit를 더한다.
    Result<void> RegisterExit(StringView menu) noexcept;
    // menu 맨 끝에 설정 화면 묶음(Configuration)을 둔다.
    Result<void> RegisterConfiguration(StringView menu) noexcept;
    Result<void> RegisterEdit() noexcept;
    Result<void> RegisterWindow() noexcept;
    Result<void> RegisterTools() noexcept;
    Result<void> RegisterHelp() noexcept;
    // place에 놓인 패널의 항목으로 채우는 묶음을 menu에 더한다.
    Result<void> AddPanelSection(StringView menu, StringView section, Text heading,
                                 PanelMenuPlace place) noexcept;
    // 주 창을 테두리 없는 전체 화면과 창 모드 사이에서 바꾼다(UE ToggleFullscreen_Execute).
    void ToggleFullscreen() const noexcept;
    void RequestExit() const noexcept;

    MenuRegistry& registry_;
    PanelRegistry& panels_;
    ShellLayout& layout_;
    ShellLevels& levels_;
    ShellFileNotices& fileNotices_;
    RecentProjects& recent_;
    ShellProjectSwitch& projects_;
    ProjectsWindow& projectsWindow_;
    ShellAboutWindow& about_;
    MenuOwnerToken owner_;
    platform::Window* window_ = nullptr;
};

} // namespace rocks::editor

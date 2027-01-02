#include "ShellMenus.h"

#include "ShellAboutWindow.h"
#include "ShellFileNotices.h"
#include "ShellLayout.h"
#include "ProjectsWindow.h"
#include "ShellLevels.h"
#include "ShellPanelMenus.h"
#include "ShellProjectSwitch.h"
#include "../Projects/RecentProjects.h"

#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Panels/PanelIcons.h>
#include <EditorFramework/Panels/PanelRegistry.h>

#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>
#include <Platform/File.h>
#include <PlatformWindow/Window.h>
#include <UiFramework/Menus/MenuBuilder.h>

namespace rocks::editor {

namespace {

// 셸 메뉴 글자다(Docs/Design/RocksStrata 16.13절).
constexpr TextLiteral MenuFileText = Loc("Shell.Menu.File", "File");
constexpr TextLiteral MenuEditText = Loc("Shell.Menu.Edit", "Edit");
constexpr TextLiteral EditConfigurationText = Loc("Shell.Menu.Edit.Configuration", "Configuration");
constexpr TextLiteral MenuWindowText = Loc("Shell.Menu.Window", "Window");
constexpr TextLiteral MenuToolsText = Loc("Shell.Menu.Tools", "Tools");
constexpr TextLiteral MenuBuildText = Loc("Shell.Menu.Build", "Build");
constexpr TextLiteral ToolsProgrammingText = Loc("Shell.Menu.Tools.Programming", "Programming");
constexpr TextLiteral ToolsInstrumentationText =
    Loc("Shell.Menu.Tools.Instrumentation", "Instrumentation");
constexpr TextLiteral ToolsDebugText = Loc("Shell.Menu.Tools.Debug", "Debug");
constexpr TextLiteral WindowLevelEditorHeadingText =
    Loc("Shell.Menu.Window.LevelEditorHeading", "Level Editor");
constexpr TextLiteral WindowLogHeadingText = Loc("Shell.Menu.Window.LogHeading", "Log");
constexpr TextLiteral WindowLayoutHeadingText = Loc("Shell.Menu.Window.LayoutHeading", "Layout");
constexpr TextLiteral MenuHelpText = Loc("Shell.Menu.Help", "Help");
constexpr TextLiteral FileOpenHeadingText = Loc("Shell.Menu.File.OpenHeading", "Open");
constexpr TextLiteral FileSaveHeadingText = Loc("Shell.Menu.File.SaveHeading", "Save");
constexpr TextLiteral FileProjectHeadingText = Loc("Shell.Menu.File.ProjectHeading", "Project");
constexpr TextLiteral EditHistoryHeadingText = Loc("Shell.Menu.Edit.HistoryHeading", "History");
constexpr TextLiteral FileExitText = Loc("Shell.Menu.File.Exit", "Exit");
constexpr TextLiteral FileExitHeadingText = Loc("Shell.Menu.File.ExitHeading", "Exit");
constexpr TextLiteral FileExitToolTipText =
    Loc("Shell.Menu.File.ExitToolTip", "Closes Rocks Strata");
constexpr TextLiteral HelpAboutToolTipText =
    Loc("Shell.Menu.Help.AboutToolTip", "Version and platform information");
constexpr TextLiteral HelpApplicationText = Loc("Shell.Menu.Help.Application", "Application");
constexpr TextLiteral HelpAboutText = Loc("Shell.Menu.Help.About", "About Rocks Strata");
constexpr TextLiteral WindowSaveLayoutText = Loc("Shell.Menu.Window.SaveLayout", "Save Layout");
constexpr TextLiteral WindowSaveLayoutToolTipText =
    Loc("Shell.Menu.Window.SaveLayoutToolTip", "Saves the current panel layout");
constexpr TextLiteral WindowResetLayoutText = Loc("Shell.Menu.Window.ResetLayout", "Reset Layout");
constexpr TextLiteral WindowResetLayoutToolTipText =
    Loc("Shell.Menu.Window.ResetLayoutToolTip", "Restores the default panel layout");
constexpr TextLiteral FileNewProjectText = Loc("Shell.Menu.File.NewProject", "New Project...");
constexpr TextLiteral FileNewProjectToolTipText =
    Loc("Shell.Menu.File.NewProjectToolTip", "Opens a window to create a new project");
constexpr TextLiteral FileOpenProjectText = Loc("Shell.Menu.File.OpenProject", "Open Project...");
constexpr TextLiteral FileOpenProjectToolTipText =
    Loc("Shell.Menu.File.OpenProjectToolTip", "Opens a window to choose a project to open");
constexpr TextLiteral FileRecentProjectsText =
    Loc("Shell.Menu.File.RecentProjects", "Recent Projects");

// 프로젝트 창을 mode로 여는 메뉴 동작이다(늘 켜짐, 이미 열려 있으면 앞으로 가져온다).
Delegate<void()> MakeOpenProjects(ProjectsWindow& window, ProjectsWindowMode mode) noexcept {
    ProjectsWindow* projects = &window;
    return Delegate<void()>::CreateLambda([projects, mode]() noexcept { projects->Show(mode); });
}

} // namespace

ShellMenus::ShellMenus(MenuRegistry& registry, PanelRegistry& panels, ShellLayout& layout,
                       ShellLevels& levels, ShellFileNotices& fileNotices, RecentProjects& recent,
                       ShellProjectSwitch& projects, ProjectsWindow& projectsWindow,
                       ShellAboutWindow& about) noexcept
    : registry_(registry), panels_(panels), layout_(layout), levels_(levels),
      fileNotices_(fileNotices), recent_(recent), projects_(projects),
      projectsWindow_(projectsWindow), about_(about) {
}

Result<void> ShellMenus::Register() noexcept {
    if (owner_.IsActive()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto owner = registry_.CreateOwner("EditorFramework");
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    owner_ = Move(owner.Value());
    auto registered =
        registry_.RegisterMenu(owner_, ShellMainMenuName, {.kind = MenuKind::MenuBar});
    // 막대 메뉴다(UE MainFrame.MainMenu — 막대 항목은 하위 메뉴, Tools는 Window 뒤, Build는 Tools
    // 뒤, Help는 맨 끝).
    const struct {
        StringView name;
        StringView menu;
        TextLiteral label;
        MenuInsertPosition position;
    } bar[] = {
        {"File", ShellFileMenuName, MenuFileText, MenuInsertPosition::First},
        {"Edit", ShellEditMenuName, MenuEditText, MenuInsertPosition::Default},
        {"Window", ShellWindowMenuName, MenuWindowText, MenuInsertPosition::Default},
        {"Tools", ShellToolsMenuName, MenuToolsText, MenuInsertPosition::Default},
        {"Build", ShellBuildMenuName, MenuBuildText, MenuInsertPosition::Default},
        {ShellHelpBarEntry, ShellHelpMenuName, MenuHelpText, MenuInsertPosition::Last},
    };
    for (const auto& item : bar) {
        if (!registered) {
            break;
        }

        registered = registry_.RegisterMenu(owner_, item.menu);
        if (registered) {
            registered = registry_.AddEntry(owner_, ShellMainMenuName, {},
                                            {.kind = MenuEntryKind::SubMenu,
                                             .name = item.name,
                                             .label = item.label,
                                             .subMenu = item.menu,
                                             .insert = {.position = item.position}});
        }
    }

    if (registered) {
        registered = RegisterFile();
    }

    if (registered) {
        registered = RegisterEdit();
    }

    if (registered) {
        registered = RegisterWindow();
    }

    if (registered) {
        registered = registry_.RegisterMenu(owner_, ShellOutputLogContextMenuName);
    }

    if (registered) {
        registered = RegisterTools();
    }

    if (registered) {
        registered = RegisterHelp();
    }

    if (registered) {
        registered = RegisterHome();
    }

    if (!registered) {
        owner_.Reset();
    }

    return registered;
}

Result<void> ShellMenus::RegisterFile() noexcept {
    // UE File과 같은 차례다: Open, Save, Project, Exit(Docs/Design/RocksStrata 25장). 글, 단축키,
    // 켜짐은 명령이 정한다.
    const struct {
        StringView section;
        TextLiteral heading;
        StringView name;
        Guid command;
    } entries[] = {
        {ShellFileOpenSection, FileOpenHeadingText, ShellNewLevelEntry, MainFrameNewLevelCommand},
        {ShellFileOpenSection, FileOpenHeadingText, ShellOpenLevelEntry, MainFrameOpenLevelCommand},
        {ShellFileSaveSection, FileSaveHeadingText, ShellSaveLevelEntry, MainFrameSaveLevelCommand},
        {ShellFileSaveSection, FileSaveHeadingText, ShellSaveAllEntry, MainFrameSaveAllCommand},
        {ShellFileSaveSection, FileSaveHeadingText, ShellChooseFilesToSaveEntry,
         MainFrameChooseFilesToSaveCommand},
    };
    StringView section;
    auto added = Result<void>::Success();
    for (const auto& entry : entries) {
        if (added && entry.section != section) {
            section = entry.section;
            added = registry_.AddSection(owner_, ShellFileMenuName,
                                         {.name = section, .heading = entry.heading});
        }

        if (added) {
            added = registry_.AddEntry(
                owner_, ShellFileMenuName, entry.section,
                {.kind = MenuEntryKind::Command, .name = entry.name, .command = entry.command});
        }
    }

    if (added) {
        added = RegisterRecentProjects();
    }

    if (added) {
        added = RegisterProjectEntries(ShellFileMenuName);
    }

    return added ? RegisterExit(ShellFileMenuName) : Move(added);
}

Result<void> ShellMenus::RegisterHome() noexcept {
    auto registered =
        registry_.RegisterMenu(owner_, ShellHomeMenuName, {.kind = MenuKind::MenuBar});
    const struct {
        StringView name;
        StringView menu;
        TextLiteral label;
    } bar[] = {
        {"File", ShellHomeFileMenuName, MenuFileText},
        {"Edit", ShellHomeEditMenuName, MenuEditText},
        {ShellHelpBarEntry, ShellHelpMenuName, MenuHelpText},
    };
    for (const auto& item : bar) {
        if (registered && item.menu != ShellHelpMenuName) {
            registered = registry_.RegisterMenu(owner_, item.menu);
        }

        if (registered) {
            registered = registry_.AddEntry(owner_, ShellHomeMenuName, {},
                                            {.kind = MenuEntryKind::SubMenu,
                                             .name = item.name,
                                             .label = item.label,
                                             .subMenu = item.menu});
        }
    }

    if (registered) {
        registered = RegisterProjectEntries(ShellHomeFileMenuName);
    }

    if (registered) {
        registered = RegisterExit(ShellHomeFileMenuName);
    }

    return registered ? RegisterConfiguration(ShellHomeEditMenuName) : Move(registered);
}

Result<void> ShellMenus::RegisterExit(StringView menu) noexcept {
    auto added = registry_.AddSection(owner_, menu,
                                      {.name = ShellExitSection,
                                       .heading = FileExitHeadingText,
                                       .insert = {.position = MenuInsertPosition::Last}});
    if (added) {
        added = registry_.AddEntry(owner_, menu, ShellExitSection,
                                   {.kind = MenuEntryKind::Separator, .name = "ExitSeparator"});
    }

    if (added) {
        const ShellMenus* self = this;
        added = registry_.AddEntry(owner_, menu, ShellExitSection,
                                   {.kind = MenuEntryKind::Action,
                                    .name = ShellExitEntry,
                                    .label = FileExitText,
                                    .action = {.execute = Delegate<void()>::CreateLambda(
                                                   [self]() noexcept { self->RequestExit(); }),
                                               .toolTip = FileExitToolTipText}});
    }

    return added;
}

Result<void> ShellMenus::RegisterProjectEntries(StringView menu) noexcept {
    // File의 Project 묶음이다(UE File › New Project·Open Project·Recent Projects). 앞의 둘은
    // 프로젝트 창을 연다(30장 STD126 개정 17, 43.4.3절 8). Recent Projects는 열 때마다 채우는 하위
    // 메뉴다: 최근 순 전부, 없는 경로·지금 프로젝트는 꺼진다. 비면 하위 메뉴를 보이지 않는다.
    auto added = registry_.AddSection(
        owner_, menu, {.name = ShellFileProjectSection, .heading = FileProjectHeadingText});
    if (added) {
        added = registry_.AddEntry(owner_, menu, ShellFileProjectSection,
                                   {.kind = MenuEntryKind::Action,
                                    .name = ShellNewProjectEntry,
                                    .label = FileNewProjectText,
                                    .action = {.execute = MakeOpenProjects(
                                                   projectsWindow_, ProjectsWindowMode::NewProject),
                                               .toolTip = FileNewProjectToolTipText}});
    }

    if (added) {
        added =
            registry_.AddEntry(owner_, menu, ShellFileProjectSection,
                               {.kind = MenuEntryKind::Action,
                                .name = ShellOpenProjectEntry,
                                .label = FileOpenProjectText,
                                .action = {.execute = MakeOpenProjects(
                                               projectsWindow_, ProjectsWindowMode::OpenProject),
                                           .toolTip = FileOpenProjectToolTipText}});
    }

    const RecentProjects* recent = &recent_;
    if (added) {
        added = registry_.AddEntry(
            owner_, menu, ShellFileProjectSection,
            {.kind = MenuEntryKind::SubMenu,
             .name = ShellRecentProjectsEntry,
             .label = FileRecentProjectsText,
             .subMenu = ShellRecentProjectsMenuName,
             .isShown = Delegate<bool(const MenuFillContext&)>::CreateLambda(
                 [recent](const MenuFillContext&) noexcept { return recent->Count() != 0; })});
    }

    return added;
}

Result<void> ShellMenus::RegisterRecentProjects() noexcept {
    ShellProjectSwitch* projects = &projects_;
    RecentProjects* recent = &recent_;
    auto added = registry_.RegisterMenu(owner_, ShellRecentProjectsMenuName);
    if (added) {
        added = registry_.AddDynamicSection(
            owner_, ShellRecentProjectsMenuName, {.name = ShellRecentProjectsSection},
            {.menu = MenuDynamicFill::CreateLambda(
                 [projects, recent](ui::MenuBuilder& menu,
                                    const MenuFillContext&) noexcept -> Result<void> {
                     for (usize index = 0; index < recent->Count(); ++index) {
                         const StringView path = recent->At(index).path.View();
                         bool exists = false;
                         const platform::FileStatus status =
                             platform::PhysicalFileSystem().FileExists(path.Data(),
                                                                       path.ByteCount(), exists);
                         const bool usable = static_cast<bool>(status) && exists &&
                                             !projects->IsCurrent(path) && projects->CanSwitch();
                         // 누를 때 다시 찾는다(메뉴가 열린 동안 목록이 바뀌어도 그때 값을 쓴다).
                         menu.AddEntry(Text::FromValue(RecentProjects::NameOf(path)),
                                       {.execute = Delegate<void()>::CreateLambda(
                                            [projects, recent, index]() noexcept {
                                                if (index < recent->Count()) {
                                                    projects->SwitchTo(
                                                        recent->At(index).path.View());
                                                }
                                            }),
                                        .canExecute = Delegate<bool()>::CreateLambda(
                                            [usable]() noexcept { return usable; }),
                                        .toolTip = Text::FromValue(path)});
                     }

                     return Result<void>::Success();
                 })});
    }

    return added;
}

Result<void> ShellMenus::RegisterEdit() noexcept {
    // Edit: 레벨 Undo·Redo(글이 기록부 다음 제목을 따른다 — 동적 묶음).
    const ShellLevels* levels = &levels_;
    auto added = registry_.AddDynamicSection(
        owner_, ShellEditMenuName,
        {.name = ShellEditHistorySection, .heading = EditHistoryHeadingText},
        {.menu = MenuDynamicFill::CreateLambda(
             [levels](ui::MenuBuilder& menu, const MenuFillContext&) noexcept -> Result<void> {
                 levels->AddEditEntries(menu);
                 return Result<void>::Success();
             })});
    return added ? RegisterConfiguration(ShellEditMenuName) : Move(added);
}

Result<void> ShellMenus::RegisterConfiguration(StringView menu) noexcept {
    // 설정 화면 모듈이 Editor Preferences...·Project Settings...를 더한다(UE Edit "Configuration"
    // 묶음 — 31장 세부 13).
    return registry_.AddSection(owner_, menu,
                                {.name = ShellEditConfigurationSection,
                                 .heading = EditConfigurationText,
                                 .insert = {.position = MenuInsertPosition::Last}});
}

Result<void> ShellMenus::RegisterWindow() noexcept {
    // 패널은 쓰임에 따라 Level Editor와 Log 묶음에 나누고, 배치를 다루는 항목과 전체 화면은 Layout
    // 묶음에 둔다(Docs/Design/RocksStrata 20장 STD463 — UE FMainMenu::RegisterWindowMenu).
    auto added = AddPanelSection(ShellWindowMenuName, ShellWindowPanelsSection,
                                 WindowLevelEditorHeadingText, PanelMenuPlace::LevelEditor);
    if (added) {
        added = AddPanelSection(ShellWindowMenuName, ShellWindowLogSection, WindowLogHeadingText,
                                PanelMenuPlace::Log);
    }

    if (added) {
        added = registry_.AddSection(
            owner_, ShellWindowMenuName,
            {.name = ShellWindowLayoutSection, .heading = WindowLayoutHeadingText});
    }

    ShellLayout* layouts = &layout_;
    ShellFileNotices* notices = &fileNotices_;
    if (added) {
        added = registry_.AddEntry(
            owner_, ShellWindowMenuName, ShellWindowLayoutSection,
            {.kind = MenuEntryKind::Action,
             .name = "SaveLayout",
             .label = WindowSaveLayoutText,
             .action = {.execute = Delegate<void()>::CreateLambda([layouts, notices]() noexcept {
                            // 실패는 처음 한 번 알림으로도 알린다(27장 STD95).
                            auto saved = layouts->Save();
                            if (!saved) {
                                Log::Warning(LogEditorFramework,
                                             "The panel layout could not be saved ({Error})",
                                             ErrorCodeName(saved.Error()));
                            }

                            notices->ReportLayout(saved ? ErrorCode::None : saved.Error());
                        }),
                        .canExecute = Delegate<bool()>::CreateLambda(
                            [layouts]() noexcept { return layouts->CanSave(); }),
                        .toolTip = WindowSaveLayoutToolTipText}});
    }

    if (added) {
        added = registry_.AddEntry(
            owner_, ShellWindowMenuName, ShellWindowLayoutSection,
            {.kind = MenuEntryKind::Action,
             .name = "ResetLayout",
             .label = WindowResetLayoutText,
             .action = {.execute = Delegate<void()>::CreateLambda([layouts]() noexcept {
                            if (auto reset = layouts->Reset(); !reset) {
                                Log::Warning(LogEditorFramework,
                                             "The panel layout could not be reset ({Error})",
                                             ErrorCodeName(reset.Error()));
                            }
                        }),
                        .canExecute = Delegate<bool()>::CreateLambda(
                            [layouts]() noexcept { return layouts->HasDefault(); }),
                        .toolTip = WindowResetLayoutToolTipText}});
    }

    if (added) {
        added = registry_.AddEntry(owner_, ShellWindowMenuName, ShellWindowLayoutSection,
                                   {.kind = MenuEntryKind::Separator});
    }

    if (added) {
        added = registry_.AddEntry(owner_, ShellWindowMenuName, ShellWindowLayoutSection,
                                   {.kind = MenuEntryKind::Command,
                                    .name = "ToggleFullscreen",
                                    .action = {.check = ui::MenuCheckKind::Check},
                                    .command = MainFrameToggleFullscreenCommand});
    }

    return added;
}

Result<void> ShellMenus::RegisterTools() noexcept {
    // Programming의 항목은 기능이 단다(ScriptRuntime 32.121절 c2-D5). Tools와 Instrumentation은
    // 패널에서 온다(UE FMainMenu::RegisterToolsMenu, WorkspaceMenuStructure).
    auto added = registry_.AddSection(
        owner_, ShellToolsMenuName,
        {.name = ShellToolsProgrammingSection, .heading = ToolsProgrammingText});
    if (added) {
        added = AddPanelSection(ShellToolsMenuName, ShellToolsPanelsSection, MenuToolsText,
                                PanelMenuPlace::Tools);
    }

    if (added) {
        added = registry_.RegisterMenu(owner_, ShellToolsDebugMenuName);
    }

    if (added) {
        added = AddPanelSection(ShellToolsDebugMenuName, ShellToolsPanelsSection, {},
                                PanelMenuPlace::Debug);
    }

    if (added) {
        added = registry_.AddSection(
            owner_, ShellToolsMenuName,
            {.name = ShellToolsInstrumentationSection, .heading = ToolsInstrumentationText});
    }

    if (added) {
        added = registry_.AddEntry(owner_, ShellToolsMenuName, ShellToolsInstrumentationSection,
                                   {.kind = MenuEntryKind::SubMenu,
                                    .name = "Debug",
                                    .label = ToolsDebugText,
                                    .action = {.icon = panel_icons::Debug},
                                    .subMenu = ShellToolsDebugMenuName});
    }

    return added;
}

Result<void> ShellMenus::AddPanelSection(StringView menu, StringView section, Text heading,
                                         PanelMenuPlace place) noexcept {
    PanelRegistry* panels = &panels_;
    return registry_.AddDynamicSection(
        owner_, menu, {.name = section, .heading = Move(heading)},
        {.menu = MenuDynamicFill::CreateLambda(
             [panels, place](ui::MenuBuilder& builder, const MenuFillContext&) noexcept {
                 return AddPanelMenuEntries(builder, *panels, place);
             })});
}

Result<void> ShellMenus::RegisterHelp() noexcept {
    ShellAboutWindow* about = &about_;
    if (auto added =
            registry_.AddSection(owner_, ShellHelpMenuName,
                                 {.name = ShellHelpAboutSection, .heading = HelpApplicationText});
        !added) {
        return added;
    }

    return registry_.AddEntry(
        owner_, ShellHelpMenuName, ShellHelpAboutSection,
        {.kind = MenuEntryKind::Action,
         .name = "About",
         .label = HelpAboutText,
         .action = {.execute = Delegate<void()>::CreateLambda([about]() noexcept {
                        if (auto opened = about->Open(); !opened) {
                            Log::Warning(LogEditorFramework,
                                         "The About window could not be "
                                         "opened ({Error})",
                                         ErrorCodeName(opened.Error()));
                        }
                    }),
                    .toolTip = HelpAboutToolTipText}});
}

void ShellMenus::AttachWindow(platform::Window& window) noexcept {
    window_ = &window;
}

void ShellMenus::Reset() noexcept {
    owner_.Reset();
    window_ = nullptr;
}

Result<void> ShellMenus::MapFullscreenCommand(ui::CommandList& commands) noexcept {
    return commands.Map(
        MainFrameToggleFullscreenCommand,
        {.execute = Delegate<void()>::CreateLambda([this]() noexcept { ToggleFullscreen(); }),
         .isChecked = Delegate<bool()>::CreateLambda([this]() noexcept {
             return window_ != nullptr &&
                    window_->GetWindowMode() != platform::WindowMode::Windowed;
         })});
}

void ShellMenus::ToggleFullscreen() const noexcept {
    if (window_ == nullptr) {
        return;
    }

    const bool windowed = window_->GetWindowMode() == platform::WindowMode::Windowed;
    auto changed = window_->SetWindowMode(windowed ? platform::WindowMode::WindowedFullscreen
                                                   : platform::WindowMode::Windowed);
    if (!changed) {
        Log::Warning(LogEditorFramework, "The fullscreen mode could not be changed ({Error})",
                     ErrorCodeName(changed.Error()));
    }
}

void ShellMenus::RequestExit() const noexcept {
    if (window_ == nullptr) {
        Log::Warning(LogEditorFramework, "Exit was chosen before the main window was attached");
        return;
    }

    window_->RequestClose();
}

} // namespace rocks::editor

#include "ShellMenus.h"

#include "ShellFileNotices.h"
#include "ShellLayout.h"
#include "ShellLevels.h"

#include "../Text/ShellTexts.h"

#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Panels/PanelRegistry.h>

#include <Core/Diagnostics/Log.h>
#include <PlatformWindow/Window.h>
#include <UiFramework/Menus/MenuBuilder.h>

namespace rocks::editor {

ShellMenus::ShellMenus(MenuRegistry& registry, PanelRegistry& panels, ShellLayout& layout,
                       ShellLevels& levels, const ShellTexts& texts,
                       ShellFileNotices& fileNotices) noexcept
    : registry_(registry), panels_(panels), layout_(layout), levels_(levels), texts_(texts),
      fileNotices_(fileNotices) {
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
    // 막대 메뉴 넷이다(UE MainFrame.MainMenu — 막대 항목은 하위 메뉴, Help는 맨 끝).
    const struct {
        StringView name;
        StringView menu;
        ShellText label;
        MenuInsertPosition position;
    } bar[] = {
        {"File", ShellFileMenuName, ShellText::MenuFile, MenuInsertPosition::First},
        {"Edit", ShellEditMenuName, ShellText::MenuEdit, MenuInsertPosition::Default},
        {"Window", ShellWindowMenuName, ShellText::MenuWindow, MenuInsertPosition::Default},
        {"Help", ShellHelpMenuName, ShellText::MenuHelp, MenuInsertPosition::Last},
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
                                             .label = Text::FromValue(texts_.Get(item.label)),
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
        registered = RegisterHelp();
    }

    if (!registered) {
        owner_.Reset();
    }

    return registered;
}

Result<void> ShellMenus::RegisterFile() noexcept {
    // File: Save Current Level 명령 항목(글·단축키·켜짐은 Strata.MainFrame 명령 — 26장 STD89)과 맨
    // 끝 Exit 묶음(UE "Exit" 묶음).
    auto added = registry_.AddEntry(owner_, ShellFileMenuName, ShellFileLevelSection,
                                    {.kind = MenuEntryKind::Command,
                                     .name = ShellSaveLevelEntry,
                                     .command = MainFrameSaveLevelCommand});
    if (added) {
        added = registry_.AddSection(
            owner_, ShellFileMenuName,
            {.name = ShellExitSection, .insert = {.position = MenuInsertPosition::Last}});
    }

    if (added) {
        const ShellMenus* self = this;
        added = registry_.AddEntry(
            owner_, ShellFileMenuName, ShellExitSection,
            {.kind = MenuEntryKind::Action,
             .name = ShellExitEntry,
             .label = Text::FromValue(texts_.Get(ShellText::FileExit)),
             .action = {.execute = Delegate<void()>::CreateLambda(
                            [self]() noexcept { self->RequestExit(); }),
                        .toolTip = Text::FromValue(texts_.Get(ShellText::FileExitToolTip))},
             .shortcut = {.key = input::Key::F4, .alt = true}});
    }

    return added;
}

Result<void> ShellMenus::RegisterEdit() noexcept {
    // Edit: 레벨 Undo·Redo(글이 기록부 다음 제목을 따른다 — 동적 묶음).
    const ShellLevels* levels = &levels_;
    return registry_.AddDynamicSection(
        owner_, ShellEditMenuName, {.name = ShellEditHistorySection},
        {.menu = MenuDynamicFill::CreateLambda(
             [levels](ui::MenuBuilder& menu, const MenuFillContext&) noexcept -> Result<void> {
                 levels->AddEditEntries(menu);
                 return Result<void>::Success();
             })});
}

Result<void> ShellMenus::RegisterWindow() noexcept {
    // Window: 패널 목록(열려 있으면 체크 표시 — UE Window 메뉴처럼 누르면 열고 앞으로)과 배치 저장·
    // 되돌리기(20.4절 4 — 실패는 Warning, 실행을 멈추지 않는다).
    PanelRegistry* registry = &panels_;
    auto added = registry_.AddDynamicSection(
        owner_, ShellWindowMenuName, {.name = ShellWindowPanelsSection},
        {.menu = MenuDynamicFill::CreateLambda(
             [registry](ui::MenuBuilder& menu, const MenuFillContext&) noexcept -> Result<void> {
                 for (usize index = 0; index < registry->Count(); ++index) {
                     const StringView id = registry->IdAt(index);
                     menu.AddEntry(
                         Text::FromValue(registry->DisplayNameAt(index)),
                         {.execute = Delegate<void()>::CreateLambda([registry, id]() noexcept {
                              if (auto opened = registry->Open(id); !opened) {
                                  Log::Warning(LogEditorFramework,
                                               "Panel '{Panel}' could not be opened ({Error})", id,
                                               ErrorCodeName(opened.Error()));
                              }
                          }),
                          .isChecked = Delegate<bool()>::CreateLambda(
                              [registry, id]() noexcept { return registry->IsOpen(id); }),
                          .check = ui::MenuCheckKind::Check});
                 }

                 return Result<void>::Success();
             })});
    ShellLayout* layouts = &layout_;
    ShellFileNotices* notices = &fileNotices_;
    if (added) {
        added = registry_.AddEntry(
            owner_, ShellWindowMenuName, ShellWindowLayoutSection,
            {.kind = MenuEntryKind::Action,
             .name = "SaveLayout",
             .label = Text::FromValue(texts_.Get(ShellText::WindowSaveLayout)),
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
                        .toolTip =
                            Text::FromValue(texts_.Get(ShellText::WindowSaveLayoutToolTip))}});
    }

    if (added) {
        added = registry_.AddEntry(
            owner_, ShellWindowMenuName, ShellWindowLayoutSection,
            {.kind = MenuEntryKind::Action,
             .name = "ResetLayout",
             .label = Text::FromValue(texts_.Get(ShellText::WindowResetLayout)),
             .action = {.execute = Delegate<void()>::CreateLambda([layouts]() noexcept {
                            if (auto reset = layouts->Reset(); !reset) {
                                Log::Warning(LogEditorFramework,
                                             "The panel layout could not be reset ({Error})",
                                             ErrorCodeName(reset.Error()));
                            }
                        }),
                        .canExecute = Delegate<bool()>::CreateLambda(
                            [layouts]() noexcept { return layouts->HasDefault(); }),
                        .toolTip =
                            Text::FromValue(texts_.Get(ShellText::WindowResetLayoutToolTip))}});
    }

    return added;
}

Result<void> ShellMenus::RegisterHelp() noexcept {
    return registry_.AddEntry(owner_, ShellHelpMenuName, ShellHelpAboutSection,
                              {.kind = MenuEntryKind::Action,
                               .name = "About",
                               .label = Text::FromValue(texts_.Get(ShellText::HelpAbout)),
                               .action = {.execute = Delegate<void()>::CreateLambda([]() noexcept {
                                              Log::Info(LogEditorFramework,
                                                        "Rocks Strata (editor shell)");
                                          })}});
}

void ShellMenus::AttachWindow(platform::Window& window) noexcept {
    window_ = &window;
}

void ShellMenus::Reset() noexcept {
    owner_.Reset();
    window_ = nullptr;
}

void ShellMenus::RequestExit() const noexcept {
    if (window_ == nullptr) {
        Log::Warning(LogEditorFramework, "Exit was chosen before the main window was attached");
        return;
    }

    window_->RequestClose();
}

} // namespace rocks::editor

#include "LevelModeCommands.h"

#include "../LevelEditorLog.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorFramework/Shell/ShellMenuNames.h>
#include <EditorViewport/Modes/EditorModeManager.h>
#include <LevelEditor/LevelEditorIds.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/ToolBarStyle.h>
#include <UiFramework/Menus/MenuBuilder.h>

namespace rocks::editor {

namespace {

// UE LevelEditorModesActions.cpp와 LevelEditorToolBar.cpp 1281행의 문구다.
constexpr TextLiteral ModeCommandToolTip =
    Loc("LevelEditor.Modes.CommandToolTip", "Activate Mode: {Mode}");
constexpr TextLiteral ModeCommandsCategory = Loc("LevelEditor.Modes.Category", "Editor Modes");
constexpr TextLiteral ModeComboText = Loc("LevelEditor.Modes.Combo", "{Mode} Mode");

constexpr input::Key ModeCommandKeys[] = {
    input::Key::Digit1, input::Key::Digit2, input::Key::Digit3,
    input::Key::Digit4, input::Key::Digit5, input::Key::Digit6,
    input::Key::Digit7, input::Key::Digit8, input::Key::Digit9};
constexpr usize ModeCommandKeyCount = sizeof(ModeCommandKeys) / sizeof(ModeCommandKeys[0]);

} // namespace

LevelModeCommands::LevelModeCommands(Allocator& allocator) noexcept : allocator_(allocator) {
}

LevelModeCommands::~LevelModeCommands() noexcept {
    Stop();
}

Result<void> LevelModeCommands::Start(Args&& args) noexcept {
    if (args_.modes != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    args_ = Move(args);
    Result<void> started = args_.modes->AddListener(*this);
    if (!started) {
        args_ = {};
        return started;
    }

    started = BuildCommands();
    if (started) {
        started = RegisterMenu();
    }

    if (!started) {
        Stop();
    }

    return started;
}

void LevelModeCommands::Stop() noexcept {
    if (args_.modes == nullptr) {
        return;
    }

    args_.modes->RemoveListener(*this);
    menuOwner_.Reset();
    DropCommands();
    args_ = {};
}

bool LevelModeCommands::Process(const ui::KeyChord& chord, bool repeat) const noexcept {
    return table_ && table_->list->Process(chord, repeat);
}

void LevelModeCommands::OnModesChanged(EditorModeManager&) noexcept {
    DropCommands();
    if (auto built = BuildCommands(); !built) {
        Log::Error(LogLevelEditor,
                   "The editor mode commands could not be rebuilt ({Error}); the mode shortcuts "
                   "and menu are unavailable",
                   ErrorCodeName(built.Error()));
    }
}

void LevelModeCommands::OnActiveModeChanged(EditorModeManager&, StringView) noexcept {
    if (auto updated = UpdateCombo(); !updated) {
        Log::Error(LogLevelEditor,
                   "The editor mode combo could not be updated ({Error}); it shows the previous "
                   "mode",
                   ErrorCodeName(updated.Error()));
    }
}

void LevelModeCommands::DropCommands() noexcept {
    windowToken_.Reset();
    setToken_.Reset();
    table_.Reset();
}

Result<void> LevelModeCommands::BuildCommands() noexcept {
    const ui::CommandSet* generic = args_.commands->FindSet(GenericCommandSetName);
    if (generic == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto made = SharedPtr<Table>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    Table& table = *made.Value();
    // 기본 단축키가 목록의 자리에서 나오므로 모드가 늘고 줄면 바뀐다.
    table.set.SetDefaultsMove(true);
    Result<void> built = table.set.SetParent(generic);
    const EditorModeManager& modes = *args_.modes;
    for (usize index = 0; built && index < modes.Count(); ++index) {
        const EditorModeItem mode = modes.At(index);
        ui::CommandChords chords{};
        if (index < ModeCommandKeyCount) {
            chords.primary = {.key = ModeCommandKeys[index], .shift = true};
        }

        built = table.set.Add(mode.command, *mode.displayName,
                              ModeCommandToolTip.Format({{"Mode", mode.displayName->Clone()}}),
                              chords, ModeCommandsCategory);
    }

    if (!built) {
        return built;
    }

    auto list = SharedPtr<ui::CommandList>::TryMake(allocator_, allocator_, table.set,
                                                    args_.commands->Bindings());
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    table.list = list.Value();
    for (usize index = 0; built && index < modes.Count(); ++index) {
        const Guid command = modes.At(index).command;
        built = table.list->Map(command,
                                {.execute = Delegate<void()>::CreateLambda(
                                     [this, command]() noexcept { Activate(command); }),
                                 .canExecute = Delegate<bool()>::CreateLambda(
                                     [this, command]() noexcept { return CanActivate(command); }),
                                 .isChecked = Delegate<bool()>::CreateLambda(
                                     [this, command]() noexcept { return IsActive(command); })});
    }

    if (!built) {
        return built;
    }

    auto set = args_.commands->RegisterSet(LevelEditorModesCommandSetName, table.set, args_.lease);
    if (!set) {
        return Result<void>::Failure(set.Error());
    }

    // 창에 붙이지 못하면 셋도 함께 놓는다.
    auto window = args_.extensions->RegisterWindowCommands(table.list, args_.lease);
    if (!window) {
        return Result<void>::Failure(window.Error());
    }

    table_ = Move(made.Value());
    setToken_ = Move(set.Value());
    windowToken_ = Move(window.Value());
    return Result<void>::Success();
}

Result<void> LevelModeCommands::RegisterMenu() noexcept {
    auto owner = args_.menus->CreateOwner("LevelEditor.Modes", args_.lease);
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    menuOwner_ = Move(owner.Value());
    Result<void> registered = args_.menus->RegisterMenu(menuOwner_, LevelEditorModesMenuName);
    if (registered) {
        registered = args_.menus->AddDynamicSection(
            menuOwner_, LevelEditorModesMenuName, {.name = LevelEditorModesMenuSection},
            {.menu = MenuDynamicFill::CreateLambda(
                 [this](ui::MenuBuilder& menu, const MenuFillContext&) noexcept {
                     return FillMenu(menu);
                 })});
    }

    if (!registered) {
        return registered;
    }

    return UpdateCombo();
}

Result<void> LevelModeCommands::UpdateCombo() noexcept {
    const EditorModeManager& modes = *args_.modes;
    for (usize index = 0; index < modes.Count(); ++index) {
        const EditorModeItem mode = modes.At(index);
        if (!mode.active) {
            continue;
        }

        // 같은 이름으로 다시 더하면 앞 항목을 바꾼다. 셸이 다음 프레임에 툴바를 다시 짓는다.
        return args_.menus->AddEntry(
            menuOwner_, ShellMainToolBarName, ShellToolBarModesSection,
            {.kind = MenuEntryKind::SubMenu,
             .name = ShellToolBarModesEntry,
             .label = ModeComboText.Format({{"Mode", mode.displayName->Clone()}}),
             .action = {.icon = mode.icon},
             .subMenu = LevelEditorModesMenuName,
             .styleName = ui::EditorModesToolBarStyleName,
             .showLabel = true});
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

Result<void> LevelModeCommands::FillMenu(ui::MenuBuilder& menu) const noexcept {
    if (!table_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const EditorModeManager& modes = *args_.modes;
    const SharedPtr<Table> table = table_;
    for (usize index = 0; index < modes.Count(); ++index) {
        const EditorModeItem mode = modes.At(index);
        const ui::CommandInfo* info = table->set.Find(mode.command);
        if (info == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        // 메뉴가 열린 동안 모드 목록이 바뀌어도 줄이 가리키는 목록은 남는다.
        const Guid command = mode.command;
        menu.AddEntry(info->label,
                      {.execute = Delegate<void()>::CreateLambda(
                           [table, command]() noexcept { (void)table->list->Execute(command); }),
                       .canExecute = Delegate<bool()>::CreateLambda(
                           [table, command]() noexcept { return table->list->IsEnabled(command); }),
                       .isChecked = Delegate<bool()>::CreateLambda(
                           [table, command]() noexcept { return table->list->IsChecked(command); }),
                       .check = ui::MenuCheckKind::Radio,
                       .icon = mode.icon,
                       .toolTip = info->description.Clone()},
                      ui::FirstValidChord(table->list->Bindings().Chords(*info)));
    }

    return Result<void>::Success();
}

bool LevelModeCommands::CanActivate(Guid command) const noexcept {
    // 열린 레벨이 없으면 Selection만 켤 수 있다(STD332).
    return command == SelectionModeCommand ||
           (args_.modes != nullptr && args_.modes->Block() != EditorModeBlock::NoLevel);
}

void LevelModeCommands::Activate(Guid command) const noexcept {
    if (args_.modes == nullptr) {
        return;
    }

    for (usize index = 0; index < args_.modes->Count(); ++index) {
        const EditorModeItem mode = args_.modes->At(index);
        if (mode.command != command) {
            continue;
        }

        // 켜지 못한 까닭은 관리자가 로그와 알림으로 남긴다.
        (void)args_.modes->Activate(mode.id);
        return;
    }
}

bool LevelModeCommands::IsActive(Guid command) const noexcept {
    if (args_.modes == nullptr) {
        return false;
    }

    for (usize index = 0; index < args_.modes->Count(); ++index) {
        const EditorModeItem mode = args_.modes->At(index);
        if (mode.command == command) {
            return mode.active;
        }
    }

    return false;
}

} // namespace rocks::editor

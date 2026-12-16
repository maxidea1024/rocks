#include "ShellSparksCommands.h"

#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Menus/MenuEntryDesc.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Shell/ShellMenuNames.h>

#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>

namespace rocks::editor {

namespace {

// 꺼진 사유 글이다(Docs/Design/ScriptRuntime/36-EI6f4.ko.md 32.121절 c2-D4).
constexpr TextLiteral SparksCompileReadyToolTip =
    Loc("Shell.Sparks.CompileToolTip", "Compiles the project's Sparks scripts now");
constexpr TextLiteral SparksCompileOffToolTip =
    Loc("Shell.Sparks.CompileOff", "Sparks scripts are not compiled in this session");
constexpr TextLiteral SparksCompileNoProjectToolTip =
    Loc("Shell.Sparks.CompileNoProject", "Sparks scripts need a project folder");
constexpr TextLiteral SparksCompileNoToolToolTip =
    Loc("Shell.Sparks.CompileNoTool",
        "The SDK build tool was not found, so Sparks scripts cannot be compiled");
constexpr TextLiteral SparksCompileNotWatchedToolTip =
    Loc("Shell.Sparks.CompileNotWatched",
        "The project folder could not be watched; see the Output Log");
constexpr TextLiteral SparksCompileFolderRemovedToolTip =
    Loc("Shell.Sparks.CompileFolderRemoved", "The project folder was removed");

} // namespace

Text SparksCompileToolTip(SparksSaveOffReason reason) noexcept {
    switch (reason) {
    case SparksSaveOffReason::None:
        return Text(SparksCompileReadyToolTip);
    case SparksSaveOffReason::Off:
        return Text(SparksCompileOffToolTip);
    case SparksSaveOffReason::NoProject:
        return Text(SparksCompileNoProjectToolTip);
    case SparksSaveOffReason::NoTool:
        return Text(SparksCompileNoToolToolTip);
    case SparksSaveOffReason::NotWatched:
        return Text(SparksCompileNotWatchedToolTip);
    case SparksSaveOffReason::FolderRemoved:
        return Text(SparksCompileFolderRemovedToolTip);
    }

    return Text(SparksCompileOffToolTip);
}

ShellSparksCommands::ShellSparksCommands(Allocator& allocator, MenuRegistry& registry,
                                         ShellSparksSave& save) noexcept
    : allocator_(allocator), registry_(registry), save_(save) {
}

ShellSparksCommands::~ShellSparksCommands() noexcept {
    if (auto app = app_.Lock(); app && *app && commands_) {
        (*app)->RemoveWindowCommands(*commands_);
    }
}

Result<void> ShellSparksCommands::Initialize(const ui::CommandSet& sparks,
                                             const ui::BindingManager& bindings) noexcept {
    if (commands_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (sparks.Find(SparksCompileScriptsCommand) == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto list = SharedPtr<ui::CommandList>::TryMake(allocator_, allocator_, sparks, bindings);
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    ShellSparksSave* save = &save_;
    auto mapped = list.Value()->Map(
        SparksCompileScriptsCommand,
        {.execute = Delegate<void()>::CreateLambda([save]() noexcept { save->CompileScripts(); }),
         .canExecute =
             Delegate<bool()>::CreateLambda([save]() noexcept { return save->IsEnabled(); })});
    if (!mapped) {
        return mapped;
    }

    commands_ = Move(list.Value());
    return Result<void>::Success();
}

Result<void> ShellSparksCommands::Register() noexcept {
    if (!commands_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (owner_.IsActive()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto owner = registry_.CreateOwner("EditorFramework.Sparks");
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    owner_ = Move(owner.Value());
    // 상태 표시줄 Compile 묶음이다(UE SLevelEditor "Compile" 묶음).
    auto added = registry_.AddSection(owner_, ShellStatusBarToolBarName,
                                      {.name = ShellStatusBarCompileSection});
    if (added) {
        added = AddEntries();
    }

    if (!added) {
        owner_.Reset();
    }

    return added;
}

void ShellSparksCommands::Refresh() noexcept {
    if (!owner_.IsActive() ||
        (save_.IsEnabled() == registeredEnabled_ && CurrentChord() == registeredChord_)) {
        return;
    }

    if (auto added = AddEntries(); !added) {
        Log::Error(
            LogEditorFramework,
            "The Compile Sparks Scripts menu entries could not be updated ({Error}); the old "
            "entries stay",
            ErrorCodeName(added.Error()));
    }
}

Result<void> ShellSparksCommands::AttachCommands(ui::Application& app) noexcept {
    if (!commands_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (app_.Lock()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto weak = app.WeakContext();
    if (!weak) {
        return Result<void>::Failure(weak.Error());
    }

    if (auto added = app.AddWindowCommands(commands_); !added) {
        return added;
    }

    app_ = Move(weak.Value());
    return Result<void>::Success();
}

Result<void> ShellSparksCommands::AddEntries() noexcept {
    // 단 때의 값을 먼저 둔다(실패해도 프레임마다 다시 시도하지 않는다 — Error 한 번).
    registeredEnabled_ = save_.IsEnabled();
    registeredChord_ = CurrentChord();
    const ui::CommandInfo* info = commands_->Definitions().Find(SparksCompileScriptsCommand);
    ShellSparksSave* save = &save_;
    const StringView menus[] = {ShellToolsMenuName, ShellStatusBarToolBarName};
    const StringView sections[] = {ShellToolsProgrammingSection, ShellStatusBarCompileSection};
    Result<void> added = Result<void>::Success();
    for (usize index = 0; added && index < sizeof(menus) / sizeof(menus[0]); ++index) {
        added = registry_.AddEntry(owner_, menus[index], sections[index],
                                   {.kind = MenuEntryKind::Action,
                                    .name = ShellCompileScriptsEntry,
                                    .label = info->label.Clone(),
                                    .action = {.execute = Delegate<void()>::CreateLambda(
                                                   [save]() noexcept { save->CompileScripts(); }),
                                               .canExecute = Delegate<bool()>::CreateLambda(
                                                   [save]() noexcept { return save->IsEnabled(); }),
                                               .icon = ShellCompileScriptsIcon,
                                               .toolTip = SparksCompileToolTip(save_.OffReason())},
                                    .shortcut = registeredChord_});
    }

    return added;
}

ui::KeyChord ShellSparksCommands::CurrentChord() const noexcept {
    const ui::CommandInfo* info = commands_->Definitions().Find(SparksCompileScriptsCommand);
    return info != nullptr ? ui::FirstValidChord(commands_->Bindings().Chords(*info))
                           : ui::KeyChord{};
}

} // namespace rocks::editor

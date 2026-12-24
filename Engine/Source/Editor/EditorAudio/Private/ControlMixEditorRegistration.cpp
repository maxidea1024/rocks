#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "ControlMixEditorRegistration.h"

#include "EditorAssetRead.h"
#include "EditorAudioLog.h"
#include "EditorControlMixes.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <AudioAssets/Modulation/ControlMix.generated.h>
#include <AudioAssets/Modulation/ControlMix.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorAudio/ControlMixEditorIds.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Menus/MenuEntryDesc.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Menus/MenuSectionDesc.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Application/Commands.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral EditorText = Loc("ControlMixEditor.Name", "Control Mix Editor");
// 속성 창 하나라 그래프 편집기보다 좁다.
constexpr uint32 WindowWidth = 640;
constexpr uint32 WindowHeight = 600;

struct CommandRow {
    Guid id;
    StringView entry;
    ui::VectorImageKey icon;
    TextLiteral label;
    TextLiteral toolTip;
};

constexpr CommandRow CommandRows[] = {
    {ControlMixEditorActivateCommand, "Activate",
     ui::VectorImageKey::FromPath("ControlMixEditor/Activate"),
     Loc("ControlMixEditor.Commands.Activate", "Activate Mix"),
     Loc("ControlMixEditor.Commands.ActivateToolTip",
         "Activates the control mix for sound previews and for the running Tryout.")},
    {ControlMixEditorDeactivateCommand, "Deactivate",
     ui::VectorImageKey::FromPath("ControlMixEditor/Deactivate"),
     Loc("ControlMixEditor.Commands.Deactivate", "Deactivate Mix"),
     Loc("ControlMixEditor.Commands.DeactivateToolTip", "Deactivates the control mix.")},
    {ControlMixEditorDeactivateAllCommand, "DeactivateAll",
     ui::VectorImageKey::FromPath("ControlMixEditor/DeactivateAll"),
     Loc("ControlMixEditor.Commands.DeactivateAll", "Deactivate All Mixes"),
     Loc("ControlMixEditor.Commands.DeactivateAllToolTip",
         "Deactivates every control mix, including the ones the game activated.")},
    {ControlMixEditorSoloCommand, "Solo", ui::VectorImageKey::FromPath("ControlMixEditor/Solo"),
     Loc("ControlMixEditor.Commands.Solo", "Solo Mix"),
     Loc("ControlMixEditor.Commands.SoloToolTip",
         "Activates the control mix and deactivates every other mix.")}};

constexpr TextLiteral CommandCategoryText =
    Loc("ControlMixEditor.Commands.Category", "Control Mix Editor");

} // namespace

ControlMixEditorRegistration::ControlMixEditorRegistration(Allocator& allocator) noexcept
    : allocator_(allocator), windows_(allocator) {
}

ControlMixEditorRegistration::~ControlMixEditorRegistration() noexcept {
    Release();
}

Result<void> ControlMixEditorRegistration::Register(const Shell& shell,
                                                    const ModuleLease& lease) noexcept {
    if (extensions_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    extensions_ = &shell.extensions;
    mixes_ = &shell.mixes;
    Result<void> registered = RegisterCommands(shell.commands, lease);
    if (registered) {
        registered = RegisterToolBar(shell.menus, lease);
    }

    if (registered) {
        registered = RegisterEditor(lease);
    }

    if (!registered) {
        Log::Error(LogEditorAudio, "The control mix editor could not be registered ({Error})",
                   ErrorCodeName(registered.Error()));
        Release();
    }

    return registered;
}

void ControlMixEditorRegistration::Release() noexcept {
    // 편집기를 놓으면 host가 그 창의 내용을 놓는다. 명령이 mixes_를 쓰므로 먼저다.
    editor_.Reset();
    menuOwner_.Reset();
    commandsToken_.Reset();
    windows_.Clear();
    extensions_ = nullptr;
    mixes_ = nullptr;
}

Result<void> ControlMixEditorRegistration::RegisterCommands(EditorCommands& commands,
                                                            const ModuleLease& lease) noexcept {
    if (!commandSet_) {
        auto made = SharedPtr<ui::CommandSet>::TryMake(allocator_, allocator_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        for (const CommandRow& row : CommandRows) {
            if (auto added = made.Value()->Add(row.id, Text(row.label), Text(row.toolTip), {},
                                               Text(CommandCategoryText));
                !added) {
                return added;
            }
        }

        commandSet_ = Move(made.Value());
    }

    auto token = commands.RegisterSet(ControlMixEditorCommandSetName, *commandSet_, lease);
    if (!token) {
        return Result<void>::Failure(token.Error());
    }

    commandsToken_ = Move(token.Value());
    return Result<void>::Success();
}

Result<void> ControlMixEditorRegistration::RegisterToolBar(MenuRegistry& menus,
                                                           const ModuleLease& lease) noexcept {
    auto owner = menus.CreateOwner("EditorAudio.ControlMixEditor", lease);
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    menuOwner_ = Move(owner.Value());
    if (auto added = menus.AddSection(menuOwner_, ControlMixEditorToolBarName,
                                      {.name = ControlMixEditorMixSection});
        !added) {
        return added;
    }

    for (const CommandRow& row : CommandRows) {
        if (auto added =
                menus.AddEntry(menuOwner_, ControlMixEditorToolBarName, ControlMixEditorMixSection,
                               {.kind = MenuEntryKind::Command,
                                .name = row.entry,
                                .action = {.icon = row.icon},
                                .command = row.id});
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> ControlMixEditorRegistration::RegisterEditor(const ModuleLease& lease) noexcept {
    ControlMixEditorRegistration* self = this;
    auto editor = extensions_->RegisterAssetEditor(
        ObjectTypeIdOf<ControlMix>(),
        {.name = ControlMixEditorName,
         .displayName = Text(EditorText),
         .make = AssetEditorFactory::CreateLambda(
             [self](const AssetEditorArgs& args) noexcept { return self->Make(args); }),
         .windowWidth = WindowWidth,
         .windowHeight = WindowHeight,
         .selfCheck = AssetEditorSelfCheck::CreateLambda(
             [self](ui::Element& content, const PanelSelfCheckContext&) noexcept {
                 return self->SelfCheck(content);
             }),
         .lease = lease});
    if (!editor) {
        return Result<void>::Failure(editor.Error());
    }

    editor_ = Move(editor.Value());
    return Result<void>::Success();
}

Result<AssetEditorContent>
ControlMixEditorRegistration::Make(const AssetEditorArgs& args) noexcept {
    using Made = Result<AssetEditorContent>;
    if (args.details.assets == nullptr || args.bindings == nullptr) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    EditorPackageSet& packages = args.details.assets->Packages();
    auto mix = ReadAs<ControlMix>(packages.Registry(), packages.Access(), args.details.object);
    if (!mix) {
        return Made::Failure(mix.Error());
    }

    if (mix.Value() == nullptr) {
        return Made::Failure(ErrorCode::TypeMismatch);
    }

    auto made = SharedPtr<Window>::TryMake(allocator_);
    if (!made) {
        return Made::Failure(made.Error());
    }

    const SharedPtr<Window>& window = made.Value();
    window->mix = mix.Value()->Id();
    window->mixes = mixes_;
    window->set = commandSet_;
    auto commands = MakeCommands(window, *args.bindings);
    if (!commands) {
        return Made::Failure(commands.Error());
    }

    window->commands = WeakPtr<ui::CommandList>(commands.Value());
    if (auto kept = KeepWindow(window); !kept) {
        return Made::Failure(kept.Error());
    }

    auto release = Delegate<void()>::TryCreateLambda(
        allocator_, [window]() noexcept { ReleaseWindow(*window); });
    if (!release) {
        return Made::Failure(release.Error());
    }

    // 속성 창은 마지막에 만든다. 뒤에 실패할 일이 없어 되돌리지 않는다.
    auto details = extensions_->MakeAssetDetails(args.details);
    if (!details) {
        return Made::Failure(details.Error());
    }

    window->details = Move(details.Value());
    return Made::Success({.element = window->details.element,
                          .commands = Move(commands.Value()),
                          .release = Move(release.Value())});
}

Result<SharedPtr<ui::CommandList>>
ControlMixEditorRegistration::MakeCommands(const SharedPtr<Window>& window,
                                           const ui::BindingManager& bindings) noexcept {
    using Made = Result<SharedPtr<ui::CommandList>>;
    auto made = SharedPtr<ui::CommandList>::TryMake(allocator_, allocator_, *window->set, bindings);
    if (!made) {
        return made;
    }

    struct Row {
        Guid id;
        void (*execute)(Window&) noexcept;
        bool (*enabled)(const Window&) noexcept;
    };
    const auto always = [](const Window&) noexcept { return true; };
    const Row rows[] = {
        {ControlMixEditorActivateCommand,
         [](Window& target) noexcept { (void)target.mixes->Activate(target.mix); }, always},
        {ControlMixEditorDeactivateCommand,
         [](Window& target) noexcept { target.mixes->Deactivate(target.mix); },
         [](const Window& target) noexcept { return target.mixes->IsActive(target.mix); }},
        {ControlMixEditorDeactivateAllCommand,
         [](Window& target) noexcept { target.mixes->DeactivateAll(); }, always},
        {ControlMixEditorSoloCommand,
         [](Window& target) noexcept { (void)target.mixes->Solo(target.mix); }, always}};
    for (const Row& row : rows) {
        const auto execute = row.execute;
        const auto enabled = row.enabled;
        if (auto mapped = made.Value()->Map(
                row.id, {.execute = Delegate<void()>::CreateLambda(
                             [window, execute]() noexcept { execute(*window); }),
                         .canExecute = Delegate<bool()>::CreateLambda([window, enabled]() noexcept {
                             return !window->released && enabled(*window);
                         })});
            !mapped) {
            return Made::Failure(mapped.Error());
        }
    }

    return made;
}

void ControlMixEditorRegistration::ReleaseWindow(Window& window) noexcept {
    if (window.released) {
        return;
    }

    window.released = true;
    if (window.details.release.IsBound()) {
        const Delegate<void()> release = Move(window.details.release);
        release.Execute();
    }
}

Result<void> ControlMixEditorRegistration::KeepWindow(const SharedPtr<Window>& window) noexcept {
    for (usize at = windows_.Size(); at > 0; --at) {
        if (!windows_[at - 1].Lock()) {
            (void)windows_.TryRemoveAt(at - 1);
        }
    }

    return windows_.TryPushBack(WeakPtr<Window>(window));
}

bool ControlMixEditorRegistration::SelfCheck(const ui::Element& content) noexcept {
    const auto expect = [](bool condition, StringView what) noexcept {
        if (!condition) {
            Log::Error(LogEditorAudio, "Control mix editor self check failed: {Check}", what);
        }

        return condition;
    };
    for (const WeakPtr<Window>& weak : windows_) {
        const SharedPtr<Window> window = weak.Lock();
        const SharedPtr<ui::CommandList> commands =
            window && window->details.element.Get() == &content ? window->commands.Lock()
                                                                : SharedPtr<ui::CommandList>();
        if (!commands) {
            continue;
        }

        const bool idle = commands->IsEnabled(ControlMixEditorActivateCommand) &&
                          !commands->IsEnabled(ControlMixEditorDeactivateCommand);
        if (!expect(idle, "a new control mix is not active")) {
            return false;
        }

        // 출력 장치가 없는 곳에서는 믹스를 켤 수 없다. 나머지만 본다.
        if (auto ready = mixes_->Activate(window->mix);
            !ready && ready.Error() == ErrorCode::NotReady) {
            Log::Warning(LogEditorAudio, "The control mix editor self check does not activate the "
                                         "mix because there is no audio output device");
            return expect(!commands->IsEnabled(ControlMixEditorDeactivateCommand),
                          "a control mix that could not be activated stays inactive");
        }

        const bool activated = commands->Execute(ControlMixEditorActivateCommand) &&
                               mixes_->IsActive(window->mix) &&
                               commands->IsEnabled(ControlMixEditorDeactivateCommand);
        const bool deactivated = commands->Execute(ControlMixEditorDeactivateAllCommand);
        return expect(activated, "Activate Mix activates the control mix") &&
               expect(deactivated, "Deactivate All Mixes runs");
    }

    return expect(false, "the editor made the window content");
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA

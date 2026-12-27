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
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EngineAudio/ControlMixProfiles.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <PlatformWindow/Clipboard.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Notifications/NotificationInfo.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral EditorText = Loc("ControlMixEditor.Name", "Control Mix Editor");
// 속성 창 하나라 그래프 편집기보다 좁다.
constexpr uint32 WindowWidth = 640;
constexpr uint32 WindowHeight = 600;
// 프로필 줄의 바깥 여백, 글자와 칸 사이, 번호 칸의 폭이다.
constexpr float ProfileRowPadding = 8.0f;
constexpr float ProfileRowGap = 6.0f;
constexpr float ProfileBoxWidth = 72.0f;
// 프로필 결과 알림이 머무는 초다(UE ExpireDuration).
constexpr float ProfileNoticeSeconds = 2.0f;

constexpr TextLiteral ProfileIndexText = Loc("ControlMixEditor.Profile.Index", "Profile Index");
constexpr TextLiteral ProfileIndexToolTipText =
    Loc("ControlMixEditor.Profile.IndexToolTip",
        "The user profile that Save to Profile and Load from Profile use.");
constexpr TextLiteral ProfileSavedText =
    Loc("ControlMixEditor.Profile.Saved", "{Name} was saved to profile {Index}");
constexpr TextLiteral ProfileLoadedText =
    Loc("ControlMixEditor.Profile.Loaded", "{Name} was loaded from profile {Index}");
constexpr TextLiteral ProfileSaveFailedText =
    Loc("ControlMixEditor.Profile.SaveFailed", "{Name} could not be saved to profile {Index}");
constexpr TextLiteral ProfileLoadFailedText =
    Loc("ControlMixEditor.Profile.LoadFailed", "{Name} could not be loaded from profile {Index}");
constexpr TextLiteral ProfileMissingText =
    Loc("ControlMixEditor.Profile.Missing", "This profile has not been saved");
constexpr TextLiteral ProfileNoFolderText =
    Loc("ControlMixEditor.Profile.NoFolder", "There is no user settings folder");
constexpr TextLiteral ProfileSkippedText =
    Loc("ControlMixEditor.Profile.Skipped",
        "{Count, plural, one {# stage was} other {# stages were}} skipped because the control bus "
        "does not exist");

struct CommandRow {
    Guid id;
    StringView section;
    StringView entry;
    ui::VectorImageKey icon;
    TextLiteral label;
    TextLiteral toolTip;
};

constexpr CommandRow CommandRows[] = {
    {ControlMixEditorActivateCommand, ControlMixEditorMixSection, "Activate",
     ui::VectorImageKey::FromPath("ControlMixEditor/Activate"),
     Loc("ControlMixEditor.Commands.Activate", "Activate Mix"),
     Loc("ControlMixEditor.Commands.ActivateToolTip",
         "Activates the control mix for sound previews and for the running Tryout.")},
    {ControlMixEditorDeactivateCommand, ControlMixEditorMixSection, "Deactivate",
     ui::VectorImageKey::FromPath("ControlMixEditor/Deactivate"),
     Loc("ControlMixEditor.Commands.Deactivate", "Deactivate Mix"),
     Loc("ControlMixEditor.Commands.DeactivateToolTip", "Deactivates the control mix.")},
    {ControlMixEditorDeactivateAllCommand, ControlMixEditorMixSection, "DeactivateAll",
     ui::VectorImageKey::FromPath("ControlMixEditor/DeactivateAll"),
     Loc("ControlMixEditor.Commands.DeactivateAll", "Deactivate All Mixes"),
     Loc("ControlMixEditor.Commands.DeactivateAllToolTip",
         "Deactivates every control mix, including the ones the game activated.")},
    {ControlMixEditorSoloCommand, ControlMixEditorMixSection, "Solo",
     ui::VectorImageKey::FromPath("ControlMixEditor/Solo"),
     Loc("ControlMixEditor.Commands.Solo", "Solo Mix"),
     Loc("ControlMixEditor.Commands.SoloToolTip",
         "Activates the control mix and deactivates every other mix.")},
    {ControlMixEditorSaveProfileCommand, ControlMixEditorProfileSection, "SaveToProfile",
     ui::VectorImageKey::FromPath("ControlMixEditor/SaveToProfile"),
     Loc("ControlMixEditor.Commands.SaveToProfile", "Save to Profile"),
     Loc("ControlMixEditor.Commands.SaveToProfileToolTip",
         "Saves the stages of the control mix to the user profile with the profile index.")},
    {ControlMixEditorLoadProfileCommand, ControlMixEditorProfileSection, "LoadFromProfile",
     ui::VectorImageKey::FromPath("ControlMixEditor/LoadFromProfile"),
     Loc("ControlMixEditor.Commands.LoadFromProfile", "Load from Profile"),
     Loc("ControlMixEditor.Commands.LoadFromProfileToolTip",
         "Replaces the stages of the control mix with the user profile with the profile index, and "
         "activates the mix.")}};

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
    notifications_ = &shell.notifications;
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
    notifications_ = nullptr;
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
    const StringView sections[] = {ControlMixEditorMixSection, ControlMixEditorProfileSection};
    for (const StringView section : sections) {
        if (auto added =
                menus.AddSection(menuOwner_, ControlMixEditorToolBarName, {.name = section});
            !added) {
            return added;
        }
    }

    for (const CommandRow& row : CommandRows) {
        if (auto added = menus.AddEntry(menuOwner_, ControlMixEditorToolBarName, row.section,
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
    auto column = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    if (!made || !column) {
        return Made::Failure(ErrorCode::OutOfMemory);
    }

    const SharedPtr<Window>& window = made.Value();
    window->mix = mix.Value()->Id();
    window->owner = this;
    window->mixes = mixes_;
    window->target = {.packages = &packages,
                      .document = args.details.document,
                      .commands = args.details.commands,
                      .mix = args.details.object};
    window->set = commandSet_;
    window->content = column.Value().Get();
    auto row = MakeProfileRow(window, args.details.shaper);
    if (!row) {
        return Made::Failure(row.Error());
    }

    if (auto added = column.Value()->TryAddSlot(row.Value(), {.before = ProfileRowPadding,
                                                              .after = ProfileRowPadding,
                                                              .crossBefore = ProfileRowPadding,
                                                              .crossAfter = ProfileRowPadding});
        !added) {
        return Made::Failure(added.Error());
    }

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

    auto details = extensions_->MakeAssetDetails(args.details);
    if (!details) {
        return Made::Failure(details.Error());
    }

    window->details = Move(details.Value());
    if (auto added =
            column.Value()->TryAddSlot(window->details.element, {.rule = ui::StackSizeRule::Fill});
        !added) {
        ReleaseWindow(*window);
        return Made::Failure(added.Error());
    }

    return Made::Success({.element = column.Value(),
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
         [](Window& target) noexcept { (void)target.mixes->Solo(target.mix); }, always},
        {ControlMixEditorSaveProfileCommand,
         [](Window& target) noexcept { target.owner->SaveProfile(target); }, always},
        {ControlMixEditorLoadProfileCommand,
         [](Window& target) noexcept { target.owner->LoadProfile(target); }, always}};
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

Result<SharedPtr<ui::SpinBox>>
ControlMixEditorRegistration::MakeProfileBox(const SharedPtr<Window>& window,
                                             const SharedPtr<ui::TextShaper>& shaper) noexcept {
    using Made = Result<SharedPtr<ui::SpinBox>>;
    auto made = SharedPtr<ui::SpinBox>::TryMake(
        allocator_, allocator_, shaper,
        ui::Platform{.readClipboardText = &platform::ReadClipboardText,
                     .writeClipboardText = &platform::WriteClipboardText});
    if (!made) {
        return made;
    }

    ui::SpinBox& box = *made.Value();
    Result<void> built = box.Initialize(ui::NormalFontSize);
    if (built) {
        built = box.SetNumericKind(ui::NumericKind::Int32);
    }

    if (built) {
        built = box.SetValueRange(0.0, static_cast<double>(MaxControlMixProfileIndex));
    }

    if (built) {
        built = box.SetMinDesiredWidth(ProfileBoxWidth);
    }

    if (built) {
        built = box.SetValue(window->profile);
    }

    if (built) {
        built = box.SetAccessibility(Text(ProfileIndexText), {}, ui::AccessibleBehavior::Custom,
                                     ui::AccessibleBehavior::Auto, false);
    }

    if (built) {
        built = ui::SetTextToolTip(box, allocator_, shaper, Text(ProfileIndexToolTipText));
    }

    if (!built) {
        return Made::Failure(built.Error());
    }

    // 창 내용이 칸을 쥐고 창 기록도 내용을 쥐므로 약하게 잡는다.
    box.SetOnChanged(Delegate<void(double)>::CreateLambda(
        [weak = WeakPtr<Window>(window)](double value) noexcept {
            if (const SharedPtr<Window> target = weak.Lock()) {
                target->profile = static_cast<uint32>(value);
            }
        }));
    return made;
}

Result<SharedPtr<ui::StackPanel>>
ControlMixEditorRegistration::MakeProfileRow(const SharedPtr<Window>& window,
                                             const SharedPtr<ui::TextShaper>& shaper) noexcept {
    using Made = Result<SharedPtr<ui::StackPanel>>;
    auto label = ui::MakePlainLabel(allocator_, shaper, Text(ProfileIndexText), ui::NormalFontSize);
    if (!label) {
        return Made::Failure(label.Error());
    }

    auto box = MakeProfileBox(window, shaper);
    if (!box) {
        return Made::Failure(box.Error());
    }

    auto row =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Horizontal);
    if (!row) {
        return Made::Failure(row.Error());
    }

    Result<void> built = row.Value()->SetSpacing(ProfileRowGap);
    if (built) {
        built = row.Value()->TryAddSlot(label.Value(), {.alignment = ui::StackAlignment::Center});
    }

    if (built) {
        built = row.Value()->TryAddSlot(box.Value(), {.alignment = ui::StackAlignment::Center});
    }

    return built ? Move(row) : Made::Failure(built.Error());
}

void ControlMixEditorRegistration::SaveProfile(const Window& window) noexcept {
    config::ConfigContext* settings = extensions_->EngineContext().settings;
    const Result<void> saved =
        settings != nullptr ? SaveMixToProfile(*settings, window.target, window.profile, allocator_)
                            : Result<void>::Failure(ErrorCode::Unsupported);
    if (saved) {
        NotifyProfile(window, ProfileSavedText, {}, true);
        return;
    }

    Log::Warning(LogEditorAudio, "{Mix} could not be saved to profile {Index} ({Error})",
                 window.mix, window.profile, ErrorCodeName(saved.Error()));
    NotifyProfile(window, ProfileSaveFailedText,
                  saved.Error() == ErrorCode::Unsupported
                      ? Text(ProfileNoFolderText)
                      : Text::FromValue(ErrorCodeName(saved.Error())),
                  false);
}

void ControlMixEditorRegistration::LoadProfile(const Window& window) noexcept {
    const config::ConfigContext* settings = extensions_->EngineContext().settings;
    const Result<uint32> skipped =
        settings != nullptr
            ? LoadMixFromProfile(*settings, window.target, window.profile, allocator_)
            : Result<uint32>::Failure(ErrorCode::Unsupported);
    if (!skipped) {
        Log::Warning(LogEditorAudio, "{Mix} could not be loaded from profile {Index} ({Error})",
                     window.mix, window.profile, ErrorCodeName(skipped.Error()));
        NotifyProfile(window, ProfileLoadFailedText,
                      skipped.Error() == ErrorCode::NotFound ? Text(ProfileMissingText)
                      : skipped.Error() == ErrorCode::Unsupported
                          ? Text(ProfileNoFolderText)
                          : Text::FromValue(ErrorCodeName(skipped.Error())),
                      false);
        return;
    }

    NotifyProfile(
        window, ProfileLoadedText,
        skipped.Value() != 0
            ? Text::Format(ProfileSkippedText, {{"Count", static_cast<int64>(skipped.Value())}})
            : Text(),
        true);
    // UE LoadMixFromProfile도 불러온 다음에 켠다. 켜지 못하면 mixes가 알린다.
    (void)window.mixes->Activate(window.mix);
}

void ControlMixEditorRegistration::NotifyProfile(const Window& window, TextLiteral title,
                                                 Text&& detail, bool succeeded) noexcept {
    ui::NotificationInfo info(allocator_);
    info.text = Text::Format(title, {{"Name", window.mixes->NameOf(window.mix)},
                                     {"Index", static_cast<int64>(window.profile)}});
    info.subText = Move(detail);
    info.expireDuration = ProfileNoticeSeconds;
    info.defaultState = succeeded ? ui::NotificationCompletionState::Success
                                  : ui::NotificationCompletionState::Fail;
    if (!succeeded) {
        (void)notifications_->AddShowLogLink(info);
    }

    (void)notifications_->Add(Move(info));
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
        const SharedPtr<ui::CommandList> commands = window && window->content == &content
                                                        ? window->commands.Lock()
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

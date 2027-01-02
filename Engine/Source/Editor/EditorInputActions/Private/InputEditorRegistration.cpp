#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "InputEditorRegistration.h"

#include "EditorInputActionsLog.h"
#include "HapticPreview.h"
#include "HapticPreviewMenu.h"
#include "InputContextCreation.h"
#include "InputContextLayout.h"
#include "InputCurveCleanup.h"
#include "InputWindowCheck.h"
#include "PlatformGamepadLink.h"

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Menus/MenuEntryDesc.h>
#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Menus/MenuSectionDesc.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Shell/AssetCategory.h>
#include <EditorFramework/Shell/AssetContextMenuContext.h>
#include <EditorFramework/Shell/AssetInlineCreateArgs.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorFramework/Shell/ShellFrameExtension.h>
#include <EditorFramework/Shell/TryoutExtension.h>
#include <InputActions/Haptics/HapticAttenuation.generated.h>
#include <InputActions/Haptics/HapticAttenuation.h>
#include <InputActions/Haptics/HapticEffectAsset.generated.h>
#include <InputActions/Haptics/HapticEffectAsset.h>
#include <InputActions/InputAction.generated.h>
#include <InputActions/InputAction.h>
#include <InputActions/InputContext.generated.h>
#include <InputActions/InputContext.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <Platform/Clock.h>
#include <PlatformWindow/Window.h>
#include <UiCore/ThemeColors.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Notifications/NotificationInfo.h>

namespace rocks::editor {

namespace {

// 속성 창 하나라 그래프 편집기보다 좁다.
constexpr uint32 WindowWidth = 640;
constexpr uint32 WindowHeight = 720;
constexpr StringView MenuOwnerName = "EditorInputActions";
constexpr StringView ActionMenuName = "AssetBrowser.AssetContextMenu.InputAction";
// UE의 에셋 메뉴에서 종류의 동작이 서는 묶음이다. 메뉴의 맨 위다.
constexpr StringView ActionMenuSection = "GetAssetActions";

constexpr ui::VectorImageKey ActionIcon = ui::VectorImageKey::FromPath("AssetBrowser/InputAction");
constexpr ui::VectorImageKey ContextIcon =
    ui::VectorImageKey::FromPath("AssetBrowser/InputContext");
constexpr ui::VectorImageKey HapticIcon = ui::VectorImageKey::FromPath("AssetBrowser/HapticEffect");
constexpr ui::VectorImageKey HapticAttenuationIcon =
    ui::VectorImageKey::FromPath("AssetBrowser/HapticAttenuation");

constexpr TextLiteral HapticsSectionText = Loc("AssetKind.HapticsMenu", "Haptics");
constexpr TextLiteral ActionsSectionText = Loc("InputEditor.ActionsSection", "Input Actions");
constexpr TextLiteral ActionMenuHeadingText =
    Loc("InputEditor.Menu.ActionActions", "Input Action Actions");
constexpr TextLiteral CreateContextText =
    Loc("InputEditor.Menu.CreateContext", "Create an Input Context");
constexpr TextLiteral CreateContextToolTipText =
    Loc("InputEditor.Menu.CreateContextToolTip",
        "Creates an input context with an empty mapping for each selected input action.");
constexpr TextLiteral CreateFailedText =
    Loc("InputEditor.CreateFailed", "{Name} could not be created");

} // namespace

// 창 하나의 내용이다. 배치는 보기가 빌리므로 보기를 놓은 뒤에 놓는다.
struct InputEditorRegistration::WindowContent {
    InputCurveCleanup cleanup;
    SharedPtr<InputContextLayout> layout;
    AssetDetailsContent details;
    // self-test가 보는 창의 재료다. 문서와 명령은 Release까지 산다.
    InputWindowCheckArgs check;

    void Release() noexcept {
        details.release.ExecuteIfBound();
        if (layout) {
            layout->Release();
        }

        cleanup.Release();
    }
};

InputEditorRegistration::InputEditorRegistration(Allocator& allocator) noexcept
    : allocator_(allocator), windows_(allocator) {
}

InputEditorRegistration::~InputEditorRegistration() noexcept {
    Release();
}

Result<void> InputEditorRegistration::Register(const Shell& shell,
                                               const ModuleLease& lease) noexcept {
    if (extensions_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    extensions_ = &shell.extensions;
    notifications_ = &shell.notifications;
    Result<void> registered = RegisterAll(shell, lease);
    if (!registered) {
        Log::Error(LogEditorInputActions,
                   "The input asset editors could not be registered ({Error})",
                   ErrorCodeName(registered.Error()));
        Release();
    }

    return registered;
}

void InputEditorRegistration::Release() noexcept {
    naming_.Reset();
    menuOwner_.Reset();
    // 종류의 미리듣기가 preview_를 부르므로 종류를 먼저 놓는다.
    for (AssetKindToken& kind : kinds_) {
        kind.Reset();
    }

    // 편집기를 놓으면 host가 그 창의 내용을 놓는다.
    for (ShellExtensionToken& editor : editors_) {
        editor.Reset();
    }

    tryout_.Reset();
    frame_.Reset();
    if (preview_) {
        preview_->Detach();
        preview_.Reset();
    }

    extensions_ = nullptr;
    notifications_ = nullptr;
}

Result<void> InputEditorRegistration::RegisterAll(const Shell& shell,
                                                  const ModuleLease& lease) noexcept {
    struct KindRow {
        TypeId type;
        TextLiteral text;
        ui::VectorImageKey icon;
        // 비면 공용 에셋 창으로 연다.
        StringView editor;
        Optional<TextLiteral> editorText;
        // 만들기 메뉴에서 Input 아래에 한 겹 더 둔다.
        bool isHaptic = false;
        // 브라우저에서 미리 재생한다.
        bool canPreview = false;
    };
    if (auto preview = RegisterPreview(shell, lease); !preview) {
        return preview;
    }

    const KindRow rows[KindCount] = {
        {ObjectTypeIdOf<input::InputAction>(), Loc("AssetKind.InputAction", "Input Action"),
         ActionIcon, InputActionEditorName, Loc("InputEditor.ActionEditor", "Input Action Editor")},
        {ObjectTypeIdOf<input::InputContext>(), Loc("AssetKind.InputContext", "Input Context"),
         ContextIcon, InputContextEditorName,
         Loc("InputEditor.ContextEditor", "Input Context Editor")},
        {ObjectTypeIdOf<input::HapticEffectAsset>(), Loc("AssetKind.HapticEffect", "Haptic Effect"),
         HapticIcon, HapticEffectEditorName,
         Loc("InputEditor.HapticEditor", "Haptic Effect Editor"), true, true},
        {ObjectTypeIdOf<input::HapticAttenuation>(),
         Loc("AssetKind.HapticAttenuation", "Haptic Attenuation"),
         HapticAttenuationIcon,
         StringView(),
         {},
         true}};
    for (usize index = 0; index < KindCount; ++index) {
        const KindRow& row = rows[index];
        if (!row.editor.IsEmpty()) {
            auto editor = shell.extensions.RegisterAssetEditor(
                row.type,
                {.name = row.editor,
                 .displayName = Text(row.editorText.Value()),
                 .make = AssetEditorFactory::CreateLambda(
                     [this, type = row.type](const AssetEditorArgs& args) noexcept {
                         return Make(type, args);
                     }),
                 .windowWidth = WindowWidth,
                 .windowHeight = WindowHeight,
                 .selfCheck = AssetEditorSelfCheck::CreateLambda(
                     [this](ui::Element& content, const PanelSelfCheckContext& context) noexcept {
                         return SelfCheck(content, context);
                     }),
                 .lease = lease});
            if (!editor) {
                return Result<void>::Failure(editor.Error());
            }

            editors_[index] = Move(editor.Value());
        }

        auto kind = shell.kinds.Register(
            {.type = row.type,
             .displayName = Text(row.text),
             .icon = row.icon,
             .tint = ui::ThemeSlot::AccentYellow,
             .categories = AssetCategoryBit(AssetCategory::Input),
             .create = AssetCreator::CreateLambda(
                 [this](const AssetCreateArgs& args) noexcept { return CreateDefault(args); }),
             .createSection = Text(row.isHaptic ? HapticsSectionText : ActionsSectionText),
             .preview = row.canPreview ? MakePreview() : AssetPreview{},
             .lease = lease});
        if (!kind) {
            return Result<void>::Failure(kind.Error());
        }

        kinds_[index] = Move(kind.Value());
    }

    return RegisterMenu(shell.menus, lease);
}

Result<void> InputEditorRegistration::RegisterPreview(const Shell& shell,
                                                      const ModuleLease& lease) noexcept {
    auto gamepads = SharedPtr<PlatformGamepadLink>::TryMake(allocator_, allocator_);
    if (!gamepads) {
        return Result<void>::Failure(gamepads.Error());
    }

    auto preview = SharedPtr<HapticPreview>::TryMake(allocator_, allocator_, gamepads.Value());
    if (!preview) {
        return Result<void>::Failure(preview.Error());
    }

    preview_ = Move(preview.Value());
    preview_->Attach(shell.extensions, shell.notifications);
    HapticPreview* target = preview_.Get();
    auto frame = shell.extensions.RegisterFrameExtension(
        {.owner = MenuOwnerName,
         .update = Delegate<void()>::CreateLambda([target]() noexcept {
             target->SetForeground(platform::IsApplicationForeground());
             target->Tick(platform::MonotonicNanoseconds());
         }),
         .needsFrames = Delegate<bool()>::CreateLambda(
             [target]() noexcept { return !target->Playing().IsNull(); }),
         .detach = Delegate<void()>::CreateLambda([target]() noexcept { target->Stop(); }),
         .lease = lease});
    if (!frame) {
        return Result<void>::Failure(frame.Error());
    }

    frame_ = Move(frame.Value());
    auto tryout = shell.extensions.RegisterTryoutExtension(
        {.owner = MenuOwnerName,
         .started = Delegate<void(Engine&)>::CreateLambda(
             [target](Engine&) noexcept { target->SetTryoutRunning(true); }),
         .ending = Delegate<void(Engine&)>::CreateLambda(
             [target](Engine&) noexcept { target->SetTryoutRunning(false); }),
         .lease = lease});
    if (!tryout) {
        return Result<void>::Failure(tryout.Error());
    }

    tryout_ = Move(tryout.Value());
    return Result<void>::Success();
}

AssetPreview InputEditorRegistration::MakePreview() noexcept {
    HapticPreview* target = preview_.Get();
    return {.toggle = Delegate<void(AssetId)>::CreateLambda(
                [target](AssetId effect) noexcept { target->Toggle(effect); }),
            .isPlaying = Delegate<bool(AssetId)>::CreateLambda(
                [target](AssetId effect) noexcept { return target->IsPlaying(effect); })};
}

Result<void> InputEditorRegistration::RegisterMenu(MenuRegistry& menus,
                                                   const ModuleLease& lease) noexcept {
    auto owner = menus.CreateOwner(MenuOwnerName, lease);
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    menuOwner_ = Move(owner.Value());
    if (auto added = AddHapticPreviewMenus(menus, menuOwner_, *preview_); !added) {
        return added;
    }

    // 다른 형식이 섞인 선택은 이 메뉴를 열지 않는다(AssetKindRegistry::CommonKindType).
    return menus.AddDynamicSection(
        menuOwner_, ActionMenuName,
        {.name = ActionMenuSection,
         .heading = Text(ActionMenuHeadingText),
         .insert = {.position = MenuInsertPosition::First}},
        {.menu = MenuDynamicFill::CreateLambda(
             [this](ui::MenuBuilder& menu, const MenuFillContext& context) noexcept {
                 return FillActionMenu(menu, context);
             })});
}

Result<AssetEditorContent> InputEditorRegistration::Make(TypeId type,
                                                         const AssetEditorArgs& args) noexcept {
    using Made = Result<AssetEditorContent>;
    // 내용의 lease와 배치를 창이 닫힐 때까지 쥔다.
    auto window = SharedPtr<WindowContent>::TryMake(allocator_);
    if (!window) {
        return Made::Failure(window.Error());
    }

    auto release = Delegate<void()>::TryCreateLambda(
        allocator_, [kept = window.Value()]() noexcept { kept->Release(); });
    if (!release) {
        return Made::Failure(release.Error());
    }

    AssetDetailsArgs details = args.details;
    if (details.assets == nullptr || !details.assets->IsOpen()) {
        return Made::Failure(ErrorCode::NotReady);
    }

    const Result<void> cleaning =
        window.Value()->cleanup.Start({.packages = &details.assets->Packages(),
                                       .document = details.document,
                                       .commands = details.commands,
                                       .object = details.object});
    if (!cleaning) {
        return Made::Failure(cleaning.Error());
    }

    if (type == ObjectTypeIdOf<input::InputContext>()) {
        auto layout = MakeContextLayout(args);
        if (!layout) {
            window.Value()->Release();
            return Made::Failure(layout.Error());
        }

        window.Value()->layout = Move(layout.Value());
        details.instanceLayouts = window.Value()->layout->Layouts();
    }

    auto content = extensions_->MakeAssetDetails(details);
    if (!content) {
        window.Value()->Release();
        return Made::Failure(content.Error());
    }

    WindowContent& kept = *window.Value();
    kept.details = Move(content.Value());
    kept.check = {.allocator = &allocator_,
                  .assets = details.assets,
                  .document = details.document,
                  .commands = details.commands,
                  .object = details.object,
                  .layout = kept.layout.Get()};
    for (usize index = windows_.Size(); index-- > 0;) {
        if (!windows_[index].Lock()) {
            // 있는 번호라 실패하지 않는다.
            (void)windows_.TryRemoveAt(index);
        }
    }

    if (auto listed = windows_.TryPushBack(WeakPtr<WindowContent>(window.Value())); !listed) {
        kept.Release();
        return Made::Failure(listed.Error());
    }

    return Made::Success({.element = kept.details.element, .release = Move(release.Value())});
}

bool InputEditorRegistration::SelfCheck(ui::Element& content,
                                        const PanelSelfCheckContext& context) noexcept {
    for (const WeakPtr<WindowContent>& weak : windows_) {
        const SharedPtr<WindowContent> window = weak.Lock();
        if (window && window->details.element.Get() == &content) {
            return InputWindowCheck(content, window->check, context).Run();
        }
    }

    Log::Error(LogEditorInputActions,
               "The input asset window self check got content it did not make");
    return false;
}

Result<SharedPtr<InputContextLayout>>
InputEditorRegistration::MakeContextLayout(const AssetEditorArgs& args) noexcept {
    using LayoutResult = Result<SharedPtr<InputContextLayout>>;
    auto layout = SharedPtr<InputContextLayout>::TryMake(allocator_, allocator_);
    auto gamepads = SharedPtr<PlatformGamepadLink>::TryMake(allocator_, allocator_);
    if (!layout || !gamepads) {
        return LayoutResult::Failure(layout ? gamepads.Error() : layout.Error());
    }

    const Result<void> started =
        layout.Value()->Start({.document = args.details.document,
                               .commands = args.details.commands,
                               .context = args.details.object,
                               .assets = args.details.assets,
                               .assetEvents = args.assetEvents,
                               .gamepads = gamepads.Value(),
                               .notify = Delegate<void(const Text&)>::CreateLambda(
                                   [this](const Text& text) noexcept { NotifyMapping(text); })});
    return started ? Move(layout) : LayoutResult::Failure(started.Error());
}

void InputEditorRegistration::NotifyMapping(const Text& text) noexcept {
    if (notifications_ == nullptr) {
        return;
    }

    ui::NotificationInfo info(allocator_);
    info.text = text.Clone();
    // 띄우지 못하면 Add가 원인을 남긴다.
    (void)notifications_->Add(Move(info));
}

Result<void> InputEditorRegistration::FillActionMenu(ui::MenuBuilder& menu,
                                                     const MenuFillContext& context) noexcept {
    const AssetContextMenuContext* selected = context.Find<AssetContextMenuContext>();
    if (selected == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 메뉴는 고른 에셋을 다음 메뉴까지만 빌려 준다.
    auto actions = SharedPtr<Array<AssetId>>::TryMake(allocator_, allocator_);
    if (!actions) {
        return Result<void>::Failure(actions.Error());
    }

    if (auto copied = actions.Value()->TryAppend(selected->assets); !copied) {
        return copied;
    }

    menu.AddEntry(CreateContextText,
                  {.execute = Delegate<void()>::CreateLambda(
                       [this, chosen = actions.Value(), browsing = selected->browsing]() noexcept {
                           CreateContextFrom(chosen->View(), browsing);
                       }),
                   .icon = ContextIcon,
                   .toolTip = CreateContextToolTipText});
    return Result<void>::Success();
}

void InputEditorRegistration::CreateContextFrom(Span<const AssetId> actions,
                                                ShellAssetBrowsing* browsing) noexcept {
    EditorAssetSession* session = extensions_ != nullptr ? extensions_->AssetSession() : nullptr;
    String folder(allocator_);
    String name(allocator_);
    Result<void> done =
        session == nullptr || !session->IsOpen() ? Result<void>::Failure(ErrorCode::NotReady)
        : actions.IsEmpty()                      ? Result<void>::Failure(ErrorCode::InvalidArgument)
                            : SuggestInputContextPath(*session, actions[0], folder, name);
    if (done && browsing != nullptr) {
        // 이름을 짓는 동안 메뉴의 목록이 사라지므로 따로 쥔다.
        auto chosen = SharedPtr<Array<AssetId>>::TryMake(allocator_, allocator_);
        done = chosen ? chosen.Value()->TryAppend(actions) : Result<void>::Failure(chosen.Error());
        if (done) {
            auto begun = browsing->BeginCreate(
                {.folder = folder.View(),
                 .name = name.View(),
                 .type = ObjectTypeIdOf<input::InputContext>(),
                 .create = AssetCreator::CreateLambda(
                     [this, kept = chosen.Value()](const AssetCreateArgs& args) noexcept {
                         return CreateContext(args.path, kept->View());
                     })});
            if (begun) {
                naming_ = Move(begun.Value());
            } else {
                done = Result<void>::Failure(begun.Error());
            }
        }
    } else if (done) {
        done = folder.TryAppend("/");
        if (done) {
            done = folder.TryAppend(name.View());
        }

        if (done) {
            // 실패는 CreateContext가 알린다.
            (void)CreateContext(folder.View(), actions);
        }
    }

    if (!done) {
        Log::Error(LogEditorInputActions,
                   "An input context could not be created from {Count} input actions ({Error})",
                   actions.Size(), ErrorCodeName(done.Error()));
        NotifyCreateFailed(name.View(), done.Error());
    }
}

Result<AssetId> InputEditorRegistration::CreateDefault(const AssetCreateArgs& args) noexcept {
    EditorAssetSession* session = extensions_ != nullptr ? extensions_->AssetSession() : nullptr;
    AssetOperationReport report(allocator_);
    Result<void> created = session != nullptr && session->IsOpen()
                               ? session->CreateAsset(args.path, args.type, {}, report)
                               : Result<void>::Failure(ErrorCode::NotReady);
    return Finish(args.path,
                  created ? Result<AssetId>::Success(report.id)
                          : Result<AssetId>::Failure(created.Error()),
                  report);
}

Result<AssetId> InputEditorRegistration::CreateContext(StringView path,
                                                       Span<const AssetId> actions) noexcept {
    EditorAssetSession* session = extensions_ != nullptr ? extensions_->AssetSession() : nullptr;
    AssetOperationReport report(allocator_);
    const Result<AssetId> made = session != nullptr && session->IsOpen()
                                     ? CreateInputContext(*session, path, actions, report)
                                     : Result<AssetId>::Failure(ErrorCode::NotReady);
    return Finish(path, made, report);
}

Result<AssetId> InputEditorRegistration::Finish(StringView path, const Result<AssetId>& made,
                                                const AssetOperationReport& report) noexcept {
    if (made) {
        return Result<AssetId>::Success(made.Value());
    }

    Log::Error(LogEditorInputActions, "'{Path}' could not be created ({Error}, {Diagnostic})", path,
               ErrorCodeName(made.Error()), AssetDiagnosticName(report.diagnostic.code));
    NotifyCreateFailed(path, made.Error());
    return Result<AssetId>::Failure(made.Error());
}

void InputEditorRegistration::NotifyCreateFailed(StringView path, ErrorCode error) noexcept {
    if (notifications_ == nullptr) {
        return;
    }

    ui::NotificationInfo info(allocator_);
    // 이름을 정하기 전에 실패하면 종류 이름을 보인다.
    info.text =
        Text::Format(CreateFailedText,
                     {{"Name", path.IsEmpty() ? Text(Loc("AssetKind.InputContext", "Input Context"))
                                              : Text::FromValue(path)}});
    info.subText = Text::FromValue(ErrorCodeName(error));
    info.defaultState = ui::NotificationCompletionState::Fail;
    (void)notifications_->AddShowLogLink(info);
    // 띄우지 못하면 Add가 원인을 남긴다.
    (void)notifications_->Add(Move(info));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA

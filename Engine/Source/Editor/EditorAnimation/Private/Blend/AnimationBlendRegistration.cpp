#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationBlendRegistration.h"

#include "../EditorAnimationLog.h"
#include "AnimationBlendCreate.h"
#include "AnimationBlendWindow.h"

#include <Animation/Blend/AnimationBlend.generated.h>
#include <Animation/Blend/AnimationBlend.h>
#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorAnimation/AnimationBlendEditorIds.h>
#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Shell/AssetCategory.h>
#include <EditorFramework/Shell/AssetEditorMenuContext.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiCore/ThemeColors.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::editor {

namespace animation_blend_registration {

constexpr TextLiteral EditorText = Loc("AnimationBlendEditor.Name", "Animation Blend Editor");
constexpr TextLiteral KindText = Loc("AssetKind.AnimationBlend", "Animation Blend");
constexpr TextLiteral OneAxisText = Loc("AssetKind.AnimationBlend1D", "Animation Blend 1D");
constexpr StringView MenuOwnerName = "EditorAnimation.AnimationBlendEditor";
constexpr ui::VectorImageKey KindIcon = ui::VectorImageKey::FromPath("AssetBrowser/AnimationBlend");
// 기본 배치를 바꾸면 올린다.
constexpr uint32 LayoutVersion = 1;

} // namespace animation_blend_registration

AnimationBlendRegistration::AnimationBlendRegistration(Allocator& allocator) noexcept
    : allocator_(allocator), windows_(allocator) {
}

AnimationBlendRegistration::~AnimationBlendRegistration() noexcept {
    Release();
}

Result<void> AnimationBlendRegistration::Register(const Shell& shell,
                                                  const ModuleLease& lease) noexcept {
    if (extensions_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    extensions_ = &shell.extensions;
    platform_ = shell.platform;
    Result<void> ready = RegisterKinds(shell, lease);
    if (ready) {
        ready = RegisterToolBar(shell.menus, lease);
    }

    if (ready) {
        ready = RegisterEditor(lease);
    }

    if (!ready) {
        Log::Error(LogEditorAnimation, "The blend editor could not be registered ({Error})",
                   ErrorCodeName(ready.Error()));
        Release();
    }

    return ready;
}

void AnimationBlendRegistration::Release() noexcept {
    editor_.Reset();
    menuOwner_.Reset();
    twoAxes_.Reset();
    oneAxis_.Reset();
    kind_.Reset();
    windows_.Clear();
    extensions_ = nullptr;
}

Result<void> AnimationBlendRegistration::RegisterKinds(const Shell& shell,
                                                       const ModuleLease& lease) noexcept {
    using namespace animation_blend_registration;
    const TypeId type = ObjectTypeIdOf<AnimationBlend>();
    auto kind = shell.kinds.Register({.type = type,
                                      .displayName = Text(KindText),
                                      .icon = KindIcon,
                                      .tint = ui::ThemeSlot::AccentPink,
                                      .categories = AssetCategoryBit(AssetCategory::Animation),
                                      .lease = lease});
    if (!kind) {
        return Result<void>::Failure(kind.Error());
    }

    kind_ = Move(kind.Value());
    const AnimationBlendCreateServices services{.allocator = allocator_,
                                                .extensions = shell.extensions,
                                                .notifications = shell.notifications};
    struct Row {
        TextLiteral text;
        uint32 axisCount;
        AssetKindToken& token;
    };
    const Row rows[] = {{OneAxisText, 1, oneAxis_}, {KindText, AnimationBlendMaxAxes, twoAxes_}};
    for (const Row& row : rows) {
        const uint32 axisCount = row.axisCount;
        auto creation = shell.kinds.RegisterCreation(
            {.type = type,
             .displayName = Text(row.text),
             .defaultName = NewAnimationBlendName(axisCount),
             .icon = KindIcon,
             .categories = AssetCategoryBit(AssetCategory::Animation),
             .begin = AssetCreationStarter::CreateLambda(
                 [services, axisCount](const AssetCreationStart& start) noexcept {
                     BeginAnimationBlendCreate(services, start, axisCount);
                 }),
             .lease = lease});
        if (!creation) {
            return Result<void>::Failure(creation.Error());
        }

        row.token = Move(creation.Value());
    }

    return Result<void>::Success();
}

Result<void> AnimationBlendRegistration::RegisterToolBar(MenuRegistry& menus,
                                                         const ModuleLease& lease) noexcept {
    auto owner = menus.CreateOwner(animation_blend_registration::MenuOwnerName, lease);
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    // 툴바 자체는 host가 창을 열 때 등록한다.
    menuOwner_ = Move(owner.Value());
    return menus.AddDynamicSection(
        menuOwner_, AnimationBlendEditorToolBarName, {.name = AnimationBlendStatusSection},
        {.toolBar = ToolBarDynamicFill::CreateLambda(
             [this](ui::ToolBarBuilder& bar, const MenuFillContext& context) noexcept {
                 return FillToolBar(bar, context);
             })});
}

Result<void> AnimationBlendRegistration::RegisterEditor(const ModuleLease& lease) noexcept {
    using namespace animation_blend_registration;
    auto editor = extensions_->RegisterAssetEditor(
        ObjectTypeIdOf<AnimationBlend>(),
        {.name = AnimationBlendEditorName,
         .displayName = Text(EditorText),
         .make = AssetEditorFactory::CreateLambda(
             [this](const AssetEditorArgs& args) noexcept { return Make(args); }),
         .layoutVersion = LayoutVersion,
         .selfCheck = AssetEditorSelfCheck::CreateLambda(
             [this](ui::Element& content, const PanelSelfCheckContext& context) noexcept {
                 return SelfCheck(content, context);
             }),
         .lease = lease});
    if (!editor) {
        return Result<void>::Failure(editor.Error());
    }

    editor_ = Move(editor.Value());
    return Result<void>::Success();
}

Result<AssetEditorContent> AnimationBlendRegistration::Make(const AssetEditorArgs& args) noexcept {
    using Made = Result<AssetEditorContent>;
    auto made = SharedPtr<AnimationBlendWindow>::TryMake(allocator_, allocator_);
    if (!made) {
        return Made::Failure(made.Error());
    }

    const SharedPtr<AnimationBlendWindow>& window = made.Value();
    Result<void> built =
        window->Build({.editor = &args, .extensions = extensions_, .platform = platform_});
    if (built) {
        built = KeepWindow(window);
    }

    // host가 release를 부른 뒤 놓으면 창 객체가 부서진다.
    auto release = Delegate<void()>::CreateLambda([window]() noexcept { window->Release(); });
    if (!built) {
        release.Execute();
        return Made::Failure(built.Error());
    }

    return Made::Success(
        {.element = SharedPtr<ui::Element>(window->Docks()),
         .docks = window->Docks(),
         .release = Move(release),
         .confirmSave = Delegate<Result<void>(AssetEditorCloseReply&&)>::CreateLambda(
             [window](AssetEditorCloseReply&& reply) noexcept {
                 return window->AskBeforeSave(Move(reply));
             })});
}

Result<void>
AnimationBlendRegistration::KeepWindow(const SharedPtr<AnimationBlendWindow>& window) noexcept {
    // 놓인 창을 치운다.
    for (usize index = windows_.Size(); index > 0; --index) {
        if (!windows_[index - 1].Lock()) {
            (void)windows_.TryRemoveAt(index - 1);
        }
    }

    return windows_.TryPushBack(WeakPtr<AnimationBlendWindow>(window));
}

SharedPtr<AnimationBlendWindow>
AnimationBlendRegistration::FindWindow(const ui::Element* docks) const noexcept {
    for (const WeakPtr<AnimationBlendWindow>& weak : windows_) {
        SharedPtr<AnimationBlendWindow> window = weak.Lock();
        if (window && docks != nullptr &&
            static_cast<const ui::Element*>(window->Docks().Get()) == docks) {
            return window;
        }
    }

    return {};
}

Result<void> AnimationBlendRegistration::FillToolBar(ui::ToolBarBuilder& bar,
                                                     const MenuFillContext& context) noexcept {
    const AssetEditorMenuContext* editor = context.Find<AssetEditorMenuContext>();
    const SharedPtr<AnimationBlendWindow> window =
        editor != nullptr ? FindWindow(editor->docks) : SharedPtr<AnimationBlendWindow>{};
    // 메뉴 편집기의 미리 보기에는 창이 없다.
    return window ? window->FillToolBar(bar) : Result<void>::Success();
}

bool AnimationBlendRegistration::SelfCheck(ui::Element& content,
                                           const PanelSelfCheckContext& context) noexcept {
    if (const SharedPtr<AnimationBlendWindow> window = FindWindow(&content)) {
        return window->SelfCheck(context);
    }

    Log::Error(LogEditorAnimation, "The blend editor self check got content it did not make");
    return false;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationBlendRegistration.h"

#include "../EditorAnimationLog.h"
#include "../Preview/AnimationPreview.h"
#include "../Preview/AnimationPreviewMeshBar.h"
#include "../Preview/AnimationPreviewPanel.h"
#include "../Preview/AnimationRelatedAssets.h"
#include "../Preview/AnimationSkeletonPreferences.h"
#include "AnimationBlendCommands.h"
#include "AnimationBlendCreate.h"
#include "AnimationBlendWindow.h"
#include "Preview/AnimationBlendPreview.h"

#include <Animation/Blend/AnimationBlend.generated.h>
#include <Animation/Blend/AnimationBlend.h>
#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorAnimation/AnimationBlendEditorIds.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Shell/AssetCategory.h>
#include <EditorFramework/Shell/AssetEditorMenuContext.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <SkeletonView/RelatedAssetBar.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiCore/ThemeColors.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Application/Commands.h>

namespace rocks::editor {

namespace animation_blend_registration {

constexpr TextLiteral EditorText = Loc("AnimationBlendEditor.Name", "Animation Blend Editor");
constexpr TextLiteral KindText = Loc("AssetKind.AnimationBlend", "Animation Blend");
constexpr TextLiteral OneAxisText = Loc("AssetKind.AnimationBlend1D", "Animation Blend 1D");
constexpr StringView MenuOwnerName = "EditorAnimation.AnimationBlendEditor";
constexpr ui::VectorImageKey KindIcon = ui::VectorImageKey::FromPath("AssetBrowser/AnimationBlend");
// 기본 배치를 바꾸면 올린다.
constexpr uint32 LayoutVersion = 3;
// viewport 툴바에 더하는 LOD 묶음의 이름이다. 다른 편집기의 것과 달라야 한다.
constexpr StringView LodSection = "AnimationBlendLod";
constexpr AnimationPreviewMeshBarDesc MeshBar{
    .toolBar = AnimationBlendEditorToolBarName,
    .section = AnimationBlendPreviewMeshSection,
    .insert = {.position = MenuInsertPosition::Before, .target = AnimationBlendStatusSection},
    .applyCommand = AnimationBlendEditorApplyPreviewMeshCommand};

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
    viewports_ = shell.viewports;
    relatedAssets_ = shell.relatedAssets;
    skeletons_ = &shell.skeletons;
    Result<void> ready = RegisterKinds(shell, lease);
    if (ready) {
        ready = RegisterCommands(shell.commands, lease);
    }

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
    // 답을 기다리는 만들기를 먼저 끝낸다.
    pending_.Reset();
    editor_.Reset();
    menuOwner_.Reset();
    commandsToken_.Reset();
    if (commandSet_) {
        // 부모 셋은 셸의 것이다.
        (void)commandSet_->SetParent(nullptr);
    }

    twoAxes_.Reset();
    oneAxis_.Reset();
    kind_.Reset();
    windows_.Clear();
    skeletons_ = nullptr;
    relatedAssets_ = nullptr;
    viewports_ = nullptr;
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
    if (!pending_) {
        auto pending = SharedPtr<AssetBrowsingToken>::TryMake(allocator_);
        if (!pending) {
            return Result<void>::Failure(pending.Error());
        }

        pending_ = Move(pending.Value());
    }

    const SkeletonAssetCreateServices services{.allocator = allocator_,
                                               .extensions = shell.extensions,
                                               .notifications = shell.notifications,
                                               .pending = pending_};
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

Result<void> AnimationBlendRegistration::RegisterCommands(EditorCommands& commands,
                                                          const ModuleLease& lease) noexcept {
    if (!commandSet_) {
        auto made = SharedPtr<ui::CommandSet>::TryMake(allocator_, allocator_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        if (auto defined = DefineAnimationBlendCommands(*made.Value(), allocator_); !defined) {
            return defined;
        }

        commandSet_ = Move(made.Value());
    }

    // 부모는 단축키가 겹치는지 보는 범위다.
    const ui::CommandSet* parent = commands.FindSet(GenericCommandSetName);
    if (parent == nullptr) {
        Log::Warning(LogEditorAnimation,
                     "The blend editor commands have no generic command set to check shortcut "
                     "clashes against");
    }

    if (auto parented = commandSet_->SetParent(parent); !parented) {
        return parented;
    }

    auto token = commands.RegisterSet(AnimationBlendEditorCommandSetName, *commandSet_, lease);
    if (!token) {
        return Result<void>::Failure(token.Error());
    }

    commandsToken_ = Move(token.Value());
    return Result<void>::Success();
}

Result<void> AnimationBlendRegistration::RegisterToolBar(MenuRegistry& menus,
                                                         const ModuleLease& lease) noexcept {
    using namespace animation_blend_registration;
    auto owner = menus.CreateOwner(MenuOwnerName, lease);
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    // 툴바 자체는 host가 창을 열 때 등록한다.
    menuOwner_ = Move(owner.Value());
    Result<void> added = menus.AddDynamicSection(
        menuOwner_, AnimationBlendEditorToolBarName, {.name = AnimationBlendStatusSection},
        {.toolBar = ToolBarDynamicFill::CreateLambda(
             [this](ui::ToolBarBuilder& bar, const MenuFillContext& context) noexcept {
                 return FillToolBar(bar, context);
             })});
    if (added) {
        added = AddAnimationPreviewMeshBar(menus, menuOwner_, MeshBar, *this, allocator_);
    }

    return added ? RegisterAnimationPreviewLod(menus, menuOwner_, LodSection, *this) : Move(added);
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
    if (args.preview.settings != nullptr) {
        // 붙이지 못하면 까닭이 로그에 남고, 고른 것은 이번 실행에만 남는다.
        (void)skeletons_->Attach(*args.preview.settings, platform::PhysicalFileSystem());
    }

    auto made = SharedPtr<AnimationBlendWindow>::TryMake(allocator_, allocator_);
    if (!made) {
        return Made::Failure(made.Error());
    }

    const SharedPtr<AnimationBlendWindow>& window = made.Value();
    Result<void> built = window->Build({.editor = &args,
                                        .extensions = extensions_,
                                        .platform = platform_,
                                        .commandSet = commandSet_,
                                        .viewports = viewports_,
                                        .skeletons = skeletons_,
                                        .relatedAssets = relatedAssets_});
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
         .commands = window->Commands(),
         .docks = window->Docks(),
         .toolBarEnd = SharedPtr<ui::Element>(window->RelatedAssets()),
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
        if (window && !window->IsReleased() && docks != nullptr &&
            static_cast<const ui::Element*>(window->Docks().Get()) == docks) {
            return window;
        }
    }

    return {};
}

AnimationPreviewWindow
AnimationBlendRegistration::FindPreviewWindow(const ui::Element* docks) const noexcept {
    const SharedPtr<AnimationBlendWindow> window = FindWindow(docks);
    if (!window || !window->Preview()) {
        return {};
    }

    return {.panel = window->Preview()->Panel(), .commands = window->Commands()};
}

SharedPtr<AnimationPreviewControl>
AnimationBlendRegistration::FindPreview(const ui::Element* viewport) const noexcept {
    for (const WeakPtr<AnimationBlendWindow>& weak : windows_) {
        const SharedPtr<AnimationBlendWindow> window = weak.Lock();
        const AnimationPreview* const shown = window && !window->IsReleased() && window->Preview()
                                                  ? window->Preview()->Preview()
                                                  : nullptr;
        if (shown != nullptr && viewport != nullptr &&
            static_cast<const ui::Element*>(shown->Viewport().Get()) == viewport) {
            return SharedPtr<AnimationPreviewControl>(window->Preview());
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
        const bool passed = window->SelfCheck(context);
        // 기록이 없는 셸에는 줄이 없다.
        return (relatedAssets_ == nullptr ||
                CheckAnimationRelatedAssets(window->RelatedAssets(), window->Preview()->Panel(),
                                            RelatedAssetKind::Animation,
                                            AnimationBlendEditorName)) &&
               passed;
    }

    Log::Error(LogEditorAnimation, "The blend editor self check got content it did not make");
    return false;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA

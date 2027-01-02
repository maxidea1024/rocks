#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationCompositionRegistration.h"

#include "../EditorAnimationLog.h"
#include "../Preview/AnimationPreview.h"
#include "../Preview/AnimationPreviewMeshBar.h"
#include "../Preview/AnimationPreviewPanel.h"
#include "../Preview/AnimationRelatedAssets.h"
#include "../Preview/AnimationSkeletonPreferences.h"
#include "../Timeline/AnimationTimelinePreferences.h"
#include "AnimationCompositionCommands.h"
#include "AnimationCompositionCreate.h"
#include "AnimationCompositionPlayCheck.h"
#include "AnimationCompositionWindow.h"
#include "Preview/AnimationCompositionPreview.h"

#include <Animation/Composition/AnimationComposition.generated.h>
#include <Animation/Composition/AnimationComposition.h>
#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorAnimation/AnimationCompositionEditorIds.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Shell/AssetCategory.h>
#include <EditorFramework/Shell/AssetContextMenuContext.h>
#include <EditorFramework/Shell/AssetEditorMenuContext.h>
#include <EditorFramework/Shell/AssetEditorSampleArgs.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <Platform/File.h>
#include <SkeletonView/RelatedAssetBar.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiCore/ThemeColors.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Menus/MenuBuilder.h>

namespace rocks::editor {

namespace animation_composition_registration {

constexpr TextLiteral EditorText =
    Loc("AnimationCompositionEditor.Name", "Animation Composition Editor");
constexpr TextLiteral KindText = Loc("AssetKind.AnimationComposition", "Animation Composition");
constexpr TextLiteral ClipMenuHeading =
    Loc("AnimationCompositionEditor.ClipMenu.Heading", "Composition");
constexpr TextLiteral ClipMenuText =
    Loc("AnimationCompositionEditor.ClipMenu.Create", "Create Animation Composition");
constexpr TextLiteral ClipMenuToolTip =
    Loc("AnimationCompositionEditor.ClipMenu.CreateToolTip",
        "Creates an animation composition that plays each selected animation.");
constexpr TextLiteral ChildMenuText =
    Loc("AnimationCompositionEditor.ChildMenu.Create", "Create Child Composition");
constexpr TextLiteral ChildMenuToolTip =
    Loc("AnimationCompositionEditor.ChildMenu.CreateToolTip",
        "Creates a composition that uses the layout of each selected composition. Its animations "
        "can be replaced.");
constexpr StringView ChildMenuName = "AssetBrowser.AssetContextMenu.AnimationComposition";
constexpr StringView ChildMenuSection = "ChildAnimationComposition";
constexpr StringView MenuOwnerName = "EditorAnimation.AnimationCompositionEditor";
constexpr StringView ClipMenuName = "AssetBrowser.AssetContextMenu.AnimationClip";
constexpr StringView ClipMenuSection = "AnimationComposition";
constexpr ui::VectorImageKey KindIcon =
    ui::VectorImageKey::FromPath("AssetBrowser/AnimationComposition");
// 기본 배치를 바꾸면 올린다.
constexpr uint32 LayoutVersion = 4;
// viewport 툴바에 더하는 LOD 묶음의 이름이다. 다른 편집기의 것과 달라야 한다.
constexpr StringView LodSection = "AnimationCompositionLod";
constexpr AnimationPreviewMeshBarDesc MeshBar{
    .toolBar = AnimationCompositionEditorToolBarName,
    .section = AnimationCompositionPreviewMeshSection,
    .insert = {.position = MenuInsertPosition::Before, .target = AnimationCompositionStatusSection},
    .applyCommand = AnimationCompositionApplyPreviewMeshCommand};

// 메뉴는 고른 에셋을 다음 메뉴까지만 빌려 준다. 명령이 떠서 쥔다.
struct CreateRequest {
    CreateRequest(const SkeletonAssetCreateServices& shell, ShellAssetBrowsing* shown) noexcept
        : services(shell), browsing(shown), sources(shell.allocator) {
    }

    SkeletonAssetCreateServices services;
    ShellAssetBrowsing* browsing = nullptr;
    // 클립이나 부모다.
    Array<AssetId> sources;
};

Result<SharedPtr<CreateRequest>> MakeRequest(const SkeletonAssetCreateServices& services,
                                             const AssetContextMenuContext& selected) noexcept {
    auto request =
        SharedPtr<CreateRequest>::TryMake(services.allocator, services, selected.browsing);
    if (!request) {
        return request;
    }

    auto copied = request.Value()->sources.TryAppend(selected.assets);
    return copied ? Move(request) : Result<SharedPtr<CreateRequest>>::Failure(copied.Error());
}

Result<void> FillClipMenu(const SkeletonAssetCreateServices& services, ui::MenuBuilder& menu,
                          const MenuFillContext& context) noexcept {
    const auto* const selected = context.Find<AssetContextMenuContext>();
    if (selected == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto request = MakeRequest(services, *selected);
    if (!request) {
        return Result<void>::Failure(request.Error());
    }

    menu.AddEntry(Text(ClipMenuText),
                  {.execute = Delegate<void()>::CreateLambda([asked = request.Value()]() noexcept {
                       CreateAnimationCompositionsFromClips(asked->services, asked->sources.View(),
                                                            asked->browsing);
                   }),
                   .icon = KindIcon,
                   .toolTip = Text(ClipMenuToolTip)});
    return Result<void>::Success();
}

Result<void> FillChildMenu(const SkeletonAssetCreateServices& services, ui::MenuBuilder& menu,
                           const MenuFillContext& context) noexcept {
    const auto* const selected = context.Find<AssetContextMenuContext>();
    if (selected == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 자식은 부모가 될 수 없다.
    for (const AssetId asset : selected->assets) {
        if (IsIndexedChildComposition(services, asset)) {
            return Result<void>::Success();
        }
    }

    auto request = MakeRequest(services, *selected);
    if (!request) {
        return Result<void>::Failure(request.Error());
    }

    menu.AddEntry(Text(ChildMenuText),
                  {.execute = Delegate<void()>::CreateLambda([asked = request.Value()]() noexcept {
                       CreateChildAnimationCompositions(asked->services, asked->sources.View(),
                                                        asked->browsing);
                   }),
                   .icon = KindIcon,
                   .toolTip = Text(ChildMenuToolTip)});
    return Result<void>::Success();
}

} // namespace animation_composition_registration

AnimationCompositionRegistration::AnimationCompositionRegistration(Allocator& allocator) noexcept
    : allocator_(allocator), windows_(allocator) {
}

AnimationCompositionRegistration::~AnimationCompositionRegistration() noexcept {
    Release();
}

Result<void> AnimationCompositionRegistration::Register(const Shell& shell,
                                                        const ModuleLease& lease) noexcept {
    if (extensions_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    extensions_ = &shell.extensions;
    preferences_ = &shell.preferences;
    platform_ = shell.platform;
    viewports_ = shell.viewports;
    relatedAssets_ = shell.relatedAssets;
    skeletons_ = &shell.skeletons;
    auto ready = RegisterKinds(shell, lease);
    if (ready) {
        ready = RegisterCommands(shell.commands, lease);
    }

    if (ready) {
        ready = RegisterMenus(shell, lease);
    }

    if (ready) {
        ready = RegisterEditor(shell, lease);
    }

    if (!ready) {
        Log::Error(LogEditorAnimation, "The composition editor could not be registered ({Error})",
                   ErrorCodeName(ready.Error()));
        Release();
    }

    return ready;
}

void AnimationCompositionRegistration::Release() noexcept {
    // 답을 기다리는 만들기를 먼저 끝낸다.
    pending_.Reset();
    editor_.Reset();
    menuOwner_.Reset();
    commandsToken_.Reset();
    if (commandSet_) {
        // 부모 셋은 셸의 것이다.
        (void)commandSet_->SetParent(nullptr);
    }

    creation_.Reset();
    kind_.Reset();
    windows_.Clear();
    skeletons_ = nullptr;
    relatedAssets_ = nullptr;
    viewports_ = nullptr;
    preferences_ = nullptr;
    extensions_ = nullptr;
}

Result<void> AnimationCompositionRegistration::RegisterKinds(const Shell& shell,
                                                             const ModuleLease& lease) noexcept {
    using namespace animation_composition_registration;
    const TypeId type = ObjectTypeIdOf<AnimationComposition>();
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
    auto creation =
        shell.kinds.RegisterCreation({.type = type,
                                      .displayName = Text(KindText),
                                      .defaultName = NewAnimationCompositionName,
                                      .icon = KindIcon,
                                      .categories = AssetCategoryBit(AssetCategory::Animation),
                                      .begin = AssetCreationStarter::CreateLambda(
                                          [services](const AssetCreationStart& start) noexcept {
                                              BeginAnimationCompositionCreate(services, start);
                                          }),
                                      .lease = lease});
    if (!creation) {
        return Result<void>::Failure(creation.Error());
    }

    creation_ = Move(creation.Value());
    return Result<void>::Success();
}

Result<void> AnimationCompositionRegistration::RegisterCommands(EditorCommands& commands,
                                                                const ModuleLease& lease) noexcept {
    if (!commandSet_) {
        auto made = SharedPtr<ui::CommandSet>::TryMake(allocator_, allocator_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        if (auto defined = DefineAnimationCompositionCommands(*made.Value(), allocator_);
            !defined) {
            return defined;
        }

        commandSet_ = Move(made.Value());
    }

    // 부모는 단축키가 겹치는지 보는 범위다.
    const ui::CommandSet* const parent = commands.FindSet(GenericCommandSetName);
    if (parent == nullptr) {
        Log::Warning(LogEditorAnimation,
                     "The composition editor commands have no generic command set to check "
                     "shortcut clashes against");
    }

    if (auto parented = commandSet_->SetParent(parent); !parented) {
        return parented;
    }

    auto token =
        commands.RegisterSet(AnimationCompositionEditorCommandSetName, *commandSet_, lease);
    if (!token) {
        return Result<void>::Failure(token.Error());
    }

    commandsToken_ = Move(token.Value());
    return Result<void>::Success();
}

Result<void> AnimationCompositionRegistration::RegisterMenus(const Shell& shell,
                                                             const ModuleLease& lease) noexcept {
    using namespace animation_composition_registration;
    auto owner = shell.menus.CreateOwner(MenuOwnerName, lease);
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    // 툴바 자체는 host가 창을 열 때 등록한다.
    menuOwner_ = Move(owner.Value());
    auto added = shell.menus.AddDynamicSection(
        menuOwner_, AnimationCompositionEditorToolBarName,
        {.name = AnimationCompositionStatusSection},
        {.toolBar = ToolBarDynamicFill::CreateLambda(
             [this](ui::ToolBarBuilder& bar, const MenuFillContext& context) noexcept {
                 return FillToolBar(bar, context);
             })});
    if (added) {
        added = AddAnimationPreviewMeshBar(shell.menus, menuOwner_, MeshBar, *this, allocator_);
    }

    if (added) {
        added = RegisterAnimationPreviewLod(shell.menus, menuOwner_, LodSection, *this);
    }

    if (!added) {
        return added;
    }

    const SkeletonAssetCreateServices services{.allocator = allocator_,
                                               .extensions = shell.extensions,
                                               .notifications = shell.notifications,
                                               .pending = pending_};
    added = shell.menus.AddDynamicSection(
        menuOwner_, ChildMenuName,
        {.name = ChildMenuSection,
         .heading = Text(ClipMenuHeading),
         .insert = {.position = MenuInsertPosition::Last}},
        {.menu = MenuDynamicFill::CreateLambda(
             [services](ui::MenuBuilder& menu, const MenuFillContext& context) noexcept {
                 return FillChildMenu(services, menu, context);
             })});
    if (!added) {
        return added;
    }

    return shell.menus.AddDynamicSection(
        menuOwner_, ClipMenuName,
        {.name = ClipMenuSection,
         .heading = Text(ClipMenuHeading),
         .insert = {.position = MenuInsertPosition::Last}},
        {.menu = MenuDynamicFill::CreateLambda(
             [services](ui::MenuBuilder& menu, const MenuFillContext& context) noexcept {
                 return FillClipMenu(services, menu, context);
             })});
}

Result<void> AnimationCompositionRegistration::RegisterEditor(const Shell& shell,
                                                              const ModuleLease& lease) noexcept {
    using namespace animation_composition_registration;
    const SkeletonAssetCreateServices services{.allocator = allocator_,
                                               .extensions = shell.extensions,
                                               .notifications = shell.notifications};
    auto editor = extensions_->RegisterAssetEditor(
        ObjectTypeIdOf<AnimationComposition>(),
        {.name = AnimationCompositionEditorName,
         .displayName = Text(EditorText),
         .make = AssetEditorFactory::CreateLambda(
             [this](const AssetEditorArgs& args) noexcept { return Make(args); }),
         .layoutVersion = LayoutVersion,
         .selfCheck = AssetEditorSelfCheck::CreateLambda(
             [this](ui::Element& content, const PanelSelfCheckContext& context) noexcept {
                 return SelfCheck(content, context);
             }),
         .makeSample = AssetEditorSampleMaker::CreateLambda(
             [services](const AssetEditorSampleArgs& args) noexcept {
                 return MakeAnimationCompositionSample(services, args);
             }),
         .lease = lease});
    if (!editor) {
        return Result<void>::Failure(editor.Error());
    }

    editor_ = Move(editor.Value());
    return Result<void>::Success();
}

Result<AssetEditorContent>
AnimationCompositionRegistration::Make(const AssetEditorArgs& args) noexcept {
    using Made = Result<AssetEditorContent>;
    if (args.preview.settings != nullptr) {
        // 붙이지 못하면 까닭이 로그에 남고, 고른 것은 이번 실행에만 남는다.
        (void)preferences_->Attach(*args.preview.settings, platform::PhysicalFileSystem());
        (void)skeletons_->Attach(*args.preview.settings, platform::PhysicalFileSystem());
    }

    auto made = SharedPtr<AnimationCompositionWindow>::TryMake(allocator_, allocator_);
    if (!made) {
        return Made::Failure(made.Error());
    }

    const SharedPtr<AnimationCompositionWindow>& window = made.Value();
    auto built = window->Build({.editor = &args,
                                .extensions = extensions_,
                                .platform = platform_,
                                .preferences = preferences_,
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
         .commands = window->WindowCommands(),
         .docks = window->Docks(),
         .toolBarEnd = SharedPtr<ui::Element>(window->RelatedAssets()),
         .release = Move(release),
         .confirmSave = Delegate<Result<void>(AssetEditorCloseReply&&)>::CreateLambda(
             [window](AssetEditorCloseReply&& reply) noexcept {
                 return window->AskBeforeSave(Move(reply));
             })});
}

Result<void> AnimationCompositionRegistration::KeepWindow(
    const SharedPtr<AnimationCompositionWindow>& window) noexcept {
    // 놓인 창을 치운다.
    for (usize index = windows_.Size(); index > 0; --index) {
        if (!windows_[index - 1].Lock()) {
            (void)windows_.TryRemoveAt(index - 1);
        }
    }

    return windows_.TryPushBack(WeakPtr<AnimationCompositionWindow>(window));
}

SharedPtr<AnimationCompositionWindow>
AnimationCompositionRegistration::FindWindow(const ui::Element* docks) const noexcept {
    for (const WeakPtr<AnimationCompositionWindow>& weak : windows_) {
        SharedPtr<AnimationCompositionWindow> window = weak.Lock();
        if (window && !window->IsReleased() && docks != nullptr &&
            static_cast<const ui::Element*>(window->Docks().Get()) == docks) {
            return window;
        }
    }

    return {};
}

AnimationPreviewWindow
AnimationCompositionRegistration::FindPreviewWindow(const ui::Element* docks) const noexcept {
    const SharedPtr<AnimationCompositionWindow> window = FindWindow(docks);
    if (!window || !window->Preview()) {
        return {};
    }

    return {.panel = window->Preview()->Panel(), .commands = window->WindowCommands()};
}

SharedPtr<AnimationPreviewControl>
AnimationCompositionRegistration::FindPreview(const ui::Element* viewport) const noexcept {
    for (const WeakPtr<AnimationCompositionWindow>& weak : windows_) {
        const SharedPtr<AnimationCompositionWindow> window = weak.Lock();
        const AnimationPreview* const shown =
            window && window->Preview() ? window->Preview()->Preview() : nullptr;
        if (shown != nullptr && viewport != nullptr &&
            static_cast<const ui::Element*>(shown->Viewport().Get()) == viewport) {
            return SharedPtr<AnimationPreviewControl>(window->Preview());
        }
    }

    return {};
}

Result<void>
AnimationCompositionRegistration::FillToolBar(ui::ToolBarBuilder& bar,
                                              const MenuFillContext& context) noexcept {
    const auto* const editor = context.Find<AssetEditorMenuContext>();
    const SharedPtr<AnimationCompositionWindow> window =
        editor != nullptr ? FindWindow(editor->docks) : SharedPtr<AnimationCompositionWindow>{};
    // 메뉴 편집기의 미리 보기에는 창이 없다.
    return window ? window->FillToolBar(bar) : Result<void>::Success();
}

bool AnimationCompositionRegistration::SelfCheck(ui::Element& content,
                                                 const PanelSelfCheckContext& context) noexcept {
    if (const SharedPtr<AnimationCompositionWindow> window = FindWindow(&content)) {
        const bool passed = window->SelfCheck(context);
        // 기록이 없는 셸에는 줄이 없다.
        return (relatedAssets_ == nullptr ||
                CheckAnimationRelatedAssets(window->RelatedAssets(), window->Preview()->Panel(),
                                            RelatedAssetKind::Animation,
                                            AnimationCompositionEditorName)) &&
               passed;
    }

    Log::Error(LogEditorAnimation, "The composition editor self check got content it did not make");
    return false;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA

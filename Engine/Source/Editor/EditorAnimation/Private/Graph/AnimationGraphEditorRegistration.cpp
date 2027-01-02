#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphEditorRegistration.h"

#include "../EditorAnimationLog.h"
#include "../Preview/AnimationPreviewMeshBar.h"
#include "../Preview/AnimationPreviewPanel.h"
#include "../Preview/AnimationRelatedAssets.h"
#include "../Preview/AnimationSkeletonPreferences.h"
#include "AnimationGraphApplying.h"
#include "AnimationGraphCommands.h"
#include "AnimationGraphCreate.h"
#include "AnimationGraphPreferences.h"
#include "AnimationGraphSaving.h"
#include "AnimationGraphSelfCheck.h"
#include "AnimationGraphWindow.h"
#include "Live/AnimationGraphDebugTargetBar.h"
#include "Preview/AnimationGraphPreview.h"

#include <AnimationGraph/AnimationGraph.generated.h>
#include <AnimationGraph/AnimationGraph.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorAnimation/AnimationGraphEditorIds.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Shell/AssetCategory.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/AssetPreSaveExtension.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorFramework/Shell/ShellFrameExtension.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <GraphView/GraphEditorCommandIds.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <Platform/File.h>
#include <SkeletonView/RelatedAssetBar.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiCore/ThemeColors.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Application/Commands.h>

namespace rocks::editor {

namespace animation_graph_editor_registration {

constexpr TextLiteral EditorText = Loc("AnimationGraphEditor.Name", "Animation Graph Editor");
constexpr TextLiteral KindText = Loc("AssetKind.AnimationGraph", "Animation Graph");
constexpr StringView OwnerName = "EditorAnimation.AnimationGraphEditor";
constexpr ui::VectorImageKey KindIcon = ui::VectorImageKey::FromPath("AssetBrowser/AnimationGraph");
// 기본 배치를 바꾸면 올린다.
constexpr uint32 LayoutVersion = 7;
// viewport 툴바에 더하는 LOD 묶음의 이름이다. 다른 편집기의 것과 달라야 한다.
constexpr StringView LodSection = "AnimationGraphLod";
constexpr AnimationPreviewMeshBarDesc MeshBar{.toolBar = AnimationGraphEditorToolBarName,
                                              .section = AnimationGraphEditorPreviewMeshSection,
                                              .applyCommand =
                                                  AnimationGraphEditorApplyPreviewMeshCommand};

} // namespace animation_graph_editor_registration

AnimationGraphEditorRegistration::AnimationGraphEditorRegistration(Allocator& allocator) noexcept
    : allocator_(allocator), nodes_(allocator), signatures_(allocator), windows_(allocator) {
}

AnimationGraphEditorRegistration::~AnimationGraphEditorRegistration() noexcept {
    Release();
}

Result<void> AnimationGraphEditorRegistration::Register(const Shell& shell,
                                                        const ModuleLease& lease) noexcept {
    if (extensions_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    extensions_ = &shell.extensions;
    kinds_ = &shell.kinds;
    commands_ = &shell.commands;
    preferences_ = &shell.preferences;
    viewports_ = shell.viewports;
    relatedAssets_ = shell.relatedAssets;
    skeletons_ = &shell.skeletons;
    Result<void> ready = RegisterKind(shell, lease);
    if (ready) {
        ready = RegisterCommands(shell, lease);
    }

    if (ready) {
        ready = RegisterToolBar(shell.menus, lease);
    }

    if (ready) {
        ready = RegisterEditor(shell, lease);
    }

    if (ready) {
        ready = RegisterPreSave(lease);
    }

    if (ready) {
        ready = RegisterFrame(lease);
    }

    if (!ready) {
        Log::Error(LogEditorAnimation,
                   "The animation graph editor could not be registered ({Error})",
                   ErrorCodeName(ready.Error()));
        Release();
    }

    return ready;
}

void AnimationGraphEditorRegistration::Release() noexcept {
    // 답을 기다리는 만들기를 먼저 끝낸다.
    pending_.Reset();
    frame_.Reset();
    // 편집기를 놓으면 host가 열린 창의 내용을 놓는다. 내용이 노드 등록부를 쓰므로 먼저다.
    editor_.Reset();
    preSave_.Reset();
    menuOwner_.Reset();
    commandsToken_.Reset();
    creation_.Reset();
    kind_.Reset();
    if (commandSet_) {
        // 부모 셋은 GraphView 모듈의 것이다.
        (void)commandSet_->SetParent(nullptr);
    }

    windows_.Clear();
    signatures_.Clear();
    nodes_.Release(extensions_ != nullptr ? extensions_->Graphs() : nullptr);
    extensions_ = nullptr;
    kinds_ = nullptr;
    commands_ = nullptr;
    preferences_ = nullptr;
    skeletons_ = nullptr;
    relatedAssets_ = nullptr;
    viewports_ = nullptr;
}

Result<void> AnimationGraphEditorRegistration::RegisterKind(const Shell& shell,
                                                            const ModuleLease& lease) noexcept {
    using namespace animation_graph_editor_registration;
    const TypeId type = ObjectTypeIdOf<AnimationGraph>();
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
    auto creation = shell.kinds.RegisterCreation(
        {.type = type,
         .displayName = Text(KindText),
         .defaultName = NewAnimationGraphName,
         .icon = KindIcon,
         .categories =
             AssetCategoryBit(AssetCategory::Basic) | AssetCategoryBit(AssetCategory::Animation),
         .begin = AssetCreationStarter::CreateLambda(
             [this, services](const AssetCreationStart& start) noexcept {
                 BeginSkeletonAssetCreate(services, start,
                                          AnimationGraphAssetKind(services.extensions, nodes_));
             }),
         .lease = lease});
    if (!creation) {
        return Result<void>::Failure(creation.Error());
    }

    creation_ = Move(creation.Value());
    return Result<void>::Success();
}

Result<void> AnimationGraphEditorRegistration::RegisterCommands(const Shell& shell,
                                                                const ModuleLease& lease) noexcept {
    if (!commandSet_) {
        auto made = SharedPtr<ui::CommandSet>::TryMake(allocator_, allocator_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        if (auto defined = DefineAnimationGraphCommands(*made.Value(), allocator_); !defined) {
            return defined;
        }

        commandSet_ = Move(made.Value());
    }

    // 부모는 단축키가 겹치는지 보는 범위다. 없으면 창도 열리지 않는다(Build의 NotReady).
    const ui::CommandSet* parent = shell.commands.FindSet(GraphEditorCommandSetName);
    if (parent == nullptr) {
        Log::Warning(LogEditorAnimation,
                     "The animation graph editor commands have no graph editor command set to "
                     "check shortcut clashes against");
    }

    if (auto parented = commandSet_->SetParent(parent); !parented) {
        return parented;
    }

    auto token =
        shell.commands.RegisterSet(AnimationGraphEditorCommandSetName, *commandSet_, lease);
    if (!token) {
        return Result<void>::Failure(token.Error());
    }

    commandsToken_ = Move(token.Value());
    return Result<void>::Success();
}

Result<void> AnimationGraphEditorRegistration::RegisterToolBar(MenuRegistry& menus,
                                                               const ModuleLease& lease) noexcept {
    auto owner = menus.CreateOwner(animation_graph_editor_registration::OwnerName, lease);
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    menuOwner_ = Move(owner.Value());
    Result<void> added = AddAnimationGraphToolBar(menus, menuOwner_);
    if (added) {
        added = AddAnimationPreviewMeshBar(
            menus, menuOwner_, animation_graph_editor_registration::MeshBar, *this, GetAllocator());
    }

    if (added) {
        added = AddAnimationGraphDebugTargetBar(menus, menuOwner_, *this);
    }

    return added ? RegisterAnimationPreviewLod(
                       menus, menuOwner_, animation_graph_editor_registration::LodSection, *this)
                 : Move(added);
}

Result<void> AnimationGraphEditorRegistration::RegisterEditor(const Shell& shell,
                                                              const ModuleLease& lease) noexcept {
    using namespace animation_graph_editor_registration;
    const SkeletonAssetCreateServices services{.allocator = allocator_,
                                               .extensions = shell.extensions,
                                               .notifications = shell.notifications};
    auto editor = extensions_->RegisterAssetEditor(
        ObjectTypeIdOf<AnimationGraph>(),
        {.name = AnimationGraphEditorName,
         .displayName = Text(EditorText),
         .make = AssetEditorFactory::CreateLambda(
             [this](const AssetEditorArgs& args) noexcept { return Make(args); }),
         .layoutVersion = LayoutVersion,
         .selfCheck = AssetEditorSelfCheck::CreateLambda(
             [this](ui::Element& content, const PanelSelfCheckContext& context) noexcept {
                 return SelfCheck(content, context);
             }),
         .makeSample = AssetEditorSampleMaker::CreateLambda(
             [this, services](const AssetEditorSampleArgs& args) noexcept {
                 return MakeAnimationGraphSample(services, nodes_, args);
             }),
         .lease = lease});
    if (!editor) {
        return Result<void>::Failure(editor.Error());
    }

    editor_ = Move(editor.Value());
    return Result<void>::Success();
}

Result<void> AnimationGraphEditorRegistration::RegisterPreSave(const ModuleLease& lease) noexcept {
    auto hook = extensions_->RegisterAssetPreSave(
        {.type = ObjectTypeIdOf<AnimationGraph>(),
         .hook = AssetPreSaveHook::CreateLambda(
             [this](const AssetPreSaveArgs& args) noexcept { return Save(args); }),
         .lease = lease});
    if (!hook) {
        return Result<void>::Failure(hook.Error());
    }

    preSave_ = Move(hook.Value());
    return Result<void>::Success();
}

Result<void> AnimationGraphEditorRegistration::RegisterFrame(const ModuleLease& lease) noexcept {
    auto frame = extensions_->RegisterFrameExtension(
        {.owner = animation_graph_editor_registration::OwnerName,
         .update = Delegate<void()>::CreateLambda([this]() noexcept { Tick(); }),
         .needsFrames = Delegate<bool()>::CreateLambda([this]() noexcept { return NeedsFrames(); }),
         .lease = lease});
    if (!frame) {
        return Result<void>::Failure(frame.Error());
    }

    frame_ = Move(frame.Value());
    return Result<void>::Success();
}

Result<AssetEditorContent>
AnimationGraphEditorRegistration::Make(const AssetEditorArgs& args) noexcept {
    using Made = Result<AssetEditorContent>;
    if (args.details.assets == nullptr) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    if (auto ready =
            nodes_.Prepare(args.details.assets->Packages().Registry().Names(), args.graphs);
        !ready) {
        return Made::Failure(ready.Error());
    }

    if (args.preview.settings != nullptr) {
        // 붙이지 못하면 까닭이 로그에 남고, 고른 것은 이번 실행에만 남는다.
        (void)preferences_->Attach(*args.preview.settings, platform::PhysicalFileSystem());
        (void)skeletons_->Attach(*args.preview.settings, platform::PhysicalFileSystem());
    }

    auto made = SharedPtr<AnimationGraphWindow>::TryMake(allocator_, allocator_);
    if (!made) {
        return Made::Failure(made.Error());
    }

    // 실패하면 창이 부서지며 내용을 놓는다.
    const SharedPtr<AnimationGraphWindow>& window = made.Value();
    Result<void> built =
        window->Build({.editor = &args,
                       .extensions = extensions_,
                       .nodes = &nodes_,
                       .signatures = &signatures_,
                       .windows = this,
                       .kinds = kinds_,
                       .preferences = preferences_,
                       .commandSet = commandSet_,
                       .generic = commands_->FindSet(GenericCommandSetName),
                       .graphEditor = commands_->FindSet(GraphEditorCommandSetName),
                       .viewports = viewports_,
                       .skeletons = skeletons_,
                       .relatedAssets = relatedAssets_});
    if (built) {
        built = KeepWindow(window);
    }

    if (!built) {
        return Made::Failure(built.Error());
    }

    AssetEditorContent content{
        .element = SharedPtr<ui::Element>(window->Docks()),
        .commands = window->Commands(),
        .elementCommands = window->ElementCommands(),
        .docks = window->Docks(),
        .toolBarEnd = SharedPtr<ui::Element>(window->RelatedAssets()),
        .release = Delegate<void()>::CreateLambda([window]() noexcept { window->Release(); }),
        .confirmSave = Delegate<Result<void>(AssetEditorCloseReply&&)>::CreateLambda(
            [window](AssetEditorCloseReply&& reply) noexcept {
                return window->AskBeforeSave(Move(reply));
            })};
    ConnectAnimationGraphApplying(window->Applying(), content);
    return Made::Success(Move(content));
}

bool AnimationGraphEditorRegistration::SelfCheck(ui::Element& content,
                                                 const PanelSelfCheckContext& context) noexcept {
    if (const SharedPtr<AnimationGraphWindow> window = FindWindow(&content)) {
        const bool passed = window->SelfCheck(context);
        // 기록이 없는 셸에는 줄이 없다.
        return (relatedAssets_ == nullptr ||
                CheckAnimationRelatedAssets(window->RelatedAssets(), window->Preview()->Panel(),
                                            RelatedAssetKind::AnimationGraph,
                                            AnimationGraphEditorName)) &&
               passed;
    }

    Log::Error(LogEditorAnimation,
               "The animation graph editor self check got content it did not make");
    return false;
}

Result<void> AnimationGraphEditorRegistration::KeepWindow(
    const SharedPtr<AnimationGraphWindow>& window) noexcept {
    for (usize index = windows_.Size(); index > 0; --index) {
        if (!windows_[index - 1].Lock()) {
            (void)windows_.TryRemoveAt(index - 1);
        }
    }

    return windows_.TryPushBack(WeakPtr<AnimationGraphWindow>(window));
}

void AnimationGraphEditorRegistration::Tick() noexcept {
    for (usize index = 0; index < windows_.Size(); ++index) {
        if (const SharedPtr<AnimationGraphWindow> window = windows_[index].Lock()) {
            window->Update();
        }
    }
}

bool AnimationGraphEditorRegistration::NeedsFrames() const noexcept {
    for (const WeakPtr<AnimationGraphWindow>& weak : windows_) {
        const SharedPtr<AnimationGraphWindow> window = weak.Lock();
        if (window && window->NeedsUpdate()) {
            return true;
        }
    }

    return false;
}

SharedPtr<AnimationGraphWindow>
AnimationGraphEditorRegistration::FindWindow(const ui::Element* docks) const noexcept {
    for (const WeakPtr<AnimationGraphWindow>& weak : windows_) {
        SharedPtr<AnimationGraphWindow> window = weak.Lock();
        if (window && !window->IsReleased() && docks != nullptr &&
            static_cast<const ui::Element*>(window->Docks().Get()) == docks) {
            return window;
        }
    }

    return {};
}

void AnimationGraphEditorRegistration::VisitWindows(
    const Delegate<void(const SharedPtr<AnimationGraphWindow>&)>& visitor) const noexcept {
    for (const WeakPtr<AnimationGraphWindow>& weak : windows_) {
        const SharedPtr<AnimationGraphWindow> window = weak.Lock();
        if (window && !window->IsReleased()) {
            visitor.Execute(window);
        }
    }
}

AnimationPreviewWindow
AnimationGraphEditorRegistration::FindPreviewWindow(const ui::Element* docks) const noexcept {
    const SharedPtr<AnimationGraphWindow> window = FindWindow(docks);
    if (!window || !window->Preview()) {
        return {};
    }

    return {.panel = window->Preview()->Panel(), .commands = window->Commands()};
}

SharedPtr<AnimationPreviewControl>
AnimationGraphEditorRegistration::FindPreview(const ui::Element* viewport) const noexcept {
    for (const WeakPtr<AnimationGraphWindow>& weak : windows_) {
        const SharedPtr<AnimationGraphWindow> window = weak.Lock();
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

Result<void> AnimationGraphEditorRegistration::Save(const AssetPreSaveArgs& args) noexcept {
    auto ready = nodes_.Prepare(args.packages.Registry().Names(), extensions_->Graphs());
    return ready
               ? SaveAnimationGraph(args, nodes_.Documents(), signatures_.View(nodes_.Documents()))
               : Move(ready);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA

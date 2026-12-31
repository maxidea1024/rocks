#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphWindow.h"

#include "../AssetName.h"
#include "../Preview/AnimationPreview.h"
#include "../Preview/AnimationPreviewSceneTab.h"
#include "../Preview/AnimationSkeletonTreeTab.h"
#include "AnimationGraphApplying.h"
#include "Curves/AnimationGraphCurvesPanel.h"
#include "Live/AnimationGraphLiveCanvas.h"
#include "Live/AnimationGraphLiveControl.h"
#include "Preview/AnimationGraphOuterBox.h"
#include "Preview/AnimationGraphPreview.h"
#include "Preview/AnimationGraphPreviewParameters.h"
#include "Watch/AnimationGraphPoseWatching.h"
#include "Watch/AnimationGraphPoseWatchPanel.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Delegate.h>
#include <Core/Move.h>
#include <EditorAnimation/AnimationGraphEditorIds.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <EditorFramework/Shell/AssetEditorWindow.h>
#include <EditorViewport/EditorPreviewScene.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/PreviewSceneTab.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphSessionModel.h>
#include <Inspector/InspectorValueEditors.h>
#include <Object/ObjectRegistry.h>
#include <PlatformWindow/Clipboard.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <World/World.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkeletalMeshGraphRole.h>

// 그래프 창의 미리 보기 연결이다(Docs/Design/AnimationGraph 23.6, 23.9, 27.5절): Viewport 탭의
// 내용과 Preview Scene Settings 탭. 자세 지켜보기(28장)도 여기서 잇는다.
namespace rocks::editor {

namespace animation_graph_window_preview {

// 격자와 줄의 칸이 쓰는 것이다. 에셋 칸은 Details의 것과 같은 후보와 메뉴를 보인다.
InspectorRowUi RowUiOf(const AssetDetailsArgs& details) noexcept {
    return {.shaper = details.shaper,
            .platform = {.readClipboardText = &platform::ReadClipboardText,
                         .writeClipboardText = &platform::WriteClipboardText},
            .fontSize = InspectorValueFontSize,
            .assets = {.assets = details.assets,
                       .browsing = details.browsing,
                       .kinds = details.kinds,
                       .thumbnails = details.thumbnails}};
}

} // namespace animation_graph_window_preview

Result<void> AnimationGraphWindow::BuildPreview(const AnimationGraphWindowArgs& args) noexcept {
    auto made = SharedPtr<AnimationGraphPreview>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    preview_ = Move(made.Value());
    Result<void> built = preview_->Build(
        {.editor = args.editor,
         .viewports = args.viewports,
         .skeletons = args.skeletons,
         .nodes = documents_,
         .model = model_,
         .asset = asset_,
         .object = object_,
         .notify =
             Delegate<void(Text&&, Text&&)>::CreateRaw(this, &AnimationGraphWindow::NotifyProblem),
         .visitFollowed = Delegate<Result<void>(const AnimationGraphFollowedVisitor&)>::CreateRaw(
             this, &AnimationGraphWindow::VisitFollowed)});
    if (!built) {
        return built;
    }

    // 장면을 만들 수 없는 곳이면 없다.
    if (preview_->Preview() != nullptr) {
        preview_->Preview()->SetAfterDrive(
            AnimationPreview::AfterDrive::CreateRaw(this, &AnimationGraphWindow::TakeLive));
    }

    auto parameters = SharedPtr<AnimationGraphPreviewParameters>::TryMake(allocator_, allocator_);
    if (!parameters) {
        return Result<void>::Failure(parameters.Error());
    }

    previewParameters_ = Move(parameters.Value());
    if (auto ready = previewParameters_->Initialize(
            {.preview = preview_,
             .names = assets_->Packages().Registry().Names(),
             .ui = animation_graph_window_preview::RowUiOf(args.editor->details)});
        !ready) {
        return ready;
    }

    return BuildCurves(args);
}

Result<void> AnimationGraphWindow::BuildCurves(const AnimationGraphWindowArgs& args) noexcept {
    auto made = SharedPtr<AnimationGraphCurvesPanel>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    curves_ = Move(made.Value());
    return curves_->Initialize(
        {.preview = preview_,
         .watching = watching_,
         .assets = assets_,
         .object = object_,
         .shaper = shaper_,
         .platform = animation_graph_window_preview::RowUiOf(args.editor->details).platform});
}

void AnimationGraphWindow::UpdateCurves() noexcept {
    // 떼어 낸 창에 있어도 열린 것이다. 다른 탭에 가려도 덮은 값은 남는다.
    const bool isOpen = docks_->IsOpenInGroup(AnimationGraphEditorCurvesTab);
    if (areCurvesOpen_ && !isOpen) {
        preview_->ReleaseCurves();
        curves_->ShowOutput();
    }

    areCurvesOpen_ = isOpen;
    curves_->DropLostPose();
    if (docks_->IsActiveInGroup(AnimationGraphEditorCurvesTab)) {
        curves_->Update();
    }
}

bool AnimationGraphWindow::NeedsCurves() const noexcept {
    return areCurvesOpen_ != docks_->IsOpenInGroup(AnimationGraphEditorCurvesTab) ||
           (docks_->IsActiveInGroup(AnimationGraphEditorCurvesTab) && curves_->NeedsUpdate());
}

Result<void> AnimationGraphWindow::BuildPoseWatch(const AnimationGraphWindowArgs& args) noexcept {
    Result<void> started = watching_->Start({.model = SharedPtr<GraphViewModel>(model_),
                                             .catalog = &documents_->Catalog(),
                                             .names = assets_->Packages().Registry().Names(),
                                             .active = tabs_.Active(),
                                             .live = &live_,
                                             .control = liveControl_.Get(),
                                             .preferences = args.preferences});
    if (!started) {
        return started;
    }

    auto made = SharedPtr<AnimationGraphPoseWatchPanel>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    poseWatch_ = Move(made.Value());
    return poseWatch_->Initialize(
        {.watching = watching_,
         .shaper = shaper_,
         .platform = animation_graph_window_preview::RowUiOf(args.editor->details).platform,
         .generic = generic_,
         .bindings = bindings_,
         .reveal = Delegate<void(Guid, Guid)>::CreateRaw(this, &AnimationGraphWindow::RevealNode)});
}

void AnimationGraphWindow::RevealNode(Guid graph, Guid node) noexcept {
    // 보일 탭이 없는 까닭은 Reveal이, 노드가 없는 까닭은 ShowNodes가 로그에 남긴다.
    if (const SharedPtr<GraphCanvas> canvas = tabs_.Reveal(graph)) {
        (void)canvas->ShowNodes(graph, Span<const Guid>(&node, 1));
    }
}

void AnimationGraphWindow::UpdatePoseWatch() noexcept {
    const bool isShown = docks_->IsActiveInGroup(AnimationGraphEditorPoseWatchTab);
    if (isShown && !isPoseWatchShown_) {
        // 탭이 가려져 있던 동안 켠 것은 고르지 않는다.
        poseWatch_->MarkSeen();
    }

    isPoseWatchShown_ = isShown;
    if (isShown) {
        poseWatch_->Update();
    }
}

bool AnimationGraphWindow::NeedsPoseWatch() const noexcept {
    const bool isShown = docks_->IsActiveInGroup(AnimationGraphEditorPoseWatchTab);
    return watching_->NeedsUpdate() || isPoseWatchShown_ != isShown ||
           (isShown && poseWatch_->NeedsUpdate());
}

Result<void> AnimationGraphWindow::BuildSkeletonTree(const AnimationGraphWindowArgs& args,
                                                     ui::DockManager& area) noexcept {
    auto tree = AddAnimationSkeletonTreeTab(allocator_, area, AnimationGraphEditorSkeletonTreeTab,
                                            *args.editor, preview_->Panel());
    if (!tree) {
        return Result<void>::Failure(tree.Error());
    }

    skeletonTree_ = Move(tree.Value());
    return Result<void>::Success();
}

Result<void> AnimationGraphWindow::BuildPreviewScene(const AnimationGraphWindowArgs& args,
                                                     ui::DockManager& area) noexcept {
    auto box = SharedPtr<AnimationGraphOuterBox>::TryMake(allocator_, allocator_);
    if (!box) {
        return Result<void>::Failure(box.Error());
    }

    if (auto built = box.Value()->Initialize(
            {.preview = preview_,
             .ui = animation_graph_window_preview::RowUiOf(args.editor->details)});
        !built) {
        return built;
    }

    auto scene = AddAnimationPreviewSceneTab(
        allocator_, area, AnimationGraphEditorPreviewSceneTab, *args.editor, args.viewports,
        preview_->Panel(),
        Delegate<Result<SharedPtr<ui::Element>>(const SharedPtr<ui::Element>&)>::CreateLambda(
            [&allocator = allocator_, lead = box.Value()](
                const SharedPtr<ui::Element>& settings) noexcept -> Result<SharedPtr<ui::Element>> {
                auto stack = SharedPtr<ui::VerticalStack>::TryMake(allocator, allocator);
                if (!stack) {
                    return Result<SharedPtr<ui::Element>>::Failure(stack.Error());
                }

                Result<void> placed =
                    stack.Value()->TryAddSlot(SharedPtr<ui::Element>(lead), ui::Auto);
                placed =
                    placed ? stack.Value()->TryAddSlot(settings, ui::Fill(1.0f)) : Move(placed);
                return placed ? Result<SharedPtr<ui::Element>>::Success(Move(stack.Value()))
                              : Result<SharedPtr<ui::Element>>::Failure(placed.Error());
            }));
    if (!scene) {
        return Result<void>::Failure(scene.Error());
    }

    previewScene_ = Move(scene.Value());
    if (!previewScene_) {
        return Result<void>::Success();
    }

    outerBox_ = Move(box.Value());

    // Details 뒤에 둔다.
    Result<void> docked = area.Dock(AnimationGraphEditorPreviewSceneTab,
                                    AnimationGraphEditorDetailsTab, ui::DockSide::Center);
    return docked ? area.ActivateTab(AnimationGraphEditorDetailsTab) : Move(docked);
}

void AnimationGraphWindow::ConnectPreviewScene() noexcept {
    if (previewScene_) {
        ConnectPreviewSceneTab(*preview_->Preview()->Viewport(), docks_,
                               AnimationGraphEditorPreviewSceneTab);
    }
}

void AnimationGraphWindow::ReleasePreview() noexcept {
    poseDrawing_.Stop();
    // 고치던 칸이 미리 보기에 값을 쓸 수 있어 먼저 놓는다.
    if (previewParameters_) {
        previewParameters_->Release();
    }

    if (curves_) {
        curves_->Release();
    }

    if (outerBox_) {
        outerBox_->Release();
    }

    if (skeletonTree_) {
        skeletonTree_->Release();
    }

    if (previewScene_) {
        previewScene_->Release();
    }

    if (preview_) {
        if (preview_->Preview() != nullptr) {
            preview_->Preview()->SetAfterDrive({});
        }

        preview_->Release();
    }
}

Result<void> AnimationGraphWindow::BuildLive(const AnimationGraphWindowArgs& args) noexcept {
    auto made = SharedPtr<AnimationGraphLiveControl>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    liveControl_ = Move(made.Value());
    auto watching = SharedPtr<AnimationGraphPoseWatching>::TryMake(allocator_, allocator_);
    if (!watching) {
        return Result<void>::Failure(watching.Error());
    }

    // 첫 탭의 캔버스가 쥐므로 여기서 만들고, 활성 캔버스가 정해진 뒤에 시작한다.
    watching_ = Move(watching.Value());
    return liveControl_->Start(
        {.live = &live_,
         .finder = {.extensions = args.extensions, .windows = args.windows, .window = this},
         .visit = Delegate<Result<void>(const AnimationGraphLiveControl::Visitor&)>::CreateRaw(
             this, &AnimationGraphWindow::VisitPreview),
         .redraw = Delegate<void()>::CreateLambda([this]() noexcept {
             // 미리 보기는 첫 탭 뒤에 생긴다.
             if (preview_) {
                 preview_->RequestRedraw();
             }
         }),
         .targetChanged = Delegate<void()>::CreateLambda([this]() noexcept {
             watching_->ChangeTarget(live_.HasTarget());
             if (preview_) {
                 preview_->SetFollowing(liveControl_->NeedsUpdate());
             }

             if (window_ != nullptr) {
                 window_->RequestToolBarRebuild();
             }
         }),
         .follow = Delegate<void(const SkeletalMeshComponent&)>::CreateLambda(
             [this](const SkeletalMeshComponent& mesh) noexcept {
                 if (preview_) {
                     preview_->Follow(mesh);
                 }
             }),
         .taken = AnimationGraphLiveControl::TakenHandler::CreateRaw(
             watching_.Get(), &AnimationGraphPoseWatching::Take)});
}

Result<void>
AnimationGraphWindow::VisitFollowed(const AnimationGraphFollowedVisitor& visitor) const noexcept {
    return liveControl_->VisitTarget(AnimationGraphLiveControl::Visitor::CreateLambda(
        [this, &visitor](SkeletalMeshComponent& mesh, SkeletalMeshGraphRole) noexcept {
            visitor.Execute(mesh, liveControl_->Place().path);
        }));
}

Result<void> AnimationGraphWindow::VisitPreview(
    const Delegate<void(SkeletalMeshComponent&, SkeletalMeshGraphRole)>& visitor) const noexcept {
    const AnimationPreview* const shown = preview_ ? preview_->Preview() : nullptr;
    EditorPreviewScene* const scene = shown != nullptr ? shown->Scene() : nullptr;
    if (scene == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const SkeletalMeshGraphRole role = preview_->IsPostProcess()
                                           ? SkeletalMeshGraphRole::PostProcess
                                           : SkeletalMeshGraphRole::Main;
    return scene->GetWorld().With<SkeletalMeshComponent>(
        shown->Character(),
        [&visitor, role](SkeletalMeshComponent& mesh) noexcept { visitor.Execute(mesh, role); });
}

AnimationGraphTracedPlace AnimationGraphWindow::TracedPlace() const noexcept {
    const bool usesOuter = preview_ && preview_->UsesOuter();
    return {.isOutermost = !usesOuter,
            .path = usesOuter ? preview_->OuterPath() : StringView(),
            .asset = asset_,
            .copy = applying_ ? applying_->ShownAsset() : asset_};
}

Result<void> AnimationGraphWindow::ReadName(String& out) const noexcept {
    return assets_ != nullptr ? ReadAssetName(assets_->Packages(), asset_, out, allocator_)
                              : Result<void>::Failure(ErrorCode::NotReady);
}

Result<void> AnimationGraphWindow::ReadOuterName(String& out) const noexcept {
    if (preview_ && preview_->UsesOuter()) {
        return preview_->ReadName(preview_->PlayedAsset(), out);
    }

    out.Clear();
    return Result<void>::Success();
}

AnimationGraphLiveCanvas* AnimationGraphWindow::LiveCanvas(const GraphTab& tab) const noexcept {
    for (const SharedPtr<AnimationGraphLiveCanvas>& canvas : liveCanvases_) {
        if (canvas->IsOf(tab)) {
            return canvas.Get();
        }
    }

    return nullptr;
}

void AnimationGraphWindow::TakeLive(SkeletalMeshComponent& mesh) noexcept {
    // 다른 캐릭터를 보는 동안에는 LiveControl이 모은다.
    if (liveControl_->TargetKind() != AnimationGraphLiveTargetKind::Preview) {
        return;
    }

    const SkeletalMeshGraphRole role = preview_->IsPostProcess()
                                           ? SkeletalMeshGraphRole::PostProcess
                                           : SkeletalMeshGraphRole::Main;
    watching_->Take(mesh, role, live_.Take(mesh, role, TracedPlace()));
}

void AnimationGraphWindow::ShowLive() noexcept {
    // 적용하지 않은 변경이 있으면 앞에 적용한 것이 그대로다.
    const AnimationGraphCheckState state = checker_.State();
    const bool isValid =
        state == AnimationGraphCheckState::Valid || state == AnimationGraphCheckState::Warnings;
    if (isValid && checker_.IsCurrent() && !applying_->HasUnapplied()) {
        live_.Maps().SetApplied(checker_.Map().program);
    }

    liveControl_->Update();
    live_.Update();
    // 노드의 눈보다 먼저 목록을 맞춘다.
    watching_->Update();
    if (poseDrawing_.TakeChange()) {
        preview_->RequestRedraw();
    }

    for (const SharedPtr<AnimationGraphLiveCanvas>& canvas : liveCanvases_) {
        canvas->Refresh(tabs_);
    }
}

bool AnimationGraphWindow::NeedsLive() const noexcept {
    if (liveControl_->NeedsUpdate() || live_.NeedsUpdate() || poseDrawing_.HasChanged()) {
        return true;
    }

    for (const SharedPtr<AnimationGraphLiveCanvas>& canvas : liveCanvases_) {
        if (canvas->NeedsRefresh(tabs_)) {
            return true;
        }
    }

    return false;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA

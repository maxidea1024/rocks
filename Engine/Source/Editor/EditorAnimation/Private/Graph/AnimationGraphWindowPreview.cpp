#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphWindow.h"

#include "../AssetName.h"
#include "../Preview/AnimationPreview.h"
#include "../Preview/AnimationPreviewSceneTab.h"
#include "AnimationGraphApplying.h"
#include "Live/AnimationGraphLiveCanvas.h"
#include "Live/AnimationGraphLiveControl.h"
#include "Preview/AnimationGraphPreview.h"
#include "Preview/AnimationGraphPreviewParameters.h"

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
#include <GraphView/GraphSessionModel.h>
#include <Inspector/InspectorValueEditors.h>
#include <Object/ObjectRegistry.h>
#include <PlatformWindow/Clipboard.h>
#include <ToolElements/Docking/DockManager.h>
#include <World/World.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkeletalMeshGraphRole.h>

// 그래프 창의 미리 보기 연결이다(Docs/Design/AnimationGraph 23.6, 23.9절): Viewport 탭의 내용과
// Preview Scene Settings 탭.
namespace rocks::editor {

Result<void> AnimationGraphWindow::BuildPreview(const AnimationGraphWindowArgs& args) noexcept {
    auto made = SharedPtr<AnimationGraphPreview>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    preview_ = Move(made.Value());
    Result<void> built = preview_->Build(
        {.editor = args.editor,
         .viewports = args.viewports,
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
    return previewParameters_->Initialize(
        {.preview = preview_,
         .names = assets_->Packages().Registry().Names(),
         .ui = {.shaper = args.editor->details.shaper,
                .platform = {.readClipboardText = &platform::ReadClipboardText,
                             .writeClipboardText = &platform::WriteClipboardText},
                .fontSize = InspectorValueFontSize}});
}

Result<void> AnimationGraphWindow::BuildPreviewScene(const AnimationGraphWindowArgs& args,
                                                     ui::DockManager& area) noexcept {
    auto scene = AddAnimationPreviewSceneTab(allocator_, area, AnimationGraphEditorPreviewSceneTab,
                                             *args.editor, args.viewports, preview_->Panel());
    if (!scene) {
        return Result<void>::Failure(scene.Error());
    }

    previewScene_ = Move(scene.Value());
    if (!previewScene_) {
        return Result<void>::Success();
    }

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
    // 고치던 칸이 미리 보기에 값을 쓸 수 있어 먼저 놓는다.
    if (previewParameters_) {
        previewParameters_->Release();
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
             })});
}

Result<void>
AnimationGraphWindow::VisitFollowed(const AnimationGraphFollowedVisitor& visitor) const noexcept {
    return liveControl_->VisitTarget(AnimationGraphLiveControl::Visitor::CreateLambda(
        [this, &visitor](SkeletalMeshComponent& mesh, SkeletalMeshGraphRole) noexcept {
            visitor.Execute(mesh, liveControl_->Target().path.View());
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
    return {.isOutermost = true,
            .path = {},
            .asset = asset_,
            .copy = applying_ ? applying_->ShownAsset() : asset_};
}

Result<void> AnimationGraphWindow::ReadName(String& out) const noexcept {
    return assets_ != nullptr ? ReadAssetName(assets_->Packages(), asset_, out, allocator_)
                              : Result<void>::Failure(ErrorCode::NotReady);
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

    live_.Take(mesh, preview_->IsPostProcess() ? SkeletalMeshGraphRole::PostProcess
                                               : SkeletalMeshGraphRole::Main);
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
    for (const SharedPtr<AnimationGraphLiveCanvas>& canvas : liveCanvases_) {
        canvas->Refresh(tabs_);
    }
}

bool AnimationGraphWindow::NeedsLive() const noexcept {
    if (liveControl_->NeedsUpdate() || live_.NeedsUpdate()) {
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

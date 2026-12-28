#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationCompositionWindow.h"

#include "../AssetObject.h"
#include "../Preview/AnimationPreview.h"
#include "../Preview/AnimationPreviewCommandList.h"
#include "../Preview/AnimationPreviewPanel.h"
#include "../Preview/AnimationPreviewSceneTab.h"
#include "../Timeline/AnimationTimelineView.h"
#include "Preview/AnimationCompositionPreview.h"

#include <Core/Delegate.h>
#include <Core/Move.h>
#include <EditorAnimation/AnimationCompositionEditorIds.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/PreviewSceneTab.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiFramework/Application/Commands.h>

// 컴포지션 창의 미리 보기 연결이다(Docs/Design/AnimationComposition 13.15.7, 13.15.8절): 타임라인
// 아래의 재생 줄, 눈금과 재생의 시간, Preview Scene Settings 탭, 창의 명령.
namespace rocks::editor {

Result<void>
AnimationCompositionWindow::BuildPreview(const AnimationCompositionWindowArgs& args) noexcept {
    auto made = SharedPtr<AnimationCompositionPreview>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    const auto asset = AssetOfObject(session_->Packages(), composition_);
    if (!asset) {
        return Result<void>::Failure(asset.Error());
    }

    preview_ = Move(made.Value());
    if (auto built = preview_->Build(
            {.editor = args.editor,
             .viewports = args.viewports,
             .edits = &edits_,
             .asset = asset.Value(),
             .notify = Delegate<void(Text&&, Text&&)>::CreateLambda(
                 [this](Text&& text, Text&& detail) noexcept { Notify(text, detail, true); })});
        !built) {
        return built;
    }

    auto list =
        MakeAnimationPreviewCommandList(allocator_, args.commandSet, *args.editor->bindings,
                                        {.domain = AnimationCompositionEditorCommandDomain,
                                         .kind = AnimationPreviewKind::Timeline,
                                         .applyMesh = AnimationCompositionApplyPreviewMeshCommand,
                                         .panel = WeakPtr<AnimationPreviewPanel>(preview_->Panel()),
                                         .control = WeakPtr<AnimationPreviewControl>(
                                             SharedPtr<AnimationPreviewControl>(preview_))});
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    windowCommands_ = Move(list.Value());
    if (auto connected = preview_->Connect(windowCommands_); !connected) {
        return connected;
    }

    timeline_->SetOnTimeChanged(AnimationTimelineView::TimeHandler::CreateLambda(
        [this](double time, bool evaluate) noexcept {
            // 가운데 단추로 옮기면 자세는 그대로다.
            if (evaluate) {
                preview_->SeekTime(time);
            }
        }));
    return timeline_->SetFooter(preview_->PlaybackBar());
}

Result<void>
AnimationCompositionWindow::BuildPreviewScene(const AnimationCompositionWindowArgs& args,
                                              ui::DockManager& area) noexcept {
    auto scene = AddAnimationPreviewSceneTab(allocator_, area, AnimationCompositionPreviewSceneTab,
                                             *args.editor, args.viewports, preview_->Panel());
    if (!scene) {
        return Result<void>::Failure(scene.Error());
    }

    previewScene_ = Move(scene.Value());
    if (!previewScene_) {
        return Result<void>::Success();
    }

    auto placed = area.Dock(AnimationCompositionPreviewSceneTab, AnimationCompositionDetailsTab,
                            ui::DockSide::Center);
    // 새로 넣은 탭이 앞에 온다. 고른 것의 속성을 먼저 보인다.
    return placed ? area.ActivateTab(AnimationCompositionDetailsTab) : Move(placed);
}

void AnimationCompositionWindow::ConnectPreviewScene() noexcept {
    if (previewScene_) {
        ConnectPreviewSceneTab(*preview_->Preview()->Viewport(), docks_,
                               AnimationCompositionPreviewSceneTab);
    }
}

void AnimationCompositionWindow::UpdatePreview() noexcept {
    preview_->Update();
    ShowPreviewTime();
}

void AnimationCompositionWindow::ShowPreviewTime() noexcept {
    const Optional<double> time = preview_->Time();
    if (!time) {
        // 재생할 것이 없는 동안 눈금은 사용자의 것이다.
        followedTime_.Reset();
        return;
    }

    // 긁는 동안 한 프레임 늦은 시간을 주면 눈금이 되돌아간다. 같은 시간을 다시 주지 않으므로 자세를
    // 두고 옮긴 눈금은 재생이 움직일 때까지 남는다.
    if (timeline_->IsScrubbing() || (followedTime_ && *followedTime_ == *time)) {
        return;
    }

    followedTime_ = time;
    timeline_->SetCurrentTime(*time);
}

void AnimationCompositionWindow::DisconnectPreview() noexcept {
    // 만들다 실패한 창에는 앞의 것만 있다.
    if (timeline_) {
        timeline_->SetOnTimeChanged({});
        // 재생 줄은 미리 보기의 것이다. 비우는 것은 실패하지 않는다.
        (void)timeline_->SetFooter({});
    }
}

void AnimationCompositionWindow::ReleasePreview() noexcept {
    if (previewScene_) {
        previewScene_->Release();
    }

    if (preview_) {
        preview_->Release();
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA

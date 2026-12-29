#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationCompositionWindow.h"

#include "../AssetObject.h"
#include "../Preview/AnimationPreview.h"
#include "../Preview/AnimationPreviewCommandList.h"
#include "../Preview/AnimationPreviewPanel.h"
#include "../Preview/AnimationPreviewSceneTab.h"
#include "../Preview/AnimationSkeletonTreeTab.h"
#include "../Timeline/AnimationTimelineReveal.h"
#include "../Timeline/AnimationTimelineView.h"
#include "AnimationCompositionCommands.h"
#include "../Timeline/AnimationTimelineItem.h"
#include "Preview/AnimationCompositionPreview.h"
#include "Preview/AnimationCompositionSectionsPanel.h"

#include <Core/Delegate.h>
#include <Core/Move.h>
#include <EditorAnimation/AnimationCompositionEditorIds.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/PreviewSceneTab.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/Time/TrackHit.h>
#include <ToolElements/Time/TrackLaneView.h>
#include <UiFramework/Application/Commands.h>

// 컴포지션 창의 미리 보기 연결이다(Docs/Design/AnimationComposition 13.15.7, 13.15.8절): 타임라인
// 아래의 재생 줄, 눈금과 재생의 시간, 섹션 누르기, Composition Sections와 Preview Scene Settings
// 탭, 창의 명령.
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
             .skeletons = args.skeletons,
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
    timeline_->Lanes().SetOnClick(ui::TrackLaneView::ClickHandler::CreateLambda(
        [this](const ui::PointerEvent&, double, const ui::TrackHit& hit) noexcept {
            OnItemClicked(hit);
        }));
    follower_.Connect(*timeline_, *preview_, window_);
    return timeline_->SetFooter(preview_->PlaybackBar());
}

void AnimationCompositionWindow::OnItemClicked(const ui::TrackHit& hit) noexcept {
    // 보던 길에 든 섹션이면 길은 그대로다.
    if (KindOfTrackItem(hit.id) == AnimationTimelineItemKind::Section) {
        preview_->GoToSection(NumberOfTrackItem(hit.id));
    }
}

Result<void> AnimationCompositionWindow::BuildSections() noexcept {
    auto made = SharedPtr<AnimationCompositionSectionsPanel>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    sections_ = Move(made.Value());
    return sections_->Build(
        {.shaper = shaper_,
         .edits = &edits_,
         .commands = &commands_->Sections(),
         .preview = preview_.Get(),
         .onPicked = Delegate<void(uint32)>::CreateLambda([this](uint32 number) noexcept {
             const ui::TrackItemId item = ToTrackItemId(AnimationTimelineItemKind::Section, number);
             SelectAnimationTimelineItems(*timeline_, rows_, Span<const ui::TrackItemId>(&item, 1));
         })});
}

Result<void>
AnimationCompositionWindow::BuildSkeletonTree(const AnimationCompositionWindowArgs& args,
                                              ui::DockManager& area) noexcept {
    auto tree = AddAnimationSkeletonTreeTab(allocator_, area, AnimationCompositionSkeletonTreeTab,
                                            *args.editor, preview_->Panel());
    if (!tree) {
        return Result<void>::Failure(tree.Error());
    }

    skeletonTree_ = Move(tree.Value());
    return Result<void>::Success();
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
    sections_->Update();
}

void AnimationCompositionWindow::ShowPreviewTime() noexcept {
    const Optional<double> time = preview_->Time();
    if (!time) {
        // 재생할 것이 없는 동안 눈금은 사용자의 것이다.
        followedTime_.Reset();
        return;
    }

    // 긁는 동안 한 프레임 늦은 시간을 주면 눈금이 되돌아간다. 같은 시간을 다시 주지 않으므로 자세를
    // 두고 옮긴 눈금은 재생이 움직이거나 사용자가 자리를 옮길 때까지 남는다.
    const uint32 moves = preview_->MoveCount();
    const bool isShown = followedTime_ && *followedTime_ == *time && followedMoves_ == moves;
    if (timeline_->IsScrubbing() || isShown) {
        return;
    }

    followedTime_ = time;
    followedMoves_ = moves;
    timeline_->SetCurrentTime(*time);
    shownTime_ = timeline_->CurrentTime();
}

void AnimationCompositionWindow::UpdateTimeline() noexcept {
    const double length = timeline_->Length();
    const bool isFollowing = followedTime_ && timeline_->CurrentTime() == shownTime_;
    // 끄는 동안 눈금의 끝이 움직이면 포인터 밑의 시간이 달라진다. 놓은 뒤에 맞춘다.
    timeline_->SetTimeline(edits_.Stored().Length(), Optional<FrameRate>(edits_.TimelineRate()));
    // 짧아져 끝으로 잘린 눈금은 다시 길어지면 미리 보기의 시간으로 돌아온다.
    if (isFollowing && timeline_->Length() != length) {
        followedTime_.Reset();
    }
}

void AnimationCompositionWindow::DisconnectPreview() noexcept {
    follower_.Disconnect();
    // 만들다 실패한 창에는 앞의 것만 있다.
    if (timeline_) {
        timeline_->SetOnTimeChanged({});
        timeline_->Lanes().SetOnClick({});
        // 재생 줄은 미리 보기의 것이다. 비우는 것은 실패하지 않는다.
        (void)timeline_->SetFooter({});
    }
}

void AnimationCompositionWindow::ReleasePreview() noexcept {
    if (skeletonTree_) {
        skeletonTree_->Release();
    }

    if (previewScene_) {
        previewScene_->Release();
    }

    if (preview_) {
        preview_->Release();
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA

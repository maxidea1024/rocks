#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationCompositionDragFollower.h"

#include "../../Timeline/AnimationTimelineItem.h"
#include "../../Timeline/AnimationTimelineView.h"
#include "AnimationCompositionPreview.h"

#include <Core/Move.h>
#include <EditorFramework/Shell/AssetEditorWindow.h>
#include <Localization/Loc.h>
#include <ToolElements/Time/TrackHit.h>
#include <ToolElements/Time/TrackLaneView.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Application.h>

namespace rocks::editor {

namespace animation_composition_drag_follower {

constexpr TextLiteral HintText =
    Loc("AnimationCompositionEditor.Timeline.FollowHint", "Hold Shift to preview the position",
        {.note = "Shown in the status bar while an animation event is dragged on the timeline."});

} // namespace animation_composition_drag_follower

void AnimationCompositionDragFollower::Connect(AnimationTimelineView& timeline,
                                               AnimationCompositionPreview& preview,
                                               AssetEditorWindow* window) noexcept {
    timeline_ = &timeline;
    preview_ = &preview;
    window_ = window;
    timeline.Lanes().SetOnDragged(ui::TrackLaneView::DragHandler::CreateRaw(
        this, &AnimationCompositionDragFollower::OnDragged));
}

void AnimationCompositionDragFollower::Disconnect() noexcept {
    ShowHint(false);
    if (timeline_ != nullptr) {
        timeline_->Lanes().SetOnDragged({});
    }

    before_.Reset();
    timeline_ = nullptr;
    preview_ = nullptr;
    window_ = nullptr;
}

void AnimationCompositionDragFollower::BeginEdit(const Text& label) noexcept {
    before_.Reset();
    canFollow_ = false;
    isDropped_ = false;
    rows_.BeginEdit(label);
}

void AnimationCompositionDragFollower::EndEdit(bool applied) noexcept {
    // 끌기와 상관없는 묶음(지우기 등)에서는 before_가 비어 있다.
    const bool isCanceled = !applied && !isDropped_;
    if (isCanceled && before_ && preview_ != nullptr) {
        preview_->RestorePlay(*before_);
    }

    before_.Reset();
    ShowHint(false);
    // 쓰지 못했다는 알림이 창을 닫을 수 있어 마지막이다.
    rows_.EndEdit(applied);
}

void AnimationCompositionDragFollower::OnDragged(const ui::PointerEvent& event, double time,
                                                 const ui::TrackHit& hit) noexcept {
    if (event.type == ui::PointerEventType::Up) {
        isDropped_ = true;
    }

    if (KindOfTrackItem(hit.id) != AnimationTimelineItemKind::Event || !preview_->CanSeek()) {
        return;
    }

    ShowHint(true);
    const ui::Application* const app = ui::Application::Find(timeline_->Lanes());
    const bool isShift = app != nullptr && app->IsShiftDown(event.userId);
    canFollow_ = canFollow_ || !isShift;
    if (!isShift || !canFollow_) {
        return;
    }

    if (!before_) {
        before_ = preview_->CapturePlay();
    }

    preview_->SeekTime(time);
}

void AnimationCompositionDragFollower::ShowHint(bool isShown) noexcept {
    if (isHintShown_ == isShown || window_ == nullptr) {
        return;
    }

    isHintShown_ = isShown;
    window_->SetStatusMessage(isShown ? Text(animation_composition_drag_follower::HintText)
                                      : Text());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA

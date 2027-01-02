#include "AnimationCompositionDropTarget.h"

#include "../DraggedClips.h"
#include "../EditorAnimationLog.h"
#include "../Timeline/AnimationTimelineTrackArea.h"
#include "../Timeline/AnimationTimelineView.h"
#include "AnimationCompositionEdits.h"
#include "AnimationCompositionIssueTexts.h"
#include "../Timeline/AnimationTimelineItem.h"
#include "../Timeline/AnimationTimelineReveal.h"
#include "AnimationCompositionRows.h"
#include "../Timeline/AnimationTimelineRowSource.h"
#include "AnimationCompositionTracks.h"

#include <Animation/Skeleton.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <EditorFramework/DragDrop/AssetDragOperation.h>
#include <Localization/Loc.h>
#include <Object/ObjectRegistry.h>
#include <ToolElements/Time/TrackLaneView.h>
#include <UiCore/DragEvent.h>

namespace rocks::editor {

namespace animation_composition_drop_target {

constexpr StringView AddTitle = "Add Segment";
constexpr StringView AddManyTitle = "Add Segments";

constexpr TextLiteral AddText =
    Loc("AnimationCompositionEditor.Drop.Add", "Add {Clip} to {Slot}",
        {.note = "Shown while an animation is dragged over a slot of the timeline."});
constexpr TextLiteral AddManyText =
    Loc("AnimationCompositionEditor.Drop.AddMany",
        "Add {Count, plural, one {# animation} other {# animations}} to {Slot}",
        {.note = "Shown while animations are dragged over a slot of the timeline."});
constexpr TextLiteral NoTrackText =
    Loc("AnimationCompositionEditor.Drop.NoTrack", "Drop on a slot track",
        {.note = "Shown while an animation is dragged outside the slots of the timeline."});

constexpr TextLiteral ReplaceText =
    Loc("AnimationCompositionEditor.Drop.Replace", "Replace {Old} with {New}",
        {.note = "Shown while an animation is dragged over a segment of a child composition. "
                 "{Old} and {New} are animations."});
constexpr TextLiteral NoSegmentText =
    Loc("AnimationCompositionEditor.Drop.NoSegment", "Drop on a segment to replace its animation",
        {.note = "Shown while an animation is dragged over a child composition."});
constexpr TextLiteral OnlyOneText =
    Loc("AnimationCompositionEditor.Drop.OnlyOne", "Only one animation can replace another");

} // namespace animation_composition_drop_target

AnimationCompositionDropTarget::AnimationCompositionDropTarget(Allocator& allocator) noexcept
    : allocator_(allocator), clips_(allocator), segments_(allocator) {
}

AnimationCompositionDropTarget::~AnimationCompositionDropTarget() noexcept {
    Stop();
}

Result<void>
AnimationCompositionDropTarget::Start(AnimationCompositionWorkspace&& workspace) noexcept {
    if (!workspace.IsReady()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (workspace_.IsReady()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    const auto slot = workspace.packages->Registry().Names()->TryIntern(DefaultAnimationSlotName);
    if (!slot) {
        return Result<void>::Failure(slot.Error());
    }

    newSlot_ = slot.Value();
    workspace_ = Move(workspace);
    const SharedPtr<AnimationCompositionDropTarget> self = SharedFromThis();
    using OverHandler = decltype(AnimationTimelineDropHandler::over);
    using DropHandler = decltype(AnimationTimelineDropHandler::drop);
    using LeaveHandler = decltype(AnimationTimelineDropHandler::leave);
    workspace_.timeline->TrackArea().SetDropHandler(
        {.over = OverHandler::CreateWeak(self, &AnimationCompositionDropTarget::Over),
         .drop = DropHandler::CreateWeak(self, &AnimationCompositionDropTarget::Drop),
         .leave = LeaveHandler::CreateWeak(self, &AnimationCompositionDropTarget::Leave)});
    return Result<void>::Success();
}

void AnimationCompositionDropTarget::Stop() noexcept {
    if (workspace_.timeline) {
        workspace_.timeline->TrackArea().SetDropHandler({});
        workspace_.timeline->Lanes().ClearInsertMark();
    }

    // 알림 안에서 창을 닫을 수 있다. 실행 중인 것은 비울 수만 있다.
    workspace_.onNotice.Unbind();
    workspace_.timeline.Reset();
    workspace_.shaper.Reset();
    workspace_.edits = nullptr;
    workspace_.tracks = nullptr;
    workspace_.rows = nullptr;
    workspace_.packages = nullptr;
    read_.Reset();
    clips_.Clear();
    segments_.Clear();
    refusal_ = {};
    isAccepted_ = false;
}

// ---- 끌기 ----

ui::DragOverReply AnimationCompositionDropTarget::Over(const ui::DragEvent& event) noexcept {
    auto* const drag = ui::DragOperationCast<AssetDragOperation>(event.operation.Get());
    if (drag == nullptr) {
        return ui::DragOverReply::Unhandled;
    }

    if (read_.Lock().Get() != event.operation.Get()) {
        ReadDragged(*drag);
        read_ = WeakPtr<ui::DragOperation>(event.operation);
    }

    Plan plan = MakePlan(event.pointer.position);
    isAccepted_ = plan.spot.HasValue();
    const auto reply = isAccepted_ ? ui::DragOverReply::Accept : ui::DragOverReply::Reject;
    drag->SetVerdict(reply, Move(plan.hint));
    return reply;
}

void AnimationCompositionDropTarget::Leave(const ui::DragEvent& event) noexcept {
    isAccepted_ = false;
    // 다시 들어오면 새로 읽는다. 그사이 고쳤을 수 있다.
    read_.Reset();
    workspace_.timeline->Lanes().ClearInsertMark();
    if (auto* const drag = ui::DragOperationCast<AssetDragOperation>(event.operation.Get())) {
        drag->SetVerdict(ui::DragOverReply::Unhandled);
    }
}

bool AnimationCompositionDropTarget::Drop(const ui::DragEvent& event) noexcept {
    using namespace animation_composition_drop_target;
    const auto* const drag = ui::DragOperationCast<AssetDragOperation>(event.operation.Get());
    if (drag == nullptr || !isAccepted_) {
        return false;
    }

    // 끄는 사이 클립이나 컴포지션이 바뀌었을 수 있다.
    isAccepted_ = false;
    ReadDragged(*drag);
    const Plan plan = MakePlan(event.pointer.position);
    workspace_.timeline->Lanes().ClearInsertMark();
    if (!plan.spot) {
        Log::Warning(LogEditorAnimation,
                     "The dragged animations changed before the drop and cannot be placed");
        workspace_.onNotice.ExecuteIfBound(plan.hint);
        return false;
    }

    // 실패는 edits가 알린다.
    return plan.spot->segment
               ? ReplaceAnimationCompositionClip(
                     *workspace_.edits, {.track = plan.spot->track, .segment = *plan.spot->segment},
                     segments_[0])
                     .IsOk()
               : Insert(*plan.spot).IsOk();
}

Result<void> AnimationCompositionDropTarget::Insert(const Spot& spot) noexcept {
    using namespace animation_composition_drop_target;
    AnimationCompositionEdits& edits = *workspace_.edits;
    Array<ui::TrackItemId> items(allocator_);
    auto done = edits.Edit(
        segments_.Size() > 1 ? AddManyTitle : AddTitle,
        AnimationCompositionDraftEdit::CreateLambda([&](AnimationCompositionDraft& draft) noexcept {
            AnimationCompositionInserted inserted(allocator_);
            auto placed = InsertAnimationCompositionSegments(draft, spot.track, spot.time, newSlot_,
                                                             segments_.View(), inserted);
            for (const uint32 id : inserted.ids) {
                placed = placed
                             ? items.TryPushBack(ToTrackItemId(AnimationTimelineItemKind::Segment,
                                                               edits.Numbers().SegmentNumber(id)))
                             : Move(placed);
            }

            return placed;
        }));
    // 실패의 알림이 창을 닫았으면 고를 화면이 없다.
    if (done && workspace_.IsReady()) {
        SelectAnimationTimelineItems(*workspace_.timeline, *workspace_.rows, items.View());
    }

    return done;
}

// ---- 읽기 ----

void AnimationCompositionDropTarget::ReadDragged(const AssetDragOperation& drag) noexcept {
    clips_.Clear();
    segments_.Clear();
    refusal_ = {};
    const Span<const AssetDragItem> items = drag.Items();
    (void)workspace_.edits->Revision();
    const bool isChild = workspace_.edits->IsChild();
    if (isChild ? !workspace_.edits->CanSubstitute() : !workspace_.edits->CanEdit()) {
        refusal_ = AnimationCompositionEditErrorText(ErrorCode::PermissionDenied);
        return;
    }

    if (isChild && items.Size() > 1) {
        refusal_ = Text(animation_composition_drop_target::OnlyOneText);
        return;
    }

    // 여럿을 열고 나서 거절하지 않는다.
    if (const Optional<usize> other =
            FindDraggedNonClip(drag, workspace_.packages->Registry().Types())) {
        refusal_ =
            NamedClipReason(items.Size(), NameOfLogicalPath(allocator_, items[*other].path),
                            AnimationCompositionClipProblemText(AnimationClipProblem::NotClip));
        return;
    }

    for (const AssetDragItem& item : items) {
        Clip clip{.asset = item.asset, .name = NameOfLogicalPath(allocator_, item.path)};
        AnimationCompositionNewSegment segment;
        Text reason = ReadAnimationCompositionNewSegment(*workspace_.edits, item.asset, segment);
        if (!reason.IsEmpty()) {
            refusal_ = NamedClipReason(items.Size(), Move(clip.name), Move(reason));
            return;
        }

        auto added = clips_.TryPushBack(Move(clip));
        added = added ? segments_.TryPushBack(Move(segment)) : Move(added);
        if (!added) {
            refusal_ = AnimationCompositionEditErrorText(added.Error());
            return;
        }
    }
}

// ---- 판정 ----

Optional<AnimationCompositionDropTarget::Spot>
AnimationCompositionDropTarget::FindSpot(Vec2 position) const noexcept {
    const ui::TrackLaneView& lanes = workspace_.timeline->Lanes();
    const Optional<double> time = lanes.FindTime(position);
    if (!time) {
        return {};
    }

    const Spot first{.track = 0, .time = math::Max(*time, 0.0)};
    const Optional<usize> lane = lanes.FindLane(position);
    // 섹션과 슬롯의 줄은 맨 위에 있다. 그 아래의 이벤트 줄은 클립을 받지 않는다.
    const bool isOther = lane && *lane >= workspace_.tracks->LaneCount();
    if (workspace_.edits->Draft().TrackCount() <= 1) {
        return !isOther ? Optional<Spot>(first) : Optional<Spot>();
    }

    const Optional<uint32> number =
        lane ? FindAnimationCompositionTrack(*workspace_.rows, *lane) : Optional<uint32>();
    const Optional<uint32> track =
        number ? workspace_.edits->FindTrack(*number) : Optional<uint32>();
    return track ? Optional<Spot>(Spot{.track = *track, .time = first.time}) : Optional<Spot>();
}

AnimationCompositionDropTarget::Plan
AnimationCompositionDropTarget::MakeReplacePlan(Vec2 position) noexcept {
    using namespace animation_composition_drop_target;
    Plan plan;
    const AnimationCompositionEdits& edits = *workspace_.edits;
    const ui::TrackItemId item = workspace_.timeline->Lanes().HitTest(position).id;
    const auto at = KindOfTrackItem(item) == AnimationTimelineItemKind::Segment
                        ? edits.FindSegment(NumberOfTrackItem(item))
                        : Optional<AnimationCompositionSegmentIndex>();
    if (!at || !edits.CanReplaceClip(at->track, at->segment) || segments_.IsEmpty()) {
        plan.hint = Text(NoSegmentText);
        return plan;
    }

    plan.hint = FindAnimationCompositionReplaceProblem(edits, *at, segments_[0]);
    if (plan.hint.IsEmpty()) {
        plan.spot = Spot{.track = at->track, .segment = Optional<uint32>(at->segment)};
        plan.hint =
            ReplaceText.Format({{"Old", edits.ClipName(edits.SegmentClip(at->track, at->segment))},
                                {"New", clips_[0].name.Clone()}});
    }

    return plan;
}

AnimationCompositionDropTarget::Plan
AnimationCompositionDropTarget::MakePlan(Vec2 position) noexcept {
    Plan plan;
    ui::TrackLaneView& lanes = workspace_.timeline->Lanes();
    if (!refusal_.IsEmpty()) {
        lanes.ClearInsertMark();
        plan.hint = refusal_.Clone();
        return plan;
    }

    // 화면의 줄과 초안의 줄이 같은 때의 것이어야 한다.
    lanes.Refresh();
    AnimationCompositionEdits& edits = *workspace_.edits;
    if (edits.IsChild()) {
        lanes.ClearInsertMark();
        return MakeReplacePlan(position);
    }

    const Optional<Spot> spot = FindSpot(position);
    if (!spot) {
        lanes.ClearInsertMark();
        plan.hint = Text(animation_composition_drop_target::NoTrackText);
        return plan;
    }

    if (const Optional<uint32> other =
            FindOtherAdditiveType(edits, Optional<uint32>(spot->track), segments_.View())) {
        lanes.ClearInsertMark();
        plan.hint = NamedClipReason(clips_.Size(), clips_[*other].name.Clone(),
                                    AnimationCompositionEditErrorText(ErrorCode::TypeMismatch));
        return plan;
    }

    AnimationCompositionInserted inserted(allocator_);
    if (const auto tried = edits.TryEdit(AnimationCompositionDraftEdit::CreateLambda(
            [&](AnimationCompositionDraft& draft) noexcept {
                return InsertAnimationCompositionSegments(draft, spot->track, spot->time, newSlot_,
                                                          segments_.View(), inserted);
            }));
        !tried) {
        lanes.ClearInsertMark();
        plan.hint = AnimationCompositionEditErrorText(tried.Error());
        return plan;
    }

    // 접힌 줄이나 아직 없는 줄이면 보일 곳이 없다.
    const ui::TrackItemId row =
        spot->track < edits.Draft().TrackCount()
            ? ToTrackItemId(AnimationTimelineItemKind::Track, edits.TrackNumber(spot->track))
            : ui::TrackItemId::None;
    if (const Optional<usize> lane = FindAnimationTimelineRow(*workspace_.rows, row)) {
        lanes.SetInsertMark(*lane, inserted.start);
    } else {
        lanes.ClearInsertMark();
    }

    plan.spot = spot;
    plan.hint = PlacedText(spot->track);
    return plan;
}

Text AnimationCompositionDropTarget::PlacedText(uint32 track) const noexcept {
    using namespace animation_composition_drop_target;
    const AnimationCompositionEdits& edits = *workspace_.edits;
    Text slot = edits.NameText(track < edits.Draft().TrackCount() ? edits.Draft().TrackSlot(track)
                                                                  : newSlot_);
    return clips_.Size() > 1
               ? AddManyText.Format(
                     {{"Count", static_cast<uint32>(clips_.Size())}, {"Slot", Move(slot)}})
               : AddText.Format({{"Clip", clips_[0].name.Clone()}, {"Slot", Move(slot)}});
}

} // namespace rocks::editor

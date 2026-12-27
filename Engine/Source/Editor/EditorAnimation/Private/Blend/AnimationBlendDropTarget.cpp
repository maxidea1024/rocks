#include "AnimationBlendDropTarget.h"

#include "../EditorAnimationLog.h"
#include "AnimationBlendDropMark.h"
#include "AnimationBlendEdits.h"
#include "AnimationBlendGridView.h"
#include "AnimationBlendIssueTexts.h"
#include "AnimationBlendMeasurements.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/AnimationClip.h>
#include <AnimationTools/AnimationBlendDraft.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorFramework/DragDrop/AssetDragOperation.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <UiCore/DragEvent.h>

namespace rocks::editor {

namespace animation_blend_drop_target {

constexpr StringView AddTitle = "Add Sample";
constexpr StringView ReplaceTitle = "Replace Animation";

constexpr TextLiteral ReplaceText =
    Loc("AnimationBlendEditor.Drop.Replace", "Replace {Old} with {New}",
        {.note = "Shown while an animation is dragged over a blend sample."});
constexpr TextLiteral AssignText =
    Loc("AnimationBlendEditor.Drop.Assign", "Set the animation to {New}",
        {.note = "Shown while an animation is dragged over a blend sample without one."});
constexpr TextLiteral AddOnLineText =
    Loc("AnimationBlendEditor.Drop.AddOnLine", "Add {Clip} at {X, number}",
        {.note = "Shown while an animation is dragged over a blend with one axis."});
constexpr TextLiteral AddOnGridText =
    Loc("AnimationBlendEditor.Drop.AddOnGrid", "Add {Clip} at {X, number}, {Y, number}",
        {.note = "Shown while an animation is dragged over a blend with two axes."});
constexpr TextLiteral AddManyText = Loc(
    "AnimationBlendEditor.Drop.AddMany", "Add {Count, plural, one {# sample} other {# samples}}",
    {.note = "Shown while several animations are dragged over a blend."});
constexpr TextLiteral BlockedValueText =
    Loc("AnimationBlendEditor.Drop.Blocked", "{Name} is already at the analyzed position.",
        {.note = "The animation cannot be dropped: another sample has the same position."});
constexpr TextLiteral NamedReasonText =
    Loc("AnimationBlendEditor.Drop.NamedReason", "{Name}: {Reason}",
        {.note = "Which of the dragged animations cannot be dropped, and why."});
constexpr TextLiteral UnmeasuredText =
    Loc("AnimationBlendEditor.Drop.Unmeasured",
        "{Name} uses the drop position on an axis that could not be analyzed. {Reason}",
        {.note = "Shown after the animation was dropped. Reason is a sentence."});
constexpr TextLiteral UnmeasuredManyText =
    Loc("AnimationBlendEditor.Drop.UnmeasuredMany",
        "{Count, plural, one {# animation uses} other {# animations use}} the drop position on an "
        "axis that could not be analyzed. {Reason}",
        {.note = "Shown after the animations were dropped. Reason is a sentence."});

// 논리 경로의 끝 이름이다.
Text NameOf(Allocator& allocator, StringView path) noexcept {
    const auto parsed = ParseLogicalPath(allocator, path);
    return Text::FromValue(parsed ? parsed.Value().Name() : path);
}

} // namespace animation_blend_drop_target

AnimationBlendDropTarget::AnimationBlendDropTarget(Allocator& allocator) noexcept
    : allocator_(allocator), clips_(allocator), placed_(allocator) {
}

AnimationBlendDropTarget::~AnimationBlendDropTarget() noexcept {
    Stop();
}

Result<void> AnimationBlendDropTarget::Start(StartArgs&& args) noexcept {
    if (args.edits == nullptr || args.measurements == nullptr || args.packages == nullptr ||
        !args.view) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (args_.view) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    args_ = Move(args);
    // 알림이 창을 닫아 이 객체를 놓을 수 있다.
    const SharedPtr<AnimationBlendDropTarget> self = SharedFromThis();
    using OverHandler = decltype(AnimationBlendGridDropHandler::over);
    using DropHandler = decltype(AnimationBlendGridDropHandler::drop);
    using LeaveHandler = decltype(AnimationBlendGridDropHandler::leave);
    args_.view->SetDropHandler(
        {.over = OverHandler::CreateWeak(self, &AnimationBlendDropTarget::Over),
         .drop = DropHandler::CreateWeak(self, &AnimationBlendDropTarget::Drop),
         .leave = LeaveHandler::CreateWeak(self, &AnimationBlendDropTarget::Leave)});
    return Result<void>::Success();
}

void AnimationBlendDropTarget::Stop() noexcept {
    if (args_.view) {
        args_.view->SetDropHandler({});
        args_.view->SetDropMarks({});
    }

    // onNotice 안에서 창을 닫을 수 있다. 실행 중인 것은 비울 수만 있다.
    args_.onNotice.Unbind();
    args_.view.Reset();
    args_.edits = nullptr;
    args_.measurements = nullptr;
    args_.packages = nullptr;
    read_.Reset();
    clips_.Clear();
    placed_.Clear();
    refusal_ = {};
    isAccepted_ = false;
}

// ---- 끌기 ----

ui::DragOverReply AnimationBlendDropTarget::Over(const AnimationBlendDropSpot& spot,
                                                 const ui::DragEvent& event) noexcept {
    auto* const drag = ui::DragOperationCast<AssetDragOperation>(event.operation.Get());
    if (drag == nullptr) {
        return ui::DragOverReply::Unhandled;
    }

    if (read_.Lock().Get() != event.operation.Get()) {
        ReadDragged(*drag);
        read_ = WeakPtr<ui::DragOperation>(event.operation);
    }

    // MakePlan이 받는 자리들을 표시한다.
    args_.view->SetDropMarks({});
    Plan plan = MakePlan(spot);
    isAccepted_ = plan.isAccepted;
    if (!isAccepted_ && spot.value) {
        const AnimationBlendDropMark mark{*spot.value, false};
        args_.view->SetDropMarks(Span<const AnimationBlendDropMark>(&mark, 1));
    }

    const auto reply = isAccepted_ ? ui::DragOverReply::Accept : ui::DragOverReply::Reject;
    drag->SetVerdict(reply, Move(plan.hint));
    return reply;
}

void AnimationBlendDropTarget::Leave(const ui::DragEvent& event) noexcept {
    isAccepted_ = false;
    // 다시 들어오면 새로 읽는다. 그사이 고쳤을 수 있다.
    read_.Reset();
    args_.view->SetDropMarks({});
    if (auto* const drag = ui::DragOperationCast<AssetDragOperation>(event.operation.Get())) {
        drag->SetVerdict(ui::DragOverReply::Unhandled);
    }
}

bool AnimationBlendDropTarget::Drop(const AnimationBlendDropSpot& spot,
                                    const ui::DragEvent& event) noexcept {
    using namespace animation_blend_drop_target;
    const auto* const drag = ui::DragOperationCast<AssetDragOperation>(event.operation.Get());
    if (drag == nullptr || !isAccepted_) {
        return false;
    }

    // 끄는 사이 클립이나 블렌드가 바뀌었을 수 있다.
    isAccepted_ = false;
    ReadDragged(*drag);
    const Plan plan = MakePlan(spot);
    args_.view->SetDropMarks({});
    if (!plan.isAccepted) {
        Log::Warning(LogEditorAnimation,
                     "The dragged animations changed before the drop and cannot be placed");
        args_.onNotice.ExecuteIfBound(plan.hint);
        return false;
    }

    AnimationBlendPlaced placed;
    const auto done = args_.edits->Edit(
        plan.isReplacing ? ReplaceTitle : AddTitle,
        AnimationBlendDraftEdit::CreateLambda([&](AnimationBlendDraft& draft) noexcept {
            return PlaceAnimationBlendClips(draft, plan.placement, placed);
        }));
    // 실패는 edits가 알린다. 그 알림들이 창을 닫았으면 더 알릴 곳이 없다.
    if (done && !plan.isReplacing && args_.view) {
        NotifyUnmeasured();
    }

    return done.IsOk();
}

// ---- 읽기 ----

Text AnimationBlendDropTarget::NamedReason(usize count, Text&& name, Text&& reason) noexcept {
    return count > 1 ? animation_blend_drop_target::NamedReasonText.Format(
                           {{"Name", Move(name)}, {"Reason", Move(reason)}})
                     : Move(reason);
}

Text AnimationBlendDropTarget::FindTypeRefusal(const AssetDragOperation& drag) const noexcept {
    using animation_blend_drop_target::NameOf;
    TypeRegistry& types = args_.packages->Registry().Types();
    for (const AssetDragItem& item : drag.Items()) {
        const auto isClip = types.IsA(item.type, ObjectTypeIdOf<AnimationClip>());
        if (item.asset.IsNull() || !isClip || !isClip.Value()) {
            return NamedReason(drag.Items().Size(), NameOf(allocator_, item.path),
                               AnimationBlendClipProblemText(AnimationBlendClipProblem::NotClip));
        }
    }

    // 수백 개를 열고 나서 거절하지 않는다.
    return drag.Items().Size() > AnimationBlendMaxSamples
               ? AnimationBlendEditErrorText(ErrorCode::CapacityExceeded)
               : Text();
}

void AnimationBlendDropTarget::ReadDragged(const AssetDragOperation& drag) noexcept {
    using namespace animation_blend_drop_target;
    clips_.Clear();
    placed_.Clear();
    refusal_ = {};
    if (!args_.edits->CanEdit()) {
        refusal_ = AnimationBlendEditErrorText(ErrorCode::PermissionDenied);
        return;
    }

    refusal_ = FindTypeRefusal(drag);
    for (usize item = 0; refusal_.IsEmpty() && item < drag.Items().Size(); ++item) {
        if (auto read = ReadClip(drag, item); !read) {
            refusal_ = AnimationBlendEditErrorText(read.Error());
        }
    }
}

Result<void> AnimationBlendDropTarget::ReadClip(const AssetDragOperation& drag,
                                                usize item) noexcept {
    using namespace animation_blend_drop_target;
    const AssetDragItem& dragged = drag.Items()[item];
    Clip clip;
    clip.name = NameOf(allocator_, dragged.path);
    const auto opened = args_.edits->OpenClip(dragged.asset);
    Text reason;
    if (opened) {
        clip.object = opened.Value();
        reason = AnimationBlendClipProblemText(args_.edits->ReadClip(clip.object, clip.value));
    } else {
        Log::Warning(LogEditorAnimation,
                     "The dragged animation {Path} could not be opened: {Error}", dragged.path,
                     ErrorCodeName(opened.Error()));
        reason = AnimationBlendClipNotOpenedText();
    }

    if (!reason.IsEmpty()) {
        refusal_ = NamedReason(drag.Items().Size(), Move(clip.name), Move(reason));
        return Result<void>::Success();
    }

    return clips_.TryPushBack(Move(clip));
}

Result<void> AnimationBlendDropTarget::MeasureClips() noexcept {
    placed_.Clear();
    unmeasured_ = 0;
    measureError_ = ErrorCode::None;
    // 새 표본의 배율이다.
    const float rateScale = AnimationBlendSample().rateScale;
    for (uint32 index = 0; index < clips_.Size(); ++index) {
        AnimationBlendPlacedClip placed;
        placed.clip = clips_[index].value;
        ErrorCode error = ErrorCode::None;
        for (uint32 axis = 0; axis < AnimationBlendMaxAxes; ++axis) {
            if (!args_.measurements->UsesAnalysis(axis)) {
                continue;
            }

            const auto measured =
                args_.measurements->Measure(clips_[index].object, axis, rateScale);
            if (measured) {
                placed.measured[axis] = measured.Value();
            } else {
                error = measured.Error();
            }
        }

        if (error != ErrorCode::None) {
            firstUnmeasured_ = unmeasured_ == 0 ? index : firstUnmeasured_;
            measureError_ = unmeasured_ == 0 ? error : measureError_;
            ++unmeasured_;
        }

        if (auto added = placed_.TryPushBack(placed); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// ---- 판정 ----

AnimationBlendDropTarget::Plan
AnimationBlendDropTarget::MakePlan(const AnimationBlendDropSpot& spot) noexcept {
    Plan plan;
    if (!refusal_.IsEmpty()) {
        plan.hint = refusal_.Clone();
        return plan;
    }

    if (auto measured = MeasureClips(); !measured) {
        plan.hint = AnimationBlendEditErrorText(measured.Error());
        return plan;
    }

    plan.placement.clips = placed_.View();
    const Span<const AnimationBlendSample> samples = args_.edits->Samples();
    if (spot.sample && *spot.sample < samples.Size()) {
        plan.placement.sample = *spot.sample;
        // 쓸 수 있는 축이 없어도 표본의 클립은 바꿀 수 있다.
        plan.placement.position = samples[*spot.sample].position;
    } else if (!spot.value) {
        plan.hint = AnimationBlendEditErrorText(ErrorCode::NotReady);
        return plan;
    }

    if (spot.value) {
        plan.placement.position = Vec2(*spot.value);
    }

    AnimationBlendPlaced placed;
    Array<AnimationBlendDropMark> marks(allocator_);
    const auto tried = args_.edits->TryEdit(
        AnimationBlendDraftEdit::CreateLambda([&](AnimationBlendDraft& draft) noexcept {
            auto done = PlaceAnimationBlendClips(draft, plan.placement, placed);
            const bool isReplacing = placed.replaced != AnimationBlendNoIndex;
            const uint32 first = isReplacing ? placed.replaced : placed.firstAdded;
            const usize count = isReplacing ? 1 : placed_.Size();
            for (usize index = 0; done && index < count; ++index) {
                done = marks.TryPushBack({Vec2d(draft.Samples()[first + index].position), true});
            }

            return done;
        }));
    if (!tried) {
        Text reason = tried.Error() == ErrorCode::AlreadyExists
                          ? BlockedText(placed)
                          : AnimationBlendEditErrorText(tried.Error());
        plan.hint =
            placed.failedClip < clips_.Size()
                ? NamedReason(clips_.Size(), clips_[placed.failedClip].name.Clone(), Move(reason))
                : Move(reason);
        return plan;
    }

    plan.isAccepted = true;
    plan.isReplacing = placed.replaced != AnimationBlendNoIndex;
    plan.hint = PlacedText(plan, placed.replaced, Vec2(marks[0].value));
    args_.view->SetDropMarks(marks.View());
    return plan;
}

Text AnimationBlendDropTarget::PlacedText(const Plan& plan, uint32 replaced,
                                          Vec2 first) const noexcept {
    using namespace animation_blend_drop_target;
    if (plan.isReplacing) {
        Text old = args_.edits->SampleName(replaced);
        return old.IsEmpty()
                   ? AssignText.Format({{"New", clips_[0].name.Clone()}})
                   : ReplaceText.Format({{"Old", Move(old)}, {"New", clips_[0].name.Clone()}});
    }

    if (clips_.Size() > 1) {
        return AddManyText.Format({{"Count", static_cast<uint32>(clips_.Size())}});
    }

    return args_.edits->Axes().Size() > 1
               ? AddOnGridText.Format(
                     {{"Clip", clips_[0].name.Clone()}, {"X", first.x}, {"Y", first.y}})
               : AddOnLineText.Format({{"Clip", clips_[0].name.Clone()}, {"X", first.x}});
}

Text AnimationBlendDropTarget::BlockedText(const AnimationBlendPlaced& placed) const noexcept {
    using namespace animation_blend_drop_target;
    Text name;
    if (placed.blocker < args_.edits->Samples().Size()) {
        name = args_.edits->SampleName(placed.blocker);
    } else if (placed.blocker != AnimationBlendNoIndex &&
               placed.blocker - placed.firstAdded < clips_.Size()) {
        // 함께 끄는 앞의 클립이다.
        name = clips_[placed.blocker - placed.firstAdded].name.Clone();
    }

    return name.IsEmpty() ? AnimationBlendEditErrorText(ErrorCode::AlreadyExists)
                          : BlockedValueText.Format({{"Name", Move(name)}});
}

void AnimationBlendDropTarget::NotifyUnmeasured() noexcept {
    using namespace animation_blend_drop_target;
    if (unmeasured_ == 0) {
        return;
    }

    Log::Warning(LogEditorAnimation, "{Count} dropped animations could not be analyzed: {Error}",
                 unmeasured_, ErrorCodeName(measureError_));
    Text reason = AnimationBlendMeasureErrorText(measureError_);
    args_.onNotice.ExecuteIfBound(
        unmeasured_ == 1
            ? UnmeasuredText.Format(
                  {{"Name", clips_[firstUnmeasured_].name.Clone()}, {"Reason", Move(reason)}})
            : UnmeasuredManyText.Format({{"Count", unmeasured_}, {"Reason", Move(reason)}}));
}

} // namespace rocks::editor

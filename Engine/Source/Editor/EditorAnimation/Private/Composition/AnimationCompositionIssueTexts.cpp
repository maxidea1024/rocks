#include "AnimationCompositionIssueTexts.h"

#include <Localization/Loc.h>

namespace rocks::editor {

namespace animation_composition_issue_texts {

// ---- 클립의 문제 ----

constexpr TextLiteral MissingSkeletonText =
    Loc("AnimationCompositionEditor.Issue.MissingSkeleton", "No skeleton is set.");
constexpr TextLiteral MissingClipText =
    Loc("AnimationCompositionEditor.Issue.MissingClip", "The animation clip is missing.");
constexpr TextLiteral DuplicateClipText =
    Loc("AnimationCompositionEditor.Issue.DuplicateClip",
        "An animation clip is listed more than once. The next edit removes it.");
constexpr TextLiteral ClipSkeletonText = Loc("AnimationCompositionEditor.Issue.ClipSkeleton",
                                             "The animation clip uses a different skeleton.");
constexpr TextLiteral BaseClipText =
    Loc("AnimationCompositionEditor.Issue.BaseClip",
        "The base pose clip of the additive animation is missing or uses a different skeleton.");
constexpr TextLiteral ClipPlaybackText = Loc("AnimationCompositionEditor.Issue.ClipPlayback",
                                             "The animation clip data could not be read.");
constexpr TextLiteral UnusedClipText =
    Loc("AnimationCompositionEditor.Issue.UnusedClip",
        "An animation clip is not used by any segment. The next edit removes it.");

// ---- 슬롯 줄의 문제 ----

constexpr TextLiteral NoSlotTracksText =
    Loc("AnimationCompositionEditor.Issue.NoSlotTracks", "The composition has no slot tracks.");
constexpr TextLiteral UnknownSlotText =
    Loc("AnimationCompositionEditor.Issue.UnknownSlot", "The skeleton does not have this slot.");
constexpr TextLiteral DuplicateSlotText =
    Loc("AnimationCompositionEditor.Issue.DuplicateSlot", "Another track already uses this slot.");
constexpr TextLiteral SlotGroupText =
    Loc("AnimationCompositionEditor.Issue.SlotGroup",
        "The slot is in a different group than the slot of the first track.");

// ---- 세그먼트의 문제 ----

constexpr TextLiteral SegmentRangeText =
    Loc("AnimationCompositionEditor.Issue.SegmentRange",
        "The segment uses a range that is outside the animation clip.");
constexpr TextLiteral SegmentRateText =
    Loc("AnimationCompositionEditor.Issue.SegmentRate", "The play rate of the segment is zero.");
constexpr TextLiteral SegmentLoopCountText = Loc(
    "AnimationCompositionEditor.Issue.SegmentLoopCount", "The loop count of the segment is zero.");
constexpr TextLiteral SegmentAdditiveTypeText =
    Loc("AnimationCompositionEditor.Issue.SegmentAdditiveType",
        "The additive type of the animation clip differs from the first segment of the track.");
constexpr TextLiteral LengthText =
    Loc("AnimationCompositionEditor.Issue.Length", "The composition has no animation to play.");

// ---- 섹션의 문제 ----

constexpr TextLiteral NoSectionsText =
    Loc("AnimationCompositionEditor.Issue.NoSections", "The composition has no sections.");
constexpr TextLiteral SectionNameText = Loc("AnimationCompositionEditor.Issue.SectionName",
                                            "The section has no name or repeats a name.");
constexpr TextLiteral SectionTimeText =
    Loc("AnimationCompositionEditor.Issue.SectionTime",
        "The section starts at the same time as another section or outside the composition.");
constexpr TextLiteral NextSectionText =
    Loc("AnimationCompositionEditor.Issue.NextSection", "The next section does not exist.");

// ---- 이벤트, 커브, 설정의 문제 ----

constexpr TextLiteral EventText =
    Loc("AnimationCompositionEditor.Issue.Event",
        "A notify is outside the composition or has a value that is not valid.");
constexpr TextLiteral CurveText = Loc("AnimationCompositionEditor.Issue.Curve",
                                      "A curve has no name, repeats a name or is not valid.");
constexpr TextLiteral BlendTimeText =
    Loc("AnimationCompositionEditor.Issue.BlendTime", "The blend time must be zero or more.");
constexpr TextLiteral BlendOptionText =
    Loc("AnimationCompositionEditor.Issue.BlendOption", "The blend option is not valid.");
constexpr TextLiteral BlendCurveText =
    Loc("AnimationCompositionEditor.Issue.BlendCurve",
        "The custom blend needs a curve asset that has at least one key.");
constexpr TextLiteral BlendProfileText =
    Loc("AnimationCompositionEditor.Issue.BlendProfile",
        "The blend profile does not exist on the skeleton or is a blend mask.");
constexpr TextLiteral BlendOutTriggerTimeText =
    Loc("AnimationCompositionEditor.Issue.BlendOutTriggerTime",
        "The blend out trigger time is not valid.");
constexpr TextLiteral RateScaleText =
    Loc("AnimationCompositionEditor.Issue.RateScale", "The rate scale is not valid.");
constexpr TextLiteral TimeStretchCurveText =
    Loc("AnimationCompositionEditor.Issue.TimeStretchCurve",
        "The time stretch curve does not exist in the composition.");
constexpr TextLiteral SyncSlotText =
    Loc("AnimationCompositionEditor.Issue.SyncSlot", "No track uses the sync slot.");
constexpr TextLiteral ParentText =
    Loc("AnimationCompositionEditor.Issue.Parent",
        "The parent cannot be used. It must use the same skeleton and have no parent of its own.");
constexpr TextLiteral SubstitutionText =
    Loc("AnimationCompositionEditor.Issue.Substitution",
        "A replacement animation cannot be used in place of the animation in the parent.");

// ---- 문제가 아닌 알림 ----

constexpr TextLiteral ShortTrackText =
    Loc("AnimationCompositionEditor.Notice.ShortTrack",
        "This track ends before the longest track. It holds its last pose until the end.");
constexpr TextLiteral FrameRateText =
    Loc("AnimationCompositionEditor.Notice.FrameRate",
        "The frame rates of the animation clips are not multiples of each other. Some frames do "
        "not line up with the frames of the timeline.");

// ---- 편집을 받지 않은 까닭 ----

constexpr TextLiteral NotClipText = Loc("AnimationCompositionEditor.Edit.NotClip",
                                        "Only animation clips can be placed in the composition.");
constexpr TextLiteral ClipRateText = Loc("AnimationCompositionEditor.Edit.ClipRate",
                                         "The rate scale of the animation clip is zero.");
constexpr TextLiteral EmptyClipText =
    Loc("AnimationCompositionEditor.Edit.EmptyClip", "The animation clip has no length.");
constexpr TextLiteral NotOpenedText =
    Loc("AnimationCompositionEditor.Edit.ClipNotOpened", "The animation clip could not be opened.");
constexpr TextLiteral NameTakenText =
    Loc("AnimationCompositionEditor.Edit.NameTaken",
        "The name, slot or section time is already used in the composition.");
constexpr TextLiteral NotReadyText =
    Loc("AnimationCompositionEditor.Edit.NotReady", "Fix the problems of the segment first.");
constexpr TextLiteral ReadOnlyText =
    Loc("AnimationCompositionEditor.Edit.ReadOnly", "The animation composition is read-only.");
constexpr TextLiteral BusyText =
    Loc("AnimationCompositionEditor.Edit.Busy", "Finish the current edit first.");
constexpr TextLiteral ChangedText =
    Loc("AnimationCompositionEditor.Edit.ChangedWhileDragging",
        "The change was dropped because the asset changed while you were dragging.");
constexpr TextLiteral FailedText = Loc("AnimationCompositionEditor.Edit.Failed",
                                       "The animation composition could not be changed.");

} // namespace animation_composition_issue_texts

Text AnimationCompositionIssueText(const AnimationCompositionDiagnostic& issue) noexcept {
    using namespace animation_composition_issue_texts;
    switch (issue.issue) {
    case AnimationCompositionIssue::None:
        return Text();
    case AnimationCompositionIssue::MissingSkeleton:
        return Text(MissingSkeletonText);
    case AnimationCompositionIssue::MissingClip:
    case AnimationCompositionIssue::SegmentClip:
        return Text(MissingClipText);
    case AnimationCompositionIssue::DuplicateClip:
        return Text(DuplicateClipText);
    case AnimationCompositionIssue::ClipSkeleton:
        return Text(ClipSkeletonText);
    case AnimationCompositionIssue::BaseClip:
        return Text(BaseClipText);
    case AnimationCompositionIssue::ClipPlayback:
        return Text(ClipPlaybackText);
    case AnimationCompositionIssue::NoSlotTracks:
        return Text(NoSlotTracksText);
    case AnimationCompositionIssue::UnknownSlot:
        return Text(UnknownSlotText);
    case AnimationCompositionIssue::DuplicateSlot:
        return Text(DuplicateSlotText);
    case AnimationCompositionIssue::SlotGroup:
        return Text(SlotGroupText);
    case AnimationCompositionIssue::SegmentRange:
        return Text(SegmentRangeText);
    case AnimationCompositionIssue::SegmentRate:
        return Text(SegmentRateText);
    case AnimationCompositionIssue::SegmentLoopCount:
        return Text(SegmentLoopCountText);
    case AnimationCompositionIssue::SegmentAdditiveType:
        return Text(SegmentAdditiveTypeText);
    case AnimationCompositionIssue::UnusedClip:
        return Text(UnusedClipText);
    case AnimationCompositionIssue::Length:
        return Text(LengthText);
    case AnimationCompositionIssue::NoSections:
        return Text(NoSectionsText);
    case AnimationCompositionIssue::SectionName:
        return Text(SectionNameText);
    case AnimationCompositionIssue::SectionTime:
        return Text(SectionTimeText);
    case AnimationCompositionIssue::NextSection:
        return Text(NextSectionText);
    case AnimationCompositionIssue::Event:
        return Text(EventText);
    case AnimationCompositionIssue::Curve:
        return Text(CurveText);
    case AnimationCompositionIssue::BlendTime:
        return Text(BlendTimeText);
    case AnimationCompositionIssue::BlendEasingRange:
    case AnimationCompositionIssue::BlendModeRange:
        return Text(BlendOptionText);
    case AnimationCompositionIssue::BlendCurve:
        return Text(BlendCurveText);
    case AnimationCompositionIssue::BlendProfile:
        return Text(BlendProfileText);
    case AnimationCompositionIssue::BlendOutTriggerTime:
        return Text(BlendOutTriggerTimeText);
    case AnimationCompositionIssue::RateScale:
        return Text(RateScaleText);
    case AnimationCompositionIssue::TimeStretchCurve:
        return Text(TimeStretchCurveText);
    case AnimationCompositionIssue::SyncSlot:
        return Text(SyncSlotText);
    case AnimationCompositionIssue::Parent:
        return Text(ParentText);
    case AnimationCompositionIssue::Substitution:
        return Text(SubstitutionText);
    }

    return Text(FailedText);
}

Text AnimationCompositionClipProblemText(AnimationClipProblem problem) noexcept {
    using namespace animation_composition_issue_texts;
    switch (problem) {
    case AnimationClipProblem::None:
        return Text();
    case AnimationClipProblem::NotClip:
        return Text(NotClipText);
    case AnimationClipProblem::OtherSkeleton:
        return Text(ClipSkeletonText);
    case AnimationClipProblem::BaseClip:
        return Text(BaseClipText);
    case AnimationClipProblem::Rate:
        return Text(ClipRateText);
    }

    return Text(FailedText);
}

Text AnimationCompositionClipNotOpenedText() noexcept {
    return Text(animation_composition_issue_texts::NotOpenedText);
}

Text AnimationCompositionEmptyClipText() noexcept {
    return Text(animation_composition_issue_texts::EmptyClipText);
}

Text AnimationCompositionEditErrorText(ErrorCode error) noexcept {
    using namespace animation_composition_issue_texts;
    switch (error) {
    case ErrorCode::None:
        return Text();
    case ErrorCode::AlreadyExists:
        return Text(NameTakenText);
    case ErrorCode::TypeMismatch:
        return Text(SegmentAdditiveTypeText);
    case ErrorCode::NotReady:
        return Text(NotReadyText);
    case ErrorCode::PermissionDenied:
        return Text(ReadOnlyText);
    case ErrorCode::Busy:
        return Text(BusyText);
    case ErrorCode::Cancelled:
        return Text(ChangedText);
    default:
        return Text(FailedText);
    }
}

Text AnimationCompositionShortTrackText() noexcept {
    return Text(animation_composition_issue_texts::ShortTrackText);
}

Text AnimationCompositionFrameRateText() noexcept {
    return Text(animation_composition_issue_texts::FrameRateText);
}

} // namespace rocks::editor

#include "AnimationBlendIssueTexts.h"

#include <Base/InitializerList.h>
#include <Localization/Loc.h>

namespace rocks::editor {

namespace animation_blend_issue_texts {

// ---- 블렌드와 클립의 문제 ----

constexpr TextLiteral MissingSkeletonText =
    Loc("AnimationBlendEditor.Issue.MissingSkeleton", "The blend has no skeleton.");
constexpr TextLiteral MissingClipText =
    Loc("AnimationBlendEditor.Issue.MissingClip", "The animation clip is missing.");
constexpr TextLiteral DuplicateClipText =
    Loc("AnimationBlendEditor.Issue.DuplicateClip", "The animation clip is listed more than once.");
constexpr TextLiteral ClipSkeletonText =
    Loc("AnimationBlendEditor.Issue.ClipSkeleton", "The animation clip uses a different skeleton.");
constexpr TextLiteral BaseClipText =
    Loc("AnimationBlendEditor.Issue.BaseClip",
        "The base pose clip of the additive animation is missing or uses a different skeleton.");
constexpr TextLiteral ClipRateText =
    Loc("AnimationBlendEditor.Issue.ClipRate", "The rate scale of the animation clip is zero.");
constexpr TextLiteral ClipAdditiveTypeText =
    Loc("AnimationBlendEditor.Issue.ClipAdditiveType",
        "The additive type of the animation clip differs from the other samples.");
constexpr TextLiteral ClipPlaybackText =
    Loc("AnimationBlendEditor.Issue.ClipPlayback", "The animation clip data could not be read.");
constexpr TextLiteral UnusedClipText =
    Loc("AnimationBlendEditor.Issue.UnusedClip", "An animation clip is not used by any sample.");

// ---- 축의 문제 ----

constexpr TextLiteral AxisCountText =
    Loc("AnimationBlendEditor.Issue.AxisCount", "The blend must have one or two axes.");
constexpr TextLiteral AxisRangeText =
    Loc("AnimationBlendEditor.Issue.AxisRange",
        "The minimum value of axis {Index} must be less than its maximum value.");
constexpr TextLiteral AxisGridText =
    Loc("AnimationBlendEditor.Issue.AxisGrid",
        "The number of grid divisions of axis {Index} is zero or too large.");
constexpr TextLiteral AxisSmoothingText =
    Loc("AnimationBlendEditor.Issue.AxisSmoothing", "The smoothing of axis {Index} is not valid.");

// ---- 표본의 문제 ----

constexpr TextLiteral NoSamplesText =
    Loc("AnimationBlendEditor.Issue.NoSamples", "The blend has no samples.");
constexpr TextLiteral TooManySamplesText =
    Loc("AnimationBlendEditor.Issue.TooManySamples", "The blend has more than {Limit} samples.");
constexpr TextLiteral SampleClipText =
    Loc("AnimationBlendEditor.Issue.SampleClip", "Sample {Index} has no animation clip.");
constexpr TextLiteral SamplePositionText =
    Loc("AnimationBlendEditor.Issue.SamplePosition", "Sample {Index} is outside the axis range.");
constexpr TextLiteral DuplicatePositionText =
    Loc("AnimationBlendEditor.Issue.DuplicatePosition",
        "Sample {Index} is at the same position as sample {Other}.");
constexpr TextLiteral SampleRateText =
    Loc("AnimationBlendEditor.Issue.SampleRate", "The rate scale of sample {Index} is zero.");
constexpr TextLiteral SampleFrameTimeText =
    Loc("AnimationBlendEditor.Issue.SampleFrameTime",
        "The single frame of sample {Index} is outside the animation clip.");

// ---- 보간과 완화의 문제 ----

constexpr TextLiteral DiagonalText = Loc("AnimationBlendEditor.Issue.Diagonal",
                                         "The preferred triangulation direction is not valid.");
constexpr TextLiteral RateAxisText =
    Loc("AnimationBlendEditor.Issue.RateAxis",
        "The axis that scales the animation does not exist or wraps its input.");
constexpr TextLiteral WeightSpeedText =
    Loc("AnimationBlendEditor.Issue.WeightSpeed", "The weight speed must not be negative.");
constexpr TextLiteral BoneWeightSpeedText =
    Loc("AnimationBlendEditor.Issue.BoneWeightSpeed",
        "Per bone override {Index} has no bone, repeats a bone or has a negative speed.");
constexpr TextLiteral BoneProfileText =
    Loc("AnimationBlendEditor.Issue.BoneProfile",
        "The blend profile does not exist on the skeleton or is used together with per bone "
        "overrides.");
constexpr TextLiteral BoneProfileSpeedText =
    Loc("AnimationBlendEditor.Issue.BoneProfileSpeed",
        "The blend profile weight speed is negative or is set without a blend profile.");
constexpr TextLiteral EventModeText =
    Loc("AnimationBlendEditor.Issue.EventMode", "The notify trigger mode is not valid.");

// ---- 편집을 받지 않은 까닭 ----

constexpr TextLiteral NotClipText =
    Loc("AnimationBlendEditor.Edit.NotClip", "Only animation clips can be placed in the blend.");
constexpr TextLiteral NotOpenedText =
    Loc("AnimationBlendEditor.Edit.ClipNotOpened", "The animation clip could not be opened.");
constexpr TextLiteral SamePositionText =
    Loc("AnimationBlendEditor.Edit.SamePosition", "Another sample is already at this position.");
constexpr TextLiteral NoRoomText =
    Loc("AnimationBlendEditor.Edit.NoRoom",
        "There is no room for another sample, or the position is too far outside the axis range.");
constexpr TextLiteral AxisNotReadyText = Loc("AnimationBlendEditor.Edit.AxisNotReady",
                                             "Fix the range and the grid divisions of the axis "
                                             "first.");
constexpr TextLiteral ReadOnlyText =
    Loc("AnimationBlendEditor.Edit.ReadOnly", "The animation blend is read-only.");
constexpr TextLiteral BusyText =
    Loc("AnimationBlendEditor.Edit.Busy", "Finish the current edit first.");
constexpr TextLiteral FailedText =
    Loc("AnimationBlendEditor.Edit.Failed", "The animation blend could not be changed.");

// ---- 클립을 재지 못한 까닭 ----

constexpr TextLiteral TooFewFramesText =
    Loc("AnimationBlendEditor.Measure.TooFewFrames",
        "The animation clip has a single frame, so its motion cannot be measured.");
constexpr TextLiteral MissingBoneText =
    Loc("AnimationBlendEditor.Measure.MissingBone",
        "The bone or socket to analyze does not exist on the skeleton.");
constexpr TextLiteral AnalysisSettingsText = Loc(
    "AnimationBlendEditor.Measure.Settings", "The analysis settings of the axis are not valid.");
constexpr TextLiteral MeasureFailedText =
    Loc("AnimationBlendEditor.Measure.Failed", "The animation clip could not be analyzed.");

Text WithIndex(const TextLiteral& text, const AnimationBlendDiagnostic& issue) noexcept {
    return text.Format({{"Index", issue.index}});
}

} // namespace animation_blend_issue_texts

Text AnimationBlendIssueText(const AnimationBlendDiagnostic& issue) noexcept {
    using namespace animation_blend_issue_texts;
    switch (issue.issue) {
    case AnimationBlendIssue::None:
        return Text();
    case AnimationBlendIssue::MissingSkeleton:
        return Text(MissingSkeletonText);
    case AnimationBlendIssue::MissingClip:
        return Text(MissingClipText);
    case AnimationBlendIssue::DuplicateClip:
        return Text(DuplicateClipText);
    case AnimationBlendIssue::ClipSkeleton:
        return Text(ClipSkeletonText);
    case AnimationBlendIssue::BaseClip:
        return Text(BaseClipText);
    case AnimationBlendIssue::ClipRate:
        return Text(ClipRateText);
    case AnimationBlendIssue::ClipAdditiveType:
        return Text(ClipAdditiveTypeText);
    case AnimationBlendIssue::ClipPlayback:
        return Text(ClipPlaybackText);
    case AnimationBlendIssue::AxisCount:
        return Text(AxisCountText);
    case AnimationBlendIssue::AxisRange:
        return WithIndex(AxisRangeText, issue);
    case AnimationBlendIssue::AxisGrid:
        return WithIndex(AxisGridText, issue);
    case AnimationBlendIssue::AxisSmoothing:
        return WithIndex(AxisSmoothingText, issue);
    case AnimationBlendIssue::NoSamples:
        return Text(NoSamplesText);
    case AnimationBlendIssue::TooManySamples:
        return TooManySamplesText.Format({{"Limit", AnimationBlendMaxSamples}});
    case AnimationBlendIssue::SampleClip:
        return WithIndex(SampleClipText, issue);
    case AnimationBlendIssue::SamplePosition:
        return WithIndex(SamplePositionText, issue);
    case AnimationBlendIssue::DuplicatePosition:
        return DuplicatePositionText.Format({{"Index", issue.index}, {"Other", issue.related}});
    case AnimationBlendIssue::SampleRate:
        return WithIndex(SampleRateText, issue);
    case AnimationBlendIssue::SampleFrameTime:
        return WithIndex(SampleFrameTimeText, issue);
    case AnimationBlendIssue::UnusedClip:
        return Text(UnusedClipText);
    case AnimationBlendIssue::Diagonal:
        return Text(DiagonalText);
    case AnimationBlendIssue::RateAxis:
        return Text(RateAxisText);
    case AnimationBlendIssue::WeightSpeed:
        return Text(WeightSpeedText);
    case AnimationBlendIssue::BoneWeightSpeed:
        return WithIndex(BoneWeightSpeedText, issue);
    case AnimationBlendIssue::BoneProfile:
        return Text(BoneProfileText);
    case AnimationBlendIssue::BoneProfileSpeed:
        return Text(BoneProfileSpeedText);
    case AnimationBlendIssue::EventMode:
        return Text(EventModeText);
    }

    return Text(FailedText);
}

Text AnimationBlendClipProblemText(AnimationBlendClipProblem problem) noexcept {
    using namespace animation_blend_issue_texts;
    switch (problem) {
    case AnimationBlendClipProblem::None:
        return Text();
    case AnimationBlendClipProblem::NotClip:
        return Text(NotClipText);
    case AnimationBlendClipProblem::OtherSkeleton:
        return Text(ClipSkeletonText);
    case AnimationBlendClipProblem::BaseClip:
        return Text(BaseClipText);
    case AnimationBlendClipProblem::Rate:
        return Text(ClipRateText);
    }

    return Text(FailedText);
}

Text AnimationBlendClipNotOpenedText() noexcept {
    return Text(animation_blend_issue_texts::NotOpenedText);
}

Text AnimationBlendEditErrorText(ErrorCode error) noexcept {
    using namespace animation_blend_issue_texts;
    switch (error) {
    case ErrorCode::None:
        return Text();
    case ErrorCode::AlreadyExists:
        return Text(SamePositionText);
    case ErrorCode::TypeMismatch:
        return Text(ClipAdditiveTypeText);
    case ErrorCode::CapacityExceeded:
        return Text(NoRoomText);
    case ErrorCode::NotReady:
        return Text(AxisNotReadyText);
    case ErrorCode::PermissionDenied:
        return Text(ReadOnlyText);
    case ErrorCode::Busy:
        return Text(BusyText);
    default:
        return Text(FailedText);
    }
}

Text AnimationBlendMeasureErrorText(ErrorCode error) noexcept {
    using namespace animation_blend_issue_texts;
    switch (error) {
    case ErrorCode::None:
        return Text();
    case ErrorCode::NotReady:
        return Text(TooFewFramesText);
    case ErrorCode::NotFound:
        return Text(MissingBoneText);
    case ErrorCode::InvalidArgument:
        return Text(AnalysisSettingsText);
    default:
        return Text(MeasureFailedText);
    }
}

} // namespace rocks::editor

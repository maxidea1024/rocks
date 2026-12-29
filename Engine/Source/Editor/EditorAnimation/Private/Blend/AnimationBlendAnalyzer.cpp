#include "AnimationBlendAnalyzer.h"

#include "../EditorAnimationLog.h"
#include "AnimationBlendEdits.h"
#include "AnimationBlendIssueTexts.h"
#include "AnimationBlendMeasurements.h"

#include <Animation/Blend/AnimationBlend.h>
#include <AnimationTools/AnimationBlendDraft.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>

namespace rocks::editor {

namespace animation_blend_analyzer {

constexpr StringView MoveTitle = "Move Sample to Analyzed Position";
constexpr StringView DuplicateTitle = "Duplicate Sample";
constexpr StringView AnalyzeTitle = "Analyze Samples";

constexpr TextLiteral NotMeasuredText =
    Loc("AnimationBlendEditor.Analysis.SamplesNotMeasured",
        "{Count, plural, one {# sample} other {# samples}} could not be analyzed. {Reason}");

} // namespace animation_blend_analyzer

void AnimationBlendAnalyzer::Release() noexcept {
    // onNotice를 실행하는 중일 수 있어 비우기만 한다.
    args_.onNotice.Unbind();
    args_.edits = nullptr;
    args_.measurements = nullptr;
}

bool AnimationBlendAnalyzer::UsesAnalysis(uint32 axis) const noexcept {
    return args_.edits != nullptr && axis < args_.edits->Axes().Size() &&
           args_.measurements->UsesAnalysis(axis);
}

bool AnimationBlendAnalyzer::UsesAnalysis() const noexcept {
    bool isUsed = false;
    for (uint32 axis = 0; axis < AnimationBlendMaxAxes; ++axis) {
        isUsed = isUsed || UsesAnalysis(axis);
    }

    return isUsed;
}

Result<float> AnimationBlendAnalyzer::Measure(uint32 sample, uint32 axis) const noexcept {
    using Measured = Result<float>;
    if (args_.edits == nullptr) {
        return Measured::Failure(ErrorCode::NotReady);
    }

    const Span<const AnimationBlendSample> samples = args_.edits->Samples();
    if (sample >= samples.Size()) {
        return Measured::Failure(ErrorCode::InvalidArgument);
    }

    const float rateScale = samples[sample].rateScale;
    // 블렌드가 열려 있으면 그 클립도 열려 있다.
    const auto clip = args_.edits->OpenClip(args_.edits->SampleClip(sample));
    return clip ? args_.measurements->Measure(clip.Value(), axis, rateScale)
                : Measured::Failure(clip.Error());
}

Result<AnimationBlendSampleMove>
AnimationBlendAnalyzer::Plan(uint32 sample, const Optional<uint32>& onlyAxis) const noexcept {
    using Planned = Result<AnimationBlendSampleMove>;
    AnimationBlendSampleMove move{.sample = sample, .movesX = false, .movesY = false};
    for (uint32 axis = 0; axis < AnimationBlendMaxAxes; ++axis) {
        if ((onlyAxis && *onlyAxis != axis) || !UsesAnalysis(axis)) {
            continue;
        }

        const auto measured = Measure(sample, axis);
        if (!measured) {
            return Planned::Failure(measured.Error());
        }

        (axis == 0 ? move.position.x : move.position.y) = measured.Value();
        (axis == 0 ? move.movesX : move.movesY) = true;
    }

    return move.movesX || move.movesY ? Planned::Success(move)
                                      : Planned::Failure(ErrorCode::NotReady);
}

bool AnimationBlendAnalyzer::WouldMove(uint32 sample,
                                       const Optional<uint32>& onlyAxis) const noexcept {
    const auto move = Plan(sample, onlyAxis);
    if (!move || !args_.edits->CanEdit()) {
        return false;
    }

    const Vec2 before = args_.edits->Samples()[sample].position;
    Vec2 after = before;
    const auto tried = args_.edits->TryEdit(
        AnimationBlendDraftEdit::CreateLambda([&](AnimationBlendDraft& draft) noexcept {
            auto done = draft.MoveSamples(Span<const AnimationBlendSampleMove>(&move.Value(), 1));
            done = done ? draft.Finish() : Move(done);
            after = done ? draft.Samples()[sample].position : after;
            return done;
        }));
    // 묶음이 열려 있으면(끄는 중) 잠깐 꺼진다.
    return tried ? after.x != before.x || after.y != before.y : tried.Error() != ErrorCode::Busy;
}

ErrorCode AnimationBlendAnalyzer::FailMeasure(ErrorCode error) noexcept {
    Log::Warning(LogEditorAnimation, "The blend sample could not be analyzed: {Error}",
                 ErrorCodeName(error));
    args_.onNotice.ExecuteIfBound(AnimationBlendMeasureErrorText(error));
    return error;
}

Result<void> AnimationBlendAnalyzer::MoveSample(uint32 sample,
                                                const Optional<uint32>& onlyAxis) noexcept {
    const auto move = Plan(sample, onlyAxis);
    if (!move) {
        return Result<void>::Failure(FailMeasure(move.Error()));
    }

    return args_.edits->Edit(
        animation_blend_analyzer::MoveTitle,
        AnimationBlendDraftEdit::CreateLambda([&](AnimationBlendDraft& draft) noexcept {
            return draft.MoveSamples(Span<const AnimationBlendSampleMove>(&move.Value(), 1));
        }));
}

Result<uint32> AnimationBlendAnalyzer::Duplicate(uint32 sample) noexcept {
    using Duplicated = Result<uint32>;
    const auto move = Plan(sample, {});
    if (!move) {
        return Duplicated::Failure(FailMeasure(move.Error()));
    }

    uint32 number = 0;
    const auto done = args_.edits->Edit(
        animation_blend_analyzer::DuplicateTitle,
        AnimationBlendDraftEdit::CreateLambda([&](AnimationBlendDraft& draft) noexcept {
            if (sample >= draft.Samples().Size() ||
                draft.Samples()[sample].clip >= draft.Clips().Size()) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            AnimationBlendSample copy = draft.Samples()[sample];
            const AnimationBlendDraftClip clip = draft.Clips()[copy.clip];
            copy.position.x = move.Value().movesX ? move.Value().position.x : copy.position.x;
            copy.position.y = move.Value().movesY ? move.Value().position.y : copy.position.y;
            const auto added = draft.AddSample(copy, clip);
            number = added ? added.Value() : 0;
            return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
        }));
    return done ? Duplicated::Success(number) : Duplicated::Failure(done.Error());
}

Result<void> AnimationBlendAnalyzer::AnalyzeSamples() noexcept {
    using namespace animation_blend_analyzer;
    if (!UsesAnalysis()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 다른 곳에서 바꾼 값을 먼저 읽는다. 재는 동안 표본의 번호가 바뀌지 않는다.
    (void)args_.edits->Revision();
    Array<AnimationBlendSampleMove> moves(args_.edits->GetAllocator());
    uint32 unmeasured = 0;
    ErrorCode firstError = ErrorCode::None;
    const uint32 count = static_cast<uint32>(args_.edits->Samples().Size());
    for (uint32 sample = 0; sample < count; ++sample) {
        if (!args_.edits->Samples()[sample].includeInAnalyzeAll) {
            continue;
        }

        const auto move = Plan(sample, {});
        if (!move) {
            firstError = unmeasured == 0 ? move.Error() : firstError;
            ++unmeasured;
        } else if (auto added = moves.TryPushBack(move.Value()); !added) {
            return added;
        }
    }

    auto done = moves.IsEmpty() ? Result<void>::Success()
                                : args_.edits->Edit(AnalyzeTitle,
                                                    AnimationBlendDraftEdit::CreateLambda(
                                                        [&](AnimationBlendDraft& draft) noexcept {
                                                            return draft.MoveSamples(moves.View());
                                                        }));
    if (unmeasured > 0) {
        Log::Warning(LogEditorAnimation, "{Count} blend samples could not be analyzed: {Error}",
                     unmeasured, ErrorCodeName(firstError));
        args_.onNotice.ExecuteIfBound(NotMeasuredText.Format(
            {{"Count", unmeasured}, {"Reason", AnimationBlendMeasureErrorText(firstError)}}));
    }

    return done;
}

} // namespace rocks::editor

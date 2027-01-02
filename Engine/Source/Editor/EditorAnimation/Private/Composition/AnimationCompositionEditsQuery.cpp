#include "../AssetName.h"
#include "../AssetObject.h"
#include "AnimationCompositionEdits.h"

#include <Animation/Composition/AnimationCompositionValidation.h>
#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <Object/ObjectRegistry.h>

// 컴포지션 편집 클래스에서 문제, 이름, 번호를 찾는 곳이다(Docs/Design/AnimationComposition
// 13.14.3절).
namespace rocks::editor {

namespace animation_composition_edits_query {

// frame rate 둘의 비가 정수인지 볼 때의 허용 오차다. 29.97(30000/1001)과 59.94도 맞는 것으로
// 본다.
constexpr double RateTolerance = 1.0e-3;

// 진단의 번호가 클립의 번호이고 그 클립을 쓰는 세그먼트가 무효인지다. 겹치거나 쓰지 않는 클립은
// 세그먼트의 잘못이 아니다. 다음 편집이 정리한다.
bool IsClipIssue(AnimationCompositionIssue issue) noexcept {
    return issue == AnimationCompositionIssue::MissingClip ||
           issue == AnimationCompositionIssue::ClipSkeleton ||
           issue == AnimationCompositionIssue::BaseClip ||
           issue == AnimationCompositionIssue::ClipPlayback;
}

// count개 가운데 번호가 number인 것의 자리다. numberAt은 자리의 번호를 준다.
template <class NumberAt>
Optional<uint32> FindNumber(usize count, uint32 number, NumberAt&& numberAt) noexcept {
    for (uint32 index = 0; index < count; ++index) {
        if (numberAt(index) == number) {
            return Optional<uint32>(index);
        }
    }

    return {};
}

} // namespace animation_composition_edits_query

// ---- 문제 ----

uint32 AnimationCompositionEdits::IssueClip(uint32 clip) const noexcept {
    const Span<const AnimationCompositionDraftClip> clips = Draft().Clips();
    if (clip >= clips.Size() || clips[clip].asset.IsNull()) {
        return clip;
    }

    for (uint32 index = 0; index < clip; ++index) {
        if (clips[index].asset == clips[clip].asset) {
            return index;
        }
    }

    return clip;
}

AnimationCompositionEdits::SegmentKey
AnimationCompositionEdits::KeyOf(uint32 track, uint32 segment,
                                 const AnimationCompositionSegment& value) const noexcept {
    return {.number = SegmentNumber(track, segment),
            .clip = IssueClip(value.clip),
            .source = ParentClip(track, segment)};
}

bool AnimationCompositionEdits::IsSegmentProblem(const AnimationCompositionProblem& problem,
                                                 const SegmentKey& key) const noexcept {
    if (problem.kind != AnimationTimelineItemKind::None) {
        return problem.kind == AnimationTimelineItemKind::Segment && problem.number == key.number;
    }

    const uint32 index = problem.diagnostic.index;
    if (problem.diagnostic.issue == AnimationCompositionIssue::Substitution) {
        // 그 바꾸기를 쓰려던 세그먼트다.
        const auto items = parent_.Substitutions();
        return !key.source.IsNull() && index < items.Size() && items[index].source == key.source;
    }

    return animation_composition_edits_query::IsClipIssue(problem.diagnostic.issue) &&
           index == key.clip;
}

const AnimationCompositionDiagnostic*
AnimationCompositionEdits::FindIssue(AnimationTimelineItemKind kind, uint32 number) const noexcept {
    for (const AnimationCompositionProblem& problem : problems_) {
        if (problem.kind == kind && problem.number == number) {
            return &problem.diagnostic;
        }
    }

    return nullptr;
}

const AnimationCompositionDiagnostic*
AnimationCompositionEdits::FindTrackIssue(uint32 track) const noexcept {
    return FindIssue(AnimationTimelineItemKind::Track, TrackNumber(track));
}

const AnimationCompositionDiagnostic*
AnimationCompositionEdits::FindSectionIssue(uint32 section) const noexcept {
    return FindIssue(AnimationTimelineItemKind::Section, SectionNumber(section));
}

const AnimationCompositionDiagnostic*
AnimationCompositionEdits::FindEventIssue(uint32 event) const noexcept {
    return FindIssue(AnimationTimelineItemKind::Event, EventNumber(event));
}

const AnimationCompositionDiagnostic*
AnimationCompositionEdits::FindCurveIssue(uint32 curve) const noexcept {
    return FindIssue(AnimationTimelineItemKind::Curve, CurveNumber(curve));
}

const AnimationCompositionDiagnostic*
AnimationCompositionEdits::FindSegmentIssue(uint32 track, uint32 segment) const noexcept {
    const AnimationCompositionSegment* const value = Draft().FindSegmentValue(track, segment);
    if (value == nullptr) {
        return nullptr;
    }

    const SegmentKey key = KeyOf(track, segment, *value);
    for (const AnimationCompositionProblem& problem : problems_) {
        if (IsSegmentProblem(problem, key)) {
            return &problem.diagnostic;
        }
    }

    return nullptr;
}

bool AnimationCompositionEdits::IsProblemOf(const AnimationCompositionProblem& problem,
                                            uint32 track, uint32 segment) const noexcept {
    const AnimationCompositionSegment* const value = Draft().FindSegmentValue(track, segment);
    return value != nullptr && IsSegmentProblem(problem, KeyOf(track, segment, *value));
}

AnimationCompositionSegmentState
AnimationCompositionEdits::SegmentState(uint32 track, uint32 segment) const noexcept {
    using State = AnimationCompositionSegmentState;
    const AnimationCompositionSegment* const value = Draft().FindSegmentValue(track, segment);
    if (value == nullptr) {
        return State::Broken;
    }

    const SegmentKey key = KeyOf(track, segment, *value);
    // 뒤집혔거나 음수인 구간은 클립을 되돌려도 고쳐지지 않는다.
    const bool isOrdered = value->clipStartTime >= 0.0f &&
                           value->clipStartTime < value->clipEndTime &&
                           math::IsFinite(value->clipEndTime);
    State state = State::Ready;
    for (const AnimationCompositionProblem& problem : problems_) {
        if (!IsSegmentProblem(problem, key)) {
            continue;
        }

        if (problem.diagnostic.issue != AnimationCompositionIssue::SegmentRange || !isOrdered) {
            return State::Broken;
        }

        state = State::TooLong;
    }

    return state;
}

bool AnimationCompositionEdits::IsShortTrack(uint32 track) const noexcept {
    const AnimationCompositionDraft& draft = Draft();
    const auto lengthOf = [&](uint32 index) noexcept {
        const uint32 count = draft.SegmentCount(index);
        return count > 0
                   ? draft.SegmentStart(index, count - 1) + draft.SegmentLength(index, count - 1)
                   : 0.0;
    };
    for (uint32 index = 0; index < draft.TrackCount(); ++index) {
        for (uint32 segment = 0; segment < draft.SegmentCount(index); ++segment) {
            if (SegmentState(index, segment) == AnimationCompositionSegmentState::Broken) {
                return false;
            }
        }
    }

    return draft.SegmentCount(track) > 0 &&
           lengthOf(track) < draft.Length() - AnimationCompositionTimeTolerance;
}

bool AnimationCompositionEdits::HasUnevenFrameRates() const noexcept {
    const double fastest = rate_.AsDecimal();
    for (const double rate : frameRates_) {
        const double times = rate > 0.0 ? fastest / rate : 1.0;
        if (math::Abs(times - math::Floor(times + 0.5)) >
            animation_composition_edits_query::RateTolerance) {
            return true;
        }
    }

    return false;
}

// ---- 이름 ----

AssetId AnimationCompositionEdits::Asset() const noexcept {
    if (args_.packages == nullptr) {
        return {};
    }

    const auto asset = AssetOfObject(*args_.packages, args_.composition);
    return asset ? asset.Value() : AssetId{};
}

NamePool* AnimationCompositionEdits::Names() const noexcept {
    return args_.packages != nullptr ? args_.packages->Registry().Names() : nullptr;
}

Text AnimationCompositionEdits::NameText(Name name) const noexcept {
    return args_.packages != nullptr ? ReadNameText(*args_.packages, name) : Text();
}

AssetId AnimationCompositionEdits::SegmentClip(uint32 track, uint32 segment) const noexcept {
    const AnimationCompositionSegment* const value = Draft().FindSegmentValue(track, segment);
    const Span<const AnimationCompositionDraftClip> clips = Draft().Clips();
    return value != nullptr && value->clip < clips.Size() ? clips[value->clip].asset : AssetId{};
}

Text AnimationCompositionEdits::SegmentName(uint32 track, uint32 segment) const noexcept {
    return ClipName(SegmentClip(track, segment));
}

Text AnimationCompositionEdits::ClipName(AssetId clip) const noexcept {
    String name(allocator_);
    return args_.packages != nullptr && !clip.IsNull() &&
                   ReadAssetName(*args_.packages, clip, name, allocator_)
               ? Text::FromValue(name.View())
               : Text();
}

Text AnimationCompositionEdits::SlotGroupName(Name slot) const noexcept {
    Text group;
    const NamePool* const names =
        args_.packages != nullptr ? args_.packages->Registry().Names() : nullptr;
    if (names == nullptr || skeleton_.IsNull()) {
        return group;
    }

    // 스켈레톤이 풀리지 않으면 비어 있다. 문제로 보인다. 멤버 Skeleton()이 타입을 가린다.
    (void)ReadObject<rocks::Skeleton>(
        args_.packages->Registry(), args_.packages->Access(), skeleton_,
        [&](const rocks::Skeleton& skeleton) noexcept {
            const auto found = FindAnimationSlotGroup(skeleton, *names, slot);
            if (found) {
                group = found.Value() < skeleton.slotGroups.Size()
                            ? NameText(skeleton.slotGroups[found.Value()].name)
                            : Text::FromValue(DefaultAnimationSlotGroupName);
            }

            return Result<void>::Success();
        });
    return group;
}

// ---- 클립 ----

Optional<AdditiveType>
AnimationCompositionEdits::TrackAdditiveType(uint32 track,
                                             const Optional<uint32>& without) const noexcept {
    // 검증과 같이 값을 아는 첫 세그먼트가 정한다.
    for (uint32 index = 0; index < read_.SegmentCount(track); ++index) {
        const uint32 clip = read_.FindSegmentValue(track, index)->clip;
        if (!(without == Optional<uint32>(index)) && clip < additiveTypes_.Size() &&
            additiveTypes_[clip].HasValue()) {
            return additiveTypes_[clip];
        }
    }

    return {};
}

// ---- 번호 ----

uint32 AnimationCompositionEdits::TrackNumber(uint32 track) const noexcept {
    return numbers_.TrackNumber(Draft().TrackId(track));
}

uint32 AnimationCompositionEdits::SegmentNumber(uint32 track, uint32 segment) const noexcept {
    return numbers_.SegmentNumber(Draft().SegmentId(track, segment));
}

uint32 AnimationCompositionEdits::SectionNumber(uint32 section) const noexcept {
    return numbers_.SectionNumber(Draft().SectionId(section));
}

uint32 AnimationCompositionEdits::EventNumber(uint32 event) const noexcept {
    return numbers_.EventNumber(Draft().Events().EventId(event));
}

uint32 AnimationCompositionEdits::EventTrackNumber(uint32 track) const noexcept {
    return numbers_.EventTrackNumber(Draft().Events().TrackId(track));
}

uint32 AnimationCompositionEdits::CurveNumber(uint32 curve) const noexcept {
    return numbers_.CurveNumber(Draft().Curves().CurveId(curve));
}

Optional<uint32> AnimationCompositionEdits::FindTrack(uint32 number) const noexcept {
    return animation_composition_edits_query::FindNumber(
        Draft().TrackCount(), number, [&](uint32 at) noexcept { return TrackNumber(at); });
}

Optional<AnimationCompositionSegmentIndex>
AnimationCompositionEdits::FindSegmentIn(const AnimationCompositionDraft& draft,
                                         uint32 number) const noexcept {
    for (uint32 track = 0; track < draft.TrackCount(); ++track) {
        const uint32 count = draft.SegmentCount(track);
        for (uint32 index = 0; index < count; ++index) {
            if (numbers_.SegmentNumber(draft.SegmentId(track, index)) == number) {
                return AnimationCompositionSegmentIndex{track, index};
            }
        }
    }

    return {};
}

Optional<uint32> AnimationCompositionEdits::FindSectionIn(const AnimationCompositionDraft& draft,
                                                          uint32 number) const noexcept {
    return animation_composition_edits_query::FindNumber(
        draft.Sections().Size(), number,
        [&](uint32 at) noexcept { return numbers_.SectionNumber(draft.SectionId(at)); });
}

Optional<uint32> AnimationCompositionEdits::FindEventIn(const AnimationCompositionDraft& draft,
                                                        uint32 number) const noexcept {
    return animation_composition_edits_query::FindNumber(
        draft.Events().Events().Size(), number,
        [&](uint32 at) noexcept { return numbers_.EventNumber(draft.Events().EventId(at)); });
}

Optional<uint32> AnimationCompositionEdits::FindEventTrackIn(const AnimationCompositionDraft& draft,
                                                             uint32 number) const noexcept {
    return animation_composition_edits_query::FindNumber(
        draft.Events().Tracks().Size(), number,
        [&](uint32 at) noexcept { return numbers_.EventTrackNumber(draft.Events().TrackId(at)); });
}

Optional<uint32> AnimationCompositionEdits::FindCurveIn(const AnimationCompositionDraft& draft,
                                                        uint32 number) const noexcept {
    return animation_composition_edits_query::FindNumber(
        draft.Curves().CurveCount(), number,
        [&](uint32 at) noexcept { return numbers_.CurveNumber(draft.Curves().CurveId(at)); });
}

Optional<AnimationCompositionSegmentIndex>
AnimationCompositionEdits::FindSegment(uint32 number) const noexcept {
    return FindSegmentIn(Draft(), number);
}

Optional<uint32> AnimationCompositionEdits::FindSection(uint32 number) const noexcept {
    return FindSectionIn(Draft(), number);
}

Optional<uint32> AnimationCompositionEdits::FindEvent(uint32 number) const noexcept {
    return FindEventIn(Draft(), number);
}

Optional<uint32> AnimationCompositionEdits::FindEventTrack(uint32 number) const noexcept {
    return FindEventTrackIn(Draft(), number);
}

Optional<uint32> AnimationCompositionEdits::FindCurve(uint32 number) const noexcept {
    return FindCurveIn(Draft(), number);
}

Optional<AnimationCompositionSegmentIndex>
AnimationCompositionEdits::FindStoredSegment(uint32 number) const noexcept {
    return FindSegmentIn(Stored(), number);
}

Optional<uint32> AnimationCompositionEdits::FindStoredSection(uint32 number) const noexcept {
    return FindSectionIn(Stored(), number);
}

Optional<uint32> AnimationCompositionEdits::FindStoredEvent(uint32 number) const noexcept {
    return FindEventIn(Stored(), number);
}

Optional<uint32> AnimationCompositionEdits::FindStoredEventTrack(uint32 number) const noexcept {
    return FindEventTrackIn(Stored(), number);
}

Optional<uint32> AnimationCompositionEdits::FindStoredCurve(uint32 number) const noexcept {
    return FindCurveIn(Stored(), number);
}

} // namespace rocks::editor

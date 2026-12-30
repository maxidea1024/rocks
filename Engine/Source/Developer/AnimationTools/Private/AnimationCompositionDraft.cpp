#include <Animation/Composition/AnimationCompositionValidation.h>
#include <AnimationTools/AnimationCompositionDraft.h>
#include <Base/Compiler.h>
#include <Core/Math/MathUtility.h>

// 컴포지션 초안의 세그먼트, 트랙, 섹션 편집이다(Docs/Design/AnimationComposition 13.4절). 연결과
// 마무리는 AnimationCompositionDraftFinish.cpp에 있다.
namespace rocks {

#if ROCKS_WITH_EDITOR_DATA

namespace animation_composition_draft {

// 없는 클립을 가리키는 번호다.
constexpr uint32 MissingClip = NumericLimits<uint32>::Max();

bool Contains(Span<const uint32> indices, uint32 index) noexcept {
    for (const uint32 candidate : indices) {
        if (candidate == index) {
            return true;
        }
    }

    return false;
}

bool AllBelow(Span<const uint32> indices, usize count) noexcept {
    for (const uint32 index : indices) {
        if (index >= count) {
            return false;
        }
    }

    return true;
}

bool IsUsableName(Name name) noexcept {
    return name.IsValid() && name.kind == NameKind::Normal;
}

bool IsUsableRate(float rate) noexcept {
    return math::IsFinite(rate) && rate != 0.0f;
}

bool IsUsableClip(const AnimationCompositionDraftClip& clip) noexcept {
    return math::IsFinite(clip.length) && clip.length > 0.0 && IsUsableRate(clip.rateScale);
}

// 비교 방향 덕분에 NaN도 걸린다.
bool IsUsableRange(const AnimationCompositionSegment& value) noexcept {
    return value.clipStartTime >= 0.0f && value.clipStartTime < value.clipEndTime &&
           math::IsFinite(value.clipEndTime);
}

bool IsUsablePlayback(const AnimationCompositionSegment& value) noexcept {
    return IsUsableRate(value.playRate) && value.loopCount > 0;
}

// 두 시간이 같은지다. 유한하지 않은 값끼리는 같은 것으로 본다.
bool IsSameTime(float a, float b) noexcept {
    return a == b || (!math::IsFinite(a) && !math::IsFinite(b));
}

Result<void> InvalidArgument() noexcept {
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

} // namespace animation_composition_draft

AnimationCompositionDraft::State::State(Allocator& allocator) noexcept
    : clips(allocator), slots(allocator), trackIds(allocator), segments(allocator),
      sections(allocator), sectionIds(allocator), events(allocator), curves(allocator),
      slotTracks(allocator) {
}

Result<void> AnimationCompositionDraft::State::AddTrack(Name slot) noexcept {
    if (auto reserved = trackIds.TryEnsureCapacity(trackIds.Size() + 1); !reserved) {
        return reserved;
    }

    if (auto added = slots.TryPushBack(slot); !added) {
        return added;
    }

    return trackIds.TryPushBack(nextTrackId++);
}

Result<void>
AnimationCompositionDraft::State::AddSection(const AnimationCompositionSection& section) noexcept {
    if (auto reserved = sectionIds.TryEnsureCapacity(sectionIds.Size() + 1); !reserved) {
        return reserved;
    }

    if (auto added = sections.TryPushBack(section); !added) {
        return added;
    }

    return sectionIds.TryPushBack(nextSectionId++);
}

Result<void> AnimationCompositionDraft::State::CopyFrom(const State& other) noexcept {
    if (auto copied = clips.TryAppend(other.clips.View()); !copied) {
        return copied;
    }

    if (auto copied = slots.TryAppend(other.slots.View()); !copied) {
        return copied;
    }

    if (auto copied = trackIds.TryAppend(other.trackIds.View()); !copied) {
        return copied;
    }

    if (auto copied = segments.TryAppend(other.segments.View()); !copied) {
        return copied;
    }

    if (auto copied = sections.TryAppend(other.sections.View()); !copied) {
        return copied;
    }

    if (auto copied = sectionIds.TryAppend(other.sectionIds.View()); !copied) {
        return copied;
    }

    // slotTracks는 Finish가 새로 만든다.
    syncSlot = other.syncSlot;
    timeStretchCurve = other.timeStretchCurve;
    timeStretchCurveId = other.timeStretchCurveId;
    nextTrackId = other.nextTrackId;
    nextSegmentId = other.nextSegmentId;
    nextSectionId = other.nextSectionId;
    if (auto copied = curves.CopyFrom(other.curves); !copied) {
        return copied;
    }

    return events.CopyFrom(other.events);
}

AnimationCompositionDraft::AnimationCompositionDraft(Allocator& allocator) noexcept
    : state_(allocator) {
}

Result<void> AnimationCompositionDraft::Read(const AnimationCompositionDraftInput& input) noexcept {
    if (!math::IsFinite(input.frame) || !(input.frame > 0.0) ||
        !animation_composition_draft::IsUsableName(input.defaultSection)) {
        return animation_composition_draft::InvalidArgument();
    }

    State next(state_.clips.GetAllocator());
    if (auto copied = next.clips.TryAppend(input.clips); !copied) {
        return copied;
    }

    for (uint32 track = 0; track < input.slotTracks.Size(); ++track) {
        if (auto added = next.AddTrack(input.slotTracks[track].slot); !added) {
            return added;
        }

        for (const AnimationCompositionSegment& value : input.slotTracks[track].segments) {
            Segment segment;
            segment.value = value;
            // 없는 번호를 그대로 두면 나중에 더한 클립이 그 번호를 받는다.
            if (value.clip >= input.clips.Size()) {
                segment.value.clip = animation_composition_draft::MissingClip;
            }

            segment.track = track;
            segment.id = next.nextSegmentId++;
            if (auto added = next.segments.TryPushBack(segment); !added) {
                return added;
            }
        }
    }

    for (const AnimationCompositionSection& section : input.sections) {
        if (auto added = next.AddSection(section); !added) {
            return added;
        }
    }

    if (auto read = next.events.Read(input.events, input.eventTracks); !read) {
        return read;
    }

    if (auto read = next.curves.Read(input.curves); !read) {
        return read;
    }

    next.syncSlot = input.syncSlot;
    next.timeStretchCurve = input.timeStretchCurve;
    if (!input.timeStretchCurve.IsNone()) {
        const Optional<uint32> curve = next.curves.FindCurve(input.timeStretchCurve);
        next.timeStretchCurveId = curve ? next.curves.CurveId(*curve) : AnimationCurveDraft::NoId;
    }

    Layout(next);
    state_ = Move(next);
    frame_ = input.frame;
    defaultSection_ = input.defaultSection;
    return Result<void>::Success();
}

Result<void> AnimationCompositionDraft::CopyFrom(const AnimationCompositionDraft& other) noexcept {
    State next(state_.clips.GetAllocator());
    if (auto copied = next.CopyFrom(other.state_); !copied) {
        return copied;
    }

    state_ = Move(next);
    frame_ = other.frame_;
    defaultSection_ = other.defaultSection_;
    return Result<void>::Success();
}

usize AnimationCompositionDraft::FindSegment(uint32 track, uint32 segment) const noexcept {
    uint32 left = segment;
    for (usize index = 0; index < state_.segments.Size(); ++index) {
        if (state_.segments[index].track == track && left-- == 0) {
            return index;
        }
    }

    return state_.segments.Size();
}

const AnimationCompositionDraftClip*
AnimationCompositionDraft::ClipOf(const State& state, const Segment& segment) const noexcept {
    return segment.value.clip < state.clips.Size() ? &state.clips[segment.value.clip] : nullptr;
}

void AnimationCompositionDraft::Layout(State& state) const noexcept {
    double start = 0.0;
    for (usize index = 0; index < state.segments.Size(); ++index) {
        Segment& segment = state.segments[index];
        if (index == 0 || state.segments[index - 1].track != segment.track) {
            start = 0.0;
        }

        // 믿을 수 없는 값은 1로 보고 길이를 구한다. 그래야 문제가 있는 세그먼트도 고르고 옮길 수
        // 있다. known이 거짓이면 끝에 맞추기를 하지 않는다.
        const AnimationCompositionDraftClip* const clip = ClipOf(state, segment);
        const bool hasClip = clip != nullptr && animation_composition_draft::IsUsableClip(*clip);
        const bool hasRange = animation_composition_draft::IsUsableRange(segment.value);
        segment.known =
            hasClip && hasRange && animation_composition_draft::IsUsablePlayback(segment.value);
        AnimationCompositionSegment value = segment.value;
        if (!animation_composition_draft::IsUsableRate(value.playRate)) {
            value.playRate = 1.0f;
        }

        value.loopCount = math::Max(value.loopCount, 1u);
        segment.start = start;
        segment.length =
            hasRange ? AnimationCompositionSegmentLength(value, hasClip ? clip->rateScale : 1.0f)
                     : 0.0;
        start += segment.length;
    }
}

Result<void> AnimationCompositionDraft::MergeMoved(State& state, uint32 track,
                                                   Span<const uint32> movedIds) const noexcept {
    usize first = 0;
    while (first < state.segments.Size() && state.segments[first].track != track) {
        ++first;
    }

    usize end = first;
    while (end < state.segments.Size() && state.segments[end].track == track) {
        ++end;
    }

    Array<Segment> merged(state.segments.GetAllocator());
    if (auto reserved = merged.TryReserve(end - first); !reserved) {
        return reserved;
    }

    const auto advance = [&](usize at, bool moved) noexcept {
        while (at < end &&
               animation_composition_draft::Contains(movedIds, state.segments[at].id) != moved) {
            ++at;
        }

        return at;
    };

    // 옮긴 것과 나머지를 시작 순으로 합친다. 시작이 같으면 옮긴 것이 앞이다. 서로의 순서는
    // 그대로다.
    usize moved = advance(first, true);
    usize rest = advance(first, false);
    while (moved < end || rest < end) {
        const bool takeMoved =
            rest >= end ||
            (moved < end && state.segments[moved].start <=
                                state.segments[rest].start + AnimationCompositionTimeTolerance);
        usize& from = takeMoved ? moved : rest;
        // 자리를 이미 잡아 실패하지 않는다.
        (void)merged.TryPushBack(state.segments[from]);
        from = advance(from + 1, takeMoved);
    }

    for (usize index = 0; index < merged.Size(); ++index) {
        state.segments[first + index] = merged[index];
    }

    return Result<void>::Success();
}

Result<uint32>
AnimationCompositionDraft::AddClip(State& state,
                                   const AnimationCompositionDraftClip& clip) const noexcept {
    for (uint32 index = 0; index < state.clips.Size(); ++index) {
        if (state.clips[index].asset == clip.asset) {
            // 로드하지 못했던 클립이면 이제 길이를 안다.
            state.clips[index] = clip;
            return Result<uint32>::Success(index);
        }
    }

    const uint32 index = static_cast<uint32>(state.clips.Size());
    if (auto added = state.clips.TryPushBack(clip); !added) {
        return Result<uint32>::Failure(added.Error());
    }

    return Result<uint32>::Success(index);
}

void AnimationCompositionDraft::Accept(State&& next) noexcept {
    Layout(next);
    RelinkSections(next);
    RelinkEvents(next);
    state_ = Move(next);
}

// ---- 세그먼트 ----

Result<uint32>
AnimationCompositionDraft::InsertSegment(uint32 track, double time,
                                         const AnimationCompositionDraftClip& clip) noexcept {
    AnimationCompositionSegment value;
    value.clipEndTime = static_cast<float>(clip.length);
    return InsertSegment(track, time, clip, value);
}

Result<uint32>
AnimationCompositionDraft::InsertSegment(uint32 track, double time,
                                         const AnimationCompositionDraftClip& clip,
                                         const AnimationCompositionSegment& value) noexcept {
    if (track >= state_.slots.Size() || !math::IsFinite(time) || clip.asset.IsNull() ||
        !animation_composition_draft::IsUsableClip(clip) ||
        !animation_composition_draft::IsUsableRange(value) ||
        !animation_composition_draft::IsUsablePlayback(value)) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    State next(state_.clips.GetAllocator());
    if (auto copied = next.CopyFrom(state_); !copied) {
        return Result<uint32>::Failure(copied.Error());
    }

    auto clipIndex = AddClip(next, clip);
    if (!clipIndex) {
        return clipIndex;
    }

    Segment segment;
    segment.value = value;
    segment.value.clip = clipIndex.Value();
    segment.track = track;
    segment.id = next.nextSegmentId++;
    segment.start = time;
    // 그 트랙의 끝에 넣고 시작 순으로 합친다.
    usize at = 0;
    while (at < next.segments.Size() && next.segments[at].track <= track) {
        ++at;
    }

    if (auto inserted = next.segments.TryInsert(segment, at); !inserted) {
        return Result<uint32>::Failure(inserted.Error());
    }

    if (auto merged = MergeMoved(next, track, Span<const uint32>(&segment.id, 1)); !merged) {
        return Result<uint32>::Failure(merged.Error());
    }

    uint32 number = 0;
    for (const Segment& candidate : next.segments) {
        if (candidate.id == segment.id) {
            break;
        }

        number += candidate.track == track ? 1u : 0u;
    }

    Accept(Move(next));
    return Result<uint32>::Success(number);
}

Result<void> AnimationCompositionDraft::MoveSegments(uint32 track, Span<const uint32> segments,
                                                     double offset) noexcept {
    if (!animation_composition_draft::AllBelow(segments, SegmentCount(track)) ||
        track >= state_.slots.Size() || !math::IsFinite(offset)) {
        return animation_composition_draft::InvalidArgument();
    }

    // 길이가 0인 세그먼트가 있으면 옮기지 않아도 시작이 같은 것의 순서가 바뀐다.
    if (offset == 0.0) {
        return Result<void>::Success();
    }

    State next(state_.clips.GetAllocator());
    if (auto copied = next.CopyFrom(state_); !copied) {
        return copied;
    }

    Array<uint32> ids(state_.clips.GetAllocator());
    uint32 number = 0;
    for (Segment& segment : next.segments) {
        if (segment.track != track) {
            continue;
        }

        if (animation_composition_draft::Contains(segments, number++)) {
            segment.start += offset;
            if (auto added = ids.TryPushBack(segment.id); !added) {
                return added;
            }
        }
    }

    if (auto merged = MergeMoved(next, track, ids.View()); !merged) {
        return merged;
    }

    Accept(Move(next));
    return Result<void>::Success();
}

bool AnimationCompositionDraft::CanTrim(usize at) const noexcept {
    const Segment& segment = state_.segments[at];
    return segment.known &&
           static_cast<double>(segment.value.clipStartTime) < ClipOf(state_, segment)->length;
}

Result<void> AnimationCompositionDraft::TrimSegment(uint32 track, uint32 segment,
                                                    AnimationCompositionSegmentEdge edge,
                                                    double offset) noexcept {
    const usize at = FindSegment(track, segment);
    if (at >= state_.segments.Size() || !math::IsFinite(offset)) {
        return animation_composition_draft::InvalidArgument();
    }

    if (!CanTrim(at)) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    State next(state_.clips.GetAllocator());
    if (auto copied = next.CopyFrom(state_); !copied) {
        return copied;
    }

    AnimationCompositionSegment& value = next.segments[at].value;
    const AnimationCompositionDraftClip& clip = next.clips[value.clip];
    const double rate = static_cast<double>(clip.rateScale) * static_cast<double>(value.playRate);
    // 타임라인 1초가 클립에서 쓰는 구간의 몇 초인지다.
    const double scale = math::Abs(rate) / static_cast<double>(value.loopCount);
    const double start = value.clipStartTime;
    const double end = value.clipEndTime;
    const double shortest = math::Min(frame_ * scale, end - start);
    const bool isFront = edge == AnimationCompositionSegmentEdge::Front;
    // 앞 끝을 오른쪽으로 끌면 짧아지고 뒤 끝을 오른쪽으로 끌면 길어진다.
    const double range = end - start + (isFront ? -offset : offset) * scale;
    // 끝이 이미 클립 밖이면 시작이 그쪽으로 따라 나가지 않게 한다. 자른 끝은 클립 안이다.
    float newStart = value.clipStartTime;
    float newEnd = value.clipEndTime;
    if (isFront == (rate > 0.0)) {
        const double last = math::Min(end, clip.length) - shortest;
        newStart = static_cast<float>(math::Max(math::Min(end - range, last), 0.0));
    } else {
        newEnd =
            static_cast<float>(math::Min(math::Max(start + range, start + shortest), clip.length));
    }

    // 구간이 float 한 칸보다 짧아지면 더 자르지 않는다.
    if (newStart < newEnd) {
        value.clipStartTime = newStart;
        value.clipEndTime = newEnd;
    }

    Accept(Move(next));
    return Result<void>::Success();
}

Result<void> AnimationCompositionDraft::ResetSegmentLength(uint32 track, uint32 segment) noexcept {
    const usize at = FindSegment(track, segment);
    if (at >= state_.segments.Size()) {
        return animation_composition_draft::InvalidArgument();
    }

    const AnimationCompositionDraftClip* const clip = ClipOf(state_, state_.segments[at]);
    if (clip == nullptr || !animation_composition_draft::IsUsableClip(*clip)) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    State next(state_.clips.GetAllocator());
    if (auto copied = next.CopyFrom(state_); !copied) {
        return copied;
    }

    next.segments[at].value.clipStartTime = 0.0f;
    next.segments[at].value.clipEndTime = static_cast<float>(clip->length);
    Accept(Move(next));
    return Result<void>::Success();
}

Result<void>
AnimationCompositionDraft::SetSegment(uint32 track, uint32 segment,
                                      const AnimationCompositionSegment& value) noexcept {
    using namespace animation_composition_draft;
    const usize at = FindSegment(track, segment);
    if (at >= state_.segments.Size()) {
        return InvalidArgument();
    }

    // 바꾼 칸만 본다. 여러 칸이 틀린 세그먼트도 한 칸씩 고칠 수 있어야 한다.
    const AnimationCompositionSegment& current = state_.segments[at].value;
    const bool isRateUsable =
        IsSameTime(value.playRate, current.playRate) || IsUsableRate(value.playRate);
    const bool isLoopUsable = value.loopCount == current.loopCount || value.loopCount > 0;
    if (!isRateUsable || !isLoopUsable) {
        return InvalidArgument();
    }

    const bool movesStart = !IsSameTime(value.clipStartTime, current.clipStartTime);
    const bool movesEnd = !IsSameTime(value.clipEndTime, current.clipEndTime);
    const AnimationCompositionDraftClip* const clipOfSegment = ClipOf(state_, state_.segments[at]);
    const double limit = clipOfSegment != nullptr && IsUsableClip(*clipOfSegment)
                             ? clipOfSegment->length + AnimationCompositionTimeTolerance
                             : NumericLimits<double>::Max();
    const auto isInside = [&](float time) noexcept {
        return math::IsFinite(time) && time >= 0.0f && static_cast<double>(time) <= limit;
    };
    // 이미 뒤집힌 구간은 한쪽씩 고치는 중일 수 있다.
    const bool needsOrder = (movesStart && movesEnd) || IsUsableRange(current);
    if ((movesStart && !isInside(value.clipStartTime)) ||
        (movesEnd && !isInside(value.clipEndTime)) ||
        ((movesStart || movesEnd) && needsOrder && !IsUsableRange(value))) {
        return InvalidArgument();
    }

    State next(state_.clips.GetAllocator());
    if (auto copied = next.CopyFrom(state_); !copied) {
        return copied;
    }

    const uint32 clip = next.segments[at].value.clip;
    next.segments[at].value = value;
    next.segments[at].value.clip = clip;
    Accept(Move(next));
    return Result<void>::Success();
}

Result<void>
AnimationCompositionDraft::ReplaceSegmentClip(uint32 track, uint32 segment,
                                              const AnimationCompositionDraftClip& clip) noexcept {
    const usize at = FindSegment(track, segment);
    if (at >= state_.segments.Size() || clip.asset.IsNull() ||
        !animation_composition_draft::IsUsableClip(clip)) {
        return animation_composition_draft::InvalidArgument();
    }

    const AnimationCompositionDraftClip* const old = ClipOf(state_, state_.segments[at]);
    const AnimationCompositionSegment& current = state_.segments[at].value;
    const bool wasWhole =
        old != nullptr && animation_composition_draft::IsUsableClip(*old) &&
        static_cast<double>(current.clipStartTime) <= AnimationCompositionTimeTolerance &&
        static_cast<double>(current.clipEndTime) >= old->length - AnimationCompositionTimeTolerance;

    State next(state_.clips.GetAllocator());
    if (auto copied = next.CopyFrom(state_); !copied) {
        return copied;
    }

    auto clipIndex = AddClip(next, clip);
    if (!clipIndex) {
        return Result<void>::Failure(clipIndex.Error());
    }

    AnimationCompositionSegment& value = next.segments[at].value;
    value.clip = clipIndex.Value();
    const float length = static_cast<float>(clip.length);
    value.clipEndTime = math::Min(value.clipEndTime, length);
    if (wasWhole || !animation_composition_draft::IsUsableRange(value)) {
        value.clipStartTime = 0.0f;
        value.clipEndTime = length;
    }

    Accept(Move(next));
    return Result<void>::Success();
}

Result<void> AnimationCompositionDraft::RemoveSegments(
    Span<const AnimationCompositionSegmentIndex> segments) noexcept {
    for (const AnimationCompositionSegmentIndex& index : segments) {
        if (FindSegment(index.track, index.segment) >= state_.segments.Size()) {
            return animation_composition_draft::InvalidArgument();
        }
    }

    State next(state_.clips.GetAllocator());
    if (auto copied = next.CopyFrom(state_); !copied) {
        return copied;
    }

    usize kept = 0;
    uint32 number = 0;
    for (usize at = 0; at < state_.segments.Size(); ++at) {
        const Segment& segment = state_.segments[at];
        number = at == 0 || state_.segments[at - 1].track != segment.track ? 0 : number + 1;
        const AnimationCompositionSegmentIndex index{segment.track, number};
        bool isRemoved = false;
        for (const AnimationCompositionSegmentIndex& candidate : segments) {
            isRemoved = isRemoved || candidate == index;
        }

        if (!isRemoved) {
            next.segments[kept++] = segment;
        }
    }

    // 줄이는 것은 실패하지 않는다.
    (void)next.segments.TryRemoveAt(kept, next.segments.Size() - kept);
    Accept(Move(next));
    return Result<void>::Success();
}

// ---- 슬롯 트랙 ----

Result<uint32> AnimationCompositionDraft::AddTrack(Name slot) noexcept {
    if (!animation_composition_draft::IsUsableName(slot)) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    if (state_.slots.Contains(slot)) {
        return Result<uint32>::Failure(ErrorCode::AlreadyExists);
    }

    const uint32 track = static_cast<uint32>(state_.slots.Size());
    if (auto added = state_.AddTrack(slot); !added) {
        return Result<uint32>::Failure(added.Error());
    }

    return Result<uint32>::Success(track);
}

Result<uint32> AnimationCompositionDraft::DuplicateTrack(uint32 track, Name slot) noexcept {
    if (track >= state_.slots.Size() || !animation_composition_draft::IsUsableName(slot)) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    if (state_.slots.Contains(slot)) {
        return Result<uint32>::Failure(ErrorCode::AlreadyExists);
    }

    State next(state_.clips.GetAllocator());
    if (auto copied = next.CopyFrom(state_); !copied) {
        return Result<uint32>::Failure(copied.Error());
    }

    const uint32 added = static_cast<uint32>(next.slots.Size());
    if (auto pushed = next.AddTrack(slot); !pushed) {
        return Result<uint32>::Failure(pushed.Error());
    }

    for (const Segment& source : state_.segments) {
        if (source.track != track) {
            continue;
        }

        Segment copy = source;
        copy.track = added;
        copy.id = next.nextSegmentId++;
        if (auto pushed = next.segments.TryPushBack(copy); !pushed) {
            return Result<uint32>::Failure(pushed.Error());
        }
    }

    state_ = Move(next);
    return Result<uint32>::Success(added);
}

Result<void> AnimationCompositionDraft::RemoveTrack(uint32 track) noexcept {
    if (track >= state_.slots.Size() || state_.slots.Size() == 1) {
        return animation_composition_draft::InvalidArgument();
    }

    State next(state_.clips.GetAllocator());
    if (auto copied = next.CopyFrom(state_); !copied) {
        return copied;
    }

    // 첫 트랙이 바뀌면 빈 이름의 뜻도 바뀐다. 먼저 적어 두면 아래에서 함께 정리된다.
    if (track == 0) {
        NameFirstTrack(next);
    }

    const auto unlink = [&](AnimationLinkMethod& method, Name& slot) noexcept {
        if (LinkedTrack(next, slot) == track) {
            method = AnimationLinkMethod::Absolute;
            slot = Name{};
        }
    };

    for (AnimationCompositionSection& section : next.sections) {
        unlink(section.linkMethod, section.linkSlot);
    }

    for (ClipEvent& event : next.events.events_) {
        unlink(event.linkMethod, event.linkSlot);
    }

    if (!next.syncSlot.IsNone() && next.slots.Find(next.syncSlot) == track) {
        next.syncSlot = Name{};
    }

    usize kept = 0;
    for (const Segment& segment : state_.segments) {
        if (segment.track != track) {
            next.segments[kept] = segment;
            next.segments[kept].track -= segment.track > track ? 1u : 0u;
            ++kept;
        }
    }

    // 줄이는 것은 실패하지 않는다.
    (void)next.segments.TryRemoveAt(kept, next.segments.Size() - kept);
    (void)next.slots.TryRemoveAt(track);
    (void)next.trackIds.TryRemoveAt(track);
    state_ = Move(next);
    return Result<void>::Success();
}

Result<void> AnimationCompositionDraft::SetTrackSlot(uint32 track, Name slot) noexcept {
    if (track >= state_.slots.Size() || !animation_composition_draft::IsUsableName(slot)) {
        return animation_composition_draft::InvalidArgument();
    }

    const Name old = state_.slots[track];
    // 같은 슬롯이 둘이면 이름은 앞의 트랙을 가리킨다. 뒤의 트랙을 바꿀 때는 연결이 따라가지 않는다.
    const bool ownsName = !old.IsNone() && state_.slots.Find(old) == track;
    state_.slots[track] = slot;
    if (!ownsName) {
        return Result<void>::Success();
    }

    const auto rename = [&](Name& name) noexcept {
        if (name == old) {
            name = slot;
        }
    };

    for (AnimationCompositionSection& section : state_.sections) {
        rename(section.linkSlot);
    }

    for (ClipEvent& event : state_.events.events_) {
        rename(event.linkSlot);
    }

    rename(state_.syncSlot);
    return Result<void>::Success();
}

Result<void> AnimationCompositionDraft::MoveTrackToFront(uint32 track) noexcept {
    if (track >= state_.slots.Size()) {
        return animation_composition_draft::InvalidArgument();
    }

    if (track == 0) {
        return Result<void>::Success();
    }

    State next(state_.clips.GetAllocator());
    if (auto copied = next.CopyFrom(state_); !copied) {
        return copied;
    }

    NameFirstTrack(next);
    for (uint32 at = track; at > 0; --at) {
        next.slots[at] = state_.slots[at - 1];
        next.trackIds[at] = state_.trackIds[at - 1];
    }

    next.slots[0] = state_.slots[track];
    next.trackIds[0] = state_.trackIds[track];
    usize at = 0;
    for (const Segment& segment : state_.segments) {
        if (segment.track == track) {
            next.segments[at] = segment;
            next.segments[at].track = 0;
            ++at;
        }
    }

    for (const Segment& segment : state_.segments) {
        if (segment.track != track) {
            next.segments[at] = segment;
            next.segments[at].track += segment.track < track ? 1u : 0u;
            ++at;
        }
    }

    state_ = Move(next);
    return Result<void>::Success();
}

// ---- 섹션 ----

uint32 AnimationCompositionDraft::FirstSection(const State& state) const noexcept {
    uint32 first = 0;
    for (uint32 index = 1; index < state.sections.Size(); ++index) {
        if (state.sections[index].startTime < state.sections[first].startTime) {
            first = index;
        }
    }

    return first;
}

Result<uint32> AnimationCompositionDraft::AddSection(Name name, double time) noexcept {
    // 비교 방향 덕분에 NaN도 걸린다.
    if (!animation_composition_draft::IsUsableName(name) || !(time >= 0.0 && time < Length())) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    for (const AnimationCompositionSection& section : state_.sections) {
        if (section.name == name || math::Abs(static_cast<double>(section.startTime) - time) <=
                                        AnimationCompositionTimeTolerance) {
            return Result<uint32>::Failure(ErrorCode::AlreadyExists);
        }
    }

    AnimationCompositionSection section;
    section.name = name;
    section.startTime = static_cast<float>(time);
    const uint32 index = static_cast<uint32>(state_.sections.Size());
    if (auto added = state_.AddSection(section); !added) {
        return Result<uint32>::Failure(added.Error());
    }

    return Result<uint32>::Success(index);
}

Result<void> AnimationCompositionDraft::RemoveSections(Span<const uint32> sections) noexcept {
    if (!animation_composition_draft::AllBelow(sections, state_.sections.Size())) {
        return animation_composition_draft::InvalidArgument();
    }

    usize left = 0;
    for (uint32 index = 0; index < state_.sections.Size(); ++index) {
        left += animation_composition_draft::Contains(sections, index) ? 0u : 1u;
    }

    if (left == 0) {
        return animation_composition_draft::InvalidArgument();
    }

    usize kept = 0;
    for (uint32 index = 0; index < state_.sections.Size(); ++index) {
        if (!animation_composition_draft::Contains(sections, index)) {
            state_.sectionIds[kept] = state_.sectionIds[index];
            state_.sections[kept++] = state_.sections[index];
        }
    }

    // 줄이는 것은 실패하지 않는다.
    (void)state_.sections.TryRemoveAt(kept, state_.sections.Size() - kept);
    (void)state_.sectionIds.TryRemoveAt(kept, state_.sectionIds.Size() - kept);
    // 지운 섹션을 가리키던 연결을 비운다.
    for (AnimationCompositionSection& section : state_.sections) {
        bool isFound = false;
        for (const AnimationCompositionSection& target : state_.sections) {
            isFound = isFound || target.name == section.nextSection;
        }

        if (!isFound) {
            section.nextSection = Name{};
        }
    }

    // 남은 것 가운데 첫 섹션이 0초로 온다.
    state_.sections[FirstSection(state_)].startTime = 0.0f;
    return Result<void>::Success();
}

Result<void>
AnimationCompositionDraft::SetSection(uint32 section,
                                      const AnimationCompositionSection& value) noexcept {
    if (section >= state_.sections.Size()) {
        return animation_composition_draft::InvalidArgument();
    }

    // 바꾼 칸만 본다. 문제가 있는 에셋도 한 칸씩 고칠 수 있어야 한다.
    const AnimationCompositionSection& current = state_.sections[section];
    const Name old = current.name;
    const bool isUsableName =
        value.name == old || animation_composition_draft::IsUsableName(value.name);
    const bool isUsableTime =
        animation_composition_draft::IsSameTime(value.startTime, current.startTime) ||
        (section == FirstSection(state_)
             ? value.startTime == 0.0f
             : math::IsFinite(value.startTime) && value.startTime >= 0.0f);
    if (!isUsableName || !isUsableTime) {
        return animation_composition_draft::InvalidArgument();
    }

    bool hasTarget = value.nextSection.IsNone() || value.nextSection == value.name ||
                     value.nextSection == old || value.nextSection == current.nextSection;
    // 같은 이름이 둘이면 이름은 앞의 섹션을 가리킨다. 뒤의 것을 바꿀 때는 연결이 따라가지 않는다.
    bool ownsName = !old.IsNone();
    for (uint32 index = 0; index < state_.sections.Size(); ++index) {
        if (index == section) {
            continue;
        }

        if (state_.sections[index].name == value.name && value.name != old) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }

        hasTarget = hasTarget || state_.sections[index].name == value.nextSection;
        ownsName = ownsName && (index > section || state_.sections[index].name != old);
    }

    if (!hasTarget) {
        return animation_composition_draft::InvalidArgument();
    }

    state_.sections[section] = value;
    if (value.name != old && ownsName) {
        for (AnimationCompositionSection& candidate : state_.sections) {
            if (candidate.nextSection == old) {
                candidate.nextSection = value.name;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationCompositionDraft::MoveSections(Span<const uint32> sections,
                                                     double offset) noexcept {
    if (!animation_composition_draft::AllBelow(sections, state_.sections.Size()) ||
        !math::IsFinite(offset)) {
        return animation_composition_draft::InvalidArgument();
    }

    const uint32 first = FirstSection(state_);
    double low = NumericLimits<double>::Max();
    double high = 0.0;
    for (const uint32 index : sections) {
        const double start = state_.sections[index].startTime;
        if (index != first && math::IsFinite(start)) {
            low = math::Min(low, start);
            high = math::Max(high, start);
        }
    }

    // 묶음이 한 프레임과 끝의 한 프레임 앞 사이에 남을 만큼만 옮긴다. 이미 벗어나 있으면 그쪽으로는
    // 더 가지 않는다.
    double seconds = math::Min(offset, math::Max(Length() - frame_ - high, 0.0));
    seconds = math::Max(seconds, math::Min(frame_ - low, 0.0));
    for (uint32 index = 0; index < state_.sections.Size(); ++index) {
        if (index != first && animation_composition_draft::Contains(sections, index)) {
            float& start = state_.sections[index].startTime;
            start = static_cast<float>(static_cast<double>(start) + seconds);
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationCompositionDraft::LinkSectionsInOrder() noexcept {
    Array<uint32> order(state_.sections.GetAllocator());
    if (auto reserved = order.TryReserve(state_.sections.Size()); !reserved) {
        return reserved;
    }

    // 시작이 같으면 원래 순서다.
    for (uint32 index = 0; index < state_.sections.Size(); ++index) {
        usize at = order.Size();
        while (at > 0 &&
               state_.sections[index].startTime < state_.sections[order[at - 1]].startTime) {
            --at;
        }

        // 자리를 이미 잡아 실패하지 않는다.
        (void)order.TryInsert(index, at);
    }

    for (usize at = 0; at < order.Size(); ++at) {
        state_.sections[order[at]].nextSection =
            at + 1 < order.Size() ? state_.sections[order[at + 1]].name : Name{};
    }

    return Result<void>::Success();
}

void AnimationCompositionDraft::ClearSectionLinks() noexcept {
    for (AnimationCompositionSection& section : state_.sections) {
        section.nextSection = Name{};
    }
}

// ---- 읽기 ----

uint32 AnimationCompositionDraft::TrackId(uint32 track) const noexcept {
    return track < state_.trackIds.Size() ? state_.trackIds[track] : NoId;
}

uint32 AnimationCompositionDraft::SegmentId(uint32 track, uint32 segment) const noexcept {
    const usize at = FindSegment(track, segment);
    return at < state_.segments.Size() ? state_.segments[at].id : NoId;
}

uint32 AnimationCompositionDraft::SectionId(uint32 section) const noexcept {
    return section < state_.sectionIds.Size() ? state_.sectionIds[section] : NoId;
}

Name AnimationCompositionDraft::TrackSlot(uint32 track) const noexcept {
    return track < state_.slots.Size() ? state_.slots[track] : Name{};
}

const AnimationCompositionSegment*
AnimationCompositionDraft::FindSegmentValue(uint32 track, uint32 segment) const noexcept {
    const usize at = FindSegment(track, segment);
    return at < state_.segments.Size() ? &state_.segments[at].value : nullptr;
}

bool AnimationCompositionDraft::CanTrimSegment(uint32 track, uint32 segment) const noexcept {
    const usize at = FindSegment(track, segment);
    return at < state_.segments.Size() && CanTrim(at);
}

uint32 AnimationCompositionDraft::SegmentCount(uint32 track) const noexcept {
    uint32 count = 0;
    for (const Segment& segment : state_.segments) {
        count += segment.track == track ? 1u : 0u;
    }

    return count;
}

double AnimationCompositionDraft::SegmentStart(uint32 track, uint32 segment) const noexcept {
    const usize at = FindSegment(track, segment);
    return at < state_.segments.Size() ? state_.segments[at].start : 0.0;
}

double AnimationCompositionDraft::SegmentLength(uint32 track, uint32 segment) const noexcept {
    const usize at = FindSegment(track, segment);
    return at < state_.segments.Size() ? state_.segments[at].length : 0.0;
}

double AnimationCompositionDraft::Length() const noexcept {
    return LengthOf(state_);
}

#endif // ROCKS_WITH_EDITOR_DATA

} // namespace rocks

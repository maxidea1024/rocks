#include "AnimationCompositionInstance.h"

#include <AnimationRuntime/Blend/AnimationBlendWeight.h>
#include <AnimationRuntime/ClipEventQueue.h>
#include <AnimationRuntime/Composition/AnimationCompositionExtraction.h>
#include <AnimationRuntime/Composition/AnimationCompositionLocation.h>
#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>

// 재생 하나의 진행과 이벤트다(Docs/Design/AnimationComposition 6.6, 6.8, 8.2절).
namespace rocks::animation_composition_detail {

constexpr LogCategory LogAnimationCompositionAdvance{"AnimationRuntime.CompositionAdvance"};

// PopEvent가 처리 목록을 보는 순서의 개수다(일반, 끝, 시작, 진행, 재생이 끝나며 끝난 것).
constexpr uint32 AnimationCompositionEventLists = 5;

void AnimationCompositionInstance::BeginFrame(double now,
                                              AnimationCompositionRootMotionScope scope) noexcept {
    scope_ = scope;
    rootMotion_.Reset();
    motionRanges_.Clear();
    motionDropped_ = false;
    peakWeight_ = WeightAt(now);
    frameRanges_ = 0;
    frameMoves_ = 0;
    frozen_ = false;
    rangesDropped_ = false;
    noticeFailure_ = ErrorCode::None;
    dispatch_.Clear();
    endDispatch_.Clear();
    eventList_ = 0;
    eventIndex_ = 0;
}

AnimationCompositionRange AnimationCompositionInstance::StillRange() const noexcept {
    const AnimationCompositionPosition position = Position();
    AnimationCompositionRange range;
    range.section = position.section;
    range.begin = position.position;
    range.end = position.position;
    range.elapsedAtBegin = elapsed_;
    range.enteredAt = AnimationCompositionNoRange;
    range.enteredPosition = position.position;
    range.leavesAt = elapsed_;
    return range;
}

bool AnimationCompositionInstance::IsFresh(const AnimationCompositionRange& range) const noexcept {
    if (range.elapsedAtBegin != range.enteredAt) {
        return false;
    }

    // 시작점의 섹션은 이미 들어와 있던 섹션이다. 섹션의 길이는 0보다 크므로 같은 섹션을 다시
    // 시작하면 들어온 위치가 다르다.
    const bool isStart = range.enteredAt == 0.0 && range.section == start_.section &&
                         range.enteredPosition == start_.position;
    return !isStart;
}

AnimationCompositionInstance::EventPoint
AnimationCompositionInstance::BeginPoint(const AnimationCompositionEventHit& hit) noexcept {
    EventPoint point;
    point.position = hit.position;
    if (hit.inProgress) {
        point.order = PointOrder::Cut;
    } else if (hit.afterPosition) {
        point.order = PointOrder::Leave;
    }

    return point;
}

Result<void> AnimationCompositionInstance::FindMoment(double limit) noexcept {
    DropMoment();
    if (!hasImmediateEvents_ || ended_ || IsInterrupted()) {
        return Result<void>::Success();
    }

    if (frameMoves_ > MaxAnimationCompositionMoves && !frozen_) {
        frozen_ = true;
        Log::Error(LogAnimationCompositionAdvance,
                   "Animation composition {Asset} was moved more than {Limit} times in one frame; "
                   "the rest of the frame time is dropped",
                   source_.asset, MaxAnimationCompositionMoves);
    }

    if (frozen_) {
        return Result<void>::Success();
    }

    const double finish = phase_ == AnimationCompositionBlendPhase::In
                              ? blendOutAt_ + AutoBlendOutSpan()
                              : BlendEndTime();
    const double target = math::Max(math::Min(limit, finish) - baseTime_, elapsed_);
    ranges_.Clear();
    if (start_.rate != 0.0f && target > elapsed_ && frameRanges_ < MaxAnimationCompositionRanges) {
        // 한도를 넘은 범위는 Travel이 버리고 알린다.
        const auto collected = CollectAnimationCompositionRanges(
            timeline_, start_, elapsed_, target, MaxAnimationCompositionRanges - frameRanges_,
            ranges_);
        if (!collected) {
            return Result<void>::Failure(collected.Error());
        }
    }

    const bool still = ranges_.IsEmpty();
    if (still) {
        // 움직일 수 없는 재생은 위치를 옮긴 뒤 한 번만 맞춰 본다.
        if (!positionChanged_ || (start_.rate != 0.0f && !Position().reachedEnd)) {
            return Result<void>::Success();
        }

        if (auto added = ranges_.TryPushBack(StillRange()); !added) {
            return added;
        }
    }

    for (const AnimationCompositionRange& range : ranges_) {
        // 위치가 바뀌지 않을 만큼 짧은 범위에는 방향이 없다. 시간이 더 흐른 뒤에 본다.
        if (!still && range.begin == range.end) {
            continue;
        }

        const auto found = FindMomentIn(range);
        if (!found) {
            fires_.Clear();
            return Result<void>::Failure(found.Error());
        }

        if (found.Value()) {
            hasMoment_ = true;
            // 닿았는지는 float 위치로 정하므로 시각은 이 범위의 끝을 조금 넘을 수 있다(6.8절).
            moment_.elapsed = math::Clamp(moment_.elapsed, elapsed_, target);
            moment_.time = math::Min(baseTime_ + moment_.elapsed, limit);
            return Result<void>::Success();
        }
    }

    if (start_.rate == 0.0f) {
        positionChanged_ = false;
    }

    return Result<void>::Success();
}

Result<bool>
AnimationCompositionInstance::FindMomentIn(const AnimationCompositionRange& range) noexcept {
    found_.Clear();
    if (auto extracted = ExtractAnimationCompositionEvents(
            Data(), start_, Span<const AnimationCompositionRange>(&range, 1), found_);
        !extracted) {
        return Result<bool>::Failure(extracted.Error());
    }

    moment_.section = range.section;
    moment_.enteredAt = range.enteredAt;
    moment_.fresh = IsFresh(range);
    const bool forward = range.begin <= range.end;
    moment_.forward = forward;
    // 범위의 시작에 놓인 이벤트 가운데 남은 것은 진행 방향의 뒤쪽뿐이다. 그쪽을 이미 불렀는지다.
    const bool firedAtBegin = (forward ? firedAfterStart_ : firedBeforeStart_) &&
                              range.section == start_.section && range.enteredAt <= 0.0 &&
                              range.begin == start_.position;

    // 시작점에서 이미 부른 것은 뺀다. 구간 이벤트는 그 자리에서 이미 끝난 것이다.
    const auto isFired = [&](const AnimationCompositionEventHit& hit, bool isState) noexcept {
        return firedAtBegin && (isState ? hit.reachedEnd && hit.endPosition == range.begin
                                        : hit.position == range.begin);
    };

    for (ImmediateState& state : immediateStates_) {
        state.present = false;
    }

    Optional<EventPoint> next;
    const auto consider = [&](const EventPoint& point) noexcept {
        if (!next || point.IsBefore(*next, forward)) {
            next = point;
        }
    };

    for (const AnimationCompositionEventHit& hit : found_) {
        const ClipEvent& event = EventAt(hit.clip, hit.eventIndex);
        const bool isState = event.duration > 0.0f;
        if (!event.immediate) {
            continue;
        }

        ImmediateState* state = isState ? FindState(hit.clip, hit.eventIndex) : nullptr;
        if (state == nullptr) {
            if (!isFired(hit, isState)) {
                consider(BeginPoint(hit));
            }

            continue;
        }

        // 범위의 시작에 걸친 것만 진행 중인 구간이다. 뒤에 나오거나 아직 부르지 않은 바로 뒤의 것은
        // 다음 반복이다. 진행 중인 것이 끝난 뒤에 새로 시작한다.
        const bool covers = hit.position == range.begin && (hit.inProgress || firedAtBegin);
        if (state->present || !covers) {
            continue;
        }

        state->present = true;
        if (const auto end = FindStateEnd(hit.clip, hit.eventIndex, range)) {
            consider(end->point);
        }
    }

    // 위치를 옮겨 벗어난 구간 이벤트는 다른 것보다 먼저 끝난다.
    for (const ImmediateState& state : immediateStates_) {
        if (state.present) {
            continue;
        }

        if (auto queued = QueueFire(AnimationCompositionEventPhase::Ended, state.clip,
                                    state.eventIndex, false);
            !queued) {
            return Result<bool>::Failure(queued.Error());
        }
    }

    moment_.reachesEvents = fires_.IsEmpty();
    if (!fires_.IsEmpty()) {
        moment_.point = EventPoint{range.begin, PointOrder::Cut};
        moment_.elapsed = range.elapsedAtBegin;
        return Result<bool>::Success(true);
    }

    if (!next) {
        return Result<bool>::Success(false);
    }

    // 같은 자리에서는 끝을 먼저, 나머지는 이벤트 순서대로 부른다.
    for (const ImmediateState& state : immediateStates_) {
        const auto end = FindStateEnd(state.clip, state.eventIndex, range);
        if (!end || !(end->point == *next)) {
            continue;
        }

        if (auto queued = QueueFire(AnimationCompositionEventPhase::Ended, state.clip,
                                    state.eventIndex, end->reachedEnd);
            !queued) {
            return Result<bool>::Failure(queued.Error());
        }
    }

    for (const AnimationCompositionEventHit& hit : found_) {
        const ClipEvent& event = EventAt(hit.clip, hit.eventIndex);
        const bool isState = event.duration > 0.0f;
        // 이 자리에서 끝나고 다시 시작하는 구간 이벤트의 시작은 끝을 부른 뒤에 다시 찾는다.
        if (!event.immediate || isFired(hit, isState) || !(BeginPoint(hit) == *next) ||
            (isState && FindState(hit.clip, hit.eventIndex) != nullptr)) {
            continue;
        }

        const AnimationCompositionEventPhase phase =
            isState ? AnimationCompositionEventPhase::Began
                    : AnimationCompositionEventPhase::Triggered;
        if (auto queued = QueueFire(phase, hit.clip, hit.eventIndex, !isState); !queued) {
            return Result<bool>::Failure(queued.Error());
        }
    }

    const bool atBegin = next->position == range.begin;
    moment_.point = *next;
    // 범위의 시작이면 배율로 나누지 않은 정확한 시간을 쓴다.
    moment_.elapsed = atBegin ? range.elapsedAtBegin
                              : FindAnimationCompositionElapsed(range, start_, next->position);
    return Result<bool>::Success(true);
}

AnimationCompositionInstance::ImmediateState*
AnimationCompositionInstance::FindState(uint32 clip, uint32 eventIndex) noexcept {
    for (ImmediateState& state : immediateStates_) {
        if (state.clip == clip && state.eventIndex == eventIndex) {
            return &state;
        }
    }

    return nullptr;
}

Optional<AnimationCompositionInstance::StateEnd>
AnimationCompositionInstance::FindStateEnd(uint32 clip, uint32 eventIndex,
                                           const AnimationCompositionRange& range) const noexcept {
    const bool forward = range.begin <= range.end;
    Optional<StateEnd> last;
    // found_는 시작하는 순서다. 앞의 것이 끝나기 전에 시작한 것만 이어진 구간이다.
    for (const AnimationCompositionEventHit& hit : found_) {
        if (hit.clip != clip || hit.eventIndex != eventIndex) {
            continue;
        }

        // 잘린 자리에서 다음 반복이 구간의 중간부터 시작하면 이어진 것이다.
        const EventPoint begin = BeginPoint(hit);
        const bool resumes = last && !last->reachedEnd && begin == last->point;
        const bool continues =
            last ? resumes || begin.IsBefore(last->point, forward) : hit.position == range.begin;
        if (!continues) {
            break;
        }

        if (!hit.reachedEnd && hit.endPosition == range.end) {
            return NullOpt;
        }

        StateEnd end;
        end.point.position = hit.endPosition;
        end.reachedEnd = hit.reachedEnd;
        // 끝에 닿지 못했는데 범위의 끝도 아니면 세그먼트나 반복이 구간을 자른 자리다.
        if (!hit.reachedEnd) {
            end.point.order = PointOrder::Cut;
        } else if (hit.endAfterPosition) {
            end.point.order = PointOrder::Leave;
        }

        if (!last || last->point.IsBefore(end.point, forward)) {
            last = end;
        }
    }

    return last;
}

Result<void> AnimationCompositionInstance::QueueFire(AnimationCompositionEventPhase phase,
                                                     uint32 clip, uint32 eventIndex,
                                                     bool reachedEnd) noexcept {
    if (phase == AnimationCompositionEventPhase::Began) {
        // 두 트랙이 같은 클립을 쓰면 하나로 합친다.
        for (const Fire& fire : fires_) {
            if (fire.phase == phase && fire.clip == clip && fire.eventIndex == eventIndex) {
                return Result<void>::Success();
            }
        }

        // 시작하는 구간 이벤트마다 상태 한 자리와 끝을 부를 한 자리를 미리 잡는다. 그래서 끊거나
        // 끝낼 때는 실패하지 않는다.
        const usize needed = immediateStates_.Size() + fires_.Size() + 1;
        if (auto reserved = immediateStates_.TryEnsureCapacity(needed); !reserved) {
            return reserved;
        }

        if (auto reserved = fires_.TryEnsureCapacity(needed); !reserved) {
            return reserved;
        }
    }

    Fire fire;
    fire.phase = phase;
    fire.clip = clip;
    fire.eventIndex = eventIndex;
    fire.reachedEnd = reachedEnd;
    return fires_.TryPushBack(fire);
}

void AnimationCompositionInstance::QueueImmediateEnds() noexcept {
    fires_.Clear();
    nextFire_ = 0;
    for (const ImmediateState& state : immediateStates_) {
        const auto queued =
            QueueFire(AnimationCompositionEventPhase::Ended, state.clip, state.eventIndex, false);
        ROCKS_ASSERT(queued.IsOk());
    }
}

void AnimationCompositionInstance::QueueTicks() noexcept {
    if (ended_ || IsInterrupted()) {
        return;
    }

    ROCKS_ASSERT(fires_.IsEmpty());
    for (const ImmediateState& state : immediateStates_) {
        const auto queued =
            QueueFire(AnimationCompositionEventPhase::Ticked, state.clip, state.eventIndex, false);
        ROCKS_ASSERT(queued.IsOk());
    }
}

bool AnimationCompositionInstance::PopFire(AnimationCompositionEvent& out) noexcept {
    // 자리를 찾기만 하고 부르지 않은 이벤트는 Arrive 뒤에 꺼낸다.
    if (hasMoment_ || nextFire_ >= fires_.Size()) {
        return false;
    }

    const Fire fire = fires_[nextFire_];
    ++nextFire_;
    if (nextFire_ == fires_.Size()) {
        fires_.Clear();
        nextFire_ = 0;
    }

    out.handle = handle_;
    out.asset = source_.asset;
    out.phase = fire.phase;
    out.event = &EventAt(fire.clip, fire.eventIndex);
    out.instanceId = 0;
    out.reachedEnd = fire.reachedEnd;
    out.immediate = true;
    if (fire.phase == AnimationCompositionEventPhase::Began) {
        ImmediateState state;
        state.clip = fire.clip;
        state.eventIndex = fire.eventIndex;
        state.instanceId = nextImmediateInstance_++;
        // QueueFire가 자리를 잡았다.
        const auto added = immediateStates_.TryPushBack(state);
        ROCKS_ASSERT(added.IsOk());
        out.instanceId = state.instanceId;
    } else if (fire.phase != AnimationCompositionEventPhase::Triggered) {
        ImmediateState* state = FindState(fire.clip, fire.eventIndex);
        ROCKS_ASSERT(state != nullptr);
        out.instanceId = state->instanceId;
        if (fire.phase == AnimationCompositionEventPhase::Ended) {
            // 원소를 지우는 일은 실패하지 않는다.
            (void)immediateStates_.TryRemoveAt(static_cast<usize>(state - immediateStates_.Data()));
        }
    }

    handling_ = true;
    return true;
}

Result<void> AnimationCompositionInstance::AdvanceTo(double time) noexcept {
    if (ended_) {
        return Result<void>::Success();
    }

    // 다른 재생의 즉시 이벤트가 더 이르다. 처리기가 돌아온 뒤 다시 찾는다.
    DropMoment();
    if (frozen_) {
        // 위치는 그대로 두고 시각만 옮긴다. 블렌드는 계속 흐른다.
        ResetFrozenTime(time);
    }

    Result<void> result = Result<void>::Success();
    if (blendOutAt_ <= time) {
        result = Travel(blendOutAt_ - baseTime_, nullptr);
        BeginAutoBlendOut();
    }

    const double finish = FinishTime();
    auto moved = Travel(math::Min(time, finish) - baseTime_, nullptr);
    if (finish <= time) {
        End(finish);
    } else {
        ReportBlendedIn(time);
    }

    if (!result) {
        return result;
    }

    return moved;
}

void AnimationCompositionInstance::ResetFrozenTime(double time) noexcept {
    Rebase();
    baseTime_ = math::Max(baseTime_, time);
    UpdateBlendOutTime();
}

Result<void> AnimationCompositionInstance::Arrive(double time) noexcept {
    ROCKS_ASSERT(hasMoment_ && !ended_);
    const Moment moment = moment_;
    Result<void> result = Result<void>::Success();
    if (blendOutAt_ <= time) {
        // 같은 시각이면 블렌드 아웃이 먼저다. UE와 같다.
        const double target = math::Min(blendOutAt_ - baseTime_, moment.elapsed);
        result = Travel(target, target == moment.elapsed ? &moment : nullptr);
        BeginAutoBlendOut();
    }

    auto moved = Travel(moment.elapsed, &moment);
    // 처리기가 이 섹션을 바로 떠나도 통지가 빠지지 않게 지금 알린다.
    ReportEntry();
    if (moment.fresh && lastEnteredAt_ != moment.enteredAt) {
        Notify(AnimationCompositionNoticeKind::SectionChanged,
               timeline_.Section(moment.section).name);
    }

    // 한 바퀴를 돌아 같은 자리에 왔으면 그 자리의 이벤트를 다시 부른다.
    const bool stayed = moment.enteredAt <= 0.0 && start_.section == moment.section &&
                        start_.position == moment.point.position;
    firedBeforeStart_ = firedBeforeStart_ && stayed;
    firedAfterStart_ = firedAfterStart_ && stayed;
    if (moment.point.order != PointOrder::Cut) {
        const bool leaves = moment.point.order == PointOrder::Leave;
        bool& fired = leaves == moment.forward ? firedAfterStart_ : firedBeforeStart_;
        fired = true;
    }

    start_.section = moment.section;
    start_.position = moment.point.position;
    // 새 자리에 걸친 구간 이벤트까지 불렀으면 맞춰 볼 것이 남지 않는다. 처리기가 바로 일시정지해도
    // 방금 시작한 구간 이벤트가 끝나지 않는다.
    positionChanged_ = !moment.reachesEvents;
    ResetStartTime(time);
    hasMoment_ = false;
    UpdateBlendOutTime();
    ReportBlendedIn(time);
    if (!result) {
        return result;
    }

    return moved;
}

Result<void> AnimationCompositionInstance::Travel(double elapsed, const Moment* cut) noexcept {
    // 시각을 경과 시간으로 바꾸며 생긴 반올림으로 되돌아가지 않게 한다.
    if (!(elapsed > elapsed_)) {
        return Result<void>::Success();
    }

    const double from = elapsed_;
    elapsed_ = elapsed;
    if (start_.rate == 0.0f) {
        return Result<void>::Success();
    }

    leavesAt_ = AnimationCompositionNever;
    ranges_.Clear();
    const uint32 allowed = MaxAnimationCompositionRanges - frameRanges_;
    const auto collected =
        CollectAnimationCompositionRanges(timeline_, start_, from, elapsed, allowed, ranges_);
    if (!collected) {
        return Result<void>::Failure(collected.Error());
    }

    if (!collected.Value() && !rangesDropped_) {
        rangesDropped_ = true;
        Log::Warning(LogAnimationCompositionAdvance,
                     "Animation composition {Asset} passed more than {Limit} section ranges in one "
                     "frame; the events and root motion of the rest are dropped",
                     source_.asset, MaxAnimationCompositionRanges);
    }

    if (ranges_.IsEmpty()) {
        return Result<void>::Success();
    }

    ReportEntry();
    frameRanges_ += static_cast<uint32>(ranges_.Size());
    AnimationCompositionRange& last = ranges_.Last();
    // 위치가 바뀌지 않을 만큼 짧은 범위는 FindMoment가 보지 않았다.
    positionChanged_ = positionChanged_ && ranges_.Size() == 1 && last.begin == last.end;
    if (cut != nullptr && last.section == cut->section && last.enteredAt == cut->enteredAt) {
        last.end = cut->point.position;
    }

    if (collected.Value()) {
        leavesAt_ = last.leavesAt;
    }

    lastEnteredAt_ = last.enteredAt;
    Result<void> result = Data().syncMarkers.IsEmpty() ? Result<void>::Success()
                                                       : syncRanges_.TryAppend(ranges_.View());
    for (const AnimationCompositionRange& range : ranges_) {
        if (auto committed = Commit(range); !committed && result) {
            result = Result<void>::Failure(committed.Error());
        }
    }

    return result;
}

Optional<AnimationCompositionSyncSource>
AnimationCompositionInstance::SyncSource(double now) const noexcept {
    // 온전히 덮고 있는 동안에는 바탕의 재생이 보이지 않는다.
    if (ended_ || IsActive() || Data().syncMarkers.IsEmpty()) {
        return NullOpt;
    }

    bool hasMoved = false;
    for (const AnimationCompositionRange& range : syncRanges_) {
        hasMoved = hasMoved || range.begin != range.end;
    }

    if (!hasMoved) {
        return NullOpt;
    }

    // 다 빠졌지만 아직 끝나지 않은 재생은 보이지 않는다.
    const float weight = WeightAt(now);
    if (!(weight > ZeroAnimationBlendWeight)) {
        return NullOpt;
    }

    AnimationCompositionSyncSource source;
    source.group = Data().syncGroup;
    source.weight = weight;
    source.data = &Data();
    source.position = Position().position;
    source.ranges = syncRanges_.View();
    return source;
}

Result<void> AnimationCompositionInstance::Commit(const AnimationCompositionRange& range) noexcept {
    if (IsFresh(range)) {
        Notify(AnimationCompositionNoticeKind::SectionChanged,
               timeline_.Section(range.section).name);
    }

    const Span<const AnimationCompositionRange> one(&range, 1);
    const bool extractsMotion =
        scope_ == AnimationCompositionRootMotionScope::All ||
        (scope_ == AnimationCompositionRootMotionScope::ActiveOnly && IsActive());
    // 멈춰 있는 재생은 움직임을 내지 않는다. 그동안 캐릭터는 입력으로 움직인다(8.3.1절).
    if (extractsMotion && Data().hasRootMotion && range.begin != range.end && !motionDropped_) {
        if (auto kept = motionRanges_.TryPushBack(range); kept) {
            rootMotion_.Accumulate(
                ExtractAnimationCompositionRootMotion(Data(), *source_.binding, one));
        } else {
            DropRootMotion(kept.Error());
        }
    }

    // 끊긴 재생은 새 이벤트를 내지 않는다(8.1절).
    if (IsInterrupted()) {
        return Result<void>::Success();
    }

    found_.Clear();
    if (auto extracted = ExtractAnimationCompositionEvents(Data(), start_, one, found_);
        !extracted) {
        return extracted;
    }

    return AcceptHits(true);
}

Result<void> AnimationCompositionInstance::AcceptHits(bool includeStates) noexcept {
    for (const AnimationCompositionEventHit& hit : found_) {
        const ClipEvent& event = EventAt(hit.clip, hit.eventIndex);
        const bool isState = event.duration > 0.0f;
        if (event.immediate || (isState && !includeStates)) {
            continue;
        }

        // 한 프레임의 여러 범위에 걸린 구간 이벤트는 마지막 범위의 값을 쓴다(6.8절).
        AnimationCompositionEventHit* existing = nullptr;
        for (AnimationCompositionEventHit& accepted : hits_) {
            if (isState && accepted.clip == hit.clip && accepted.eventIndex == hit.eventIndex) {
                existing = &accepted;
                break;
            }
        }

        if (existing != nullptr) {
            existing->reachedEnd = hit.reachedEnd;
            continue;
        }

        if (auto added = hits_.TryPushBack(hit); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationCompositionInstance::EndFrame(const ClipEventFilterContext& context,
                                                    double now, RandomStream& random) noexcept {
    ClipEventFilterContext filter = context;
    filter.instanceWeight = math::Max(peakWeight_, ended_ ? endWeight_ : WeightAt(now));
    eventList_ = 0;
    eventIndex_ = 0;

    const auto build = [&]() noexcept -> Result<void> {
        if (frameRanges_ == 0 && !ended_ && !IsInterrupted()) {
            // 움직이지 않은 프레임에도 진행 중인 구간 이벤트를 유지한다(8.1절).
            const AnimationCompositionRange still = StillRange();
            found_.Clear();
            if (auto extracted = ExtractAnimationCompositionEvents(
                    Data(), start_, Span<const AnimationCompositionRange>(&still, 1), found_);
                !extracted) {
                return extracted;
            }

            if (auto accepted = AcceptHits(true); !accepted) {
                return accepted;
            }
        }

        queue_.Clear();
        for (const AnimationCompositionEventHit& hit : hits_) {
            const Array<ClipEvent>& events = hit.clip == NoSharedAnimationClip
                                                 ? Data().events
                                                 : Data().clips[hit.clip].data->events;
            ClipEventHit clipHit;
            clipHit.eventIndex = hit.eventIndex;
            clipHit.reachedEnd = hit.reachedEnd;
            // 순서를 지키려고 하나씩 넣는다. 배열의 주소로 어느 클립의 이벤트인지 가린다.
            if (auto queued =
                    QueueClipEvents(events.View(), &events, Span<const ClipEventHit>(&clipHit, 1),
                                    filter, random, queue_);
                !queued) {
                return queued;
            }
        }

        // 이번에 시작하거나 이어지는 구간 이벤트의 끝을 낼 자리를 먼저 잡는다.
        if (auto reserved = endDispatch_.ended.TryEnsureCapacity(queue_.Size()); !reserved) {
            return reserved;
        }

        return tracker_.Update(queue_.View(), dispatch_);
    };

    Result<void> built = build();
    hits_.Clear();
    if (!built) {
        dispatch_.Clear();
    }

    if (ended_) {
        EndStates();
    }

    if (built && noticeFailure_ != ErrorCode::None) {
        return Result<void>::Failure(noticeFailure_);
    }

    return built;
}

void AnimationCompositionInstance::EndStates() noexcept {
    if (tracker_.Active().IsEmpty()) {
        return;
    }

    // EndFrame이 자리를 잡았다.
    const auto ended = tracker_.EndAll(endDispatch_);
    ROCKS_ASSERT(ended.IsOk());
}

void AnimationCompositionInstance::EndNow(double now) noexcept {
    // 아직 꺼내 가지 않은 시작과 끝은 짝이 맞게 남긴다.
    hits_.Clear();
    dispatch_.triggered.Clear();
    dispatch_.ticked.Clear();
    if (!ended_) {
        phase_ = AnimationCompositionBlendPhase::Stopped;
        End(now);
    }

    // 이번 프레임에 이미 끝난 재생도 EndFrame을 거치지 않았으면 구간 이벤트가 남아 있다.
    EndStates();
    // 앞 목록을 이미 다 꺼내 갔으면 새로 끝난 목록부터 이어 간다.
    eventList_ = math::Min(eventList_, AnimationCompositionEventLists - 1);
}

bool AnimationCompositionInstance::PopEvent(AnimationCompositionEvent& out) noexcept {
    // UE TriggerAnimNotifies의 차례다.
    const Array<DispatchedClipEvent>* lists[AnimationCompositionEventLists] = {
        &dispatch_.triggered, &dispatch_.ended, &dispatch_.began, &dispatch_.ticked,
        &endDispatch_.ended};
    constexpr AnimationCompositionEventPhase Phases[AnimationCompositionEventLists] = {
        AnimationCompositionEventPhase::Triggered, AnimationCompositionEventPhase::Ended,
        AnimationCompositionEventPhase::Began, AnimationCompositionEventPhase::Ticked,
        AnimationCompositionEventPhase::Ended};
    while (eventList_ < AnimationCompositionEventLists &&
           eventIndex_ >= lists[eventList_]->Size()) {
        ++eventList_;
        eventIndex_ = 0;
    }

    if (eventList_ == AnimationCompositionEventLists) {
        return false;
    }

    const DispatchedClipEvent& dispatched = (*lists[eventList_])[eventIndex_];
    ++eventIndex_;
    // source는 EndFrame이 넣은 이벤트 배열이다.
    const auto& events = *static_cast<const Array<ClipEvent>*>(dispatched.event.source);
    out.handle = handle_;
    out.asset = source_.asset;
    out.phase = Phases[eventList_];
    out.event = &events[dispatched.event.eventIndex];
    out.instanceId = dispatched.instanceId;
    out.reachedEnd = dispatched.event.reachedEnd;
    out.immediate = false;
    return true;
}

Optional<Transform3f> AnimationCompositionInstance::RootMotion() const noexcept {
    return rootMotion_.HasRootMotion() ? Optional<Transform3f>(rootMotion_.Transform()) : NullOpt;
}

void AnimationCompositionInstance::DropRootMotion(ErrorCode error) noexcept {
    rootMotion_.Reset();
    motionRanges_.Clear();
    motionDropped_ = true;
    Log::Warning(LogAnimationCompositionAdvance,
                 "Root motion of animation composition {Asset} was dropped this frame because its "
                 "ranges could not be stored: {Error}",
                 source_.asset, ErrorCodeName(error));
}

const ClipEvent& AnimationCompositionInstance::EventAt(uint32 clip,
                                                       uint32 eventIndex) const noexcept {
    return clip == NoSharedAnimationClip ? Data().events[eventIndex]
                                         : Data().clips[clip].data->events[eventIndex];
}

} // namespace rocks::animation_composition_detail

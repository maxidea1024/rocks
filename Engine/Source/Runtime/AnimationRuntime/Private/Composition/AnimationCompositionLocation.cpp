#include "AnimationCompositionWalk.h"

#include <AnimationRuntime/Composition/AnimationCompositionLocation.h>
#include <AnimationRuntime/Composition/AnimationCompositionStretch.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>

namespace rocks {

namespace animation_composition_detail {

// 위치 계산 함수의 공통 계약이다.
void CheckAnimationCompositionStart(const AnimationCompositionTimeline& timeline,
                                    const AnimationCompositionStart& start) noexcept {
    ROCKS_ASSERT(start.section < timeline.SectionCount());
    const AnimationCompositionTimelineSection& section = timeline.Section(start.section);
    ROCKS_ASSERT(start.position >= section.start && start.position <= section.end);
    ROCKS_ASSERT(math::IsFinite(start.rate));
}

// 움직인 거리도 유한해야 바퀴 수를 구할 수 있다.
void CheckAnimationCompositionElapsed(const AnimationCompositionStart& start,
                                      double elapsed) noexcept {
    ROCKS_ASSERT(elapsed >= 0.0 && math::IsFinite(elapsed * static_cast<double>(start.rate)));
}

} // namespace animation_composition_detail

AnimationCompositionPosition
LocateAnimationComposition(const AnimationCompositionTimeline& timeline,
                           const AnimationCompositionStart& start, double elapsed) noexcept {
    animation_composition_detail::CheckAnimationCompositionStart(timeline, start);
    animation_composition_detail::CheckAnimationCompositionElapsed(start, elapsed);
    AnimationCompositionPosition out;
    out.section = start.section;
    out.position = start.position;
    if (start.rate == 0.0f) {
        return out;
    }

    animation_composition_detail::AnimationCompositionWalk walk(timeline, start);
    out.reachedEnd = !walk.Seek(elapsed);
    out.section = walk.Section();
    out.position = walk.PositionAt(elapsed);
    out.endedAt = out.reachedEnd ? walk.EndTime() : 0.0;
    return out;
}

Result<bool> CollectAnimationCompositionRanges(const AnimationCompositionTimeline& timeline,
                                               const AnimationCompositionStart& start, double from,
                                               double to, uint32 maxRanges,
                                               Array<AnimationCompositionRange>& out) noexcept {
    animation_composition_detail::CheckAnimationCompositionStart(timeline, start);
    animation_composition_detail::CheckAnimationCompositionElapsed(start, from);
    animation_composition_detail::CheckAnimationCompositionElapsed(start, to);
    ROCKS_ASSERT(from <= to);
    if (start.rate == 0.0f || from == to) {
        return Result<bool>::Success(true);
    }

    animation_composition_detail::AnimationCompositionWalk walk(timeline, start);
    if (!walk.Seek(from)) {
        return Result<bool>::Success(true);
    }

    double begin = from;
    for (uint32 count = 0; count < maxRanges; ++count) {
        AnimationCompositionRange range;
        range.section = walk.Section();
        range.begin = walk.PositionAt(begin);
        range.end = walk.PositionAt(to);
        range.elapsedAtBegin = begin;
        range.enteredAt = walk.BeginTime();
        range.enteredPosition = walk.BeginPosition();
        range.leavesAt = walk.EndTime();
        if (auto pushed = out.TryPushBack(range); !pushed) {
            return Result<bool>::Failure(pushed.Error());
        }

        // to에 섹션이 끝나면 다음 섹션은 다음 호출의 몫이다.
        if (walk.EndTime() >= to || !walk.Step()) {
            return Result<bool>::Success(true);
        }

        begin = walk.BeginTime();
    }

    return Result<bool>::Success(false);
}

double FindAnimationCompositionElapsed(const AnimationCompositionRange& range,
                                       const AnimationCompositionStart& start,
                                       float position) noexcept {
    ROCKS_ASSERT(math::IsFinite(start.rate) && start.rate != 0.0f);
    ROCKS_ASSERT(position >= math::Min(range.begin, range.end) &&
                 position <= math::Max(range.begin, range.end));
    const auto even = [&](float at) noexcept {
        const double exact = static_cast<double>(at);
        return start.stretch != nullptr ? start.stretch->ToEven(exact) : exact;
    };
    const double moved = math::Abs(even(position) - even(range.enteredPosition));
    const double speed = math::Abs(static_cast<double>(start.rate));
    return math::Min(range.enteredAt + moved / speed, range.leavesAt);
}

Optional<AnimationCompositionEnd>
FindAnimationCompositionEnd(const AnimationCompositionTimeline& timeline,
                            const AnimationCompositionStart& start) noexcept {
    animation_composition_detail::CheckAnimationCompositionStart(timeline, start);
    if (start.rate == 0.0f) {
        return NullOpt;
    }

    animation_composition_detail::AnimationCompositionWalk walk(timeline, start);
    // 섹션 수만큼 걸어도 끝이 없으면 반복이다.
    for (uint32 step = 0; step < timeline.SectionCount(); ++step) {
        if (!walk.Step()) {
            AnimationCompositionEnd end;
            end.endedAt = walk.EndTime();
            end.lastSectionAt = walk.BeginTime();
            return end;
        }
    }

    return NullOpt;
}

AnimationCompositionBlendOutTime
FindAnimationCompositionBlendOut(const AnimationCompositionEnd& end, float blendTime,
                                 float triggerTime) noexcept {
    ROCKS_ASSERT(math::IsFinite(blendTime) && blendTime >= 0.0f && math::IsFinite(triggerTime));
    const double blend = static_cast<double>(blendTime);
    const double trigger = static_cast<double>(triggerTime);
    AnimationCompositionBlendOutTime out;
    if (triggerTime >= 0.0f) {
        out.startTime = math::Max(end.endedAt - trigger, end.lastSectionAt);
        out.duration = blend;
        return out;
    }

    const double wanted = end.endedAt - blend;
    const bool fits = wanted >= end.lastSectionAt;
    out.startTime = fits ? wanted : end.lastSectionAt;
    out.duration = fits ? blend : end.endedAt - end.lastSectionAt;
    return out;
}

} // namespace rocks

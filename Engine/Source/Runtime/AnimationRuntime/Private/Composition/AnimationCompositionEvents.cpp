#include "AnimationCompositionSegmentLoops.h"
#include "AnimationCompositionTravel.h"

#include <AnimationRuntime/Composition/AnimationCompositionData.h>
#include <AnimationRuntime/Composition/AnimationCompositionExtraction.h>
#include <AnimationRuntime/Composition/AnimationCompositionLocation.h>
#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>

namespace rocks {

namespace animation_composition_detail {

// 처음에 놓인 이벤트는 바로 뒤, 끝에 놓인 이벤트는 바로 앞이다(UE CalculateOffsetForNotify).
AnimationCompositionPointSide EventSide(float time, float length) noexcept {
    if (time == 0.0f) {
        return AnimationCompositionPointSide::JustAfter;
    }

    return time == length ? AnimationCompositionPointSide::JustBefore
                          : AnimationCompositionPointSide::At;
}

AnimationCompositionPointSide OppositeSide(AnimationCompositionPointSide side) noexcept {
    switch (side) {
    case AnimationCompositionPointSide::JustBefore:
        return AnimationCompositionPointSide::JustAfter;
    case AnimationCompositionPointSide::JustAfter:
        return AnimationCompositionPointSide::JustBefore;
    case AnimationCompositionPointSide::At:
        break;
    }

    return side;
}

// 자체 이벤트의 시간 time이 놓인 점이다. 섹션 시작에 놓였으면 앞에 놓인 섹션에 속한다(UE
// UAnimMontage::CalculateOffsetForNotify).
AnimationCompositionPoint OwnEventPoint(const AnimationCompositionData& composition,
                                        float time) noexcept {
    AnimationCompositionPoint point;
    point.position = time;
    point.side = EventSide(time, composition.length);
    if (point.side != AnimationCompositionPointSide::At) {
        return point;
    }

    for (const AnimationCompositionSection& section : composition.sections) {
        if (section.startTime == time) {
            point.side = AnimationCompositionPointSide::JustBefore;
            break;
        }
    }

    return point;
}

// 자체 구간 이벤트가 끝나는 점이다. 시작 + 길이의 반올림이 섹션 시작을 넘으면 앞 섹션의 구간이 그
// 섹션으로 새므로, 허용 오차 안이면 섹션 시작에서 끝나는 것으로 본다.
AnimationCompositionPoint OwnEventEndPoint(const AnimationCompositionData& composition,
                                           const ClipEvent& event) noexcept {
    const float end = event.time + event.duration;
    for (const AnimationCompositionSection& section : composition.sections) {
        const double gap = static_cast<double>(section.startTime) - static_cast<double>(end);
        if (section.startTime > event.time && math::Abs(gap) <= AnimationCompositionTimeTolerance) {
            return OwnEventPoint(composition, section.startTime);
        }
    }

    return OwnEventPoint(composition, end);
}

// 범위 하나에 걸린 이벤트를 모은다. 자체 이벤트와 클립 이벤트가 같은 규칙을 쓴다.
class AnimationCompositionEventCollector {
public:
    AnimationCompositionEventCollector(const AnimationCompositionData& composition,
                                       const AnimationCompositionStart& start,
                                       const AnimationCompositionRange& range,
                                       Array<AnimationCompositionEventHit>& out) noexcept
        : composition_(composition), start_(start), range_(range), out_(out),
          travel_{range.begin, range.end}, firstHit_(out.Size()) {
    }

    // 걸린 이벤트를 모두 모아 일어난 순서로 놓는다.
    Result<void> Collect() noexcept;

private:
    Result<void> CollectOwn() noexcept;
    Result<void> CollectTrack(uint32 track) noexcept;
    Result<void> CollectSegment(uint32 track, uint32 segment) noexcept;
    Result<void> CollectLoop(const AnimationCompositionSegmentLoops& loops,
                             AnimationCompositionEventHit hit) noexcept;

    // 이동 travel이 low에서 high까지(타임라인 순서) 놓인 이벤트에 걸리면 hit을 채워 담는다. 일반
    // 이벤트는 두 점이 같다.
    Result<void> AddIfHit(const AnimationCompositionTravel& travel,
                          const AnimationCompositionPoint& low,
                          const AnimationCompositionPoint& high,
                          AnimationCompositionEventHit hit) noexcept;

    bool IsBefore(const AnimationCompositionEventHit& left,
                  const AnimationCompositionEventHit& right) const noexcept;

    const AnimationCompositionData& composition_;
    const AnimationCompositionStart& start_;
    const AnimationCompositionRange& range_;
    Array<AnimationCompositionEventHit>& out_;
    AnimationCompositionTravel travel_;
    usize firstHit_ = 0;
};

Result<void> AnimationCompositionEventCollector::Collect() noexcept {
    if (auto own = CollectOwn(); !own) {
        return own;
    }

    for (uint32 track = 0; track < composition_.tracks.Size(); ++track) {
        if (auto collected = CollectTrack(track); !collected) {
            return collected;
        }
    }

    // 범위 하나 안에서만 정렬한다. 앞 범위의 이벤트는 늘 먼저다.
    algo::Sort(out_.View().Slice(firstHit_, out_.Size() - firstHit_),
               [this](const AnimationCompositionEventHit& left,
                      const AnimationCompositionEventHit& right) noexcept {
                   return IsBefore(left, right);
               });
    return Result<void>::Success();
}

Result<void> AnimationCompositionEventCollector::CollectOwn() noexcept {
    for (uint32 index = 0; index < composition_.events.Size(); ++index) {
        const ClipEvent& event = composition_.events[index];
        const AnimationCompositionPoint low = OwnEventPoint(composition_, event.time);
        const AnimationCompositionPoint high =
            event.duration > 0.0f ? OwnEventEndPoint(composition_, event) : low;
        AnimationCompositionEventHit hit;
        hit.eventIndex = index;
        if (auto added = AddIfHit(travel_, low, high, hit); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationCompositionEventCollector::CollectTrack(uint32 track) noexcept {
    const float low = math::Min(range_.begin, range_.end);
    const float high = math::Max(range_.begin, range_.end);
    const Array<AnimationCompositionPlacedSegment>& segments = composition_.tracks[track].segments;
    for (uint32 index = 0; index < segments.Size(); ++index) {
        const AnimationCompositionPlacedSegment& segment = segments[index];
        const bool touched = low <= static_cast<float>(segment.start + segment.length) &&
                             high >= static_cast<float>(segment.start);
        if (!touched || composition_.clips[segment.clip].data->events.IsEmpty()) {
            continue;
        }

        if (auto collected = CollectSegment(track, index); !collected) {
            return collected;
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationCompositionEventCollector::CollectSegment(uint32 track,
                                                                uint32 segment) noexcept {
    const AnimationCompositionPlacedSegment& placed = composition_.tracks[track].segments[segment];
    const AnimationCompositionSegmentLoops loops(placed);
    AnimationCompositionEventHit hit;
    hit.clip = placed.clip;
    hit.track = track;
    hit.segment = segment;
    const uint32 first = loops.First(static_cast<double>(math::Min(range_.begin, range_.end)));
    const uint32 last = loops.Last(static_cast<double>(math::Max(range_.begin, range_.end)));
    for (uint32 index = 0; index <= last - first; ++index) {
        hit.loop = first + index;
        if (auto collected = CollectLoop(loops, hit); !collected) {
            return collected;
        }
    }

    return Result<void>::Success();
}

Result<void>
AnimationCompositionEventCollector::CollectLoop(const AnimationCompositionSegmentLoops& loops,
                                                AnimationCompositionEventHit hit) noexcept {
    // 이벤트의 위치와 같은 방법으로 반올림해야 경계의 이벤트를 정확히 비교한다.
    const float loopStart = static_cast<float>(loops.Start(hit.loop));
    const float loopEnd = static_cast<float>(loops.End(hit.loop));
    AnimationCompositionTravel travel;
    travel.begin = math::Clamp(range_.begin, loopStart, loopEnd);
    travel.end = math::Clamp(range_.end, loopStart, loopEnd);
    const bool stationary = range_.begin == range_.end;
    // 멈춰 있으면 두 반복이 만나는 자리는 뒤 반복이다(4.2절).
    const bool inside = stationary ? range_.begin >= loopStart && range_.begin < loopEnd
                                   : travel.begin != travel.end;
    if (!inside) {
        return Result<void>::Success();
    }

    const AnimationCompositionPlacedSegment& segment =
        composition_.tracks[hit.track].segments[hit.segment];
    const AnimationClipData& clip = *composition_.clips[hit.clip].data;
    const bool clipForward = segment.rate > 0.0;

    // 클립 시간이 놓인 타임라인 위의 점이다.
    const auto pointAt = [&](float time) noexcept {
        const AnimationCompositionPointSide side = EventSide(time, clip.playLength);
        // 클립 끝의 이벤트는 쓰는 범위가 허용 오차 안에서 짧아도 범위의 끝에 있는 것으로 본다.
        const bool snaps = side == AnimationCompositionPointSide::JustBefore &&
                           time > segment.clipEndTime &&
                           static_cast<double>(time) - static_cast<double>(segment.clipEndTime) <=
                               AnimationCompositionTimeTolerance;
        const double exact =
            loops.Position(hit.loop, static_cast<double>(snaps ? segment.clipEndTime : time));
        AnimationCompositionPoint point;
        point.position = static_cast<float>(exact);
        point.side = clipForward ? side : OppositeSide(side);
        // 반올림 때문에 경계에 닿았으면 원래 있던 쪽이다. 반복 안의 이벤트는 경계의 안쪽이고, 쓰는
        // 범위 밖의 이벤트는 바깥쪽이다.
        if (point.position == loopStart && exact != loops.Start(hit.loop)) {
            point.side = exact > loops.Start(hit.loop) ? AnimationCompositionPointSide::JustAfter
                                                       : AnimationCompositionPointSide::JustBefore;
        } else if (point.position == loopEnd && exact != loops.End(hit.loop)) {
            point.side = exact < loops.End(hit.loop) ? AnimationCompositionPointSide::JustBefore
                                                     : AnimationCompositionPointSide::JustAfter;
        }

        return point;
    };

    for (uint32 index = 0; index < clip.events.Size(); ++index) {
        const ClipEvent& event = clip.events[index];
        const AnimationCompositionPoint begin = pointAt(event.time);
        const AnimationCompositionPoint end =
            event.duration > 0.0f ? pointAt(math::Min(event.time + event.duration, clip.playLength))
                                  : begin;
        hit.eventIndex = index;
        if (auto added =
                AddIfHit(travel, clipForward ? begin : end, clipForward ? end : begin, hit);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationCompositionEventCollector::AddIfHit(
    const AnimationCompositionTravel& travel, const AnimationCompositionPoint& low,
    const AnimationCompositionPoint& high, AnimationCompositionEventHit hit) noexcept {
    const bool forward = travel.IsForward();
    const AnimationCompositionPoint& first = forward ? low : high;
    const AnimationCompositionPoint& last = forward ? high : low;
    if (!travel.IsReached(first) || !travel.IsAhead(last)) {
        return Result<void>::Success();
    }

    hit.reachedEnd = travel.IsReached(last);
    const bool startsHere = travel.IsAhead(first);
    hit.position = startsHere ? first.position : travel.begin;
    hit.endPosition = hit.reachedEnd ? last.position : travel.end;
    hit.endAfterPosition = hit.reachedEnd && travel.IsAfterPosition(last);
    hit.afterPosition = startsHere && travel.IsAfterPosition(first);
    hit.inProgress = !startsHere;
    // 이미 진행 중이던 구간 이벤트는 이 범위가 시작하는 시간이다.
    hit.elapsed = !startsHere && hit.position == range_.begin
                      ? range_.elapsedAtBegin
                      : FindAnimationCompositionElapsed(range_, start_, hit.position);
    return out_.TryPushBack(hit);
}

bool AnimationCompositionEventCollector::IsBefore(
    const AnimationCompositionEventHit& left,
    const AnimationCompositionEventHit& right) const noexcept {
    if (left.position != right.position) {
        return travel_.IsForward() == (left.position < right.position);
    }

    if (left.afterPosition != right.afterPosition) {
        return !left.afterPosition;
    }

    const bool leftOwn = left.clip == AnimationCompositionNoClip;
    const bool rightOwn = right.clip == AnimationCompositionNoClip;
    if (leftOwn != rightOwn) {
        return leftOwn;
    }

    if (left.track != right.track) {
        return left.track < right.track;
    }

    if (left.segment != right.segment) {
        return left.segment < right.segment;
    }

    if (left.loop != right.loop) {
        return left.loop < right.loop;
    }

    return left.eventIndex < right.eventIndex;
}

} // namespace animation_composition_detail

Result<void> ExtractAnimationCompositionEvents(const AnimationCompositionData& composition,
                                               const AnimationCompositionStart& start,
                                               Span<const AnimationCompositionRange> ranges,
                                               Array<AnimationCompositionEventHit>& out) noexcept {
    for (const AnimationCompositionRange& range : ranges) {
        animation_composition_detail::AnimationCompositionEventCollector collector(
            composition, start, range, out);
        if (auto collected = collector.Collect(); !collected) {
            return collected;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks

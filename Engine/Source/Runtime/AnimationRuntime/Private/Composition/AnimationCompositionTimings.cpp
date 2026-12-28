#include "AnimationCompositionHitPoint.h"
#include "AnimationCompositionReader.h"

#include <AnimationRuntime/Composition/AnimationCompositionData.h>
#include <AnimationRuntime/Composition/AnimationCompositionExtraction.h>
#include <AnimationRuntime/Composition/AnimationCompositionTimings.h>
#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>

// 타이밍 번호의 순서다(Docs/Design/AnimationComposition 13.16.5절).
namespace rocks {

namespace animation_composition_timings {

using namespace animation_composition_detail;

// 같은 위치에서 일어나는 일의 차례다.
enum class TimingRank : uint8 {
    Reach,   // 위치에 닿으면 나는 것
    CutEnd,  // 세그먼트 경계에서 잘린 끝
    Section, // 섹션
    Resume,  // 경계에서 구간의 중간부터 시작하는 것
    Leave    // 위치를 막 지나면 나는 것
};

// 정렬할 일 하나다. 앞의 칸이 같을 때 다음 칸을 견준다.
struct TimingEntry {
    AnimationCompositionTiming timing;
    TimingRank rank = TimingRank::Reach;
    // 즉시 이벤트가 먼저다.
    bool isRegular = true;
    // 같은 자리에서 끝, 시점, 시작의 차례다.
    uint8 phase = 0;
    // 뽑은 차례다.
    uint32 sequence = 0;
};

// 이어진 조각을 하나로 모은 구간 이벤트다.
struct EventInterval {
    AnimationCompositionEventHit first;
    AnimationCompositionEventHit last;
    uint32 sequence = 0;
};

bool IsTimingBefore(const TimingEntry& a, const TimingEntry& b) noexcept {
    if (a.timing.position != b.timing.position) {
        return a.timing.position < b.timing.position;
    }

    if (a.rank != b.rank) {
        return a.rank < b.rank;
    }

    if (a.isRegular != b.isRegular) {
        return b.isRegular;
    }

    return a.phase != b.phase ? a.phase < b.phase : a.sequence < b.sequence;
}

TimingRank RankOf(const AnimationCompositionHitPoint& point, TimingRank cut) noexcept {
    switch (point.order) {
    case AnimationCompositionHitOrder::Reach:
        return TimingRank::Reach;
    case AnimationCompositionHitOrder::Cut:
        return cut;
    case AnimationCompositionHitOrder::Leave:
        break;
    }

    return TimingRank::Leave;
}

const ClipEvent& EventOf(const AnimationCompositionData& data,
                         const AnimationCompositionEventHit& hit) noexcept {
    return hit.clip == NoSharedAnimationClip ? data.events[hit.eventIndex]
                                             : data.clips[hit.clip].data->events[hit.eventIndex];
}

TimingEntry MakeEntry(AnimationCompositionTimingKind kind, const AnimationCompositionEventHit& hit,
                      const AnimationCompositionHitPoint& point, TimingRank cut, bool isImmediate,
                      uint8 phase, uint32 sequence) noexcept {
    TimingEntry entry;
    entry.timing.kind = kind;
    entry.timing.hit = hit;
    entry.timing.position = point.position;
    entry.rank = RankOf(point, cut);
    entry.isRegular = !isImmediate;
    entry.phase = phase;
    entry.sequence = sequence;
    return entry;
}

// hit이 이어지는 앞의 구간이다. 없으면 null이다. 시작하는 순서로 부르므로 같은 이벤트의 마지막 것만
// 본다.
EventInterval* FindContinued(Array<EventInterval>& intervals,
                             const AnimationCompositionEventHit& hit) noexcept {
    for (usize index = intervals.Size(); index-- > 0;) {
        EventInterval& interval = intervals[index];
        if (interval.last.clip != hit.clip || interval.last.eventIndex != hit.eventIndex) {
            continue;
        }

        const bool continues = ContinuesAnimationCompositionHit(
            AnimationCompositionBeginPoint(hit), AnimationCompositionEndPoint(interval.last),
            interval.last.reachedEnd, true);
        return continues ? &interval : nullptr;
    }

    return nullptr;
}

// 구간의 시작과 끝을 더한다.
Result<void> AddInterval(const AnimationCompositionData& data, const EventInterval& interval,
                         Array<TimingEntry>& entries) noexcept {
    // 즉시 이벤트는 끝이 나머지보다 먼저고, 일반 이벤트는 시점, 끝, 시작의 차례다.
    constexpr uint8 EndPhase = 1;
    constexpr uint8 BeginPhase = 2;
    // 길이가 자리의 정밀도보다 짧으면 시작과 끝이 같은 자리다. 자기 끝은 자기 시작의 뒤다.
    constexpr uint8 EmptyEndPhase = 3;
    const bool isImmediate = EventOf(data, interval.first).immediate;
    const AnimationCompositionHitPoint begin = AnimationCompositionBeginPoint(interval.first);
    const AnimationCompositionHitPoint end = AnimationCompositionEndPoint(interval.last);
    auto added = entries.TryPushBack(MakeEntry(AnimationCompositionTimingKind::EventBegin,
                                               interval.first, begin, TimingRank::Resume,
                                               isImmediate, BeginPhase, interval.sequence));
    return added ? entries.TryPushBack(
                       MakeEntry(AnimationCompositionTimingKind::EventEnd, interval.last, end,
                                 TimingRank::CutEnd, isImmediate,
                                 begin == end ? EmptyEndPhase : EndPhase, interval.sequence))
                 : Move(added);
}

// 필요한 칸만 복사한다. 설정은 자기 타입의 등록을 붙잡으므로 뜨지 않는다.
Result<void> CopyEvents(Span<const ClipEvent> events, Array<ClipEvent>& out) noexcept {
    for (const ClipEvent& event : events) {
        if (!math::IsFinite(event.time) || !math::IsFinite(event.duration)) {
            return Result<void>::Failure(ErrorCode::NotReady);
        }

        ClipEvent copy;
        copy.time = event.time;
        copy.duration = event.duration;
        copy.track = event.track;
        copy.name = event.name;
        copy.type = event.type;
        copy.immediate = event.immediate;
        if (auto added = out.TryPushBack(Move(copy)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

bool IsPlaceable(const AnimationCompositionSegment& segment,
                 Span<const AnimationCompositionTimingClip> clips) noexcept {
    if (segment.clip >= clips.Size() || segment.loopCount == 0) {
        return false;
    }

    const AnimationCompositionTimingClip& clip = clips[segment.clip];
    const double rate = static_cast<double>(clip.rateScale) * static_cast<double>(segment.playRate);
    // 비교 방향 덕분에 NaN도 걸린다.
    return math::IsFinite(clip.length) && clip.length > 0.0f && math::IsFinite(rate) &&
           rate != 0.0 && segment.clipStartTime >= 0.0f &&
           segment.clipStartTime < segment.clipEndTime && math::IsFinite(segment.clipEndTime);
}

uint64 CountTimings(Span<const ClipEvent> events) noexcept {
    uint64 count = 0;
    for (const ClipEvent& event : events) {
        count += event.duration > 0.0f ? 2u : 1u;
    }

    return count;
}

// 모든 세그먼트를 놓을 수 있고 일이 상한을 넘지 않는지 본다.
Result<void> Check(const AnimationCompositionTimingSource& source) noexcept {
    uint64 count = source.sections.Size() + CountTimings(source.events);
    for (const AnimationCompositionSection& section : source.sections) {
        if (!math::IsFinite(section.startTime)) {
            return Result<void>::Failure(ErrorCode::NotReady);
        }
    }

    bool isTooMany = count > MaxAnimationCompositionTimings;
    for (const AnimationCompositionSlotTrack& track : source.slotTracks) {
        for (const AnimationCompositionSegment& segment : track.segments) {
            if (!IsPlaceable(segment, source.clips)) {
                return Result<void>::Failure(ErrorCode::NotReady);
            }

            // 넘은 뒤에는 더하지 않으므로 곱도 합도 넘치지 않는다.
            if (!isTooMany) {
                count += CountTimings(source.clips[segment.clip].events) * segment.loopCount;
                isTooMany = count > MaxAnimationCompositionTimings;
            }
        }
    }

    return isTooMany ? Result<void>::Failure(ErrorCode::CapacityExceeded) : Result<void>::Success();
}

Result<void> ReadClips(Span<const AnimationCompositionTimingClip> clips,
                       Array<SharedAnimationClip>& out) noexcept {
    for (const AnimationCompositionTimingClip& clip : clips) {
        auto data = SharedPtr<AnimationClipData>::TryMake(out.GetAllocator(), out.GetAllocator());
        if (!data) {
            return Result<void>::Failure(data.Error());
        }

        // 쓰지 않는 클립은 길이를 몰라도 된다.
        data.Value()->playLength = clip.length;
        data.Value()->rateScale = clip.rateScale;
        if (auto copied = CopyEvents(clip.events, data.Value()->events); !copied) {
            return copied;
        }

        SharedAnimationClip shared;
        shared.data = Move(data.Value());
        if (auto added = out.TryPushBack(Move(shared)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace animation_composition_timings

Result<void> ReadAnimationCompositionTimingData(const AnimationCompositionTimingSource& source,
                                                AnimationCompositionData& out) noexcept {
    using namespace animation_composition_timings;
    if (auto checked = Check(source); !checked) {
        return checked;
    }

    AnimationCompositionData read(out.clips.GetAllocator());
    if (auto done = ReadClips(source.clips, read.clips); !done) {
        return done;
    }

    double length = 0.0;
    for (const AnimationCompositionSlotTrack& slot : source.slotTracks) {
        AnimationCompositionTrack track(read.tracks.GetAllocator());
        track.slot = slot.slot;
        auto done =
            PlaceAnimationCompositionSegments(slot.segments.View(), read.clips.View(), track);
        length = math::Max(length, track.length);
        done = done ? read.tracks.TryPushBack(Move(track)) : Move(done);
        if (!done) {
            return done;
        }
    }

    read.length = static_cast<float>(length);
    if (!math::IsFinite(read.length)) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto done = read.sections.TryAppend(source.sections);
    done = done ? CopyEvents(source.events, read.events) : Move(done);
    if (!done) {
        return done;
    }

    FitAnimationCompositionEvents(read.events.View(), read.length);
    out = Move(read);
    return Result<void>::Success();
}

Result<void> OrderAnimationCompositionTimings(const AnimationCompositionData& data,
                                              Array<AnimationCompositionTiming>& out) noexcept {
    using namespace animation_composition_timings;
    out.Clear();
    Array<AnimationCompositionEventHit> hits(out.GetAllocator());
    // 길이가 없으면 지나가는 시간도 없다.
    if (data.length > 0.0f) {
        AnimationCompositionRange whole;
        whole.end = data.length;
        whole.leavesAt = static_cast<double>(data.length);
        if (auto found = ExtractAnimationCompositionEvents(
                data, {}, Span<const AnimationCompositionRange>(&whole, 1), hits);
            !found) {
            return found;
        }
    }

    Array<TimingEntry> entries(out.GetAllocator());
    Array<EventInterval> intervals(out.GetAllocator());
    for (uint32 index = 0; index < hits.Size(); ++index) {
        const AnimationCompositionEventHit& hit = hits[index];
        const ClipEvent& event = EventOf(data, hit);
        if (event.duration > 0.0f) {
            if (EventInterval* const continued = FindContinued(intervals, hit)) {
                // 뽑는 차례는 한 위치 안에서 트랙의 차례다. 중간에서 시작한 조각이 처음부터 시작한
                // 조각보다 먼저 올 수 있다.
                if (AnimationCompositionBeginPoint(hit).IsBefore(
                        AnimationCompositionBeginPoint(continued->first), true)) {
                    continued->first = hit;
                }

                // 앞의 것 안에 다 들어가는 조각이면 끝은 그대로다.
                if (AnimationCompositionEndPoint(continued->last)
                        .IsBefore(AnimationCompositionEndPoint(hit), true)) {
                    continued->last = hit;
                }
            } else if (auto added = intervals.TryPushBack(EventInterval{hit, hit, index}); !added) {
                return added;
            }

            continue;
        }

        // 즉시 이벤트의 끝은 시점보다 먼저고, 일반 이벤트의 끝은 시점보다 뒤다.
        const uint8 phase = event.immediate ? 2 : 0;
        if (auto added = entries.TryPushBack(MakeEntry(
                AnimationCompositionTimingKind::Event, hit, AnimationCompositionBeginPoint(hit),
                TimingRank::Resume, event.immediate, phase, index));
            !added) {
            return added;
        }
    }

    for (const EventInterval& interval : intervals) {
        if (auto added = AddInterval(data, interval, entries); !added) {
            return added;
        }
    }

    for (uint32 index = 0; index < data.sections.Size(); ++index) {
        TimingEntry entry;
        entry.timing.section = index;
        entry.timing.position = data.sections[index].startTime;
        entry.rank = TimingRank::Section;
        entry.sequence = index;
        if (auto added = entries.TryPushBack(entry); !added) {
            return added;
        }
    }

    algo::Sort(entries.View(), IsTimingBefore);
    if (auto reserved = out.TryReserve(entries.Size()); !reserved) {
        return reserved;
    }

    for (const TimingEntry& entry : entries) {
        // 자리를 이미 잡아 실패하지 않는다.
        (void)out.TryPushBack(entry.timing);
    }

    return Result<void>::Success();
}

} // namespace rocks

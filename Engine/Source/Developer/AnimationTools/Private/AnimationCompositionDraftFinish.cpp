#include <Animation/Composition/AnimationCompositionValidation.h>
#include <AnimationTools/AnimationCompositionDraft.h>
#include <Base/Compiler.h>
#include <Core/Math/MathUtility.h>

// 컴포지션 초안에서 세그먼트에 연결된 시간을 옮기고(Docs/Design/AnimationComposition 13.4.3절),
// 에셋에 쓸 값으로 마무리한다(13.4.2절).
namespace rocks {

#if ROCKS_WITH_EDITOR_DATA

namespace animation_composition_draft_finish {

constexpr double Tolerance = AnimationCompositionTimeTolerance;

// 연결된 시간 하나를 세그먼트를 따라 옮긴 결과다.
struct Placed {
    double time = 0.0;
    // 세그먼트를 지워 연결을 풀어야 하는지다.
    bool isRemoved = false;
    // 길이를 모르는 세그먼트가 앞에 있어 자리를 믿을 수 없는지다. 시간은 그대로다.
    bool isUnknown = false;
};

// segments[at]까지 같은 트랙의 길이를 모두 아는지다. 하나라도 모르면 at의 자리는 추정한 값이다.
template <class SegmentType>
bool IsPlaceKnown(Span<const SegmentType> segments, usize at) noexcept {
    for (usize index = 0; index <= at; ++index) {
        if (segments[index].track == segments[at].track && !segments[index].known) {
            return false;
        }
    }

    return true;
}

// segments에서 track의 time에 있는 세그먼트의 번호다. 경계에서는 isEnd면 앞의 것, 아니면 뒤의
// 것이다. 없으면 segments의 크기다. 길이가 0인 세그먼트에는 연결하지 않는다.
template <class SegmentType>
usize FindAt(Span<const SegmentType> segments, uint32 track, double time, bool isEnd) noexcept {
    usize found = segments.Size();
    for (usize index = 0; index < segments.Size(); ++index) {
        const SegmentType& segment = segments[index];
        const bool isInside = segment.track == track && segment.length > 0.0 &&
                              time >= segment.start - Tolerance &&
                              time <= segment.start + segment.length + Tolerance;
        if (isInside) {
            found = index;
            if (isEnd) {
                break;
            }
        }
    }

    return found;
}

template <class SegmentType>
Placed Place(Span<const SegmentType> before, Span<const SegmentType> after, uint32 track,
             double time, bool isEnd, AnimationLinkMethod method, double frame) noexcept {
    Placed placed;
    placed.time = time;
    const usize from = FindAt(before, track, time, isEnd);
    if (from >= before.Size()) {
        return placed;
    }

    if (!IsPlaceKnown(before, from)) {
        placed.isUnknown = true;
        return placed;
    }

    const SegmentType& old = before[from];
    usize to = 0;
    while (to < after.Size() && after[to].id != old.id) {
        ++to;
    }

    if (to >= after.Size()) {
        placed.isRemoved = true;
        return placed;
    }

    if (!IsPlaceKnown(after, to)) {
        placed.isUnknown = true;
        return placed;
    }

    const SegmentType& now = after[to];
    const bool isLast = to + 1 >= after.Size() || after[to + 1].track != now.track;
    const double offset = math::Max(time - old.start, 0.0);
    const double moved = method == AnimationLinkMethod::Proportional
                             ? now.start + offset / old.length * now.length
                             : now.start + offset;
    const double end = now.start + now.length;
    if (moved < end - Tolerance) {
        placed.time = moved;
    } else if (isEnd || isLast) {
        // 구간의 끝은 앞의 세그먼트에 연결되고, 마지막 세그먼트의 끝에는 뒤의 것이 없다.
        placed.time = end;
    } else {
        // 끝에 두면 다음 편집에서 뒤의 세그먼트에 연결된다.
        placed.time = math::Max(end - frame, now.start);
    }

    return placed;
}

bool SameLayout(double a, double b) noexcept {
    return math::Abs(a - b) <= Tolerance;
}

} // namespace animation_composition_draft_finish

uint32 AnimationCompositionDraft::LinkedTrack(const State& state, Name slot) const noexcept {
    const usize found = slot.IsNone() ? state.slots.Size() : state.slots.Find(slot);
    return found < state.slots.Size() ? static_cast<uint32>(found) : 0;
}

void AnimationCompositionDraft::NameFirstTrack(State& state) const noexcept {
    if (state.slots.IsEmpty()) {
        return;
    }

    const Name first = state.slots[0];
    for (AnimationCompositionSection& section : state.sections) {
        if (LinkedTrack(state, section.linkSlot) == 0) {
            section.linkSlot = first;
        }
    }

    for (ClipEvent& event : state.events.events_) {
        if (LinkedTrack(state, event.linkSlot) == 0) {
            event.linkSlot = first;
        }
    }

    if (state.syncSlot.IsNone()) {
        state.syncSlot = first;
    }
}

void AnimationCompositionDraft::RelinkSections(State& next) const noexcept {
    using namespace animation_composition_draft_finish;
    const Span<const Segment> after = next.segments.View();
    const uint32 first = FirstSection(next);
    for (uint32 index = 0; index < next.sections.Size(); ++index) {
        AnimationCompositionSection& section = next.sections[index];
        // 첫 섹션은 늘 0초다.
        if (index == first || section.linkMethod == AnimationLinkMethod::Absolute) {
            continue;
        }

        const double time = section.startTime;
        const Placed placed =
            Place(state_.segments.View(), after, LinkedTrack(next, section.linkSlot), time, false,
                  section.linkMethod, frame_);
        if (placed.isRemoved) {
            section.linkMethod = AnimationLinkMethod::Absolute;
        } else if (!SameLayout(placed.time, time)) {
            section.startTime = static_cast<float>(placed.time);
        }
    }
}

void AnimationCompositionDraft::RelinkEvents(State& next) const noexcept {
    using namespace animation_composition_draft_finish;
    const Span<const Segment> after = next.segments.View();
    for (ClipEvent& event : next.events.events_) {
        if (event.linkMethod == AnimationLinkMethod::Absolute) {
            continue;
        }

        const uint32 track = LinkedTrack(next, event.linkSlot);
        const double time = event.time;
        const double duration = event.duration;
        const Placed start =
            Place(state_.segments.View(), after, track, time, false, event.linkMethod, frame_);
        if (start.isRemoved) {
            event.linkMethod = AnimationLinkMethod::Absolute;
            continue;
        }

        if (start.isUnknown) {
            continue;
        }

        if (!(duration > 0.0)) {
            if (!SameLayout(start.time, time)) {
                event.time = static_cast<float>(start.time);
            }

            continue;
        }

        const Placed end = Place(state_.segments.View(), after, track, time + duration, true,
                                 event.linkMethod, frame_);
        double length = end.time - start.time;
        if (end.isRemoved || end.isUnknown || !(length > 0.0)) {
            // 끝의 세그먼트가 없어졌거나 자리를 모르거나 순서가 뒤집혔다. 앞의 길이를 지킨다.
            length = duration;
        }

        length = math::Max(length, math::Min(frame_, duration));
        if (!SameLayout(start.time, time) || !SameLayout(length, duration)) {
            event.time = static_cast<float>(start.time);
            event.duration = static_cast<float>(length);
        }
    }
}

void AnimationCompositionDraft::SetLinkMethods(AnimationLinkMethod method) noexcept {
    for (AnimationCompositionSection& section : state_.sections) {
        section.linkMethod = method;
    }

    for (ClipEvent& event : state_.events.events_) {
        event.linkMethod = method;
    }
}

Result<void> AnimationCompositionDraft::SetLinkSlots(Name slot) noexcept {
    if (slot.IsNone() || !state_.slots.Contains(slot)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    for (AnimationCompositionSection& section : state_.sections) {
        section.linkSlot = slot;
    }

    for (ClipEvent& event : state_.events.events_) {
        event.linkSlot = slot;
    }

    return Result<void>::Success();
}

double AnimationCompositionDraft::LengthOf(const State& state) noexcept {
    double length = 0.0;
    for (const Segment& segment : state.segments) {
        length = math::Max(length, segment.start + segment.length);
    }

    return length;
}

void AnimationCompositionDraft::FitSections(State& state, double length) const noexcept {
    // 재생이 쓰는 길이는 float다. 시작이 그보다 앞이어야 한다.
    const double end = static_cast<float>(length);
    double limit = length - frame_;
    bool hasMoved = false;
    // 첫 섹션은 0초에 있다.
    for (usize index = state.sections.Size(); index-- > 1;) {
        AnimationCompositionSection& section = state.sections[index];
        const double start = section.startTime;
        if (start >= end || (hasMoved && start > limit)) {
            section.startTime = static_cast<float>(math::Max(limit, 0.0));
            hasMoved = true;
            limit -= frame_;
        } else if (hasMoved) {
            // 이 섹션과 앞의 것들은 제자리에 들어간다.
            break;
        }
    }
}

void AnimationCompositionDraft::FollowTimeStretchCurve(State& state) noexcept {
    if (state.timeStretchCurveId == AnimationCurveDraft::NoId) {
        return;
    }

    for (uint32 index = 0; index < state.curves.CurveCount(); ++index) {
        if (state.curves.CurveId(index) == state.timeStretchCurveId) {
            state.timeStretchCurve = state.curves.Curve(index)->name;
            return;
        }
    }

    state.timeStretchCurve = Name{};
    state.timeStretchCurveId = AnimationCurveDraft::NoId;
}

Result<void> AnimationCompositionDraft::CompactClips(State& state) const noexcept {
    constexpr uint32 Unused = NumericLimits<uint32>::Max();
    const usize count = state.clips.Size();
    Array<uint32> numbers(state.clips.GetAllocator());
    if (auto reserved = numbers.TryReserve(count); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < count; ++index) {
        // 자리를 이미 잡아 실패하지 않는다.
        (void)numbers.TryPushBack(Unused);
    }

    // 같은 클립이 둘 있으면 앞의 것으로 모은다. 없는 번호는 없는 채로 둔다.
    for (Segment& segment : state.segments) {
        uint32& clip = segment.value.clip;
        if (clip >= count) {
            clip = Unused;
            continue;
        }

        for (uint32 index = 0; index < clip; ++index) {
            if (state.clips[index].asset == state.clips[clip].asset) {
                clip = index;
            }
        }

        numbers[clip] = 0;
    }

    uint32 kept = 0;
    for (usize index = 0; index < count; ++index) {
        if (numbers[index] != Unused) {
            state.clips[kept] = state.clips[index];
            numbers[index] = kept++;
        }
    }

    for (Segment& segment : state.segments) {
        if (segment.value.clip != Unused) {
            segment.value.clip = numbers[segment.value.clip];
        }
    }

    // 줄이는 것은 실패하지 않는다.
    (void)state.clips.TryRemoveAt(kept, count - kept);
    return Result<void>::Success();
}

Result<void> AnimationCompositionDraft::BuildSlotTracks(State& state) const noexcept {
    Allocator& allocator = state.slotTracks.GetAllocator();
    state.slotTracks.Clear();
    for (uint32 track = 0; track < state.slots.Size(); ++track) {
        AnimationCompositionSlotTrack built(allocator);
        built.slot = state.slots[track];
        for (const Segment& segment : state.segments) {
            if (segment.track != track) {
                continue;
            }

            if (auto added = built.segments.TryPushBack(segment.value); !added) {
                return added;
            }
        }

        if (auto added = state.slotTracks.TryPushBack(Move(built)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationCompositionDraft::Finish() noexcept {
    State next(state_.clips.GetAllocator());
    if (auto copied = next.CopyFrom(state_); !copied) {
        return copied;
    }

    Layout(next);
    if (next.sections.IsEmpty()) {
        AnimationCompositionSection section;
        section.name = defaultSection_;
        if (auto added = next.AddSection(section); !added) {
            return added;
        }
    }

    // 시작 순으로 정렬한다. 같으면 원래 순서다.
    for (usize at = 1; at < next.sections.Size(); ++at) {
        for (usize back = at;
             back > 0 && next.sections[back].startTime < next.sections[back - 1].startTime;
             --back) {
            const AnimationCompositionSection moved = next.sections[back];
            next.sections[back] = next.sections[back - 1];
            next.sections[back - 1] = moved;
            const uint32 id = next.sectionIds[back];
            next.sectionIds[back] = next.sectionIds[back - 1];
            next.sectionIds[back - 1] = id;
        }
    }

    next.sections[0].startTime = 0.0f;
    for (AnimationCompositionSection& section : next.sections) {
        bool isFound = false;
        for (const AnimationCompositionSection& target : next.sections) {
            isFound = isFound || target.name == section.nextSection;
        }

        if (!isFound) {
            section.nextSection = Name{};
        }
    }

    // 길이가 0이거나 믿을 수 없으면 나머지를 옮기지 않는다. 옮기면 되돌릴 수 없다.
    const double length = LengthOf(next);
    bool isKnown = length > 0.0;
    for (const Segment& segment : next.segments) {
        isKnown = isKnown && segment.known;
    }

    if (isKnown) {
        FitSections(next, length);
        next.events.FitToLength(length, frame_);
    }

    next.events.Sort();
    FollowTimeStretchCurve(next);
    if (auto compacted = CompactClips(next); !compacted) {
        return compacted;
    }

    if (auto built = BuildSlotTracks(next); !built) {
        return built;
    }

    state_ = Move(next);
    return Result<void>::Success();
}

#endif // ROCKS_WITH_EDITOR_DATA

} // namespace rocks

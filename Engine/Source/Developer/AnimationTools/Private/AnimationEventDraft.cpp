#include <Animation/ClipSource.h>
#include <AnimationTools/AnimationEventDraft.h>
#include <Base/Compiler.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Platform/Memory.h>

// 이벤트 초안이다(Docs/Design/AnimationComposition 13.4·13.9.1·13.16.3절).
namespace rocks {

#if ROCKS_WITH_EDITOR_DATA

namespace animation_event_draft {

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

// 0이 아닌 number를 십진 글자로 이름 붙인다.
Result<Name> InternNumber(NamePool& names, uint32 number) noexcept {
    constexpr uint32 Radix = 10;
    constexpr usize MaxDigits = 10;
    char digits[MaxDigits];
    usize at = MaxDigits;
    for (uint32 rest = number; rest != 0; rest /= Radix) {
        digits[--at] = static_cast<char>('0' + rest % Radix);
    }

    return names.TryIntern(StringView(digits + at, MaxDigits - at));
}

Result<void> InvalidArgument() noexcept {
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

bool IsUsableTime(float time) noexcept {
    return math::IsFinite(time) && time >= 0.0f;
}

// event를 옮길 곳이다. 없으면 null이다. 같은 이벤트가 둘이면 앞의 것이다.
const AnimationEventMove* FindMove(Span<const AnimationEventMove> moves, uint32 event) noexcept {
    for (const AnimationEventMove& move : moves) {
        if (move.event == event) {
            return &move;
        }
    }

    return nullptr;
}

// 첫 자리부터 count개의 번호다.
Result<void> NumberFromZero(usize count, Array<uint32>& out) noexcept {
    if (auto reserved = out.TryReserve(count); !reserved) {
        return reserved;
    }

    for (uint32 index = 0; index < count; ++index) {
        // 자리를 이미 잡아 실패하지 않는다.
        (void)out.TryPushBack(index);
    }

    return Result<void>::Success();
}

// 길이 duration인 구간을 seconds로 바꿀 때의 길이다. 한 프레임(원래 더 짧았으면 그 길이)보다
// 짧아지지 않고, 지금보다 room(초) 넘게 길어지지 않는다.
double FitDuration(double duration, double seconds, double room, double frame) noexcept {
    const double shortest = math::Min(frame, duration);
    return math::Max(math::Min(seconds, duration + room), shortest);
}

// 구간의 끝을 뒤로 더 옮길 수 있는 초다. 이미 끝을 넘었으면 0이다.
double RoomAfter(const ClipEvent& event, const AnimationEventLimits& limits) noexcept {
    const double end = static_cast<double>(event.time) + event.duration;
    return limits.length > 0.0 ? math::Max(limits.length - end, 0.0) : NumericLimits<double>::Max();
}

bool IsUsable(const AnimationEventLimits& limits) noexcept {
    return math::IsFinite(limits.length) && math::IsFinite(limits.frame) && limits.frame > 0.0;
}

// 끝을 옮길 수 있는 구간 이벤트인지다.
bool IsRanged(const ClipEvent& event) noexcept {
    return math::IsFinite(event.time) && math::IsFinite(event.duration) && event.duration > 0.0f;
}

} // namespace animation_event_draft

AnimationEventDraft::AnimationEventDraft(Allocator& allocator) noexcept
    : events_(allocator), eventIds_(allocator), tracks_(allocator), trackIds_(allocator) {
}

Result<void> AnimationEventDraft::Read(Span<const ClipEvent> events,
                                       Span<const Name> tracks) noexcept {
    Array<ClipEvent> nextEvents(events_.GetAllocator());
    if (auto copied = CopyClipEvents(events, nextEvents); !copied) {
        return copied;
    }

    Array<Name> nextTracks(tracks_.GetAllocator());
    Array<uint32> eventIds(events_.GetAllocator());
    Array<uint32> trackIds(tracks_.GetAllocator());
    auto done = nextTracks.TryAppend(tracks);
    done = done ? animation_event_draft::NumberFromZero(events.Size(), eventIds) : Move(done);
    done = done ? animation_event_draft::NumberFromZero(tracks.Size(), trackIds) : Move(done);
    if (!done) {
        return done;
    }

    nextEventId_ = static_cast<uint32>(events.Size());
    nextTrackId_ = static_cast<uint32>(tracks.Size());
    events_ = Move(nextEvents);
    eventIds_ = Move(eventIds);
    tracks_ = Move(nextTracks);
    trackIds_ = Move(trackIds);
    return Result<void>::Success();
}

Result<void> AnimationEventDraft::CopyFrom(const AnimationEventDraft& other) noexcept {
    AnimationEventDraft next(events_.GetAllocator());
    auto done = CopyClipEvents(other.events_.View(), next.events_);
    done = done ? next.eventIds_.TryAppend(other.eventIds_.View()) : Move(done);
    done = done ? next.tracks_.TryAppend(other.tracks_.View()) : Move(done);
    done = done ? next.trackIds_.TryAppend(other.trackIds_.View()) : Move(done);
    if (!done) {
        return done;
    }

    next.nextEventId_ = other.nextEventId_;
    next.nextTrackId_ = other.nextTrackId_;
    *this = Move(next);
    return Result<void>::Success();
}

Result<void> AnimationEventDraft::EnsureTracks(NamePool& names) noexcept {
    if (!tracks_.IsEmpty()) {
        return Result<void>::Success();
    }

    int32 last = 0;
    for (const ClipEvent& event : events_) {
        // 터무니없는 번호 하나 때문에 나머지까지 고칠 수 없으면 안 된다.
        if (event.track < static_cast<int32>(MaxTracks)) {
            last = math::Max(last, event.track);
        }
    }

    const uint32 count = static_cast<uint32>(last) + 1;
    Array<Name> tracks(tracks_.GetAllocator());
    Array<uint32> trackIds(tracks_.GetAllocator());
    auto reserved = tracks.TryReserve(count);
    reserved = reserved ? trackIds.TryReserve(count) : Move(reserved);
    if (!reserved) {
        return reserved;
    }

    for (uint32 index = 0; index < count; ++index) {
        auto name = animation_event_draft::InternNumber(names, index + 1);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        // 자리를 이미 잡아 실패하지 않는다.
        (void)tracks.TryPushBack(name.Value());
        (void)trackIds.TryPushBack(nextTrackId_ + index);
    }

    nextTrackId_ += count;
    tracks_ = Move(tracks);
    trackIds_ = Move(trackIds);
    return Result<void>::Success();
}

bool AnimationEventDraft::IsUsableTrack(int32 track) const noexcept {
    return track >= 0 && (tracks_.IsEmpty() || static_cast<usize>(track) < tracks_.Size());
}

Result<uint32> AnimationEventDraft::AddEvent(const ClipEvent& event) noexcept {
    if (!animation_event_draft::IsUsableTime(event.time) ||
        !animation_event_draft::IsUsableTime(event.duration) || !IsUsableTrack(event.track)) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    auto copy = CloneClipEvent(event, events_.GetAllocator());
    if (!copy) {
        return Result<uint32>::Failure(copy.Error());
    }

    const uint32 index = static_cast<uint32>(events_.Size());
    if (auto reserved = eventIds_.TryEnsureCapacity(index + 1); !reserved) {
        return Result<uint32>::Failure(reserved.Error());
    }

    if (auto added = events_.TryPushBack(Move(copy.Value())); !added) {
        return Result<uint32>::Failure(added.Error());
    }

    // 자리를 이미 잡아 실패하지 않는다.
    (void)eventIds_.TryPushBack(nextEventId_++);
    return Result<uint32>::Success(index);
}

Result<void> AnimationEventDraft::SetEvent(uint32 index, const ClipEvent& value) noexcept {
    using animation_event_draft::IsUsableTime;
    if (index >= events_.Size()) {
        return animation_event_draft::InvalidArgument();
    }

    // 바꾼 칸만 본다. 여러 칸이 틀린 이벤트도 한 칸씩 고칠 수 있어야 한다. 비트로 견주므로 그대로
    // 둔 비유한 값도 같은 것으로 본다.
    const ClipEvent& current = events_[index];
    const auto isUsable = [](float next, float before) noexcept {
        return platform::BitCast<uint32>(next) == platform::BitCast<uint32>(before) ||
               IsUsableTime(next);
    };
    if (!isUsable(value.time, current.time) || !isUsable(value.duration, current.duration) ||
        !(value.track == current.track || IsUsableTrack(value.track))) {
        return animation_event_draft::InvalidArgument();
    }

    auto copy = CloneClipEvent(value, events_.GetAllocator());
    if (!copy) {
        return Result<void>::Failure(copy.Error());
    }

    events_[index] = Move(copy.Value());
    return Result<void>::Success();
}

Result<void> AnimationEventDraft::MoveEvents(Span<const AnimationEventMove> moves, double offset,
                                             double length) noexcept {
    if (!math::IsFinite(offset) || !math::IsFinite(length)) {
        return animation_event_draft::InvalidArgument();
    }

    // 묶음이 0초와 끝 안에 남을 만큼만 옮긴다. 비유한 시간은 자르는 데 쓰지 않는다.
    double back = 0.0;
    double forth = NumericLimits<double>::Max();
    bool isTimed = false;
    for (const AnimationEventMove& move : moves) {
        if (move.event >= events_.Size() || !IsUsableTrack(move.track)) {
            return animation_event_draft::InvalidArgument();
        }

        const ClipEvent& event = events_[move.event];
        const double start = event.time;
        if (!math::IsFinite(start)) {
            continue;
        }

        const double end = math::IsFinite(event.duration) ? start + event.duration : start;

        back = isTimed ? math::Min(back, start) : start;
        forth = length > 0.0 ? math::Min(forth, length - end) : forth;
        isTimed = true;
    }

    const double seconds =
        math::Max(math::Min(offset, math::Max(forth, 0.0)), math::Min(-back, 0.0));
    for (uint32 index = 0; index < events_.Size(); ++index) {
        if (const AnimationEventMove* const move = animation_event_draft::FindMove(moves, index)) {
            ClipEvent& event = events_[index];
            event.time = static_cast<float>(static_cast<double>(event.time) + seconds);
            event.track = move->track;
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationEventDraft::TrimEvent(uint32 index, AnimationEventEdge edge, double offset,
                                            const AnimationEventLimits& limits) noexcept {
    using namespace animation_event_draft;
    if (index >= events_.Size() || !IsRanged(events_[index]) || !math::IsFinite(offset) ||
        !IsUsable(limits)) {
        return InvalidArgument();
    }

    ClipEvent& event = events_[index];
    const double start = event.time;
    const double duration = event.duration;
    if (edge == AnimationEventEdge::End) {
        event.duration = static_cast<float>(
            FitDuration(duration, duration + offset, RoomAfter(event, limits), limits.frame));
        return Result<void>::Success();
    }

    const double fitted =
        FitDuration(duration, duration - offset, math::Max(start, 0.0), limits.frame);
    event.time = static_cast<float>(start + (duration - fitted));
    event.duration = static_cast<float>(fitted);
    return Result<void>::Success();
}

Result<void> AnimationEventDraft::SetDuration(uint32 index, double seconds,
                                              const AnimationEventLimits& limits) noexcept {
    using namespace animation_event_draft;
    if (index >= events_.Size() || !IsRanged(events_[index]) || !math::IsFinite(seconds) ||
        seconds < 0.0 || !IsUsable(limits)) {
        return InvalidArgument();
    }

    ClipEvent& event = events_[index];
    event.duration = static_cast<float>(
        FitDuration(event.duration, seconds, RoomAfter(event, limits), limits.frame));
    return Result<void>::Success();
}

Result<void> AnimationEventDraft::RemoveEvents(Span<const uint32> events) noexcept {
    if (!animation_event_draft::AllBelow(events, events_.Size())) {
        return animation_event_draft::InvalidArgument();
    }

    uint32 kept = 0;
    for (uint32 index = 0; index < events_.Size(); ++index) {
        if (animation_event_draft::Contains(events, index)) {
            continue;
        }

        if (kept != index) {
            events_[kept] = Move(events_[index]);
            eventIds_[kept] = eventIds_[index];
        }

        ++kept;
    }

    // 줄이는 것은 실패하지 않는다.
    (void)events_.TryResize(kept);
    (void)eventIds_.TryResize(kept);
    return Result<void>::Success();
}

Result<void> AnimationEventDraft::InsertTrack(uint32 at, Name name) noexcept {
    if (at > tracks_.Size() || !animation_event_draft::IsUsableName(name)) {
        return animation_event_draft::InvalidArgument();
    }

    // 트랙이 없으면 이벤트의 번호가 어느 줄인지 정해지지 않았다.
    if (tracks_.IsEmpty() && !events_.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (tracks_.Size() >= MaxTracks) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    if (auto reserved = trackIds_.TryEnsureCapacity(trackIds_.Size() + 1); !reserved) {
        return reserved;
    }

    if (auto inserted = tracks_.TryInsert(name, at); !inserted) {
        return inserted;
    }

    // 자리를 이미 잡아 실패하지 않는다.
    (void)trackIds_.TryInsert(nextTrackId_++, at);

    for (ClipEvent& event : events_) {
        if (event.track >= static_cast<int32>(at) && event.track < NumericLimits<int32>::Max()) {
            ++event.track;
        }
    }

    return Result<void>::Success();
}

Result<uint32> AnimationEventDraft::AddTrack(Name name) noexcept {
    const uint32 at = static_cast<uint32>(tracks_.Size());
    const auto inserted = InsertTrack(at, name);
    return inserted ? Result<uint32>::Success(at) : Result<uint32>::Failure(inserted.Error());
}

Result<Name> AnimationEventDraft::NewTrackName(NamePool& names) const noexcept {
    // 트랙보다 하나 많은 수 가운데 하나는 비어 있다.
    for (uint32 number = 1;; ++number) {
        auto name = animation_event_draft::InternNumber(names, number);
        if (!name || !tracks_.Contains(name.Value())) {
            return name;
        }
    }
}

Result<void> AnimationEventDraft::RemoveTrack(uint32 track) noexcept {
    if (track >= tracks_.Size() || tracks_.Size() == 1) {
        return animation_event_draft::InvalidArgument();
    }

    // 줄이는 것은 실패하지 않는다.
    (void)tracks_.TryRemoveAt(track);
    (void)trackIds_.TryRemoveAt(track);

    const int32 line = static_cast<int32>(track);
    for (ClipEvent& event : events_) {
        // 첫 트랙의 이벤트는 0에 남아 아래 트랙의 것이 된다.
        if (event.track > line || (event.track == line && line > 0)) {
            --event.track;
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationEventDraft::RenameTrack(uint32 track, Name name) noexcept {
    if (track >= tracks_.Size() || !animation_event_draft::IsUsableName(name)) {
        return animation_event_draft::InvalidArgument();
    }

    tracks_[track] = name;
    return Result<void>::Success();
}

void AnimationEventDraft::FitToLength(double length, double frame) noexcept {
    // 비교 방향 덕분에 NaN이면 아무 일도 하지 않는다.
    if (!(length > 0.0)) {
        return;
    }

    for (ClipEvent& event : events_) {
        const double start = event.time;
        const double duration = event.duration;
        // 유한하지 않은 값은 사용자가 고칠 때까지 그대로 둔다.
        if (!math::IsFinite(event.time) || !math::IsFinite(event.duration) ||
            !(start + duration > length)) {
            continue;
        }

        if (!(duration > 0.0)) {
            event.time = static_cast<float>(length);
            continue;
        }

        const double shortest = math::Min(frame, duration);
        const double fitted = math::Max(math::Min(start, length - shortest), 0.0);
        event.time = static_cast<float>(fitted);
        event.duration = static_cast<float>(length - fitted);
    }
}

void AnimationEventDraft::Sort() noexcept {
    // SortClipEvents와 같은 순서다. 안쪽 번호를 함께 옮긴다.
    for (usize at = 1; at < events_.Size(); ++at) {
        for (usize back = at; back > 0 && IsClipEventBefore(events_[back], events_[back - 1]);
             --back) {
            ClipEvent moved = Move(events_[back]);
            events_[back] = Move(events_[back - 1]);
            events_[back - 1] = Move(moved);
            const uint32 id = eventIds_[back];
            eventIds_[back] = eventIds_[back - 1];
            eventIds_[back - 1] = id;
        }
    }
}

#endif // ROCKS_WITH_EDITOR_DATA

} // namespace rocks

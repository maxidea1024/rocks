#include <Animation/ClipSource.h>
#include <AnimationTools/AnimationEventDraft.h>
#include <Base/Compiler.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>

// 이벤트 초안이다(Docs/Design/AnimationComposition 13.4·13.9.1절).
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

} // namespace animation_event_draft

AnimationEventDraft::AnimationEventDraft(Allocator& allocator) noexcept
    : events_(allocator), tracks_(allocator) {
}

Result<void> AnimationEventDraft::Read(Span<const ClipEvent> events,
                                       Span<const Name> tracks) noexcept {
    Array<ClipEvent> nextEvents(events_.GetAllocator());
    if (auto copied = CopyClipEvents(events, nextEvents); !copied) {
        return copied;
    }

    Array<Name> nextTracks(tracks_.GetAllocator());
    if (auto copied = nextTracks.TryAppend(tracks); !copied) {
        return copied;
    }

    events_ = Move(nextEvents);
    tracks_ = Move(nextTracks);
    return Result<void>::Success();
}

Result<void> AnimationEventDraft::EnsureTracks(NamePool& names) noexcept {
    if (!tracks_.IsEmpty()) {
        return Result<void>::Success();
    }

    int32 last = 0;
    for (const ClipEvent& event : events_) {
        last = math::Max(last, event.track);
    }

    if (static_cast<uint32>(last) >= MaxTracks) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    const uint32 count = static_cast<uint32>(last) + 1;
    Array<Name> tracks(tracks_.GetAllocator());
    if (auto reserved = tracks.TryReserve(count); !reserved) {
        return reserved;
    }

    for (uint32 index = 0; index < count; ++index) {
        auto name = animation_event_draft::InternNumber(names, index + 1);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        // 자리를 이미 잡아 실패하지 않는다.
        (void)tracks.TryPushBack(name.Value());
    }

    tracks_ = Move(tracks);
    return Result<void>::Success();
}

bool AnimationEventDraft::IsUsableEvent(const ClipEvent& event) const noexcept {
    const bool timed = math::IsFinite(event.time) && event.time >= 0.0f &&
                       math::IsFinite(event.duration) && event.duration >= 0.0f;
    return timed && event.track >= 0 &&
           (tracks_.IsEmpty() || static_cast<usize>(event.track) < tracks_.Size());
}

Result<uint32> AnimationEventDraft::AddEvent(const ClipEvent& event) noexcept {
    if (!IsUsableEvent(event)) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    auto copy = CloneClipEvent(event, events_.GetAllocator());
    if (!copy) {
        return Result<uint32>::Failure(copy.Error());
    }

    const uint32 index = static_cast<uint32>(events_.Size());
    if (auto added = events_.TryPushBack(Move(copy.Value())); !added) {
        return Result<uint32>::Failure(added.Error());
    }

    return Result<uint32>::Success(index);
}

Result<void> AnimationEventDraft::SetEvent(uint32 index, const ClipEvent& value) noexcept {
    if (index >= events_.Size() || !IsUsableEvent(value)) {
        return animation_event_draft::InvalidArgument();
    }

    auto copy = CloneClipEvent(value, events_.GetAllocator());
    if (!copy) {
        return Result<void>::Failure(copy.Error());
    }

    events_[index] = Move(copy.Value());
    return Result<void>::Success();
}

Result<void> AnimationEventDraft::MoveEvents(Span<const uint32> events, double offset,
                                             int32 trackOffset) noexcept {
    if (!animation_event_draft::AllBelow(events, events_.Size()) || !math::IsFinite(offset)) {
        return animation_event_draft::InvalidArgument();
    }

    if (events.IsEmpty()) {
        return Result<void>::Success();
    }

    // 묶음이 0초와 있는 트랙 안에 남을 만큼만 옮긴다. 비유한 시간은 자르는 데 쓰지 않는다.
    double first = NumericLimits<double>::Max();
    int64 top = NumericLimits<int32>::Max();
    int64 bottom = 0;
    for (const uint32 index : events) {
        const ClipEvent& event = events_[index];
        if (math::IsFinite(event.time)) {
            first = math::Min(first, static_cast<double>(event.time));
        }

        top = math::Min(top, static_cast<int64>(event.track));
        bottom = math::Max(bottom, static_cast<int64>(event.track));
    }

    const int64 limit = tracks_.IsEmpty() ? static_cast<int64>(NumericLimits<int32>::Max())
                                          : static_cast<int64>(tracks_.Size()) - 1;
    int64 lines = trackOffset;
    lines = math::Min(lines, math::Max<int64>(limit - bottom, 0));
    lines = math::Max(lines, math::Min<int64>(-top, 0));
    const double seconds = math::Max(offset, math::Min(-first, 0.0));

    // 같은 번호가 둘이어도 한 번만 옮긴다.
    for (uint32 index = 0; index < events_.Size(); ++index) {
        if (animation_event_draft::Contains(events, index)) {
            ClipEvent& event = events_[index];
            event.time = static_cast<float>(static_cast<double>(event.time) + seconds);
            event.track = static_cast<int32>(event.track + lines);
        }
    }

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
        }

        ++kept;
    }

    // 줄이는 것은 실패하지 않는다.
    (void)events_.TryResize(kept);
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

    if (auto inserted = tracks_.TryInsert(name, at); !inserted) {
        return inserted;
    }

    for (ClipEvent& event : events_) {
        if (event.track >= static_cast<int32>(at) && event.track < NumericLimits<int32>::Max()) {
            ++event.track;
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationEventDraft::RemoveTrack(uint32 track) noexcept {
    if (track >= tracks_.Size() || tracks_.Size() == 1) {
        return animation_event_draft::InvalidArgument();
    }

    if (auto removed = tracks_.TryRemoveAt(track); !removed) {
        return removed;
    }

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
        if (!(start + duration > length)) {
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
    SortClipEvents(events_);
}

#endif // ROCKS_WITH_EDITOR_DATA

} // namespace rocks

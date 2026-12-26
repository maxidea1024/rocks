#include <StateTreeDebug/StateTreeTimeline.h>

#include <Base/NumericLimits.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>

namespace rocks {

namespace {

// 사건의 글이 시작하는 자리다. 글이 없으면 none이다.
uint32 TextBegin(const StateTreeRecordedEvent& event, uint32 none) noexcept {
    uint32 begin = none;
    const StateTreeRecordedText* const parts[] = {&event.text, &event.origin, &event.payloadType};
    for (const StateTreeRecordedText* const part : parts) {
        if (!part->IsEmpty()) {
            begin = math::Min(begin, part->begin);
        }
    }

    return begin;
}

// 정렬된 앞부분에서 belongs가 참인 원소의 수다.
template <class T, class Belongs>
usize CountLeading(const Array<T>& values, Belongs&& belongs) noexcept {
    usize begin = 0;
    usize end = values.Size();
    while (begin < end) {
        const usize middle = begin + (end - begin) / 2;
        if (belongs(values[middle])) {
            begin = middle + 1;
        } else {
            end = middle;
        }
    }

    return begin;
}

template <class T>
void DropFront(Array<T>& values, usize count) noexcept {
    // 범위 안이라 실패하지 않는다.
    static_cast<void>(values.TryRemoveAt(0, count));
}

} // namespace

StateTreeTimeline::StateTreeTimeline(uint64 instance, Allocator& allocator) noexcept
    : instance_(instance), ownerName_(allocator), ownerType_(allocator), events_(allocator),
      frames_(allocator), pathChanges_(allocator), paths_(allocator), text_(allocator) {
}

StateTreeTimeline::~StateTreeTimeline() noexcept = default;
StateTreeTimeline::StateTreeTimeline(StateTreeTimeline&&) noexcept = default;
StateTreeTimeline& StateTreeTimeline::operator=(StateTreeTimeline&&) noexcept = default;

Span<const StateTreeRecordedState>
StateTreeTimeline::PathOf(const StateTreeRecordedEvent& event) const noexcept {
    return Span<const StateTreeRecordedState>(paths_.Data() + event.pathBegin, event.pathCount);
}

StringView StateTreeTimeline::TextOf(StateTreeRecordedText text) const noexcept {
    return StringView(text_.Data() + text.begin, text.size);
}

Span<const StateTreeRecordedState> StateTreeTimeline::PathAfter(uint32 eventCount) const noexcept {
    const usize changes = CountLeading(
        pathChanges_, [eventCount](uint32 change) noexcept { return change < eventCount; });
    return changes != 0 ? PathOf(events_[pathChanges_[changes - 1]])
                        : Span<const StateTreeRecordedState>(keptPath_, keptPathCount_);
}

const StateTreeRecordedFrame* StateTreeTimeline::FrameAt(double seconds) const noexcept {
    const usize count =
        CountLeading(frames_, [seconds](const StateTreeRecordedFrame& frame) noexcept {
            return frame.worldTime <= seconds;
        });
    return count != 0 ? &frames_[count - 1] : nullptr;
}

const StateTreeRecordedFrame* StateTreeTimeline::FrameOf(uint32 event) const noexcept {
    ROCKS_ASSERT(event < events_.Size());
    const usize count =
        CountLeading(frames_, [event](const StateTreeRecordedFrame& frame) noexcept {
            return frame.firstEvent <= event;
        });
    return &frames_[count - 1];
}

bool StateTreeTimeline::IsRunning() const noexcept {
    if (events_.IsEmpty()) {
        return true;
    }

    const StateTreeRecordedEvent& last = events_[events_.Size() - 1];
    return last.kind != StateTreeDebugEventKind::Instance ||
           last.type != StateTreeDebugEventType::Pop;
}

Result<void> StateTreeTimeline::AddEvent(const StateTreeRecordedEvent& event) noexcept {
    // 자리를 먼저 마련한다. 아래의 TryPushBack은 실패하지 않는다.
    if (auto reserved = events_.TryEnsureCapacity(events_.Size() + 1); !reserved) {
        return reserved;
    }

    if (auto reserved = frames_.TryEnsureCapacity(frames_.Size() + 1); !reserved) {
        return reserved;
    }

    if (auto reserved = pathChanges_.TryEnsureCapacity(pathChanges_.Size() + 1); !reserved) {
        return reserved;
    }

    const uint32 index = static_cast<uint32>(events_.Size());
    static_cast<void>(events_.TryPushBack(event));
    if (frames_.IsEmpty() || frames_[frames_.Size() - 1].worldTime != event.worldTime) {
        StateTreeRecordedFrame frame;
        frame.worldTime = event.worldTime;
        frame.firstEvent = index;
        static_cast<void>(frames_.TryPushBack(frame));
    }

    ++frames_[frames_.Size() - 1].eventCount;
    return Result<void>::Success();
}

void StateTreeTimeline::AddPathChange() noexcept {
    const uint32 last = static_cast<uint32>(events_.Size()) - 1;
    // 파일은 같은 사건에 경로를 두 번 달 수 있다.
    if (!pathChanges_.IsEmpty() && pathChanges_[pathChanges_.Size() - 1] == last) {
        return;
    }

    const Span<const StateTreeRecordedState> before = PathAfter(last);
    const Span<const StateTreeRecordedState> after = PathOf(events_[last]);
    bool same = before.Size() == after.Size();
    for (usize index = 0; same && index < after.Size(); ++index) {
        same = before[index] == after[index];
    }

    if (!same) {
        static_cast<void>(pathChanges_.TryPushBack(last));
    }
}

Result<StateTreeRecordedText> StateTreeTimeline::AddText(StringView text) noexcept {
    using Added = Result<StateTreeRecordedText>;
    const usize begin = text_.Size();
    if (text.ByteCount() > NumericLimits<uint32>::Max() - begin) {
        return Added::Failure(ErrorCode::CapacityExceeded);
    }

    if (auto appended = text_.TryAppend(Span<const char>(text.Data(), text.ByteCount()));
        !appended) {
        return Added::Failure(appended.Error());
    }

    return Added::Success(
        StateTreeRecordedText{static_cast<uint32>(begin), static_cast<uint32>(text.ByteCount())});
}

uint32 StateTreeTimeline::CountBeforeText(usize bytes) const noexcept {
    uint32 begin = static_cast<uint32>(text_.Size());
    for (usize index = events_.Size(); index > 0; --index) {
        begin = TextBegin(events_[index - 1], begin);
        if (index != events_.Size() && text_.Size() - begin > bytes) {
            return static_cast<uint32>(index);
        }
    }

    return 0;
}

void StateTreeTimeline::DropEvents(uint32 count) noexcept {
    ROCKS_ASSERT(count <= events_.Size());
    const Span<const StateTreeRecordedState> kept = PathAfter(count);
    const uint32 keptCount =
        math::Min(static_cast<uint32>(kept.Size()), StateTreeMaxActivePathStates);
    for (uint32 index = 0; index < keptCount; ++index) {
        keptPath_[index] = kept[index];
    }

    keptPathCount_ = keptCount;

    // 글과 경로는 사건 순서대로 쌓였다. 남는 첫 사건의 자리부터 남긴다.
    uint32 paths = static_cast<uint32>(paths_.Size());
    uint32 texts = static_cast<uint32>(text_.Size());
    for (usize index = events_.Size(); index > count; --index) {
        const StateTreeRecordedEvent& event = events_[index - 1];
        if (event.pathCount != 0) {
            paths = event.pathBegin;
        }

        texts = TextBegin(event, texts);
    }

    DropFront(events_, count);
    DropFront(paths_, paths);
    DropFront(text_, texts);
    for (StateTreeRecordedEvent& event : events_) {
        event.pathBegin = event.pathCount != 0 ? event.pathBegin - paths : 0;
        StateTreeRecordedText* const parts[] = {&event.text, &event.origin, &event.payloadType};
        for (StateTreeRecordedText* const part : parts) {
            part->begin = part->IsEmpty() ? 0 : part->begin - texts;
        }
    }

    DropFront(pathChanges_, CountLeading(pathChanges_, [count](uint32 change) noexcept {
                  return change < count;
              }));
    for (uint32& change : pathChanges_) {
        change -= count;
    }

    DropFront(frames_, CountLeading(frames_, [count](const StateTreeRecordedFrame& frame) noexcept {
                  return frame.firstEvent + frame.eventCount <= count;
              }));
    for (StateTreeRecordedFrame& frame : frames_) {
        // 첫 프레임은 앞이 잘렸을 수 있다.
        const uint32 begin = math::Max(frame.firstEvent, count);
        frame.eventCount -= begin - frame.firstEvent;
        frame.firstEvent = begin - count;
    }

    droppedEvents_ += count;
}

} // namespace rocks

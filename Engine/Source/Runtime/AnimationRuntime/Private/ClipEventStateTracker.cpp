#include <AnimationRuntime/ClipEventStateTracker.h>
#include <Core/Move.h>

namespace rocks {

namespace {

// UE ActiveAnimNotifyState.IndexOfByKey — 같은 source·eventIndex의 번호다(없으면 Size()).
usize FindActiveClipEvent(const Array<DispatchedClipEvent>& active,
                          const QueuedClipEvent& event) noexcept {
    for (usize index = 0; index < active.Size(); ++index) {
        if (active[index].event.source == event.source &&
            active[index].event.eventIndex == event.eventIndex) {
            return index;
        }
    }

    return active.Size();
}

} // namespace

ClipEventStateTracker::ClipEventStateTracker(Allocator& allocator) noexcept
    : active_(allocator), remaining_(allocator), next_(allocator) {
}

Result<void> ClipEventStateTracker::Update(Span<const QueuedClipEvent> queue,
                                           ClipEventDispatch& out) noexcept {
    out.Clear();
    remaining_.Clear();
    next_.Clear();
    if (auto copied = remaining_.TryAppend(active_.View()); !copied) {
        return copied;
    }

    uint64 nextInstanceId = nextInstanceId_;
    for (const QueuedClipEvent& event : queue) {
        DispatchedClipEvent dispatched;
        dispatched.event = event;
        if (!event.isState) {
            if (auto pushed = out.triggered.TryPushBack(dispatched); !pushed) {
                return pushed;
            }

            continue;
        }

        const usize found = FindActiveClipEvent(remaining_, event);
        if (found < remaining_.Size()) {
            dispatched.instanceId = remaining_[found].instanceId;
            if (auto removed = remaining_.TryRemoveAtSwap(found); !removed) {
                return removed;
            }
        } else {
            dispatched.instanceId = nextInstanceId++;
            if (auto pushed = out.began.TryPushBack(dispatched); !pushed) {
                return pushed;
            }
        }

        if (auto pushed = next_.TryPushBack(dispatched); !pushed) {
            return pushed;
        }
    }

    if (auto ended = out.ended.TryAppend(remaining_.View()); !ended) {
        return ended;
    }

    if (auto ticked = out.ticked.TryAppend(next_.View()); !ticked) {
        return ticked;
    }

    // 여기부터 실패하지 않는다: 새 활성 목록으로 바꾸고 옛 buffer는 다음 프레임에 다시 쓴다.
    Array<DispatchedClipEvent> previous = Move(active_);
    active_ = Move(next_);
    next_ = Move(previous);
    nextInstanceId_ = nextInstanceId;
    return Result<void>::Success();
}

Result<void> ClipEventStateTracker::EndAll(ClipEventDispatch& out) noexcept {
    out.Clear();
    if (auto ended = out.ended.TryAppend(active_.View()); !ended) {
        return ended;
    }

    active_.Clear();
    return Result<void>::Success();
}

void ClipEventStateTracker::Reset() noexcept {
    active_.Clear();
}

} // namespace rocks

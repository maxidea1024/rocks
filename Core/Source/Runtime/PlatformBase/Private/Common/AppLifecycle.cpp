#include <Platform/AppLifecycle.h>

#include <Platform/Atomics.h>

namespace rocks::platform {
namespace {

// 서로를 덮는 이벤트의 묶음이다.
enum class EventGroup : uint8 {
    Activity,
    Background,
    AudioFocus,
    Memory,
    Termination
};

constexpr uint32 EventGroupCount = 5;
static_assert(EventGroupCount < AppLifecycleQueue::Capacity);

EventGroup GroupOf(AppLifecycleEvent event) noexcept {
    switch (event) {
    case AppLifecycleEvent::Activated:
    case AppLifecycleEvent::Deactivated:
        return EventGroup::Activity;
    case AppLifecycleEvent::EnteredBackground:
    case AppLifecycleEvent::EnteredForeground:
        return EventGroup::Background;
    case AppLifecycleEvent::AudioFocusLost:
    case AppLifecycleEvent::AudioFocusLostTransient:
    case AppLifecycleEvent::AudioFocusDuck:
    case AppLifecycleEvent::AudioFocusGained:
        return EventGroup::AudioFocus;
    case AppLifecycleEvent::LowMemory:
        return EventGroup::Memory;
    case AppLifecycleEvent::WillTerminate:
        break;
    }

    return EventGroup::Termination;
}

void Apply(AppLifecycleEvent event, AppLifecycleState& state) noexcept {
    switch (event) {
    case AppLifecycleEvent::Activated:
        state.active = true;
        break;
    case AppLifecycleEvent::Deactivated:
        state.active = false;
        break;
    case AppLifecycleEvent::EnteredBackground:
        state.background = true;
        break;
    case AppLifecycleEvent::EnteredForeground:
        state.background = false;
        break;
    case AppLifecycleEvent::AudioFocusLost:
    case AppLifecycleEvent::AudioFocusLostTransient:
        state.audioFocus = false;
        break;
    case AppLifecycleEvent::AudioFocusDuck:
    case AppLifecycleEvent::AudioFocusGained:
        state.audioFocus = true;
        break;
    case AppLifecycleEvent::WillTerminate:
    case AppLifecycleEvent::LowMemory:
        break;
    }
}

constinit AppLifecycleQueue processQueue;
constinit Atomic<AppLifecycleWake> processWake;

} // namespace

const char* AppLifecycleEventName(AppLifecycleEvent event) noexcept {
    switch (event) {
    case AppLifecycleEvent::Activated:
        return "Activated";
    case AppLifecycleEvent::Deactivated:
        return "Deactivated";
    case AppLifecycleEvent::EnteredBackground:
        return "EnteredBackground";
    case AppLifecycleEvent::EnteredForeground:
        return "EnteredForeground";
    case AppLifecycleEvent::WillTerminate:
        return "WillTerminate";
    case AppLifecycleEvent::AudioFocusLost:
        return "AudioFocusLost";
    case AppLifecycleEvent::AudioFocusLostTransient:
        return "AudioFocusLostTransient";
    case AppLifecycleEvent::AudioFocusDuck:
        return "AudioFocusDuck";
    case AppLifecycleEvent::AudioFocusGained:
        return "AudioFocusGained";
    case AppLifecycleEvent::LowMemory:
        return "LowMemory";
    }

    return "Unknown";
}

void AppLifecycleQueue::Post(AppLifecycleEvent event) noexcept {
    LockGuard guard(gate_);
    AppLifecycleState next = state_;
    Apply(event, next);
    const EventGroup group = GroupOf(event);
    if ((group == EventGroup::Activity && next.active == state_.active) ||
        (group == EventGroup::Background && next.background == state_.background)) {
        return;
    }

    state_ = next;
    if (count_ == Capacity) {
        MergeLocked();
    }

    events_[count_++] = event;
}

void AppLifecycleQueue::MergeLocked() noexcept {
    uint32 last[EventGroupCount] = {};
    for (uint32 index = 0; index < count_; ++index) {
        last[static_cast<uint32>(GroupOf(events_[index]))] = index;
    }

    uint32 kept = 0;
    for (uint32 index = 0; index < count_; ++index) {
        const AppLifecycleEvent event = events_[index];
        if (last[static_cast<uint32>(GroupOf(event))] == index) {
            events_[kept++] = event;
        }
    }

    merged_ += count_ - kept;
    count_ = kept;
}

uint32 AppLifecycleQueue::Take(AppLifecycleEvent* out, uint32 capacity) noexcept {
    LockGuard guard(gate_);
    const uint32 taken = count_ < capacity ? count_ : capacity;
    for (uint32 index = 0; index < taken; ++index) {
        out[index] = events_[index];
    }

    for (uint32 index = taken; index < count_; ++index) {
        events_[index - taken] = events_[index];
    }

    count_ -= taken;
    return taken;
}

AppLifecycleState AppLifecycleQueue::State() const noexcept {
    LockGuard guard(gate_);
    return state_;
}

uint64 AppLifecycleQueue::MergedCount() const noexcept {
    LockGuard guard(gate_);
    return merged_;
}

void PostAppLifecycleEvent(AppLifecycleEvent event) noexcept {
    processQueue.Post(event);
    if (const AppLifecycleWake wake = processWake.Load<MemoryOrder::Acquire>()) {
        wake();
    }
}

uint32 TakeAppLifecycleEvents(AppLifecycleEvent* out, uint32 capacity) noexcept {
    return processQueue.Take(out, capacity);
}

uint64 MergedAppLifecycleEventCount() noexcept {
    return processQueue.MergedCount();
}

void SetAppLifecycleWake(AppLifecycleWake wake) noexcept {
    processWake.Store<MemoryOrder::Release>(wake);
}

} // namespace rocks::platform

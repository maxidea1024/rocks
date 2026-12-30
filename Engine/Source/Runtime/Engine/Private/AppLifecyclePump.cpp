#include <Engine/AppLifecyclePump.h>

#include <Core/Diagnostics/Log.h>
#include <Engine/Engine.h>
#include <Engine/EngineLog.h>
#include <Platform/Clock.h>

namespace rocks {

void AppLifecyclePump::Dispatch(Engine& engine) noexcept {
    platform::AppLifecycleEvent events[platform::AppLifecycleQueue::Capacity];
    const uint32 count =
        queue_ != nullptr
            ? queue_->Take(events, platform::AppLifecycleQueue::Capacity)
            : platform::TakeAppLifecycleEvents(events, platform::AppLifecycleQueue::Capacity);
    const uint64 merged =
        queue_ != nullptr ? queue_->MergedCount() : platform::MergedAppLifecycleEventCount();
    if (merged != merged_) {
        Log::Warning(LogEngine, "The app lifecycle queue was full; {Count} events were merged",
                     merged - merged_);
        merged_ = merged;
    }

    for (uint32 index = 0; index < count; ++index) {
        if (events[index] == platform::AppLifecycleEvent::EnteredBackground) {
            background_ = true;
        } else if (events[index] == platform::AppLifecycleEvent::EnteredForeground) {
            background_ = false;
        }

        engine.DispatchAppLifecycleEvent(events[index]);
    }
}

void AppLifecyclePump::WaitWhileInBackground(Engine& engine, Host& host) noexcept {
    if (!background_ || host.IsExitRequested()) {
        return;
    }

    const uint64 begin = platform::MonotonicNanoseconds();
    while (background_ && !host.IsExitRequested()) {
        host.WaitForWork();
        host.PumpWindow();
        Dispatch(engine);
    }

    const uint64 waited = platform::MonotonicNanoseconds() - begin;
    engine.ExcludeElapsedTime(waited);
    Log::Info(LogEngine, "The game loop was paused in the background for {Seconds:.1f} s",
              static_cast<double>(waited) * 1.0e-9);
}

} // namespace rocks

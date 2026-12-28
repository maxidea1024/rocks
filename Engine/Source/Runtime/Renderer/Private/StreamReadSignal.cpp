#include "StreamReadSignal.h"

#include <Platform/Atomics.h>

namespace rocks::render {

namespace {

void CompleteStreamRead(RenderStreamRead& read, ErrorCode error) noexcept {
    StreamReadSignal& signal = *static_cast<StreamReadSignal*>(read.owner);
    signal.error = error;
    signal.done.Signal();
    platform::AtomicStore<platform::MemoryOrder::Release>(&signal.completed, 1u);
}

} // namespace

Result<void> StartStreamRead(RenderStreamSource& source, RenderStreamRead& read,
                             StreamReadSignal& signal, bool critical, bool& inFlight) noexcept {
    signal.done.Reset();
    signal.error = ErrorCode::None;
    platform::AtomicStore<platform::MemoryOrder::Relaxed>(&signal.completed, 0u);
    read.complete = &CompleteStreamRead;
    read.owner = &signal;
    inFlight = true;
    auto started =
        source.Read(read, critical ? RenderStreamPriority::Critical : RenderStreamPriority::Low);
    if (!started) {
        inFlight = false;
    }

    return started;
}

bool IsStreamReadComplete(const StreamReadSignal& signal) noexcept {
    return platform::AtomicLoad<platform::MemoryOrder::Acquire>(&signal.completed) != 0;
}

void WaitStreamRead(StreamReadSignal& signal) noexcept {
    (void)signal.done.Wait();
    platform::SpinBackoff backoff;
    while (!IsStreamReadComplete(signal)) {
        backoff.Pause();
    }
}

} // namespace rocks::render

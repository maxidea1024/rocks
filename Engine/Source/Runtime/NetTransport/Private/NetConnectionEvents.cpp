#include <NetTransport/NetConnectionEvents.h>

#include <Core/Assert.h>
#include <NetBase/NetMemory.h>

namespace rocks::net {
namespace {

constexpr double EventNanosecondsPerSecond = 1e9;

} // namespace

const char* NetConnectionEventName(NetConnectionEventKind kind) noexcept {
    static constexpr const char* Names[NetConnectionEventKindCount] = {
        "state_changed", "hello_sent",   "cookie_received", "rejected",     "rtt_spike",
        "loss_burst",    "violation",    "unstable",        "stable",       "receive_limited",
        "records_full",  "rate_changed", "path_probe",      "path_changed", "path_probe_failed",
        "scope_changed", "kept_alive",   "loss_forgiven",
    };
    const uint8 index = static_cast<uint8>(kind);
    return index < NetConnectionEventKindCount ? Names[index] : "unknown";
}

Result<void> AppendNetConnectionEvent(StringBuilderBase& out, const NetConnectionEvent& event,
                                      uint64 originNs) noexcept {
    const double seconds = event.timeNs > originNs ? static_cast<double>(event.timeNs - originNs) /
                                                         EventNanosecondsPerSecond
                                                   : 0.0;
    return out.TryAppendFormat("+{:.3f}s tick {} {} {} {}", seconds, event.tick,
                               NetConnectionEventName(event.kind), event.first, event.second);
}

NetConnectionEventLog::NetConnectionEventLog() noexcept : events_(NetAllocator()) {
}

Result<void> NetConnectionEventLog::TryInitialize(uint32 capacity) noexcept {
    return events_.TryResize(capacity);
}

void NetConnectionEventLog::Add(const NetConnectionEvent& event) noexcept {
    if (events_.IsEmpty()) {
        return;
    }

    events_[total_ % events_.Size()] = event;
    ++total_;
    count_ = count_ < events_.Size() ? count_ + 1 : count_;
}

const NetConnectionEvent& NetConnectionEventLog::At(uint32 index) const noexcept {
    ROCKS_ASSERT(index < count_);
    return events_[(total_ - count_ + index) % events_.Size()];
}

} // namespace rocks::net

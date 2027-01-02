#include "NetTickWire.h"

#include <NetBase/NetTime.h>
#include <NetPrediction/NetServerTicks.h>
#include <NetReplication/NetReplicationMessages.h>

namespace rocks::net {

NetServerTicks::NetServerTicks(const NetServerTicksDesc& desc) noexcept
    : desc_(desc), timing_(desc.tickNs, NetMsToNs(desc.windowMs)) {
}

void NetServerTicks::Start(NetTick lastRun) noexcept {
    started_ = true;
    timing_.Start(lastRun);
}

NetFrameOutcome NetServerTicks::ReadInput(NetBitReader& reader, uint64 arrivalNs) noexcept {
    NetInputFrame frame;
    if (!ReadInputFrame(reader, frame)) {
        return NetFrameOutcome::Rejected;
    }

    if (!started_ || frame.worldEpoch != (desc_.worldEpoch & NetWorldEpochMask)) {
        return NetFrameOutcome::Accepted;
    }

    for (uint32 back = frame.count; back-- > 0;) {
        const NetInputArrival arrival =
            timing_.Arrive(NetTick(frame.newest.value - back), arrivalNs);
        counts_.late += arrival == NetInputArrival::Late ? 1 : 0;
        counts_.tooEarly += arrival == NetInputArrival::TooEarly ? 1 : 0;
    }

    return NetFrameOutcome::Accepted;
}

void NetServerTicks::Run(NetTick tick, uint64 receiveNs) noexcept {
    if (started_ && !timing_.Run(tick, receiveNs)) {
        ++counts_.missed;
    }
}

void NetServerTicks::SetState(NetTick lastRun, bool paused, float timeScale) noexcept {
    tick_ = lastRun;
    if (paused == paused_ && timeScale == timeScale_) {
        return;
    }

    paused_ = paused;
    timeScale_ = timeScale;
    mustSend_ = true;
    // 앞서 잰 것은 시간이 다르게 흐르던 때의 것이다.
    timing_.ClearMargins();
    if (timeScale > 0.0F) {
        timing_.SetTickNs(static_cast<uint64>(static_cast<double>(desc_.tickNs) /
                                              static_cast<double>(timeScale)));
    }
}

bool NetServerTicks::WriteClock(NetPacketWriter& packet, uint64 nowNs, uint64 intervalNs) noexcept {
    if (!tick_.IsValid() || (!mustSend_ && nowNs - sentNs_ < intervalNs)) {
        return false;
    }

    NetClockFrame frame{.worldEpoch = desc_.worldEpoch,
                        .serverTick = tick_,
                        .paused = paused_,
                        .timeScale = timeScale_};
    if (const NetRecentMinimum::Entry* margin = timing_.Smallest(nowNs)) {
        frame.hasMargin = true;
        frame.margin = margin->value;
        frame.marginTick = margin->tick;
    }

    WriteClockFrame(packet.BeginFrame(NetFrameKind::Clock), frame);
    if (!packet.EndFrame()) {
        return true;
    }

    sentNs_ = nowNs;
    mustSend_ = false;
    return false;
}

NetServerTickCounts NetServerTicks::Counts() const noexcept {
    NetServerTickCounts counts = counts_;
    counts.gaps = timing_.GapCount();
    return counts;
}

} // namespace rocks::net

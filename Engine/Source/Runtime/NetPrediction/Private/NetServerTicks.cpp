#include "NetTickWire.h"

#include <Core/Math/MathUtility.h>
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

NetFrameOutcome NetServerTicks::ReadInput(NetBitReader& reader, uint64 arrivalNs,
                                          const NetValueContext& context) noexcept {
    // 새 것부터 적혀 있지만 낡은 것부터 본다. 먼저 끝까지 지나가며 자리를 적는다.
    NetBitReader entries[NetMaxInputTicks];
    NetInputFrame frame;
    if (!ReadInputFrame(reader, frame, entries)) {
        return NetFrameOutcome::Rejected;
    }

    if (!started_ || frame.worldEpoch != (desc_.worldEpoch & NetWorldEpochMask)) {
        return NetFrameOutcome::Accepted;
    }

    for (uint32 back = frame.count; back-- > 0;) {
        const NetTick tick(frame.newest.value - back);
        const NetInputArrival arrival = timing_.Arrive(tick, arrivalNs);
        inputs_.Receive(tick, arrival, timing_.LastRun() + 1, entries[back], context);
        counts_.late +=
            arrival == NetInputArrival::Late || arrival == NetInputArrival::TooLate ? 1 : 0;
        counts_.tooEarly += arrival == NetInputArrival::TooEarly ? 1 : 0;
    }

    return NetFrameOutcome::Accepted;
}

void NetServerTicks::Run(NetTick tick, uint64 receiveNs, const NetValueContext& context) noexcept {
    if (!started_) {
        return;
    }

    counts_.missed += timing_.Run(tick, receiveNs) ? 0 : 1;
    inputs_.Run(tick, context);
}

void NetServerTicks::SetLayout(Span<const NetControlMember> members) noexcept {
    ROCKS_ASSERT(members.Size() <= NetMaxInputMembers);
    bool same = members.Size() == layout_.count;
    for (usize index = 0; same && index < members.Size(); ++index) {
        same = members[index] == layout_.members[index];
    }

    if (same) {
        return;
    }

    ++layoutSerial_;
    layout_ = {.version = static_cast<uint8>(layoutSerial_),
               .count = static_cast<uint8>(members.Size())};
    for (usize index = 0; index < members.Size(); ++index) {
        layout_.members[index] = members[index];
    }

    mustSend_ = true;
}

void NetServerTicks::OnPacketFate(const NetPacketFate& fate) noexcept {
    if (fate.number < desc_.firstPacket) {
        return;
    }

    for (const NetPacketItem& item : fate.items) {
        if (item.kind != NetLayoutItemKind || item.first != layoutSerial_) {
            continue;
        }

        if (fate.delivered) {
            deliveredLayout_ = layoutSerial_;
        } else if (deliveredLayout_ != layoutSerial_) {
            mustSend_ = true;
        }
    }
}

void NetServerTicks::SetState(NetTick lastRun, bool paused, float timeScale) noexcept {
    tick_ = lastRun;
    // 클라이언트는 tick마다 제 예측을 서버의 상태와 견준다.
    mustSend_ = mustSend_ || layout_.count != 0;
    if (paused == paused_ && timeScale == timeScale_) {
        return;
    }

    paused_ = paused;
    timeScale_ = timeScale;
    mustSend_ = true;
    // 앞서 잰 것은 시간이 다르게 흐르던 때의 것이다.
    timing_.ClearMargins();
    if (timeScale > 0.0F) {
        timing_.SetTickNs(ScaleTickNs(desc_.tickNs, timeScale));
    }
}

bool NetServerTicks::IsClockDue(uint64 nowNs, uint64 intervalNs) const noexcept {
    // 보고 사이가 창보다 길면 클라이언트가 낡은 것으로 보고 움직이지 않는다.
    const uint64 interval = math::Min(intervalNs, NetMsToNs(desc_.windowMs) / 2);
    return tick_.IsValid() && (mustSend_ || nowNs - sentNs_ >= interval);
}

usize NetServerTicks::MostClockBytes() const noexcept {
    return MostClockFrameBytes(layoutSerial_ != deliveredLayout_ ? layout_.count : 0);
}

bool NetServerTicks::WriteClock(NetPacketWriter& packet, uint64 nowNs, uint64 intervalNs,
                                bool isComplete) noexcept {
    if (!IsClockDue(nowNs, intervalNs)) {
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

    // 장부에 자리가 없으면 닿았는지 알 수 없다. 구성은 다음 Clock에 싣는다.
    const bool isPending = layoutSerial_ != deliveredLayout_;
    frame.layout = layout_;
    frame.hasControl = isPending || layout_.count != 0;
    frame.hasLayout = isPending && packet.HasLedgerSpace();
    frame.isComplete = isComplete && layout_.count != 0;
    frame.usedInput = inputs_.Group().Count() != 0;
    for (usize at = 0; at < inputs_.Group().Count(); ++at) {
        frame.usedInput =
            frame.usedInput && inputs_.Group().At(at).source == NetInputSource::Received;
    }

    WriteClockFrame(packet.BeginFrame(NetFrameKind::Clock), frame);
    if (frame.hasLayout) {
        packet.Track(NetPacketItem{.kind = NetLayoutItemKind, .first = layoutSerial_});
    }

    if (!packet.EndFrame()) {
        return true;
    }

    sentNs_ = nowNs;
    mustSend_ = isPending && !frame.hasLayout;
    return false;
}

NetServerTickCounts NetServerTicks::Counts() const noexcept {
    NetServerTickCounts counts = counts_;
    counts.gaps = timing_.GapCount();
    return counts;
}

} // namespace rocks::net

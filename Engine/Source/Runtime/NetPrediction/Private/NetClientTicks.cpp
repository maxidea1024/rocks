#include "NetTickWire.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <NetPrediction/NetClientTicks.h>
#include <NetReplication/NetReplicationMessages.h>

namespace rocks::net {
namespace {

constexpr uint64 TrackedTicks = 64;
// 처음 보내는 것을 이만큼까지 싣는다. 한 frame의 스텝과 건너뛰기를 합친 것보다 많다. 더 낡은 것은
// 닿아도 서버가 쓰지 못한다.
constexpr uint64 MostUnsentTicks = 32;

} // namespace

NetClientTicks::NetClientTicks(const NetClientTicksDesc& desc) noexcept
    : settings_(desc.clock), clock_(desc.clock), firstPacket_(desc.firstPacket),
      worldEpoch_(desc.worldEpoch) {
}

void NetClientTicks::SetSettings(const NetTickClockSettings& settings) noexcept {
    const uint64 tickNs = settings_.tickNs;
    settings_ = settings;
    settings_.tickNs = tickNs;
    ApplyTimeScale();
}

void NetClientTicks::ApplyTimeScale() noexcept {
    NetTickClockSettings applied = settings_;
    // 0이면 tick이 흐르지 않는다. Update가 아무것도 정하지 않는다.
    if (timeScale_ > 0.0F) {
        applied.tickNs = ScaleTickNs(settings_.tickNs, timeScale_);
    }

    clock_.SetSettings(applied);
}

void NetClientTicks::OnServerTick(NetTick tick, uint64 arrivalNs) noexcept {
    if (tick > newestServerTick_) {
        newestServerTick_ = tick;
        serverTickNs_ = arrivalNs;
    }
}

NetFrameOutcome NetClientTicks::ReadClock(NetBitReader& reader, uint64 arrivalNs,
                                          uint64 nowNs) noexcept {
    NetClockFrame frame;
    if (!ReadClockFrame(reader, frame)) {
        return NetFrameOutcome::Rejected;
    }

    if (frame.worldEpoch != (worldEpoch_ & NetWorldEpochMask)) {
        return NetFrameOutcome::Accepted;
    }

    // 구성은 실은 것끼리만 견준다. 서버는 이 패킷이 닿았으면 다시 보내지 않으므로, 구성 없이 나간
    // 뒤의 Clock이 먼저 왔어도 버리면 안 된다. 번호는 한 바퀴 돌 수 있어 tick이 같을 때만 쓴다.
    const bool isNewer = frame.serverTick > layoutTick_ ||
                         (frame.serverTick == layoutTick_ &&
                          static_cast<int8>(frame.layout.version - layout_.version) > 0);
    if (frame.hasLayout && isNewer) {
        layoutRevision_ += layoutRevision_ == 0 || !(frame.layout == layout_) ? 1 : 0;
        layout_ = frame.layout;
        layoutTick_ = frame.serverTick;
    }

    // tick이 같은 둘은 차례를 모른다. 멈춘 서버는 계속 알리므로 뒤바뀌어도 곧 맞는다.
    if (frame.serverTick < newestClock_) {
        return NetFrameOutcome::Accepted;
    }

    newestClock_ = frame.serverTick;
    control_ = frame.hasControl ? NetControlReport{.tick = frame.serverTick,
                                                   .version = frame.layout.version,
                                                   .isComplete = frame.isComplete,
                                                   .usedInput = frame.usedInput}
                                : NetControlReport{};
    OnServerTick(frame.serverTick, arrivalNs);
    if (frame.paused != paused_ || frame.timeScale != timeScale_) {
        paused_ = frame.paused;
        timeScale_ = frame.timeScale;
        ApplyTimeScale();
        // 멈췄던 시간이 앞섬에 섞이지 않게 한다.
        clock_.Clear();
    }

    if (frame.hasMargin) {
        clock_.OnReport(frame.margin, frame.marginTick, nowNs);
    }

    return NetFrameOutcome::Accepted;
}

void NetClientTicks::Start(uint64 roundTripNs, uint64 variationNs, uint64 stepCount,
                           uint64 nowNs) noexcept {
    Place(FirstTick(roundTripNs, variationNs, nowNs), stepCount);
    started_ = true;
}

NetTick NetClientTicks::FirstTick(uint64 roundTripNs, uint64 variationNs,
                                  uint64 nowNs) const noexcept {
    NetTickClockSettings scaled = settings_;
    if (timeScale_ > 0.0F) {
        scaled.tickNs = ScaleTickNs(settings_.tickNs, timeScale_);
    }

    // 멈춘 서버의 tick은 그사이 나아가지 않았다.
    const bool flows = !paused_ && timeScale_ > 0.0F;
    return NetTickClock::FirstTick(scaled, {.serverTick = newestServerTick_,
                                            .arrivalNs = flows ? serverTickNs_ : nowNs,
                                            .roundTripNs = roundTripNs,
                                            .variationNs = variationNs,
                                            .nowNs = nowNs});
}

void NetClientTicks::Place(NetTick first, uint64 stepCount) noexcept {
    firstTick_ = first;
    base_ = first.value - 1 - stepCount;
    newestSent_ = NetTick(firstTick_.value - 1);
    position_ = {.tick = newestSent_};
    arrived_ = NumericLimits<uint64>::Max();
}

void NetClientTicks::Advance(uint64 stepCount, double alpha) noexcept {
    if (started_) {
        position_ = {.tick = TickAt(stepCount), .fraction = alpha};
    }
}

bool NetClientTicks::WriteInput(NetPacketWriter& packet, uint64 nowNs, uint32 redundancy,
                                const NetInputHistory* history) noexcept {
    // 장부가 가득 찼으면 다음 frame에 보낸다. 항목이 없는 다른 frame까지 막지 않는다.
    if (!started_ || position_.tick <= newestSent_ || !packet.HasLedgerSpace()) {
        return false;
    }

    if (position_.tick - newestSent_ > int64{MostUnsentTicks}) {
        newestSent_ = NetTick(position_.tick.value - MostUnsentTicks);
        arrived_ = NumericLimits<uint64>::Max();
    }

    // 번호가 이어져야 하므로, 도착을 모르는 것 가운데 가장 낡은 것까지 통째로 싣는다.
    uint64 again = 0;
    const uint64 sent = newestSent_.value + 1 - firstTick_.value;
    for (uint64 back = math::Min(math::Min(uint64{redundancy}, sent), TrackedTicks); back > 0;
         --back) {
        if ((arrived_ >> (back - 1) & 1) == 0) {
            again = back;
            break;
        }
    }

    // 처음 보내는 것은 낡은 것부터 드는 만큼 싣고 나머지는 다음 패킷에 잇는다. 한 frame에 스텝이
    // 여럿이면 첫 스텝에 눌림이 있다. 자리가 모자라 빼는 것은 겹쳐 싣는 것뿐이다.
    NetBitWriter& bits = packet.BeginFrame(NetFrameKind::Input);
    // 하나도 들지 않으면 그 하나가 넘쳐 frame이 취소된다.
    const uint32 fresh = math::Max(
        CountInputTicksThatFit(newestSent_ + 1, static_cast<uint64>(position_.tick - newestSent_),
                               history, bits.RemainingBits()),
        1U);
    const NetTick newest = newestSent_ + fresh;
    const uint32 count = WriteInputFrame(
        bits,
        {.worldEpoch = worldEpoch_,
         .newest = newest,
         .count = static_cast<uint32>(math::Min(fresh + again, uint64{NetMaxInputTicks}))},
        history);
    packet.Track(
        NetPacketItem{.kind = NetInputItemKind, .first = newest.ToWire(), .second = count});
    if (!packet.EndFrame()) {
        return true;
    }

    // 나뉘어 간 것도 같은 때의 시계로 적는다.
    const auto left = static_cast<uint64>(position_.tick - newest);
    clock_.OnSent(newestSent_ + 1,
                  {.tick = newest, .fraction = static_cast<double>(left) + position_.fraction},
                  nowNs);
    arrived_ = arrived_ << fresh;
    newestSent_ = newest;
    return left > 0;
}

void NetClientTicks::OnPacketFate(const NetPacketFate& fate) noexcept {
    if (!fate.delivered || fate.number < firstPacket_) {
        return;
    }

    for (const NetPacketItem& item : fate.items) {
        const auto newest = static_cast<uint64>(newestSent_ - NetTick::FromWire(item.first));
        if (item.kind != NetInputItemKind || newest >= TrackedTicks) {
            continue;
        }

        arrived_ |= ((uint64{1} << item.second) - 1) << newest;
    }
}

NetClientTickState NetClientTicks::Update(uint64 roundTripNs, uint64 variationNs,
                                          uint64 nowNs) noexcept {
    NetClientTickState state{.held = !started_, .paused = paused_, .timeScale = timeScale_};
    if (!started_ || paused_ || timeScale_ <= 0.0F) {
        held_ = false;
        return state;
    }

    const NetTickAdjustment next = clock_.Update(position_, nowNs);
    counts_.holds += next.held && !held_ ? 1 : 0;
    held_ = next.held;
    if (next.restart) {
        // tick은 줄지 않는다. 그사이의 입력은 만들지 않는다.
        const NetTick wanted = FirstTick(roundTripNs, variationNs, nowNs);
        const NetTick first = wanted > position_.tick ? wanted : position_.tick + 1;
        const uint64 stepCount = position_.tick.value - base_;
        ++counts_.restarts;
        Place(first, stepCount);
        clock_.Clear();
    } else if (next.jump != 0) {
        ++counts_.jumps;
        counts_.jumpedTicks += next.jump;
        base_ += next.jump;
        position_.tick = position_.tick + next.jump;
    }

    state.scale = next.scale;
    state.held = next.held;
    return state;
}

} // namespace rocks::net

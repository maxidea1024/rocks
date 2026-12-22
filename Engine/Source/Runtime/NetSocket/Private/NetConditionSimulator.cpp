#include <NetSocket/NetConditionSimulator.h>

#include <Base/Compiler.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/HashMap.h>
#include <Core/Math/RandomStream.h>
#include <NetBase/NetBits.h>
#include <NetSocket/NetSocketStats.h>
#include <Platform/PlatformMath.h>
#include <Platform/Sync.h>

#include "NetHeldPacket.h"

namespace rocks::net {

const char* NetSimulationPresetName(NetSimulationPreset preset) noexcept {
    static constexpr const char* Names[NetSimulationPresetCount] = {"None", "Good",   "Average",
                                                                    "Poor", "Mobile", "Terrible"};
    const uint8 index = static_cast<uint8>(preset);
    return index < NetSimulationPresetCount ? Names[index] : "Unknown";
}

NetSimulationConditions NetSimulationPresetConditions(NetSimulationPreset preset) noexcept {
    NetSimulationConditions result;
    switch (preset) {
    case NetSimulationPreset::None:
        break;
    case NetSimulationPreset::Good:
        result.delayMs = 20.0F;
        result.jitterMs = 2.0F;
        break;
    case NetSimulationPreset::Average:
        result.delayMs = 60.0F;
        result.jitterMs = 10.0F;
        result.lossPercent = 1.0F;
        break;
    case NetSimulationPreset::Poor:
        result.delayMs = 120.0F;
        result.jitterMs = 30.0F;
        result.lossPercent = 3.0F;
        result.lossBurst = 2.0F;
        break;
    case NetSimulationPreset::Mobile:
        result.delayMs = 90.0F;
        result.jitterMs = 40.0F;
        result.lossPercent = 2.0F;
        result.lossBurst = 4.0F;
        result.reorderPercent = 1.0F;
        break;
    case NetSimulationPreset::Terrible:
        result.delayMs = 250.0F;
        result.jitterMs = 80.0F;
        result.lossPercent = 10.0F;
        result.lossBurst = 4.0F;
        result.duplicatePercent = 1.0F;
        break;
    }

    return result;
}

#if ROCKS_WITH_NET_SIMULATION

namespace {

constexpr float FullPercent = 100.0F;
constexpr double NanosecondsPerMillisecond = 1e6;
constexpr double SimulatorNanosecondsPerSecond = 1e9;
// 지연과 흔들림의 상한이다(한 시간). 시각 계산이 넘치지 않게 한다.
constexpr float MaxSimulatedMs = 3'600'000.0F;
constexpr double ReorderMinimumMs = 20.0;
constexpr double ReorderRangeMs = 40.0;
// 상한이 있을 때 한꺼번에 지나갈 수 있는 양이다: 1/8초치, 적어도 큰 datagram 둘.
constexpr double RateBurstSeconds = 0.125;
constexpr double RateMinimumBurstBytes = 3000.0;
// 붙잡는 패킷 수의 상한이다. 넘치면 버린다.
constexpr usize MaxHeldPackets = 65536;
// 상태를 따로 갖는 상대 수의 상한이다. 위조한 출발 주소가 메모리를 채우지 못하게 한다. 넘친 상대는
// 한 상태를 나눠 쓴다.
constexpr usize MaxSimulatedPeers = 4096;
// 주소에서 난수 stream을 고르는 해시의 둘째 seed다. 실행마다 같아야 결과가 다시 나온다.
constexpr uint64 PeerStreamSalt = 0x4e65'7453'696d'5031;
constexpr double UInt32Range = 4294967296.0;

float ClampPercent(float value) noexcept {
    return value > 0.0F ? (value < FullPercent ? value : FullPercent) : 0.0F;
}

float ClampNonNegative(float value) noexcept {
    return value > 0.0F && platform::PlatformMath::IsFinite(value) ? value : 0.0F;
}

float ClampMilliseconds(float value) noexcept {
    const float positive = ClampNonNegative(value);
    return positive < MaxSimulatedMs ? positive : MaxSimulatedMs;
}

NetSimulationConditions Sanitize(const NetSimulationConditions& source) noexcept {
    NetSimulationConditions result = source;
    result.lossPercent = ClampPercent(source.lossPercent);
    result.lossBurst = ClampNonNegative(source.lossBurst);
    result.delayMs = ClampMilliseconds(source.delayMs);
    result.jitterMs = ClampMilliseconds(source.jitterMs);
    result.reorderPercent = ClampPercent(source.reorderPercent);
    result.duplicatePercent = ClampPercent(source.duplicatePercent);
    result.corruptPercent = ClampPercent(source.corruptPercent);
    return result;
}

bool ChangesTraffic(const NetSimulationConditions& conditions) noexcept {
    return conditions.lossPercent > 0.0F || conditions.delayMs > 0.0F ||
           conditions.jitterMs > 0.0F || conditions.reorderPercent > 0.0F ||
           conditions.duplicatePercent > 0.0F || conditions.corruptPercent > 0.0F ||
           conditions.rateLimitBytesPerSecond != 0 || conditions.blocked;
}

// 패킷마다 뽑는 난수다. 조건과 무관하게 언제나 모두 뽑는다. 각 값은 [0, 1)이다.
struct PacketDraws {
    explicit PacketDraws(RandomStream& random) noexcept
        : loss(Next(random)), jitter(Next(random)), reorder(Next(random)),
          reorderDelay(Next(random)), duplicate(Next(random)), duplicateDelay(Next(random)),
          corrupt(Next(random)), corruptBit(Next(random)) {
    }

    static double Next(RandomStream& random) noexcept {
        return random.NextUInt32() / UInt32Range;
    }

    double loss;
    double jitter;
    double reorder;
    double reorderDelay;
    double duplicate;
    double duplicateDelay;
    double corrupt;
    double corruptBit;
};

bool Chosen(double draw, float percent) noexcept {
    return draw * FullPercent < percent;
}

// 한 상대·한 방향의 진행 상태다.
struct FlowState {
    explicit FlowState(RandomStream stream) noexcept : random(stream) {
    }

    RandomStream random;
    bool losing = false;
    bool tokensReady = false;
    double tokens = 0.0;
    uint64 tokenTimeNs = 0;
    uint64 lastDueNs = 0;
};

// 두 상태(정상·손실) 모델이다. 손실 상태의 평균 길이가 burst이고 전체 손실률이 percent가 되도록
// 넘어갈 확률을 정한다.
bool RollLoss(FlowState& flow, const NetSimulationConditions& conditions, double draw) noexcept {
    const double rate = conditions.lossPercent / FullPercent;
    if (rate <= 0.0 || rate >= 1.0) {
        flow.losing = rate >= 1.0;
        return flow.losing;
    }

    const double burst = conditions.lossBurst;
    // 독립일 때의 평균 길이다. 이보다 짧게는 만들 수 없다.
    const double independent = 1.0 / (1.0 - rate);
    if (burst <= 1.0 || burst <= independent) {
        flow.losing = draw < rate;
        return flow.losing;
    }

    flow.losing = flow.losing ? draw < 1.0 - 1.0 / burst : draw < rate / (burst * (1.0 - rate));
    return flow.losing;
}

// 상한을 넘는 패킷이면 false다.
bool TakeTokens(FlowState& flow, uint32 bytesPerSecond, usize bytes, uint64 nowNs) noexcept {
    const double share = bytesPerSecond * RateBurstSeconds;
    const double burst = share > RateMinimumBurstBytes ? share : RateMinimumBurstBytes;
    if (!flow.tokensReady) {
        flow.tokensReady = true;
        flow.tokens = burst;
        flow.tokenTimeNs = nowNs;
    }

    if (nowNs > flow.tokenTimeNs) {
        flow.tokens += static_cast<double>(nowNs - flow.tokenTimeNs) *
                       (bytesPerSecond / SimulatorNanosecondsPerSecond);
        flow.tokenTimeNs = nowNs;
    }

    if (flow.tokens > burst) {
        flow.tokens = burst;
    }

    if (flow.tokens < static_cast<double>(bytes)) {
        return false;
    }

    flow.tokens -= static_cast<double>(bytes);
    return true;
}

uint64 MillisecondsToNs(double milliseconds) noexcept {
    return static_cast<uint64>(milliseconds * NanosecondsPerMillisecond);
}

bool GoesBefore(const NetHeldPacket& left, const NetHeldPacket& right) noexcept {
    return left.dueNs != right.dueNs ? left.dueNs < right.dueNs : left.order < right.order;
}

// 내보낼 순서의 최소 heap이다.
class HeldQueue {
public:
    HeldQueue() noexcept : packets_(NetAllocator()) {
    }

    NetHeldPacket* First() const noexcept {
        return packets_.IsEmpty() ? nullptr : packets_[0];
    }

    // 다음 Push가 실패하지 않게 한다.
    bool ReserveOne() noexcept {
        return packets_.TryEnsureCapacity(packets_.Size() + 1).IsOk();
    }

    bool Push(NetHeldPacket& packet) noexcept {
        if (!packets_.TryPushBack(&packet)) {
            return false;
        }

        usize index = packets_.Size() - 1;
        while (index != 0) {
            const usize parent = (index - 1) / 2;
            if (!GoesBefore(*packets_[index], *packets_[parent])) {
                break;
            }

            Exchange(index, parent);
            index = parent;
        }

        return true;
    }

    void PopFirst() noexcept {
        const usize last = packets_.Size() - 1;
        packets_[0] = packets_[last];
        (void)packets_.TryPopBack();
        usize index = 0;
        while (true) {
            usize earliest = index;
            for (usize child = index * 2 + 1; child <= index * 2 + 2 && child < last; ++child) {
                if (GoesBefore(*packets_[child], *packets_[earliest])) {
                    earliest = child;
                }
            }

            if (earliest == index) {
                return;
            }

            Exchange(index, earliest);
            index = earliest;
        }
    }

private:
    void Exchange(usize left, usize right) noexcept {
        NetHeldPacket* const packet = packets_[left];
        packets_[left] = packets_[right];
        packets_[right] = packet;
    }

    Array<NetHeldPacket*> packets_;
};

} // namespace

struct NetConditionSimulator::State {
    struct Peer {
        Peer(uint64 seed, const NetAddress& address) noexcept
            : flows{MakeFlow(seed, address, Flow::Incoming),
                    MakeFlow(seed, address, Flow::Outgoing)} {
        }

        static FlowState MakeFlow(uint64 seed, const NetAddress& address, Flow flow) noexcept {
            const uint64 stream = HashNetAddress(HashSeed{PeerStreamSalt, 0}, address);
            return FlowState(RandomStream(seed, stream * FlowCount + static_cast<uint64>(flow)));
        }

        bool hasConditions = false;
        NetSimulationConditions conditions;
        FlowState flows[FlowCount];
    };

    using PeerMap = HashMap<NetAddress, Peer, SeededHash<NetAddress>>;

    State() noexcept : peers(NetAllocator()), shared(0, NetAddress()) {
    }

    // 상대의 상태를 찾거나 만든다. 자리가 없으면 나눠 쓰는 상태다.
    Peer& FindPeer(const NetAddress& address) noexcept {
        if (Peer* found = peers.Find(address)) {
            return *found;
        }

        if (peers.Count() >= MaxSimulatedPeers) {
            return shared;
        }

        auto added = peers.FindOrAdd(address, Peer(seed, address));
        return added ? *added.Value().value : shared;
    }

    // mutex를 쥐고, 조건·붙잡은 패킷이 바뀔 때마다 부른다.
    void UpdateActive() noexcept {
        const bool needed = ChangesTraffic(conditions) || peerConditionCount != 0 ||
                            heldCount != 0 || frozenUntilNs != 0;
        active.Store<platform::MemoryOrder::Release>(needed);
    }

    bool Hold(Flow flow, const NetAddress& peer, Span<const uint8> bytes, uint64 dueNs,
              const PacketDraws& draws, bool corrupt) noexcept {
        HeldQueue& queue = queues[static_cast<usize>(flow)];
        if (heldCount >= MaxHeldPackets || !queue.ReserveOne()) {
            return false;
        }

        NetHeldPacket* packet = pool.Take(peer, bytes);
        if (packet == nullptr) {
            return false;
        }

        if (corrupt && !bytes.IsEmpty()) {
            const usize bit = static_cast<usize>(
                draws.corruptBit * static_cast<double>(bytes.Size() * NetBitsPerByte));
            packet->bytes[bit / NetBitsPerByte] ^= static_cast<uint8>(1U << bit % NetBitsPerByte);
        }

        packet->dueNs = dueNs;
        packet->order = nextOrder++;
        (void)queue.Push(*packet);
        ++heldCount;
        return true;
    }

    mutable platform::Mutex mutex;
    platform::Atomic<bool> active{false};
    NetSimulationConditions conditions;
    PeerMap peers;
    Peer shared;
    HeldQueue queues[FlowCount];
    NetHeldPacketPool pool;
    uint64 seed = 0;
    uint64 nextOrder = 0;
    uint64 frozenUntilNs = 0;
    usize heldCount = 0;
    usize peerConditionCount = 0;
};

NetConditionSimulator::NetConditionSimulator() noexcept = default;
NetConditionSimulator::~NetConditionSimulator() noexcept = default;

Result<void> NetConditionSimulator::TryInitialize() noexcept {
    auto state = UniquePtr<State>::TryMake(NetAllocator());
    if (!state) {
        return Result<void>::Failure(state.Error());
    }

    state_ = Move(state.Value());
    return Result<void>::Success();
}

void NetConditionSimulator::SetSeed(uint64 seed) noexcept {
    State& state = *state_;
    platform::LockGuard guard(state.mutex);
    state.seed = seed;
    state.shared = State::Peer(seed, NetAddress());
    state.peers.ForEach([seed](const NetAddress& address, State::Peer& peer) noexcept {
        State::Peer fresh(seed, address);
        fresh.hasConditions = peer.hasConditions;
        fresh.conditions = peer.conditions;
        // 이미 붙잡은 패킷보다 먼저 나가지 않게 순서의 기준은 남긴다.
        for (usize flow = 0; flow < FlowCount; ++flow) {
            fresh.flows[flow].lastDueNs = peer.flows[flow].lastDueNs;
        }

        peer = fresh;
    });
}

void NetConditionSimulator::SetConditions(const NetSimulationConditions& conditions) noexcept {
    platform::LockGuard guard(state_->mutex);
    state_->conditions = Sanitize(conditions);
    state_->UpdateActive();
}

NetSimulationConditions NetConditionSimulator::Conditions() const noexcept {
    platform::LockGuard guard(state_->mutex);
    return state_->conditions;
}

Result<void>
NetConditionSimulator::TrySetPeerConditions(const NetAddress& peer,
                                            const NetSimulationConditions& conditions) noexcept {
    State& state = *state_;
    platform::LockGuard guard(state.mutex);
    auto added = state.peers.FindOrAdd(peer, State::Peer(state.seed, peer));
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    State::Peer& target = *added.Value().value;
    state.peerConditionCount += target.hasConditions ? 0 : 1;
    target.hasConditions = true;
    target.conditions = Sanitize(conditions);
    state.UpdateActive();
    return Result<void>::Success();
}

void NetConditionSimulator::ClearPeerConditions(const NetAddress& peer) noexcept {
    platform::LockGuard guard(state_->mutex);
    State::Peer* found = state_->peers.Find(peer);
    if (found == nullptr || !found->hasConditions) {
        return;
    }

    found->hasConditions = false;
    --state_->peerConditionCount;
    state_->UpdateActive();
}

void NetConditionSimulator::FreezeUntil(uint64 untilNs) noexcept {
    platform::LockGuard guard(state_->mutex);
    state_->frozenUntilNs = untilNs;
    state_->UpdateActive();
}

uint32 NetConditionSimulator::HeldCount() const noexcept {
    platform::LockGuard guard(state_->mutex);
    return static_cast<uint32>(state_->heldCount);
}

bool NetConditionSimulator::IsActive() const noexcept {
    return state_->active.Load<platform::MemoryOrder::Acquire>();
}

void NetConditionSimulator::Submit(Flow flow, const NetAddress& peer, Span<const uint8> bytes,
                                   uint64 nowNs, NetStatBlock& stats) noexcept {
    State& state = *state_;
    platform::LockGuard guard(state.mutex);
    State::Peer& target = state.FindPeer(peer);
    FlowState& progress = target.flows[static_cast<usize>(flow)];
    const PacketDraws draws(progress.random);

    NetSimulationConditions conditions =
        target.hasConditions ? target.conditions : state.conditions;
    const NetSimulationDirection other = flow == Flow::Incoming ? NetSimulationDirection::Outgoing
                                                                : NetSimulationDirection::Incoming;
    if (conditions.direction == other) {
        conditions = NetSimulationConditions{};
    }

    const bool lost = RollLoss(progress, conditions, draws.loss);
    if (conditions.blocked || lost ||
        (conditions.rateLimitBytesPerSecond != 0 &&
         !TakeTokens(progress, conditions.rateLimitBytesPerSecond, bytes.Size(), nowNs))) {
        stats.Add(StatSocketSimDropped);
        return;
    }

    const double sway = conditions.jitterMs * (draws.jitter * 2.0 - 1.0);
    const double delay = conditions.delayMs + sway;
    uint64 dueNs = nowNs + MillisecondsToNs(delay > 0.0 ? delay : 0.0);
    if (dueNs < progress.lastDueNs) {
        dueNs = progress.lastDueNs;
    }

    if (Chosen(draws.reorder, conditions.reorderPercent)) {
        // 기준 시각을 옮기지 않으므로 뒤 패킷이 앞질러 간다.
        dueNs += MillisecondsToNs(ReorderMinimumMs + ReorderRangeMs * draws.reorderDelay);
    } else {
        progress.lastDueNs = dueNs;
    }

    const bool corrupt = Chosen(draws.corrupt, conditions.corruptPercent);
    if (!state.Hold(flow, peer, bytes, dueNs, draws, corrupt)) {
        stats.Add(StatSocketSimDropped);
    }

    if (Chosen(draws.duplicate, conditions.duplicatePercent)) {
        const uint64 laterNs = dueNs + MillisecondsToNs(conditions.jitterMs * draws.duplicateDelay);
        (void)state.Hold(flow, peer, bytes, laterNs, draws, false);
    }

    state.UpdateActive();
}

NetHeldPacket* NetConditionSimulator::TakeDue(Flow flow, uint64 nowNs) noexcept {
    State& state = *state_;
    platform::LockGuard guard(state.mutex);
    if (nowNs < state.frozenUntilNs) {
        return nullptr;
    }

    state.frozenUntilNs = 0;
    HeldQueue& queue = state.queues[static_cast<usize>(flow)];
    NetHeldPacket* packet = queue.First();
    if (packet == nullptr || packet->dueNs > nowNs) {
        state.UpdateActive();
        return nullptr;
    }

    // 다 쓰고 Recycle할 때까지 붙잡은 수에 든다. 그 사이의 새 패킷이 시뮬레이터를 건너뛰어 앞지르지
    // 않는다.
    queue.PopFirst();
    return packet;
}

void NetConditionSimulator::Recycle(NetHeldPacket& packet) noexcept {
    platform::LockGuard guard(state_->mutex);
    state_->pool.Return(packet);
    --state_->heldCount;
    state_->UpdateActive();
}

void NetConditionSimulator::PutBack(Flow flow, NetHeldPacket& packet) noexcept {
    platform::LockGuard guard(state_->mutex);
    // 방금 뺀 자리이므로 용량이 남아 있다. 그 사이 다른 스레드가 채워 늘리지 못했을 때만 버린다.
    if (!state_->queues[static_cast<usize>(flow)].Push(packet)) {
        state_->pool.Return(packet);
        --state_->heldCount;
        state_->UpdateActive();
    }
}

uint64 NetConditionSimulator::NextDueNs() const noexcept {
    platform::LockGuard guard(state_->mutex);
    uint64 due = NumericLimits<uint64>::Max();
    for (const HeldQueue& queue : state_->queues) {
        const NetHeldPacket* packet = queue.First();
        if (packet != nullptr && packet->dueNs < due) {
            due = packet->dueNs;
        }
    }

    return due < state_->frozenUntilNs ? state_->frozenUntilNs : due;
}

#endif

} // namespace rocks::net

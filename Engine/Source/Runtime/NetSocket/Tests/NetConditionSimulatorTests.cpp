#include <TestSupport/Test.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <NetBase/NetMemory.h>
#include <NetSocket/NetConditionSimulator.h>
#include <NetSocket/NetSocketStats.h>
#include <NetTestFixtures/NetTestBed.h>
#include <Platform/Memory.h>
#include <Platform/Sync.h>

#if ROCKS_WITH_NET_SIMULATION

namespace rocks::net::test {
namespace net_condition_simulator_tests_file {
namespace {

constexpr uint64 Millisecond = 1'000'000;

struct Arrival {
    uint32 number = 0;
    uint64 timeNs = 0;
    bool intact = true;
};

// 번호를 실은 datagram이다. 나머지 byte는 번호에서 만들어 뒤집힌 bit를 찾는다.
struct NumberedPayload {
    explicit NumberedPayload(uint32 number) noexcept {
        for (usize index = 0; index < sizeof(bytes); ++index) {
            bytes[index] = static_cast<uint8>(number >> (index % 4) * 8);
        }
    }

    uint8 bytes[16];
};

bool SendNumber(NetTestEndpoint& from, const NetAddress& to, uint32 number) noexcept {
    const NumberedPayload payload(number);
    const NetSendDatagram datagram{to, Span<const uint8>(payload.bytes)};
    auto sent = from.socket.TrySend(Span<const NetSendDatagram>(&datagram, 1), from.stats);
    return sent && sent.Value() == 1;
}

bool Drain(NetTestEndpoint& endpoint, Array<Arrival>& arrivals) noexcept {
    uint8 buffers[8][32];
    NetReceiveSlot slots[8];
    for (usize index = 0; index < 8; ++index) {
        slots[index].buffer = Span<uint8>(buffers[index]);
    }

    while (true) {
        auto received = endpoint.socket.TryReceive(Span<NetReceiveSlot>(slots), endpoint.stats);
        if (!received) {
            return false;
        }

        if (received.Value().count == 0) {
            return true;
        }

        for (const NetReceiveSlot& slot :
             Span<NetReceiveSlot>(slots).Left(received.Value().count)) {
            Arrival arrival;
            for (usize index = 0; index < 4; ++index) {
                arrival.number |= uint32{slot.buffer[index]} << index * 8;
            }

            const NumberedPayload expected(arrival.number);
            arrival.intact =
                platform::MemoryEquals(expected.bytes, slot.buffer.Data(), sizeof(expected.bytes));
            arrival.timeNs = slot.receiveTimeNs;
            if (!arrivals.TryPushBack(arrival)) {
                return false;
            }
        }
    }
}

// 클라이언트가 1 ms마다 하나씩 보낸 뒤 서버에 도착한 것을 모은다.
bool RunTraffic(const NetTestBedDesc& desc, uint32 count, Array<Arrival>& arrivals) noexcept {
    NetTestBed bed;
    if (!bed.TryInitialize(desc)) {
        return false;
    }

    for (uint32 number = 0; number < count + 1000; ++number) {
        if (number < count &&
            !SendNumber(bed.Client(0), bed.Server().socket.LocalAddress(), number)) {
            return false;
        }

        bed.Network().Advance(Millisecond);
        // 붙잡은 송신 패킷은 그 소켓을 부를 때 나간다.
        auto pumped = bed.Client(0).socket.TryReceive({}, bed.Client(0).stats);
        if (!pumped || !Drain(bed.Server(), arrivals)) {
            return false;
        }
    }

    return true;
}

bool SameArrivals(const Array<Arrival>& left, const Array<Arrival>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index].number != right[index].number ||
            left[index].timeNs != right[index].timeNs) {
            return false;
        }
    }

    return true;
}

// 도착하지 않은 번호 가운데 이어진 구간의 수와 전체 수다.
struct LossRuns {
    uint32 lost = 0;
    uint32 runs = 0;
};

LossRuns CountLoss(const Array<Arrival>& arrivals, uint32 count) noexcept {
    LossRuns result;
    uint32 expected = 0;
    const auto skipTo = [&](uint32 number) noexcept {
        result.lost += number - expected;
        result.runs += number > expected ? 1 : 0;
        expected = number + 1;
    };
    for (const Arrival& arrival : arrivals) {
        skipTo(arrival.number);
    }

    skipTo(count);
    return result;
}

} // namespace

TEST(NetSimulation_NeutralConditionsPassThrough) {
    Array<Arrival> arrivals(NetAllocator());
    REQUIRE(RunTraffic({}, 100, arrivals));
    REQUIRE(arrivals.Size() == 100);
    for (uint32 index = 0; index < 100; ++index) {
        CHECK(arrivals[index].number == index && arrivals[index].intact);
    }
}

TEST(NetSimulation_SameSeedGivesTheSameResult) {
    NetTestBedDesc desc;
    desc.seed = 77;
    desc.conditions = NetSimulationPresetConditions(NetSimulationPreset::Terrible);
    desc.conditions.reorderPercent = 5.0F;
    Array<Arrival> first(NetAllocator());
    Array<Arrival> second(NetAllocator());
    Array<Arrival> other(NetAllocator());
    REQUIRE(RunTraffic(desc, 1000, first) && RunTraffic(desc, 1000, second));
    CHECK(SameArrivals(first, second));
    desc.seed = 78;
    REQUIRE(RunTraffic(desc, 1000, other));
    CHECK(!SameArrivals(first, other));
}

TEST(NetSimulation_DelayAndJitterKeepOrder) {
    NetTestBedDesc desc;
    desc.conditions.delayMs = 50.0F;
    desc.conditions.jitterMs = 20.0F;
    Array<Arrival> arrivals(NetAllocator());
    REQUIRE(RunTraffic(desc, 500, arrivals));
    REQUIRE(arrivals.Size() == 500);
    const uint64 startNs = NetMemoryNetworkDesc{}.startTimeNs;
    uint64 smallest = NumericLimits<uint64>::Max();
    uint64 largest = 0;
    for (uint32 index = 0; index < 500; ++index) {
        CHECK(arrivals[index].number == index);
        const uint64 delay = arrivals[index].timeNs - (startNs + index * Millisecond);
        smallest = delay < smallest ? delay : smallest;
        largest = delay > largest ? delay : largest;
    }

    // 도착 시각은 1 ms 단위의 pump 때 찍힌다.
    CHECK(smallest >= 30 * Millisecond && largest <= 71 * Millisecond);
    CHECK(largest > smallest);
}

TEST(NetSimulation_LossRateHoldsForAnyBurst) {
    constexpr uint32 Count = 20000;
    float previousLength = 0.0F;
    for (const float burst : {1.0F, 3.0F, 8.0F}) {
        NetTestBedDesc desc;
        desc.conditions.lossPercent = 10.0F;
        desc.conditions.lossBurst = burst;
        Array<Arrival> arrivals(NetAllocator());
        REQUIRE(RunTraffic(desc, Count, arrivals));
        const LossRuns loss = CountLoss(arrivals, Count);
        CHECK(loss.lost == Count - arrivals.Size());
        CHECK(loss.lost > Count / 10 * 8 / 10 && loss.lost < Count / 10 * 12 / 10);
        const float length = static_cast<float>(loss.lost) / static_cast<float>(loss.runs);
        CHECK(length > previousLength);
        const float expected = burst > 1.0F ? burst : 1.0F / 0.9F;
        CHECK(length > expected * 0.8F && length < expected * 1.2F);
        previousLength = length;
    }
}

TEST(NetSimulation_ChangingOneConditionKeepsTheOthers) {
    // 지연을 더해도 사라지는 패킷은 같다.
    NetTestBedDesc desc;
    desc.conditions.lossPercent = 20.0F;
    Array<Arrival> plain(NetAllocator());
    REQUIRE(RunTraffic(desc, 1000, plain));
    desc.conditions.delayMs = 30.0F;
    desc.conditions.jitterMs = 5.0F;
    Array<Arrival> delayed(NetAllocator());
    REQUIRE(RunTraffic(desc, 1000, delayed));
    REQUIRE(plain.Size() == delayed.Size());
    for (usize index = 0; index < plain.Size(); ++index) {
        CHECK(plain[index].number == delayed[index].number);
    }
}

TEST(NetSimulation_ReorderDuplicateAndCorrupt) {
    NetTestBedDesc desc;
    desc.conditions.reorderPercent = 10.0F;
    Array<Arrival> reordered(NetAllocator());
    REQUIRE(RunTraffic(desc, 2000, reordered));
    REQUIRE(reordered.Size() == 2000);
    uint32 late = 0;
    uint32 highest = 0;
    for (const Arrival& arrival : reordered) {
        late += arrival.number < highest ? 1 : 0;
        highest = arrival.number > highest ? arrival.number : highest;
    }

    CHECK(late > 120 && late < 280);

    desc.conditions = {};
    desc.conditions.duplicatePercent = 100.0F;
    Array<Arrival> doubled(NetAllocator());
    REQUIRE(RunTraffic(desc, 50, doubled));
    CHECK(doubled.Size() == 100);

    desc.conditions = {};
    desc.conditions.corruptPercent = 100.0F;
    Array<Arrival> corrupted(NetAllocator());
    REQUIRE(RunTraffic(desc, 50, corrupted));
    REQUIRE(corrupted.Size() == 50);
    for (const Arrival& arrival : corrupted) {
        CHECK(!arrival.intact);
    }
}

TEST(NetSimulation_RateLimitDropsTheExcess) {
    // 16 byte를 1 ms마다 보내면 16,000 byte/s다. 절반만 지나간다.
    NetTestBedDesc desc;
    desc.conditions.rateLimitBytesPerSecond = 8000;
    Array<Arrival> arrivals(NetAllocator());
    REQUIRE(RunTraffic(desc, 4000, arrivals));
    // 처음에 허용한 몫(3,000 byte)을 더해 (3,000 + 32,000) / 16개다.
    CHECK(arrivals.Size() > 2150 && arrivals.Size() < 2220);
}

TEST(NetSimulation_DirectionPeerFreezeAndBlock) {
    NetTestBed bed;
    REQUIRE(bed.TryInitialize({.clientCount = 2}));
    NetTestEndpoint& server = bed.Server();
    NetConditionSimulator* simulator = server.socket.Simulator();
    REQUIRE(simulator != nullptr);
    const NetAddress serverAddress = server.socket.LocalAddress();
    const NetAddress blockedPeer = bed.Client(0).socket.LocalAddress();
    const NetAddress openPeer = bed.Client(1).socket.LocalAddress();

    // 한 상대만 막는다.
    NetSimulationConditions blocked;
    blocked.blocked = true;
    REQUIRE(simulator->TrySetPeerConditions(blockedPeer, blocked));
    Array<Arrival> arrivals(NetAllocator());
    CHECK(SendNumber(bed.Client(0), serverAddress, 1) &&
          SendNumber(bed.Client(1), serverAddress, 2));
    REQUIRE(Drain(server, arrivals));
    CHECK(arrivals.Size() == 1 && arrivals[0].number == 2);
    CHECK(server.stats.Total(StatSocketSimDropped) == 1);
    CHECK(server.stats.Total(StatSocketRecvDatagrams) == 2);

    // 나가는 방향만 막으면 들어오는 것은 온다.
    blocked.direction = NetSimulationDirection::Outgoing;
    REQUIRE(simulator->TrySetPeerConditions(blockedPeer, blocked));
    arrivals.Reset();
    CHECK(SendNumber(bed.Client(0), serverAddress, 3) && SendNumber(server, blockedPeer, 4));
    REQUIRE(Drain(server, arrivals) && Drain(bed.Client(0), arrivals));
    CHECK(arrivals.Size() == 1 && arrivals[0].number == 3);
    simulator->ClearPeerConditions(blockedPeer);

    // 멈춘 동안의 것은 쌓였다가 순서대로 나온다.
    arrivals.Reset();
    simulator->FreezeUntil(bed.Network().NowNs() + 10 * Millisecond);
    CHECK(SendNumber(server, openPeer, 5) && SendNumber(server, openPeer, 6));
    REQUIRE(Drain(bed.Client(1), arrivals));
    CHECK(arrivals.IsEmpty() && simulator->HeldCount() == 2);
    bed.Network().Advance(10 * Millisecond);
    CHECK(server.socket.TryReceive({}, server.stats));
    REQUIRE(Drain(bed.Client(1), arrivals));
    CHECK(arrivals.Size() == 2 && arrivals[0].number == 5 && arrivals[1].number == 6);
    CHECK(simulator->HeldCount() == 0);
}

TEST(NetSimulation_WaitFollowsTheNextHeldPacket) {
    NetTestBed bed;
    NetTestBedDesc desc;
    desc.conditions.delayMs = 5.0F;
    REQUIRE(bed.TryInitialize(desc));
    NetTestEndpoint& client = bed.Client(0);
    CHECK(SendNumber(client, bed.Server().socket.LocalAddress(), 1));
    auto waited = client.socket.TryWaitReadable(0);
    CHECK(waited && waited.Value() == NetWaitOutcome::TimedOut);
    bed.Network().Advance(5 * Millisecond);
    waited = client.socket.TryWaitReadable(platform::InfiniteTimeout);
    CHECK(waited && waited.Value() == NetWaitOutcome::Readable);
    CHECK(client.socket.TryReceive({}, client.stats));

    // 시뮬레이터가 안에서 깨운 것은 Wake로 보이지 않는다.
    client.socket.Wake();
    waited = client.socket.TryWaitReadable(platform::InfiniteTimeout);
    CHECK(waited && waited.Value() == NetWaitOutcome::Woken);
    waited = client.socket.TryWaitReadable(0);
    CHECK(waited && waited.Value() == NetWaitOutcome::TimedOut);
}

// 모두 버리는 동안 쏟아져도 받기는 돌아온다. 소켓에 남은 것은 다음 대기가 알린다.
TEST(NetSimulation_SwallowedFloodsReturn) {
    constexpr uint32 Count = 100;
    NetTestBed bed;
    REQUIRE(bed.TryInitialize({}));
    NetTestEndpoint& server = bed.Server();
    server.socket.Simulator()->SetConditions(
        {.lossPercent = 100.0F, .direction = NetSimulationDirection::Incoming});
    for (uint32 number = 0; number < Count; ++number) {
        CHECK(SendNumber(bed.Client(0), server.socket.LocalAddress(), number));
    }

    uint8 buffer[32];
    NetReceiveSlot slot;
    uint32 calls = 0;
    uint32 notDrained = 0;
    for (;; ++calls) {
        auto waited = server.socket.TryWaitReadable(0);
        REQUIRE(waited);
        if (waited.Value() != NetWaitOutcome::Readable) {
            break;
        }

        slot.buffer = Span<uint8>(buffer);
        auto received = server.socket.TryReceive(Span<NetReceiveSlot>(&slot, 1), server.stats);
        CHECK((received && received.Value().count == 0));
        // 남은 것을 두고 나왔으면 비었다고 하지 않는다.
        waited = server.socket.TryWaitReadable(0);
        REQUIRE((received && waited));
        CHECK((!received.Value().isDrained || waited.Value() != NetWaitOutcome::Readable));
        notDrained += received.Value().isDrained ? 0 : 1;
    }

    CHECK(notDrained != 0);

    CHECK((calls > 1 && server.stats.Total(StatSocketRecvDatagrams) == Count));
    CHECK(server.stats.Total(StatSocketSimDropped) == Count);
}

TEST(NetSimulation_BadValuesAreClamped) {
    NetTestBed bed;
    REQUIRE(bed.TryInitialize({}));
    NetConditionSimulator* simulator = bed.Client(0).socket.Simulator();
    REQUIRE(simulator != nullptr);
    NetSimulationConditions conditions;
    conditions.lossPercent = 250.0F;
    conditions.delayMs = -5.0F;
    conditions.reorderPercent = -1.0F;
    conditions.jitterMs = platform::BitCast<float>(uint32{0x7FC0'0000}); // NaN
    simulator->SetConditions(conditions);
    CHECK(simulator->Conditions().lossPercent == 100.0F);
    CHECK(simulator->Conditions().delayMs == 0.0F && simulator->Conditions().jitterMs == 0.0F);
    CHECK(simulator->Conditions().reorderPercent == 0.0F);
    conditions.delayMs = 1e20F;
    simulator->SetConditions(conditions);
    CHECK(simulator->Conditions().delayMs == 3'600'000.0F);
}

TEST(NetTestBed_TicksDoNotDrift) {
    NetTestBed bed;
    REQUIRE(bed.TryInitialize({.clientCount = 3, .tickRate = 60}));
    CHECK(bed.ClientCount() == 3 && bed.Tick() == NetTick(1));
    const uint64 startNs = bed.Network().NowNs();
    for (uint32 tick = 0; tick < 600; ++tick) {
        bed.Step();
    }

    CHECK(bed.Network().NowNs() - startNs == 10'000 * Millisecond);
    NetTestBed invalid;
    CHECK(invalid.TryInitialize({.tickRate = 0}).Error() == ErrorCode::InvalidArgument);
}

} // namespace net_condition_simulator_tests_file
} // namespace rocks::net::test

#endif

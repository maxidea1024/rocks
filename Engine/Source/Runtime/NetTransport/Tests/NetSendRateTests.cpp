#include <TestSupport/Test.h>
#include <NetTransport/NetByteWindow.h>
#include <NetTransport/NetPathValidator.h>
#include <NetTransport/NetProtocol.h>
#include <NetTransport/NetRateController.h>
#include <NetTransport/NetSendBudget.h>

namespace rocks::net::test {
namespace net_send_rate_tests_file {
namespace {

constexpr uint64 Millisecond = 1'000'000;
constexpr uint64 Second = 1'000 * Millisecond;

// tick마다 예산이 되는 만큼 가득 찬 패킷을 보낸 초당 byte다.
uint64 SpendEverything(uint32 bytesPerSecond, uint32 tickRate) noexcept {
    constexpr uint64 Seconds = 20;
    NetSendBudget budget;
    uint64 sent = 0;
    for (uint64 tick = 0; tick < Seconds * tickRate; ++tick) {
        budget.Refill(Second + tick * Second / tickRate, bytesPerSecond, 50);
        while (budget.CanSend()) {
            budget.Spend(NetMaxDatagramBytes);
            sent += NetMaxDatagramBytes;
        }
    }

    return sent / Seconds;
}

} // namespace

TEST(NetSendBudget_AverageMatchesTheRate) {
    constexpr uint32 Rates[] = {8'000, 64'000, 1'000'000};
    constexpr uint32 TickRates[] = {10, 20, 60, 144};
    for (const uint32 rate : Rates) {
        for (const uint32 tickRate : TickRates) {
            const uint64 sent = SpendEverything(rate, tickRate);
            CHECK(sent * 100 >= uint64{rate} * 97 && sent * 100 <= uint64{rate} * 103);
        }
    }
}

TEST(NetSendBudget_AStallDoesNotCauseABurst) {
    NetSendBudget budget;
    for (uint64 tick = 0; tick < 60; ++tick) {
        budget.Refill(Second + tick * Second / 60, 64'000, 50);
        budget.Spend(1067);
    }

    budget.Refill(60 * Second, 64'000, 50);
    uint32 packets = 0;
    while (budget.CanSend()) {
        budget.Spend(NetMaxDatagramBytes);
        ++packets;
    }

    // 1분 치가 아니라 몇 tick 치다.
    CHECK(packets >= 1 && packets <= 6);
}

TEST(NetSendBudget_MessagesHaveTheirOwnShare) {
    NetSendBudget budget;
    uint64 messages = 0;
    for (uint64 tick = 0; tick < 600; ++tick) {
        budget.Refill(Second + tick * Second / 60, 64'000, 25);
        while (budget.CanSendMessages()) {
            budget.SpendMessages(1000);
            messages += 1000;
        }
    }

    CHECK(messages >= 155'000 && messages <= 165'000);
}

TEST(NetRate_LowersOnLossAndRecovers) {
    NetRateController rate;
    uint64 now = Second;
    rate.Reset({}, now);
    CHECK(rate.BytesPerSecond() == 64'000 && !rate.IsDue(now) && rate.IsDue(now + Second / 2));
    // 표본이 적은 손실률은 믿지 않는다.
    CHECK(rate.Evaluate({.lossPercent = 25.0, .lossSampleCount = 4}, now) == NetRateChange::None);
    CHECK(rate.Evaluate({.lossPercent = 6.0, .lossSampleCount = 50}, now) ==
          NetRateChange::Lowered);
    CHECK(rate.BytesPerSecond() == 54'400);
    for (uint32 index = 0; index < 40; ++index) {
        (void)rate.Evaluate({.lossPercent = 50.0, .lossSampleCount = 50}, now);
    }

    CHECK(rate.BytesPerSecond() == 8'000);
    // 2초 동안은 올리지 않는다.
    CHECK(rate.Evaluate({}, now + Second) == NetRateChange::None);
    CHECK(rate.Evaluate({}, now + 2 * Second) == NetRateChange::Raised);
    CHECK(rate.BytesPerSecond() == 11'200);
    for (uint32 index = 0; index < 40; ++index) {
        (void)rate.Evaluate({}, now + 3 * Second);
    }

    CHECK(rate.BytesPerSecond() == 64'000);
    CHECK(rate.Evaluate({}, now + 4 * Second) == NetRateChange::None);
}

TEST(NetRate_LowersWhenDelayGrows) {
    NetRateController rate;
    rate.Reset({.maximum = 16'000, .minimum = 32'000}, 0);
    // 하한은 상한을 넘지 않는다.
    CHECK(rate.Limits().minimum == 16'000);
    rate.Reset({}, 0);
    NetRateSample sample{.smoothedRttNs = 80 * Millisecond, .minimumRttNs = 40 * Millisecond};
    CHECK(rate.Evaluate(sample, 0) == NetRateChange::None);
    sample.smoothedRttNs = 91 * Millisecond;
    CHECK(rate.Evaluate(sample, 0) == NetRateChange::Lowered);
    // 먼 상대는 비율로 본다.
    sample = {.smoothedRttNs = 290 * Millisecond, .minimumRttNs = 200 * Millisecond};
    CHECK(rate.Evaluate(sample, 0) == NetRateChange::None);
    sample.smoothedRttNs = 301 * Millisecond;
    CHECK(rate.Evaluate(sample, 0) == NetRateChange::Lowered);
}

TEST(NetRate_RestoringOnlyRaises) {
    NetRateController rate;
    rate.Reset({}, 0);
    const NetRateSample bad{.lossPercent = 50.0, .lossSampleCount = 50};
    CHECK((NetRateController::IsCongested(bad) && !NetRateController::IsCongested({})));
    for (uint32 index = 0; index < 3; ++index) {
        (void)rate.Evaluate(bad, 10 * Second);
    }

    const uint32 lowered = rate.BytesPerSecond();
    REQUIRE(lowered < 50'000);
    CHECK(rate.Restore(lowered - 1) == NetRateChange::None);
    CHECK(rate.Restore(lowered) == NetRateChange::None);
    CHECK(rate.BytesPerSecond() == lowered);
    CHECK(rate.Restore(50'000) == NetRateChange::Raised);
    CHECK(rate.BytesPerSecond() == 50'000);
    CHECK(rate.Restore(1'000'000) == NetRateChange::Raised);
    CHECK(rate.BytesPerSecond() == 64'000); // 상한을 넘지 않는다
    // 다음에 평가할 때는 그대로다.
    CHECK((!rate.IsDue(10 * Second + Second / 2 - 1) && rate.IsDue(10 * Second + Second / 2)));
}

TEST(NetByteWindow_CoversTheLastSecond) {
    NetByteWindow window;
    CHECK(window.BytesPerSecond(0) == 0);
    for (uint64 index = 0; index < 30; ++index) {
        window.Add(10 * Second + index * 100 * Millisecond, 10);
    }

    CHECK(window.BytesPerSecond(10 * Second + 2900 * Millisecond) == 100);
    CHECK(window.BytesPerSecond(10 * Second + 3400 * Millisecond) == 50);
    CHECK(window.BytesPerSecond(20 * Second) == 0);

    // 수신 lane이 적은 도착 시각은 앞의 것보다 이를 수 있다. 창 안이면 세고, 창보다 오래됐으면 같은
    // 칸의 새 값을 지우지 않고 버린다.
    window.Add(12 * Second, 7);
    CHECK(window.BytesPerSecond(10 * Second + 2900 * Millisecond) == 107);
    window.Add(11 * Second + 900 * Millisecond, 1000);
    CHECK(window.BytesPerSecond(10 * Second + 2900 * Millisecond) == 107);
}

TEST(NetPathValidator_OnlyTheRightAnswerMoves) {
    const NetAddress candidate = NetAddress::Ipv4Loopback(1000);
    const NetAddress other = NetAddress::Ipv4Loopback(2000);
    NetPathValidator path;
    CHECK(!path.Accept(NetAddress{}, 0) && !path.TakeProbe(0, 1));
    path.Begin(candidate, 42, 0, NetWatchedTime(0));
    CHECK(path.IsCandidate(candidate) && !path.IsCandidate(other));
    // 받은 만큼만 보낸다.
    CHECK(!path.TakeProbe(0, 38));
    path.AddReceived(60);
    CHECK(path.TakeProbe(0, 38));
    CHECK(!path.TakeProbe(Second, 38));
    path.AddReceived(1000);
    CHECK(path.TakeProbe(Second, 38) && !path.TakeProbe(Second, 38));
    CHECK(!path.Accept(other, 42) && !path.Accept(candidate, 43));
    CHECK(path.Accept(candidate, 42));
    CHECK(!path.IsActive() && !path.Accept(candidate, 42));
}

TEST(NetPathValidator_GivesUpAfterFiveProbes) {
    NetPathValidator path;
    path.Begin(NetAddress::Ipv4Loopback(1000), 42, 0, NetWatchedTime(0));
    path.AddReceived(10'000);
    uint32 probes = 0;
    uint64 now = 0;
    for (; now < 10 * Second && path.IsActive(); now += 10 * Millisecond) {
        probes += path.TakeProbe(now, 38) ? 1 : 0;
        (void)path.TakeExpired(NetWatchedTime(now));
    }

    CHECK(probes == 5 && now >= Second && now < 2 * Second);
}

TEST(NetPathValidator_GivesUpEvenWithoutRoomToProbe) {
    NetPathValidator path;
    const NetAddress candidate = NetAddress::Ipv4Loopback(1000);
    path.Begin(candidate, 42, 0, NetWatchedTime(0));
    path.AddReceived(42);
    CHECK(path.TakeProbe(0, 38) && !path.TakeProbe(Second / 2, 38));
    CHECK(!path.TakeExpired(NetWatchedTime(Second - 1)) &&
          path.TakeExpired(NetWatchedTime(Second)) && !path.IsActive());
    CHECK(!path.TakeExpired(NetWatchedTime(2 * Second)));

    // 다른 것을 보내도 같은 한도에서 뺀다.
    path.Begin(candidate, 43, 0, NetWatchedTime(0));
    path.AddReceived(38);
    CHECK(!path.TrySpend(NetAddress::Ipv4Loopback(2000), 38));
    CHECK(path.TrySpend(candidate, 38) && !path.TakeProbe(0, 38));
}

TEST(NetSendBudget_DebtIsBounded) {
    NetSendBudget budget;
    budget.Refill(Second, 8'000, 50);
    for (uint32 index = 0; index < 1000; ++index) {
        budget.Spend(70);
    }

    uint64 now = Second;
    while (!budget.CanSend() && now < 10 * Second) {
        now += Second / 60;
        budget.Refill(now, 8'000, 50);
    }

    CHECK(now < 2 * Second);
}

} // namespace net_send_rate_tests_file
} // namespace rocks::net::test

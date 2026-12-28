#include <TestSupport/Test.h>
#include <NetTransport/NetConnectionEvents.h>
#include <NetTransport/NetLossWindow.h>
#include <NetTransport/NetRttEstimator.h>

namespace rocks::net::test {
namespace net_measurement_tests_file {
namespace {

constexpr uint64 Millisecond = 1'000'000;
constexpr uint64 Second = 1'000 * Millisecond;

} // namespace

TEST(NetRtt_FirstSampleSetsTheEstimate) {
    NetRttEstimator rtt;
    CHECK(!rtt.HasSample());
    CHECK(rtt.MinimumNs() == rtt.SmoothedNs());
    rtt.AddSample(Second, Second + 60 * Millisecond, 10 * Millisecond);
    CHECK(rtt.HasSample());
    CHECK(rtt.SmoothedNs() == 50 * Millisecond);
    CHECK(rtt.VariationNs() == 25 * Millisecond);
    CHECK(rtt.MinimumNs() == 50 * Millisecond);
}

TEST(NetRtt_ConvergesAndIgnoresImpossibleDelays) {
    NetRttEstimator rtt;
    for (uint64 index = 0; index < 200; ++index) {
        const uint64 sent = Second + index * 20 * Millisecond;
        rtt.AddSample(sent, sent + 40 * Millisecond, 0);
    }

    CHECK(rtt.SmoothedNs() > 39 * Millisecond && rtt.SmoothedNs() < 41 * Millisecond);
    CHECK(rtt.VariationNs() < Millisecond);
    // 상대가 왕복 시간보다 긴 지연을 알리면 빼지 않는다.
    NetRttEstimator wrong;
    wrong.AddSample(Second, Second + 30 * Millisecond, 100 * Millisecond);
    CHECK(wrong.SmoothedNs() == 30 * Millisecond);
    wrong.Reset();
    CHECK(!wrong.HasSample());
}

TEST(NetRtt_MinimumForgetsOldPaths) {
    NetRttEstimator rtt;
    rtt.AddSample(Second, Second + 10 * Millisecond, 0);
    for (uint64 index = 1; index <= 30; ++index) {
        const uint64 sent = Second + index * Second / 2;
        rtt.AddSample(sent, sent + 80 * Millisecond, 0);
    }

    CHECK(rtt.MinimumNs() == 80 * Millisecond);
}

TEST(NetRtt_LossDelayFollowsThePeerTick) {
    constexpr uint64 Ms = 1'000'000;
    NetRttEstimator rtt;
    const uint64 before = rtt.LossDelayNs(25 * Ms);
    rtt.AddPeerDelay(10 * Ms, 1000 * Ms);
    CHECK(rtt.LossDelayNs(25 * Ms) == before);
    rtt.AddPeerDelay(50 * Ms, 1100 * Ms);
    CHECK(rtt.LossDelayNs(25 * Ms) == before + 25 * Ms);
    // 사라진 ACK 때문에 길어진 값이 시한을 끝없이 늘리지 않는다.
    rtt.AddPeerDelay(9000 * Ms, 1200 * Ms);
    CHECK(rtt.LossDelayNs(25 * Ms) == before + 100 * Ms);
    rtt.AddPeerDelay(1 * Ms, 12'000 * Ms);
    CHECK(rtt.LossDelayNs(25 * Ms) == before + 100 * Ms);
    rtt.AddPeerDelay(1 * Ms, 23'000 * Ms);
    CHECK(rtt.LossDelayNs(25 * Ms) == before);
}

TEST(NetRtt_LossDelayCoversSlowConfirmations) {
    constexpr uint64 Ms = 1'000'000;
    NetRttEstimator rtt;
    for (uint64 index = 0; index < 300; ++index) {
        rtt.AddSample(Second, Second + 20 * Ms, 0);
    }

    const uint64 before = rtt.LossDelayNs(25 * Ms);
    rtt.AddConfirmation(30 * Ms, 1000 * Ms); // 이미 기다리는 시간 안이다
    CHECK(rtt.LossDelayNs(25 * Ms) == before);
    rtt.AddConfirmation(200 * Ms, 1100 * Ms);
    CHECK(rtt.LossDelayNs(25 * Ms) == 250 * Ms);
    // 끊겼다 이어진 회선의 늦은 ACK가 시한을 끝없이 늘리지 않는다.
    rtt.AddConfirmation(9000 * Ms, 1200 * Ms);
    CHECK(rtt.LossDelayNs(25 * Ms) < 1300 * Ms);
    // 늦은 것이 더 없으면 잊는다.
    rtt.AddConfirmation(0, 12'000 * Ms);
    CHECK(rtt.LossDelayNs(25 * Ms) > 1000 * Ms);
    rtt.AddConfirmation(0, 23'000 * Ms);
    CHECK(rtt.LossDelayNs(25 * Ms) == before);
}

TEST(NetRtt_LossDelayGrowsWhenPacketsAreForgotten) {
    NetRttEstimator rtt;
    rtt.AddSample(Second, Second + 20 * Millisecond, 0);
    uint64 last = rtt.LossDelayNs(0);
    // 몇 번이면 어떤 왕복 시간이든 넘는다. 끝없이 늘지는 않는다.
    for (uint32 count = 0; count < 12; ++count) {
        rtt.AddForgottenArrival(2 * Second);
        CHECK(rtt.LossDelayNs(0) >= last);
        last = rtt.LossDelayNs(0);
    }

    CHECK((last >= 10 * Second && last < 13 * Second));
    rtt.Reset();
    CHECK(rtt.LossDelayNs(0) < Second);
}

TEST(NetRtt_LossDelayHasAFloor) {
    NetRttEstimator rtt;
    for (uint64 index = 0; index < 300; ++index) {
        rtt.AddSample(Second, Second + Millisecond, 0);
    }

    CHECK(rtt.LossDelayNs(25 * Millisecond) >= 45 * Millisecond);
    CHECK(rtt.LossDelayNs(25 * Millisecond) < 50 * Millisecond);
}

TEST(NetLossWindow_CountsPerWindowAndForgets) {
    NetLossWindow window;
    CHECK(window.Percent(0, NetLossWindow::ShortBuckets) == 0.0);
    for (uint32 index = 0; index < 9; ++index) {
        window.AddDelivered(10 * Second);
    }

    window.AddLost(10 * Second);
    CHECK(window.Percent(10 * Second, NetLossWindow::ShortBuckets) == 10.0);
    CHECK(window.Percent(12 * Second, NetLossWindow::ShortBuckets) == 0.0);
    CHECK(window.Percent(12 * Second, NetLossWindow::LongBuckets) == 10.0);
    CHECK(window.Percent(25 * Second, NetLossWindow::LongBuckets) == 0.0);
}

TEST(NetLossWindow_LatePacketsAreNotLosses) {
    NetLossWindow window;
    for (uint32 index = 0; index < 8; ++index) {
        window.AddDelivered(Second);
    }

    window.AddLost(Second);
    window.AddLost(Second);
    window.AddLate(Second, 1);
    CHECK(window.Percent(Second, NetLossWindow::ShortBuckets) == 10.0);
    // 손실보다 많이 알려도 음수가 되지 않는다.
    window.AddLate(Second, 15);
    CHECK(window.Percent(Second, NetLossWindow::ShortBuckets) == 0.0);
    window.Reset();
    CHECK(window.Percent(Second, NetLossWindow::LongBuckets) == 0.0);
}

TEST(NetConnectionEvents_KeepsTheNewestAndCountsTheRest) {
    NetConnectionEventLog log;
    log.Add({}); // 자리가 없으면 조용히 버린다
    CHECK(log.Count() == 0);
    REQUIRE(log.TryInitialize(4));
    for (uint32 index = 0; index < 10; ++index) {
        NetConnectionEvent event;
        event.first = index;
        log.Add(event);
    }

    CHECK(log.Count() == 4 && log.DroppedCount() == 6);
    CHECK(log.At(0).first == 6 && log.At(3).first == 9);
}

TEST(NetConnectionEvents_DescribesOneLine) {
    NetConnectionEvent event;
    event.timeNs = 2 * Second + 250 * Millisecond;
    event.tick = 75;
    event.first = 3;
    event.kind = NetConnectionEventKind::LossBurst;
    char storage[128];
    FixedStringBuilder text{Span<char>(storage)};
    REQUIRE(AppendNetConnectionEvent(text, event, Second));
    CHECK(text.View() == StringView("+1.250s tick 75 loss_burst 3 0"));
}

} // namespace net_measurement_tests_file
} // namespace rocks::net::test

#include "../Private/NetSendOrder.h"

#include <Base/InitializerList.h>
#include <NetBase/NetMemory.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

// 보내는 간격과 점수와 순서의 셈이다(Docs/Design/GameNetworking 7.18·7.19절).
namespace rocks::net::test {
namespace net_send_order_tests_file {

constexpr NetSendSettings Settings{};

TEST(NetSendOrder_DistanceSetsTheInterval) {
    // 반경의 40%는 102, 70%는 178.5다.
    CHECK(NetSendInterval(Settings, 1, 0, true) == 1);
    CHECK(NetSendInterval(Settings, 1, 101, true) == 1);
    CHECK(NetSendInterval(Settings, 1, 102, true) == 2);
    CHECK(NetSendInterval(Settings, 1, 178, true) == 2);
    CHECK(NetSendInterval(Settings, 1, 179, true) == 4);
    CHECK(NetSendInterval(Settings, 1, 255, true) == 4);
    CHECK(NetSendInterval(Settings, 1, 255, false) == 1);
    // 둘 가운데 긴 것이다.
    CHECK(NetSendInterval(Settings, 3, 110, true) == 3);
    CHECK(NetSendInterval(Settings, 3, 255, true) == 4);
    CHECK(NetSendInterval(Settings, 255, 255, false) == 255);
    CHECK(NetSendInterval(Settings, 0, 0, false) == 1);
    const NetSendSettings one{.nearShare = 0.0, .midShare = 0.0, .intervals = {7, 8, 1}};
    CHECK(NetSendInterval(one, 1, 0, true) == 1);
    // 1이면 끝까지다. 가까운 단계가 가운데보다 멀면 가운데가 없다.
    const NetSendSettings all{.nearShare = 1.0, .midShare = 0.5, .intervals = {1, 2, 4}};
    CHECK((NetSendInterval(all, 1, 0, true) == 1 && NetSendInterval(all, 1, 255, true) == 1));
    const NetSendSettings most{.nearShare = 0.5, .midShare = 1.0, .intervals = {1, 2, 4}};
    CHECK((NetSendInterval(most, 1, 100, true) == 1 && NetSendInterval(most, 1, 255, true) == 2));
}

// 자기 위상을 한 번 지나면 실을 때까지 차례다. 순번이 한 바퀴 도는 곳에서도 맞다.
TEST(NetSendOrder_TurnsComeOnceInAnInterval) {
    for (const uint32 start : {uint32{1}, uint32{0xFFFF'FF00u}, uint32{0xFF00'0000u}}) {
        // 자리 번호는 24 bit다. 가장 큰 것을 더하면 순번이 32 bit를 넘는다.
        const uint32 root = start == 0xFF00'0000u ? 0x00FF'FFF0u : 0;
        for (uint32 interval = 1; interval <= 5; ++interval) {
            for (uint32 phase = root; phase < root + interval; ++phase) {
                uint32 sent = start;
                uint32 first = 0;
                uint32 count = 0;
                for (uint32 revision = start + 1; revision != start + 1 + interval * 20;
                     ++revision) {
                    if (NetIsSendTurn(revision, sent, phase, interval)) {
                        first = first == 0 ? revision : first;
                        CHECK((revision - first) % interval == 0);
                        sent = revision;
                        ++count;
                    }
                }

                CHECK(count == 20);
                CHECK(first - start <= interval);
                // 싣지 못하면 다음 위상을 기다리지 않는다.
                for (uint32 late = 0; late < 3 * interval; ++late) {
                    CHECK(NetIsSendTurn(first + late, start, phase, interval));
                }
            }
        }
    }
}

TEST(NetSendOrder_ScoresGrowWithWaiting) {
    // 간격만큼은 기다린 것이 아니다.
    CHECK((NetWaitedPasses(0, 1) == 1 && NetWaitedPasses(5, 1) == 5));
    CHECK((NetWaitedPasses(4, 4) == 1 && NetWaitedPasses(5, 4) == 2));
    const auto score = [](const NetSendScore& of) noexcept { return ScoreOf(Settings, of); };
    CHECK(score({}) == 1.0);
    CHECK(score({.priority = 2.0f}) == 2.0);
    CHECK(score({.distance = 255}) == 0.25);
    CHECK(score({.isOwned = true}) == 2.0);
    CHECK(score({.isNew = true, .hasReliable = true}) == 4.0);
    CHECK((score({.waited = 30}) == 30.0 && score({.waited = 60}) == 120.0));
    double before = 0.0;
    for (uint32 waited = 1; waited <= 32'767; ++waited) {
        const double now = score({.waited = waited});
        CHECK(now > before);
        before = now;
    }

    // 낮은 것도 상대가 매 패스 가면 180패스쯤에 간다.
    CHECK(score({.priority = 0.1f, .waited = 180}) > score({.priority = 100.0f, .waited = 1}));
}

// 어떤 값이 와도 기다리면 나아지고, 둘의 비는 10,000을 넘지 않는다.
TEST(NetSendOrder_ScoresStayInRange) {
    const float strange[] = {0.0f,
                             -5.0f,
                             1.0e-30f,
                             1.0e30f,
                             platform::PlatformMath::QuietNaN<float>(),
                             platform::PlatformMath::Infinity<float>(),
                             -platform::PlatformMath::Infinity<float>()};
    for (const float priority : strange) {
        const NetSendScore least{.priority = priority, .distance = 255};
        const NetSendScore most{
            .priority = priority, .isOwned = true, .isNew = true, .hasReliable = true};
        for (const NetSendScore& of : {least, most}) {
            const double now = ScoreOf(Settings, of);
            CHECK((now >= 0.01 && now <= 100.0));
            NetSendScore later = of;
            later.waited = 32'767;
            CHECK(ScoreOf(Settings, later) > now * 1'000'000.0);
        }
    }
}

TEST(NetSendOrder_QueueGivesTheHighestFirst) {
    constexpr uint32 Count = 100;
    NetSendQueue queue;
    REQUIRE(queue.TryReserve(Count - 1)); // 번호의 수보다 적어도 된다
    for (const uint32 revision : {uint32{1}, uint32{7}, uint32{0xFFFF'FFFFu}}) {
        queue.Start(Count);
        for (uint32 index = 1; index < Count; ++index) {
            queue.Add(index, index % 5, revision);
        }

        queue.Build();
        // 같은 점수면 번호를 순번만큼 돌린 차례다.
        const auto turnOf = [revision](uint32 index) noexcept {
            return (index + Count - revision % Count) % Count;
        };
        uint32 before = 0;
        uint32 count = 0;
        for (; !queue.IsEmpty(); ++count) {
            const uint32 index = queue.Pop();
            CHECK((before == 0 || index % 5 < before % 5 ||
                   (index % 5 == before % 5 && turnOf(index) > turnOf(before))));
            before = index;
        }

        CHECK(count == Count - 1);
    }
}

// 들어가지 않은 것은 그 패킷에서는 다시 오지 않고, 다음 패킷에서 자기 자리에 온다.
TEST(NetSendOrder_QueueReturnsWhatDidNotFit) {
    NetSendQueue queue;
    REQUIRE(queue.TryReserve(9));
    queue.Start(10);
    for (uint32 index = 1; index < 10; ++index) {
        queue.Add(index, index, 1);
    }

    queue.Build();
    CHECK(queue.Pop() == 9);
    queue.SetAside();
    CHECK(queue.Pop() == 8);
    CHECK(queue.Pop() == 7);
    queue.SetAside();
    CHECK((queue.Pop() == 6 && queue.SetAsideCount() == 2));
    queue.ReturnSetAside();
    CHECK(queue.SetAsideCount() == 0);
    for (const uint32 expected : {9u, 7u, 5u, 4u, 3u, 2u, 1u}) {
        REQUIRE(!queue.IsEmpty());
        CHECK(queue.Pop() == expected);
    }

    CHECK(queue.IsEmpty());
}

} // namespace net_send_order_tests_file
} // namespace rocks::net::test

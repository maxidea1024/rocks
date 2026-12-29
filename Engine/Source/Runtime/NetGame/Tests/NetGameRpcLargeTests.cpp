#include "NetGameRpcTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/RandomStream.h>
#include <NetGame/NetGameStats.h>
#include <stdio.h>

// 패킷에 들어가지 않는 인자의 RPC가 두 엔진 사이를 오가는 것을 끝에서 끝까지
// 본다(Docs/Design/GameNetworking 8.17절). 항목 하나하나의 규칙은 NetReplication의
// NetClientRpcsLargeTests와 NetRpcEventLargeTests가 본다.
namespace rocks::net::test::net_game_rpc_large_tests_file {

using namespace net_game_rpc;

namespace {

constexpr usize LargeBytes = 12'000;

Array<uint8> BytesOf(int32 amount, usize size) noexcept {
    Array<uint8> bytes(NetAllocator());
    CHECK(bytes.TryResize(size));
    for (usize at = 0; at < bytes.Size(); ++at) {
        bytes[at] = RpcActor::ByteOf(amount, at);
    }

    return bytes;
}

// 서버가 부른다.
void Spread(Games& games, ObjectHandle actor, int32 amount, usize size = LargeBytes) noexcept {
    const Array<uint8> bytes = BytesOf(amount, size);
    games.Tell(actor, [&](RpcActor& value) noexcept { value.SendSpread(amount, bytes); });
}

// 클라이언트가 부른다. mine은 클라이언트의 것이다.
void Upload(Games& games, ObjectHandle mine, int32 amount, usize size = LargeBytes) noexcept {
    const Array<uint8> bytes = BytesOf(amount, size);
    games.Call(mine, [&](RpcActor& value) noexcept { value.SendUpload(amount, bytes); });
}

// 잃고 늦고 뒤섞이고 겹친다. 서버는 큰 것을 얼마든지 받는다.
void Worsen(SettingsTable& settings, const char* seed) noexcept {
    settings.Set("net.sim.seed", StringView(seed, 1));
    settings.Set("net.sim.loss", "10");
    settings.Set("net.sim.delay", "50");
    settings.Set("net.sim.jitter", "20");
    settings.Set("net.sim.duplicate", "5");
    settings.Set("net.sim.reorder", "5");
}

bool IsIdle(Games& games) noexcept {
    return games.server.Host().ServerReplication()->Rpcs().PendingCalls(LinkAt(games.server, 0)) ==
               0 &&
           games.client.Host().ClientReplication()->WaitingRpcCount() == 0;
}

// 부른 차례가 0, 1, 2…다.
bool IsCounted(const Array<int32>& values, usize count) noexcept {
    bool ordered = values.Size() == count;
    for (usize at = 0; at < values.Size(); ++at) {
        ordered = ordered && values[at] == static_cast<int32>(at);
    }

    return ordered;
}

} // namespace

TEST(NetGameRpcLarge_CallsArriveBothWays) {
    GameLogCounter logs(NetAllocator());
    BodyLog bodies;
    Array<int32> values(NetAllocator());
    bodies.values = &values;
    Games games;
    games.Join();
    const ObjectHandle actor = games.SpawnOwned();
    // 작은 것과 부른 순서로 돈다.
    Spread(games, actor, 0);
    games.Tell(actor, [](RpcActor& value) noexcept { value.SendShout(1); });
    Spread(games, actor, 2);
    CHECK(games.RunUntil([&]() noexcept { return values.Size() == 3; }));
    CHECK((IsCounted(values, 3) && bodies.fromNetwork && bodies.serverTick != 0));
    CHECK(games.LookHere(actor, [](RpcActor& value) noexcept { return value.spreads; }) == 2);
    CHECK(games.LookHere(actor, [](RpcActor& value) noexcept { return value.wrongBytes; }) == 0);
    games.Run(5);
    CHECK((games.ServerStats().Total(StatRpcLarge) == 2 && games.IsBalanced() && IsIdle(games)));

    values.Clear();
    const ObjectHandle mine = games.Remote(actor);
    games.Use(mine, 0);
    Upload(games, mine, 1);
    games.Use(mine, 2);
    CHECK(games.RunUntil([&]() noexcept { return values.Size() == 3; }));
    CHECK((IsCounted(values, 3) && bodies.fromNetwork));
    CHECK(bodies.caller == games.server.Host().PlayerAt(0));
    CHECK(games.Look(actor, [](RpcActor& value) noexcept { return value.uploads; }) == 1);
    CHECK(games.Look(actor, [](RpcActor& value) noexcept { return value.wrongBytes; }) == 0);
    games.Run(5);
    CHECK((games.ClientStats().Total(StatRpcLarge) == 1 &&
           games.ClientStats().Total(StatRpcConfirmed) == 3));
    CHECK((logs.errors == 0 && logs.warnings == 0 && logs.replicationWarnings == 0));
}

// 신뢰 메시지가 모든 패킷의 앞을 차지한다. 패킷만 한 RPC는 연결이 State를 먼저 쓰라는 부탁을 전해야
// 간다(7.18절). 기다린 것은 net.priority.starved에 보인다.
TEST(NetGameRpcLarge_WholePacketsAreAskedForThroughTheHost) {
    SettingsTable settings;
    settings.Set("net.reliable.tick_share", "100");
    settings.Set("net.priority.starve_ticks", "1");
    Games games(&settings.fixture.Context());
    games.Join();
    ObjectHandle busy[6];
    for (ObjectHandle& actor : busy) {
        actor = games.SpawnOwned();
    }

    const ObjectHandle quiet = games.SpawnOwned();
    const auto spreads = [&](ObjectHandle actor) noexcept {
        return games.LookHere(actor, [](RpcActor& value) noexcept { return value.spreads; });
    };
    const auto starvedNow = [&]() noexcept {
        uint32 id = 0;
        games.server.WithNetPlayer(0, [&](NetPlayer& who) noexcept { id = who.ConnectionId(); });
        const NetConnection* found =
            games.server.Host().ServerSession()->Endpoint().FindConnection(id);
        CHECK(found != nullptr);
        return found != nullptr ? found->Stats().Value(StatPriorityStarved) : -1.0;
    };
    for (int32 round = 0; round < 3; ++round) {
        for (const ObjectHandle actor : busy) {
            Spread(games, actor, round);
        }
    }

    games.Run(20); // 메시지가 쌓였다
    Spread(games, quiet, 7, 1'000);
    double starved = 0.0;
    uint32 frames = 0;
    for (; frames < 2 * Second && spreads(quiet) == 0; ++frames) {
        games.Step();
        starved = starvedNow() > starved ? starvedNow() : starved;
    }

    printf("  the call took %u frames, starved %g\n", frames, starved);
    uint32 left = 0;
    for (const ObjectHandle actor : busy) {
        left += 3 - spreads(actor);
    }

    CHECK((spreads(quiet) == 1 && frames < 30 && left >= 6 && starved >= 1.0));
    CHECK(games.RunUntil([&]() noexcept { return IsIdle(games); }, 30 * Second));
    games.Run(5);
    CHECK(starvedNow() == 0.0);
}

TEST(NetGameRpcLarge_LossyConnectionsKeepTheOrder) {
    for (const char* seed : {"1", "2", "3"}) {
        SettingsTable settings;
        BodyLog bodies;
        Array<int32> values(NetAllocator());
        bodies.values = &values;
        settings.Set("net.rpc.max_bytes_per_second", "10000000");
        Games games(&settings.fixture.Context());
        games.Join();
        const ObjectHandle actor = games.SpawnOwned();
        const ObjectHandle mine = games.Remote(actor);
        Worsen(settings, seed);
        RandomStream random(static_cast<uint32>(seed[0]));
        constexpr usize Sizes[] = {0, 200, 900, 1'500, 6'000, LargeBytes};
        constexpr int32 Calls = 40;
        for (const bool byServer : {true, false}) {
            values.Clear();
            for (int32 value = 0; value < Calls; ++value) {
                const usize size = Sizes[random.NextUInt32Below(6)];
                if (byServer) {
                    Spread(games, actor, value, size);
                } else {
                    Upload(games, mine, value, size);
                }

                games.Run(1 + random.NextUInt32Below(12));
            }

            // 큰 것은 앞의 것이 확정된 뒤에 하나씩 가므로 이 회선에서는 초당 하나쯤이다.
            CHECK(games.RunUntil([&]() noexcept { return values.Size() >= Calls; }, 90 * Second));
            games.Run(2 * Second);
            CHECK(IsCounted(values, Calls));
        }

        CHECK(games.LookHere(actor, [](RpcActor& value) noexcept { return value.wrongBytes; }) ==
              0);
        CHECK(games.Look(actor, [](RpcActor& value) noexcept { return value.wrongBytes; }) == 0);
        CHECK((games.IsBalanced() && IsIdle(games)));
        const NetStatBlock& mineSent = games.ClientStats();
        const NetStatBlock& got = games.ServerStats();
        CHECK((mineSent.Total(StatRpcLarge) > 10 && got.Total(StatRpcLarge) > 10));
        CHECK((mineSent.Total(StatRpcEnqueued) == Calls &&
               mineSent.Total(StatRpcConfirmed) == Calls && got.Total(StatRpcReceived) == Calls &&
               got.Total(StatRpcExecuted) == Calls));
        CHECK(games.client.Host().State() == NetHostState::Started);
    }
}

// 제어 흐름이 다 차도 끊지 않고 차례로 보낸다. 다른 객체의 작은 것은 그사이에 간다.
TEST(NetGameRpcLarge_ManyObjectsShareTheStream) {
    GameLogCounter logs(NetAllocator());
    BodyLog bodies;
    Array<int32> values(NetAllocator());
    Games games;
    games.Join();
    // 합이 쌓을 수 있는 것의 절반을 넘지 않는다. 넘으면 경고한다.
    constexpr int32 Actors = 10;
    ObjectHandle actors[Actors];
    for (ObjectHandle& actor : actors) {
        actor = games.SpawnFor({});
    }

    const ObjectHandle other = games.SpawnFor({});
    bodies.values = &values;
    for (int32 at = 0; at < Actors; ++at) {
        Spread(games, actors[at], at);
    }

    games.Tell(other, [](RpcActor& value) noexcept { value.SendShout(-1); });
    CHECK(games.RunUntil([&]() noexcept { return values.Size() == Actors + 1; }, 30 * Second));
    CHECK((!values.IsEmpty() && values.Last() != -1));
    for (const ObjectHandle actor : actors) {
        CHECK(games.LookHere(actor, [](RpcActor& value) noexcept {
            return value.spreads == 1 && value.wrongBytes == 0 ? 1 : 0;
        }) == 1);
    }

    games.Run(5);
    CHECK((games.IsBalanced() && IsIdle(games)));
    CHECK((logs.errors == 0 && logs.warnings == 0 && logs.replicationWarnings == 0));
    CHECK(games.client.Host().State() == NetHostState::Started);
}

// 큰 것이 가는 중에 객체가 없어지고 새 객체가 그 번호를 쓴다. 무엇이 먼저 도착해도 위반이 아니고
// 수가 맞는다.
TEST(NetGameRpcLarge_ObjectsMayEndOnTheWay) {
    for (const char* seed : {"1", "2", "3"}) {
        SettingsTable settings;
        settings.Set("net.rpc.max_bytes_per_second", "10000000");
        GameLogCounter logs(NetAllocator());
        BodyLog bodies;
        Games games(&settings.fixture.Context());
        games.Join();
        Worsen(settings, seed);
        RandomStream random(static_cast<uint32>(seed[0]));
        const ObjectHandle owner = ControllerAt(games.server, 0);
        int32 amount = 0;
        for (uint32 turn = 0; turn < 40; ++turn) {
            rules = &games.server.state;
            const ObjectHandle actor = SpawnReplicated<RpcActor>(games.server, owner);
            for (uint32 call = random.NextUInt32Below(4); call != 0; --call) {
                Spread(games, actor, amount++, random.NextUInt32Below(2) == 0 ? 100 : 5'000);
                games.Run(random.NextUInt32Below(3));
            }

            games.Run(random.NextUInt32Below(60));
            if (const ObjectHandle mine = games.Remote(actor); !mine.IsNull()) {
                Upload(games, mine, amount++, random.NextUInt32Below(2) == 0 ? 100 : 5'000);
                games.Run(random.NextUInt32Below(12));
            }

            rules = &games.server.state;
            CHECK(games.server.Current()->DestroyActor(actor));
            games.Run(random.NextUInt32Below(3));
        }

        CHECK(games.RunUntil([&]() noexcept { return IsIdle(games); }, 20 * Second));
        games.Run(2 * Second);
        CHECK((games.IsBalanced() && IsIdle(games)));
        CHECK(games.ServerStats().Total(StatRpcLarge) > 5);
        CHECK(Games::Drops(games.ServerStats(), NetRpcStage::Receive, NetRpcDrop::Violation) == 0);
        CHECK((games.client.Host().State() == NetHostState::Started && logs.errors == 0 &&
               logs.replicationErrors == 0));
    }
}

// 두 쪽이 큰 것을 보낸 채 서버가 다른 World로 옮긴다. 앞 World의 것은 새 World에서 돌지 않고
// 위반도 아니다.
TEST(NetGameRpcLarge_TravelEndsTheOldCalls) {
    for (uint32 frames = 0; frames < 4; ++frames) {
        GameLogCounter logs(NetAllocator());
        BodyLog bodies;
        Games games;
        games.Join();
        const ObjectHandle actor = games.SpawnOwned();
        Upload(games, games.Remote(actor), 1);
        Spread(games, actor, 2);
        games.StepClient();
        for (uint32 frame = 0; frame < frames; ++frame) {
            games.StepServer();
            games.StepClient();
        }

        Upload(games, games.Remote(actor), 3, 5'000);
        games.StepClient();
        rules = &games.server.state;
        CHECK(games.server.Open("Harbor"));
        games.StepServer();
        games.Run(Second);
        if (games.client.Host().State() != NetHostState::Started) {
            games.server.state.starts = 0;
            REQUIRE(games.RunUntil(
                [&]() noexcept { return games.client.Host().State() == NetHostState::Offline; }));
            games.Join();
        }

        CHECK(Games::Drops(games.ServerStats(), NetRpcStage::Receive, NetRpcDrop::Violation) == 0);
        const uint32 before = bodies.count;
        CHECK(before <= 3);
        const ObjectHandle next = games.SpawnOwned();
        Spread(games, next, 7);
        Upload(games, games.Remote(next), 8);
        CHECK(games.RunUntil([&]() noexcept { return bodies.count == before + 2; }));
        CHECK(games.LookHere(next, [](RpcActor& value) noexcept { return value.spreads; }) == 1);
        CHECK(games.Look(next, [](RpcActor& value) noexcept { return value.uploads; }) == 1);
        CHECK((logs.errors == 0 && logs.replicationErrors == 0));
    }
}

// 한도 안에서 부른 것이 멈춘 회선 뒤에서 몰려 와도 flood가 아니다.
TEST(NetGameRpcLarge_BacklogsAreNotFloods) {
    SettingsTable settings;
    GameLogCounter logs(NetAllocator());
    BodyLog bodies;
    Array<int32> values(NetAllocator());
    bodies.values = &values;
    Games games(&settings.fixture.Context());
    games.Join();
    const ObjectHandle mine = games.Remote(games.SpawnOwned());
    // 초당 8 KiB 안이다. 멈춘 8 s 동안 60 KB가 밀린다.
    int32 calls = 0;
    const auto call = [&](uint32 times) noexcept {
        for (uint32 turn = 0; turn < times; ++turn) {
            Upload(games, mine, calls++);
            games.Run(3 * Second / 2 + 5);
        }
    };
    call(2);
    settings.Set("net.sim.loss", "100");
    call(5);
    settings.Set("net.sim.loss", "0");
    call(2);
    CHECK(games.RunUntil([&]() noexcept { return values.Size() >= static_cast<usize>(calls); },
                         20 * Second));
    games.Run(2 * Second);
    CHECK(IsCounted(values, static_cast<usize>(calls)));
    CHECK(games.ClientStats().Total(StatRpcLarge) == static_cast<uint64>(calls));
    CHECK(Games::AllDrops(games.ClientStats(), NetRpcStage::Call) == 0);
    CHECK((games.client.Host().State() == NetHostState::Started && logs.errors == 0));
}

// 도는 중에 상한을 바꾼다. 넘는 것은 까닭을 적고 버리며 접속은 이어진다.
TEST(NetGameRpcLarge_TheLimitAppliesWhileRunning) {
    SettingsTable settings;
    GameLogCounter logs(NetAllocator());
    logs.expectedText = "was dropped";
    BodyLog bodies;
    Games games(&settings.fixture.Context());
    games.Join();
    const ObjectHandle actor = games.SpawnOwned();
    settings.Set("net.rpc.max_large_bytes", "0");
    games.Run(2);
    Spread(games, actor, 1);
    Upload(games, games.Remote(actor), 2);
    CHECK(Games::Drops(games.ServerStats(), NetRpcStage::Call, NetRpcDrop::TooLarge) +
              Games::Drops(games.ServerStats(), NetRpcStage::Send, NetRpcDrop::TooLarge) ==
          1);
    CHECK(Games::Drops(games.ClientStats(), NetRpcStage::Call, NetRpcDrop::TooLarge) == 1);
    Spread(games, actor, 3, 500);
    games.Run(10);
    CHECK((bodies.count == 1 && logs.expected == 2));
    settings.Set("net.rpc.max_large_bytes", "16384");
    games.Run(2);
    Spread(games, actor, 4);
    Upload(games, games.Remote(actor), 5);
    CHECK(games.RunUntil([&]() noexcept { return bodies.count == 3; }));
    CHECK((logs.errors == 0 && games.client.Host().State() == NetHostState::Started));
}

} // namespace rocks::net::test::net_game_rpc_large_tests_file

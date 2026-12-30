#include "NetGameRpcTestSupport.h"

#include <Base/InitializerList.h>

// 서버 엔진이 부른 RPC가 클라이언트 엔진에서 도는 것을 끝에서 끝까지
// 본다(Docs/Design/GameNetworking 8.15절). 항목 하나하나의 규칙은 NetReplication의
// NetRpcEventSendTests와 NetRpcEventReceiveTests가 본다.
namespace rocks::net::test::net_game_rpc_event_tests_file {

using namespace net_game_rpc;

namespace {

void Shout(Games& games, ObjectHandle actor, int32 amount) noexcept {
    games.Tell(actor, [amount](RpcActor& value) noexcept { value.SendShout(amount); });
}

uint32 Shouts(Games& games, ObjectHandle actor) noexcept {
    return games.LookHere(actor, [](RpcActor& value) noexcept { return value.shouts; });
}

} // namespace

TEST(NetGameRpcEvents_CallsRunOnTheClient) {
    BodyLog bodies;
    Games games;
    games.Join();
    const ObjectHandle owned = games.SpawnOwned();
    const ObjectHandle free = games.SpawnFor({});
    const uint64 before = games.ServerStats().Total(StatRpcCalled);
    games.Tell(owned, [](RpcActor& value) noexcept {
        value.SendTell(5);
        CHECK(value.tells == 0); // 서버에서는 돌지 않는다
    });
    games.Run(3);
    CHECK((bodies.count == 1 && bodies.fromNetwork && bodies.serverTick != 0));
    CHECK((bodies.connection == 0 && bodies.caller.IsNull()));
    CHECK(games.LookHere(owned, [](RpcActor& value) noexcept { return value.tells; }) == 1);
    CHECK(games.LookHere(owned, [](RpcActor& value) noexcept {
        return static_cast<uint32>(value.lastAmount);
    }) == 5);

    Shout(games, free, 6);
    games.Tell(free, [](RpcActor& value) noexcept { value.SendFlash(); });
    games.Run(3);
    CHECK((bodies.count == 3 && Shouts(games, free) == 1));
    CHECK(games.LookHere(free, [](RpcActor& value) noexcept { return value.flashes; }) == 1);

    // component의 것이다. 부분이 더해진 바로 그 frame에 불러도 된다.
    rules = &games.server.state;
    World& there = *games.server.Current();
    auto button = there.AddComponent<RpcComponent>(free);
    REQUIRE(button);
    CHECK(there.With<Component>(
        button.Value(), [](Component& value) noexcept { return value.SetReplicated(true); }));
    games.StepServer();
    CHECK(there.With<RpcComponent>(button.Value(),
                                   [](RpcComponent& value) noexcept { value.SendRing(); }));
    games.Run(3);
    const NetObjectReference reference =
        games.server.Host().ServerReplication()->FindReference(button.Value());
    const ObjectHandle here = games.client.Host().ClientReplication()->Find(reference);
    CHECK(games.client.Current()->With<RpcComponent>(
        here, [](RpcComponent& value) noexcept { CHECK(value.rings == 1); }));

    CHECK(games.ServerStats().Total(StatRpcCalled) == before + 4);
    CHECK((games.ServerStats().Total(StatRpcConfirmed) == 3 && games.IsBalanced()));
    CHECK(games.ClientStats().Total(StatRpcExecuted) == 4);
}

// 듣는 사람이 없는 것은 잘못이 아니다. 세기만 한다. 복제하지 않는 객체에서 부르면 알린다.
TEST(NetGameRpcEvents_CallsWithoutListenersAreCounted) {
    GameLogCounter logs(NetAllocator());
    logs.expectedText = "the object is not replicated now";
    BodyLog bodies;
    Games games;
    games.Run(5);
    rules = &games.server.state;
    const ObjectHandle actor = SpawnReplicated<RpcActor>(games.server, {});
    games.Run(3);
    Shout(games, actor, 1);
    games.Tell(actor, [](RpcActor& value) noexcept { value.SendTell(1); });
    const NetStatBlock& stats = games.ServerStats();
    CHECK(Games::Drops(stats, NetRpcStage::Call, NetRpcDrop::NoRecipient) == 1);
    CHECK(Games::Drops(stats, NetRpcStage::Call, NetRpcDrop::NoOwner) == 1);
    CHECK((logs.warnings == 0 && logs.expected == 0));

    rules = &games.server.state;
    auto plain = games.server.Current()->SpawnActor<RpcActor>();
    REQUIRE(plain);
    games.Run(3);
    Shout(games, plain.Value(), 1);
    Shout(games, plain.Value(), 2);
    CHECK(Games::Drops(stats, NetRpcStage::Call, NetRpcDrop::NotRegistered) == 2);
    CHECK((logs.expected == 1 && logs.warnings == 0 && bodies.count == 0));
}

// 만든 것과 부른 것을 한 frame에 받는다. OnStart 뒤, 첫 Tick 앞에 돈다.
TEST(NetGameRpcEvents_CallsFollowTheStartInTheSameFrame) {
    BodyLog bodies;
    Games games;
    games.Join();
    struct Seen {
        uint32 playing = 0;
        uint64 frame = 0;
    } seen;
    bodies.user = &seen;
    bodies.react = [](Object& object, void* user) noexcept {
        auto& actor = static_cast<RpcActor&>(object);
        static_cast<Seen*>(user)->playing += actor.GetState() == ActorState::Playing ? 1 : 0;
    };
    rules = &games.server.state;
    const ObjectHandle actor = SpawnReplicated<RpcActor>(games.server, {});
    games.StepServer();
    Shout(games, actor, 1);
    games.Tell(actor, [](RpcActor& value) noexcept { value.SendFlash(); });
    // 서버는 frame마다 보내지는 않는다.
    for (uint32 frame = 0; frame < 5 && games.ServerStats().Total(StatRpcUnreliableSent) == 0;
         ++frame) {
        games.StepServer();
    }

    CHECK((games.ServerStats().Total(StatRpcUnreliableSent) == 1 && games.Remote(actor).IsNull()));
    games.StepClient();
    CHECK((bodies.count == 2 && seen.playing == 2 && Shouts(games, actor) == 1));
    CHECK(games.client.Host().ClientReplication()->WaitingRpcCount() == 0);
}

// 멈춘 게임에서도 간다. 클라이언트에서 꺼진 Actor도 듣는다.
TEST(NetGameRpcEvents_PausedAndDisabledObjectsHear) {
    BodyLog bodies;
    Games games;
    games.Join();
    const ObjectHandle actor = games.SpawnFor({});
    rules = &games.server.state;
    games.server.Current()->SetPaused(true);
    Shout(games, actor, 1);
    games.Run(3);
    CHECK((bodies.count == 1 && Shouts(games, actor) == 1));
    rules = &games.server.state;
    games.server.Current()->SetPaused(false);

    const ObjectHandle off = SpawnReplicated<RpcActor>(games.server, {});
    CHECK(games.server.Current()->With<RpcActor>(
        off, [](RpcActor& value) noexcept { CHECK(value.SetEnabled(false)); }));
    REQUIRE(games.RunUntil([&]() noexcept { return !games.Remote(off).IsNull(); }));
    games.Run(3);
    Shout(games, off, 2);
    games.Run(3);
    CHECK((bodies.count == 2 && Shouts(games, off) == 1));
}

TEST(NetGameRpcEvents_LossyConnectionsKeepTheOrder) {
    for (const char* seed : {"1", "2", "3"}) {
        SettingsTable settings;
        BodyLog bodies;
        Array<int32> values(NetAllocator());
        Games games(&settings.fixture.Context());
        games.Join();
        const ObjectHandle actor = games.SpawnFor({});
        settings.Set("net.sim.seed", StringView(seed, 1));
        settings.Set("net.sim.loss", "10");
        settings.Set("net.sim.delay", "100");
        settings.Set("net.sim.jitter", "20");
        settings.Set("net.sim.duplicate", "5");
        settings.Set("net.sim.reorder", "5");

        bodies.values = &values;
        constexpr int32 Calls = 200;
        for (int32 value = 0; value < Calls; ++value) {
            Shout(games, actor, value);
            games.Run(4);
        }

        REQUIRE(games.RunUntil([&]() noexcept { return values.Size() == Calls; }));
        games.Run(2 * Second);
        REQUIRE(values.Size() == Calls);
        bool ordered = true;
        for (int32 value = 0; value < Calls; ++value) {
            ordered = ordered && values[static_cast<usize>(value)] == value;
        }

        CHECK((ordered && games.IsBalanced()));
        CHECK(games.ServerStats().Total(StatRpcConfirmed) == Calls);
        CHECK(games.ClientStats().Total(StatRpcExecuted) == Calls);
        CHECK(games.ServerStats().Total(StatRpcResent) > 0);
        CHECK(games.client.Host().State() == NetHostState::Started);
    }
}

// 클라이언트가 답하지 않으면 끝없이 쌓지 않고 그 접속자만 내보낸다.
TEST(NetGameRpcEvents_TooManyCallsRemoveThePlayer) {
    GameLogCounter logs(NetAllocator());
    BodyLog bodies;
    Games games;
    games.Join();
    const ObjectHandle actor = games.SpawnFor({});
    uint32 calls = 0;
    while (calls < 6 * Second && games.server.Host().PlayerCount() == 1) {
        Shout(games, actor, static_cast<int32>(calls++));
        games.StepServer();
    }

    CHECK((calls > 256 && calls < 280 && bodies.count == 0));
    CHECK((logs.replicationErrors == 1 && logs.replicationWarnings == 1));
    CHECK(Games::Drops(games.ServerStats(), NetRpcStage::Send, NetRpcDrop::Disconnected) > 256);
    // 닫는다는 알림을 잃었을 수 있다. 그러면 시간으로 안다.
    REQUIRE(games.RunUntil(
        [&]() noexcept { return games.client.Host().State() == NetHostState::Offline; },
        12 * Second));
    // 함께 닫힌 frame에 온 것은 돌지 않는다. 확인 없이 보낼 수 있는 것은 32개까지다(8.13절).
    CHECK(bodies.count <= 32);
}

// 서버가 부른 자리에서 메모리가 없었다. 신뢰 RPC를 잃은 접속은 이어 가지 않는다.
TEST(NetGameRpcEvents_LosingAReliableCallRemovesThePlayer) {
    SystemAllocator system;
    rocks::test::NFailAllocator failing(system);
    ScopedNetAllocatorOverride memory(failing);
    GameLogCounter logs(system);
    logs.expectedText = "there is no memory for its arguments";
    BodyLog bodies;
    Games games;
    games.Join();
    const ObjectHandle actor = games.SpawnFor({});
    failing.FailFromAttempt(1);
    games.Tell(actor, [](RpcActor& value) noexcept { value.SendFlash(); });
    failing.DisableFailure();
    games.Run(20);
    CHECK((games.client.Host().State() == NetHostState::Started && logs.expected == 1));
    CHECK(logs.replicationErrors == 0);

    failing.FailFromAttempt(1);
    Shout(games, actor, 1);
    failing.DisableFailure();
    CHECK((logs.expected == 2 && logs.replicationErrors == 1));
    games.ExpectClosed(NetCloseReason::InternalError);
    CHECK(bodies.count == 0);
}

// 본문이 이쪽의 접속을 끊거나 다른 World를 열거나 RPC로 답한다.
TEST(NetGameRpcEvents_BodiesMayActOnTheSession) {
    enum class Act : uint8 {
        Leave,
        Open,
        Answer
    };
    for (const Act act : {Act::Leave, Act::Open, Act::Answer}) {
        GameLogCounter logs(NetAllocator());
        BodyLog bodies;
        struct Shared {
            Games* games;
            Act act;
            uint32 heard = 0;
        };
        Games games;
        Shared shared{&games, act};
        games.Join();
        const ObjectHandle actor = games.SpawnOwned();
        bodies.user = &shared;
        bodies.react = [](Object& object, void* user) noexcept {
            Shared& self = *static_cast<Shared*>(user);
            auto& value = static_cast<RpcActor&>(object);
            if (value.GetWorld().HasAuthority()) {
                return;
            }

            ++self.heard;
            if (self.act == Act::Leave) {
                self.games->client.Host().Disconnect();
            } else if (self.act == Act::Open) {
                CHECK(self.games->client.Open("Harbor"));
            } else {
                value.SendUse(value.lastAmount + 10);
            }
        };
        for (int32 value = 0; value < 4; ++value) {
            Shout(games, actor, value);
        }

        games.Run(30);
        CHECK((logs.warnings == 0 && logs.errors == 0));
        if (act == Act::Leave) {
            // 나가기로 한 뒤의 것은 돌지 않는다.
            CHECK(shared.heard == 1);
            CHECK(games.client.Host().State() == NetHostState::Offline);
        } else if (act == Act::Open) {
            // World를 여는 것은 frame의 끝이다. 그때까지 이 World는 그대로다.
            CHECK(shared.heard == 4);
            CHECK(games.client.Current()->Name() == StringView("Harbor"));
        } else {
            CHECK((shared.heard == 4 && games.Uses(actor) == 4 && games.IsBalanced()));
            CHECK(games.Look(actor, [](RpcActor& value) noexcept { return value.lastAmount; }) ==
                  13);
        }
    }
}

// 본문이 자기나 다른 Actor를 이쪽 World에서 없앤다. 없어진 것의 남은 것은 돌지 않는다.
TEST(NetGameRpcEvents_BodiesMayDestroyActors) {
    for (const bool self : {true, false}) {
        GameLogCounter logs(NetAllocator());
        BodyLog bodies;
        Array<int32> values(NetAllocator());
        Games games;
        games.Join();
        const ObjectHandle first = games.SpawnFor({});
        const ObjectHandle second = games.SpawnFor({});
        struct Shared {
            World* world;
            ObjectHandle target;
        } shared{games.client.Current(), games.Remote(self ? first : second)};
        bodies.values = &values;
        bodies.user = &shared;
        bodies.react = [](Object&, void* user) noexcept {
            auto& [world, target] = *static_cast<Shared*>(user);
            if (!target.IsNull()) {
                CHECK(world->DestroyActor(target));
                target = {};
            }
        };
        Shout(games, first, 0);
        Shout(games, first, 1);
        Shout(games, second, 2);
        games.Run(10);
        REQUIRE(values.Size() == 2);
        CHECK((values[0] == 0 && values[1] == (self ? 2 : 1)));
        CHECK(Games::Drops(games.ClientStats(), NetRpcStage::Receive, NetRpcDrop::NoObject) == 1);
        CHECK((games.IsBalanced() && logs.errors == 0 && logs.replicationErrors == 0));
        CHECK(games.client.Host().State() == NetHostState::Started);
    }
}

// 다른 World로 옮긴다. 앞 World의 것은 거기서 끝나고 새 World에서 돌지 않는다.
TEST(NetGameRpcEvents_TravelEndsTheOldCalls) {
    GameLogCounter logs(NetAllocator());
    BodyLog bodies;
    Games games;
    games.Join();
    const ObjectHandle actor = games.SpawnFor({});
    // 보냈지만 확정되지 않은 것과 아직 보내지 않은 것이다.
    Shout(games, actor, 1);
    games.StepServer();
    Shout(games, actor, 2);
    rules = &games.server.state;
    CHECK(games.server.Open("Harbor"));
    games.StepServer();
    const NetStatBlock& sent = games.ServerStats();
    CHECK((sent.Total(StatRpcConfirmed) == 0 && Games::AllDrops(sent, NetRpcStage::Send) == 2 &&
           Games::Drops(sent, NetRpcStage::Send, NetRpcDrop::WorldEnded) == 2));
    games.Run(Second);
    CHECK(bodies.count <= 2);

    // 다시 들어온 World에서는 처음부터 센다.
    if (games.client.Host().State() != NetHostState::Started) {
        games.server.state.starts = 0;
        REQUIRE(games.RunUntil(
            [&]() noexcept { return games.client.Host().State() == NetHostState::Offline; }));
        games.Join();
    }

    const uint32 before = bodies.count;
    const ObjectHandle next = games.SpawnFor({});
    Shout(games, next, 7);
    games.Run(5);
    CHECK((bodies.count == before + 1 && Shouts(games, next) == 1));
    CHECK((logs.errors == 0 && logs.replicationErrors == 0));
}

// 내보내기로 한 접속자에게 부른 것은 세고 끝난다.
TEST(NetGameRpcEvents_LeavingPlayersEndTheirs) {
    BodyLog bodies;
    Games games;
    games.Join();
    const ObjectHandle actor = games.SpawnFor({});
    uint32 player = 0;
    games.server.WithNetPlayer(0,
                               [&](NetPlayer& value) noexcept { player = value.ConnectionId(); });
    rules = &games.server.state;
    CHECK(games.server.Host().TryKick(player, "Enough"));
    Shout(games, actor, 1);
    games.ExpectClosed(NetCloseReason::Kicked);
    const NetStatBlock& sent = games.ServerStats();
    CHECK(sent.Total(StatRpcEnqueued) ==
          sent.Total(StatRpcConfirmed) + Games::AllDrops(sent, NetRpcStage::Send));
    CHECK(bodies.count == 0);
    // 이제 듣는 사람이 없다.
    Shout(games, actor, 2);
    CHECK(Games::Drops(sent, NetRpcStage::Call, NetRpcDrop::NoRecipient) >= 1);
}

} // namespace rocks::net::test::net_game_rpc_event_tests_file

#include "../../NetReplication/Private/NetRpcWire.h"
#include "NetHostTextTestSupport.h"
#include "NetWorldReplicationTestSupport.h"
#include "NetWorldSessionTestSupport.h"

#include <Base/InitializerList.h>
#include <Gameplay/RpcContext.h>
#include <NetReplication/NetRpcStats.h>
#include <WorldTestFixtures/RpcActorFixture.generated.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>

// 클라이언트 엔진이 부른 RPC가 서버 엔진에서 도는 것을 끝에서 끝까지
// 본다(Docs/Design/GameNetworking 8.16절). 항목 하나하나의 규칙은 NetReplication의
// NetServerRpcsTests와 NetClientRpcsTests가 본다.
namespace rocks::net::test::net_game_rpc_tests_file {

using namespace net_game;
using world_fixture::RpcActor;
using world_fixture::RpcComponent;

namespace {

// 본문 안에서 읽은 것이다. SetRpcHook은 하나뿐이라 서버와 클라이언트의 본문이 모두 온다.
struct BodyLog {
    BodyLog() noexcept {
        world_fixture::SetRpcHook(&BodyLog::Hook, this);
    }

    ~BodyLog() {
        world_fixture::SetRpcHook(nullptr, nullptr);
    }

    BodyLog(const BodyLog&) = delete;
    BodyLog& operator=(const BodyLog&) = delete;

    static void Hook(Object& object, void* user) noexcept {
        BodyLog& self = *static_cast<BodyLog*>(user);
        ++self.count;
        const Optional<RpcContext> context = RpcContext::Current();
        CHECK(context.HasValue());
        if (context) {
            self.fromNetwork = context->IsFromNetwork();
            self.connection = context->ConnectionId();
            self.caller = context->Caller();
            self.serverTick = context->ServerTick();
        }

        if (self.world != nullptr) {
            self.inFixedSteps = self.world->InFixedSteps();
        }

        if (self.values != nullptr) {
            CHECK(self.values->TryPushBack(static_cast<RpcActor&>(object).lastAmount));
        }

        if (self.react != nullptr) {
            self.react(object, self.user);
        }
    }

    uint32 count = 0;
    bool fromNetwork = false;
    uint32 connection = 0;
    ObjectHandle caller;
    uint64 serverTick = 0;
    // 정하면 본문이 도는 동안 이 World가 고정 스텝 안인지 적는다.
    World* world = nullptr;
    bool inFixedSteps = false;
    // 정하면 RpcActor의 lastAmount를 차례대로 적는다.
    Array<int32>* values = nullptr;
    void (*react)(Object& object, void* user) noexcept = nullptr;
    void* user = nullptr;
};

// 메모리 망으로 이은 전용 서버 엔진과 클라이언트 엔진이다. 시각은 Step으로만 흐른다.
struct Games {
    // CVar의 값은 프로세스에 하나라 두 엔진이 설정을 나누어 가질 수 없다.
    explicit Games(config::ConfigContext* settings = nullptr) noexcept
        : server(NetMode::DedicatedServer), client(NetMode::Standalone) {
        server.config.settings = settings;
        client.config.settings = settings;
        client.state.host.memoryNetwork = &server.network;
        rules = &server.state;
        REQUIRE(server.Start());
        rules = &client.state;
        REQUIRE(client.Start());
    }

    ~Games() {
        rules = &client.state;
        client.Stop();
        rules = &server.state;
        server.Stop();
    }

    Games(const Games&) = delete;
    Games& operator=(const Games&) = delete;

    void StepServer() noexcept {
        rules = &server.state;
        server.Step(); // 시각도 한 frame 간다
    }

    void StepClient() noexcept {
        rules = &client.state;
        CHECK(client.engine->RunFrame().IsOk());
    }

    void Step() noexcept {
        StepClient();
        StepServer();
    }

    void Run(uint32 frames) noexcept {
        for (uint32 frame = 0; frame < frames; ++frame) {
            Step();
        }
    }

    template <class Done>
    bool RunUntil(Done&& done, uint32 maxFrames = 5 * Second) noexcept {
        for (uint32 frame = 0; frame < maxFrames && !done(); ++frame) {
            Step();
        }

        return done();
    }

    void Connect() noexcept {
        NetConnectDesc desc;
        desc.address = server.Host().ServerSession()->Endpoint().LocalAddress();
        desc.serverKey = server.Host().ServerSession()->Endpoint().PublicKey();
        desc.playerName = "Mina";
        rules = &client.state;
        REQUIRE(client.Host().TryConnect(desc));
    }

    // 접속해서 이쪽 플레이어가 시작할 때까지 돈다.
    void Join() noexcept {
        Connect();
        REQUIRE(RunUntil([&]() noexcept {
            return server.state.starts == 1 && client.Host().State() == NetHostState::Started &&
                   client.Current()->State() == WorldState::Playing;
        }));
        Run(10);
    }

    // 이 접속자의 PlayerController가 소유한 복제 Actor다. 두 쪽에 있다.
    ObjectHandle SpawnOwned() noexcept {
        return SpawnFor(ControllerAt(server, 0));
    }

    ObjectHandle SpawnFor(ObjectHandle owner) noexcept {
        rules = &server.state;
        const ObjectHandle made = SpawnReplicated<RpcActor>(server, owner);
        CHECK(RunUntil([&]() noexcept { return !Remote(made).IsNull(); }));
        Run(5);
        return made;
    }

    ObjectHandle Remote(ObjectHandle actor) noexcept {
        const NetClientReplication* here = client.Host().ClientReplication();
        NetServerReplication* there = server.Host().ServerReplication();
        return here != nullptr && there != nullptr ? here->Find(there->Find(actor))
                                                   : ObjectHandle{};
    }

    // 클라이언트 World의 객체에서 부른다.
    template <class Function>
    void Call(ObjectHandle actor, Function&& function) noexcept {
        rules = &client.state;
        CHECK(client.Current()->With<RpcActor>(actor, static_cast<Function&&>(function)));
    }

    void Use(ObjectHandle actor, int32 amount) noexcept {
        Call(actor, [amount](RpcActor& value) noexcept { value.SendUse(amount); });
    }

    template <class Function>
    auto Look(ObjectHandle actor, Function&& function) noexcept {
        auto read = server.Current()->With<RpcActor>(actor, static_cast<Function&&>(function));
        CHECK(read);
        return read ? read.Value() : 0;
    }

    uint32 Uses(ObjectHandle actor) noexcept {
        return Look(actor, [](RpcActor& value) noexcept { return value.uses; });
    }

    const NetStatBlock& ServerStats() noexcept {
        return server.Host().ServerSession()->Endpoint().Stats().Host();
    }

    const NetStatBlock& ClientStats() noexcept {
        return client.Host().ClientSession()->Endpoint().Stats().Host();
    }

    static uint64 Drops(const NetStatBlock& stats, NetRpcStage stage, NetRpcDrop why) noexcept {
        const NetStat* stat = FindRpcDropStat(stage, why);
        CHECK(stat != nullptr);
        return stat != nullptr ? stats.Total(*stat) : 0;
    }

    static uint64 AllDrops(const NetStatBlock& stats, NetRpcStage stage) noexcept {
        uint64 total = 0;
        for (uint32 why = 0; why <= static_cast<uint32>(NetRpcDrop::WorldEnded); ++why) {
            const NetStat* stat = FindRpcDropStat(stage, static_cast<NetRpcDrop>(why));
            total += stat != nullptr ? stats.Total(*stat) : 0;
        }

        return total;
    }

    // 서버가 이 접속자를 이 까닭으로 내보내고 클라이언트가 그것을 안다.
    void ExpectClosed(NetCloseReason reason, bool byServer = true,
                      uint32 maxFrames = 5 * Second) noexcept {
        REQUIRE(RunUntil(
            [&]() noexcept {
                return client.Host().State() == NetHostState::Offline &&
                       server.Host().PlayerCount() == 0;
            },
            maxFrames));
        CHECK(client.Host().LastEnd().reason == reason);
        CHECK(client.Host().LastEnd().byServer == byServer);
    }

    Table server;
    Table client;
};

} // namespace

TEST(NetGameRpc_CallsRunOnTheServer) {
    BodyLog bodies;
    Games games;
    games.Join();
    const ObjectHandle actor = games.SpawnOwned();
    World& there = *games.server.Current();
    bodies.world = &there;
    games.Use(games.Remote(actor), 7);
    CHECK((bodies.count == 0 && games.Uses(actor) == 0));
    REQUIRE(games.RunUntil([&]() noexcept { return games.Uses(actor) == 1; }, 5));
    CHECK(games.Look(actor, [](RpcActor& value) noexcept { return value.lastAmount; }) == 7);
    CHECK((bodies.count == 1 && bodies.fromNetwork && bodies.inFixedSteps));
    CHECK((bodies.caller == games.server.Host().PlayerAt(0) && bodies.serverTick != 0));
    games.server.WithNetPlayer(0, [&](NetPlayer& player) noexcept {
        CHECK((bodies.connection == player.ConnectionId() && bodies.connection != 0));
    });

    // 서버가 부른 것은 그 자리에서 돈다. 부른 사람은 소유자다.
    rules = &games.server.state;
    CHECK(there.With<RpcActor>(actor, [](RpcActor& value) noexcept {
        value.SendUse(8);
        CHECK((value.uses == 2 && value.lastAmount == 8));
    }));
    CHECK((!bodies.fromNetwork && bodies.connection == 0));
    CHECK(bodies.caller == games.server.Host().PlayerAt(0));
    CHECK(games.ServerStats().Total(StatRpcLocal) == 1);

    // 클라이언트가 자기 객체의 소유자 RPC를 부르면 이쪽에서 돈다.
    games.Call(games.Remote(actor), [](RpcActor& value) noexcept {
        value.SendTell(3);
        CHECK((value.tells == 1 && value.lastAmount == 3));
    });
    CHECK(!bodies.fromNetwork);
    CHECK(games.ClientStats().Total(StatRpcLocal) == 1);
    // 모두에게 가는 것은 클라이언트가 부르지 못한다.
    games.Call(games.Remote(actor), [](RpcActor& value) noexcept {
        value.SendFlash();
        CHECK(value.flashes == 0);
    });
    CHECK(Games::Drops(games.ClientStats(), NetRpcStage::Call, NetRpcDrop::WrongSide) == 1);
    CHECK(games.ServerStats().Total(StatRpcReceived) == 1);
}

// 비신뢰 RPC와 component의 RPC다. component의 부분 번호는 두 쪽이 같다.
TEST(NetGameRpc_ComponentsAndUnreliableCallsArrive) {
    BodyLog bodies;
    Games games;
    games.Join();
    const ObjectHandle actor = games.SpawnOwned();
    rules = &games.server.state;
    World& there = *games.server.Current();
    auto button = there.AddComponent<RpcComponent>(actor);
    REQUIRE(button);
    CHECK(there.With<Component>(
        button.Value(), [](Component& value) noexcept { return value.SetReplicated(true); }));
    ObjectHandle here;
    REQUIRE(games.RunUntil([&]() noexcept {
        const NetObjectReference reference =
            games.server.Host().ServerReplication()->FindReference(button.Value());
        here = reference.IsNull() ? ObjectHandle{}
                                  : games.client.Host().ClientReplication()->Find(reference);
        return !here.IsNull();
    }));
    rules = &games.client.state;
    CHECK(games.client.Current()->With<RpcComponent>(
        here, [](RpcComponent& value) noexcept { value.SendPress(); }));
    games.Call(games.Remote(actor), [](RpcActor& value) noexcept { value.SendWave(); });
    games.Run(5);
    CHECK((bodies.count == 2 && bodies.fromNetwork));
    CHECK(games.Look(actor, [](RpcActor& value) noexcept { return value.waves; }) == 1);
    CHECK(there.With<RpcComponent>(
        button.Value(), [](RpcComponent& value) noexcept { CHECK(value.presses == 1); }));

    // 서버의 Actor가 없어지는 중이면 component의 것도 돌지 않는다.
    CHECK(games.client.Current()->With<RpcComponent>(
        here, [](RpcComponent& value) noexcept { value.SendPress(); }));
    games.StepClient();
    rules = &games.server.state;
    CHECK(there.DestroyActor(actor));
    games.Run(5);
    CHECK(bodies.count == 2);
}

TEST(NetGameRpc_OnlyOwnersMayCall) {
    GameLogCounter logs(NetAllocator());
    logs.expectedText = "was dropped";
    BodyLog bodies;
    Games games;
    games.Join();
    const ObjectHandle actor = games.SpawnFor({});
    for (int32 turn = 0; turn < 3; ++turn) {
        games.Use(games.Remote(actor), turn);
        games.Run(5);
    }

    CHECK((bodies.count == 0 && games.Uses(actor) == 0));
    CHECK(Games::Drops(games.ClientStats(), NetRpcStage::Call, NetRpcDrop::NotOwner) == 3);
    CHECK(games.ServerStats().Total(StatRpcReceived) == 0);
    // 매 frame 불러도 로그는 하나다. 10 s 뒤에 그사이의 수를 적는다.
    CHECK((logs.expected == 1 && logs.warnings == 0));
    CHECK(
        Has(StringView(logs.lastExpected), "RpcActor::Use was dropped: this client does not own"));
    games.Run(10 * Second);
    games.Use(games.Remote(actor), 9);
    CHECK((logs.expected == 2 && Has(StringView(logs.lastExpected), "2 more calls since")));

    // 소유자가 되면 부를 수 있다.
    rules = &games.server.state;
    const ObjectHandle controller = ControllerAt(games.server, 0);
    CHECK(games.server.Current()->With<Actor>(
        actor, [controller](Actor& value) noexcept { return value.SetOwner(controller); }));
    games.Run(20);
    games.Use(games.Remote(actor), 10);
    games.Run(5);
    CHECK((games.Uses(actor) == 1 && logs.errors == 0));
}

// 서버가 시작시키기 전에 부른 신뢰 RPC는 시작한 뒤에 간다. 비신뢰는 버린다.
TEST(NetGameRpc_EarlyReliableCallsWaitForTheStart) {
    GameLogCounter logs(NetAllocator());
    logs.expectedText = "the player has not started";
    BodyLog bodies;
    static ObjectHandle made;
    made = {};
    Games games;
    games.server.state.onPostLogin = [](World& world, ObjectHandle controller) noexcept {
        SpawnParams params;
        params.owner = controller;
        auto actor = world.SpawnActor<RpcActor>(params);
        CHECK(actor);
        made = actor ? actor.Value() : ObjectHandle{};
        CHECK(world.With<Actor>(made,
                                [](Actor& value) noexcept { return value.SetReplicated(true); }));
    };
    games.Connect();
    REQUIRE(games.RunUntil([&]() noexcept { return !games.Remote(made).IsNull(); }));
    REQUIRE(games.server.state.starts == 0);
    games.Use(games.Remote(made), 4);
    games.Call(games.Remote(made), [](RpcActor& value) noexcept { value.SendWave(); });
    CHECK(logs.expected == 1);
    REQUIRE(games.RunUntil([&]() noexcept { return games.Uses(made) == 1; }));
    CHECK(games.server.state.starts == 1);
    games.Run(20);
    CHECK((games.Uses(made) == 1 && bodies.count == 1));
    CHECK(games.Look(made, [](RpcActor& value) noexcept { return value.waves; }) == 0);
    CHECK((logs.warnings == 0 && logs.errors == 0));
}

// 스텝이 없는 frame도 여럿인 frame도 순서대로 한 번씩 돈다. 멈춘 게임에서도 돈다.
TEST(NetGameRpc_CallsRunWithAnyNumberOfSteps) {
    BodyLog bodies;
    Array<int32> values(NetAllocator());
    bodies.values = &values;
    Games games;
    games.Join();
    const ObjectHandle actor = games.SpawnOwned();
    World& there = *games.server.Current();
    bodies.world = &there;
    int32 sent = 0;
    const auto use = [&]() noexcept { games.Use(games.Remote(actor), sent++); };
    const auto arrived = [&]() noexcept { return values.Size() == static_cast<usize>(sent); };

    // 고정 스텝 둘 셋이 한 frame에 있다.
    CHECK(there.Clock().SetTimeScale(3.0));
    for (uint32 turn = 0; turn < 10; ++turn) {
        use();
        games.Step();
    }

    games.Run(3);
    CHECK((arrived() && bodies.inFixedSteps && there.LastStep().fixedSteps > 1));

    // 네 frame에 한 스텝이다. 그 사이의 것은 다음 스텝에서 돈다.
    CHECK(there.Clock().SetTimeScale(0.25));
    for (uint32 turn = 0; turn < 12; ++turn) {
        use();
        games.Step();
        CHECK((!arrived() || bodies.inFixedSteps));
    }

    games.Run(6);
    CHECK((arrived() && bodies.inFixedSteps));

    // 스텝이 거의 없다. 250 ms마다 스텝 밖에서 돈다.
    CHECK(there.Clock().SetTimeScale(0.0001));
    use();
    games.Run(8);
    CHECK(!arrived());
    games.Run(12);
    CHECK((arrived() && !bodies.inFixedSteps));

    // 멈추면 기다리지 않는다.
    CHECK(there.Clock().SetTimeScale(1.0));
    there.SetPaused(true);
    games.Run(3);
    use();
    REQUIRE(games.RunUntil(arrived, 3));
    CHECK(!bodies.inFixedSteps);
    there.SetPaused(false);
    games.Run(3);
    use();
    REQUIRE(games.RunUntil(arrived, 3));
    CHECK(bodies.inFixedSteps);

    bool ordered = true;
    for (usize at = 0; at < values.Size(); ++at) {
        ordered = ordered && values[at] == static_cast<int32>(at);
    }

    CHECK(ordered);
}

// 잃고 늦고 뒤섞이고 겹쳐도 부른 순서로 한 번씩 돌고, 두 쪽의 수가 맞는다.
TEST(NetGameRpc_LossyConnectionsKeepTheOrder) {
    for (const char* seed : {"1", "2", "3"}) {
        SettingsTable settings;
        BodyLog bodies;
        Array<int32> values(NetAllocator());
        Games games(&settings.fixture.Context());
        games.Join();
        const ObjectHandle actor = games.SpawnOwned();
        settings.Set("net.sim.seed", StringView(seed, 1));
        settings.Set("net.sim.loss", "10");
        settings.Set("net.sim.delay", "100");
        settings.Set("net.sim.jitter", "20");
        settings.Set("net.sim.duplicate", "5");
        settings.Set("net.sim.reorder", "5");

        bodies.values = &values;
        constexpr int32 Calls = 200;
        const ObjectHandle mine = games.Remote(actor);
        for (int32 value = 0; value < Calls; ++value) {
            games.Use(mine, value);
            games.Run(4);
        }

        REQUIRE(games.RunUntil([&]() noexcept { return values.Size() == Calls; }));
        games.Run(2 * Second);
        REQUIRE(values.Size() == Calls);
        bool ordered = true;
        for (int32 value = 0; value < Calls; ++value) {
            ordered = ordered && values[static_cast<usize>(value)] == value;
        }

        CHECK(ordered);
        const NetStatBlock& sent = games.ClientStats();
        const NetStatBlock& got = games.ServerStats();
        CHECK((sent.Total(StatRpcEnqueued) == Calls && sent.Total(StatRpcConfirmed) == Calls));
        CHECK((got.Total(StatRpcReceived) == Calls && got.Total(StatRpcExecuted) == Calls));
        CHECK((sent.Total(StatRpcResent) > 0 && got.Value(StatRpcQueueDepth) == 0.0));
        CHECK((Games::AllDrops(sent, NetRpcStage::Send) == 0 &&
               Games::AllDrops(got, NetRpcStage::Receive) == 0));
        CHECK(games.client.Host().State() == NetHostState::Started);
    }
}

// 회선이 멈췄다 풀려 밀린 것이 서버의 대기열보다 많아도, 지연이 손실 시한을 넘게 늘어도 정상
// 플레이어는 끊기지 않는다. 객체마다 부른 순서로 한 번씩 돈다.
TEST(NetGameRpc_BacklogsDrainWithoutLosingAnyone) {
    for (const bool stall : {true, false}) {
        SettingsTable settings;
        GameLogCounter logs(NetAllocator());
        BodyLog bodies;
        Array<int32> values(NetAllocator());
        bodies.values = &values;
        Games games(&settings.fixture.Context());
        games.Join();
        constexpr int32 Actors = 4;
        constexpr int32 Stride = 1'000;
        ObjectHandle mine[Actors];
        for (ObjectHandle& actor : mine) {
            actor = games.Remote(games.SpawnOwned());
        }

        // 한도(초당 60번) 안에서 부른다. 멈춘 8 s 동안 480개가 밀린다.
        int32 turns = 0;
        const auto call = [&](uint32 seconds) noexcept {
            for (uint32 turn = 0; turn < seconds * 15; ++turn, ++turns) {
                for (int32 at = 0; at < Actors; ++at) {
                    games.Use(mine[at], at * Stride + turns);
                }

                games.Run(Second / 15);
            }
        };
        call(1);
        settings.Set(stall ? "net.sim.loss" : "net.sim.delay", stall ? "100" : "400");
        call(8);
        settings.Set("net.sim.loss", "0");
        call(3);
        settings.Set("net.sim.delay", "0");
        const usize total = static_cast<usize>(turns) * Actors;
        CHECK(games.RunUntil([&]() noexcept { return values.Size() >= total; }, 20 * Second));
        games.Run(2 * Second);
        REQUIRE(values.Size() == total);
        int32 next[Actors] = {};
        bool ordered = true;
        for (const int32 value : values) {
            ordered = ordered && value % Stride == next[value / Stride]++;
        }

        CHECK(ordered);
        const NetStatBlock& sent = games.ClientStats();
        const NetStatBlock& got = games.ServerStats();
        CHECK((sent.Total(StatRpcEnqueued) == total && sent.Total(StatRpcConfirmed) == total));
        CHECK((got.Total(StatRpcReceived) == total && got.Total(StatRpcExecuted) == total));
        CHECK(sent.Total(StatRpcResent) > 0);
        // 늦은 ACK 때문에 다시 보낸 것은 서버가 걸러 낸다.
        CHECK((stall ? got.Total(StatRpcRetried) : got.Total(StatRpcDuplicate)) > 0);
        CHECK(games.client.Host().State() == NetHostState::Started);
        CHECK(logs.errors == 0);
    }
}

TEST(NetGameRpc_RefusedCallsRemoveThePlayer) {
    GameLogCounter logs(NetAllocator());
    logs.expectedText = "the validation function of RpcActor::Buy refused";
    BodyLog bodies;
    Games games;
    games.Join();
    const ObjectHandle actor = games.SpawnFor(ControllerAt(games.server, 0));
    games.Call(games.Remote(actor), [](RpcActor& value) noexcept {
        value.SendBuy(10);
        value.SendBuy(11);
        value.SendBuy(1);
    });
    games.ExpectClosed(NetCloseReason::RpcValidationFailed);
    CHECK((bodies.count == 1 && logs.expected == 1));
    CHECK(Games::Drops(games.ServerStats(), NetRpcStage::Receive, NetRpcDrop::ValidationFailed) ==
          1);
}

// 서버가 받지 않는 동안 신뢰 RPC를 끝없이 쌓지 않는다. 반이 차면 먼저 알린다.
TEST(NetGameRpc_TooManyWaitingCallsCloseTheConnection) {
    GameLogCounter logs(NetAllocator());
    BodyLog bodies;
    Games games;
    games.Join();
    const ObjectHandle mine = games.Remote(games.SpawnOwned());
    uint32 calls = 0;
    while (calls < 6 * Second && games.client.Host().State() == NetHostState::Started) {
        games.Use(mine, static_cast<int32>(calls++));
        games.StepClient();
        games.server.network.Advance(FrameNs);
        // 절반은 128개다.
        CHECK((calls < 100 ? logs.replicationWarnings == 0
                           : calls < 160 || logs.replicationWarnings == 1));
    }

    CHECK((calls > 250 && calls < 270 && bodies.count == 0));
    // 서버의 소켓에 쌓인 것이 넘쳐 닫는다는 알림을 잃었을 수 있다. 그러면 시간으로 안다.
    games.ExpectClosed(NetCloseReason::ReliableOverflow, false, 12 * Second);
    CHECK(bodies.count <= NetRpcWindow);
}

// 부른 자리에서 메모리가 없었다. 신뢰 RPC를 잃은 채 이어 가지 않고, 비신뢰는 하나를 잃을 뿐이다.
TEST(NetGameRpc_LosingAReliableCallEndsTheSession) {
    SystemAllocator system;
    rocks::test::NFailAllocator failing(system);
    ScopedNetAllocatorOverride memory(failing);
    GameLogCounter logs(system);
    logs.expectedText = "there is no memory for its arguments";
    BodyLog bodies;
    Games games;
    games.Join();
    const ObjectHandle mine = games.Remote(games.SpawnOwned());
    failing.FailFromAttempt(1);
    games.Call(mine, [](RpcActor& value) noexcept { value.SendWave(); });
    failing.DisableFailure();
    games.Run(20);
    CHECK((games.client.Host().State() == NetHostState::Started && logs.expected == 1));
    CHECK(Games::Drops(games.ClientStats(), NetRpcStage::Call, NetRpcDrop::NoMemory) == 1);

    failing.FailFromAttempt(1);
    games.Use(mine, 1);
    failing.DisableFailure();
    CHECK(logs.expected == 2);
    games.ExpectClosed(NetCloseReason::InternalError, false);
    CHECK(bodies.count == 0);
}

// 끊긴 뒤에 부른 것은 잘못이 아니다. 경고하지 않는다.
TEST(NetGameRpc_CallsWhileLeavingAreQuiet) {
    GameLogCounter logs(NetAllocator());
    logs.noteText = "the connection is closing";
    BodyLog bodies;
    Games games;
    games.Join();
    const ObjectHandle mine = games.Remote(games.SpawnOwned());
    games.Use(mine, 1);
    rules = &games.client.state;
    games.client.Host().Disconnect();
    games.Use(mine, 2);
    games.Use(mine, 3);
    CHECK(logs.notes == 1);
    games.ExpectClosed(NetCloseReason::Quit, false);
    CHECK((bodies.count <= 1 && logs.warnings == 0 && logs.errors == 0));

    // 혼자 하는 World에서는 모두 이쪽에서 돈다. 앞 접속의 것이 남아 있지 않다.
    rules = &games.client.state;
    auto alone = games.client.Current()->SpawnActor<RpcActor>();
    REQUIRE(alone);
    const uint32 before = bodies.count;
    games.Use(alone.Value(), 5);
    CHECK((bodies.count == before + 1 && !bodies.fromNetwork));
}

// 본문이 자기 대상과 보낸 사람과 World를 없앤다. 남은 것은 돌지 않는다.
TEST(NetGameRpc_BodiesMayTearThingsDown) {
    enum class Act : uint8 {
        Destroy,
        Kick,
        Travel
    };
    for (const Act act : {Act::Destroy, Act::Kick, Act::Travel}) {
        GameLogCounter logs(NetAllocator());
        BodyLog bodies;
        struct Shared {
            Games* games;
            Act act;
        };
        Games games;
        Shared shared{&games, act};
        games.Join();
        const ObjectHandle actor = games.SpawnOwned();
        bodies.user = &shared;
        bodies.react = [](Object& object, void* user) noexcept {
            const Shared& self = *static_cast<Shared*>(user);
            Table& server = self.games->server;
            if (self.act == Act::Destroy) {
                CHECK(server.Current()->DestroyActor(object.Handle()));
            } else if (self.act == Act::Kick) {
                CHECK(server.Host().TryKick(RpcContext::Current()->ConnectionId(), "Enough"));
            } else {
                CHECK(server.Open("Harbor"));
            }
        };
        const ObjectHandle mine = games.Remote(actor);
        for (int32 value = 0; value < 4; ++value) {
            games.Use(mine, value);
        }

        games.Run(30);
        if (act == Act::Travel) {
            // World를 여는 것은 frame의 끝이다. 그때까지 이 World는 그대로라 남은 것도 돈다.
            CHECK(bodies.count == 4);
            CHECK(games.server.Current()->Name() == StringView("Harbor"));
        } else {
            CHECK(bodies.count == 1);
        }

        CHECK((logs.warnings == 0 && logs.errors == 0));
        if (act == Act::Destroy) {
            CHECK(games.client.Host().State() == NetHostState::Started);
            CHECK(Games::Drops(games.ServerStats(), NetRpcStage::Receive, NetRpcDrop::NoObject) ==
                  3);
        } else if (act == Act::Kick) {
            games.ExpectClosed(NetCloseReason::Kicked);
        }
    }
}

// 도는 동안 바꾼 설정을 다음 송신 단계부터 쓴다.
TEST(NetGameRpc_SettingsApplyWhileRunning) {
    GameLogCounter logs(NetAllocator());
    logs.expectedText = "more often than its rate limit";
    SettingsTable settings;
    BodyLog bodies;
    Games games(&settings.fixture.Context());
    games.Join();
    const ObjectHandle actor = games.SpawnOwned();
    const ObjectHandle mine = games.Remote(actor);
    settings.Set("net.rpc.default_rate", "0.1");
    settings.Set("net.rpc.default_burst", "1");
    games.Run(2);
    for (int32 value = 0; value < 5; ++value) {
        games.Use(mine, value);
    }

    games.Run(10);
    CHECK((bodies.count == 1 && logs.expected == 1));
    CHECK(Games::Drops(games.ClientStats(), NetRpcStage::Call, NetRpcDrop::Rate) == 4);
    settings.Set("net.rpc.default_rate", "60");
    settings.Set("net.rpc.default_burst", "120");
    games.Run(Second);
    for (int32 value = 0; value < 5; ++value) {
        games.Use(mine, value);
    }

    games.Run(10);
    CHECK((bodies.count == 6 && logs.warnings == 0 && logs.errors == 0));
}

namespace {

// 손으로 만든 Rpc frame을 보내는 접속자다.
struct Rogue final : public NetSessionClientHandler {
    void OnJoinAccepted(const NetJoinAccepted& accepted) noexcept override {
        epoch = static_cast<uint8>(accepted.worldNumber & NetWorldEpochMask);
    }

    NetFrameOutcome OnFrame(NetConnection&, NetFrameKind, NetBitReader&) noexcept override {
        return NetFrameOutcome::Accepted;
    }

    NetFrameOutcome OnMessage(NetConnection&, Span<const uint8>) noexcept override {
        return NetFrameOutcome::Accepted;
    }

    bool WriteFrames(NetConnection&, NetPacketWriter& packet) noexcept override {
        if (frames == 0) {
            return false;
        }

        --frames;
        ++sent;
        NetBitWriter& writer = packet.BeginFrame(NetFrameKind::Rpc);
        WriteRpcHeader(writer, epoch, indexBits);
        if (item.object.IsNull()) {
            writer.WriteBits(0x7F, 7); // 끝도 항목도 아니다
        } else {
            WriteRpcItem(writer, item, indexBits);
            writer.WriteBits(0, item.length);
            writer.WriteBool(false);
        }

        CHECK(packet.EndFrame());
        return false;
    }

    NetRpcItem item{};
    uint8 epoch = 0;
    uint32 indexBits = 0;
    uint32 frames = 0;
    uint32 sent = 0;
};

// 전용 서버와 그런 접속자 하나다.
struct RogueGame {
    explicit RogueGame(config::ConfigContext* settings = nullptr, bool ready = true) noexcept
        : table(NetMode::DedicatedServer) {
        table.config.settings = settings;
        REQUIRE(table.Start());
        peer.state = &rogue;
        peer.reportsReady = ready;
        table.Join(0);
        REQUIRE(table.RunUntil([&]() noexcept {
            return ready ? peer.started == 1 : table.Host().PlayerCount() == 1;
        }));
        table.Run(10);
        rogue.indexBits = Replication().IndexBits();
    }

    NetServerReplication& Replication() noexcept {
        return *table.Host().ServerReplication();
    }

    // 서버에 만들어 이 접속자가 받게 한다.
    ObjectHandle Spawn(bool owned) noexcept {
        const ObjectHandle actor =
            SpawnReplicated<RpcActor>(table, owned ? ControllerAt(table, 0) : ObjectHandle{});
        CHECK(RunUntilSettled(table, LinkAt(table, 0)));
        return actor;
    }

    // 이제부터 actor의 비신뢰 RPC를 부른다. 인자는 0이다.
    void Aim(ObjectHandle actor, StringView rpc, uint32 argumentBits = 0) noexcept {
        NetServerReplication& replication = Replication();
        const NetObjectId id = replication.Find(actor);
        const NetObjectPart* part = replication.PartOf({.object = id});
        REQUIRE(part != nullptr);
        const Span<const NetRpcSchema> rpcs = replication.Table().At(part->schema)->Rpcs();
        uint32 number = 0;
        while (number < rpcs.Size() && rpcs[number].FullName() != rpc) {
            ++number;
        }

        REQUIRE(number < rpcs.Size());
        rogue.item = {.object = id,
                      .stream = replication.RpcPeerOf(LinkAt(table, 0), id).stream,
                      .reliable = false,
                      .number = static_cast<uint8>(number),
                      .length = argumentBits};
    }

    const NetStatBlock& Stats() noexcept {
        return table.Host().ServerSession()->Endpoint().Stats().Host();
    }

    // 상대가 이 까닭으로 내보내진다.
    void ExpectRemoved(NetCloseReason reason) noexcept {
        REQUIRE(table.RunUntil(
            [&]() noexcept { return peer.closed == 1 && table.Host().PlayerCount() == 0; }));
        CHECK(peer.reason == reason);
    }

    Rogue rogue; // 세션보다 오래 산다
    Table table;
    PeerClient& peer = table.peers[0];
};

} // namespace

// 규칙을 어긴 접속자는 몇 번까지 견디고 내보낸다. 로그는 10 s에 한 번이다.
TEST(NetGameRpc_BrokenClientsAreRemoved) {
    for (const bool garbage : {true, false}) {
        GameLogCounter logs(NetAllocator());
        logs.expectedText = "calls an RPC of an object that it does not own";
        RogueGame game;
        const ObjectHandle actor = game.Spawn(false);
        if (!garbage) {
            game.Aim(actor, "RpcActor::Use", 32);
        }

        game.rogue.frames = 3;
        game.table.Run(20);
        CHECK((game.rogue.sent == 3 && game.peer.closed == 0));
        CHECK((game.table.Host().PlayerCount() == 1 && logs.expected == (garbage ? 0 : 1)));
        if (!garbage) {
            game.table.Run(10 * Second);
            game.rogue.frames = 1;
            game.table.Run(20);
            CHECK((logs.expected == 2 &&
                   Has(StringView(logs.lastExpected), "2 violations were not reported")));
        }

        game.rogue.frames = 20;
        game.ExpectRemoved(NetCloseReason::ProtocolViolation);
        CHECK(game.table.Current()->With<RpcActor>(
            actor, [](RpcActor& value) noexcept { CHECK(value.uses == 0); }));
    }
}

// 서버가 시작시키기 전에 보내는 것은 정상 클라이언트가 하지 않는다. 내용과 무관하게 frame마다
// 하나로 센다. 조금 보내고 그만두면 그대로 시작한다.
TEST(NetGameRpc_CallsBeforeTheStartAreViolations) {
    for (const bool stops : {true, false}) {
        GameLogCounter logs(NetAllocator());
        logs.expectedText = "sends RPCs before it has started";
        BodyLog bodies;
        RogueGame game(nullptr, false);
        REQUIRE(game.peer.started == 0);
        game.rogue.frames = stops ? 3 : 20;
        if (!stops) {
            game.ExpectRemoved(NetCloseReason::ProtocolViolation);
            CHECK(logs.expected == 1);
            continue;
        }

        game.table.Run(20);
        CHECK((game.rogue.sent == 3 && game.peer.closed == 0 && logs.expected == 1));
        CHECK(Games::Drops(game.Stats(), NetRpcStage::Receive, NetRpcDrop::NotStarted) == 3);
        game.peer.ReportReady();
        REQUIRE(game.table.RunUntil([&]() noexcept { return game.peer.started == 1; }));
        game.Aim(game.Spawn(true), "RpcActor::Wave");
        game.rogue.frames = 1;
        game.table.Run(5);
        CHECK((bodies.count == 1 && game.peer.closed == 0));
    }
}

// 클라이언트의 한도를 지우고 매 frame 부르는 접속자다. 한도만큼만 돌고 내보낸다.
TEST(NetGameRpc_FloodsRemoveThePlayer) {
    GameLogCounter logs(NetAllocator());
    logs.expectedText = "keeps calling far more RPCs than allowed";
    SettingsTable settings;
    settings.Set("net.rpc.default_rate", "1");
    settings.Set("net.rpc.default_burst", "1");
    BodyLog bodies;
    RogueGame game(&settings.fixture.Context());
    game.Aim(game.Spawn(true), "RpcActor::Wave");
    game.rogue.frames = 4 * Second;
    game.ExpectRemoved(NetCloseReason::RpcFlood);
    CHECK((logs.expected == 1 && Has(StringView(logs.lastExpected), "RpcActor::Wave")));
    CHECK((bodies.count >= 1 && bodies.count <= 5));
    CHECK(Games::Drops(game.Stats(), NetRpcStage::Receive, NetRpcDrop::Rate) > 32);
}

} // namespace rocks::net::test::net_game_rpc_tests_file

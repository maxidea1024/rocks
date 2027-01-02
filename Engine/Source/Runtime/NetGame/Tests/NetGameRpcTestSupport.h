#pragma once

#include "NetHostTextTestSupport.h"
#include "NetWorldReplicationTestSupport.h"
#include "NetWorldSessionTestSupport.h"

#include <Base/InitializerList.h>
#include <Gameplay/RpcContext.h>
#include <NetReplication/NetRpcMeter.h>
#include <NetReplication/NetRpcOutbox.h>
#include <NetReplication/NetRpcStats.h>
#include <WorldTestFixtures/RpcActorFixture.generated.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>

// 두 엔진 사이의 RPC를 끝에서 끝까지 보는 시험의 도구다(Docs/Design/GameNetworking 8.15·8.16절).
namespace rocks::net::test::net_game_rpc {

using namespace net_game;
using world_fixture::RpcActor;
using world_fixture::RpcComponent;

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
            self.time = context->Time();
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
    RpcTime time{};
    // 정하면 본문이 도는 동안 이 World가 고정 스텝 안인지 적는다.
    World* world = nullptr;
    bool inFixedSteps = false;
    // 정하면 RpcActor의 lastAmount를 차례대로 적는다.
    Array<int32>* values = nullptr;
    void (*react)(Object& object, void* user) noexcept = nullptr;
    void* user = nullptr;
};

// 두 엔진에 줄 것이다. CVar의 값은 프로세스에 하나라 문맥을 둘 둘 수 없다. 콘솔을 보는 시험은 한
// 쪽에만 준다.
struct GamesSetup {
    config::ConfigContext* server = nullptr;
    config::ConfigContext* client = nullptr;
    // null이면 누구나 권한 없이 들어온다.
    NetAuthProvider* auth = nullptr;
    // 두 쪽의 World에 더할 Subsystem이다.
    Span<const WorldSubsystemType> subsystems{};
    // 있으면 RegisterTestTypes 대신 부른다.
    Result<void> (*registerTypes)(TypeRegistry&) noexcept = nullptr;
    // 서버의 한 프레임 동안 클라이언트가 도는 짧은 프레임의 수다.
    uint32 clientFrames = 1;
};

// 메모리 망으로 이은 전용 서버 엔진과 클라이언트 엔진이다. 시각은 Step으로만 흐른다.
struct Games {
    explicit Games(config::ConfigContext* settings = nullptr) noexcept
        : Games(GamesSetup{.server = settings, .client = settings}) {
    }

    explicit Games(const GamesSetup& setup) noexcept
        : server(NetMode::DedicatedServer), client(NetMode::Standalone),
          clientFrames(setup.clientFrames) {
        client.config.fixedFrameDeltaSeconds /= static_cast<double>(clientFrames);
        server.config.settings = setup.server;
        client.config.settings = setup.client;
        server.state.host.auth = setup.auth != nullptr ? setup.auth : server.state.host.auth;
        server.game.worldSubsystems = setup.subsystems;
        client.game.worldSubsystems = setup.subsystems;
        if (setup.registerTypes != nullptr) {
            server.config.registerTypes = setup.registerTypes;
            client.config.registerTypes = setup.registerTypes;
        }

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
        for (uint32 frame = 0; frame < clientFrames; ++frame) {
            StepClient();
        }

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

    // 서버 World의 객체에서 부른다.
    template <class Function>
    void Tell(ObjectHandle actor, Function&& function) noexcept {
        rules = &server.state;
        CHECK(server.Current()->With<RpcActor>(actor, static_cast<Function&&>(function)));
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

    // 클라이언트 World의 짝이다. actor는 서버의 것이다.
    template <class Function>
    uint32 LookHere(ObjectHandle actor, Function&& function) noexcept {
        auto read =
            client.Current()->With<RpcActor>(Remote(actor), static_cast<Function&&>(function));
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

    // 서버가 부른 것의 등식이다(8.19절). 접속자는 하나다. RPC마다 센 것도 본다.
    bool IsBalanced() noexcept {
        const NetStatBlock& sent = ServerStats();
        const NetStatBlock& got = ClientStats();
        const NetRpcOutbox& outbox = server.Host().ServerReplication()->Rpcs();
        return MetersAgree() &&
               sent.Total(StatRpcEnqueued) ==
                   sent.Total(StatRpcConfirmed) + sent.Total(StatRpcUnreliableSent) +
                       AllDrops(sent, NetRpcStage::Send) + outbox.PendingCalls(LinkAt(server, 0)) &&
               sent.Total(StatRpcCalled) == sent.Total(StatRpcLocal) + sent.Total(StatRpcQueued) +
                                                AllDrops(sent, NetRpcStage::Call) +
                                                outbox.HeldCalls() &&
               got.Total(StatRpcReceived) ==
                   got.Total(StatRpcExecuted) + got.Total(StatRpcEmpty) +
                       AllDrops(got, NetRpcStage::Receive) +
                       client.Host().ClientReplication()->WaitingRpcCount();
    }

    // RPC마다 센 것(NetRpcMeter)의 합이 통계와 같은지다. 통계는 World가 바뀌어도 이어지므로 첫
    // World에서만 맞는다.
    static bool MeterAgrees(const NetRpcMeter& meter, const NetStatBlock& stats) noexcept {
        bool same = meter.Sum(NetRpcTally::Called) == stats.Total(StatRpcCalled) &&
                    meter.Sum(NetRpcTally::Local) == stats.Total(StatRpcLocal) &&
                    meter.Sum(NetRpcTally::Enqueued) == stats.Total(StatRpcEnqueued) &&
                    meter.Sum(NetRpcTally::Confirmed) == stats.Total(StatRpcConfirmed) &&
                    meter.Sum(NetRpcTally::UnreliableSent) == stats.Total(StatRpcUnreliableSent) &&
                    meter.Sum(NetRpcTally::Executed) == stats.Total(StatRpcExecuted);
        for (const NetRpcStage stage : {NetRpcStage::Call, NetRpcStage::Send}) {
            for (uint32 why = 0; why <= static_cast<uint32>(NetRpcDrop::WorldEnded); ++why) {
                const auto reason = static_cast<NetRpcDrop>(why);
                const NetStat* stat = FindRpcDropStat(stage, reason);
                same = same &&
                       meter.SumDrops(stage, reason) == (stat != nullptr ? stats.Total(*stat) : 0);
            }
        }

        return same;
    }

    bool MetersAgree() noexcept {
        return MeterAgrees(server.Host().ServerReplication()->RpcMeter(), ServerStats()) &&
               MeterAgrees(client.Host().ClientReplication()->RpcMeter(), ClientStats());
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
    uint32 clientFrames = 1;
};

} // namespace rocks::net::test::net_game_rpc

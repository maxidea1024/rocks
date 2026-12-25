#include "NetGameTestSupport.h"
#include "NetWorldReceiverTestSupport.h"

#include <Base/InitializerList.h>
#include <NetReplication/NetClientReplication.h>
#include <NetReplication/NetReplicationMessages.h>
#include <NetReplication/NetServerReplication.h>
#include <Object/ObjectRegistry.h>
#include <WorldTestFixtures/ReplicatedActorFixture.generated.h>

// 접속한 클라이언트가 서버의 World를 받는 길 전체의 시험이다: 서버 World, 세션, NetHost, 클라이언트
// World(Docs/Design/GameNetworking 6.24절).
namespace rocks::net::test::net_world_session_tests_file {

using namespace net_game;
using world_fixture::ReplicatedActor;
using world_fixture::ReplicatedPairActor;

namespace {

class SessionSender final : public NetMessageSender {
public:
    explicit SessionSender(NetConnection& connection) noexcept : connection_(connection) {
    }

    Result<uint32> TrySendMessage(Span<const uint8> message) noexcept override {
        return connection_.TrySendMessage(message);
    }

    NetMessageRoom MessageRoom() const noexcept override {
        return connection_.MessageRoom();
    }

private:
    NetConnection& connection_;
};

// 서버 World 하나를 상대 서버의 세션에 잇는다. 접속자는 한 번에 하나다.
struct SessionWorld final : public NetSessionServerHandler {
    // Serve한 뒤, 접속하기 전에 부른다.
    void Open(PeerServer& target) noexcept {
        peer = &target;
        server.desc.worldEpoch = static_cast<uint8>(target.session.WorldNumber());
        REQUIRE(server.Open());
        target.state = this;
    }

    void OnPlayerReady(NetSessionPlayer& player) noexcept override {
        auto added = server.replication->AddConnection(player.Connection().NextPacketNumber());
        REQUIRE(added);
        link = added.Value();
        playerId = player.Id();
    }

    void OnPlayerLeft(NetSessionPlayer&) noexcept override {
        if (link != 0) {
            server.replication->RemoveConnection(link);
            link = 0;
        }
    }

    bool WriteFrames(NetSessionPlayer&, NetPacketWriter& packet) noexcept override {
        return link != 0 && server.replication->WriteState(link, packet);
    }

    void OnMessageDelivered(NetSessionPlayer&, uint32 sequence) noexcept override {
        if (link != 0) {
            server.Server().OnMessageDelivered(link, sequence);
        }
    }

    void OnPacketFate(NetSessionPlayer&, const NetPacketFate& fate) noexcept override {
        if (link != 0) {
            server.Server().OnPacketFate(link, fate);
        }
    }

    NetSessionPlayer* Player() noexcept {
        return link != 0 ? peer->session.FindPlayer(playerId) : nullptr;
    }

    // 서버 World의 frame 하나다.
    void Step() noexcept {
        server.Frame();
        server.Send();
        if (NetSessionPlayer* player = Player(); player != nullptr) {
            SessionSender sender(player->Connection());
            server.replication->SendLargeRecords(link, sender);
        }
    }

    ServerWorld server{{}, false};
    PeerServer* peer = nullptr;
    uint32 link = 0;
    uint32 playerId = 0;
};

// 서버 World와 그 서버에 접속하는 엔진이다. World의 메모리 함정이 엔진보다 오래 산다.
struct Joined {
    Joined() noexcept : table(NetMode::Standalone) {
        table.Serve("Arena");
        world.Open(table.server);
    }

    void Step() noexcept {
        world.Step();
        table.Step();
    }

    template <class Done>
    bool RunUntil(Done&& done, uint32 maxFrames = 5 * Second) noexcept {
        for (uint32 frame = 0; frame < maxFrames && !done(); ++frame) {
            Step();
        }

        return done();
    }

    void Join() noexcept {
        REQUIRE(table.Start());
        REQUIRE(table.Host().TryConnect(table.connect));
        REQUIRE(RunUntil([&]() noexcept {
            return table.Host().State() == NetHostState::Playing && world.link != 0;
        }));
    }

    // 지금까지 바뀐 것이 모두 도착할 때까지 돈다.
    bool Settle(uint32 maxFrames = 5 * Second) noexcept {
        Step();
        return RunUntil(
            [&]() noexcept {
                return world.link != 0 && world.server.Server().IsSettled(world.link);
            },
            maxFrames);
    }

    ObjectHandle Remote(ObjectHandle actor) noexcept {
        const NetClientReplication* replication = table.Host().ClientReplication();
        return replication != nullptr ? replication->Find(world.server.Find(actor))
                                      : ObjectHandle{};
    }

    // 메뉴로 돌아왔다.
    bool RunUntilOffline() noexcept {
        return RunUntil([&]() noexcept { return table.Host().State() == NetHostState::Offline; });
    }

    SessionWorld world;
    Table table;
};

} // namespace

// 접속하기 전에 있던 것과 그 뒤의 것이 모두 보이고, 나가면 서버의 World와 함께 없어진다.
TEST(NetWorldSession_ClientShowsTheServerWorld) {
    Joined game;
    ServerWorld& server = game.world.server;
    const ObjectHandle early = server.Spawn(ObjectTypeIdOf<ReplicatedPairActor>(), true);
    game.Join();
    NetHost& host = game.table.Host();
    REQUIRE(host.ClientReplication() != nullptr);
    CHECK(host.ServerReplication() == nullptr);
    REQUIRE(game.Settle());
    World& client = *game.table.Current();
    REQUIRE(client.HasActor(game.Remote(early)));
    CHECK(client.IsActorReceived(game.Remote(early)));

    const ObjectHandle late = server.Spawn(ObjectTypeIdOf<ReplicatedActor>(), true, early);
    SetScore(*server.world, late, 5);
    REQUIRE(game.Settle());
    const ObjectHandle mine = game.Remote(late);
    REQUIRE(client.HasActor(mine));
    CHECK(ScoreOf(client, mine) == 5);
    game.Step();
    CHECK(client.GetActorState(mine).Value() == ActorState::Playing);
    for (int32 score = 6; score < 40; ++score) {
        SetScore(*server.world, late, score);
        game.Step();
    }

    REQUIRE(game.Settle());
    CHECK(ScoreOf(client, mine) == 39);
    REQUIRE(server.world->DestroyActor(early));
    REQUIRE(game.Settle());
    CHECK((host.ClientReplication()->ObjectCount() == 1 && client.HasActor(mine)));

    host.Disconnect();
    REQUIRE(game.RunUntilOffline());
    CHECK(host.ClientReplication() == nullptr);
    REQUIRE(game.RunUntil([&]() noexcept { return game.world.link == 0; }));

    // 같은 서버에 다시 들어가면 새 World에 지금 있는 것만 온다.
    REQUIRE(host.TryConnect(game.table.connect));
    REQUIRE(game.RunUntil(
        [&]() noexcept { return host.State() == NetHostState::Playing && game.world.link != 0; }));
    REQUIRE(game.Settle());
    REQUIRE(host.ClientReplication() != nullptr);
    CHECK(host.ClientReplication()->ObjectCount() == 1);
    CHECK(ScoreOf(*game.table.Current(), game.Remote(late)) == 39);
}

// 한 패킷에 들지 않는 객체도 온다.
TEST(NetWorldSession_LargeObjectsArrive) {
    Joined game;
    ServerWorld& server = game.world.server;
    const ObjectHandle actor = server.Spawn(ObjectTypeIdOf<ReplicatedActor>(), true);
    Array<RootRef<Object>> items(game.table.allocator);
    for (uint32 index = 0; index < 250; ++index) {
        RootRef<Object> item = server.Item(actor);
        auto borrow = server.world->Objects().Resolve<world_fixture::ReplicatedItem>(
            server.world->Access(), item.Handle());
        REQUIRE(borrow);
        // 0이면 작아서 한 패킷에 다 든다.
        borrow.Value().Get().Value()->count = 0x40000000 + static_cast<int32>(index);
        REQUIRE(server.AddItem(actor, item.Handle()));
        REQUIRE(items.TryPushBack(Move(item)));
    }

    game.Join();
    REQUIRE(game.Settle(20 * Second));
    const NetClientReplication& received = *game.table.Host().ClientReplication();
    const NetObjectId id = server.Find(actor);
    REQUIRE(received.PartCount(id) == 251);
    World& client = *game.table.Current();
    for (uint32 part = 1; part <= 250; ++part) {
        auto borrow = client.Objects().Resolve<world_fixture::ReplicatedItem>(
            client.Access(), received.Store().Object(received.StateOf(id, part)));
        REQUIRE(borrow);
        CHECK(borrow.Value().Get().Value()->count == 0x40000000 + static_cast<int32>(part) - 1);
    }

    items.Clear();
}

// 상태로 읽을 수 없는 frame이나 메시지, 모르는 메시지가 오면 까닭을 남기고 메뉴로 돌아간다.
TEST(NetWorldSession_UnreadableStateEndsTheSession) {
    enum class Bad : uint8 {
        Frame,
        LargeRecord,
        UnknownMessage
    };
    for (const Bad bad : {Bad::Frame, Bad::LargeRecord, Bad::UnknownMessage}) {
        GameLogCounter logs(NetAllocator());
        Joined game;
        (void)game.world.server.Spawn(ObjectTypeIdOf<ReplicatedActor>(), true);
        game.Join();
        REQUIRE(game.Settle());
        CHECK(logs.errors == 0);
        const uint8 large[] = {NetLargeRecordMessageKind, 1};
        const uint8 unknown[] = {200, 1};
        if (bad == Bad::Frame) {
            game.table.server.stateFrames = 1;
        } else {
            REQUIRE(game.world.Player() != nullptr);
            REQUIRE(game.world.Player()->Connection().TrySendMessage(
                bad == Bad::LargeRecord ? Span<const uint8>(large) : Span<const uint8>(unknown)));
        }

        REQUIRE(game.RunUntilOffline());
        CHECK(game.table.Host().LastEnd().reason == NetCloseReason::ProtocolViolation);
        CHECK(game.table.Host().ClientReplication() == nullptr);
        REQUIRE(game.RunUntil([&]() noexcept { return game.table.server.left == 1; }));
        CHECK(game.table.server.leftReason == NetCloseReason::ProtocolViolation);
        CHECK((logs.errors > 0) == (bad != Bad::UnknownMessage));
    }
}

// 같은 클래스의 부분이 서버와 다르면 콘텐츠가 다른 것이다. 어긋난 채로 이어 가지 않는다.
TEST(NetWorldSession_DifferentContentEndsTheSession) {
    Joined game;
    ServerWorld& server = game.world.server;
    game.Join();
    REQUIRE(game.Settle());
    // World가 모르는 등록이다. 기본 부분 둘을 빼고 알린다.
    const ObjectHandle actor = server.Spawn(ObjectTypeIdOf<ReplicatedPairActor>(), false);
    auto id = server.Server().Register({.root = actor}, {});
    REQUIRE(id);
    REQUIRE(game.RunUntilOffline());
    CHECK(game.table.Host().LastEnd().reason == NetCloseReason::ContentMismatch);
    CHECK(!game.table.Host().LastEnd().text.IsEmpty());
    REQUIRE(game.RunUntil([&]() noexcept { return game.table.server.left == 1; }));
    CHECK(game.table.server.leftReason == NetCloseReason::ContentMismatch);
}

// 받는 중 어디에서 메모리가 없어도 접속은 이어지고 끝내 모두 온다. 접속을 여는 중이면 까닭을 남기고
// 끝나거나 온전히 들어온다.
TEST(NetWorldSession_SurvivesFailedAllocations) {
    Joined game;
    ServerWorld& server = game.world.server;
    game.Join();
    REQUIRE(game.Settle());
    World& client = *game.table.Current();
    uint32 failures = 0;
    bool reached = true;
    for (uint64 attempt = 1; reached; ++attempt) {
        const ObjectHandle actor = server.Spawn(ObjectTypeIdOf<ReplicatedPairActor>(), true);
        const RootRef<Object> item = server.Item(actor);
        REQUIRE(server.AddItem(actor, item.Handle()));
        reached = false;
        // 서버가 보낸 것이 도착하는 frame들이다. 서버 쪽은 실패시키지 않는다.
        for (uint32 frame = 0; frame < 4; ++frame) {
            game.world.Step();
            server.failing.FailOnAttempt(attempt);
            CHECK(game.table.engine->RunFrame().IsOk());
            reached = reached || server.failing.Attempts() >= attempt;
            server.failing.DisableFailure();
            game.table.StepPeers();
        }

        failures += reached;
        REQUIRE(game.table.Host().State() == NetHostState::Playing);
        REQUIRE(game.Settle());
        const ObjectHandle mine = game.Remote(actor);
        REQUIRE(client.HasActor(mine));
        CHECK(game.table.Host().ClientReplication()->PartCount(server.Find(actor)) == 4);
        REQUIRE(server.world->DestroyActor(actor));
        REQUIRE(game.Settle());
        CHECK(!client.HasActor(mine));
    }

    CHECK(failures > 5);
}

// 복제를 열 메모리가 없으면 들어가지 못할 뿐이다. 다음 접속은 온전하다.
TEST(NetWorldSession_JoinsSurviveFailedAllocations) {
    Joined game;
    ServerWorld& server = game.world.server;
    const ObjectHandle actor = server.Spawn(ObjectTypeIdOf<ReplicatedActor>(), true);
    REQUIRE(game.table.Start());
    NetHost& host = game.table.Host();
    uint32 refused = 0;
    bool reached = true;
    for (uint64 attempt = 1; reached; attempt += 1 + attempt / 8) {
        REQUIRE(host.TryConnect(game.table.connect));
        // 받아들여진 다음 frame이 World를 연다.
        REQUIRE(game.RunUntil([&]() noexcept {
            return host.ClientSession() != nullptr && host.ClientSession()->Accepted() != nullptr;
        }));
        reached = false;
        for (uint32 frame = 0; frame < 3; ++frame) {
            game.world.Step();
            server.failing.FailOnAttempt(attempt);
            CHECK(game.table.engine->RunFrame().IsOk());
            reached = reached || server.failing.Attempts() >= attempt;
            server.failing.DisableFailure();
            game.table.StepPeers();
        }

        REQUIRE(game.RunUntil([&]() noexcept {
            return host.State() == NetHostState::Playing || host.State() == NetHostState::Offline;
        }));
        CHECK(!game.table.engine->IsExitRequested());
        if (host.State() == NetHostState::Offline) {
            ++refused;
            CHECK(host.ClientReplication() == nullptr);
        } else {
            REQUIRE(game.RunUntil([&]() noexcept { return game.world.link != 0; }));
            REQUIRE(game.Settle());
            CHECK(game.table.Current()->HasActor(game.Remote(actor)));
            host.Disconnect();
        }

        REQUIRE(game.RunUntilOffline());
        REQUIRE(game.RunUntil([&]() noexcept { return game.world.link == 0; }));
    }

    CHECK(refused > 0);
}

namespace {

// 받은 Actor가 시작할 때 action을 한 번 부른다. 서버의 같은 타입은 그대로 둔다.
struct OnFirstAwake {
    using Action = void (*)(Joined& game) noexcept;

    OnFirstAwake(Joined& joined, Action wanted) noexcept : game(joined), action(wanted) {
        ReplicatedActor::SetAwakeHook(
            [](ReplicatedActor& actor, void* user) noexcept {
                auto& self = *static_cast<OnFirstAwake*>(user);
                if (!actor.GetWorld().HasActorAuthority(actor.Handle()) && self.calls++ == 0) {
                    self.action(self.game);
                }

                return Result<void>::Success();
            },
            this);
    }

    ~OnFirstAwake() {
        ReplicatedActor::SetAwakeHook(nullptr, nullptr);
    }

    OnFirstAwake(const OnFirstAwake&) = delete;
    OnFirstAwake& operator=(const OnFirstAwake&) = delete;

    Joined& game;
    Action action;
    uint32 calls = 0;
};

void LeaveSession(Joined& game) noexcept {
    game.table.Host().Disconnect();
}

void TravelAway(Joined& game) noexcept {
    CHECK(game.table.Open("Harbor"));
}

} // namespace

// 받은 Actor의 hook이 세션을 떠나거나 다른 World를 열어도 된다. 받는 단계가 도는 중이다.
TEST(NetWorldSession_HooksMayLeaveTheSession) {
    for (const bool travels : {false, true}) {
        GameLogCounter logs(NetAllocator());
        Joined game;
        ServerWorld& server = game.world.server;
        game.Join();
        REQUIRE(game.Settle());
        OnFirstAwake hook(game, travels ? &TravelAway : &LeaveSession);
        (void)server.Spawn(ObjectTypeIdOf<ReplicatedActor>(), true);
        (void)server.Spawn(ObjectTypeIdOf<ReplicatedPairActor>(), true);
        REQUIRE(game.RunUntilOffline());
        CHECK(hook.calls >= 1);
        CHECK(game.table.Host().LastEnd().reason == NetCloseReason::Quit);
        CHECK(game.table.Host().ClientReplication() == nullptr);
        REQUIRE(game.table.Current() != nullptr);
        CHECK(game.table.Current()->Name() == StringView(travels ? "Harbor" : "Menu"));
        REQUIRE(game.RunUntil([&]() noexcept { return game.world.link == 0; }));
        CHECK(logs.errors == 0);

        // 다시 들어갈 수 있다.
        REQUIRE(game.table.Host().TryConnect(game.table.connect));
        REQUIRE(game.RunUntil([&]() noexcept {
            return game.table.Host().State() == NetHostState::Playing && game.world.link != 0;
        }));
        REQUIRE(game.Settle());
        CHECK(game.table.Host().ClientReplication()->ObjectCount() == 2);
    }
}

// 게임이 EndPlay를 바로 부른 World에는 더 만들지 않는다. 세션은 이어지고 떠날 수 있다.
TEST(NetWorldSession_EndedWorldsReceiveNothing) {
    GameLogCounter logs(NetAllocator());
    Joined game;
    ServerWorld& server = game.world.server;
    (void)server.Spawn(ObjectTypeIdOf<ReplicatedActor>(), true);
    game.Join();
    REQUIRE(game.Settle());
    World& client = *game.table.Current();
    REQUIRE(client.EndPlay(EndPlayReason::Quit));
    (void)server.Spawn(ObjectTypeIdOf<ReplicatedPairActor>(), true);
    for (uint32 frame = 0; frame < 10; ++frame) {
        game.Step();
    }

    REQUIRE(game.table.Current() == &client);
    CHECK(game.table.Host().ClientReplication() == nullptr);
    uint32 received = 0;
    client.ForEachActor([&](ObjectHandle actor) noexcept {
        received += client.IsActorReceived(actor) && !client.IsPendingDestroy(actor) ? 1 : 0;
    });
    CHECK(received == 0);
    CHECK((game.table.Host().State() == NetHostState::Playing && logs.warnings == 0));
    game.table.Host().Disconnect();
    REQUIRE(game.RunUntilOffline());
    // 새 World가 같은 주소에 놓일 수 있다.
    REQUIRE(game.table.Current() != nullptr);
    CHECK(game.table.Current()->Name() == StringView("Menu"));
    CHECK(logs.errors == 0);
}

// 세션이 끝난 뒤에 World가 남으면(끝내는 중이라 메뉴를 열지 않는다) 받은 것도 남는다. 그 World가
// 도는 동안 다른 접속을 시작해도 된다.
TEST(NetWorldSession_WorldsMayOutliveTheSession) {
    GameLogCounter logs(NetAllocator());
    Joined game;
    ServerWorld& server = game.world.server;
    const ObjectHandle actor = server.Spawn(ObjectTypeIdOf<ReplicatedActor>(), true);
    game.Join();
    REQUIRE(game.Settle());
    World& client = *game.table.Current();
    const ObjectHandle mine = game.Remote(actor);
    NetHost& host = game.table.Host();
    host.Disconnect();
    game.table.engine->RequestExit();
    REQUIRE(game.RunUntilOffline());
    REQUIRE((game.table.Current() == &client && host.ClientReplication() != nullptr));
    CHECK((client.HasActor(mine) && client.IsActorHeldByServer(mine)));
    REQUIRE(host.TryConnect(game.table.connect));
    // 새 접속이 서버의 World를 열기 전까지다. 그 뒤에는 옛 World가 없다.
    uint32 frames = 0;
    while (frames < 5) {
        game.Step();
        if (host.State() != NetHostState::Preparing && host.State() != NetHostState::Connecting &&
            host.State() != NetHostState::Joining) {
            break;
        }

        ++frames;
        REQUIRE(game.table.Current() == &client);
        CHECK((host.ClientReplication() != nullptr && client.HasActor(mine)));
    }

    CHECK(frames > 0);
    CHECK((logs.errors == 0 && logs.warnings == 0));
}

} // namespace rocks::net::test::net_world_session_tests_file

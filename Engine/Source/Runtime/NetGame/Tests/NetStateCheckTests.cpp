#include "NetPlacementTestSupport.h"
#include "NetWorldSessionTestSupport.h"

#include <Base/InitializerList.h>
#include <NetReplication/NetReplicationStats.h>
#include <NetReplication/NetSchema.h>
#include <NetReplication/NetTypeSchema.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <World/ActorReplication.generated.h>
#include <World/SceneComponent.generated.h>
#include <WorldTestFixtures/PlacedActorFixture.generated.h>
#include <WorldTestFixtures/ReplicatedActorFixture.generated.h>

// 서버가 정한 복제 검증을 양쪽이 따르고, 어긋난 객체를 다시 받는 규칙의
// 시험이다(Docs/Design/GameNetworking 6.38–6.40절).
namespace rocks::net::test::net_state_check_tests_file {

using namespace net_game;
using world_fixture::PlacedActor;
using world_fixture::ReplicatedActor;
using world_fixture::ReplicatedItem;

namespace {

// 접속자가 받은 상태를 실제로 읽는 World다. 알린 설정과 다르게 쓴 레코드는 읽지 못한다.
struct PeerWorld final : public NetSessionClientHandler {
    void OnJoinAccepted(const NetJoinAccepted& accepted) noexcept override {
        NetClientReplicationDesc desc;
        desc.recordGuards = (accepted.stateChecks & NetCheckRecordGuards) != 0;
        desc.checksum = (accepted.stateChecks & NetCheckStateSums) != 0;
        desc.worldEpoch = static_cast<uint8>(accepted.worldNumber);
        client.Open(desc);
    }

    NetFrameOutcome OnFrame(NetConnection&, NetFrameKind kind,
                            NetBitReader& reader) noexcept override {
        return kind != NetFrameKind::State ? NetFrameOutcome::Accepted
                                           : Judge(client.receiver->ReadState(reader, nullptr));
    }

    NetFrameOutcome OnMessage(NetConnection&, Span<const uint8> message) noexcept override {
        return Judge(client.receiver->ReadMessage(message, nullptr));
    }

    static NetFrameOutcome Judge(const Result<void>& read) noexcept {
        CHECK(read);
        return read ? NetFrameOutcome::Accepted : NetFrameOutcome::Rejected;
    }

    // 서버가 엔진이다.
    ClientWorld client{true, {}, WorldTypes::Engine};
};

NetStatBlock& ServerStats(Table& table) noexcept {
    return table.Host().ServerSession()->Endpoint().Stats().Host();
}

NetStatBlock& ClientStats(Table& table) noexcept {
    return table.Host().ClientSession()->Endpoint().Stats().Host();
}

NetObjectId IdOf(Table& table, ObjectHandle actor) noexcept {
    return table.Host().ServerReplication()->Find(actor);
}

Result<uint32> SendBytes(PeerClient& peer, Span<const uint8> message) noexcept {
    NetConnection* connection = peer.session.Connection();
    return connection != nullptr ? connection->TrySendMessage(message)
                                 : Result<uint32>::Failure(ErrorCode::NotReady);
}

// 이 객체의 전체 상태를 청한다.
void Ask(PeerClient& peer, uint32 worldNumber, NetObjectId object) noexcept {
    uint8 message[NetStateRequestBytes];
    WriteStateRequest({.worldEpoch = static_cast<uint8>(worldNumber), .object = object},
                      Span<uint8>(message));
    CHECK(SendBytes(peer, Span<const uint8>(message)));
}

// 바뀐 것으로 표시하지 않는다.
void WriteUnmarked(World& world, ObjectHandle actor, int32 score) noexcept {
    auto borrow = world.Objects().Resolve<ReplicatedActor>(world.Access(), actor);
    REQUIRE(borrow);
    auto value = borrow.Value().Get();
    REQUIRE(value);
    value.Value()->score = score;
}

void SetCount(World& world, ObjectHandle item, int32 count) noexcept {
    {
        auto borrow = world.Objects().Resolve<ReplicatedItem>(world.Access(), item);
        REQUIRE(borrow);
        auto value = borrow.Value().Get();
        REQUIRE(value);
        value.Value()->count = count;
    }

    MarkField(world, item, "count");
}

// 주인에게만 보이게 한다.
void MakeOwnerOnly(World& world, ObjectHandle actor) noexcept {
    auto type = world.Objects().Types().Acquire(ObjectTypeIdOf<Actor>());
    PropertyPathBuffer path;
    REQUIRE(type && ParsePropertyPath(type.Value(), StringView("replication.filter"), path));
    FieldValue filter(NetAllocator());
    filter.kind = ValueKind::Enum;
    filter.type = TypeIdOf<NetFilterKind>();
    filter.signedInteger = static_cast<int64>(NetFilterKind::OwnerOnly);
    REQUIRE(PathWrite(world.Objects(), world.Access(), actor, path.View(), filter));
}

// 접속한 엔진이 받아 둔 score를 틀린 값으로 바꾼다. 받은 상태와 World의 값이 함께 틀린다.
void SpoilScore(Joined& game, ObjectHandle actor, int32 wrong) noexcept {
    const NetClientReplication& received = *game.table.Host().ClientReplication();
    const NetStateRef ref = received.StateOf(game.world.server.Find(actor));
    REQUIRE(ref.IsValid());
    const NetSchema& schema = received.Store().Type(ref)->Schema();
    const Span<const uint8> state = received.Store().State(ref);
    uint32 spoiled = 0;
    for (usize field = 0; field < schema.Fields().Size(); ++field) {
        if (schema.Fields()[field].name == StringView("score")) {
            const auto changed = schema.Quantize(
                field, &wrong, Span<uint8>(const_cast<uint8*>(state.Data()), state.Size()), {});
            CHECK(changed && changed.Value());
            ++spoiled;
        }
    }

    CHECK(spoiled == 1);
    WriteUnmarked(*game.table.Current(), game.Remote(actor), wrong);
}

// ReplicatedActor와 거기에 든 ReplicatedItem이다. 하나를 망가뜨리고 다른 하나를 바꾼다.
struct Pair {
    explicit Pair(Joined& game) noexcept
        : actor(game.world.server.Spawn(ObjectTypeIdOf<ReplicatedActor>(), true)),
          item(game.world.server.Item(actor)) {
        REQUIRE(game.world.server.AddItem(actor, item.Handle()));
        SetScore(*game.world.server.world, actor, 5);
    }

    ObjectHandle actor;
    RootRef<Object> item;
};

} // namespace

// 표식과 합은 서버가 정한다. 접속하는 쪽의 설정이 반대여도 서버가 싣는 대로 읽는다.
TEST(NetStateCheck_ClientsFollowTheServer) {
    for (const bool guards : {false, true}) {
        for (const uint32 interval : {0u, 1u, 3u}) {
            GameLogCounter logs(NetAllocator());
            Joined game(guards, interval);
            game.table.state.host.replication.recordGuards = !guards;
            game.table.state.host.replication.checksumInterval = interval == 0 ? 1 : 0;
            ServerWorld& server = game.world.server;
            const ObjectHandle actor = server.Spawn(ObjectTypeIdOf<ReplicatedActor>(), true);
            game.Join();
            for (int32 score = 1; score < 10; ++score) {
                SetScore(*server.world, actor, score);
                game.Step();
            }

            REQUIRE(game.Settle());
            CHECK(ScoreOf(*game.table.Current(), game.Remote(actor)) == 9);
            CHECK(ClientStats(game.table).Total(StatReplChecksumMismatch) == 0);
            CHECK(game.world.requests == 0);
            CHECK((logs.errors == 0 && logs.replicationErrors == 0));
        }
    }
}

// 서버가 알린 것과 실제로 쓰는 것이 같다. World를 바꿔도 같다.
TEST(NetStateCheck_ServersWriteWhatTheyAnnounce) {
    for (const bool guards : {false, true}) {
        for (const uint32 interval : {0u, 1u}) {
            PeerWorld views[2];
            Table table(NetMode::DedicatedServer);
            table.state.host.replication.recordGuards = guards;
            table.state.host.replication.checksumInterval = interval;
            REQUIRE(table.Start());
            const uint8 announced = static_cast<uint8>((guards ? NetCheckRecordGuards : 0) |
                                                       (interval != 0 ? NetCheckStateSums : 0));
            for (uint32 round = 0; round < 2; ++round) {
                const ObjectHandle actor = SpawnReplicated(table);
                table.peers[round].state = &views[round];
                PeerClient& peer = table.Join(round);
                REQUIRE(table.RunUntil([&]() noexcept { return peer.started == 1; }));
                CHECK(peer.stateChecks == announced);
                const uint32 link = LinkAt(table, 0);
                NetWorldReceiver& receiver = *views[round].client.receiver;
                for (int32 score = 1; score < 6; ++score) {
                    SetScore(*table.Current(), actor, score);
                    REQUIRE(RunUntilSettled(table, link));
                    receiver.Settle(nullptr, 0);
                }

                const ObjectHandle mine = receiver.Replication().Find(IdOf(table, actor));
                CHECK(ScoreOf(*views[round].client.world, mine) == 5);
                CHECK((receiver.TakeMismatch().IsNull() && peer.closed == 0));
                REQUIRE(table.Open("Harbor"));
                REQUIRE(table.RunUntil([&]() noexcept { return peer.closed == 1; }));
            }
        }
    }
}

// 듣기 시작할 때 읽은 것이 서버가 끝날 때까지 간다. 그 뒤에 바꾼 설정은 다음 서버의 것이다.
TEST(NetStateCheck_SettingsAreReadOncePerServer) {
    SettingsTable settings;
    settings.Set("net.debug.record_guards", "true");
    {
        PeerWorld views[3];
        Table table(NetMode::DedicatedServer);
        table.config.settings = &settings.fixture.Context();
        REQUIRE(table.Start());
        for (uint32 index = 0; index < 3; ++index) {
            const ObjectHandle actor = SpawnReplicated(table);
            SetScore(*table.Current(), actor, 7);
            table.peers[index].state = &views[index];
            PeerClient& peer = table.Join(index);
            REQUIRE(table.RunUntil([&]() noexcept { return peer.started == 1; }));
            CHECK(peer.stateChecks == NetCheckRecordGuards);
            REQUIRE(RunUntilSettled(table, LinkAt(table, table.Host().PlayerCount() - 1)));
            NetWorldReceiver& receiver = *views[index].client.receiver;
            receiver.Settle(nullptr, 0);
            CHECK(ScoreOf(*views[index].client.world,
                          receiver.Replication().Find(IdOf(table, actor))) == 7);
            CHECK(peer.closed == 0);
            if (index == 0) {
                settings.Set("net.debug.record_guards", "false");
                settings.Set("net.debug.checksum", "4");
            } else if (index == 1) {
                REQUIRE(table.Open("Harbor"));
                REQUIRE(table.RunUntil([&]() noexcept { return peer.closed == 1; }));
            }
        }
    }

    Table table(NetMode::DedicatedServer);
    table.config.settings = &settings.fixture.Context();
    REQUIRE(table.Start());
    PeerClient& peer = table.Join(0);
    REQUIRE(table.RunUntil([&]() noexcept { return peer.started == 1; }));
    CHECK(peer.stateChecks == NetCheckStateSums);
}

// 상태가 서버와 달라지면 한 번 청하고, 전체를 받아 다시 같아진다.
TEST(NetStateCheck_DifferentObjectsAreSentAgain) {
    GameLogCounter logs(NetAllocator());
    Joined game(true, 1);
    const Pair pair(game);
    World& server = *game.world.server.world;
    game.Join();
    REQUIRE(game.Settle());
    World& client = *game.table.Current();
    const ObjectHandle mine = game.Remote(pair.actor);
    for (int32 round = 1; round < 4; ++round) {
        SpoilScore(game, pair.actor, 77 + round);
        // 망가진 필드는 서버에서 바뀌지 않아 레코드에 실리지 않는다.
        SetCount(server, pair.item.Handle(), round);
        REQUIRE(game.RunUntil(
            [&]() noexcept { return game.world.requests == static_cast<uint32>(round); }));
        CHECK(game.world.requested == game.world.server.Find(pair.actor));
        REQUIRE(game.Settle());
        CHECK((client.HasActor(mine) && game.Remote(pair.actor) == mine));
        CHECK(ScoreOf(client, mine) == 5);
        CHECK(ClientStats(game.table).Total(StatReplChecksumMismatch) ==
              static_cast<uint64>(round));
        // 고친 뒤에는 다시 청하지 않는다.
        SetCount(server, pair.item.Handle(), 100 + round);
        REQUIRE(game.Settle());
        CHECK(game.world.requests == static_cast<uint32>(round));
    }

    CHECK((logs.replicationErrors == 3 && logs.errors == 0));
    CHECK(game.table.Host().State() == NetHostState::Playing);
}

// 신뢰 흐름이 가득 차 있으면 기다렸다가 청한다. 그동안 접속이 닫히지도, 잊지도 않는다.
TEST(NetStateCheck_RequestsWaitForRoom) {
    SettingsTable settings;
    settings.Set("net.reliable.max_message", "8");
    settings.Set("net.reliable.max_queued", "16");
    Joined game(false, 1);
    game.table.config.settings = &settings.fixture.Context();
    const Pair pair(game);
    World& server = *game.world.server.world;
    game.Join();
    REQUIRE(game.Settle());

    game.world.holdsMessages = true;
    NetConnection& connection = *game.table.Host().ClientSession()->Connection();
    Array<uint8> filler(NetAllocator());
    while (connection.MessageRoom().now > 0) {
        REQUIRE(filler.TryResize(connection.MessageRoom().now));
        filler[0] = FillerMessageKind;
        REQUIRE(connection.TrySendMessage(filler.View()));
    }

    SpoilScore(game, pair.actor, 77);
    const NetStatBlock& stats = ClientStats(game.table);
    int32 count = 0;
    REQUIRE(game.RunUntil([&]() noexcept {
        SetCount(server, pair.item.Handle(), ++count);
        return stats.Total(StatReplChecksumMismatch) == 1;
    }));
    for (uint32 frame = 0; frame < Second; ++frame) {
        SetCount(server, pair.item.Handle(), ++count);
        game.Step();
    }

    CHECK((game.world.requests == 0 && stats.Total(StatReplChecksumMismatch) == 1));
    CHECK(ScoreOf(*game.table.Current(), game.Remote(pair.actor)) == 77);
    REQUIRE(game.table.Host().State() == NetHostState::Playing);

    game.world.holdsMessages = false;
    REQUIRE(game.RunUntil([&]() noexcept { return game.world.requests == 1; }, 20 * Second));
    REQUIRE(game.Settle());
    CHECK(ScoreOf(*game.table.Current(), game.Remote(pair.actor)) == 5);
    CHECK((game.world.requests == 1 && stats.Total(StatReplChecksumMismatch) == 1));
}

// 요청을 보낼 메모리가 없어도 잊지 않는다.
TEST(NetStateCheck_RequestsSurviveFailedAllocations) {
    Joined game(false, 1);
    ServerWorld& server = game.world.server;
    const Pair pair(game);
    game.Join();
    REQUIRE(game.Settle());
    uint32 failures = 0;
    int32 count = 0;
    bool reached = true;
    for (uint64 attempt = 1; reached; ++attempt) {
        const uint32 before = game.world.requests;
        SpoilScore(game, pair.actor, 77);
        SetCount(*server.world, pair.item.Handle(), ++count);
        reached = false;
        for (uint32 frame = 0; frame < 4; ++frame) {
            game.world.Step();
            server.failing.FailOnAttempt(attempt);
            CHECK(game.table.engine->RunFrame().IsOk());
            reached = reached || server.failing.Attempts() >= attempt;
            server.failing.DisableFailure();
            game.table.StepPeers();
        }

        failures += reached;
        // 메모리가 없어 견주지 못했으면 다음 합이 알아챈다.
        REQUIRE(game.RunUntil([&]() noexcept {
            SetCount(*server.world, pair.item.Handle(), ++count);
            return game.world.requests != before;
        }));
        REQUIRE(game.Settle());
        CHECK(ScoreOf(*game.table.Current(), game.Remote(pair.actor)) == 5);
        CHECK(game.world.requests == before + 1);
    }

    CHECK(failures > 3);
}

// 서버는 청한 객체를 처음부터 다시 보낸다. 보낼 것이 없는 요청은 해롭지 않다.
TEST(NetStateCheck_ServersAnswerRequests) {
    Table table(NetMode::DedicatedServer);
    table.state.host.replication.checksumInterval = 1;
    REQUIRE(table.Start());
    const ObjectHandle actor = SpawnReplicated(table);
    const ObjectHandle hidden = SpawnReplicated(table);
    const ObjectHandle gone = SpawnReplicated(table);
    MakeOwnerOnly(*table.Current(), hidden);
    table.Step();
    const NetObjectId goneId = IdOf(table, gone);
    REQUIRE(!goneId.IsNull());
    PeerClient& peer = table.Join(0);
    REQUIRE(table.RunUntil([&]() noexcept { return peer.started == 1; }));
    const uint32 link = LinkAt(table, 0);
    REQUIRE(table.Current()->DestroyActor(gone));
    REQUIRE(RunUntilSettled(table, link));
    NetServerReplication& replication = *table.Host().ServerReplication();
    const NetStatBlock& stats = ServerStats(table);
    const auto asked = [&](uint64 count) noexcept {
        return table.RunUntil(
            [&]() noexcept { return stats.Total(StatReplResyncRequests) == count; });
    };

    uint32 frames = peer.frames;
    table.Run(10);
    REQUIRE(peer.frames == frames);
    Ask(peer, peer.worldNumber, IdOf(table, actor));
    REQUIRE(asked(1));
    REQUIRE(RunUntilSettled(table, link));
    CHECK(peer.frames > frames);
    CHECK(replication.RecordState(link, IdOf(table, actor)) == NetRecordState::Present);

    // 보이지 않는 것, 없어진 것, 없는 번호, 옛 generation, 범위 밖의 번호다.
    frames = peer.frames;
    const NetObjectId id = IdOf(table, actor);
    const NetObjectId others[] = {
        IdOf(table, hidden),   goneId,
        NetObjectId{},         NetObjectId(id.Index(), static_cast<uint8>(id.Generation() + 1)),
        NetObjectId(5'000, 1), NetObjectId(NetObjectId::MaxIndex, 0xff)};
    uint64 count = 1;
    for (const NetObjectId other : others) {
        Ask(peer, peer.worldNumber, other);
        REQUIRE(asked(++count));
        table.Run(10);
        CHECK((peer.frames == frames && replication.IsSettled(link)));
    }

    CHECK(replication.RecordState(link, IdOf(table, hidden)) == NetRecordState::None);

    // 다른 월드의 요청은 세지도 않는다.
    Ask(peer, peer.worldNumber + 1, id);
    table.Run(Second);
    CHECK((stats.Total(StatReplResyncRequests) == count && peer.frames == frames));
    CHECK(peer.closed == 0);
}

// 청할 수 없는 세션의 요청과 틀린 메시지는 위반이다.
TEST(NetStateCheck_MalformedRequestsAreViolations) {
    enum class Bad : uint8 {
        SumsAreOff,
        Short,
        Long,
        HighEpoch,
        OtherKind
    };
    for (const Bad bad : {Bad::SumsAreOff, Bad::Short, Bad::Long, Bad::HighEpoch, Bad::OtherKind}) {
        Table table(NetMode::DedicatedServer);
        table.state.host.replication.recordGuards = true;
        table.state.host.replication.checksumInterval = bad == Bad::SumsAreOff ? 0 : 1;
        REQUIRE(table.Start());
        const ObjectHandle actor = SpawnReplicated(table);
        PeerClient& peer = table.Join(0);
        REQUIRE(table.RunUntil([&]() noexcept { return peer.started == 1; }));
        uint8 message[NetStateRequestBytes + 1]{};
        WriteStateRequest(
            {.worldEpoch = static_cast<uint8>(peer.worldNumber), .object = IdOf(table, actor)},
            Span<uint8>(message, NetStateRequestBytes));
        usize size = NetStateRequestBytes;
        size += bad == Bad::Long ? 1 : 0;
        size -= bad == Bad::Short ? 1 : 0;
        message[1] |= bad == Bad::HighEpoch ? NetWorldEpochMask + 1 : 0;
        message[0] = bad == Bad::OtherKind ? NetLargeRecordMessageKind : message[0];
        REQUIRE(SendBytes(peer, Span<const uint8>(message, size)));
        REQUIRE(table.RunUntil([&]() noexcept { return peer.closed == 1; }));
        CHECK(peer.reason == NetCloseReason::ProtocolViolation);
        CHECK(ServerStats(table).Total(StatReplResyncRequests) == 0);
        REQUIRE(table.RunUntil([&]() noexcept { return table.Host().PlayerCount() == 0; }));
        CHECK(!table.engine->IsExitRequested());
    }
}

// 요청을 끝없이 보내는 접속자가 있어도 남의 값은 그대로 제때 간다.
TEST(NetStateCheck_FloodsDoNotDelayOthers) {
    Table table(NetMode::DedicatedServer);
    table.state.host.replication.checksumInterval = 1;
    REQUIRE(table.Start());
    const ObjectHandle actor = SpawnReplicated(table);
    PeerClient& flooder = table.Join(0);
    PeerClient& other = table.Join(1);
    REQUIRE(table.RunUntil([&]() noexcept { return flooder.started == 1 && other.started == 1; }));
    NetServerReplication& replication = *table.Host().ServerReplication();
    const uint32 links[] = {LinkAt(table, 0), LinkAt(table, 1)};
    REQUIRE((RunUntilSettled(table, links[0]) && RunUntilSettled(table, links[1])));
    int32 score = 0;
    // 바뀐 값이 이 연결에서 확인받을 때까지의 가장 긴 frame 수다.
    const auto longest = [&](uint32 link, bool floods) noexcept {
        uint32 most = 0;
        for (uint32 round = 0; round < 30; ++round) {
            SetScore(*table.Current(), actor, ++score);
            uint32 frames = 0;
            do {
                for (uint32 index = 0; floods && index < 64; ++index) {
                    if (flooder.session.Connection()->MessageRoom().now >= NetStateRequestBytes) {
                        Ask(flooder, flooder.worldNumber, IdOf(table, actor));
                    }
                }

                table.Step();
            } while (++frames < Second && !replication.IsSettled(link));

            most = frames > most ? frames : most;
        }

        return most;
    };

    // 요청 하나에 다시 받기 시작하는 쪽이 flooder의 연결이다.
    Ask(flooder, flooder.worldNumber, IdOf(table, actor));
    bool first = false;
    bool second = false;
    for (uint32 frame = 0; frame < Second; ++frame) {
        table.Step();
        first = first || !replication.IsSettled(links[0]);
        second = second || !replication.IsSettled(links[1]);
    }

    REQUIRE(first != second);
    const uint32 watched = links[first ? 1 : 0];
    const uint32 quiet = longest(watched, false);
    const uint32 flooded = longest(watched, true);
    CHECK((flooded < Second && flooded <= quiet + 1));
    REQUIRE(table.RunUntil(
        [&]() noexcept { return ServerStats(table).Total(StatReplResyncRequests) > 2'000; },
        30 * Second));
    CHECK((flooder.closed == 0 && other.closed == 0));
    REQUIRE(table.RunUntil(
        [&]() noexcept {
            return replication.IsSettled(links[0]) && replication.IsSettled(links[1]);
        },
        60 * Second));
}

// 표시 없이 바꾼 필드를 찾는다. 도는 중에 켜고 끌 수 있고, 찾기만 할 뿐 보내지는 않는다.
TEST(NetStateCheck_VerifyDirtyFindsUnmarkedWrites) {
    SettingsTable settings;
    GameLogCounter logs(NetAllocator());
    Table table(NetMode::DedicatedServer);
    table.config.settings = &settings.fixture.Context();
    REQUIRE(table.Start());
    const ObjectHandle actor = SpawnReplicated(table);
    PeerClient& peer = table.Join(0);
    REQUIRE(table.RunUntil([&]() noexcept { return peer.started == 1; }));
    const uint32 link = LinkAt(table, 0);
    REQUIRE(RunUntilSettled(table, link));
    const NetStatBlock& stats = ServerStats(table);
    WriteUnmarked(*table.Current(), actor, 3);
    table.Run(5);
    CHECK((stats.Total(StatReplMissedDirty) == 0 && logs.replicationErrors == 0));

    settings.Set("net.debug.verify_dirty", "1");
    table.Run(5);
    CHECK((stats.Total(StatReplMissedDirty) > 0 && logs.replicationErrors == 1));
    CHECK(table.Host().ServerReplication()->IsSettled(link));

    MarkField(*table.Current(), actor, "score");
    REQUIRE(RunUntilSettled(table, link));
    const uint64 missed = stats.Total(StatReplMissedDirty);
    SetScore(*table.Current(), actor, 4);
    table.Run(5);
    CHECK((stats.Total(StatReplMissedDirty) == missed && logs.replicationErrors == 1));
    settings.Set("net.debug.verify_dirty", "0");
    WriteUnmarked(*table.Current(), actor, 5);
    table.Run(5);
    CHECK((stats.Total(StatReplMissedDirty) == missed && logs.warnings == 0));
}

// 상한은 World를 열 때 쓴다. 클라이언트가 받지 못할 만큼 큰 서버는 열지 않는다.
TEST(NetStateCheck_WorldsKeepTheirLimits) {
    for (const uint32 refused : {0u, 1u, NetClientReplicationDesc{}.maxObjects + 1}) {
        GameLogCounter logs(NetAllocator());
        Table table(NetMode::DedicatedServer);
        table.state.host.replication.maxObjects = refused;
        CHECK(table.Start().Error() == ErrorCode::InvalidArgument);
        CHECK(logs.errors > 0);
    }

    for (const bool limited : {false, true}) {
        GameLogCounter logs(NetAllocator());
        PeerWorld view;
        Table table(NetMode::DedicatedServer);
        if (limited) {
            table.state.host.replication.maxObjects = 3;
            table.state.host.replication.maxGroups = 1;
            table.state.host.replication.maxTokens = 0;
        }

        REQUIRE(table.Start());
        NetServerReplication& replication = *table.Host().ServerReplication();
        World& world = *table.Current();
        const ObjectHandle parent = SpawnReplicated<PlacedActor>(table);
        const ObjectHandle actor = SpawnReplicated<PlacedActor>(table);
        (void)SpawnReplicated(table);
        AttachActor(world, actor, MountOf(world, parent), "Grip");
        table.Step();
        CHECK(replication.ObjectCount() == (limited ? 2u : 3u));
        CHECK(logs.errors == (limited ? 1u : 0u));
        REQUIRE(replication.AddGroup("Red"));
        CHECK(static_cast<bool>(replication.AddGroup("Blue")) == !limited);

        // 번호를 주지 못한 이름은 온전히 간다.
        table.peers[0].state = &view;
        PeerClient& peer = table.Join(0);
        REQUIRE(table.RunUntil([&]() noexcept { return peer.started == 1; }));
        REQUIRE(RunUntilSettled(table, LinkAt(table, 0)));
        view.client.receiver->Settle(nullptr, 0);
        World& client = *view.client.world;
        const ObjectHandle mine = view.client.receiver->Replication().Find(IdOf(table, actor));
        REQUIRE(client.HasActor(mine));
        auto grips =
            client.With<SceneComponent>(RootOf(client, mine), [](SceneComponent& root) noexcept {
                return root.AttachSocketName() == StringView("Grip") && !root.Parent().IsNull();
            });
        CHECK((grips && grips.Value()));
        CHECK((ServerStats(table).Value(StatReplTokens) > 0.0) == !limited);
        CHECK(peer.closed == 0);
    }
}

// 이 프로세스가 모르던 이름을 정한 수보다 많이 보내는 서버는 떠난다.
TEST(NetStateCheck_ClientsLimitNewNames) {
    for (const bool limited : {false, true}) {
        GameLogCounter logs(NetAllocator());
        Joined game;
        if (limited) {
            game.table.state.host.replication.maxNewNames = 0;
        }

        ServerWorld& server = game.world.server;
        const ObjectHandle parent = server.Spawn(ObjectTypeIdOf<PlacedActor>(), true);
        const ObjectHandle child = server.Spawn(ObjectTypeIdOf<PlacedActor>(), true);
        game.Join();
        REQUIRE(game.Settle());
        AttachActor(*server.world, child, MountOf(*server.world, parent), "Grip");
        if (!limited) {
            REQUIRE(game.Settle());
            CHECK((game.table.Host().State() == NetHostState::Playing && logs.errors == 0));
            continue;
        }

        REQUIRE(game.RunUntilOffline());
        CHECK(game.table.Host().LastEnd().reason == NetCloseReason::ProtocolViolation);
        CHECK(logs.errors == 1);
    }
}

} // namespace rocks::net::test::net_state_check_tests_file

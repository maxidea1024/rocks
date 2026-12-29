#include "NetWorldLevelTestSupport.h"
#include "NetWorldSessionTestSupport.h"

#include <Base/InitializerList.h>
#include <World/SceneComponent.generated.h>

// 레벨에 놓인 Actor를 세션을 거쳐 잇는 시험이다(Docs/Design/GameNetworking 6.51–6.54절).
namespace rocks::net::test::net_world_level_session_tests_file {

using namespace net_game;

// 접속한 엔진이 올린 레벨이 서버의 것과 이어진다. 내렸다 다시 올려도 이어진다.
// 세션이 메시지의 차례와 도착을 정한다.
TEST(NetWorldSession_LevelsJoinOverTheSession) {
    Joined game;
    ServerWorld& server = game.world.server;
    GameLogCounter logs(server.allocator);
    SavedLevel saved(server.allocator, server.types, nullptr, nullptr);
    REQUIRE(!saved.Open(*server.world, server.types).IsNull());
    game.Join();
    World& client = *game.table.Current();
    TypeRegistry& types = game.table.engine->Types();
    const auto there = [&](uint32 member) noexcept {
        return server.world->FindActorByEntityId(saved.entities[member]);
    };
    const auto joined = [&](uint32 member) noexcept {
        const ObjectHandle here = client.FindActorByEntityId(saved.entities[member]);
        return !here.IsNull() && game.Remote(there(member)) == here;
    };
    const auto allJoined = [&]() noexcept {
        return joined(LevelPlain) && joined(LevelFlagged) && joined(LevelScored);
    };
    for (int32 round = 1; round < 4; ++round) {
        const ObjectHandle level = saved.Open(client, types);
        REQUIRE(!level.IsNull());
        REQUIRE(game.RunUntil(allJoined));
        SetScore(*server.world, there(LevelScored), round);
        REQUIRE(game.Settle());
        game.Step();
        CHECK(ScoreOf(client, client.FindActorByEntityId(saved.entities[LevelScored])) == round);
        REQUIRE(client.DestroyLevel(level));
        if (round != 2) {
            for (uint32 frame = 0; frame < 30; ++frame) {
                game.Step();
            }

            // 남은 하나는 GameState다.
            CHECK(game.table.Host().ClientReplication()->ObjectCount() == 1);
        }
    }

    CHECK((game.table.Host().State() == NetHostState::Playing && logs.errors == 0));
    CHECK((logs.warnings == 0 && logs.replicationErrors == 0 && logs.replicationWarnings == 0));
}

// 엔진이 서버일 때다. 접속한 World가 다른 내용의 레벨을 올렸으면 그 연결만 까닭과 함께 닫는다.
TEST(NetWorldSession_ServersCloseConnectionsWithOtherLevels) {
    PeerWorld views[2];
    Table table(NetMode::DedicatedServer);
    REQUIRE(table.Start());
    SavedLevel saved(table.allocator, views[0].client.types, nullptr,
                     [](World& author, SavedLevel& level, ObjectHandle) noexcept {
                         const ObjectHandle actor =
                             author.FindActorByEntityId(level.entities[LevelPlain]);
                         CHECK(author.AddComponent<SceneComponent>(actor));
                     });
    World& world = *table.Current();
    const ObjectHandle placed = saved.Open(world, table.engine->Types());
    REQUIRE(!placed.IsNull());
    const NetServerLevels& levels = table.Host().ServerReplication()->Levels();
    REQUIRE(levels.PublishedCount() == 1);
    for (const bool sameContent : {true, false}) {
        PeerWorld& view = views[sameContent ? 0 : 1];
        PeerClient& peer = table.peers[sameContent ? 0 : 1];
        peer.state = &view;
        (void)table.Join(sameContent ? 0 : 1);
        REQUIRE(table.RunUntil([&]() noexcept { return peer.started == 1; }));
        REQUIRE(!saved.Open(*view.client.world, view.client.types, {.serverContent = sameContent})
                     .IsNull());
        REQUIRE(peer.session.Connection() != nullptr);
        SessionSender sender(*peer.session.Connection());
        view.client.receiver->SendLevelReports(sender, true);
        if (!sameContent) {
            REQUIRE(table.RunUntil([&]() noexcept { return peer.closed == 1; }));
            CHECK(peer.reason == NetCloseReason::ContentMismatch);
            continue;
        }

        const ObjectHandle plain = world.FindActorByEntityId(saved.entities[LevelPlain]);
        REQUIRE(table.RunUntil([&]() noexcept {
            return levels.LinkOf(LinkAt(table, 0), world.GetLevelNetKey(placed)) ==
                   NetLevelLink::Open;
        }));
        CHECK(view.client.Find(table.Host().ServerReplication()->Find(plain)) ==
              view.client.world->FindActorByEntityId(saved.entities[LevelPlain]));
    }

    REQUIRE(table.RunUntil([&]() noexcept { return table.Host().PlayerCount() == 1; }));
    CHECK(table.peers[0].closed == 0);
}

// 읽을 수 없는 보고를 보낸 연결은 닫는다.
TEST(NetWorldSession_ServersRefuseBrokenLevelReports) {
    Table table(NetMode::DedicatedServer);
    REQUIRE(table.Start());
    PeerClient& peer = table.Join(0);
    REQUIRE(table.RunUntil([&]() noexcept { return peer.started == 1; }));
    const uint8 broken[] = {NetLevelReportMessageKind, 1};
    REQUIRE(peer.session.Connection()->TrySendMessage(broken));
    REQUIRE(table.RunUntil([&]() noexcept { return peer.closed == 1; }));
    CHECK(peer.reason == NetCloseReason::ProtocolViolation);
}

} // namespace rocks::net::test::net_world_level_session_tests_file

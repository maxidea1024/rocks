#include "NetWorldLevelTestSupport.h"
#include "NetWorldSessionTestSupport.h"

#include <Base/InitializerList.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/WorldSettings.generated.h>

// 레벨에 놓인 Actor가 저절로 회복해야 하는 경우다: 지울 수 없는 Actor의 파괴, 메모리가 오래 없는
// 등록, 통지 안의 언로드, 월드 전환(Docs/Design/GameNetworking 6.52–6.54절).
namespace rocks::net::test::net_world_level_recovery_tests_file {

namespace {

// 이쪽에서 정한 Actor가 끝날 때 레벨을 내린다.
struct UnloadOnEnd {
    UnloadOnEnd(World& where, ObjectHandle whose, ObjectHandle which) noexcept
        : world(where), actor(whose), level(which) {
        REQUIRE(world.AddActorObserver(&OnActor, this));
    }

    ~UnloadOnEnd() {
        CHECK(world.RemoveActorObserver(&OnActor, this));
    }

    static void OnActor(void* context, World& world, const ActorNotice& notice) noexcept {
        auto& self = *static_cast<UnloadOnEnd*>(context);
        if (notice.kind == ActorNoticeKind::Ending && notice.actor == self.actor &&
            self.calls++ == 0) {
            CHECK(world.DestroyLevel(self.level));
        }
    }

    World& world;
    ObjectHandle actor;
    ObjectHandle level;
    uint32 calls = 0;
};

} // namespace

// WorldSettings는 레벨과 함께만 없어진다. 클라이언트에서 지우라고 할 수 없고, 그래도 파괴가 오면
// 알리고 놓는다.
TEST(NetWorldLevel_ActorsTheLevelNeedsAreNotRemoved) {
    LevelLink link(
        [](World& author, SavedLevel& saved, ObjectHandle level) noexcept {
            const ObjectHandle settings = author.LevelWorldSettings(level);
            REQUIRE(!settings.IsNull());
            CHECK(author.With<Actor>(
                settings, [](Actor& value) noexcept { return value.SetReplicated(true); }));
            saved.extra = author.GetEntityId(settings);
        },
        nullptr, nullptr, {}, WorldKind::Editor);
    link.OpenBoth();
    link.Settle();
    const ObjectHandle there = link.Server().FindActorByEntityId(link.saved.extra);
    const ObjectHandle here = link.Client().FindActorByEntityId(link.saved.extra);
    REQUIRE((!there.IsNull() && !here.IsNull() && link.Remote(there) == here));
    {
        GameLogCounter logs(link.server.allocator);
        CHECK(link.server.Stop(there, false).Error() == ErrorCode::InvalidArgument);
        link.Settle();
        CHECK((link.Remote(there) == here && IsQuiet(logs)));
    }

    GameLogCounter logs(link.server.allocator);
    link.server.Server().Unregister(link.server.Find(there));
    link.Settle();
    CHECK((link.client.IsLive(here) && !link.Client().IsActorHeldByServer(here)));
    CHECK((logs.errors == 1 && link.Follows(LevelPlain)));
}

// 구성을 다 맞추기 전에는 레벨을 보내지 않는다. 모자란 채 보내면 클라이언트가 component를 제
// 것으로 안다.
TEST(NetWorldLevel_LevelsWaitForEveryPart) {
    usize parts = 0;
    {
        LevelLink link;
        REQUIRE(!link.OpenServer().IsNull());
        parts = link.server.Server().Parts(link.server.Find(link.There(LevelFlagged))).Size();
    }

    bool failed = true;
    uint32 held = 0;
    uint64 attempt = 0;
    while (failed && ++attempt < 400) {
        LevelLink link;
        link.server.failing.FailFromAttempt(attempt);
        (void)link.OpenServer();
        for (uint32 frame = 0; frame < 3; ++frame) {
            link.server.Frame();
            link.server.Send();
            const NetServerReplication& server = link.server.Server();
            const NetObjectId flagged = server.Find(link.There(LevelFlagged));
            if (server.Levels().PublishedCount() == 1) {
                CHECK(server.Parts(flagged).Size() == parts);
            } else if (!flagged.IsNull() && server.Parts(flagged).Size() < parts) {
                ++held;
            }
        }

        failed = link.server.failing.Attempts() >= attempt;
        link.server.failing.DisableFailure();
        REQUIRE(!link.OpenClient().IsNull());
        link.Settle(5);
        CHECK(link.Follows(LevelPlain) && link.Follows(LevelFlagged) && link.Follows(LevelScored));
    }

    CHECK((attempt > 1 && attempt < 400 && held != 0));
}

// 접속자를 시작시키기 전에 기다리는 레벨은 이쪽이 등록하는 중인 것뿐이다. 없는 것과 거절한 것은
// 언제 될지 모르므로 기다리지 않는다.
TEST(NetWorldLevel_OnlyLevelsBeingRegisteredAreAwaited) {
    bool failed = true;
    uint32 held = 0;
    uint64 attempt = 0;
    while (failed && ++attempt < 400) {
        LevelLink link;
        const NetWorldReplication& server = *link.server.replication;
        REQUIRE(!link.OpenClient().IsNull());
        link.Settle(3);
        CHECK(!server.IsRegisteringLevelOf(link.connection)); // 이쪽에 없는 레벨이다
        const Guid key = link.Client().GetLevelNetKey(link.clientLevel);
        CHECK(link.server.Server().Levels().LinkOf(link.connection, key) == NetLevelLink::Waiting);

        link.server.failing.FailFromAttempt(attempt);
        (void)link.OpenServer();
        link.server.Frame();
        link.server.Send();
        failed = link.server.failing.Attempts() >= attempt;
        const bool published = link.server.Server().Levels().PublishedCount() == 1;
        StringBuilder<> name(NetAllocator());
        const bool awaited = server.IsRegisteringLevelOf(link.connection, &name);
        link.server.failing.DisableFailure();
        if (link.Server().HasLevel(link.serverLevel)) {
            CHECK(awaited != published);
            CHECK((awaited || name.View().IsEmpty()));
            held += awaited;
        }

        // 처음 상태를 담지 못한 채 찍어도 끝난다.
        link.server.Server().BeginInitialSync(link.connection);
        // 다른 연결은 그 레벨을 올리지 않았다. 레벨을 다시 훑어야 하는 동안만 모두가 기다린다.
        link.Settle(5);
        CHECK(link.server.Server().InitialSyncOf(link.connection).remaining == 0);
        CHECK(!server.IsRegisteringLevelOf(link.connection));
        CHECK(!server.IsRegisteringLevelOf(link.connection + 1));
        if (link.Server().HasLevel(link.serverLevel)) {
            CHECK(link.Follows(LevelPlain) && link.Follows(LevelScored));
        }
    }

    CHECK((attempt > 1 && attempt < 400 && held != 0));
}

// 묶기 전에 끈 component와, 꺼진 채 놓였던 Actor의 component를 나중에 켠다.
TEST(NetWorldLevel_PartsTurnedOnAgain) {
    LevelLink link;
    GameLogCounter logs(link.server.allocator);
    link.serverLevel = link.saved.Adopt(link.Server(), link.server.types);
    const ObjectHandle arm = ArmOf(link.Server(), link.There(LevelFlagged));
    FlagComponent(link.Server(), arm, false);
    REQUIRE(link.Server().NotifyLevelAdoptionFinished(link.serverLevel));
    REQUIRE(!link.OpenClient().IsNull());
    link.Settle();
    const ObjectHandle here = ArmOf(link.Client(), link.Here(LevelFlagged));
    REQUIRE(!link.Client().IsComponentReceived(here));
    FlagComponent(link.Server(), arm);
    MoveComponent(link.Server(), arm, Vec3d(9.0, 8.0, 7.0));
    const ObjectHandle dormant = link.There(LevelDormant);
    FlagComponent(link.Server(), ArmOf(link.Server(), dormant));
    MoveComponent(link.Server(), ArmOf(link.Server(), dormant), Vec3d(4.0, 5.0, 6.0));
    REQUIRE(link.server.SetReplicated(dormant, true));
    link.Settle(4);
    CHECK((link.RemoteOf(arm) == here && link.Client().IsComponentReceived(here)));
    CHECK(link.MatchesPart(arm) && link.MatchesPart(ArmOf(link.Server(), dormant)));
    CHECK(link.IsJoined(LevelDormant) && IsQuiet(logs));
}

// 명단을 받으며 끝난 구성원을 없애는 통지에서 게임 코드가 그 레벨을 내린다.
TEST(NetWorldLevel_UnloadedWhileTheRosterIsRead) {
    LevelLink link;
    GameLogCounter logs(link.server.allocator);
    REQUIRE(!link.OpenServer().IsNull());
    REQUIRE(link.Server().DestroyActor(link.There(LevelFlagged)));
    link.server.Frame();
    REQUIRE(!link.OpenClient().IsNull());
    {
        const UnloadOnEnd unload(link.Client(), link.Here(LevelFlagged), link.clientLevel);
        link.Settle(4);
        CHECK((unload.calls == 1 && !link.Client().HasLevel(link.clientLevel)));
    }

    CHECK(link.LinkOf(link.serverLevel) == NetLevelLink::None);
    CHECK(link.client.receiver->Replication().ObjectCount() == 0);
    REQUIRE(!link.OpenClient().IsNull());
    link.Settle(4);
    CHECK((link.Here(LevelFlagged).IsNull() && link.Follows(LevelPlain) &&
           link.Follows(LevelScored) && IsQuiet(logs)));
}

// 레벨을 올린 채 다른 World로 옮겼다가 다시 들어온다.
TEST(NetWorldSession_LevelsSurviveTravel) {
    net_game::Joined game;
    ServerWorld& server = game.world.server;
    GameLogCounter logs(server.allocator);
    SavedLevel saved(server.allocator, server.types, nullptr, nullptr);
    REQUIRE(!saved.Open(*server.world, server.types).IsNull());
    const ObjectHandle there = server.world->FindActorByEntityId(saved.entities[LevelScored]);
    game.Join();
    for (int32 round = 1; round < 3; ++round) {
        World& client = *game.table.Current();
        REQUIRE(!saved.Open(client, game.table.engine->Types()).IsNull());
        const ObjectHandle here = client.FindActorByEntityId(saved.entities[LevelScored]);
        REQUIRE(game.RunUntil([&]() noexcept { return game.Remote(there) == here; }));
        SetScore(*server.world, there, round);
        REQUIRE(game.Settle());
        game.Step();
        CHECK(ScoreOf(client, here) == round);
        // 값이 가는 도중에 떠난다.
        SetScore(*server.world, there, 50 + round);
        game.Step();
        CHECK(game.table.Open("Harbor"));
        REQUIRE(game.RunUntilOffline());
        REQUIRE(game.RunUntil([&]() noexcept { return game.world.link == 0; }));
        CHECK(server.Server().AwaitingReuse() == 0);
        REQUIRE(game.table.Host().TryConnect(game.table.connect));
        REQUIRE(game.RunUntil([&]() noexcept {
            return game.table.Host().State() == NetHostState::Playing && game.world.link != 0;
        }));
    }

    CHECK((logs.errors == 0 && logs.replicationErrors == 0));
}

} // namespace rocks::net::test::net_world_level_recovery_tests_file

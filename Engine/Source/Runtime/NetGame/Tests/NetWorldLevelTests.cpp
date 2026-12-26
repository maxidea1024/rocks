#include "NetWorldLevelTestSupport.h"

#include "../Private/NetPlacedParts.h"

#include <Base/InitializerList.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/Tests/WorldPlacedNetActorTestSupport.h>
#include <WorldTestFixtures/PlacedActorFixture.generated.h>
#include <WorldTestFixtures/ReplicatedActorFixture.generated.h>

// 레벨에 놓인 Actor를 두 World에서 잇는 시험이다(Docs/Design/GameNetworking 6.50–6.56절).
namespace rocks::net::test::net_world_level_tests_file {

using world_fixture::PlacedActor;
using world_fixture::ReplicatedActor;
using world_placed_net_actor_test::RosterRemap;
using world_placed_net_actor_test::RosterSave;

namespace {

// 레벨의 Actor가 깨어나거나 값을 받을 때 정한 일을 한다. PlacedActor에만 온다.
struct PlacedHook {
    using Act = void (*)(PlacedHook& self, World& world, PlacedActor& actor) noexcept;

    PlacedHook(PlacedActor::Moment when, const Guid& whose, Act what) noexcept
        : moment(when), entity(whose), act(what) {
        PlacedActor::SetHook(&OnMoment, this);
    }

    ~PlacedHook() {
        PlacedActor::SetHook(nullptr, nullptr);
    }

    static Result<void> OnMoment(PlacedActor& actor, PlacedActor::Moment moment,
                                 void* user) noexcept {
        auto& self = *static_cast<PlacedHook*>(user);
        World& world = actor.GetWorld();
        if (moment == self.moment && world.HasAuthority() == self.onServer &&
            world.GetEntityId(actor.Handle()) == self.entity) {
            ++self.calls;
            self.act(self, world, actor);
        }

        return Result<void>::Success();
    }

    PlacedActor::Moment moment;
    Guid entity;
    Act act;
    bool onServer = true;
    uint32 calls = 0;
    // act가 쓴다.
    ObjectHandle target;
};

// 서버가 부탁한 레벨을 적는다. 다시 올리는 것은 시험이 한다.
struct Reloader {
    explicit Reloader(World& where) noexcept : world(where) {
        REQUIRE(world.AddLevelReloader(&OnReload, this));
    }

    ~Reloader() {
        CHECK(world.RemoveLevelReloader(&OnReload, this));
    }

    static bool OnReload(void* owner, World&, ObjectHandle level) noexcept {
        static_cast<Reloader*>(owner)->asked = level;
        return true;
    }

    World& world;
    ObjectHandle asked;
};

// actor를 다시 만든다. 실패하면 null이다.
ObjectHandle Regenerate(World& world, Allocator& allocator, ObjectHandle old) noexcept {
    ActorRegenerationRecord record(allocator);
    const ObjectHandle parts[] = {BaseOf(world, old), ArmOf(world, old), MountOf(world, old)};
    if (!world.CaptureActorRegeneration(old, record) ||
        !world.EndActorsForRegeneration(Span<const ObjectHandle>(&old, 1))) {
        return {};
    }

    auto fresh = world.SpawnActorForRegeneration(record.type, record);
    if (!fresh) {
        return {};
    }

    RosterRemap remap;
    remap.Add(old, fresh.Value());
    remap.Add(parts[0], BaseOf(world, fresh.Value()));
    remap.Add(parts[1], ArmOf(world, fresh.Value()));
    remap.Add(parts[2], MountOf(world, fresh.Value()));
    return world.RestoreActorRegeneration(fresh.Value(), record, &RosterRemap::Map, &remap) &&
                   world.RemapRegeneratedHandles(&RosterRemap::Map, &remap) &&
                   world.FinishSpawning(fresh.Value())
               ? fresh.Value()
               : ObjectHandle{};
}

bool IsQuiet(const GameLogCounter& logs) noexcept {
    const bool quiet = logs.warnings == 0 && logs.errors == 0 && logs.replicationErrors == 0 &&
                       logs.replicationWarnings == 0;
    if (!quiet) {
        printf("  %u warnings and %u errors, %u and %u below\n", logs.warnings, logs.errors,
               logs.replicationWarnings, logs.replicationErrors);
    }

    return quiet;
}

} // namespace

// 두 쪽이 따로 올린 레벨의 Actor를 번호로 잇는다. 클라이언트에 새로 만들지 않는다. 그 뒤로는 실행
// 중에 생긴 것과 같이 값, 위치, component를 따라간다.
TEST(NetWorldLevel_PlacedActorsAreJoinedInsteadOfSpawned) {
    LevelLink link;
    GameLogCounter logs(link.server.allocator);
    link.OpenBoth();
    const usize actors = link.ActorCount(link.Client());
    CHECK(HashNetRoster(link.Server(), link.serverLevel) ==
          HashNetRoster(link.Client(), link.clientLevel));
    // 번호를 받기 전에도 서버의 것이다.
    CHECK(link.Client().IsActorHeldByServer(link.Here(LevelPlain)));
    CHECK(!link.client.receiver->IsReleased(link.Here(LevelPlain)));

    link.Settle();
    CHECK(link.StateOf(1) == NetClientLevelState::Bound);
    CHECK(link.LinkOf(link.serverLevel) == NetLevelLink::Open);
    CHECK(link.server.Server().Levels().IsReady(link.connection));
    for (const uint32 member : {LevelPlain, LevelFlagged, LevelScored}) {
        CHECK(link.Follows(member));
    }

    for (const uint32 member : {LevelDormant, LevelIdle}) {
        CHECK(!link.server.Has(link.There(member)));
        CHECK(!link.Client().IsActorReceived(link.Here(member)));
    }

    CHECK(link.server.Server().ObjectCount() == 3 && link.ActorCount(link.Client()) == actors);
    CHECK(IsQuiet(logs));
}

// 위치를 복제하지 않도록 저장된 Actor는 두 쪽에서 저장된 자리에 있고, 받은 뒤에도 이쪽이 옮긴다.
TEST(NetWorldLevel_ActorsThatKeepTheirPlaceAreNotMoved) {
    LevelLink link;
    link.OpenBoth();
    const ObjectHandle here = link.Here(LevelFlagged);
    MoveActor(link.Client(), here, Vec3d(5.0, 6.0, 7.0));
    link.Settle();
    MoveActor(link.Server(), link.There(LevelFlagged), Vec3d(9000.0, 0.0, 0.0));
    link.Settle();
    REQUIRE(link.IsJoined(LevelFlagged));
    CHECK(PlacementOf(link.server, link.There(LevelFlagged)).mode == NetPlacementMode::None);
    CHECK(!link.Client().IsActorMovedByServer(here));
    CHECK(IsNear(LocationOf(link.Client(), here), Vec3d(5.0, 6.0, 7.0), LocalTolerance));
}

// 등록하기 전에 끝난 구성원: 없앤 것은 클라이언트에서도 없어지고, 끈 것은 지금 값으로 이쪽의 것이
// 된다. 나머지는 이어진다.
TEST(NetWorldLevel_EndsBeforeTheRosterIsSent) {
    LevelLink link;
    GameLogCounter logs(link.server.allocator);
    link.serverLevel = link.saved.Adopt(link.Server(), link.server.types);
    REQUIRE(link.Server().DestroyActor(link.There(LevelPlain)));
    REQUIRE(link.server.SetReplicated(link.There(LevelScored), false));
    REQUIRE(link.Server().NotifyLevelAdoptionFinished(link.serverLevel));
    REQUIRE(!link.OpenClient().IsNull());
    const ObjectHandle scored = link.Here(LevelScored);
    link.Settle();
    CHECK(link.Here(LevelPlain).IsNull());
    CHECK(link.client.IsLive(scored) && link.client.receiver->IsReleased(scored));
    CHECK(link.Follows(LevelFlagged));
    CHECK(link.server.Server().ObjectCount() == 1 && IsQuiet(logs));
}

// 레벨을 보낸 뒤에 끝난 구성원은 레코드로 끝난다. 뒤에 온 연결에는 명단의 끝난 표시로 간다.
TEST(NetWorldLevel_EndsAfterTheRosterWasSent) {
    LevelLink link;
    GameLogCounter logs(link.server.allocator);
    link.OpenBoth();
    link.Settle();
    REQUIRE((link.IsJoined(LevelPlain) && link.IsJoined(LevelScored)));
    const ObjectHandle scored = link.Here(LevelScored);
    SetScore(link.Server(), link.There(LevelScored), 7);
    REQUIRE(link.server.SetReplicated(link.There(LevelScored), false));
    REQUIRE(link.Server().DestroyActor(link.There(LevelPlain)));
    link.Settle();
    CHECK(link.Here(LevelPlain).IsNull());
    CHECK((link.client.receiver->IsReleased(scored) && ScoreOf(link.Client(), scored) == 7));

    OtherClient late(link.server);
    late.takesMessages = true;
    REQUIRE(!link.saved.Open(*late.client.world, late.client.types).IsNull());
    const auto here = [&](uint32 member) noexcept {
        return late.client.world->FindActorByEntityId(link.saved.entities[member]);
    };
    const ObjectHandle lateScored = here(LevelScored);
    for (uint32 step = 0; step < 3; ++step) {
        link.server.Frame();
        late.client.Frame();
        link.server.Send();
        late.Receive();
    }

    CHECK(here(LevelPlain).IsNull());
    // 끊은 뒤에 온 연결의 것은 저장된 값으로 남는다.
    CHECK((late.client.receiver->IsReleased(lateScored) &&
           ScoreOf(*late.client.world, lateScored) == 0));
    CHECK(late.Remote(link.There(LevelFlagged)) == here(LevelFlagged));
    CHECK(IsQuiet(logs));
}

// OnAwake가 켠 Actor는 명단에 없다. 추가 block으로 이어지고, 시작하기 전에 없앴으면 끝만 간다.
TEST(NetWorldLevel_ActorsTurnedOnByOnAwakeJoinLate) {
    for (const bool destroyed : {false, true}) {
        LevelLink link;
        GameLogCounter logs(link.server.allocator);
        const auto turnOn = [](PlacedHook&, World&, PlacedActor& actor) noexcept {
            CHECK(actor.SetReplicated(true));
        };
        const auto turnOnAndDestroy = [](PlacedHook&, World& world, PlacedActor& actor) noexcept {
            CHECK((actor.SetReplicated(true) && world.DestroyActor(actor.Handle())));
        };
        PlacedHook hook(PlacedActor::Moment::Awake, link.saved.entities[LevelDormant],
                        destroyed ? PlacedHook::Act(turnOnAndDestroy) : PlacedHook::Act(turnOn));
        link.OpenBoth();
        CHECK(hook.calls == 1);
        CHECK(!link.Here(LevelDormant).IsNull());
        link.Settle();
        CHECK(destroyed ? link.Here(LevelDormant).IsNull() : link.Follows(LevelDormant));
        CHECK(link.Follows(LevelPlain) && IsQuiet(logs));
    }
}

// 실행 중에 켜고 끄기를 되풀이한다. 끄면 이쪽의 것이 되고, 켜면 같은 Actor가 다시 이어진다. 구성을
// 적어 둔 것(복제 필드가 있는 component)과 아닌 것 모두 본다.
TEST(NetWorldLevel_TurnedOnAndOffAgain) {
    LevelLink link;
    GameLogCounter logs(link.server.allocator);
    link.OpenBoth();
    link.Settle();
    for (const uint32 member : {LevelDormant, LevelIdle, LevelScored, LevelPlain}) {
        const ObjectHandle there = link.There(member);
        const ObjectHandle here = link.Here(member);
        for (uint32 round = 0; round < 3; ++round) {
            REQUIRE(link.server.SetReplicated(there, true));
            link.Settle();
            CHECK(link.Follows(member) && link.Here(member) == here);
            REQUIRE(link.server.SetReplicated(there, false));
            link.Settle();
            CHECK(link.client.receiver->IsReleased(here) && !link.server.Has(there));
        }

        REQUIRE(link.server.SetReplicated(there, true));
        link.Settle();
        CHECK(link.IsJoined(member));
        REQUIRE(link.Server().DestroyActor(there));
        link.Settle();
        CHECK(link.Here(member).IsNull());
    }

    CHECK(IsQuiet(logs));
}

// 클라이언트의 OnAwake가 복제하는 component를 더하면 레벨에 놓인 Actor여도 경고한다. 저장된 것은
// 경고하지 않는다(다른 시험이 본다).
TEST(NetWorldLevel_ReplicatedComponentsAddedHereAreNoticed) {
    for (const uint32 member : {LevelPlain, LevelDormant}) {
        LevelLink link;
        GameLogCounter logs(link.server.allocator);
        PlacedHook hook(PlacedActor::Moment::Awake, link.saved.entities[member],
                        [](PlacedHook&, World& world, PlacedActor& actor) noexcept {
                            CHECK(world.AddComponent<world_fixture::PlacedMount>(actor.Handle()));
                        });
        hook.onServer = false;
        link.OpenBoth();
        link.Settle();
        CHECK(hook.calls == 1 && logs.warnings == 1 && logs.errors == 0);
        CHECK(link.IsJoined(LevelPlain));
    }
}

// 클라이언트에서만 없앤 것은 뒤에 올린 클라이언트에서도 없어진다.
TEST(NetWorldLevel_StoppedForClientsIsDestroyedThere) {
    for (const bool joinedFirst : {true, false}) {
        LevelLink link;
        GameLogCounter logs(link.server.allocator);
        REQUIRE(!link.OpenServer().IsNull());
        if (joinedFirst) {
            REQUIRE(!link.OpenClient().IsNull());
        }

        link.Settle();
        const ObjectHandle there = link.There(LevelPlain);
        REQUIRE(link.server.Stop(there, false));
        if (!joinedFirst) {
            REQUIRE(!link.OpenClient().IsNull());
        }

        link.Settle();
        CHECK(link.Here(LevelPlain).IsNull() && link.Server().HasActor(there));
        CHECK(link.Follows(LevelScored) && IsQuiet(logs));
    }
}

// 등록하기 전에 서버가 구성을 바꿨다. 뺀 복제 component는 클라이언트에서도 없어지고, 표지를 끈
// component는 이쪽의 것이 된다. 더한 것은 만들어진다.
TEST(NetWorldLevel_ComponentsChangedBeforeTheyJoin) {
    LevelLink link;
    GameLogCounter logs(link.server.allocator);
    link.serverLevel = link.saved.Adopt(link.Server(), link.server.types);
    const ObjectHandle plain = link.There(LevelPlain);
    const ObjectHandle flagged = link.There(LevelFlagged);
    REQUIRE(link.Server().DestroyComponent(MountOf(link.Server(), plain)));
    const ObjectHandle added =
        AddMount(link.Server(), plain, BaseOf(link.Server(), plain), Vec3d(0.0, 0.0, 30.0));
    FlagComponent(link.Server(), ArmOf(link.Server(), flagged), false);
    REQUIRE(link.Server().NotifyLevelAdoptionFinished(link.serverLevel));
    REQUIRE(!link.OpenClient().IsNull());
    const ObjectHandle mount = MountOf(link.Client(), link.Here(LevelPlain));
    const ObjectHandle arm = ArmOf(link.Client(), link.Here(LevelFlagged));
    CHECK((link.client.IsLiveComponent(mount) && link.Client().IsComponentReceived(arm)));
    link.Settle();
    CHECK((link.IsJoined(LevelPlain) && link.IsJoined(LevelFlagged)));
    CHECK(!link.client.IsLiveComponent(mount) && link.MatchesPart(added));
    CHECK(link.client.IsLiveComponent(arm) && !link.Client().IsComponentReceived(arm));
    auto moved = link.Client().With<SceneComponent>(
        arm, [](SceneComponent& value) noexcept { return value.IsMovedByServer(); });
    CHECK(moved && !moved.Value());
    CHECK(IsQuiet(logs));
}

// 번호를 받기 전에 이쪽 게임이 없앤 구성원은 한 번 경고하고 버린다. 나머지는 이어진다.
TEST(NetWorldLevel_ActorsDestroyedHereAreDropped) {
    LevelLink link;
    GameLogCounter logs(link.server.allocator);
    link.OpenBoth();
    REQUIRE(link.Client().DestroyActor(link.Here(LevelPlain)));
    link.client.Frame();
    link.Settle();
    CHECK(link.Follows(LevelFlagged) && link.Follows(LevelScored));
    CHECK(logs.replicationWarnings == 1 && logs.warnings == 0);
    CHECK(logs.errors == 0 && logs.replicationErrors == 0);
    // 서버의 것은 계속 바뀐다. 이쪽은 읽어서 버린다.
    MoveActor(link.Server(), link.There(LevelPlain), Vec3d(3.0, 3.0, 3.0));
    REQUIRE(link.Server().DestroyActor(link.There(LevelPlain)));
    link.Settle();
    CHECK(link.Here(LevelPlain).IsNull() && link.error == ErrorCode::None);
}

// 클라이언트가 레벨을 내렸다 다시 올린다. 내린 동안 바뀐 값이 다시 올린 Actor에 온다.
TEST(NetWorldLevel_ClientUnloadsAndLoadsAgain) {
    LevelLink link;
    GameLogCounter logs(link.server.allocator);
    link.OpenBoth();
    link.Settle();
    for (uint32 round = 0; round < 3; ++round) {
        REQUIRE(link.IsJoined(LevelScored));
        const NetObjectId id = link.server.Find(link.There(LevelScored));
        REQUIRE(link.Client().DestroyLevel(link.clientLevel));
        CHECK(link.client.Find(id).IsNull() &&
              link.StateOf(round + 1) == NetClientLevelState::Leaving);
        SetScore(link.Server(), link.There(LevelScored), static_cast<int32>(40 + round));
        if (round != 1) {
            link.Settle(); // 가운데 번에는 알리기 전에 다시 올린다
            CHECK(link.StateOf(round + 1) == NetClientLevelState::None);
        }

        REQUIRE(!link.OpenClient().IsNull());
        link.Settle();
        CHECK(link.StateOf(round + 2) == NetClientLevelState::Bound);
        CHECK(ScoreOf(link.Client(), link.Here(LevelScored)) == static_cast<int32>(40 + round));
        CHECK(link.Follows(LevelPlain) && link.Follows(LevelFlagged));
    }

    CHECK(IsQuiet(logs));
}

// 서버가 먼저 내린 레벨의 Actor는 지금 값으로 멈춘 채 서버의 것으로 남는다. 서버가 다시 올리면
// 올린 곳에 다시 올리라고 부탁하고, 다시 올리면 이어진다.
TEST(NetWorldLevel_ServerUnloadsAndLoadsAgain) {
    LevelLink link;
    GameLogCounter logs(link.server.allocator);
    Reloader reloader(link.Client());
    link.OpenBoth();
    link.Settle();
    const ObjectHandle here = link.Here(LevelPlain);
    REQUIRE(link.IsJoined(LevelPlain));
    REQUIRE(link.Server().DestroyLevel(link.serverLevel));
    link.Settle();
    CHECK(link.StateOf(1) == NetClientLevelState::Closed);
    CHECK(link.server.Server().ObjectCount() == 0);
    CHECK((link.Here(LevelPlain) == here && link.Client().IsActorHeldByServer(here)));
    CHECK(link.Client().IsActorMovedByServer(here) && !link.client.receiver->IsReleased(here));
    CHECK(reloader.asked.IsNull());

    REQUIRE(!link.OpenServer().IsNull());
    link.Settle();
    REQUIRE(reloader.asked == link.clientLevel);
    CHECK(link.StateOf(1) == NetClientLevelState::Closed); // 같은 번호는 다시 열지 않는다
    REQUIRE(link.Client().DestroyLevel(link.clientLevel));
    REQUIRE(!link.OpenClient().IsNull());
    link.Settle();
    CHECK(link.Follows(LevelPlain) && link.Follows(LevelScored) && IsQuiet(logs));
}

// 다시 올릴 곳이 없으면 오류를 한 번 남긴다.
TEST(NetWorldLevel_NothingCanReload) {
    LevelLink link;
    GameLogCounter logs(link.server.allocator);
    link.OpenBoth();
    link.Settle();
    REQUIRE(link.Server().DestroyLevel(link.serverLevel));
    link.Settle();
    REQUIRE(!link.OpenServer().IsNull());
    link.Settle();
    CHECK(logs.errors == 1 && link.StateOf(1) == NetClientLevelState::Closed);
}

// 받은 값을 알리는 도중에 게임이 그 레벨을 내린다. 하던 적용을 마친 뒤에 번호를 버리고, 없어진
// Actor를 이쪽이 없앤 것으로 알리지 않는다.
TEST(NetWorldLevel_UnloadedWhileItIsApplied) {
    LevelLink link;
    GameLogCounter logs(link.server.allocator);
    link.OpenBoth();
    link.Settle();
    PlacedHook hook(PlacedActor::Moment::Score, link.saved.entities[LevelPlain],
                    [](PlacedHook& self, World& world, PlacedActor&) noexcept {
                        CHECK(world.DestroyLevel(self.target));
                    });
    hook.onServer = false;
    hook.target = link.clientLevel;
    const ObjectHandle there = link.There(LevelPlain);
    REQUIRE(link.Server().With<PlacedActor>(there,
                                            [](PlacedActor& value) noexcept { value.score = 5; }));
    MarkField(link.Server(), there, "score");
    MoveActor(link.Server(), there, Vec3d(1.0, 2.0, 3.0));
    SetScore(link.Server(), link.There(LevelScored), 9);
    link.Settle();
    CHECK(hook.calls == 1 && !link.Client().HasLevel(link.clientLevel));
    CHECK(link.LinkOf(link.serverLevel) == NetLevelLink::None);
    REQUIRE(!link.OpenClient().IsNull());
    hook.target = {};
    hook.act = [](PlacedHook&, World&, PlacedActor&) noexcept {};
    link.Settle();
    CHECK(link.Follows(LevelPlain) && ScoreOf(link.Client(), link.Here(LevelScored)) == 9);
    CHECK(IsQuiet(logs));
}

// 같은 맵을 인스턴스 둘과 셀 하나로 올린다. 저마다 다른 레벨로 이어진다.
TEST(NetWorldLevel_InstancesAndCellsAreTheirOwnLevels) {
    LevelLink link;
    GameLogCounter logs(link.server.allocator);
    const LevelOpening openings[] = {
        {.instance = Guid{0x494e5354ull, 1}, .offset = Vec3d(0.0, 5000.0, 0.0)},
        {.instance = Guid{0x494e5354ull, 2}, .offset = Vec3d(0.0, -5000.0, 0.0)},
        {.cell = 3}};
    ObjectHandle there[3];
    ObjectHandle here[3];
    for (usize index = 0; index < 3; ++index) {
        there[index] = link.OpenServer(openings[index]);
        // 서버와 다른 차례로 올린다.
        here[2 - index] = link.OpenClient(openings[2 - index]);
    }

    link.Settle();
    CHECK(link.server.Server().Levels().PublishedCount() == 3);
    CHECK(link.server.Server().ObjectCount() == 9);
    for (usize index = 0; index < 3; ++index) {
        CHECK(link.LinkOf(there[index]) == NetLevelLink::Open);
        const Span<const PlacedNetActor> left = link.Server().PlacedNetActors(there[index]);
        const Span<const PlacedNetActor> right = link.Client().PlacedNetActors(here[index]);
        REQUIRE((left.Size() == 3 && right.Size() == 3));
        for (usize member = 0; member < 3; ++member) {
            CHECK(link.Remote(left[member].actor) == right[member].actor);
        }
    }

    // 하나만 내려도 나머지는 그대로다.
    REQUIRE(link.Client().DestroyLevel(here[1]));
    link.Settle();
    CHECK(link.LinkOf(there[1]) == NetLevelLink::None);
    CHECK(link.LinkOf(there[0]) == NetLevelLink::Open &&
          link.LinkOf(there[2]) == NetLevelLink::Open);
    CHECK(IsQuiet(logs));
}

// 두 쪽의 레벨 내용이 다르면 그 연결을 닫아야 한다고 알린다. 아무것도 잇지 않는다.
TEST(NetWorldLevel_DifferentContentIsNoticed) {
    LevelLink link(nullptr, [](World& author, SavedLevel& saved, ObjectHandle) noexcept {
        // 복제하지 않는 component 하나가 더 있다.
        const ObjectHandle actor = author.FindActorByEntityId(saved.entities[LevelPlain]);
        CHECK(author.AddComponent<SceneComponent>(actor));
    });
    link.OpenBoth();
    CHECK(HashNetRoster(link.Server(), link.serverLevel) !=
          HashNetRoster(link.Client(), link.clientLevel));
    link.Settle();
    const NetLevelMismatch* mismatch = link.server.Server().Levels().MismatchOf(link.connection);
    REQUIRE(mismatch != nullptr);
    CHECK(mismatch->key == link.Server().GetLevelNetKey(link.serverLevel));
    CHECK(mismatch->serverMembers == 3 && mismatch->clientMembers == 3);
    CHECK(link.StateOf(1) == NetClientLevelState::Waiting);
}

// 끈 채 놓인 Actor의 구성이 다르면 명단의 해시로는 모른다. 켤 때 안다.
TEST(NetWorldLevel_DifferentDormantContentIsNoticedWhenItJoins) {
    LevelLink link(nullptr, [](World& author, SavedLevel& saved, ObjectHandle) noexcept {
        const ObjectHandle actor = author.FindActorByEntityId(saved.entities[LevelDormant]);
        CHECK(author.AddComponent<SceneComponent>(actor));
    });
    GameLogCounter logs(link.server.allocator);
    link.OpenBoth();
    link.Settle();
    CHECK(link.server.Server().Levels().MismatchOf(link.connection) == nullptr);
    CHECK(link.IsJoined(LevelPlain) && !link.client.receiver->Replication().HasTypeMismatch());
    REQUIRE(link.server.SetReplicated(link.There(LevelDormant), true));
    link.Settle();
    CHECK(link.client.receiver->Replication().HasTypeMismatch());
    CHECK(logs.errors == 1 && logs.replicationErrors == 1);
    CHECK(!link.Client().IsActorReceived(link.Here(LevelDormant)));
}

// 서버를 열기 전에 올린 레벨은 명단이 없어 복제하지 않고 까닭을 알린다. 클라이언트는 나중에 열어도
// 이미 올린 레벨을 찾는다.
TEST(NetWorldLevel_LevelsLoadedBeforeTheReplicationOpens) {
    {
        ServerWorld server({}, false);
        SavedLevel saved(server.allocator, server.types, nullptr, nullptr);
        REQUIRE(!saved.Open(*server.world, server.types).IsNull());
        GameLogCounter logs(server.allocator);
        REQUIRE(server.Open());
        server.Frame();
        server.Send();
        CHECK(server.Server().ObjectCount() == 0);
        const ObjectHandle plain = server.world->FindActorByEntityId(saved.entities[LevelPlain]);
        REQUIRE(server.SetReplicated(plain, false));
        REQUIRE(server.SetReplicated(plain, true));
        StringBuilder<128> why(server.allocator);
        server.replication->WhyNotReplicated(plain, why);
        CHECK(why.View() == StringView("its level was loaded before the server opened"));
        CHECK(logs.warnings == 1 && logs.errors == 0);
    }

    LevelLink link;
    link.OpenBoth();
    link.client.Open({});
    link.Settle();
    CHECK(link.Follows(LevelPlain) && link.Follows(LevelScored));
}

// 서버가 배치 Actor를 다시 만들면 클라이언트의 것은 남아 새 번호로 이어진다.
TEST(NetWorldLevel_RegeneratedActorsJoinAgain) {
    LevelLink link;
    GameLogCounter logs(link.server.allocator);
    link.OpenBoth();
    link.Settle();
    const ObjectHandle old = link.There(LevelPlain);
    const ObjectHandle here = link.Here(LevelPlain);
    const NetObjectId before = link.server.Find(old);
    REQUIRE(link.IsJoined(LevelPlain));
    const ObjectHandle fresh = Regenerate(link.Server(), link.server.allocator, old);
    REQUIRE(!fresh.IsNull());
    link.Settle();
    CHECK((link.There(LevelPlain) == fresh && link.Here(LevelPlain) == here));
    CHECK(link.server.Find(fresh) != before && link.Follows(LevelPlain));
    CHECK(IsQuiet(logs));
}

// 저장에서 이미 없어진 것은 명단에 있든(끝난 구성원) 없든(끝난 추가 block) 클라이언트에서도
// 없어진다. 복제하지 않던 것의 파괴는 알리지 않는다.
TEST(NetWorldLevel_ActorsRemovedByTheSaveEndOnClients) {
    RosterSave save;
    LevelLink link(nullptr, nullptr, &save);
    GameLogCounter logs(link.server.allocator);
    for (const uint32 member : {LevelPlain, LevelDormant, LevelIdle}) {
        save.entries[save.entryCount].entity = link.saved.entities[member];
        save.entries[save.entryCount].arrival.removed = true;
        // LevelIdle은 복제하지 않던 것이다.
        save.entries[save.entryCount++].arrival.replicated = member != LevelIdle;
    }

    link.OpenBoth();
    link.Settle();
    CHECK((link.Here(LevelPlain).IsNull() && link.Here(LevelDormant).IsNull()));
    CHECK(!link.Here(LevelIdle).IsNull() && link.Follows(LevelScored));
    CHECK(IsQuiet(logs));
}

// 자리 번호를 줄 수 없는 component가 있는 Actor만 복제하지 않는다. 클라이언트에서는 놓은 것이 된다.
TEST(NetWorldLevel_CrowdedActorsAreRefusedAlone) {
    LevelLink link([](World& author, SavedLevel& saved, ObjectHandle) noexcept {
        const ObjectHandle actor = author.FindActorByEntityId(saved.entities[LevelPlain]);
        for (uint32 added = 0; added < NetPlacement::MaxDeclared; ++added) {
            CHECK(author.AddComponent<SceneComponent>(actor));
        }
    });
    GameLogCounter logs(link.server.allocator);
    link.OpenBoth();
    link.Settle();
    CHECK(!link.server.Has(link.There(LevelPlain)));
    CHECK(link.client.receiver->IsReleased(link.Here(LevelPlain)));
    CHECK(link.Follows(LevelFlagged) && link.Follows(LevelScored));
    CHECK(logs.errors == 1 && logs.replicationErrors == 0);
}

// 번호가 모자라면 한 번 알리고, 자리가 나면 등록한다.
TEST(NetWorldLevel_WaitsForObjectNumbers) {
    NetServerReplicationDesc desc;
    desc.maxObjects = 5; // 0번은 쓰지 않는다
    ServerWorld server(desc);
    GameLogCounter logs(server.allocator);
    const ObjectHandle first = server.Spawn(ObjectTypeIdOf<ReplicatedActor>(), true);
    const ObjectHandle second = server.Spawn(ObjectTypeIdOf<ReplicatedActor>(), true);
    server.Frame();
    server.Send();
    REQUIRE((server.Has(first) && server.Has(second)));
    SavedLevel saved(server.allocator, server.types, nullptr, nullptr);
    const ObjectHandle level = saved.Open(*server.world, server.types);
    REQUIRE(!level.IsNull());
    const ObjectHandle plain = server.world->FindActorByEntityId(saved.entities[LevelPlain]);
    server.Send();
    server.Send();
    CHECK(!server.Has(plain) && logs.errors == 1);
    StringBuilder<128> why(server.allocator);
    server.replication->WhyNotReplicated(plain, why);
    CHECK(why.View() == StringView("its level is still being registered"));
    REQUIRE(server.world->DestroyActor(first));
    server.Send();
    CHECK(server.Has(plain) && server.Server().Levels().PublishedCount() == 1);
    CHECK(logs.errors == 1 && logs.warnings == 0);
}

// 메시지가 늦는 동안 레벨을 내리고 올리고, Actor를 없애고 켠다. 다 도착하면 두 쪽이 같다.
TEST(NetWorldLevel_ChangesWhileMessagesAreLate) {
    LevelLink link;
    GameLogCounter logs(link.server.allocator);
    link.OpenBoth();
    link.sendsMessages = false;
    link.Settle();
    CHECK(link.StateOf(1) == NetClientLevelState::Unreported);
    REQUIRE(link.Client().DestroyLevel(link.clientLevel)); // 알린 적이 없다
    CHECK(link.StateOf(1) == NetClientLevelState::None);
    REQUIRE(!link.OpenClient().IsNull());
    link.sendsMessages = true;
    link.Settle();
    REQUIRE(link.IsJoined(LevelPlain));

    link.sendsMessages = false;
    REQUIRE(link.server.SetReplicated(link.There(LevelDormant), true));
    link.Settle();
    CHECK(!link.IsJoined(LevelDormant));
    MoveActor(link.Server(), link.There(LevelDormant), Vec3d(8.0, 8.0, 8.0));
    REQUIRE(link.server.SetReplicated(link.There(LevelPlain), false));
    REQUIRE(link.server.SetReplicated(link.There(LevelPlain), true));
    link.Settle();
    link.sendsMessages = true;
    link.Settle();
    CHECK(link.Follows(LevelDormant) && link.Follows(LevelPlain) && IsQuiet(logs));
}

// 등록, 알리기, 묶기, 놓기의 어느 할당이 실패해도 다시 하면 같은 끝에 닿는다.
TEST(NetWorldLevel_AllocationFailuresAreRetried) {
    enum class Fails : uint8 {
        ServerOpen,
        ClientOpen,
        Exchange,
        ClientObjects,
    };
    for (const Fails fails :
         {Fails::ServerOpen, Fails::ClientOpen, Fails::Exchange, Fails::ClientObjects}) {
        bool failed = true;
        uint64 attempt = 0;
        while (failed && ++attempt < 400) {
            LevelLink link;
            auto& allocator =
                fails == Fails::ClientObjects ? link.client.objects : link.server.failing;
            const auto run = [&](Fails when, auto&& step) noexcept {
                const bool here = when == fails;
                if (here) {
                    allocator.FailOnAttempt(attempt);
                }

                step();
                if (here) {
                    failed = allocator.Attempts() >= attempt;
                    allocator.DisableFailure();
                }
            };
            run(Fails::ServerOpen, [&]() noexcept { (void)link.OpenServer(); });
            REQUIRE(link.server.SetReplicated(link.There(LevelScored), false));
            run(Fails::ClientOpen, [&]() noexcept { (void)link.OpenClient(); });
            run(fails == Fails::ClientObjects ? Fails::ClientObjects : Fails::Exchange,
                [&]() noexcept { (void)link.Exchange(); });
            link.Settle(4);
            CHECK(link.error == ErrorCode::None && link.StateOf(1) == NetClientLevelState::Bound);
            CHECK(link.IsJoined(LevelPlain) && link.IsJoined(LevelFlagged));
            CHECK(link.client.receiver->IsReleased(link.Here(LevelScored)));
            CHECK(link.Follows(LevelPlain));
        }

        CHECK(attempt > 1 && attempt < 400);
    }
}

} // namespace rocks::net::test::net_world_level_tests_file

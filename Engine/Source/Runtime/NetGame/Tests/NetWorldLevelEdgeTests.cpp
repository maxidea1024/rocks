#include "NetWorldLevelTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/RandomStream.h>
#include <Core/Move.h>
#include <Object/InstancedStruct.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/Tests/WorldPlacedNetActorTestSupport.h>
#include <WorldTestFixtures/PlacedActorFixture.generated.h>
#include <WorldTestFixtures/PrefabOverrideFixture.generated.h>
#include <WorldTestFixtures/ReplicatedActorFixture.generated.h>

// 레벨에 놓인 Actor의 드문 경우다: 등록하기 전의 변화, 번호와 메모리의 부족, 통지 안의 언로드,
// 재생성, prefab이 펼친 Actor(Docs/Design/GameNetworking 6.52–6.56절).
namespace rocks::net::test::net_world_level_edge_tests_file {

using world_fixture::FlaggedArmActor;
using world_fixture::PlacedActor;
using world_fixture::PlacedCrate;
using world_fixture::PlacedRoot;
using world_fixture::PrefabOverridePoint;
using world_placed_net_actor_test::RosterExpander;

namespace {

constexpr usize PrefabCount = 2;

void SetVelocity(World& world, ObjectHandle actor, const Vec3d& velocity) noexcept {
    CHECK(world.With<SceneComponent>(RootOf(world, actor), [&](SceneComponent& root) noexcept {
        root.SetComponentVelocity(velocity);
    }));
}

void SetFollows(World& world, ObjectHandle actor, bool follows) noexcept {
    CHECK(world.With<Actor>(
        actor, [&](Actor& value) noexcept { return value.SetReplicateTransform(follows); }));
}

void SetLifeSpan(World& world, ObjectHandle actor) noexcept {
    CHECK(world.With<Actor>(actor, [](Actor& value) noexcept { return value.SetLifeSpan(0.05); }));
}

// 명단에서 그 타입의 첫 Actor다. 인스턴스로 올린 레벨에서 쓴다.
ObjectHandle FirstIn(World& world, ObjectHandle level, TypeId type) noexcept {
    for (const PlacedNetActor& placed : world.PlacedNetActors(level)) {
        if (placed.type == type) {
            return placed.actor;
        }
    }

    return {};
}

// 저장된 Actor에 더해 배치마다 FlaggedArmActor 하나를 펼쳐 올린다. expander는 World보다 오래 산다.
ObjectHandle OpenWithPrefabs(SavedLevel& saved, World& world, TypeRegistry& types,
                             RosterExpander& expander) noexcept {
    LevelPlacementHooks hooks;
    hooks.spawn = &RosterExpander::Spawn;
    hooks.user = &expander;
    CHECK(world.BindLevelPlacementHooks(GeneratedType<PrefabOverridePoint>::Id(), hooks));
    const ObjectHandle level = saved.Adopt(world, types);
    Array<InstancedStruct<>> placements(saved.allocator);
    for (usize index = 0; index < PrefabCount; ++index) {
        InstancedStruct<> element;
        CHECK((element.Emplace<PrefabOverridePoint>(types, saved.allocator) &&
               placements.TryPushBack(Move(element))));
    }

    CHECK(world.SetLevelPlacements(level, Move(placements)));
    CHECK(world.SpawnLevelPlacements(level));
    CHECK(world.NotifyLevelAdoptionFinished(level));
    return level;
}

} // namespace

// 범위 밖에서 이은 구성원에는 값이 온 적이 없다. 놓을 때 이쪽의 속도를 지우지 않는다.
TEST(NetWorldLevel_ActorsNeverSeenKeepTheirVelocity) {
    LevelLink link;
    GameLogCounter logs(link.server.allocator);
    link.serverLevel = link.saved.Adopt(link.Server(), link.server.types);
    const ObjectHandle there = link.There(LevelPlain);
    REQUIRE(link.server.Configure(there, NetFilterKind::OwnerOnly, false));
    REQUIRE(link.Server().NotifyLevelAdoptionFinished(link.serverLevel));
    REQUIRE(!link.OpenClient().IsNull());
    link.Settle();
    const ObjectHandle here = link.Here(LevelPlain);
    REQUIRE((link.IsJoined(LevelPlain) && link.Client().IsActorMovedByServer(here)));
    const Vec3d velocity(0.0, 300.0, 0.0);
    SetVelocity(link.Client(), here, velocity);
    REQUIRE(link.server.SetReplicated(there, false));
    link.Settle();
    CHECK(link.client.receiver->IsReleased(here) && !link.Client().IsActorMovedByServer(here));
    CHECK(VelocityOf(link.Client(), here) == velocity);
    CHECK(link.Follows(LevelScored) && IsQuiet(logs));
}

// 첫 자리가 부모를 기다리는 동안에도 받은 구성에 맞춘다.
TEST(NetWorldLevel_PartsSettleWhileTheParentIsMissing) {
    LevelLink link([](World& author, SavedLevel& saved, ObjectHandle) noexcept {
        FlagComponent(author,
                      ArmOf(author, author.FindActorByEntityId(saved.entities[LevelPlain])));
    });
    GameLogCounter logs(link.server.allocator);
    link.serverLevel = link.saved.Adopt(link.Server(), link.server.types);
    const ObjectHandle there = link.There(LevelPlain);
    FlagComponent(link.Server(), ArmOf(link.Server(), there), false);
    REQUIRE(link.Server().NotifyLevelAdoptionFinished(link.serverLevel));
    REQUIRE(!link.OpenClient().IsNull());
    const ObjectHandle arm = ArmOf(link.Client(), link.Here(LevelPlain));
    REQUIRE(link.Client().IsComponentReceived(arm));

    const ObjectHandle parent = link.Add();
    MoveActor(link.Server(), parent, Vec3d(0.0, 700.0, 0.0));
    link.server.Frame();
    HeldPacket lost;
    link.Hold(lost); // 아직 레벨을 모르는 연결이라 parent만 들었다
    AttachActor(link.Server(), there, RootOf(link.Server(), parent));
    REQUIRE((link.Step() && link.Step()));
    CHECK((link.Remote(parent).IsNull() && link.IsJoined(LevelPlain)));
    CHECK(!link.Client().IsComponentReceived(arm) && link.client.IsLiveComponent(arm));
    (void)link.Resolve(lost, false);
    link.Settle();
    CHECK((link.Matches(parent) && link.Matches(there) && link.Follows(LevelFlagged)));
    CHECK(IsQuiet(logs));
}

// 첫 자리로 옮기는 통지를 받은 게임 코드가 그 레벨을 내린다.
TEST(NetWorldLevel_UnloadedByTheFirstMove) {
    LevelLink link;
    GameLogCounter logs(link.server.allocator);
    link.OpenBoth();
    MoveActor(link.Server(), link.There(LevelPlain), Vec3d(5.0, 6.0, 7.0));
    struct Unload {
        ObjectHandle actor;
        ObjectHandle level;
        uint32 calls = 0;
    } unload{link.Here(LevelPlain), link.clientLevel};
    PlacedRoot::SetMovedHook(
        [](PlacedRoot& root, void* user) noexcept {
            auto& self = *static_cast<Unload*>(user);
            if (root.GetOwner() == self.actor && !root.GetWorld().HasAuthority() &&
                self.calls++ == 0) {
                CHECK(root.GetWorld().DestroyLevel(self.level));
            }
        },
        &unload);
    link.Settle();
    PlacedRoot::SetMovedHook(nullptr, nullptr);
    CHECK((unload.calls > 0 && !link.Client().HasLevel(link.clientLevel)));
    CHECK(link.LinkOf(link.serverLevel) == NetLevelLink::None);
    REQUIRE(!link.OpenClient().IsNull());
    link.Settle();
    CHECK((link.Follows(LevelPlain) && link.Follows(LevelScored) && IsQuiet(logs)));
}

// 번호는 왔지만 상태는 아직 하나도 오지 않은 동안 끝난다.
TEST(NetWorldLevel_EndsBeforeTheFirstState) {
    LevelLink link;
    GameLogCounter logs(link.server.allocator);
    RandomStream random(1);
    link.loss = &random;
    link.lossPercent = 100;
    link.OpenBoth();
    // Settle은 잃지 않고 돈다.
    const auto lose = [&]() noexcept {
        for (uint32 step = 0; step < 6; ++step) {
            CHECK(link.Step());
        }
    };
    lose();
    REQUIRE((link.StateOf(1) == NetClientLevelState::Bound && link.IsJoined(LevelPlain)));
    const ObjectHandle scored = link.Here(LevelScored);
    REQUIRE(link.Server().DestroyActor(link.There(LevelPlain)));
    SetScore(link.Server(), link.There(LevelScored), 21);
    REQUIRE(link.server.SetReplicated(link.There(LevelScored), false));
    lose();
    CHECK((!link.Here(LevelPlain).IsNull() && ScoreOf(link.Client(), scored) == 0));
    link.Settle();
    CHECK(link.Here(LevelPlain).IsNull());
    CHECK((link.client.receiver->IsReleased(scored) && ScoreOf(link.Client(), scored) == 21));
    CHECK(link.Follows(LevelFlagged) && IsQuiet(logs));
}

// 번호를 받기 전에 이쪽 게임이 저장된 복제 component를 없앴다. 나머지는 이어진다.
TEST(NetWorldLevel_PartsDestroyedHereAreSkipped) {
    LevelLink link;
    GameLogCounter logs(link.server.allocator);
    link.OpenBoth();
    const ObjectHandle here = link.Here(LevelPlain);
    REQUIRE(link.Client().DestroyComponent(MountOf(link.Client(), here)));
    link.Settle();
    const ObjectHandle there = link.There(LevelPlain);
    MoveActor(link.Server(), there, Vec3d(40.0, 0.0, 0.0));
    MoveComponent(link.Server(), MountOf(link.Server(), there), Vec3d(1.0, 2.0, 3.0));
    link.Settle();
    CHECK((link.IsJoined(LevelPlain) && link.Matches(there) && link.error == ErrorCode::None));
    REQUIRE(link.Server().DestroyComponent(MountOf(link.Server(), there)));
    link.Settle();
    CHECK((link.IsJoined(LevelPlain) && link.Matches(there) && link.Follows(LevelFlagged)));
    CHECK((logs.errors == 0 && logs.replicationErrors == 0));
}

// 놓을 메모리가 없던 구성원은 다시 놓는다. 그사이 레벨을 내리거나 다시 이어도 된다.
TEST(NetWorldLevel_ReleasesWaitingForMemoryMayBeOvertaken) {
    enum class Next : uint8 {
        Nothing,
        Unload,
        Join,
        Count
    };
    uint32 retried = 0;
    for (const bool beforeTheRoster : {false, true}) {
        for (uint8 next = 0; next < static_cast<uint8>(Next::Count); ++next) {
            bool failed = true;
            for (uint64 attempt = 1; failed; ++attempt) {
                REQUIRE(attempt < 1'000);
                LevelLink link;
                GameLogCounter logs(link.server.allocator);
                link.OpenBoth();
                const ObjectHandle there = link.There(LevelPlain);
                const ObjectHandle here = link.Here(LevelPlain);
                if (!beforeTheRoster) {
                    link.Settle();
                }

                SetLifeSpan(link.Client(), here);
                REQUIRE(link.server.SetReplicated(there, false));
                link.server.Frame();
                link.client.objects.FailFromAttempt(attempt);
                (void)link.Exchange();
                failed = link.client.objects.Attempts() >= attempt;
                link.client.objects.DisableFailure();
                retried += failed ? 1 : 0;
                switch (static_cast<Next>(next)) {
                case Next::Unload:
                    REQUIRE(link.Client().DestroyLevel(link.clientLevel));
                    REQUIRE(!link.OpenClient().IsNull());
                    break;
                case Next::Join:
                    REQUIRE(link.server.SetReplicated(there, true));
                    break;
                case Next::Nothing:
                case Next::Count:
                    break;
                }

                for (uint32 step = 0; step < 20; ++step) {
                    (void)link.Step();
                }

                // 이어진 것과 새로 올린 것의 수명은 다하지 않는다.
                CHECK((next == static_cast<uint8>(Next::Nothing)) == !link.client.IsLive(here) ||
                      next == static_cast<uint8>(Next::Unload));
                CHECK((next != static_cast<uint8>(Next::Join) || link.Follows(LevelPlain)));
                CHECK((link.Follows(LevelScored) && link.error == ErrorCode::None));
                CHECK((logs.warnings == 0 && logs.errors == 0));
            }
        }
    }

    CHECK(retried > 0);
}

// 다른 레벨의 Actor에 붙은 것은 월드 자리로 간다. 부모의 레벨을 올리지 않은 쪽에서도 맞는다.
TEST(NetWorldLevel_AttachmentsAcrossLevelsUseTheWorld) {
    LevelLink link;
    GameLogCounter logs(link.server.allocator);
    const LevelOpening first{.instance = Guid{0x494e5354ull, 1}};
    const LevelOpening second{.instance = Guid{0x494e5354ull, 2}, .offset = Vec3d(0.0, 900.0, 0.0)};
    const ObjectHandle childLevel = link.OpenServer(first);
    const ObjectHandle parentLevel = link.OpenServer(second);
    const TypeId placed = ObjectTypeIdOf<PlacedActor>();
    const ObjectHandle child = FirstIn(link.Server(), childLevel, placed);
    const ObjectHandle parent = FirstIn(link.Server(), parentLevel, placed);
    AttachActor(link.Server(), child, MountOf(link.Server(), parent));
    const ObjectHandle here = link.OpenClient(first);
    ObjectHandle other;
    for (uint32 round = 0; round < 4; ++round) {
        MoveActor(link.Server(), parent, Vec3d(100.0 * round, 900.0, 0.0));
        link.Settle();
        const ObjectHandle mine = link.Remote(child);
        REQUIRE((!mine.IsNull() && mine == FirstIn(link.Client(), here, placed)));
        CHECK(IsNear(LocationOf(link.Client(), mine), LocationOf(link.Server(), child),
                     WorldTolerance));
        if (other.IsNull()) {
            CHECK(link.Remote(parent).IsNull());
            other = link.OpenClient(second);
        } else {
            CHECK(!link.Remote(parent).IsNull());
            REQUIRE(link.Client().DestroyLevel(other));
            other = {};
        }
    }

    CHECK(IsQuiet(logs));
}

// 같은 레벨을 두 번 올리면 먼저 올린 것만 이어진다. 나중 것을 내려도 그대로다.
TEST(NetWorldLevel_TheSameLevelTwiceIsRefused) {
    LevelLink link;
    GameLogCounter logs(link.server.allocator);
    SavedLevel again(link.server.allocator, link.server.types, nullptr, nullptr, 2);
    link.OpenBoth();
    const ObjectHandle there = again.Open(link.Server(), link.server.types);
    CHECK(logs.errors == 1);
    const ObjectHandle here = again.Open(link.Client(), link.client.types);
    CHECK(logs.errors == 2);
    link.Settle();
    CHECK((link.Follows(LevelPlain) && link.Follows(LevelScored)));
    const ObjectHandle refused = link.Server().FindActorByEntityId(again.entities[LevelPlain]);
    REQUIRE(!refused.IsNull());
    CHECK(!link.server.Has(refused));
    StringBuilder<128> why(link.server.allocator);
    link.server.replication->WhyNotReplicated(refused, why);
    CHECK(why.View() == StringView("its level is not replicated: another copy of it is loaded, or "
                                   "it cannot be registered (see the log)"));
    REQUIRE(link.Server().DestroyActor(refused));
    link.Settle();
    REQUIRE((link.Server().DestroyLevel(there) && link.Client().DestroyLevel(here)));
    link.Settle();
    CHECK((link.Follows(LevelPlain) && link.Follows(LevelFlagged)));
    CHECK((logs.errors == 2 && logs.warnings == 0 && logs.replicationErrors == 0));
}

// 저장된 뒤, 등록하기 전에 위치 복제를 껐다. 옮긴 자리에 놓고 그 뒤로는 이쪽이 옮긴다.
TEST(NetWorldLevel_PlacesTurnedOffBeforeTheyJoin) {
    LevelLink link;
    GameLogCounter logs(link.server.allocator);
    link.serverLevel = link.saved.Adopt(link.Server(), link.server.types);
    const ObjectHandle there = link.There(LevelPlain);
    const Vec3d place(77.0, 0.0, 0.0);
    MoveActor(link.Server(), there, place);
    SetFollows(link.Server(), there, false);
    SetVelocity(link.Server(), there, Vec3d(0.0, 0.0, 50.0));
    REQUIRE(link.Server().NotifyLevelAdoptionFinished(link.serverLevel));
    REQUIRE(!link.OpenClient().IsNull());
    const ObjectHandle here = link.Here(LevelPlain);
    CHECK(link.Client().IsActorMovedByServer(here));
    link.Settle();
    CHECK((link.IsJoined(LevelPlain) && !link.Client().IsActorMovedByServer(here)));
    CHECK(IsNear(LocationOf(link.Client(), here), place, LocalTolerance));
    CHECK(VelocityOf(link.Client(), here) == Vec3d(0.0, 0.0, 50.0));
    const Vec3d mine(1.0, 2.0, 3.0);
    MoveActor(link.Client(), here, mine);
    MoveActor(link.Server(), there, Vec3d(500.0, 0.0, 0.0));
    SetScore(link.Server(), link.There(LevelScored), 3);
    link.Settle();
    CHECK(IsNear(LocationOf(link.Client(), here), mine, LocalTolerance));

    // 다시 켜면 서버를 따라간다.
    SetFollows(link.Server(), there, true);
    link.Settle();
    CHECK((link.Follows(LevelPlain) && IsQuiet(logs)));
}

// 저장된 구성을 적어 두지 않은 Actor는 위치를 복제하지 않아도 이을 때의 자리로 간다.
TEST(NetWorldLevel_ActorsWithoutSavedPartsStartInPlace) {
    LevelLink link([](World& author, SavedLevel& saved, ObjectHandle level) noexcept {
        SpawnParams params;
        params.level = level;
        auto crate = author.SpawnActor<PlacedCrate>(params);
        REQUIRE(crate);
        SetFollows(author, crate.Value(), false);
        saved.extra = author.GetEntityId(crate.Value());
    });
    GameLogCounter logs(link.server.allocator);
    link.OpenBoth();
    link.Settle();
    const ObjectHandle there = link.Server().FindActorByEntityId(link.saved.extra);
    const ObjectHandle here = link.Client().FindActorByEntityId(link.saved.extra);
    REQUIRE((!there.IsNull() && !here.IsNull()));
    CHECK(link.Server().FindSavedNetActor(there) == nullptr);
    for (const double y : {333.0, 555.0}) {
        MoveActor(link.Server(), there, Vec3d(0.0, y, 0.0));
        REQUIRE(link.server.SetReplicated(there, true));
        link.Settle();
        CHECK((link.Remote(there) == here && !link.Client().IsActorMovedByServer(here)));
        CHECK(IsNear(LocationOf(link.Client(), here), Vec3d(0.0, y, 0.0), LocalTolerance));
        REQUIRE(link.server.SetReplicated(there, false));
        link.Settle();
        CHECK(link.client.receiver->IsReleased(here));
    }

    CHECK(IsQuiet(logs));
}

// 명단의 Actor는 첫 hook부터 권한이 없고, 위치를 복제하면 서버가 옮긴다.
TEST(NetWorldLevel_AuthorityIsKnownFromTheFirstHook) {
    for (const PlacedActor::Moment moment :
         {PlacedActor::Moment::Registered, PlacedActor::Moment::Awake}) {
        LevelLink link;
        PlacedHook hook(moment, link.saved.entities[LevelPlain],
                        [](PlacedHook&, World& world, PlacedActor& actor) noexcept {
                            CHECK(!actor.HasAuthority());
                            CHECK(world.IsActorMovedByServer(actor.Handle()));
                            CHECK(world.IsComponentReceived(actor.mount.Handle()));
                        });
        hook.onServer = false;
        link.OpenBoth();
        CHECK(hook.calls == 1);
        link.Settle();
        CHECK(link.Follows(LevelPlain));
    }
}

// 다시 만든 Actor는 시작할 때 등록한다. 클라이언트의 component도 없앴다 만들지 않고 그대로 잇는다.
TEST(NetWorldLevel_RegeneratedActorsKeepTheirPartsOnClients) {
    LevelLink link;
    GameLogCounter logs(link.server.allocator);
    link.OpenBoth();
    link.Settle();
    for (const uint32 member : {LevelPlain, LevelFlagged}) {
        const ObjectHandle here = link.Here(member);
        const ObjectHandle mount = MountOf(link.Client(), here);
        const ObjectHandle arm = ArmOf(link.Client(), here);
        for (uint32 round = 0; round < 2; ++round) {
            REQUIRE(!Regenerate(link.Server(), link.server.allocator, link.There(member)).IsNull());
            link.Settle();
            CHECK(link.Follows(member) && link.Here(member) == here);
            CHECK((MountOf(link.Client(), here) == mount && link.client.IsLiveComponent(mount)));
            CHECK((ArmOf(link.Client(), here) == arm && link.client.IsLiveComponent(arm)));
        }
    }

    CHECK(IsQuiet(logs));
}

// 새 Actor를 만들지 못했으면 클라이언트의 것도 없앤다. 만드는 중에는 남겨 둔다.
TEST(NetWorldLevel_FailedRegenerationsEndOnClients) {
    LevelLink link;
    GameLogCounter logs(link.server.allocator);
    link.OpenBoth();
    link.Settle();
    const ObjectHandle old = link.There(LevelPlain);
    ActorRegenerationRecord record(link.server.allocator);
    REQUIRE(link.Server().CaptureActorRegeneration(old, record));
    REQUIRE(link.Server().EndActorsForRegeneration(Span<const ObjectHandle>(&old, 1)));
    link.Settle();
    CHECK(!link.Here(LevelPlain).IsNull());
    link.Server().ReleaseRegenerationSlot(old);
    link.Settle();
    CHECK(link.Here(LevelPlain).IsNull());

    // 뒤에 올린 쪽에도 없다.
    REQUIRE(link.Client().DestroyLevel(link.clientLevel));
    REQUIRE(!link.OpenClient().IsNull());
    link.Settle();
    CHECK((link.Here(LevelPlain).IsNull() && link.Follows(LevelScored) && IsQuiet(logs)));
}

// prefab이 펼친 Actor도 저장된 것과 같이 이어지고, 레벨을 내리면 함께 풀린다.
TEST(NetWorldLevel_PrefabActorsJoinWithTheLevel) {
    LevelLink link;
    GameLogCounter logs(link.server.allocator);
    RosterExpander there{link.server.allocator};
    RosterExpander here{link.server.allocator};
    link.serverLevel = OpenWithPrefabs(link.saved, link.Server(), link.server.types, there);
    link.clientLevel = OpenWithPrefabs(link.saved, link.Client(), link.client.types, here);
    link.Settle();
    const Span<const PlacedNetActor> roster = link.Server().PlacedNetActors(link.serverLevel);
    REQUIRE(roster.Size() == 3 + PrefabCount);
    CHECK(link.server.Server().ObjectCount() == roster.Size());
    ObjectHandle spawned;
    for (usize member = 0; member < roster.Size(); ++member) {
        const ObjectHandle mine = link.Client().PlacedNetActors(link.clientLevel)[member].actor;
        CHECK((link.Remote(roster[member].actor) == mine && !mine.IsNull()));
        const Guid entity = link.Server().GetEntityId(roster[member].actor);
        spawned = entity == link.saved.entities[LevelPlain] ||
                          entity == link.saved.entities[LevelFlagged] ||
                          entity == link.saved.entities[LevelScored]
                      ? spawned
                      : roster[member].actor;
    }

    REQUIRE(link.server.SetReplicated(spawned, false));
    link.Settle();
    CHECK(!link.server.Has(spawned));
    REQUIRE(link.server.SetReplicated(spawned, true));
    link.Settle();
    CHECK(!link.Remote(spawned).IsNull());
    REQUIRE(link.Server().DestroyLevel(link.serverLevel));
    CHECK(link.server.Server().ObjectCount() == 0);
    link.Settle();
    REQUIRE(link.Client().DestroyLevel(link.clientLevel));
    link.Settle();
    CHECK((link.server.Server().AwaitingReuse() == 0 && IsQuiet(logs)));
}

// 다 올리지 못한 레벨은 상대의 명단과 견줄 수 없다. 까닭을 한 번 알리고 아무것도 잇지 않는다.
TEST(NetWorldLevel_IncompleteLevelsAreNotJoined) {
    for (const bool onServer : {true, false}) {
        LevelLink link;
        GameLogCounter logs(link.server.allocator);
        RosterExpander there{link.server.allocator};
        RosterExpander here{link.server.allocator};
        (onServer ? there : here).error = ErrorCode::NotReady;
        link.serverLevel = OpenWithPrefabs(link.saved, link.Server(), link.server.types, there);
        link.clientLevel = OpenWithPrefabs(link.saved, link.Client(), link.client.types, here);
        link.Settle();
        CHECK(link.server.Server().Levels().PublishedCount() == (onServer ? 0u : 1u));
        NetLevelRoster listed;
        REQUIRE(link.server.replication->TryListLevels(listed));
        CHECK(listed.isComplete && listed.levels.Size() == (onServer ? 0u : 1u));
        CHECK(link.Remote(link.There(LevelPlain)).IsNull());
        CHECK(link.StateOf(1) ==
              (onServer ? NetClientLevelState::Waiting : NetClientLevelState::None));
        CHECK((logs.errors == 1 && logs.warnings == 0 && link.error == ErrorCode::None));
        // 그 안의 것을 켜고 없애도 아무 일이 없다.
        REQUIRE(link.server.SetReplicated(link.There(LevelDormant), true));
        REQUIRE(link.Server().DestroyActor(link.There(LevelScored)));
        link.Settle();
        CHECK((logs.errors == 1 && link.error == ErrorCode::None));
    }
}

// 등록이 메모리 때문에 가운데서 멈춘 동안 앞뒤의 구성원을 켜고 끄고 없앤다.
TEST(NetWorldLevel_ChangesWhileHalfRegistered) {
    bool failed = true;
    uint32 waited = 0;
    for (uint64 attempt = 1; failed; ++attempt) {
        REQUIRE(attempt < 1'000);
        LevelLink link;
        GameLogCounter logs(link.server.allocator);
        RosterExpander there{link.server.allocator};
        RosterExpander here{link.server.allocator};
        link.server.failing.FailOnAttempt(attempt);
        link.serverLevel = OpenWithPrefabs(link.saved, link.Server(), link.server.types, there);
        failed = link.server.failing.Attempts() >= attempt;
        link.server.failing.DisableFailure();
        waited += link.server.Server().Levels().PublishedCount() == 0 ? 1 : 0;
        const ObjectHandle scored = link.There(LevelScored);
        REQUIRE(link.server.SetReplicated(link.There(LevelPlain), false));
        REQUIRE(link.server.SetReplicated(link.There(LevelPlain), true));
        REQUIRE(link.server.SetReplicated(scored, false));
        REQUIRE(link.server.SetReplicated(link.There(LevelDormant), true));
        REQUIRE(link.Server().DestroyActor(link.There(LevelFlagged)));
        // 켰다가 등록하기 전에 없앤 것이다.
        REQUIRE(link.server.SetReplicated(link.There(LevelIdle), true));
        REQUIRE(link.Server().DestroyActor(link.There(LevelIdle)));
        link.clientLevel = OpenWithPrefabs(link.saved, link.Client(), link.client.types, here);
        const ObjectHandle mine = link.Here(LevelScored);
        link.Settle();
        CHECK((link.Follows(LevelPlain) && link.Follows(LevelDormant)));
        CHECK((link.client.receiver->IsReleased(mine) && !link.server.Has(scored)));
        CHECK((link.Here(LevelFlagged).IsNull() && link.Here(LevelIdle).IsNull()));
        CHECK((link.server.Server().ObjectCount() == 2 + PrefabCount && IsQuiet(logs)));
    }

    CHECK(waited > 3);
}

// 떼어 낸 것을 다시 켰지만 등록하지 못한 채 없앤다. 떼어 냄을 들은 쪽과 뒤에 온 쪽 모두에서
// 없어진다. 알릴 것을 적을 메모리가 없어도 잃지 않는다.
TEST(NetWorldLevel_ActorsEndedBeforeRegisteringAgainAreGone) {
    for (const bool persistent : {false, true}) {
        bool failed = true;
        for (uint64 attempt = 1; failed; ++attempt) {
            REQUIRE(attempt < 1'000);
            LevelLink link;
            GameLogCounter logs(link.server.allocator);
            link.OpenBoth();
            link.Settle();
            REQUIRE(link.server.SetReplicated(link.There(LevelScored), false));
            link.Settle();
            CHECK(link.client.receiver->IsReleased(link.Here(LevelScored)));
            if (persistent) {
                link.server.failing.FailFromAttempt(attempt);
            } else {
                link.server.failing.FailOnAttempt(attempt);
            }

            for (const uint32 member : {LevelScored, LevelDormant}) {
                const ObjectHandle there = link.There(member);
                CHECK(link.server.SetReplicated(there, true));
                CHECK(link.Server().DestroyActor(there));
            }

            link.server.replication->Prepare();
            failed = link.server.failing.Attempts() >= attempt;
            link.server.failing.DisableFailure();
            link.Settle();
            CHECK((link.Here(LevelScored).IsNull() && link.Here(LevelDormant).IsNull()));
            REQUIRE(link.Client().DestroyLevel(link.clientLevel));
            REQUIRE(!link.OpenClient().IsNull());
            link.Settle();
            CHECK((link.Here(LevelScored).IsNull() && link.Here(LevelDormant).IsNull()));
            CHECK((link.Follows(LevelPlain) && link.error == ErrorCode::None));
            CHECK((logs.errors == 0 && logs.warnings == 0));
        }
    }
}

// 번호가 모자라면 켠 Actor를 거절하지 않고 기다린다. 기다리는 동안 없앤 것은 없어진다.
TEST(NetWorldLevel_LateActorsWaitForObjectNumbers) {
    // 구성원 셋과 실행 중에 만든 하나로 가득 찬다.
    LevelLink link(nullptr, nullptr, nullptr, {.maxObjects = 5});
    GameLogCounter logs(link.server.allocator);
    link.OpenBoth();
    const ObjectHandle extra = link.server.Spawn(ObjectTypeIdOf<PlacedActor>(), true);
    link.Settle();
    REQUIRE((link.Matches(extra) && link.Follows(LevelScored)));
    const ObjectHandle dormant = link.There(LevelDormant);
    REQUIRE(link.server.SetReplicated(dormant, true));
    REQUIRE(link.server.SetReplicated(link.There(LevelScored), false));
    REQUIRE(link.server.SetReplicated(link.There(LevelScored), true));
    link.Settle();
    CHECK((!link.server.Has(dormant) && !link.server.Has(link.There(LevelScored))));
    CHECK(link.client.receiver->IsReleased(link.Here(LevelScored)));
    CHECK((logs.errors == 1 && logs.warnings == 0));

    REQUIRE(link.Server().DestroyActor(link.There(LevelScored)));
    link.Settle();
    CHECK(link.Here(LevelScored).IsNull());
    REQUIRE(link.Server().DestroyActor(extra));
    link.Settle();
    CHECK((link.Follows(LevelDormant) && link.Follows(LevelPlain)));
    CHECK((logs.errors == 1 && logs.warnings == 0 && logs.replicationErrors == 0));
}

// 연결이 둘이다. 하나가 레벨을 내리거나 끊겨도 다른 쪽은 계속 받는다.
TEST(NetWorldLevel_ConnectionsLoadAndLeaveApart) {
    for (const bool disconnects : {false, true}) {
        LevelLink link;
        GameLogCounter logs(link.server.allocator);
        link.OpenBoth();
        OtherClient other(link.server);
        other.takesMessages = true;
        const ObjectHandle level = link.saved.Open(*other.client.world, other.client.types);
        REQUIRE(link.server.SetReplicated(link.There(LevelDormant), true));
        const auto exchange = [&]() noexcept {
            link.Settle();
            for (uint32 round = 0; round < 3; ++round) {
                other.client.Frame();
                other.Receive();
            }
        };
        exchange();
        const auto theirs = [&](uint32 member) noexcept {
            return other.client.world->FindActorByEntityId(link.saved.entities[member]);
        };
        for (const uint32 member : {LevelPlain, LevelFlagged, LevelScored, LevelDormant}) {
            CHECK(link.IsJoined(member));
            CHECK(other.Remote(link.There(member)) == theirs(member));
        }

        if (disconnects) {
            link.server.replication->RemoveConnection(other.connection);
        } else {
            REQUIRE(other.client.world->DestroyLevel(level));
            exchange();
        }

        REQUIRE(link.Server().DestroyActor(link.There(LevelDormant)));
        CHECK((link.Follows(LevelPlain) && link.Follows(LevelScored)));
        CHECK(link.Here(LevelDormant).IsNull());
        CHECK(link.server.Server().AwaitingReuse() == 0); // 받는 쪽이 모두 확인했다
        if (!disconnects) {
            REQUIRE(!link.saved.Open(*other.client.world, other.client.types).IsNull());
            exchange();
            CHECK(theirs(LevelDormant).IsNull());
            CHECK(other.Remote(link.There(LevelPlain)) == theirs(LevelPlain));
        }

        CHECK(IsQuiet(logs));
    }
}

} // namespace rocks::net::test::net_world_level_edge_tests_file

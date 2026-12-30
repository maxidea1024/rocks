#include "NetWorldLevelTestSupport.h"

#include <Base/InitializerList.h>
#include <TestSupport/Test.h>
#include <World/ActorReplication.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <WorldTestFixtures/PlacedActorFixture.generated.h>
#include <stdio.h>

// 클라이언트에서만 저장된 값과 달라진 레벨 Actor를 알리는
// 시험이다(Docs/Design/GameNetworking 6.55절, net.debug.warn_client_write). 알림은 LogNetGame의
// 경고다. 번호에 이은 뒤의 쓰기를 찾는 NetReplication의 경고와 따로 센다.
namespace rocks::net::test::net_untouched_check_tests_file {

using world_fixture::PlacedActor;
using world_fixture::PlacedMount;

namespace {

// 클라이언트의 LevelPlain이 깨어날 때 act를 한다.
struct CheckedLink : LevelLink {
    explicit CheckedLink(PlacedHook::Act act, bool warns = true) noexcept
        : logs(server.allocator),
          hook(PlacedActor::Moment::Awake, saved.entities[LevelPlain], act) {
        hook.onServer = false;
        client.Open({.warnClientWrites = warns});
    }

    GameLogCounter logs;
    PlacedHook hook;
};

void ChangeScore(PlacedHook&, World& world, PlacedActor& actor) noexcept {
    actor.score = 5;
    MarkField(world, actor.Handle(), "score");
}

} // namespace

// 번호에 이을 때 한 번 알린다.
TEST(NetUntouchedCheck_LocalChangesAreReported) {
    const PlacedHook::Act acts[] = {
        &ChangeScore,
        [](PlacedHook&, World& world, PlacedActor& actor) noexcept {
            CHECK(world.With<PlacedMount>(actor.mount.Handle(),
                                          [](PlacedMount& mount) noexcept { mount.charge = 5; }));
            MarkField(world, actor.mount.Handle(), "charge");
        },
        [](PlacedHook&, World& world, PlacedActor& actor) noexcept {
            MoveActor(world, actor.Handle(), Vec3d(1.0, 0.0, 0.0));
        },
        [](PlacedHook&, World& world, PlacedActor& actor) noexcept {
            MoveComponent(world, actor.mount.Handle(), Vec3d(1.0, 0.0, 0.0));
        },
        [](PlacedHook&, World& world, PlacedActor& actor) noexcept {
            AttachComponent(world, actor.mount.Handle(), actor.arm.Handle(), "Grip");
        },
        [](PlacedHook&, World& world, PlacedActor& actor) noexcept {
            CHECK(world.With<SceneComponent>(
                actor.mount.Handle(),
                [](SceneComponent& mount) noexcept { mount.SetVisibility(false); }));
        },
        [](PlacedHook&, World& world, PlacedActor& actor) noexcept {
            CHECK(world.With<Component>(actor.mount.Handle(), [](Component& mount) noexcept {
                return mount.SetEnabled(false);
            }));
        },
    };
    uint32 number = 0;
    for (const PlacedHook::Act act : acts) {
        CheckedLink link(act);
        link.OpenBoth();
        CHECK((link.hook.calls == 1 && IsQuiet(link.logs)));
        link.Settle(8);
        CHECK(link.IsJoined(LevelPlain));
        const bool told = link.logs.warnings == 1 && link.logs.errors == 0 &&
                          link.logs.replicationWarnings == 0 && link.logs.replicationErrors == 0;
        if (!told) {
            printf("  case %u: %u warnings, %u below\n", number, link.logs.warnings,
                   link.logs.replicationWarnings);
            CHECK(false);
        }

        ++number;
    }
}

// 같은 것은 다시 알리지 않는다. 레벨을 다시 올려도 그렇다.
TEST(NetUntouchedCheck_TheSameChangeIsReportedOnce) {
    CheckedLink link(&ChangeScore);
    link.OpenBoth();
    link.Settle(8);
    REQUIRE(link.logs.warnings == 1);
    REQUIRE(link.Client().DestroyLevel(link.clientLevel));
    link.Settle(4);
    REQUIRE(!link.OpenClient().IsNull());
    link.Settle(8);
    CHECK((link.hook.calls == 2 && link.IsJoined(LevelPlain)));
    CHECK((link.logs.warnings == 1 && link.logs.errors == 0));
}

// 두 쪽이 같거나, 서버의 값이 왔거나, 이쪽이 정해도 되는 것이면 알리지 않는다.
TEST(NetUntouchedCheck_OtherChangesAreNotReported) {
    // 저장된 그대로다. 레벨이 스스로 하는 일도 바뀐 것으로 보지 않는다.
    {
        CheckedLink link([](PlacedHook&, World&, PlacedActor&) noexcept {});
        link.OpenBoth();
        link.Settle(8);
        CHECK((link.hook.calls == 1 && IsQuiet(link.logs)));
    }

    // 바꿨다 돌려놓았다.
    {
        CheckedLink link([](PlacedHook&, World& world, PlacedActor& actor) noexcept {
            const int32 score = actor.score;
            actor.score = score + 1;
            MarkField(world, actor.Handle(), "score");
            actor.score = score;
            MarkField(world, actor.Handle(), "score");
        });
        link.OpenBoth();
        link.Settle(8);
        CHECK(IsQuiet(link.logs));
    }

    // arm은 복제하지 않는다.
    {
        CheckedLink link([](PlacedHook&, World& world, PlacedActor& actor) noexcept {
            MoveComponent(world, actor.arm.Handle(), Vec3d(1.0, 0.0, 0.0));
        });
        link.OpenBoth();
        link.Settle(8);
        CHECK(IsQuiet(link.logs));
    }

    // 서버에서도 바뀌었다. 전체 상태가 오므로 이쪽의 값은 남지 않는다.
    {
        CheckedLink link(&ChangeScore);
        REQUIRE(!link.OpenServer().IsNull());
        MoveActor(link.Server(), link.There(LevelPlain), Vec3d(9.0, 0.0, 0.0));
        link.Settle();
        REQUIRE(!link.OpenClient().IsNull());
        link.Settle(8);
        CHECK((link.IsJoined(LevelPlain) && IsQuiet(link.logs)));
    }

    // 번호를 받기 전에 레벨을 내렸다.
    {
        CheckedLink link(&ChangeScore);
        link.OpenBoth();
        REQUIRE(link.Client().DestroyLevel(link.clientLevel));
        link.Settle(8);
        CHECK(IsQuiet(link.logs));
    }

    // 설정이 꺼져 있다.
    {
        CheckedLink link(&ChangeScore, false);
        link.OpenBoth();
        link.Settle(8);
        CHECK((link.hook.calls == 1 && IsQuiet(link.logs)));
    }
}

// 번호를 아직 받지 못한 동안은 세지 않는다.
TEST(NetUntouchedCheck_WaitsForTheNumbers) {
    CheckedLink link(&ChangeScore);
    REQUIRE(!link.OpenClient().IsNull());
    link.Settle(8);
    CHECK((link.hook.calls == 1 && IsQuiet(link.logs)));
    REQUIRE(!link.OpenServer().IsNull());
    link.Settle(8);
    CHECK((link.IsJoined(LevelPlain) && link.logs.warnings == 1 && link.logs.errors == 0));
}

// 여럿이 함께 바뀌었으면 모두 알린다. 하나를 고치고 다시 돌려야 다음 것을 아는 일이 없다.
TEST(NetUntouchedCheck_EveryChangeIsReported) {
    CheckedLink link([](PlacedHook& self, World& world, PlacedActor& actor) noexcept {
        ChangeScore(self, world, actor);
        CHECK(world.With<PlacedMount>(actor.mount.Handle(),
                                      [](PlacedMount& mount) noexcept { mount.charge = 5; }));
        MarkField(world, actor.mount.Handle(), "charge");
        MoveComponent(world, actor.mount.Handle(), Vec3d(1.0, 0.0, 0.0));
        CHECK(world.With<SceneComponent>(actor.mount.Handle(), [](SceneComponent& mount) noexcept {
            mount.SetVisibility(false);
        }));
    });
    link.OpenBoth();
    link.Settle(8);
    CHECK((link.IsJoined(LevelPlain) && link.logs.warnings == 4 && link.logs.errors == 0));
}

// 이 연결에는 오지 않는 Actor도 본다. 레코드가 오지 않는 것으로 짐작하지 않고 명단이 알려 준다.
TEST(NetUntouchedCheck_ActorsOfOthersAreChecked) {
    CheckedLink link(&ChangeScore);
    link.serverLevel = link.saved.Adopt(link.Server(), link.server.types);
    const ObjectHandle there = link.There(LevelPlain);
    REQUIRE(link.server.Configure(there, NetFilterKind::OwnerOnly, false));
    REQUIRE(link.Server().NotifyLevelAdoptionFinished(link.serverLevel));
    REQUIRE(!link.OpenClient().IsNull());
    link.Settle(8);
    CHECK((link.IsJoined(LevelPlain) && link.logs.warnings == 1 && link.logs.errors == 0));

    // 서버에서도 바뀌었으면 값이 오지 않아도 알리지 않는다. 무엇과 달라졌는지 이쪽이 모른다.
    CheckedLink moved(&ChangeScore);
    moved.serverLevel = moved.saved.Adopt(moved.Server(), moved.server.types);
    REQUIRE(moved.server.Configure(moved.There(LevelPlain), NetFilterKind::OwnerOnly, false));
    REQUIRE(moved.Server().NotifyLevelAdoptionFinished(moved.serverLevel));
    MoveActor(moved.Server(), moved.There(LevelPlain), Vec3d(9.0, 0.0, 0.0));
    moved.Settle();
    REQUIRE(!moved.OpenClient().IsNull());
    moved.Settle(8);
    CHECK((moved.IsJoined(LevelPlain) && IsQuiet(moved.logs)));
}

// 복제를 껐다 다시 켠 것은 서버의 값이 모두 온다. 이쪽의 값은 남지 않으므로 알리지 않는다.
TEST(NetUntouchedCheck_ActorsTurnedOnAgainAreNotChecked) {
    CheckedLink link(&ChangeScore);
    REQUIRE(!link.OpenServer().IsNull());
    link.Settle();
    const ObjectHandle there = link.There(LevelPlain);
    REQUIRE(link.server.SetReplicated(there, false));
    link.Settle();
    REQUIRE(link.server.SetReplicated(there, true));
    link.Settle();
    REQUIRE(!link.OpenClient().IsNull());
    link.Settle(8);
    CHECK((link.hook.calls == 1 && link.IsJoined(LevelPlain) && IsQuiet(link.logs)));
    const auto score = link.Client().With<PlacedActor>(
        link.Here(LevelPlain), [](PlacedActor& actor) noexcept { return actor.score; });
    CHECK((score && score.Value() == 0));
    CHECK(link.Follows(LevelPlain));
}

// 담거나 견줄 메모리가 없으면 그 Actor를 보지 않을 뿐이고, 복제는 이어진다.
TEST(NetUntouchedCheck_AllocationFailuresOnlySkip) {
    bool failed = true;
    uint64 attempt = 0;
    uint32 told = 0;
    while (failed && ++attempt < 400) {
        CheckedLink link(&ChangeScore);
        REQUIRE(!link.OpenServer().IsNull());
        link.server.failing.FailOnAttempt(attempt);
        const ObjectHandle level = link.OpenClient();
        failed = link.server.failing.Attempts() >= attempt;
        link.server.failing.DisableFailure();
        REQUIRE(!level.IsNull());
        link.Settle(8);
        CHECK(link.logs.warnings <= 1);
        told += link.logs.warnings;
        CHECK((link.Follows(LevelPlain) && link.Follows(LevelScored)));
    }

    CHECK((attempt > 1 && attempt < 400 && told > 0));
}

} // namespace rocks::net::test::net_untouched_check_tests_file

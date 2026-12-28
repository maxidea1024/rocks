#include "NetPlacedLinkTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <WorldTestFixtures/PlacedActorFixture.generated.h>
#include <WorldTestFixtures/PlacedSwitchFixture.generated.h>
#include <WorldTestFixtures/ReplicatedActorFixture.generated.h>
#include <stdio.h>

// 복제하지 않지만 레벨에 놓인 객체를 가리키는 참조가, 대상이 생기고 없어지고 바뀌는 동안 두 쪽에서
// 맞는지 보는 시험이다(Docs/Design/GameNetworking 6.58절).
namespace rocks::net::test::net_placed_link_tests_file {

using world_fixture::PlacedActor;
using world_fixture::PlacedSwitch;
using world_fixture::ReplicatedActor;

namespace {

constexpr Side Sides[] = {Side::Server, Side::Client};

// 대상 하나를 고른다.
enum class Aim : uint8 {
    Door,       // 복제하지 않는 Actor
    DoorArm,    // 그 component
    PlainArm,   // 복제하는 Actor의, 복제하지 않는 component
    PlainActor, // 복제하는 Actor
};

constexpr Aim Aims[] = {Aim::Door, Aim::DoorArm, Aim::PlainArm, Aim::PlainActor};

ObjectHandle Pick(SwitchLink& link, Side side, Aim aim) noexcept {
    World& world = link.In(side);
    switch (aim) {
    case Aim::Door:
        return link.Door(side);
    case Aim::DoorArm:
        return ArmOf(world, link.Door(side));
    case Aim::PlainArm:
        return ArmOf(world, link.Member(side, LevelPlain));
    case Aim::PlainActor:
        return link.Member(side, LevelPlain);
    }

    return {};
}

// 두 쪽을 올리고 서버의 스위치가 aim을 가리킨다.
void PointAt(SwitchLink& link, Aim aim) noexcept {
    link.OpenAll();
    link.Point(Pick(link, Side::Server, aim));
    link.Sync();
    const ObjectHandle here = Pick(link, Side::Client, aim);
    CHECK((!here.IsNull() && link.Target() == here && link.Agrees()));
}

} // namespace

TEST(NetPlacedLink_LevelObjectsAreFound) {
    SwitchLink link;
    link.OpenAll();
    link.Sync();
    CHECK(link.Agrees());
    World& server = link.Server();
    const ObjectHandle plain = link.Member(Side::Server, LevelPlain);
    const ObjectHandle flagged = link.Member(Side::Server, LevelFlagged);
    const ObjectHandle door = link.Door(Side::Server);

    // 번호가 없는 것들이다. 등록한 Actor라도 복제하지 않는 component에는 번호가 없다.
    const ObjectHandle placed[] = {door,
                                   BaseOf(server, door),
                                   ArmOf(server, door),
                                   MountOf(server, door),
                                   link.Member(Side::Server, LevelIdle),
                                   server.FindActorByEntityId(link.near.entities[LevelDormant]),
                                   ArmOf(server, plain),
                                   ArmOf(server, flagged)};
    for (const ObjectHandle target : placed) {
        CHECK((!target.IsNull() && link.server.Server().IsPlaced(target).Value()));
        link.Point(target);
        link.Sync();
        CHECK((!link.Target().IsNull() && link.Agrees()));
    }

    // 번호로 가는 것들이다.
    for (const ObjectHandle target : {plain, MountOf(server, plain), flagged}) {
        CHECK(!link.server.Server().FindReference(target).IsNull());
        link.Point(target);
        link.Sync();
        CHECK((!link.Target().IsNull() && link.Agrees()));
    }

    CHECK(IsQuiet(link.logs));
    // 실행 중에 생긴 것과 그 component, 놓인 Actor에 더한 component는 이쪽에서 찾을 길이 없다.
    const ObjectHandle spawned = link.server.Spawn(ObjectTypeIdOf<PlacedActor>(), false);
    for (const ObjectHandle target :
         {spawned, ArmOf(server, spawned), AddArm(server, door, BaseOf(server, door), {}, false)}) {
        CHECK(!link.server.Server().IsPlaced(target).Value());
        link.Point(target);
        link.Sync();
        CHECK((link.Target().IsNull() && link.Agrees()));
    }

    // 셋 가운데 arm의 타입만 복제 표에 없다. 타입마다 한 번 알린다.
    CHECK((link.logs.replicationWarnings == 1 && link.logs.replicationErrors == 0));
    CHECK((link.logs.warnings == 0 && link.logs.errors == 0));

    // 한 객체의 여러 자리다.
    PlacedSwitch& there = link.Get(Side::Server);
    there.door = WeakObjectRef<Object>(ArmOf(server, door));
    there.wire.target = WeakObjectRef<Object>(door);
    there.doors[0] = WeakObjectRef<Object>(MountOf(server, door));
    there.doors[2] = WeakObjectRef<Object>(plain);
    for (const StringView field : {StringView("door"), StringView("wire"), StringView("doors")}) {
        MarkField(server, link.Switch(Side::Server), field);
    }

    link.Sync();
    const PlacedSwitch& here = link.Get(Side::Client);
    CHECK((!here.doors[0].Handle().IsNull() && here.doors[1].Handle().IsNull()));
    CHECK((!here.doors[2].Handle().IsNull() && !here.wire.target.Handle().IsNull()));
    CHECK((link.Agrees() && link.logs.replicationWarnings == 1));
}

// 받은 참조는 다른 받은 값처럼 알린다.
TEST(NetPlacedLink_ChangesAreToldToTheGame) {
    SwitchLink link;
    PointAt(link, Aim::Door);
    const uint32 calls = link.Get(Side::Client).doorCalls;
    CHECK(calls != 0);
    link.Sync();
    CHECK(link.Get(Side::Client).doorCalls == calls);
    link.Point(link.Member(Side::Server, LevelIdle));
    link.Sync();
    CHECK(link.Get(Side::Client).doorCalls == calls + 1);
    // 이쪽의 레벨이 내려가 다시 쓴 것도 알린다.
    REQUIRE(link.Client().DestroyActor(link.Member(Side::Client, LevelIdle)));
    link.Sync();
    CHECK((link.Target().IsNull() && link.Get(Side::Client).doorCalls == calls + 2));
    CHECK(IsQuiet(link.logs));
}

TEST(NetPlacedLink_EndedTargetsLeaveTheField) {
    enum class End : uint8 {
        Actor,
        Component,
        Level
    };
    for (const Side side : Sides) {
        for (const Aim aim : Aims) {
            for (const End end : {End::Actor, End::Component, End::Level}) {
                const bool component = aim == Aim::DoorArm || aim == Aim::PlainArm;
                // 받은 Actor를 이쪽이 없애는 것은 게임의 잘못이다. 다른 시험이 본다.
                if ((end == End::Component && !component) ||
                    (side == Side::Client && end == End::Actor && aim >= Aim::PlainArm)) {
                    continue;
                }

                SwitchLink link;
                PointAt(link, aim);
                World& world = link.In(side);
                const ObjectHandle target = Pick(link, side, aim);
                const ObjectHandle actor = world.GetOwningActor(target);
                switch (end) {
                case End::Actor:
                    REQUIRE(world.DestroyActor(actor));
                    break;
                case End::Component:
                    REQUIRE(world.DestroyComponent(target));
                    break;
                case End::Level:
                    REQUIRE(world.DestroyLevel(world.GetActorLevel(actor).Value()));
                    break;
                }

                // 파괴를 기다리는 동안에도 가리키지 않는다. 다만 번호가 있는 Actor의 번호는 서버가
                // 그것을 끝낼 때 필드와 함께 없어진다.
                const bool numbered = !link.server.Server().Find(target).IsNull();
                CHECK(!numbered || aim == Aim::PlainActor);
                CHECK(link.Exchange());
                const bool holds = numbered && side == Side::Server;
                const bool right =
                    holds ? link.Target() == Pick(link, Side::Client, aim) : link.Target().IsNull();
                CHECK(right);
                if (!right) {
                    printf("  side %u, aim %u, end %u\n", static_cast<uint32>(side),
                           static_cast<uint32>(aim), static_cast<uint32>(end));
                }

                link.Sync();
                CHECK((link.Target().IsNull() && link.Agrees()));
                CHECK(IsQuiet(link.logs));
            }
        }
    }
}

// 클라이언트에서만 없앤 Actor와 그 component는 가리키지 않는다.
TEST(NetPlacedLink_ActorsGoneOnClientsAreNotNamed) {
    for (const Aim aim : {Aim::PlainArm, Aim::PlainActor}) {
        SwitchLink link;
        PointAt(link, aim);
        REQUIRE(link.server.Stop(link.Member(Side::Server, LevelPlain), false));
        link.Sync();
        CHECK(!link.server.Server().IsPlaced(Pick(link, Side::Server, aim)).Value());
        CHECK((link.Target().IsNull() && link.Agrees() && IsQuiet(link.logs)));
    }
}

// 저장된 상태나 게임이 레벨을 올리는 동안 없앤 것이다.
TEST(NetPlacedLink_TargetsEndedWhileStartingAreNotFound) {
    for (const Side side : Sides) {
        SwitchLink link;
        PlacedHook hook(PlacedActor::Moment::Awake, link.far.entities[LevelDormant],
                        [](PlacedHook&, World& world, PlacedActor& actor) noexcept {
                            CHECK(world.DestroyActor(actor.Handle()));
                        });
        hook.onServer = side == Side::Server;
        const ObjectHandle level = link.OpenNear(Side::Server);
        REQUIRE((!level.IsNull() && !link.OpenNear(Side::Client).IsNull()));
        const ObjectHandle far = link.AdoptFar(Side::Server);
        // 서버의 필드는 없어진 문의 handle을 그대로 갖는다.
        ObjectHandle door;
        link.Server().ForEachActor([&](ObjectHandle actor) noexcept {
            if (link.Server().GetEntityId(actor) == link.far.entities[LevelDormant]) {
                door = actor;
            }
        });
        REQUIRE(!far.IsNull());
        CHECK(link.Server().NotifyLevelAdoptionFinished(far));
        link.Point(door);
        CHECK(!link.OpenFar(Side::Client).IsNull());
        CHECK(hook.calls == 1);
        link.Sync();
        CHECK((link.Target().IsNull() && link.Agrees() && IsQuiet(link.logs)));
    }
}

// 값을 알리는 동안 대상을 없앤다. 그 프레임에 이미 쓴 필드도 다시 본다.
TEST(NetPlacedLink_TargetsEndedInsideNoticesLeaveTheField) {
    SwitchLink link;
    PointAt(link, Aim::Door);
    PlacedHook hook(PlacedActor::Moment::Score, link.far.entities[LevelPlain],
                    [](PlacedHook& self, World& world, PlacedActor&) noexcept {
                        CHECK(world.DestroyActor(self.target));
                    });
    hook.onServer = false;
    hook.target = link.Door(Side::Client);
    const ObjectHandle plain = link.Member(Side::Server, LevelPlain);
    REQUIRE(link.Server().With<PlacedActor>(plain,
                                            [](PlacedActor& actor) noexcept { actor.score = 7; }));
    MarkField(link.Server(), plain, "score");
    link.Point(ArmOf(link.Server(), link.Door(Side::Server)));
    link.Sync();
    CHECK((hook.calls == 1 && link.Target().IsNull() && link.Agrees()));
    CHECK(IsQuiet(link.logs));
}

// 레벨은 필드보다 먼저 올 수도, 뒤에 올 수도 있다. 다시 올린 레벨의 것은 새 객체다.
TEST(NetPlacedLink_LevelsComeInAnyOrder) {
    SwitchLink link;
    REQUIRE((!link.OpenFar(Side::Server).IsNull() && !link.OpenNear(Side::Server).IsNull()));
    link.Point(link.Door(Side::Server));
    link.Sync();
    REQUIRE(!link.OpenNear(Side::Client).IsNull());
    link.Sync();
    CHECK((link.Target().IsNull() && link.Agrees()));
    ObjectHandle far = link.OpenFar(Side::Client);
    REQUIRE(!far.IsNull());
    link.Sync();
    CHECK((link.Target() == link.Door(Side::Client) && link.Agrees()));

    // 내린 것이 아직 정리되지 않은 채로 다시 올린다.
    for (const bool settles : {false, true}) {
        const ObjectHandle old = link.Door(Side::Client);
        REQUIRE(link.Client().DestroyLevel(far));
        CHECK(link.Exchange());
        CHECK(link.Target().IsNull());
        if (settles) {
            link.Sync();
            CHECK((link.Target().IsNull() && link.Agrees()));
        }

        far = link.OpenFar(Side::Client);
        REQUIRE(!far.IsNull());
        CHECK(link.Exchange());
        CHECK((link.Target() == link.Door(Side::Client) && link.Target() != old));
        link.Sync();
        CHECK(link.Agrees());
    }

    // 스위치의 레벨을 다시 올린 것이다.
    const ObjectHandle nearHere = link.Client().GetActorLevel(link.Switch(Side::Client)).Value();
    REQUIRE(link.Client().DestroyLevel(nearHere));
    REQUIRE(!link.OpenNear(Side::Client).IsNull());
    link.Sync();
    CHECK((link.Target() == link.Door(Side::Client) && link.Agrees()));

    // 서버가 문의 레벨을 다시 올리면 옛 handle은 아무것도 아니다. 이 시험은 클라이언트의 레벨을
    // 다시 올릴 길을 두지 않으므로 그 말만 한 번 듣는다.
    CHECK(IsQuiet(link.logs));
    REQUIRE(
        link.Server().DestroyLevel(link.Server().GetActorLevel(link.Door(Side::Server)).Value()));
    REQUIRE(!link.OpenFar(Side::Server).IsNull());
    link.Sync();
    CHECK((link.Target().IsNull() && link.Agrees()));
    link.Point(link.Door(Side::Server));
    link.Sync();
    CHECK((link.Target() == link.Door(Side::Client) && link.Agrees()));
    CHECK((link.logs.errors == 1 && link.logs.warnings == 0));
    CHECK((link.logs.replicationErrors == 0 && link.logs.replicationWarnings == 0));
}

// 편입만 하고 시작하지 않은 레벨의 것은 아직 가리키지 않는다. 시작하면 다시 쓴다.
TEST(NetPlacedLink_AdoptedLevelsWaitForTheirStart) {
    for (const Side side : Sides) {
        SwitchLink link;
        const Side other = side == Side::Server ? Side::Client : Side::Server;
        REQUIRE((!link.OpenNear(side).IsNull() && !link.OpenNear(other).IsNull()));
        REQUIRE(!link.OpenFar(other).IsNull());
        const ObjectHandle far = link.AdoptFar(side);
        link.Point(link.Door(Side::Server));
        link.Sync();
        CHECK(link.Target().IsNull());
        REQUIRE(link.In(side).NotifyLevelAdoptionFinished(far));
        link.Sync();
        CHECK((link.Target() == link.Door(Side::Client) && link.Agrees()));
        CHECK(IsQuiet(link.logs));
    }
}

// 이쪽 World가 아직 Play를 시작하지 않았다.
TEST(NetPlacedLink_WorksBeforeTheClientPlays) {
    for (const bool ends : {false, true}) {
        SwitchLink link(false);
        PointAt(link, Aim::Door);
        if (ends) {
            REQUIRE(link.Client().DestroyActor(link.Door(Side::Client)));
            CHECK(link.Exchange());
            CHECK(link.Target().IsNull());
        }

        REQUIRE(link.Client().BeginPlay());
        link.Sync();
        CHECK((link.Target().IsNull() == ends && link.Agrees() && IsQuiet(link.logs)));
    }
}

// 연결마다 올린 레벨이 다르다.
TEST(NetPlacedLink_EachClientHasItsOwnLevels) {
    SwitchLink link;
    OtherClient other(link.server);
    other.takesMessages = true;
    other.client.Open({.warnClientWrites = true, .verifyPlaced = true});
    PointAt(link, Aim::DoorArm);
    World& second = *other.client.world;
    const auto open = [&](SavedLevel& level, int32 cell) noexcept {
        return level.Open(second, other.client.types, {.cell = cell});
    };
    const auto run = [&]() noexcept {
        for (uint32 step = 0; step < 4; ++step) {
            link.Sync(1);
            other.client.Frame();
            other.Receive();
        }

        ObjectHandle target;
        CHECK(second.With<PlacedSwitch>(
            second.FindActorByEntityId(link.near.extra),
            [&](PlacedSwitch& value) noexcept { target = value.door.Handle(); }));
        return target;
    };
    REQUIRE(!open(link.near, 1).IsNull());
    CHECK(run().IsNull());
    REQUIRE(!open(link.far, 2).IsNull());
    const auto doorThere = [&]() noexcept {
        return second.FindActorByEntityId(link.far.entities[LevelDormant]);
    };
    CHECK((run() == ArmOf(second, doorThere()) && !run().IsNull()));

    // 한쪽에서 없어져도 다른 쪽은 그대로다.
    REQUIRE(link.Client().DestroyActor(link.Door(Side::Client)));
    CHECK((run() == ArmOf(second, doorThere()) && link.Target().IsNull()));
    REQUIRE(link.Server().DestroyActor(link.Door(Side::Server)));
    CHECK((run().IsNull() && link.Agrees() && IsQuiet(link.logs)));
}

// 다시 만든 Actor는 같은 이름을 갖고 handle만 다르다.
TEST(NetPlacedLink_RegeneratedTargetsAreFollowed) {
    for (const Aim aim : {Aim::Door, Aim::DoorArm}) {
        for (const Side side : Sides) {
            SwitchLink link;
            PointAt(link, aim);
            const ObjectHandle old = Pick(link, side, aim);
            Allocator& memory =
                side == Side::Server ? link.server.allocator : link.client.allocator;
            const ObjectHandle fresh = Regenerate(link.In(side), memory, link.Door(side));
            REQUIRE((!fresh.IsNull() && Pick(link, side, aim) != old));
            if (side == Side::Server) {
                // 게임이 가진 handle은 편집기의 재생성이 옮긴다. 여기서는 손으로 한다.
                link.Point(Pick(link, side, aim));
            }

            link.Sync();
            CHECK((link.Target() == Pick(link, Side::Client, aim) && link.Agrees()));
            // 다시 만든 것도 없어지면 놓는다.
            REQUIRE(link.In(side).DestroyActor(fresh));
            link.Sync();
            CHECK((link.Target().IsNull() && link.Agrees() && IsQuiet(link.logs)));
        }
    }
}

// 같은 맵을 인스턴스 둘로 올렸다. 저마다의 것을 가리킨다.
TEST(NetPlacedLink_InstancesAreToldApart) {
    SwitchLink link;
    REQUIRE((!link.OpenNear(Side::Server).IsNull() && !link.OpenNear(Side::Client).IsNull()));
    const LevelOpening openings[] = {{.instance = Guid{0x504c494eull, 1}},
                                     {.instance = Guid{0x504c494eull, 2}}};
    ObjectHandle levels[2][2];
    for (usize side = 0; side < 2; ++side) {
        for (usize index = 0; index < 2; ++index) {
            // 두 쪽이 다른 차례로 올린다.
            const usize which = side == 0 ? index : 1 - index;
            levels[side][which] =
                link.far.Open(link.In(Sides[side]), link.TypesIn(Sides[side]), openings[which]);
            REQUIRE(!levels[side][which].IsNull());
        }
    }

    // 명단에서 위치를 복제하는 PlacedActor의 arm이다. 복제하지 않는다.
    const auto armIn = [&](usize side, usize which) noexcept {
        World& world = link.In(Sides[side]);
        for (const PlacedNetActor& member : world.PlacedNetActors(levels[side][which])) {
            const ObjectHandle arm = ArmOf(world, member.actor);
            if (!arm.IsNull() && world.IsActorMovedByServer(member.actor) == (side == 1) &&
                (side == 1 || !link.server.Has(arm))) {
                return arm;
            }
        }

        return ObjectHandle{};
    };
    for (const usize which : {usize{0}, usize{1}, usize{0}}) {
        link.Sync(1);
        const ObjectHandle there = armIn(0, which);
        REQUIRE((!there.IsNull() && link.server.Server().IsPlaced(there).Value()));
        link.Point(there);
        link.Sync();
        const ObjectHandle here = link.Target();
        CHECK((!here.IsNull() && link.Agrees()));
        CHECK(link.Client().GetActorLevel(link.Client().GetOwningActor(here)).Value() ==
              levels[1][which]);
    }

    REQUIRE(link.Client().DestroyLevel(levels[1][1]));
    link.Sync();
    CHECK(!link.Target().IsNull());
    REQUIRE(link.Client().DestroyLevel(levels[1][0]));
    link.Sync();
    CHECK((link.Target().IsNull() && link.Agrees() && IsQuiet(link.logs)));
}

// 이쪽이 앞의 component 하나를 모른다. 번호가 밀려 같은 타입의 옆 component를 가리키면 안 된다.
TEST(NetPlacedLink_ShiftedComponentsAreRefused) {
    constexpr uint32 Declared = 3;
    SwitchLink link(
        true,
        [](World& author, SavedLevel& saved, ObjectHandle) noexcept {
            const ObjectHandle door = author.FindActorByEntityId(saved.entities[LevelDormant]);
            CHECK(author.AddComponent<SceneComponent>(door));
            CHECK(!AddArm(author, door, BaseOf(author, door), {}, false).IsNull());
            CHECK(!AddArm(author, door, BaseOf(author, door), {}, false).IsNull());
        },
        [](World& author, SavedLevel& saved, ObjectHandle) noexcept {
            const ObjectHandle door = author.FindActorByEntityId(saved.entities[LevelDormant]);
            ObjectHandle components[8];
            const auto count = author.GetComponents(door, Span<ObjectHandle>(components));
            REQUIRE((count && count.Value() == Declared + 3));
            REQUIRE((author.DestroyComponent(components[Declared]) && author.Settle()));
        });
    link.OpenAll();
    const ObjectHandle there = link.Door(Side::Server);
    const ObjectHandle here = link.Door(Side::Client);
    const auto point = [&](uint16 index) noexcept {
        const ObjectHandle target = link.Server().FindPlacedComponent(there, index);
        CHECK(!target.IsNull());
        link.Point(target);
        link.Sync();
    };
    CHECK(link.Client().FindPlacedComponent(here, Declared + 3).IsNull());

    // 밀리기 앞의 것은 맞다.
    point(Declared);
    CHECK((link.Target() == MountOf(link.Client(), here) && IsQuiet(link.logs)));
    // 타입이 다른 것과, 타입은 같지만 옆의 것인 자리다. 저마다 한 번 알린다.
    point(Declared + 1);
    CHECK((link.Target().IsNull() && link.logs.replicationErrors == 1));
    point(Declared + 2);
    CHECK((link.Target().IsNull() && link.logs.replicationErrors == 2));
    // 이쪽에 없는 번호다.
    point(Declared + 3);
    CHECK((link.Target().IsNull() && link.logs.replicationErrors == 2));
    point(Declared + 2);
    CHECK((link.Target().IsNull() && link.logs.replicationErrors == 2));
    CHECK((link.logs.errors == 0 && link.logs.warnings == 0));
}

// 문의 복제를 켜고 끈다. 번호로 바뀐 필드와 문을 잇는 메시지는 어느 쪽이 먼저 올지 모른다.
TEST(NetPlacedLink_TurningReplicationOnKeepsTheTarget) {
    enum class Order : uint8 {
        Together,
        FieldFirst,
        DoorFirst
    };
    for (const Aim aim : {Aim::Door, Aim::DoorArm}) {
        for (const Order order : {Order::Together, Order::FieldFirst, Order::DoorFirst}) {
            SwitchLink link;
            RandomStream random(7);
            PointAt(link, aim);
            const ObjectHandle here = link.Target();
            for (uint32 round = 0; round < 2; ++round) {
                REQUIRE(link.server.SetReplicated(link.Door(Side::Server), true));
                if (order == Order::FieldFirst) {
                    link.sendsMessages = false;
                    link.Settle(3);
                    link.sendsMessages = true;
                } else if (order == Order::DoorFirst) {
                    link.loss = &random;
                    link.lossPercent = 100;
                    CHECK((link.Step() && link.Step()));
                    link.lossPercent = 0;
                    link.loss = nullptr;
                }

                link.Sync();
                CHECK(link.Remote(link.Door(Side::Server)) == link.Door(Side::Client));
                CHECK((link.Target() == here && link.Agrees()));
                REQUIRE(link.server.SetReplicated(link.Door(Side::Server), false));
                link.Sync();
                CHECK(!link.server.Has(link.Door(Side::Server)));
                CHECK((link.Target() == here && link.Agrees()));
            }

            CHECK(IsQuiet(link.logs));
        }
    }
}

// 부모와 부분은 번호로만 가리킨다. 문에 붙은 것은 월드 자리로 간다.
TEST(NetPlacedLink_ParentsAreNumbersOnly) {
    SwitchLink link;
    link.OpenAll();
    World& server = link.Server();
    const ObjectHandle door = link.Door(Side::Server);
    // 이쪽의 문은 다른 데 있다.
    MoveActor(link.Client(), link.Door(Side::Client), Vec3d(0.0, 0.0, 700.0));
    const ObjectHandle rider = link.Add(ObjectTypeIdOf<PlacedActor>());
    AttachActor(server, rider, ArmOf(server, door));
    MoveActor(server, rider, Vec3d(10.0, 0.0, 0.0));
    link.Sync();
    CHECK(PlacementOf(link.server, rider).parent.Handle().IsNull());
    CHECK(link.Matches(rider));

    // 문과 함께 놓인 것은 문이 번호를 받는 동안에만 문에 붙는다. 실행 중에 생긴 rider는 문의
    // 레벨이 없는 연결에도 가므로 언제나 월드 자리다.
    const ObjectHandle plain = link.Member(Side::Server, LevelPlain);
    AttachActor(server, plain, ArmOf(server, door));
    MoveActor(server, plain, Vec3d(0.0, 20.0, 0.0));
    link.Sync();
    CHECK(PlacementOf(link.server, plain).parent.Handle().IsNull());
    CHECK(link.Matches(plain));

    // 문의 복제를 켰다 끄는 패스에도 상대 값이 배치 참조와 섞이지 않는다.
    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(link.server.SetReplicated(door, true));
        link.Sync();
        CHECK((link.Matches(plain) && !PlacementOf(link.server, plain).parent.Handle().IsNull()));
        CHECK((link.Matches(rider) && PlacementOf(link.server, rider).parent.Handle().IsNull()));
        REQUIRE(link.server.SetReplicated(door, false));
        CHECK(link.Step());
        for (const ObjectHandle attached : {rider, plain}) {
            CHECK(IsNear(LocationOf(link.Client(), link.Remote(attached)),
                         LocationOf(server, attached), WorldTolerance));
        }

        link.Sync();
        CHECK((link.Matches(plain) && PlacementOf(link.server, plain).parent.Handle().IsNull()));
        CHECK((link.Matches(rider) && PlacementOf(link.server, rider).parent.Handle().IsNull()));
    }

    CHECK(IsQuiet(link.logs));
}

namespace {

constexpr SavedLink AllLinks[] = {{.field = "door"},
                                  {.field = "doors", .index = 1},
                                  {.field = "wire", .member = "target"},
#if ROCKS_WITH_EDITOR_DATA
                                  {.field = "wire", .member = "note"},
#endif
                                  {.field = "memo"}};

// 복제하지 않는 자리가 모두 문을 가리키는지다.
bool HasLocalLinks(SwitchLink& link) noexcept {
    const ObjectHandle door = link.Door(Side::Client);
    const PlacedSwitch& here = link.Get(Side::Client);
#if ROCKS_WITH_EDITOR_DATA
    if (here.wire.note.Handle() != door) {
        return false;
    }
#endif
    return !door.IsNull() && here.memo.Handle() == door;
}

} // namespace

// 서버의 게임이 지우거나 바꾼 참조를, 늦게 온 셀의 저장된 연결이 되살리지 않는다.
TEST(NetPlacedLink_ServerValuesWinOverSavedLinks) {
    for (const bool clears : {true, false}) {
        SwitchLink link;
        REQUIRE(!link.OpenNear(Side::Server, AllLinks).IsNull());
        REQUIRE(!link.OpenFar(Side::Server).IsNull());
        const ObjectHandle door = link.Door(Side::Server);
        PlacedSwitch& there = link.Get(Side::Server);
        CHECK((there.door.Handle() == door && there.doors[1].Handle() == door));
        CHECK((there.wire.target.Handle() == door && there.memo.Handle() == door));
        const ObjectHandle next = clears ? ObjectHandle{} : link.Member(Side::Server, LevelIdle);
        there.door = WeakObjectRef<Object>(next);
        there.doors[1] = WeakObjectRef<Object>(next);
        there.wire.target = WeakObjectRef<Object>(next);
        for (const StringView field :
             {StringView("door"), StringView("doors"), StringView("wire")}) {
            MarkField(link.Server(), link.Switch(Side::Server), field);
        }

        REQUIRE(!link.OpenNear(Side::Client, AllLinks).IsNull());
        link.Sync();
        CHECK((link.Agrees() && link.Get(Side::Client).memo.Handle().IsNull()));
        REQUIRE(!link.OpenFar(Side::Client).IsNull());
        // 셀이 온 프레임에도 옛 대상이 보이지 않는다.
        CHECK(link.Get(Side::Client).door.Handle().IsNull());
        CHECK(HasLocalLinks(link));
        link.Sync();
        CHECK((link.Agrees() && link.Target().IsNull() == clears && HasLocalLinks(link)));
        CHECK(IsQuiet(link.logs));
    }
}

// 연결이 채운 뒤에 서버의 값이 왔다. 채운 것은 게임의 쓰기가 아니다.
TEST(NetPlacedLink_SavedLinksAreFilledUntilTheServerSpeaks) {
    SwitchLink link;
    REQUIRE((!link.OpenNear(Side::Server).IsNull() && !link.OpenFar(Side::Server).IsNull()));
    REQUIRE(!link.OpenNear(Side::Client, AllLinks).IsNull());
    link.Sync(); // 스위치는 손대지 않은 것이라 받은 필드가 없다
    REQUIRE(!link.OpenFar(Side::Client).IsNull());
    const ObjectHandle here = link.Door(Side::Client);
    CHECK((link.Target() == here && link.Get(Side::Client).doors[1].Handle() == here));
    CHECK((link.Get(Side::Client).wire.target.Handle() == here && HasLocalLinks(link)));
    link.Sync();
    CHECK((link.Target() == here && IsQuiet(link.logs)));
    link.Point(link.Member(Side::Server, LevelIdle));
    link.Sync();
    CHECK((link.Target() == link.Member(Side::Client, LevelIdle) && HasLocalLinks(link)));
    CHECK(IsQuiet(link.logs));

    // 문의 셀을 다시 올려도 받은 필드는 서버의 것이다. 손댄 객체는 전체가 오므로 서버가 말하지 않던
    // 자리도 이제 서버의 null이다. 복제하지 않는 필드만 새 문을 가리킨다.
    REQUIRE(link.Client().DestroyLevel(link.Client().GetActorLevel(here).Value()));
    link.Sync();
    REQUIRE(!link.OpenFar(Side::Client).IsNull());
    link.Sync();
    CHECK((link.Target() == link.Member(Side::Client, LevelIdle) && HasLocalLinks(link)));
    CHECK((link.Get(Side::Client).doors[1].Handle().IsNull() && link.Agrees()));
    CHECK(IsQuiet(link.logs));
}

// 서버의 연결이 채운 자리를 게임이 곧바로 비우면 저장된 null과 같아 보인다. 그래도 보내야 한다.
// 클라이언트의 연결은 채운 채로 있다.
TEST(NetPlacedLink_LinksFilledAndClearedAreSent) {
    enum class When : uint8 {
        BeforeTheSwitchLoads, // 문이 먼저 있어 편입하며 채운다
        SamePass,             // 스위치를 등록한 패스보다 앞이다
        Later,                // 스위치가 손대지 않은 것으로 판정된 뒤다
    };
    for (const When when : {When::BeforeTheSwitchLoads, When::SamePass, When::Later}) {
        for (const bool clears : {true, false}) {
            SwitchLink link;
            if (when == When::BeforeTheSwitchLoads) {
                REQUIRE(!link.OpenFar(Side::Server).IsNull());
            }

            REQUIRE(!link.OpenNear(Side::Server, AllLinks).IsNull());
            REQUIRE((!link.OpenNear(Side::Client, AllLinks).IsNull() &&
                     !link.OpenFar(Side::Client).IsNull()));
            const ObjectHandle there = link.Switch(Side::Server);
            if (when == When::Later) {
                link.Sync();
                CHECK(link.server.Server().TouchOf(link.server.Find(there)) == NetTouch::None);
            }

            if (when != When::BeforeTheSwitchLoads) {
                REQUIRE(!link.OpenFar(Side::Server).IsNull());
            }

            PlacedSwitch& value = link.Get(Side::Server);
            CHECK(value.door.Handle() == link.Door(Side::Server));
            if (clears) {
                value.door = WeakObjectRef<Object>{};
                value.doors[1] = WeakObjectRef<Object>{};
                value.wire.target = WeakObjectRef<Object>{};
                for (const StringView field :
                     {StringView("door"), StringView("doors"), StringView("wire")}) {
                    MarkField(link.Server(), there, field);
                }
            }

            link.Sync();
            CHECK(link.server.Server().TouchOf(link.server.Find(there)) == NetTouch::Linked);
            CHECK((link.Target().IsNull() == clears && link.Agrees()));
            CHECK((HasLocalLinks(link) && IsQuiet(link.logs)));
        }
    }
}

// 복제하지 않는 자리만 채운 객체는 저장된 그대로다.
TEST(NetPlacedLink_LocalLinksDoNotTouch) {
    constexpr SavedLink memo[] = {{.field = "memo"}};
    for (const bool farFirst : {true, false}) {
        SwitchLink link;
        if (farFirst) {
            REQUIRE(!link.OpenFar(Side::Server).IsNull());
        }

        REQUIRE(!link.OpenNear(Side::Server, memo).IsNull());
        link.Sync();
        if (!farFirst) {
            REQUIRE(!link.OpenFar(Side::Server).IsNull());
        }

        REQUIRE(
            (!link.OpenNear(Side::Client, memo).IsNull() && !link.OpenFar(Side::Client).IsNull()));
        link.Sync();
        const ObjectHandle there = link.Switch(Side::Server);
        CHECK(link.Get(Side::Server).memo.Handle() == link.Door(Side::Server));
        CHECK(link.Get(Side::Client).memo.Handle() == link.Door(Side::Client));
        CHECK(link.server.Server().TouchOf(link.server.Find(there)) == NetTouch::None);
        CHECK((link.Agrees() && IsQuiet(link.logs)));
    }
}

// 대상 셀이 먼저 올라와 있던 서버다. 등록할 때 담은 값은 null이고 그 뒤에 연결이 채웠으므로, 손댄
// 것으로 쳐서 전체를 보낸다. 어느 차례로 올려도 끝은 같다.
TEST(NetPlacedLink_TargetsLoadedFirstAreSent) {
    for (const bool nearFirst : {true, false}) {
        SwitchLink link;
        REQUIRE(!link.OpenFar(Side::Server).IsNull());
        REQUIRE(!link.OpenNear(Side::Server, AllLinks).IsNull());
        for (const bool near : {nearFirst, !nearFirst}) {
            REQUIRE(!(near ? link.OpenNear(Side::Client, AllLinks) : link.OpenFar(Side::Client))
                         .IsNull());
            link.Sync();
        }

        CHECK((link.Agrees() && link.Target() == link.Door(Side::Client)));
        CHECK((link.Get(Side::Client).wire.target.Handle() == link.Door(Side::Client)));
        CHECK((HasLocalLinks(link) && IsQuiet(link.logs)));
    }
}

// 연결이 채운 것을 듣는 게임이 그 안에서 쓴 것은 게임의 쓰기다.
TEST(NetPlacedLink_GameWritesInsideTheNoticeAreReported) {
    enum class Write : uint8 {
        None,
        OtherField,
        SameField,
    };
    for (const Write write : {Write::None, Write::OtherField, Write::SameField}) {
        SwitchLink link;
        REQUIRE(!link.OpenNear(Side::Server).IsNull());
        REQUIRE(!link.OpenNear(Side::Client, AllLinks).IsNull());
        link.Sync();
        World& world = link.Client();
        const ObjectHandle here = link.Switch(Side::Client);
        Guid door{};
        for (const FieldSchema& field : TypeOf<PlacedSwitch>().fields) {
            if (StringView(field.name.Data(), field.name.Size()) == StringView("door")) {
                door = field.id;
            }
        }

        uint32 heard = 0;
        auto subscribed = world.Objects().TrySubscribe(
            world.Access(), here, NotifyTarget{door},
            FieldChangeDelegate::CreateLambda([&](ObjectHandle, Guid) noexcept {
                ++heard;
                if (heard == 1 && write != Write::None) {
                    MarkField(world, here, write == Write::SameField ? "door" : "count");
                }
            }));
        REQUIRE(subscribed);
        REQUIRE(!link.OpenFar(Side::Client).IsNull());
        CHECK((heard == 1 && link.Target() == link.Door(Side::Client)));
        CHECK(link.logs.replicationWarnings == (write == Write::None ? 0u : 1u));
        CHECK(world.Objects().Unsubscribe(world.Access(), subscribed.Value()));
        CHECK((link.logs.errors == 0 && link.logs.replicationErrors == 0));
    }
}

// 서버가 놓은 뒤에 대상의 셀이 올라온다. 서버가 비운 자리는 비어 있고, 서버도 그 문을 가리키던
// 자리는 채워진다.
TEST(NetPlacedLink_ReleasedObjectsKeepWhatTheServerSaid) {
    SwitchLink link;
    REQUIRE(!link.OpenNear(Side::Server, AllLinks).IsNull());
    REQUIRE(!link.OpenFar(Side::Server).IsNull());
    REQUIRE(!link.OpenNear(Side::Client, AllLinks).IsNull());
    link.Point(ObjectHandle{});
    link.Sync();
    const ObjectHandle there = link.Switch(Side::Server);
    REQUIRE(link.server.SetReplicated(there, false));
    link.Sync();
    CHECK(!link.Client().IsActorHeldByServer(link.Switch(Side::Client)));
    REQUIRE(!link.OpenFar(Side::Client).IsNull());
    link.Sync();
    const PlacedSwitch& here = link.Get(Side::Client);
    const ObjectHandle door = link.Door(Side::Client);
    CHECK((here.door.Handle().IsNull() && here.doors[1].Handle() == door));
    CHECK((here.wire.target.Handle() == door && HasLocalLinks(link) && IsQuiet(link.logs)));
}

// 채우는 도중 메모리가 없어도, 채운 것은 알리고 나머지는 다음 프레임에 이어서 한다.
TEST(NetPlacedLink_LinksCutShortAreFinishedLater) {
    for (const Side side : Sides) {
        bool reached = true;
        uint32 failures = 0;
        for (uint64 attempt = 1; reached; ++attempt) {
            REQUIRE(attempt < 200);
            SwitchLink link;
            REQUIRE(!link.OpenNear(Side::Server, AllLinks).IsNull());
            REQUIRE(!link.OpenNear(Side::Client, AllLinks).IsNull());
            link.Sync();
            if (side == Side::Server) {
                REQUIRE(!link.OpenFar(Side::Client).IsNull());
            } else {
                REQUIRE(!link.OpenFar(Side::Server).IsNull());
            }

            const ObjectHandle far = link.AdoptFar(side);
            rocks::test::NFailAllocator& memory =
                side == Side::Server ? link.server.objects : link.client.objects;
            memory.FailOnAttempt(attempt);
            const auto linked = link.In(side).AdoptEntityLinks(far);
            reached = memory.Attempts() >= attempt;
            memory.DisableFailure();
            failures += linked ? 0u : 1u;
            REQUIRE(link.In(side).NotifyLevelAdoptionFinished(far));
            link.Sync();
            const PlacedSwitch& there = link.Get(Side::Server);
            const ObjectHandle door = link.Door(Side::Server);
            CHECK((there.door.Handle() == door && there.doors[1].Handle() == door));
            CHECK((there.wire.target.Handle() == door && there.memo.Handle() == door));
            CHECK((link.Agrees() && link.Target() == link.Door(Side::Client)));
            CHECK((HasLocalLinks(link) && IsQuiet(link.logs)));
        }

        CHECK(failures != 0);
    }
}

} // namespace rocks::net::test::net_placed_link_tests_file

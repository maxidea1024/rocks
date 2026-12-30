#include "WorldEntityLinkStartTestSupport.h"

#include <Base/InitializerList.h>
#include <WorldTestFixtures/ReplicatedActorFixture.generated.h>

// 다른 Actor가 Entity ID를 쥐고 있어 새 ID로 온 Actor를 연결이 찾는 시험이다
// (ActorAdoptOptions::standsFor. Docs/Design/EngineRuntime 44.15절).
namespace rocks::world_entity_link_stand_in_tests_file {

using namespace world_entity_link_start;
using world_fixture::ReplicatedComponent;

// 대신하는 것이 있는 동안 연결은 그것만 찾는다. 앞서 이어진 것도, 뒤에 온 것도 같다. 대신하는 것이
// 없어지면 쥐고 있는 것으로 돌아가지 않고 비운다.
TEST(WorldEntityLinks_StandInsTakeTheLinks) {
    StartScene scene;
    World& world = *scene.world;
    const ObjectHandle hidden = scene.StartTarget();
    scene.AddStartedSwitches(1);
    CHECK((scene.DoorOf(0) == hidden && world.EntityStandInCount() == 0));

    auto standIn = scene.TryAddStandIn();
    REQUIRE((standIn && world.EntityStandInCount() == 1));
    // 옮기는 것은 시작을 마칠 때다. 그 사이에 온 것도 같다.
    CHECK(scene.DoorOf(0) == hidden);
    scene.AddSwitch();
    CHECK(scene.DoorOf(1) == hidden);
    REQUIRE(world.FinishSpawning(standIn.Value()));
    CHECK(scene.AllPointTo(2, standIn.Value()));
    CHECK((scene.watches[0].calls == 1 && scene.watches[1].calls == 0));
    // 다른 찾기는 그대로다.
    CHECK(world.FindActorByEntityId(TargetId) == hidden);
    CHECK(world.GetEntityId(standIn.Value()) != TargetId);
    REQUIRE(world.FinishSpawning(scene.switches[1]));

    scene.Destroy(standIn.Value());
    CHECK((scene.AllPointTo(2, {}) && world.EntityStandInCount() == 1));
    scene.AddSwitch();
    CHECK((scene.DoorOf(2).IsNull() && world.EntityLinkCount() == 3));

    const ObjectHandle second = scene.StartStandIn();
    CHECK((scene.AllPointTo(3, second) && world.EntityStandInCount() == 1));
    CHECK((scene.watches[0].calls == 2 && scene.watches[1].calls == 1));
    // 쥐고 있던 것이 없어져도 대신하는 것을 가리킨다.
    scene.Destroy(hidden);
    CHECK((scene.AllPointTo(3, second) && world.EntityStandInCount() == 1));
    CHECK(scene.watches[0].calls == 2);
    // 앞의 것이 남은 채 다시 대신하면 뒤의 것이 이긴다.
    const ObjectHandle third = scene.StartStandIn();
    CHECK((scene.AllPointTo(3, third) && world.EntityStandInCount() == 1));
    scene.Destroy(second);
    CHECK(scene.AllPointTo(3, third));
    scene.Destroy(third);
    CHECK((scene.AllPointTo(3, {}) && world.EntityStandInCount() == 0));
    CHECK(world.EntityLinkCount() == 3);
}

// 그 ID로 새로 온 것이 있으면 대신하기를 그친다. 그것이 없어져도 돌아오지 않는다. 그때 연결이
// 있었는지는 상관없다.
TEST(WorldEntityLinks_StandInsYieldToTheRealOne) {
    for (const usize early : {0u, 2u}) {
        StartScene scene;
        World& world = *scene.world;
        const ObjectHandle hidden = scene.StartTarget();
        const ObjectHandle standIn = scene.StartStandIn();
        scene.AddStartedSwitches(early);
        CHECK(scene.AllPointTo(early, standIn));
        scene.Destroy(hidden);
        const ObjectHandle real = scene.StartTarget();
        CHECK((scene.AllPointTo(early, real) && world.EntityStandInCount() == 0));
        scene.Destroy(real);
        REQUIRE(scene.IsLive(standIn));
        scene.AddSwitch();
        CHECK(scene.AllPointTo(early + 1, {}));
        const ObjectHandle again = scene.StartTarget();
        CHECK(scene.AllPointTo(early + 1, again));
    }
}

// 게임이 쓴 자리는 대신하는 것이 와도 그대로다. 대신하는 것이 있는 동안 게임이 비웠으면 그것이
// 없어진 뒤에도 다시 채우지 않는다.
TEST(WorldEntityLinks_StandInsLeaveGameValues) {
    StartScene scene;
    World& world = *scene.world;
    (void)scene.StartTarget();
    scene.AddStartedSwitches(3);
    scene.PointDoor(0, scene.switches[1]);
    const ObjectHandle first = scene.StartStandIn();
    CHECK((scene.DoorOf(0) == scene.switches[1] && world.EntityLinkCount() == 2));
    CHECK((scene.DoorOf(1) == first && scene.DoorOf(2) == first));
    scene.PointDoor(1, {});
    scene.Destroy(first);
    CHECK(world.EntityLinkCount() == 1);
    const ObjectHandle second = scene.StartStandIn();
    CHECK((scene.DoorOf(0) == scene.switches[1] && scene.DoorOf(1).IsNull()));
    CHECK(scene.DoorOf(2) == second);
}

// 편집기가 어느 쪽을 다시 만들어도 관계가 이어진다. 다시 만들지 못한 것은 없어진 것과 같다.
TEST(WorldEntityLinks_StandInsAreRegenerated) {
    StartScene scene;
    World& world = *scene.world;
    ObjectHandle hidden = scene.StartTarget();
    ObjectHandle standIn = scene.StartStandIn();
    scene.AddStartedSwitches(2);
    standIn = Regenerate(scene, standIn, true);
    REQUIRE(!standIn.IsNull());
    CHECK((scene.AllPointTo(2, standIn) && world.EntityStandInCount() == 1));
    hidden = Regenerate(scene, hidden, true);
    REQUIRE((!hidden.IsNull() && world.FindActorByEntityId(TargetId) == hidden));
    CHECK((scene.AllPointTo(2, standIn) && world.EntityStandInCount() == 1));
    scene.Destroy(standIn);
    CHECK((scene.AllPointTo(2, {}) && world.EntityStandInCount() == 1));

    standIn = scene.StartStandIn();
    CHECK(Regenerate(scene, standIn, false).IsNull());
    CHECK((scene.AllPointTo(2, {}) && world.EntityStandInCount() == 1));
    CHECK(Regenerate(scene, hidden, false).IsNull());
    CHECK((world.EntityStandInCount() == 0 && world.EntityLinkCount() == 2));
    const ObjectHandle real = scene.StartTarget();
    CHECK(scene.AllPointTo(2, real));
}

// 옛것과 새것을 한 묶음으로 다시 만들고, 그 가운데 일부를 버려도 남은 것의 관계는 그대로다.
TEST(WorldEntityLinks_StandInsAreRegeneratedTogether) {
    for (uint32 lost = 0; lost < 8; ++lost) {
        StartScene scene;
        World& world = *scene.world;
        ObjectHandle actors[3];
        actors[0] = scene.StartTarget();
        actors[1] = scene.StartStandIn();
        SpawnParams params;
        params.level = world.PersistentLevel();
        auto other = world.SpawnActor<PrefabHookActor>(params);
        REQUIRE(other);
        actors[2] = other.Value();
        scene.AddStartedSwitches(2);
        REQUIRE(scene.AllPointTo(2, actors[1]));
        RegenerateAll(scene, actors, lost);
        const bool hidden = (lost & 1u) == 0;
        const bool standIn = (lost & 2u) == 0;
        const ObjectHandle expected = standIn ? actors[1] : ObjectHandle{};
        CHECK(world.EntityStandInCount() == (hidden || standIn ? 1u : 0u));
        CHECK(scene.AllPointTo(2, expected));
        // 뒤에 온 것도 같다.
        scene.AddStartedSwitches(1);
        CHECK(scene.AllPointTo(3, expected));
        if (standIn) {
            scene.Destroy(actors[1]);
        }

        CHECK(scene.AllPointTo(3, {}));
        if (hidden) {
            scene.Destroy(actors[0]);
        }

        CHECK(world.EntityStandInCount() == 0);
        const ObjectHandle real = scene.StartTarget();
        CHECK(scene.AllPointTo(3, real));
    }
}

// 다음 것이 시작하기 전에 앞의 것이 없어져도, 그 사이에 게임이 비운 자리는 다시 채우지 않는다.
TEST(WorldEntityLinks_StandInsOverlap) {
    StartScene scene;
    World& world = *scene.world;
    (void)scene.StartTarget();
    scene.AddStartedSwitches(2);
    const ObjectHandle first = scene.StartStandIn();
    REQUIRE(scene.AllPointTo(2, first));
    scene.PointDoor(0, {});
    auto second = scene.TryAddStandIn();
    REQUIRE(second);
    CHECK(scene.DoorOf(1) == first);
    scene.Destroy(first);
    CHECK((scene.AllPointTo(2, {}) && world.EntityLinkCount() == 1));
    REQUIRE(world.FinishSpawning(second.Value()));
    CHECK((scene.DoorOf(0).IsNull() && scene.DoorOf(1) == second.Value()));
    CHECK(world.EntityStandInCount() == 1);
}

// 어느 쪽의 Level이 내려가도 칸이 남지 않는다.
TEST(WorldEntityLinks_StandInsEndWithTheirLevels) {
    for (const bool hiddenLast : {true, false}) {
        StartScene scene;
        World& world = *scene.world;
        const ObjectHandle hidden = scene.StartTarget();
        ActorAdoptOptions options;
        options.level = scene.near;
        (void)scene.StartStandIn(options);
        if (!hiddenLast) {
            scene.Destroy(hidden);
        }

        REQUIRE((world.DestroyLevel(scene.near) && world.Settle()));
        CHECK(world.EntityStandInCount() == (hiddenLast ? 1 : 0));
        if (hiddenLast) {
            scene.Destroy(hidden);
        }

        CHECK(world.EntityStandInCount() == 0);
    }
}

// 시작하지 못한 것은 대신하지 못한다. 앞서 이어진 것은 바뀌지 않는다.
TEST(WorldEntityLinks_StandInsThatDoNotStart) {
    StartScene scene;
    World& world = *scene.world;
    const ObjectHandle hidden = scene.StartTarget();
    scene.AddStartedSwitches(1);
    PrefabHookActor::SetAwakeHook(
        [](PrefabHookActor& actor, void*) noexcept { actor.failAwake = true; }, nullptr);
    auto lost = scene.TryAddStandIn();
    REQUIRE(lost);
    CHECK(!world.FinishSpawning(lost.Value()));
    REQUIRE(world.Settle());
    PrefabHookActor::SetAwakeHook(nullptr, nullptr);
    CHECK((scene.DoorOf(0) == hidden && scene.watches[0].calls == 0));
    // 뒤에 온 것도 같은 답을 받는다.
    scene.AddStartedSwitches(1);
    CHECK((scene.DoorOf(1) == hidden && world.EntityStandInCount() == 0));
    const ObjectHandle next = scene.StartStandIn();
    CHECK((scene.AllPointTo(2, next) && scene.watches[0].calls == 1));

    // 앞에 대신하던 것이 있으면 그것이 계속 대신한다.
    PrefabHookActor::SetAwakeHook(
        [](PrefabHookActor& actor, void*) noexcept { actor.failAwake = true; }, nullptr);
    lost = scene.TryAddStandIn();
    REQUIRE(lost);
    CHECK(!world.FinishSpawning(lost.Value()));
    REQUIRE(world.Settle());
    PrefabHookActor::SetAwakeHook(nullptr, nullptr);
    scene.AddStartedSwitches(1);
    CHECK(scene.AllPointTo(3, next));
    scene.Destroy(next);
    scene.Destroy(hidden);
    CHECK((scene.AllPointTo(3, {}) && world.EntityStandInCount() == 0));
}

// 맞지 않는 인자는 거절하고 남기는 것이 없다. 빈 값은 대신하지 않는다.
TEST(WorldEntityLinks_StandInArguments) {
    const Guid two[] = {TargetId, Guid{0x574c5354ull, 2}};
    {
        StartScene scene;
        ActorAdoptOptions options;
        options.standsFor = two;
        CHECK(scene.TryAddStandIn(options).Error() == ErrorCode::InvalidArgument);
        const Guid none{};
        options.standsFor = Span<const Guid>(&none, 1);
        CHECK(!scene.StartStandIn(options).IsNull());
        CHECK(scene.world->EntityStandInCount() == 0);
        scene.AddSwitch();
        CHECK(scene.DoorOf(0).IsNull());
    }

    // 같은 ID를 둘이 대신하거나, 묶음의 다른 것이 그 ID를 받는다.
    for (const bool twice : {true, false}) {
        StartScene scene;
        RootRef<Object> held[2];
        scene.Make(ObjectTypeIdOf<PrefabHookActor>(), held[0]);
        scene.Make(ObjectTypeIdOf<PrefabHookActor>(), held[1]);
        const Guid ids[] = {Guid{0x574c5354ull, 300}, twice ? Guid{0x574c5354ull, 301} : TargetId};
        const Guid wanted[] = {TargetId, twice ? TargetId : Guid{}};
        ActorAdoptGroup group;
        group.actorCount = 2;
        ActorAdoptOptions options;
        options.entityIds = ids;
        options.standsFor = wanted;
        options.groups = Span<const ActorAdoptGroup>(&group, 1);
        CHECK(scene.world->AdoptActors(held, options).Error() == ErrorCode::InvalidArgument);
        CHECK(scene.world->EntityStandInCount() == 0);
    }

    StartScene scene(WorldKind::Editor);
    ActorAdoptOptions options;
    options.list = ActorAdoptList::Placed;
    CHECK(scene.TryAddStandIn(options).Error() == ErrorCode::InvalidArgument);
    CHECK(scene.world->EntityStandInCount() == 0);
}

// 어느 할당이 실패해도 앞의 연결이 그대로이고, 다시 하면 된다.
TEST(WorldEntityLinks_StandInAllocationFailures) {
    StartScene scene;
    World& world = *scene.world;
    const ObjectHandle hidden = scene.StartTarget();
    scene.AddStartedSwitches(2);
    bool succeeded = false;
    uint32 failures = 0;
    for (uint64 attempt = 1; attempt < 1000 && !succeeded; ++attempt) {
        const ObjectHandle before = scene.DoorOf(0);
        auto made = scene.TryAddStandIn({}, attempt);
        succeeded = scene.failing.Attempts() < attempt;
        scene.failing.DisableFailure();
        if (!made) {
            ++failures;
            CHECK(made.Error() == ErrorCode::OutOfMemory);
            REQUIRE(world.Settle());
            CHECK((scene.AllPointTo(2, before) && world.EntityLinkCount() == 2));
            // 빈 칸은 답을 바꾸지 않는다.
            scene.AddSwitch();
            CHECK(scene.DoorOf(2) == before);
            scene.Destroy(scene.switches[2]);
            --scene.count;
            continue;
        }

        REQUIRE(world.FinishSpawning(made.Value()));
        CHECK(scene.AllPointTo(2, made.Value()));
    }

    CHECK((succeeded && failures > 3 && world.EntityStandInCount() == 1));
    scene.Destroy(scene.DoorOf(0));
    scene.Destroy(hidden);
    CHECK((scene.AllPointTo(2, {}) && world.EntityStandInCount() == 0));
}

// 새것이 시작하기 전에 옛것의 Level을 다시 훑어도, 옛것을 그 ID로 새로 온 것으로 보지 않는다.
TEST(WorldEntityLinks_StandInsWaitThroughResumedLevels) {
    for (const bool replaces : {false, true}) {
        StartScene scene;
        World& world = *scene.world;
        scene.AddStartedSwitches(2);
        ObjectHandle hidden;
        {
            // 옛것과 같은 Level에 밀린 연결을 남긴다.
            auto pin = world.Objects().PinForEncode(world.Access(), scene.switches[0]);
            REQUIRE(pin);
            hidden = scene.StartTarget(scene.near);
        }

        const ObjectHandle before = replaces ? scene.StartStandIn() : hidden;
        if (replaces) {
            auto pin = world.Objects().PinForEncode(world.Access(), scene.switches[0]);
            REQUIRE(pin);
            scene.Destroy(before);
            CHECK(!scene.StartStandIn().IsNull());
        }

        auto next = scene.TryAddStandIn();
        REQUIRE(next);
        REQUIRE(world.Tick(1.0 / 60.0));
        CHECK((scene.DoorOf(0) == scene.DoorOf(1) && scene.DoorOf(0) != next.Value()));
        CHECK((replaces || scene.DoorOf(0) == hidden));
        REQUIRE(world.FinishSpawning(next.Value()));
        CHECK((scene.AllPointTo(2, next.Value()) && world.EntityStandInCount() == 1));
    }
}

// 진짜가 시작하기 전에 그것을 대신할 것이 왔으면, 진짜는 앞의 것만 그치게 한다.
TEST(WorldEntityLinks_StandInsOfUnstartedHolders) {
    StartScene scene;
    World& world = *scene.world;
    const ObjectHandle hidden = scene.StartTarget();
    scene.AddStartedSwitches(2);
    const ObjectHandle first = scene.StartStandIn();
    scene.Destroy(hidden);
    const ObjectHandle real = scene.AddTarget();
    auto second = scene.TryAddStandIn();
    REQUIRE(second);
    CHECK(scene.AllPointTo(2, first));
    REQUIRE(world.FinishSpawning(real));
    CHECK(scene.AllPointTo(2, real));
    REQUIRE(world.FinishSpawning(second.Value()));
    CHECK(scene.AllPointTo(2, second.Value()));
}

// 새것이 올 때 잡혀 있던 스위치도 다음 Tick에 옮긴다. 그 전에 새것이 없어졌으면
// 비운다.
TEST(WorldEntityLinks_BusyReferrersFollowStandIns) {
    for (const bool lost : {false, true}) {
        StartScene scene;
        World& world = *scene.world;
        const ObjectHandle hidden = scene.StartTarget();
        scene.AddStartedSwitches(2);
        ObjectHandle standIn;
        {
            auto pin = world.Objects().PinForEncode(world.Access(), scene.switches[0]);
            REQUIRE(pin);
            standIn = scene.StartStandIn();
            CHECK((scene.DoorOf(0) == hidden && scene.DoorOf(1) == standIn));
            if (lost) {
                scene.Destroy(standIn);
            }
        }

        REQUIRE(world.Tick(1.0 / 60.0));
        CHECK(scene.AllPointTo(2, lost ? ObjectHandle{} : standIn));
        const ObjectHandle next = scene.StartStandIn();
        CHECK((scene.AllPointTo(2, next) && world.EntityLinkCount() == 2));
    }
}

// 깨어나는 동안 대상이 시작하면 채우고 알린다. 먼저 깨어난 쪽은 빈 값을 이미 읽었다.
TEST(WorldEntityLinks_ArrivalsDuringTheAwakeAreTold) {
    StartScene scene;
    World& world = *scene.world;
    scene.AddSwitch();
    REQUIRE(world.AddComponent<ReplicatedComponent>(scene.switches[0]));
    ReplicatedComponent::SetStartHook(
        [](ReplicatedComponent&, bool awake, void* user) noexcept {
            auto& self = *static_cast<StartScene*>(user);
            if (awake) {
                CHECK(self.DoorOf(0).IsNull());
                CHECK(self.DoorOf(0) != self.StartTarget());
            }

            return Result<void>::Success();
        },
        &scene);
    const auto finished = world.FinishSpawning(scene.switches[0]);
    ReplicatedComponent::SetStartHook(nullptr, nullptr);
    REQUIRE((finished && scene.IsLive(scene.target)));
    CHECK((scene.DoorOf(0) == scene.target && scene.watches[0].calls == 1));
}

} // namespace rocks::world_entity_link_stand_in_tests_file

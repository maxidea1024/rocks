#include "WorldEntityLinkStartTestSupport.h"

#include <Base/InitializerList.h>

// 편입할 때 넘긴 연결이 실행 중에 오가는 대상을 따르는 시험이다(Docs/Design/EngineRuntime 44.15절).
// 대상이 시작에 실패하거나, 통지를 받은 쪽이 World를 바꾸거나, 재생성되는 경우를 본다.
namespace rocks::world_entity_link_start_tests_file {

using namespace world_entity_link_start;

// 대상이 시작을 마칠 때 채우고 알린다. 아직 시작하지 않은 스위치에는 채우기만 한다.
TEST(WorldEntityLinks_ArrivalsAreToldAfterTheStart) {
    StartScene scene;
    World& world = *scene.world;
    scene.AddSwitch();
    scene.AddSwitch();
    REQUIRE(world.FinishSpawning(scene.switches[0]));
    const ObjectHandle first = scene.AddTarget();
    PrefabHookActor::SetAwakeHook(
        [](PrefabHookActor&, void* user) noexcept {
            auto& self = *static_cast<StartScene*>(user);
            CHECK((self.DoorOf(0).IsNull() && self.DoorOf(1).IsNull()));
        },
        &scene);
    CHECK(scene.DoorOf(0).IsNull());
    REQUIRE(world.FinishSpawning(first));
    CHECK((scene.DoorOf(0) == first && scene.DoorOf(1) == first));
    CHECK((scene.watches[0].calls == 1 && scene.watches[1].calls == 0));

    // 시작한 뒤에는 둘 다 알린다. 없어진 것은 알리지 않는다.
    REQUIRE(world.FinishSpawning(scene.switches[1]));
    scene.Destroy(first);
    CHECK((scene.DoorOf(0).IsNull() && scene.watches[0].calls == 1));
    const ObjectHandle second = scene.StartTarget();
    CHECK((scene.DoorOf(0) == second && scene.DoorOf(1) == second));
    CHECK((scene.watches[0].calls == 2 && scene.watches[1].calls == 1));

    // 이미 있는 대상이면 편입하면서 채운다.
    scene.AddSwitch();
    CHECK((scene.DoorOf(2) == second && scene.watches[2].calls == 0));
    CHECK(world.EntityLinkCount() == 3);
}

// 시작하다 실패하거나 스스로 없어진 대상은 가리키지 않는다. 연결은 남아 다음 것으로 채운다.
TEST(WorldEntityLinks_TargetsThatDoNotStart) {
    for (const bool fails : {true, false}) {
        StartScene scene;
        World& world = *scene.world;
        scene.AddStartedSwitches(2);
        PrefabHookActor::SetAwakeHook(
            [](PrefabHookActor& actor, void* user) noexcept {
                if (user != nullptr) {
                    CHECK(static_cast<World*>(user)->DestroyActor(actor.Handle()));
                } else {
                    actor.failAwake = true;
                }
            },
            fails ? nullptr : &world);
        for (uint32 round = 0; round < 3; ++round) {
            const ObjectHandle lost = scene.AddTarget();
            CHECK((world.FinishSpawning(lost).IsOk() || fails));
            CHECK((!scene.IsLive(lost) && scene.DoorOf(0).IsNull() && scene.DoorOf(1).IsNull()));
            CHECK((scene.watches[0].calls == 0 && world.EntityLinkCount() == 2));
            REQUIRE(world.Settle());
        }

        PrefabHookActor::SetAwakeHook(nullptr, nullptr);
        const ObjectHandle target = scene.StartTarget();
        CHECK((scene.DoorOf(0) == target && scene.DoorOf(1) == target));
        CHECK((scene.watches[0].calls == 1 && scene.watches[1].calls == 1));
    }
}

// 통지를 받은 쪽이 자기, 옆의 스위치, 대상, Level을 없애거나 연결을 더해도 남은 것은 모두 알림을
// 받고 표가 어긋나지 않는다.
TEST(WorldEntityLinks_SubscribersMayChangeTheWorld) {
    using Act = void (*)(StartScene& scene, usize index) noexcept;
    constexpr Act Acts[] = {
        [](StartScene& scene, usize index) noexcept {
            CHECK(scene.world->DestroyActor(scene.switches[index]));
        },
        [](StartScene& scene, usize index) noexcept {
            CHECK(scene.world->DestroyActor(scene.switches[(index + 1) % 3]));
        },
        [](StartScene& scene, usize) noexcept { CHECK(scene.world->DestroyActor(scene.target)); },
        [](StartScene& scene, usize) noexcept { CHECK(scene.world->DestroyLevel(scene.near)); },
        [](StartScene& scene, usize) noexcept { scene.AddSwitch(); },
    };
    for (usize kind = 0; kind < 5; ++kind) {
        for (usize who = 0; who < 3; ++who) {
            StartScene scene;
            World& world = *scene.world;
            scene.AddStartedSwitches(3);
            scene.watches[who].act = Acts[kind];
            const ObjectHandle first = scene.AddTarget();
            CHECK(world.FinishSpawning(first));
            REQUIRE(world.Settle());
            for (usize index = 0; index < 3; ++index) {
                // 통지 앞에 없어진 것만 빠질 수 있다.
                CHECK((scene.watches[index].calls == 1 || kind == 1 || kind == 3));
                if (scene.IsLive(scene.switches[index])) {
                    CHECK(scene.watches[index].calls == 1);
                    CHECK(scene.DoorOf(index) == (kind == 2 ? ObjectHandle{} : first));
                }
            }

            const usize links = kind < 2 ? 2 : kind == 2 ? 3 : kind == 3 ? 0 : 4;
            CHECK(world.EntityLinkCount() == links);
            scene.watches[who].act = nullptr;
            if (kind != 2) {
                scene.Destroy(first);
            }

            const ObjectHandle second = scene.StartTarget();
            REQUIRE(world.Settle());
            usize live = 0;
            for (usize index = 0; index < scene.count; ++index) {
                if (scene.IsLive(scene.switches[index])) {
                    ++live;
                    CHECK(scene.DoorOf(index) == second);
                }
            }

            CHECK((live == links && world.EntityLinkCount() == links));
        }
    }
}

// 대상이 왔을 때 잡혀 있던 스위치는 다음 Tick에 채우고 그때 알린다. 옆의 것은 기다리지 않는다.
TEST(WorldEntityLinks_BusyReferrersCatchUp) {
    StartScene scene;
    World& world = *scene.world;
    scene.AddStartedSwitches(2);
    ObjectHandle target;
    {
        auto pin = world.Objects().PinForEncode(world.Access(), scene.switches[0]);
        REQUIRE(pin);
        target = scene.StartTarget();
        CHECK((scene.DoorOf(0).IsNull() && scene.DoorOf(1) == target));
        CHECK((scene.watches[0].calls == 0 && scene.watches[1].calls == 1));
    }

    REQUIRE(world.Tick(1.0 / 60.0));
    CHECK((scene.DoorOf(0) == target && scene.DoorOf(1) == target));
    CHECK((scene.watches[0].calls == 1 && scene.watches[1].calls == 1));

    // 잡혀 있는 동안 대상이 다시 없어졌으면 채울 것이 없다.
    scene.Destroy(target);
    {
        auto pin = world.Objects().PinForEncode(world.Access(), scene.switches[0]);
        REQUIRE(pin);
        target = scene.StartTarget();
        REQUIRE(world.DestroyActor(target));
    }

    REQUIRE((world.Settle() && world.Tick(1.0 / 60.0)));
    CHECK((scene.DoorOf(0).IsNull() && scene.watches[0].calls == 1));
    target = scene.StartTarget();
    CHECK((scene.DoorOf(0) == target && scene.watches[0].calls == 2));
}

// 편집기가 다시 만든 Actor도 이어진다. 다시 만들지 못한 것의 연결은 없어지고, 대상이면 다음 것을
// 기다린다.
TEST(WorldEntityLinks_RegeneratedActorsStayLinked) {
    StartScene scene;
    World& world = *scene.world;
    scene.AddStartedSwitches(3);
    ObjectHandle target = scene.StartTarget();

    // 스위치를 다시 만들었다.
    const ObjectHandle fresh = Regenerate(scene, scene.switches[0], true);
    REQUIRE(scene.switches[0] == fresh);
    scene.PointDoor(0, target); // 필드의 값은 참조 교체가 옮긴다
    CHECK(world.EntityLinkCount() == 3);
    scene.Destroy(target);
    target = scene.StartTarget();
    CHECK((scene.DoorOf(0) == target && scene.DoorOf(1) == target));

    // 대상을 다시 만들었다.
    const ObjectHandle replaced = Regenerate(scene, target, true);
    REQUIRE((!replaced.IsNull() && replaced != target));
    for (usize index = 0; index < 3; ++index) {
        CHECK(scene.DoorOf(index) == replaced);
    }

    CHECK(world.EntityLinkCount() == 3);
    scene.Destroy(replaced);
    target = scene.StartTarget();
    for (usize index = 0; index < 3; ++index) {
        CHECK(scene.DoorOf(index) == target);
    }

    // 다시 만들지 못했다.
    CHECK(Regenerate(scene, scene.switches[1], false).IsNull());
    CHECK(world.EntityLinkCount() == 2);
    CHECK(Regenerate(scene, target, false).IsNull());
    CHECK((world.EntityLinkCount() == 2 && scene.DoorOf(0).IsNull()));
    target = scene.StartTarget();
    CHECK((scene.DoorOf(0) == target && scene.DoorOf(2) == target));
}

} // namespace rocks::world_entity_link_start_tests_file

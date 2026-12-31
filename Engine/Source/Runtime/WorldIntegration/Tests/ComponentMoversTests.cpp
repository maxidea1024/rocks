#include "RootMotionRig.h"

#include <World/Movement/MovementComponent.generated.h>
#include <World/Movement/RotatingMovementComponent.generated.h>
#include <World/Movement/RotatingMovementComponent.h>
#include <WorldIntegration/Components/ComponentMovers.h>

#include <Base/InitializerList.h>

// 자리를 읽는 쪽이 옮기는 쪽보다 뒤에 Tick하려고 쓰는 함수다(Docs/Design/ControlRig 12.2절).
namespace rocks::test {
namespace component_movers_tests_file {

using namespace root_motion_fixture;

bool Moves(World& world, ObjectHandle scene,
           std::initializer_list<ObjectHandle> expected) noexcept {
    SystemAllocator allocator;
    Array<ObjectHandle> movers(allocator);
    if (!CollectComponentMovers(world, scene, movers) || movers.Size() != expected.size()) {
        return false;
    }

    usize index = 0;
    for (const ObjectHandle mover : expected) {
        if (movers[index++] != mover) {
            return false;
        }
    }

    return true;
}

// consumes는 Actor가 움직임을 스스로 가져가는지다.
template <class AnyRig>
void CheckMovers(bool consumes) noexcept {
    AnyRig rig;
    REQUIRE(rig.ready);
    World& world = *rig.fixture.world;
    const ObjectHandle mesh = rig.component;
    ObjectHandle actor;
    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        actor = c.GetOwner();
        return true;
    }));
    // 이동 컴포넌트가 없으면 메시뿐이다.
    CHECK(Moves(world, mesh, {mesh}));
    const auto movement = world.AddComponent<RotatingMovementComponent>(actor);
    const auto part = world.AddComponent<SceneComponent>(actor);
    REQUIRE(movement && part);
    const auto moveOf = [&](ObjectHandle target) noexcept {
        CHECK(world.With<RotatingMovementComponent>(movement.Value(),
                                                    [&](RotatingMovementComponent& value) noexcept {
                                                        CHECK(value.SetUpdatedComponent(target));
                                                    }));
    };
    moveOf(mesh);
    CHECK(consumes ? Moves(world, mesh, {movement.Value()})
                   : Moves(world, mesh, {movement.Value(), mesh}));
    // root가 아닌 것은 이동 컴포넌트만 옮긴다.
    CHECK(Moves(world, part.Value(), {}));
    moveOf(part.Value());
    CHECK(Moves(world, part.Value(), {movement.Value()}));
    CHECK(Moves(world, mesh, {mesh}));
    // 없는 것을 옮기는 것은 없다.
    CHECK(Moves(world, ObjectHandle{}, {}));
}

// 메시는 root를 옮긴다. 움직임을 스스로 가져가는 Actor에서는 이동 컴포넌트가 옮긴다.
TEST(ComponentMovers_WhatMovesTheRoot) {
    CheckMovers<MotionRig>(false);
    CheckMovers<MoverRig>(true);
}

TEST(ComponentMovers_OrderNeedsTwoTicksInPhaseOrder) {
    MotionRig rig;
    REQUIRE(rig.ready);
    World& world = *rig.fixture.world;
    ObjectHandle actor;
    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        actor = c.GetOwner();
        return true;
    }));
    const auto movement = world.AddComponent<RotatingMovementComponent>(actor);
    const auto still = world.AddComponent<SceneComponent>(actor);
    REQUIRE(movement && still);
    CHECK(CanTickBefore(world, movement.Value(), rig.component));
    CHECK(CanTickBefore(world, rig.component, movement.Value()));
    // Tick하지 않는 것과 없는 것에는 걸 것이 없다.
    CHECK(!CanTickBefore(world, still.Value(), rig.component));
    CHECK(!CanTickBefore(world, rig.component, still.Value()));
    CHECK(!CanTickBefore(world, ObjectHandle{}, rig.component));
    REQUIRE(world.SetTickPhase(movement.Value(), TickPhase::PostPhysics));
    CHECK(!CanTickBefore(world, movement.Value(), rig.component));
    CHECK(CanTickBefore(world, rig.component, movement.Value()));
}

} // namespace component_movers_tests_file
} // namespace rocks::test

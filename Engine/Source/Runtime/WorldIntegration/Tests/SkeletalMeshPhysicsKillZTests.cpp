// 래그돌 KillZ 시험이다(Docs/Design/WorldSettings 3.4.4절 WT5c): 시뮬레이션하는
// SkeletalMeshComponent는 물리 결과(end physics 콜백)로 따라 내려가고, 결과 반영 뒤 판정이 KillZ
// 아래 소유 Actor를 FellOutOfWorld로 없앤다.
#include "RagdollTestSupport.h"

#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>

namespace rocks::test::skeletal_mesh_physics_kill_z_tests_file {

using ragdoll_test_support::Ragdoll;

namespace {

constexpr double RagdollKillZ = -50.0;
// 중력 낙하로 −50 cm를 지나는 데 약 19 프레임(0.32초)이다.
constexpr int FallFrames = 60;

bool SetKillZ(World& world, double killZ) noexcept {
    auto written = world.WithWorldSettings<WorldSettings>(
        [killZ](WorldSettings& settings) noexcept { settings.killZ = killZ; });
    world.RefreshWorldSettingsValues();
    return written.IsOk();
}

ObjectHandle OwnerOf(World& world, ObjectHandle component) noexcept {
    auto owner = world.With<Component>(component,
                                       [](Component& value) noexcept { return value.GetOwner(); });
    return owner ? owner.Value() : ObjectHandle{};
}

bool Gone(World& world, ObjectHandle actor) noexcept {
    return !world.With<Actor>(actor, [](Actor&) noexcept {}).IsOk() ||
           world.IsPendingDestroy(actor);
}

} // namespace

// 시뮬레이션하는 래그돌은 KillZ 위에서 떨어지는 동안 남고, KillZ 아래로 떨어지면 소유 Actor가
// 사라진다.
TEST(SkeletalPhysics_KillZRagdollFallsOut) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    World& world = *rig.fixture.world;
    REQUIRE(SetKillZ(world, RagdollKillZ));
    const ObjectHandle mesh = rig.Spawn(
        [](SkeletalMeshComponent& component) noexcept { component.SetSimulatePhysics(true); });
    REQUIRE(!mesh.IsNull());
    const ObjectHandle owner = OwnerOf(world, mesh);
    REQUIRE(!owner.IsNull());
    // 판정은 root 위치를 본다(AddComponent는 root를 정하지 않는다).
    REQUIRE(world.With<Actor>(
        owner, [mesh](Actor& actor) noexcept { return actor.SetRootComponent(mesh); }));
    rig.Frames(1);
    CHECK(!Gone(world, owner));
    rig.Frames(FallFrames);
    CHECK(Gone(world, owner));
}

} // namespace rocks::test::skeletal_mesh_physics_kill_z_tests_file

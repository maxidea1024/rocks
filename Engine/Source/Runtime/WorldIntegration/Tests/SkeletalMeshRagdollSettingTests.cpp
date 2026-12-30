// 래그돌 CVar 시험이다(Docs/Design/PhysicsModule 9.9.9절 PH9e10): physics.ragdoll.enabled가
// 거짓이면 루트 body만 장면 body다(arm·hand 빈 handle, constraint 없음, 실행 값 시뮬레이션 거짓·
// 무게 0, 루트는 컴포넌트 시뮬레이션대로 떨어짐). 값은 만들 때만 읽는다(되돌려도 있는 래그돌은
// 그대로, 물리 상태를 다시 만들면 body가 모두 생김). alwaysCreatePhysicsState(9.9.10절 PH9e11)면
// 충돌을 꺼도 래그돌 body를 만들고 시뮬레이션하지 않는다.
#include "RagdollTestSupport.h"

namespace rocks::test::skeletal_mesh_ragdoll_setting_tests_file {

using ragdoll_test_support::ArmBody;
using ragdoll_test_support::HandBody;
using ragdoll_test_support::MissingBody;
using ragdoll_test_support::Ragdoll;
using ragdoll_test_support::RootBody;
using ragdoll_test_support::TestBodies;

namespace {

constexpr StringView RagdollVar = "physics.ragdoll.enabled";
// 떨어지는 프레임 수와 떨어졌다고 볼 거리(cm)다.
constexpr int FallFrames = 10;
constexpr double FallDistance = 1.0;

} // namespace

// 래그돌을 끄고 만들면 루트 body(root)만 장면 body다. arm·hand는 빈 handle이고 arm→root
// constraint는 없다. arm 실행 값은 있지만 시뮬레이션 거짓·무게 0이다(UE bSimulatePhysics 거짓,
// InitBody 없음). 컴포넌트가 시뮬레이션하면 루트 body는 Dynamic으로 떨어진다.
TEST(SkeletalPhysics_RagdollSettingRootOnly) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    REQUIRE(rig.settings.Assign(RagdollVar, "false"));
    const ObjectHandle mesh = rig.Spawn(
        [](SkeletalMeshComponent& component) noexcept { component.SetSimulatePhysics(true); });
    REQUIRE(!mesh.IsNull());

    PhysicsBodyHandle root;
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        const Span<const PhysicsBodyHandle> bodies = component.PhysicsBodies();
        REQUIRE(bodies.Size() == TestBodies);
        CHECK(component.RootBodyIndex() == RootBody);
        root = bodies[RootBody];
        CHECK(!root.IsNull());
        CHECK(bodies[ArmBody].IsNull());
        CHECK(bodies[HandBody].IsNull());
        CHECK(component.GetBodyHandle(rig.assets.Intern("arm")).IsNull());
        REQUIRE(!component.PhysicsConstraints().IsEmpty());
        for (const PhysicsConstraintHandle constraint : component.PhysicsConstraints()) {
            CHECK(constraint.IsNull());
        }

        CHECK(!component.IsBodySimulating(ArmBody));
        CHECK(component.BodyBlendWeight(ArmBody) == 0.0f);
        const BodySettings* arm = component.GetBodyInstanceSettings(rig.assets.Intern("arm"));
        REQUIRE(arm != nullptr);
        CHECK(!arm->simulatePhysics);
        CHECK(component.IsBodySimulating(RootBody));
    });
    REQUIRE(!root.IsNull());

    const double rootStart = rig.Read(root).location.z;
    rig.Frames(FallFrames);
    CHECK(rig.Read(root).location.z < rootStart - FallDistance);
}

// 값은 물리 상태를 만들 때만 읽는다: 끄고 만든 뒤 참으로 되돌려도 arm·hand는 없고, 물리 상태를 다시
// 만들면 뼈가 있는 body와 constraint가 모두 생긴다.
TEST(SkeletalPhysics_RagdollSettingReadAtCreation) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    REQUIRE(rig.settings.Assign(RagdollVar, "false"));
    const ObjectHandle mesh = rig.Spawn();
    REQUIRE(!mesh.IsNull());
    REQUIRE(rig.settings.Assign(RagdollVar, "true"));

    rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
        REQUIRE(component.PhysicsBodies().Size() == TestBodies);
        CHECK(!component.PhysicsBodies()[RootBody].IsNull());
        CHECK(component.PhysicsBodies()[ArmBody].IsNull());
        CHECK(component.PhysicsBodies()[HandBody].IsNull());
    });

    rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
        CHECK(component.RecreateSystemStateNow(SystemStateKind::Physics));
        const Span<const PhysicsBodyHandle> bodies = component.PhysicsBodies();
        REQUIRE(bodies.Size() == TestBodies);
        CHECK(!bodies[RootBody].IsNull());
        CHECK(!bodies[ArmBody].IsNull());
        CHECK(!bodies[HandBody].IsNull());
        // 메시에 없는 뼈의 body는 늘 빈 handle이다.
        CHECK(bodies[MissingBody].IsNull());
        REQUIRE(!component.PhysicsConstraints().IsEmpty());
        CHECK(!component.PhysicsConstraints()[0].IsNull());
        CHECK(component.IsBodySimulating(ArmBody));
    });
}

// 9.9.10절: 충돌 켬이 NoCollision이면 기본은 래그돌 body가 없고, alwaysCreatePhysicsState면 뼈가
// 있는 body를 모두 만들되 충돌에 physics가 없어 시뮬레이션하지 않는다(UE
// GetSimulatingAndBlendWeight).
TEST(SkeletalPhysics_AlwaysCreateStateNoCollision) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle plain = rig.Spawn([](SkeletalMeshComponent& component) noexcept {
        CHECK(component.SetCollisionEnabled(CollisionEnabled::NoCollision));
    });
    const ObjectHandle always = rig.Spawn([](SkeletalMeshComponent& component) noexcept {
        CHECK(component.SetCollisionEnabled(CollisionEnabled::NoCollision));
        component.SetAlwaysCreatePhysicsState(true);
    });
    REQUIRE(!plain.IsNull() && !always.IsNull());

    rig.Inspect(plain, [](SkeletalMeshComponent& component) noexcept {
        CHECK(component.PhysicsBodies().IsEmpty());
    });
    rig.Inspect(always, [](SkeletalMeshComponent& component) noexcept {
        const Span<const PhysicsBodyHandle> bodies = component.PhysicsBodies();
        REQUIRE(bodies.Size() == TestBodies);
        CHECK(!bodies[RootBody].IsNull());
        CHECK(!bodies[ArmBody].IsNull());
        CHECK(!bodies[HandBody].IsNull());
        CHECK(!component.IsBodySimulating(ArmBody));
        CHECK(component.BodyBlendWeight(ArmBody) == 0.0f);
    });

    // 끄면 NoCollision 래그돌은 물리 상태를 지운다.
    rig.Inspect(always, [](SkeletalMeshComponent& component) noexcept {
        component.SetAlwaysCreatePhysicsState(false);
        CHECK(component.PhysicsBodies().IsEmpty());
    });
}

} // namespace rocks::test::skeletal_mesh_ragdoll_setting_tests_file

// SkeletalMeshComponent 래그돌 물리 상태 시험이다(Docs/Design/PhysicsModule 9.5절 PH9d1): physics
// asset 사본으로 body·constraint를 만드는 규칙(루트 body·운동 종류·시뮬레이션 표지·무게·뼈 없는
// body· 응답 Disabled), Static 컴포넌트, 충돌 끔·follower면 상태 없음, override 우선순위,
// 찾기·Below 규칙, 생성·파괴 통지.
#include "RagdollTestSupport.h"

#include <World/Physics/HitResult.h>
#include <World/Physics/QueryFilter.h>
#include <World/Physics/QueryParams.h>
#include <World/Physics/WorldCollision.h>

namespace rocks::test::skeletal_mesh_physics_tests_file {

using ragdoll_test_support::ArmBody;
using ragdoll_test_support::BodyRadius;
using ragdoll_test_support::BoneSpacing;
using ragdoll_test_support::HandBody;
using ragdoll_test_support::MissingBody;
using ragdoll_test_support::Near;
using ragdoll_test_support::Ragdoll;
using ragdoll_test_support::Received;
using ragdoll_test_support::RootBody;
using ragdoll_test_support::TestBodies;
using skinned_mesh_component_tests_file::EmptyActor;
using skinned_mesh_component_tests_file::Fixture;
using skinned_mesh_component_tests_file::HeroAsset;
using skinned_mesh_component_tests_file::SkinnedAssets;

namespace {

constexpr int FallFrames = 30;
constexpr double TraceReach = 50.0;
constexpr AssetId OverrideAsset{Guid{0x5048594100000000ull, 1}};
constexpr AssetId OtherOverrideAsset{Guid{0x5048594100000000ull, 2}};

} // namespace

// body는 physics asset 순이고 루트 body는 뼈 순서로 처음 body가 있는 뼈(root — body 1)다. 메시에
// 없는 뼈의 body는 빈 handle이다. body는 뼈 월드 자리에 있고, constraint 하나가 생긴다. 시뮬레이션
// 표지·무게는 9.1절 생성 규칙이다(컴포넌트 simulatePhysics 거짓: Simulated만 시뮬레이션·무게 1).
// 상태가 생기고 지워질 때 통지가 한 번씩 나간다.
TEST(SkeletalPhysics_CreatesBodiesFromPhysicsAsset) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const uint32 sceneBodies = rig.Scene().Stats().bodies;
    const ObjectHandle mesh = rig.Spawn();
    REQUIRE(!mesh.IsNull());
    CHECK(Received::created == 1);
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        CHECK(component.HasSystemState(SystemStateKind::Physics));
        REQUIRE(component.PhysicsBodies().Size() == TestBodies);
        CHECK(component.RootBodyIndex() == RootBody);
        CHECK(component.PhysicsBodies()[MissingBody].IsNull());
        CHECK(component.PhysicsBodies()[ArmBody] != component.PhysicsBodies()[RootBody]);
        REQUIRE(component.PhysicsConstraints().Size() == 1u);
        CHECK(!component.PhysicsConstraints()[0].IsNull());
        CHECK(component.IsBodySimulating(ArmBody) && component.BodyBlendWeight(ArmBody) == 1.0f);
        CHECK(!component.IsBodySimulating(RootBody) && component.BodyBlendWeight(RootBody) == 0.0f);
        CHECK(!component.IsBodySimulating(HandBody) && component.BodyBlendWeight(HandBody) == 0.0f);
        CHECK(!component.IsBodySimulating(MissingBody));
        CHECK(!component.IsBodySimulating(-1) && component.BodyBlendWeight(99) == 0.0f);
        // 찾기: None은 루트 body, 이름은 physics asset body 번호.
        CHECK(component.GetBodyHandle(Name()) == component.PhysicsBodies()[RootBody]);
        CHECK(component.GetBodyHandle(rig.assets.Intern("arm")) ==
              component.PhysicsBodies()[ArmBody]);
        CHECK(component.BodyIndex(rig.assets.Intern("hand")) == HandBody);
        CHECK(component.BodyIndex(rig.assets.Intern("grip")) ==
              SkeletalMeshComponent::NoPhysicsBody);
        CHECK(component.GetBodyHandle(rig.assets.Intern("grip")).IsNull());
        const BodyKinematics hand = rig.Read(component.PhysicsBodies()[HandBody]);
        CHECK(Near(hand.location.x, BoneSpacing * 2.0) && Near(hand.location.z, 0.0));
    });
    CHECK(rig.Scene().Stats().bodies == sceneBodies + 3u);

    // 물리 상태를 지우면(충돌 끔) body가 모두 사라지고 통지가 나간다.
    rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
        CHECK(component.SetCollisionEnabled(CollisionEnabled::NoCollision));
        CHECK(!component.HasSystemState(SystemStateKind::Physics));
        CHECK(component.PhysicsBodies().IsEmpty() && component.PhysicsConstraints().IsEmpty());
        CHECK(component.RootBodyIndex() == SkeletalMeshComponent::NoPhysicsBody);
    });
    CHECK(Received::destroyed == 1);
    CHECK(rig.Scene().Stats().bodies == sceneBodies);
}

// 컴포넌트가 시뮬레이션하면 Default body도 시뮬레이션한다(무게 0). Simulated·Default body는
// 떨어진다. Kinematic body는 루트 body를 따라 움직이는 컴포넌트의 애니메이션 pose를 따라가 함께
// 내려간다(PH9d2 — UE SyncComponentToRBPhysics·UpdateKinematicBonesToAnim). 응답 Disabled body는
// 질의에 맞지 않고, 맞은 body hit는 item·뼈 이름을 나른다.
TEST(SkeletalPhysics_MotionAndBodyCollision) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = rig.Spawn(
        [](SkeletalMeshComponent& component) noexcept { component.SetSimulatePhysics(true); },
        rig.MakePhysics(BodyCollisionResponse::Disabled, false));
    REQUIRE(!mesh.IsNull());
    PhysicsBodyHandle bodies[TestBodies];
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        REQUIRE(component.PhysicsBodies().Size() == TestBodies);
        CHECK(component.PhysicsConstraints().IsEmpty());
        CHECK(component.IsBodySimulating(RootBody) && component.BodyBlendWeight(RootBody) == 0.0f);
        CHECK(component.IsBodySimulating(ArmBody) && component.BodyBlendWeight(ArmBody) == 1.0f);
        CHECK(!component.IsBodySimulating(HandBody));
        for (usize index = 0; index < TestBodies; ++index) {
            bodies[index] = component.PhysicsBodies()[index];
        }
    });

    const QueryFilter visibility = QueryFilter::ByChannel(CollisionChannel::Visibility);
    HitResult hit;
    CHECK(!LineTraceFirst(*rig.fixture.world, Vec3d(BoneSpacing * 2.0, 0.0, TraceReach),
                          Vec3d(BoneSpacing * 2.0, 0.0, -TraceReach), visibility, {}, hit));
    REQUIRE(LineTraceFirst(*rig.fixture.world, Vec3d(BoneSpacing, 0.0, TraceReach),
                           Vec3d(BoneSpacing, 0.0, -TraceReach), visibility, {}, hit));
    CHECK(hit.component == mesh && hit.item == ArmBody);
    CHECK(hit.boneName == rig.assets.Intern("arm"));

    rig.Frames(FallFrames);
    CHECK(rig.Read(bodies[RootBody]).location.z < -BodyRadius);
    CHECK(rig.Read(bodies[ArmBody]).location.z < -BodyRadius);
    CHECK(rig.Read(bodies[HandBody]).location.z < -BodyRadius);
    rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
        CHECK(component.WorldLocation().z < -BodyRadius);
    });
}

// body 중력은 body와 컴포넌트 값의 AND다(UE InitBodies): 컴포넌트 중력을 끄면 시뮬레이션하는
// body도 떨어지지 않는다. 형상이 없거나 뼈가 없는 body는 컴포넌트가 시뮬레이션해도 시뮬레이션
// 중이 아니고(UE IsInstanceSimulatingPhysics — 무효 body), 뼈가 없는 body 무게는 0이다.
TEST(SkeletalPhysics_ComponentGravityAndMissingBody) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = rig.Spawn([](SkeletalMeshComponent& component) noexcept {
        component.SetSimulatePhysics(true);
        component.SetEnableGravity(false);
    });
    REQUIRE(!mesh.IsNull());
    PhysicsBodyHandle root;
    PhysicsBodyHandle arm;
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        REQUIRE(component.PhysicsBodies().Size() == TestBodies);
        CHECK(component.PhysicsBodies()[MissingBody].IsNull());
        CHECK(!component.IsBodySimulating(MissingBody));
        CHECK(component.BodyBlendWeight(MissingBody) == 0.0f);
        CHECK(component.IsBodySimulating(RootBody));
        root = component.PhysicsBodies()[RootBody];
        arm = component.PhysicsBodies()[ArmBody];
    });

    rig.Frames(FallFrames);
    CHECK(Near(rig.Read(root).location.z, 0.0));
    CHECK(Near(rig.Read(arm).location.z, 0.0));
}

// 생성이 중간에 실패하면(장면이 받지 않는 constraint 한계) 만든 body를 모두 지우고 물리 상태가
// 없다.
TEST(SkeletalPhysics_FailedCreationLeavesNoBodies) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    SharedPtr<const PhysicsAssetShared> physics = rig.MakePhysics();
    REQUIRE(physics && physics->constraints.Size() == 1u);
    // 막 만든 사본이라 다른 소유자가 없다(시험만 값을 바꾼다).
    const_cast<PhysicsAssetShared&>(*physics).constraints[0].defaults.limits.linearLimit = -1.0;
    const uint32 sceneBodies = rig.Scene().Stats().bodies;
    const ObjectHandle mesh = rig.Spawn([](SkeletalMeshComponent&) noexcept {}, Move(physics));
    REQUIRE(!mesh.IsNull());
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        CHECK(!component.HasSystemState(SystemStateKind::Physics));
        CHECK(component.PhysicsBodies().IsEmpty());
        CHECK(component.PhysicsConstraints().IsEmpty());
        CHECK(component.RootBodyIndex() == SkeletalMeshComponent::NoPhysicsBody);
    });
    CHECK(rig.Scene().Stats().bodies == sceneBodies);
}

// Static 컴포넌트는 모든 body가 Static이고(시뮬레이션 표지 거짓) constraint를 만들지 않는다
// (constraint 칸은 에셋 순 빈 handle). follower에는 물리 상태가 없다.
TEST(SkeletalPhysics_StaticComponentAndFollower) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle still = rig.Spawn([](SkeletalMeshComponent& component) noexcept {
        component.SetMobility(ComponentMobility::Static);
        component.SetSimulatePhysics(true);
    });
    REQUIRE(!still.IsNull());
    PhysicsBodyHandle arm;
    rig.Inspect(still, [&](SkeletalMeshComponent& component) noexcept {
        REQUIRE(component.PhysicsBodies().Size() == TestBodies);
        REQUIRE(component.PhysicsConstraints().Size() == 1u);
        CHECK(component.PhysicsConstraints()[0].IsNull());
        for (int32 body = 0; body < static_cast<int32>(TestBodies); ++body) {
            CHECK(!component.IsBodySimulating(body));
        }

        arm = component.PhysicsBodies()[ArmBody];
    });
    rig.Frames(FallFrames);
    CHECK(Near(rig.Read(arm).location.z, 0.0));

    const ObjectHandle leader = rig.Spawn();
    const ObjectHandle follower = rig.Spawn();
    REQUIRE(!leader.IsNull() && !follower.IsNull());
    rig.Inspect(follower, [&](SkeletalMeshComponent& component) noexcept {
        CHECK(component.HasSystemState(SystemStateKind::Physics));
        REQUIRE(component.SetLeaderPoseComponent(leader));
        CHECK(!component.HasSystemState(SystemStateKind::Physics));
        CHECK(component.PhysicsBodies().IsEmpty());
    });
}

// override가 있으면 그 사본만 쓴다(로드 전이면 물리 상태 없음 — 메시 값으로 대신하지 않는다). 다른
// 에셋의 사본은 거부한다. override를 비우면 메시 값으로 돌아간다.
TEST(SkeletalPhysics_PhysicsAssetOverride) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = rig.Spawn();
    REQUIRE(!mesh.IsNull());
    SoftObjectRef<PhysicsAsset> override(rig.fixture.allocator);
    REQUIRE(override.TryAssign(OverrideAsset, {}));
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        REQUIRE(component.SetPhysicsAsset(override));
        CHECK(component.PhysicsAssetOverride() == override);
        CHECK(component.GetPhysicsAsset() == nullptr);
        CHECK(!component.HasSystemState(SystemStateKind::Physics));

        auto single =
            SharedPtr<PhysicsAssetShared>::TryMake(rig.fixture.allocator, rig.fixture.allocator);
        REQUIRE(single);
        auto body = single.Value()->bodies.TryEmplaceBack(rig.fixture.allocator);
        REQUIRE(body);
        body.Value()->boneName = rig.assets.Intern("hand");
        REQUIRE(body.Value()->elements.TryPushBack(BodyShapeElement::Sphere(BodyRadius)));
        REQUIRE(single.Value()->bodyIndices.Insert(body.Value()->boneName, 0));
        SharedPtr<const PhysicsAssetShared> shared(Move(single.Value()));
        CHECK(component.ApplyLoadedPhysicsAsset(OtherOverrideAsset, shared).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(component.ApplyLoadedPhysicsAsset(OverrideAsset, nullptr).Error() ==
              ErrorCode::InvalidArgument);
        REQUIRE(component.ApplyLoadedPhysicsAsset(OverrideAsset, shared));
        CHECK(component.GetPhysicsAsset() == shared.Get());
        CHECK(component.HasSystemState(SystemStateKind::Physics));
        CHECK(component.PhysicsBodies().Size() == 1u && component.RootBodyIndex() == 0);

        // 같은 값은 무동작, forceReInit은 다시 만든다.
        const int created = Received::created;
        REQUIRE(component.SetPhysicsAsset(override));
        CHECK(Received::created == created);
        REQUIRE(component.SetPhysicsAsset(override, true));
        CHECK(Received::created == created + 1);
        CHECK(component.PhysicsBodies().Size() == 1u);

        REQUIRE(component.SetPhysicsAsset(rig.none));
        CHECK(component.GetPhysicsAsset() != nullptr);
        CHECK(component.PhysicsBodies().Size() == TestBodies);
    });
}

// ForEachBodyBelow(UE 규칙): 뼈와 그 자손 body를 body 번호 순으로, includeSelf·skipCustomType에
// 따라. None·includeSelf·!skipCustomType만 모든 body(빈 handle 포함)이고 그 밖의 None·없는 뼈는
// 0이다. 물리 상태가 없으면 0이다.
TEST(SkeletalPhysics_ForEachBodyBelow) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = rig.Spawn();
    REQUIRE(!mesh.IsNull());
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        const Name root = rig.assets.Intern("root");
        const Name arm = rig.assets.Intern("arm");
        int32 order[TestBodies] = {};
        int32 seen = 0;
        const auto record = [&](int32 body, PhysicsBodyHandle handle) noexcept {
            CHECK(handle == component.PhysicsBodies()[static_cast<usize>(body)]);
            if (seen < static_cast<int32>(TestBodies)) {
                order[seen] = body;
            }

            ++seen;
        };
        CHECK(component.ForEachBodyBelow(root, true, false, record) == 3);
        CHECK(seen == 3 && order[0] == ArmBody && order[1] == RootBody && order[2] == HandBody);
        seen = 0;
        CHECK(component.ForEachBodyBelow(root, false, false, record) == 2);
        CHECK(order[0] == ArmBody && order[1] == HandBody);
        seen = 0;
        CHECK(component.ForEachBodyBelow(arm, false, false, record) == 1 && order[0] == HandBody);
        // arm(Simulated)·hand(Kinematic)는 사용자 지정 종류라 건너뛴다.
        CHECK(component.ForEachBodyBelow(arm, true, true, record) == 0);
        seen = 0;
        CHECK(component.ForEachBodyBelow(root, true, true, record) == 1 && order[0] == RootBody);
        seen = 0;
        CHECK(component.ForEachBodyBelow(Name(), true, false, record) ==
              static_cast<int32>(TestBodies));
        CHECK(component.ForEachBodyBelow(Name(), false, false, record) == 0);
        CHECK(component.ForEachBodyBelow(Name(), true, true, record) == 0);
        CHECK(component.ForEachBodyBelow(rig.assets.Intern("grip"), true, false, record) == 0);

        component.WakeAllRigidBodies();
        CHECK(component.SetCollisionEnabled(CollisionEnabled::NoCollision));
        seen = 0;
        CHECK(component.ForEachBodyBelow(root, true, false, record) == 0);
        CHECK(component.ForEachBodyBelow(Name(), true, false, record) == 0);
        CHECK(seen == 0);
    });
}

} // namespace rocks::test::skeletal_mesh_physics_tests_file

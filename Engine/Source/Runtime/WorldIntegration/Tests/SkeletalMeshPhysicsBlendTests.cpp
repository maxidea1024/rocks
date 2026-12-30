// SkeletalMeshComponent 래그돌 전환·섞기 시험이다(Docs/Design/PhysicsModule 9.5절 PH9d2): 전환
// 함수와 무게 규칙(떼지 않음·Static 컴포넌트), end physics 등록, 애니메이션 → kinematic body,
// teleport 이동과 순간이동 통지, scale 있는 컴포넌트의 루트 이동, 물리 섞기(무게 0·0.5·1, 부모
// 물리 값, kinematic 뼈, 애니메이션 없는 프레임 누적 없음), follower 갱신.
#include "RagdollTestSupport.h"

#include <Platform/PlatformMath.h>
#include <World/Physics/MoveOptions.h>

namespace rocks::test::skeletal_mesh_physics_blend_tests_file {

using ragdoll_test_support::ArmBody;
using ragdoll_test_support::BodyRadius;
using ragdoll_test_support::BoneSpacing;
using ragdoll_test_support::HandBody;
using ragdoll_test_support::MissingBody;
using ragdoll_test_support::Near;
using ragdoll_test_support::Ragdoll;
using ragdoll_test_support::RootBody;

namespace {

constexpr int FallFrames = 30;
// 시험 메시 뼈 번호다(root → arm → hand).
constexpr usize RootBone = 0;
constexpr usize ArmBone = 1;
constexpr usize HandBone = 2;
// 이동 거리·물리 자세를 애니메이션에서 띄우는 높이(cm)다.
constexpr double MoveHeight = 30.0;
constexpr double LiftHeight = 4.0;
constexpr double ComponentScale = 2.0;
// end physics 등록이 Tick에서 바뀐 뒤 섞기까지 도는 프레임 수다.
constexpr int SettleFrames = 2;

// 중력이 없고 constraint가 없는 래그돌이다(물리 자세를 손으로 놓아도 그대로 머문다).
ObjectHandle SpawnFloating(Ragdoll& rig) noexcept {
    return rig.Spawn(
        [](SkeletalMeshComponent& component) noexcept { component.SetEnableGravity(false); },
        rig.MakePhysics(BodyCollisionResponse::Enabled, false));
}

PhysicsBodyHandle BodyOf(Ragdoll& rig, ObjectHandle mesh, int32 body) noexcept {
    PhysicsBodyHandle handle;
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        REQUIRE(component.PhysicsBodies().Size() > static_cast<usize>(body));
        handle = component.PhysicsBodies()[static_cast<usize>(body)];
    });
    return handle;
}

// body를 높이 z, 뼈 x 자리로 순간이동한다(회전 없음).
void PlaceBody(Ragdoll& rig, PhysicsBodyHandle body, double x, double z) noexcept {
    rig.Scene().SetBodyTransform(body, Transform(Quatd::Identity(), Vec3d(x, 0.0, z), Vec3d::One()),
                                 TeleportMode::TeleportPhysics);
}

double PoseZ(Ragdoll& rig, ObjectHandle mesh, usize bone) noexcept {
    double z = 0.0;
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        REQUIRE(component.ComponentSpaceTransforms().Size() > bone);
        z = component.ComponentSpaceTransforms()[bone].translation.z;
    });
    return z;
}

} // namespace

// SetSimulatePhysics는 Default body만 바꾸고(표지·무게 1·0), 섞기 표지를 같은 값으로 두며, 부모에서
// 떼지 않는다. IsSimulatingPhysics는 루트 body 값이다. 나머지 전환 함수는 UE 범위 규칙이다.
TEST(SkeletalPhysics_SwitchingRules) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle parent = rig.Spawn();
    const ObjectHandle mesh = rig.Spawn();
    REQUIRE(!parent.IsNull() && !mesh.IsNull());
    const Name arm = rig.assets.Intern("arm");
    const Name hand = rig.assets.Intern("hand");
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        REQUIRE(component.AttachTo(parent));
        CHECK(!component.IsSimulatingPhysics() && !component.IsPhysicsBlendingEnabled());

        component.SetSimulatePhysics(true);
        CHECK(component.Parent() == parent);
        CHECK(component.GetBodySettings().simulatePhysics);
        CHECK(component.IsSimulatingPhysics() && component.IsPhysicsBlendingEnabled());
        CHECK(component.IsBodySimulating(RootBody) && component.BodyBlendWeight(RootBody) == 1.0f);
        // 뼈 없는 Default body도 표지·무게는 바뀐다(빈 handle이라 시뮬레이션 판정은 거짓).
        CHECK(!component.IsBodySimulating(MissingBody) &&
              component.BodyBlendWeight(MissingBody) == 1.0f);
        CHECK(!component.IsBodySimulating(HandBody) && component.BodyBlendWeight(HandBody) == 0.0f);

        component.SetSimulatePhysics(false);
        CHECK(!component.IsSimulatingPhysics() && !component.IsPhysicsBlendingEnabled());
        CHECK(component.BodyBlendWeight(RootBody) == 0.0f);
        // Simulated body는 컴포넌트 전환이 바꾸지 않는다.
        CHECK(component.IsBodySimulating(ArmBody) && component.BodyBlendWeight(ArmBody) == 1.0f);

        component.SetAllBodiesSimulatePhysics(false);
        CHECK(!component.IsBodySimulating(ArmBody) && component.BodyBlendWeight(ArmBody) == 0.0f);
        component.ResetAllBodiesSimulatePhysics();
        CHECK(component.IsBodySimulating(ArmBody) && !component.IsBodySimulating(HandBody));
        CHECK(!component.IsBodySimulating(RootBody));

        component.SetAllBodiesBelowSimulatePhysics(arm, true);
        CHECK(component.IsBodySimulating(ArmBody) && component.IsBodySimulating(HandBody));
        CHECK(!component.IsBodySimulating(RootBody));
        component.SetAllBodiesBelowSimulatePhysics(arm, false, false);
        CHECK(component.IsBodySimulating(ArmBody) && !component.IsBodySimulating(HandBody));

        component.SetBodySimulatePhysics(hand, true);
        CHECK(component.IsBodySimulating(HandBody) && component.BodyBlendWeight(HandBody) == 1.0f);
        component.SetBodySimulatePhysics(Name(), true);
        CHECK(component.IsSimulatingPhysics());
        component.SetBodySimulatePhysics(rig.assets.Intern("grip"), false);
        CHECK(component.IsSimulatingPhysics());
    });
}

// 무게 함수(UE SetPhysicsBlendWeight 계열): 0보다 크면 시뮬레이션을 켜고, 1 미만이면 섞기 표지를
// 끄고 Default body 무게를 둔다. Below·Accumulate는 뼈 아래만, 비유한 무게는 InvalidArgument다.
TEST(SkeletalPhysics_BlendWeightRules) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = rig.Spawn();
    REQUIRE(!mesh.IsNull());
    const Name arm = rig.assets.Intern("arm");
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        CHECK(component.ShouldBlendPhysicsBones());

        REQUIRE(component.SetPhysicsBlendWeight(0.5f));
        CHECK(component.IsSimulatingPhysics() && !component.IsPhysicsBlendingEnabled());
        CHECK(component.BodyBlendWeight(RootBody) == 0.5f);
        CHECK(component.BodyBlendWeight(ArmBody) == 1.0f);
        CHECK(component.BodyBlendWeight(HandBody) == 0.0f);

        // 1은 시뮬레이션이 이미 켜져 있으면 무게를 바꾸지 않는다.
        REQUIRE(component.SetPhysicsBlendWeight(1.0f));
        CHECK(component.BodyBlendWeight(RootBody) == 0.5f);
        CHECK(component.SetPhysicsBlendWeight(platform::PlatformMath::QuietNaN<float>()).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(component.BodyBlendWeight(RootBody) == 0.5f);

        REQUIRE(component.SetAllBodiesBelowPhysicsBlendWeight(arm, 0.25f));
        CHECK(component.BodyBlendWeight(ArmBody) == 0.25f &&
              component.BodyBlendWeight(HandBody) == 0.25f);
        CHECK(component.BodyBlendWeight(RootBody) == 0.5f);
        REQUIRE(component.AccumulateAllBodiesBelowPhysicsBlendWeight(arm, 0.9f));
        CHECK(component.BodyBlendWeight(ArmBody) == 1.0f &&
              component.BodyBlendWeight(HandBody) == 1.0f);

        REQUIRE(component.SetAllBodiesPhysicsBlendWeight(0.0f));
        CHECK(!component.ShouldBlendPhysicsBones());
        component.SetEnablePhysicsBlending(true);
        CHECK(component.ShouldBlendPhysicsBones());

        REQUIRE(component.SetPhysicsBlendWeight(0.0f));
        CHECK(!component.IsSimulatingPhysics() && !component.IsPhysicsBlendingEnabled());
        CHECK(!component.ShouldBlendPhysicsBones());
    });
}

// end physics 등록은 섞기 필요 또는 깨어 있는 루트 시뮬레이션일 때다. 컴포넌트 충돌에 물리가 없으면
// 섞지 않는다. Static 컴포넌트에서 켜기는 값만 두고 body를 바꾸지 않는다.
TEST(SkeletalPhysics_EndPhysicsRegistrationAndStatic) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = rig.Spawn();
    REQUIRE(!mesh.IsNull());
    rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
        // Simulated arm body 무게 1이 섞기를 요구한다.
        CHECK(component.IsEndPhysicsRegistered());
        REQUIRE(component.SetAllBodiesPhysicsBlendWeight(0.0f));
        CHECK(!component.IsEndPhysicsRegistered());
        component.SetBodySimulatePhysics(Name(), true);
        CHECK(component.IsEndPhysicsRegistered());
        component.SetBodySimulatePhysics(Name(), false);
        component.SetEnablePhysicsBlending(true);
        CHECK(component.IsEndPhysicsRegistered());
        CHECK(component.SetCollisionEnabled(CollisionEnabled::QueryOnly));
        CHECK(!component.ShouldBlendPhysicsBones());
    });
    rig.Frames(1);
    rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
        CHECK(!component.IsEndPhysicsRegistered());
    });

    const ObjectHandle still = rig.Spawn([](SkeletalMeshComponent& component) noexcept {
        component.SetMobility(ComponentMobility::Static);
    });
    REQUIRE(!still.IsNull());
    rig.Inspect(still, [](SkeletalMeshComponent& component) noexcept {
        component.SetSimulatePhysics(true);
        CHECK(component.GetBodySettings().simulatePhysics);
        CHECK(!component.IsSimulatingPhysics());
        CHECK(component.BodyBlendWeight(RootBody) == 0.0f);
        component.SetAllBodiesSimulatePhysics(true);
        CHECK(!component.IsBodySimulating(RootBody) && component.BodyBlendWeight(RootBody) == 0.0f);
    });
}

// 컴포넌트가 움직이면 kinematic body가 애니메이션 pose를 따라간다(시뮬레이션 body는 그대로).
// teleport 이동은 시뮬레이션 body도 지금 component pose(섞인 값 — UE GetComponentSpaceTransforms)로
// 옮겨 래그돌 자세를 유지한 채 함께 움직이고 physicsTeleported를 낸다(움직임 없는 teleport 이동
// 포함).
TEST(SkeletalPhysics_KinematicFollowAndTeleport) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnFloating(rig);
    REQUIRE(!mesh.IsNull());
    const PhysicsBodyHandle root = BodyOf(rig, mesh, RootBody);
    const PhysicsBodyHandle arm = BodyOf(rig, mesh, ArmBody);
    const PhysicsBodyHandle hand = BodyOf(rig, mesh, HandBody);
    int teleported = 0;
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        REQUIRE(component.physicsTeleported.TryAddLambda(
            [&teleported](WeakObjectRef<SkeletalMeshComponent>) noexcept { ++teleported; }));
        auto moved = component.MoveComponent(Vec3d(0.0, 0.0, MoveHeight),
                                             component.WorldQuaternion(), false, nullptr, {});
        CHECK(moved && moved.Value());
    });
    CHECK(teleported == 0);
    rig.Frames(1);
    CHECK(Near(rig.Read(root).location.z, MoveHeight));
    CHECK(Near(rig.Read(hand).location.z, MoveHeight));
    CHECK(Near(rig.Read(hand).location.x, BoneSpacing * 2.0));
    CHECK(Near(rig.Read(arm).location.z, 0.0));

    MoveOptions teleport;
    teleport.teleport = TeleportMode::TeleportPhysics;
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        auto moved = component.MoveComponent(Vec3d(0.0, 0.0, MoveHeight),
                                             component.WorldQuaternion(), false, nullptr, teleport);
        CHECK(moved && moved.Value());
    });
    // arm은 섞기로 component pose가 물리 자세(z 0 — 컴포넌트 아래 MoveHeight)라 MoveHeight만
    // 오른다.
    CHECK(teleported == 1);
    CHECK(Near(rig.Read(arm).location.z, MoveHeight));
    CHECK(Near(rig.Read(arm).location.x, BoneSpacing));
    CHECK(Near(rig.Read(root).location.z, MoveHeight * 2.0));

    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        CHECK(component.MoveComponent(Vec3d::Zero(), component.WorldQuaternion(), false, nullptr,
                                      teleport));
    });
    CHECK(teleported == 2);
}

// scale 있는 컴포넌트가 시뮬레이션하면 루트 body를 따라 움직이고 scale은 그대로다(UE
// SyncComponentToRBPhysics — 루트 뼈가 컴포넌트 원점이라 위치가 루트 body와 같다).
TEST(SkeletalPhysics_RootBodyMovesScaledComponent) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = rig.Spawn([](SkeletalMeshComponent& component) noexcept {
        CHECK(component.SetRelativeScale(Vec3d(ComponentScale, ComponentScale, ComponentScale)));
        component.SetSimulatePhysics(true);
    });
    REQUIRE(!mesh.IsNull());
    const PhysicsBodyHandle root = BodyOf(rig, mesh, RootBody);
    CHECK(Near(rig.Read(BodyOf(rig, mesh, ArmBody)).location.x, BoneSpacing * ComponentScale));
    rig.Frames(FallFrames);
    const BodyKinematics rootPose = rig.Read(root);
    CHECK(rootPose.location.z < -BodyRadius);
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        CHECK(component.IsEndPhysicsRegistered());
        CHECK(Near(component.WorldLocation().z, rootPose.location.z));
        CHECK(Near(component.WorldLocation().x, rootPose.location.x));
        CHECK(Near(component.WorldScale3D().x, ComponentScale));
    });
}

// 섞기: 시뮬레이션 arm body를 애니메이션 pose 위로 띄우면 component pose의 arm은 무게만큼 물리
// 값으로 간다(0은 애니메이션 그대로·섞기 없음). Kinematic hand 뼈는 섞지 않고 애니메이션 값
// 그대로다. 애니메이션 pose 읽기는 섞기 전 값이다. 애니메이션이 없는 프레임이 이어져도 섞인 값이
// 쌓이지 않는다.
TEST(SkeletalPhysics_BlendWeights) {
    const float weights[] = {0.0f, 0.5f, 1.0f};
    for (const float weight : weights) {
        Ragdoll rig;
        REQUIRE(rig.ready);
        const ObjectHandle mesh = SpawnFloating(rig);
        REQUIRE(!mesh.IsNull());
        rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
            REQUIRE(
                component.SetAllBodiesBelowPhysicsBlendWeight(rig.assets.Intern("arm"), weight));
        });
        PlaceBody(rig, BodyOf(rig, mesh, ArmBody), BoneSpacing, LiftHeight);
        rig.Frames(SettleFrames);
        const double expected = LiftHeight * static_cast<double>(weight);
        CHECK(Near(PoseZ(rig, mesh, ArmBone), expected));
        CHECK(Near(PoseZ(rig, mesh, HandBone), 0.0));
        CHECK(Near(PoseZ(rig, mesh, RootBone), 0.0));
        rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
            CHECK(component.IsEndPhysicsRegistered() == (weight > 0.0f));
            REQUIRE(component.AnimationComponentPose().Size() == 3u);
            CHECK(Near(component.AnimationComponentPose()[ArmBone].translation.z, 0.0));
            Transform3f local[3];
            REQUIRE(component.AnimationLocalPose(Span<Transform3f>(local, 3)));
            CHECK(Near(local[HandBone].translation.x, BoneSpacing));
            CHECK(component.AnimationLocalPose(Span<Transform3f>(local, 2)).Error() ==
                  ErrorCode::InvalidArgument);
        });

        rig.Frames(FallFrames);
        CHECK(Near(PoseZ(rig, mesh, ArmBone), expected));
    }
}

// 물리 섞기는 애니메이션 속성을 바꾸지 않는다(Docs/Design/AnimationRuntime 10.4절).
TEST(SkeletalPhysics_BlendKeepsAttributes) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnFloating(rig);
    const ObjectHandle source = rig.Spawn();
    REQUIRE(!mesh.IsNull() && !source.IsNull());
    const Name step = rig.assets.Intern("Step");
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        Transform3f local[3];
        PoseChannels channels(rig.fixture.allocator);
        REQUIRE(component.AnimationLocalPose(Span<Transform3f>(local, 3)));
        REQUIRE(channels.attributes.TrySet(ArmBone, step, AnimationAttributeValue(3.0f)));
        REQUIRE(component.TakePose(source) && component.GivePose(source, local, channels));
        REQUIRE(component.SetAllBodiesBelowPhysicsBlendWeight(rig.assets.Intern("arm"), 0.5f));
    });
    PlaceBody(rig, BodyOf(rig, mesh, ArmBody), BoneSpacing, LiftHeight);
    rig.Frames(SettleFrames);
    CHECK(Near(PoseZ(rig, mesh, ArmBone), LiftHeight * 0.5));
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        const AnimationAttributeSet* const shown = component.PoseView().attributes;
        REQUIRE(shown != nullptr && shown->Size() == 1);
        const AnimationAttributeValue* const found =
            shown->Find({static_cast<uint16>(ArmBone), step, AnimationAttributeType::Float});
        CHECK((found != nullptr && found->Get<float>() == 3.0f));
    });
}

// 자식 body 물리 local은 부모 물리 자세 기준이다(애니메이션 부모 기준이면 hand가 두 배로 오른다).
TEST(SkeletalPhysics_BlendUsesParentPhysicsPose) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnFloating(rig);
    REQUIRE(!mesh.IsNull());
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        component.SetBodySimulatePhysics(rig.assets.Intern("hand"), true);
        component.SetEnablePhysicsBlending(true);
    });
    PlaceBody(rig, BodyOf(rig, mesh, ArmBody), BoneSpacing, LiftHeight);
    PlaceBody(rig, BodyOf(rig, mesh, HandBody), BoneSpacing * 2.0, LiftHeight);
    rig.Frames(SettleFrames);
    CHECK(Near(PoseZ(rig, mesh, ArmBone), LiftHeight));
    CHECK(Near(PoseZ(rig, mesh, HandBone), LiftHeight));
}

// follower는 end physics 뒤 leader의 섞인 pose를 받는다.
TEST(SkeletalPhysics_BlendRefreshesFollowers) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle leader = SpawnFloating(rig);
    const ObjectHandle follower = rig.Spawn();
    REQUIRE(!leader.IsNull() && !follower.IsNull());
    rig.Inspect(follower, [&](SkeletalMeshComponent& component) noexcept {
        REQUIRE(component.SetLeaderPoseComponent(leader));
    });
    PlaceBody(rig, BodyOf(rig, leader, ArmBody), BoneSpacing, LiftHeight);
    rig.Frames(SettleFrames);
    CHECK(Near(PoseZ(rig, leader, ArmBone), LiftHeight));
    CHECK(Near(PoseZ(rig, follower, ArmBone), LiftHeight));
}

// 물리 상태를 지우면 섞인 pose가 애니메이션 pose로 돌아가고, 다음 Tick들이 미룬 마무리·skinning을
// 끝낸다.
TEST(SkeletalPhysics_DestroyRestoresAnimationPose) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnFloating(rig);
    REQUIRE(!mesh.IsNull());
    PlaceBody(rig, BodyOf(rig, mesh, ArmBody), BoneSpacing, LiftHeight);
    rig.Frames(SettleFrames);
    REQUIRE(Near(PoseZ(rig, mesh, ArmBone), LiftHeight));
    rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
        CHECK(component.SetCollisionEnabled(CollisionEnabled::NoCollision));
        CHECK(!component.IsEndPhysicsRegistered());
    });
    CHECK(Near(PoseZ(rig, mesh, ArmBone), 0.0));
    rig.Frames(SettleFrames);
    rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
        CHECK(!component.IsSkinningRefreshPending());
    });
    CHECK(Near(PoseZ(rig, mesh, ArmBone), 0.0));
}

// 전용 서버에서 pose를 계산하지 않아도(AnimationComposition 8.4절) 시뮬레이션을 끈 body는
// 애니메이션 pose로 돌아온다.
TEST(SkeletalPhysics_ServerRagdollOffReturnsBodies) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    rig.fixture.world->SetDedicatedServer(true);
    const ObjectHandle mesh = SpawnFloating(rig);
    REQUIRE(!mesh.IsNull());
    rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
        component.SetVisibilityBasedPoseTick(VisibilityBasedPoseTick::AlwaysTickPose);
    });
    const PhysicsBodyHandle arm = BodyOf(rig, mesh, ArmBody);
    PlaceBody(rig, arm, BoneSpacing, LiftHeight);
    rig.Frames(SettleFrames);
    REQUIRE(Near(PoseZ(rig, mesh, ArmBone), LiftHeight));
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        component.SetBodySimulatePhysics(rig.assets.Intern("arm"), false);
    });
    rig.Frames(SettleFrames);
    CHECK(Near(PoseZ(rig, mesh, ArmBone), 0.0));
    CHECK(Near(rig.Read(arm).location.z, 0.0));
}

// 전용 서버에서 루트 body가 컴포넌트를 옮기면 시뮬레이션하지 않는 body도 따라간다.
TEST(SkeletalPhysics_ServerKinematicFollowsRagdoll) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    rig.fixture.world->SetDedicatedServer(true);
    const ObjectHandle mesh = SpawnFloating(rig);
    REQUIRE(!mesh.IsNull());
    rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
        component.SetVisibilityBasedPoseTick(VisibilityBasedPoseTick::AlwaysTickPose);
        component.SetSimulatePhysics(true);
    });
    PlaceBody(rig, BodyOf(rig, mesh, RootBody), 0.0, LiftHeight);
    rig.Frames(SettleFrames * 2);
    rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
        CHECK(Near(component.WorldLocation().z, LiftHeight));
    });
    CHECK(Near(rig.Read(BodyOf(rig, mesh, HandBody)).location.z, LiftHeight));
}

// SkipAllBones면 보통 이동은 kinematic body를 옮기지 않는다(teleport 이동은 시뮬레이션 body가
// 있으면 옮긴다 — UE).
TEST(SkeletalPhysics_SkipAllBonesKeepsKinematicBodies) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnFloating(rig);
    REQUIRE(!mesh.IsNull());
    const PhysicsBodyHandle root = BodyOf(rig, mesh, RootBody);
    rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
        component.SetKinematicBonesUpdateType(KinematicBonesUpdateToPhysics::SkipAllBones);
        CHECK(component.MoveComponent(Vec3d(0.0, 0.0, MoveHeight), component.WorldQuaternion(),
                                      false, nullptr, {}));
    });
    rig.Frames(1);
    CHECK(Near(rig.Read(root).location.z, 0.0));

    MoveOptions teleport;
    teleport.teleport = TeleportMode::TeleportPhysics;
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        CHECK(component.MoveComponent(Vec3d(0.0, 0.0, MoveHeight), component.WorldQuaternion(),
                                      false, nullptr, teleport));
    });
    CHECK(Near(rig.Read(root).location.z, MoveHeight * 2.0));
}

// 루트 body가 시뮬레이션하면 그 아래 kinematic 뼈의 component 값은 body 자세를 루트 body 기준 새
// 컴포넌트 transform으로 나타낸 값이다(UE PerformBlendPhysicsBones bSimulatedRootBody 갈래): 루트
// body를 올린 프레임에는 컴포넌트가 따라 오르고, hand body는 아직 옛 자리라 그만큼 아래에 있다.
TEST(SkeletalPhysics_KinematicBoneUnderSimulatedRoot) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnFloating(rig);
    REQUIRE(!mesh.IsNull());
    rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
        component.SetSimulatePhysics(true);
        CHECK(component.IsSimulatingPhysics() && !component.IsBodySimulating(HandBody));
    });
    PlaceBody(rig, BodyOf(rig, mesh, RootBody), 0.0, LiftHeight);
    rig.Frames(1);
    rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
        CHECK(Near(component.WorldLocation().z, LiftHeight));
    });
    CHECK(Near(PoseZ(rig, mesh, HandBone), -LiftHeight));
    CHECK(Near(PoseZ(rig, mesh, RootBone), 0.0));
}

} // namespace rocks::test::skeletal_mesh_physics_blend_tests_file

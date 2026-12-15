// SkeletalMeshComponent per-poly 충돌 CPU skinning 갱신 시험이다(Docs/Design/PhysicsModule 9.9.1절
// PH9e2c — UE UpdateKinematicBonesToAnim의 per-poly 갈래): 애니메이션 평가 뒤 원천 정점을 지금
// pose로 skinning해 형상을 바꾸고(trace hit가 뼈를 따라감), 컴포넌트 이동은 형상 그대로 body
// transform만 옮긴다(teleport 값은 그대로 — ResetPhysics도 순간이동). SkipAllBones는 갱신하지
// 않고, 렌더 장면 없는 World·Static 컴포넌트에서도 갱신하며, scale을 바꿔도 생성 scale을 쓴다(다시
// 만들면 새 scale). 뼈 회전·나눈 가중치를 따르고, 갱신 실패는 이전 형상을 두고 Warning
// PerPolySkinningFailed를 연속 실패마다 한 번 낸다.
#include "SkeletalMeshPerPolyTestSupport.h"

#include <Core/Math/Rotator.h>
#include <World/Physics/HitResult.h>
#include <World/Physics/QueryFilter.h>
#include <World/WorldLog.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

namespace rocks::test::skeletal_mesh_per_poly_skinning_tests_file {

using ragdoll_test_support::Near;
using skinned_mesh_component_tests_file::ClipAsset;
using skinned_mesh_component_tests_file::MakeAnimatedClip;
using namespace skeletal_mesh_per_poly_test_support;

namespace {

// 원천이 묶인 메시 뼈(arm — 참조 component x = 10)다.
constexpr uint16 PerPolyArmBone = 1;
constexpr double ArmReferenceX = 10.0;
// 시험 클립(arm x = 10 + 30 × 시간)의 멈춤 위치와 그때 arm x다.
constexpr float HalfClipSeconds = 0.5f;
constexpr double HalfClipArmX = 25.0;
constexpr float EndClipSeconds = 1.0f;
constexpr double EndClipArmX = 40.0;
// 바꿔 볼 컴포넌트 scale이다.
constexpr double ChangedScale = 2.0;
// 나눈 가중치(arm 몫 — 나머지는 root)다.
constexpr float HalfWeight = 0.5f;
// 돌린 arm·컴포넌트의 yaw(도)와 그때 trace 자리(x)·사각형 평면 y다(원천 x = 30은 arm에서 20,
// 컴포넌트에서 30 — yaw 90은 +X를 +Y로 돌린다).
constexpr float TurnYawDegrees = 90.0f;
constexpr double TurnedProbeX = 10.0;
constexpr double TurnedArmPlaneY = 20.0;
constexpr double TurnedComponentPlaneY = PerPolyX;
// 실패 Warning을 볼 프레임 수다.
constexpr int FailureFrames = 3;

// arm에 가중치 1로 묶는다.
constexpr PerPolyBinding ArmBinding{PerPolyArmBone, 1.0f, true};

// root·arm 키 하나 클립이다(arm은 참조 자리 x = 10에서 yaw만큼 돈다).
SharedPtr<const AnimationClipShared> MakeTurnedArmClip(Allocator& allocator,
                                                       const Skeleton& skeleton) noexcept {
    auto made = SharedPtr<AnimationClipShared>::TryMake(allocator, allocator);
    if (!made) {
        return {};
    }

    AnimationClipShared& clip = *made.Value();
    clip.skeleton = skinned_mesh_component_tests_file::SkeletonAsset;
    clip.playLength = 1.0f;
    if (!clip.skeletonReference.TryAppend(skeleton.bones.referencePose.View())) {
        return {};
    }

    clip.playback.sampleCount = 1;
    for (uint16 bone = 0; bone < 2; ++bone) {
        ClipPlaybackTrack track(allocator);
        const Quat rotation = bone == 0 ? Quat::Identity()
                                        : Rotator<float>(0.0f, TurnYawDegrees, 0.0f).ToQuaternion();
        const float x = bone == 0 ? 0.0f : static_cast<float>(ArmReferenceX);
        if (!track.translation.TryPushBack(Vec3(x, 0.0f, 0.0f)) ||
            !track.rotation.TryPushBack(rotation) ||
            !track.scale.TryPushBack(Vec3(1.0f, 1.0f, 1.0f)) ||
            !clip.playback.trackToBone.TryPushBack(bone) ||
            !clip.playback.tracks.TryPushBack(Move(track))) {
            return {};
        }
    }

    return SharedPtr<const AnimationClipShared>(Move(made.Value()));
}

// arm에 묶인 원천이 arm을 따라 옮긴 사각형 평면 x다.
constexpr double SkinnedPlaneX(double armX) noexcept {
    return PerPolyX + (armX - ArmReferenceX);
}

// 원천을 binding대로 묶은 per-poly 컴포넌트를 만들고 단일 클립(없으면 움직이는 시험 클립)을 위치
// seconds에 멈춘 채 붙인다(시작 평가 — body는 아직 쉬는 자세다). mobility는 메시 전에 둔다.
ObjectHandle
SpawnAnimatedPerPoly(Ragdoll& rig, float seconds, const PerPolyBinding& binding = ArmBinding,
                     SharedPtr<const AnimationClipShared> clip = {},
                     ComponentMobility mobility = ComponentMobility::Movable) noexcept {
    Allocator& allocator = rig.fixture.allocator;
    if (!clip) {
        clip = MakeAnimatedClip(allocator, rig.assets.skeleton, rig.assets.Intern("m0"));
    }

    SoftObjectRef<AnimationAsset> animation(allocator);
    if (!clip || !animation.TryAssign(ClipAsset, {}).IsOk()) {
        return {};
    }

    const ObjectHandle mesh = SpawnPerPoly(
        rig, true, true, {},
        [&](SkeletalMeshComponent& component) noexcept {
            (void)component.SetAnimationToPlay(animation);
            (void)component.SetInitialPosition(seconds);
            component.SetInitialPlaying(false);
            component.SetAnimationMode(AnimationMode::AnimationSingleNode);
            component.SetMobility(mobility);
        },
        {}, binding);
    if (mesh.IsNull()) {
        return {};
    }

    const bool applied = rig.With(mesh, [&](SkeletalMeshComponent& component) noexcept {
        return component.ApplyLoadedClip(ClipAsset, clip).IsOk();
    });
    return applied ? mesh : ObjectHandle{};
}

// (0, probe, z + probe)에서 +X로 쏜 Visibility trace가 맞힌 x다(못 맞히면 음수).
double TracePlaneX(Ragdoll& rig, double z = 0.0) noexcept {
    HitResult hit;
    return TracePerPoly(rig, QueryFilter::ByChannel(CollisionChannel::Visibility), hit, z)
               ? hit.impactPoint.x
               : -1.0;
}

// (x, 0, probe)에서 +Y로 쏜 Visibility trace가 맞힌 y다(못 맞히면 음수 — 돌린 평면의 앞면은 −Y다).
double TraceTurnedPlaneY(Ragdoll& rig, double x) noexcept {
    HitResult hit;
    return LineTraceFirst(*rig.fixture.world, Vec3d(x, 0.0, PerPolyProbe),
                          Vec3d(x, PerPolyRayEnd, PerPolyProbe),
                          QueryFilter::ByChannel(CollisionChannel::Visibility), {}, hit)
               ? hit.impactPoint.y
               : -1.0;
}

// 컴포넌트를 teleport 방식으로 delta만큼 옮긴다.
void MovePerPoly(Ragdoll& rig, ObjectHandle mesh, const Vec3d& delta,
                 TeleportMode teleport) noexcept {
    MoveOptions options;
    options.teleport = teleport;
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        auto moved =
            component.MoveComponent(delta, component.WorldQuaternion(), false, nullptr, options);
        CHECK(moved && moved.Value());
    });
}

// 클립 위치를 바꾸고 한 프레임 돌린다(애니메이션 평가 뒤 갱신).
void PoseAt(Ragdoll& rig, ObjectHandle mesh, float seconds) noexcept {
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        CHECK(component.SetPosition(seconds, false));
    });
    rig.Frames(1);
}

} // namespace

// 9.9.1절 PH9e2c: 처음 형상은 쉬는 자세이고, 애니메이션 평가 뒤 갱신이 형상을 지금 pose로 맞춘다.
// 뼈가 움직이면 trace hit 자리가 따라가고 body transform은 그대로다. 렌더 장면이 없어도 한다
// (RS12d2b부터 skinned 컴포넌트는 render 상태를 늘 갖고, 장면이 없으면 프리미티브만 넣지 않는다).
TEST(SkeletalPerPoly_SkinningFollowsPose) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnAnimatedPerPoly(rig, HalfClipSeconds);
    REQUIRE(!mesh.IsNull());
    rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
        CHECK(component.GetWorld().GetSubsystem<RenderSceneSubsystem>() == nullptr);
        CHECK(!component.BodyHandle().IsNull());
    });
    const PhysicsBodyHandle body = OwnBody(rig, mesh);
    REQUIRE(!body.IsNull());
    const BodyKinematics before = rig.Read(body);
    CHECK(Near(TracePlaneX(rig), PerPolyX));

    rig.Frames(1);
    CHECK(Near(TracePlaneX(rig), SkinnedPlaneX(HalfClipArmX)));
    PoseAt(rig, mesh, EndClipSeconds);
    CHECK(Near(TracePlaneX(rig), SkinnedPlaneX(EndClipArmX)));
    PoseAt(rig, mesh, 0.0f);
    CHECK(Near(TracePlaneX(rig), PerPolyX));

    const BodyKinematics after = rig.Read(body);
    CHECK(after.location == before.location);
    CHECK(after.linearVelocity == Vec3d::Zero());
}

// 9.9.1절 PH9e2c: 컴포넌트 이동은 형상을 다시 skinning하지 않고 body transform만 그 자리로 옮긴다
// (UE OnUpdateTransform — bNeedsSkinning 거짓). 다음 애니메이션 평가는 옮긴 자리에서 형상을 맞춘다.
TEST(SkeletalPerPoly_MoveKeepsShape) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnAnimatedPerPoly(rig, HalfClipSeconds);
    REQUIRE(!mesh.IsNull());
    const PhysicsBodyHandle body = OwnBody(rig, mesh);
    REQUIRE(!body.IsNull());
    rig.Frames(1);
    REQUIRE(Near(TracePlaneX(rig), SkinnedPlaneX(HalfClipArmX)));

    rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
        CHECK(component.SetPosition(EndClipSeconds, false));
        CHECK(component.SetWorldLocationAndRotation(Vec3d(0.0, 0.0, PerPolyMoveZ), Quatd()));
    });
    CHECK(rig.Read(body).location == Vec3d(0.0, 0.0, PerPolyMoveZ));
    CHECK(TracePlaneX(rig) < 0.0);
    CHECK(Near(TracePlaneX(rig, PerPolyMoveZ), SkinnedPlaneX(HalfClipArmX)));

    rig.Frames(1);
    CHECK(Near(TracePlaneX(rig, PerPolyMoveZ), SkinnedPlaneX(EndClipArmX)));
}

// 9.9.1절 PH9e2c: kinematicBonesUpdateToPhysics가 SkipAllBones면 애니메이션 평가 뒤에도, 컴포넌트를
// teleport로 옮겨도 갱신하지 않는다(UE — per-poly는 Bodies가 비어 늘 return).
TEST(SkeletalPerPoly_SkipAllBonesKeepsBody) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnAnimatedPerPoly(rig, HalfClipSeconds);
    REQUIRE(!mesh.IsNull());
    const PhysicsBodyHandle body = OwnBody(rig, mesh);
    REQUIRE(!body.IsNull());
    const BodyKinematics before = rig.Read(body);
    rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
        component.SetKinematicBonesUpdateType(KinematicBonesUpdateToPhysics::SkipAllBones);
    });
    rig.Frames(1);
    CHECK(Near(TracePlaneX(rig), PerPolyX));

    MovePerPoly(rig, mesh, Vec3d(0.0, 0.0, PerPolyMoveZ), TeleportMode::TeleportPhysics);
    CHECK(rig.Read(body).location == before.location);
    CHECK(Near(TracePlaneX(rig), PerPolyX));
}

// 9.9.1절 PH9e2c: scale을 바꿔도 body는 생성 scale이다(UE UpdateRigidBodyScaling이 per-poly에서
// return). 갱신은 자리만 옮긴다. 다시 만들면 그때 scale이다.
TEST(SkeletalPerPoly_KeepsCreationScale) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnAnimatedPerPoly(rig, 0.0f);
    REQUIRE(!mesh.IsNull());
    rig.Frames(1);
    REQUIRE(Near(TracePlaneX(rig), PerPolyX));

    rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
        CHECK(component.SetRelativeScale(Vec3d(ChangedScale, ChangedScale, ChangedScale)));
    });
    CHECK(Near(TracePlaneX(rig), PerPolyX));
    rig.Frames(1);
    CHECK(Near(TracePlaneX(rig), PerPolyX));

    rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
        component.SetEnablePerPolyCollision(false);
        component.SetEnablePerPolyCollision(true);
    });
    CHECK(Near(TracePlaneX(rig), PerPolyX * ChangedScale));
    rig.Frames(1);
    CHECK(Near(TracePlaneX(rig), PerPolyX * ChangedScale));
}

// 9.9.1절 PH9e2c: 컴포넌트 이동의 teleport 값은 그대로 넘긴다(UE per-poly 갈래). ResetPhysics
// 이동은 순간이동이라 다음 step에 kinematic 속도가 없고, 보통 이동은 속도가 생긴다.
TEST(SkeletalPerPoly_ResetPhysicsMoveTeleports) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnAnimatedPerPoly(rig, 0.0f);
    REQUIRE(!mesh.IsNull());
    const PhysicsBodyHandle body = OwnBody(rig, mesh);
    REQUIRE(!body.IsNull());
    rig.Frames(1);

    MovePerPoly(rig, mesh, Vec3d(0.0, 0.0, PerPolyMoveZ), TeleportMode::ResetPhysics);
    rig.Frames(1);
    CHECK(rig.Read(body).location == Vec3d(0.0, 0.0, PerPolyMoveZ));
    CHECK(rig.Read(body).linearVelocity == Vec3d::Zero());

    MovePerPoly(rig, mesh, Vec3d(0.0, 0.0, -PerPolyMoveZ), TeleportMode::None);
    rig.Frames(1);
    CHECK(rig.Read(body).location == Vec3d::Zero());
    CHECK(rig.Read(body).linearVelocity.z < 0.0);
}

// 9.9.1절 PH9e2c: 뼈 회전을 따른다(arm이 yaw 90이면 평면이 y = 20으로 돈다 — 앞면 −Y). 컴포넌트
// 회전은 형상 그대로 body만 돌린다.
TEST(SkeletalPerPoly_SkinningFollowsRotation) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    auto turned = MakeTurnedArmClip(rig.fixture.allocator, rig.assets.skeleton);
    REQUIRE(turned);
    const ObjectHandle mesh = SpawnAnimatedPerPoly(rig, 0.0f, ArmBinding, turned);
    REQUIRE(!mesh.IsNull());
    rig.Frames(1);
    CHECK(TracePlaneX(rig) < 0.0);
    CHECK(Near(TraceTurnedPlaneY(rig, TurnedProbeX), TurnedArmPlaneY));

    const ObjectHandle plain = SpawnAnimatedPerPoly(rig, 0.0f, {});
    REQUIRE(!plain.IsNull());
    rig.Inspect(plain, [](SkeletalMeshComponent& component) noexcept {
        CHECK(component.SetWorldLocationAndRotation(
            Vec3d(0.0, 0.0, PerPolyMoveZ),
            Rotator<double>(0.0, TurnYawDegrees, 0.0).ToQuaternion()));
    });
    HitResult hit;
    REQUIRE(LineTraceFirst(*rig.fixture.world,
                           Vec3d(PerPolyProbe, 0.0, PerPolyMoveZ + PerPolyProbe),
                           Vec3d(PerPolyProbe, PerPolyRayEnd, PerPolyMoveZ + PerPolyProbe),
                           QueryFilter::ByChannel(CollisionChannel::Visibility), {}, hit));
    CHECK(hit.component == plain);
    CHECK(Near(hit.impactPoint.y, TurnedComponentPlaneY));
}

// 9.9.1절 PH9e2c: 나눈 가중치는 뼈 행렬을 가중 합한다(arm 0.5·root 0.5 — arm 이동의 절반).
TEST(SkeletalPerPoly_SkinningBlendsWeights) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnAnimatedPerPoly(
        rig, HalfClipSeconds, PerPolyBinding{PerPolyArmBone, HalfWeight, true});
    REQUIRE(!mesh.IsNull());
    rig.Frames(1);
    CHECK(Near(TracePlaneX(rig), PerPolyX + (HalfClipArmX - ArmReferenceX) * HalfWeight));
}

// 9.9.1절 PH9e2c: inverse bind가 없으면 갱신하지 못해 쉬는 자세 형상을 두고 Warning
// PerPolySkinningFailed를 연속 실패마다 한 번 낸다. 메시를 바꿔 다시 만들면 갱신하고, 다시 실패하면
// 또 알린다.
TEST(SkeletalPerPoly_SkinningFailureWarnsOnce) {
    PerPolyLogs logs("(PerPolySkinningFailed)");
    REQUIRE(logs.started);
    LogInstallScope installed(logs.logs);
    Ragdoll rig;
    REQUIRE(rig.ready);
    const PerPolyBinding unbound{PerPolyArmBone, 1.0f, false};
    const ObjectHandle mesh = SpawnAnimatedPerPoly(rig, HalfClipSeconds, unbound);
    REQUIRE(!mesh.IsNull());
    rig.Frames(FailureFrames);
    CHECK(logs.Count() == 1u);
    CHECK(Near(TracePlaneX(rig), PerPolyX));

    REQUIRE(ApplyPerPolyMesh(rig, mesh, true, {}, {}, ArmBinding));
    rig.Frames(1);
    CHECK(Near(TracePlaneX(rig), SkinnedPlaneX(HalfClipArmX)));
    CHECK(logs.Count() == 1u);

    REQUIRE(ApplyPerPolyMesh(rig, mesh, true, {}, {}, unbound));
    rig.Frames(FailureFrames);
    CHECK(logs.Count() == 2u);
}

// 9.9.1절 PH9e2c: Static 컴포넌트도 갱신한다(UE per-poly 갈래는 Mobility를 보지 않는다).
TEST(SkeletalPerPoly_StaticComponentUpdates) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh =
        SpawnAnimatedPerPoly(rig, HalfClipSeconds, ArmBinding, {}, ComponentMobility::Static);
    REQUIRE(!mesh.IsNull());
    rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
        CHECK(component.Mobility() == ComponentMobility::Static);
        CHECK(!component.BodyHandle().IsNull());
    });
    rig.Frames(1);
    CHECK(Near(TracePlaneX(rig), SkinnedPlaneX(HalfClipArmX)));
}

} // namespace rocks::test::skeletal_mesh_per_poly_skinning_tests_file

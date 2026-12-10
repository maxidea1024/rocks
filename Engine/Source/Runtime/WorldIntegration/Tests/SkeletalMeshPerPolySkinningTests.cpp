// SkeletalMeshComponent per-poly 충돌 CPU skinning 갱신 시험이다(Docs/Design/PhysicsModule 9.9.1절
// PH9e2c — UE UpdateKinematicBonesToAnim의 per-poly 갈래): 애니메이션 평가 뒤 원천 정점을 지금
// pose로 skinning해 형상을 바꾸고(trace hit가 뼈를 따라감), 컴포넌트 이동은 형상 그대로 body
// transform만 옮긴다. SkipAllBones는 갱신하지 않고, 렌더 상태 없는 World에서도 갱신하며, scale을
// 바꿔도 생성 scale을 쓴다.
#include "SkeletalMeshPerPolyTestSupport.h"

#include <World/Physics/HitResult.h>
#include <World/Physics/QueryFilter.h>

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

// arm에 묶인 원천이 arm을 따라 옮긴 사각형 평면 x다.
constexpr double SkinnedPlaneX(double armX) noexcept {
    return PerPolyX + (armX - ArmReferenceX);
}

// 원천을 arm에 묶은 per-poly 컴포넌트를 만들고 단일 클립을 위치 seconds에 멈춘 채 붙인다(시작
// 평가 — body는 아직 쉬는 자세다).
ObjectHandle SpawnAnimatedPerPoly(Ragdoll& rig, float seconds) noexcept {
    Allocator& allocator = rig.fixture.allocator;
    auto clip = MakeAnimatedClip(allocator, rig.assets.skeleton, rig.assets.Intern("m0"));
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
        },
        {}, PerPolyArmBone);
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

// 클립 위치를 바꾸고 한 프레임 돌린다(애니메이션 평가 뒤 갱신).
void PoseAt(Ragdoll& rig, ObjectHandle mesh, float seconds) noexcept {
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        CHECK(component.SetPosition(seconds, false));
    });
    rig.Frames(1);
}

} // namespace

// 9.9.1절 PH9e2c: 처음 형상은 쉬는 자세이고, 애니메이션 평가 뒤 갱신이 형상을 지금 pose로 맞춘다.
// 뼈가 움직이면 trace hit 자리가 따라가고 body transform은 그대로다. 렌더 상태가 없어도 한다.
TEST(SkeletalPerPoly_SkinningFollowsPose) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnAnimatedPerPoly(rig, HalfClipSeconds);
    REQUIRE(!mesh.IsNull());
    rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
        CHECK(!component.HasSystemState(SystemStateKind::Render));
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

    MoveOptions options;
    options.teleport = TeleportMode::TeleportPhysics;
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        auto moved = component.MoveComponent(Vec3d(0.0, 0.0, PerPolyMoveZ), Quatd(), false, nullptr,
                                             options);
        CHECK(moved && moved.Value());
    });
    CHECK(rig.Read(body).location == before.location);
    CHECK(Near(TracePlaneX(rig), PerPolyX));
}

// 9.9.1절 PH9e2c: scale을 바꿔도 body는 생성 scale이다(UE UpdateRigidBodyScaling이 per-poly에서
// return). 갱신은 자리만 옮긴다.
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
}

} // namespace rocks::test::skeletal_mesh_per_poly_skinning_tests_file

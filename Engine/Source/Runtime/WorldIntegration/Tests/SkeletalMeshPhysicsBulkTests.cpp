// SkeletalMeshComponent 래그돌 일괄 API·나머지 재정의 시험이다(Docs/Design/PhysicsModule 9.5절 7·8
// PH9d3b): 재움·깨움·IsAnyRigidBodyAwake, Below 힘·충격량·속도, 모든 body 선·각속도, 모든 body
// 위치·회전·delta, 질량 합·질량 scale·body 중력, 충돌 통지(컴포넌트 값 AND·모든 body·뼈
// 하나·Below), object type·응답 바뀜, 재질 override, 깨움 이벤트(body마다·루트 body 값).
#include "RagdollTestSupport.h"

#include <World/Physics/HitResult.h>
#include <World/Physics/QueryFilter.h>
#include <World/Physics/QueryParams.h>
#include <World/Physics/WorldCollision.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <World/Primitives/ShapeComponent.generated.h>

namespace rocks::test::skeletal_mesh_physics_bulk_tests_file {

using ragdoll_test_support::ArmBody;
using ragdoll_test_support::BodyRadius;
using ragdoll_test_support::BoneSpacing;
using ragdoll_test_support::FrameSeconds;
using ragdoll_test_support::HandBody;
using ragdoll_test_support::Near;
using ragdoll_test_support::Ragdoll;
using ragdoll_test_support::RootBody;
using ragdoll_test_support::TestBodies;
using skinned_mesh_component_tests_file::EmptyActor;

namespace {

// 충격량·속도(cm/s)·가속도(cm/s²) 값이다.
constexpr double KickSpeed = 100.0;
constexpr double SetSpeed = 50.0;
constexpr double PushAcceleration = 600.0;
// 각속도(도/s)이자 회전 시험의 목표 각(도)이다.
constexpr double SpinDegrees = 90.0;
// 회전 곱 순서를 가르려고 루트·arm을 미리 돌리는 각(도)이다.
constexpr double TiltDegrees = 30.0;
// 감쇠·적분 오차를 넘는 상대 허용 오차다.
constexpr double SpeedTolerance = 0.02;
// 모든 body 자세 시험의 목표 높이와 delta(cm)다.
constexpr double LiftHeight = 100.0;
constexpr double DropDelta = -50.0;
// 회전 비교 허용 오차(|dot| 기준)다.
constexpr double RotationTolerance = 1.0e-6;
// 질량 배율이다.
constexpr float BulkMassScale = 2.0f;
// 떨어지는 프레임 수(바닥에 닿기까지 충분)와 바닥 값(cm)이다.
constexpr int FallFrames = 45;
constexpr double FloorTop = -20.0;
constexpr double FloorHalfHeight = 10.0;
constexpr double FloorHalfWidth = 500.0;
// 떠 있는 body가 잠들기까지 충분한 프레임 수다(PhysicsSleepTests SleepSteps와 같다).
constexpr int SleepFrames = 45;
// 중력 시험에서 떨어졌다고 보는 거리(cm)다.
constexpr double FallenDepth = 1.0;
// 질의 길이(cm)다.
constexpr double TraceReach = 50.0;
// override 재질 에셋과 표면 번호다.
constexpr AssetId SurfaceAsset{Guid{0x42554c4b00000000ull, 1}};
constexpr uint8 BulkSurface = 7;

// 이벤트 수다(처리기는 capture 없이 센다).
struct Counts {
    static inline int wakes = 0;
    static inline int sleeps = 0;
    static inline int hits[TestBodies] = {};
    static inline int otherHits = 0;

    static void Reset() noexcept {
        wakes = 0;
        sleeps = 0;
        otherHits = 0;
        for (int& count : hits) {
            count = 0;
        }
    }
};

bool NearSpeed(double value, double expected) noexcept {
    return math::Abs(value - expected) <= math::Abs(expected) * SpeedTolerance;
}

bool SameRotation(const Quatd& a, const Quatd& b) noexcept {
    const double dot = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
    return math::Abs(math::Abs(dot) - 1.0) <= RotationTolerance;
}

bool NearLocation(const Vec3d& value, const Vec3d& expected) noexcept {
    return Near(value.x, expected.x) && Near(value.y, expected.y) && Near(value.z, expected.z);
}

PhysicsBodyHandle BodyOf(Ragdoll& rig, ObjectHandle mesh, int32 body) noexcept {
    PhysicsBodyHandle handle;
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        REQUIRE(component.PhysicsBodies().Size() > static_cast<usize>(body));
        handle = component.PhysicsBodies()[static_cast<usize>(body)];
    });
    return handle;
}

// constraint 없는 래그돌이다. gravity면 중력을 받고, simulate면 Default body(root)도
// 시뮬레이션한다. rootWakeEvents·armWakeEvents는 에셋 body의 generateWakeEvents다.
ObjectHandle SpawnLoose(Ragdoll& rig, bool gravity, bool simulate, bool rootWakeEvents = false,
                        bool armWakeEvents = false) noexcept {
    SharedPtr<PhysicsAssetShared> physics =
        rig.MakeMutablePhysics(BodyCollisionResponse::Enabled, false);
    if (!physics) {
        return {};
    }

    physics->bodies[RootBody].settings.generateWakeEvents = rootWakeEvents;
    physics->bodies[ArmBody].settings.generateWakeEvents = armWakeEvents;
    return rig.Spawn(
        [&](SkeletalMeshComponent& component) noexcept {
            component.SetEnableGravity(gravity);
            component.SetSimulatePhysics(simulate);
            (void)component.componentWake.TryAddLambda(
                [](WeakObjectRef<PrimitiveComponent>) noexcept { ++Counts::wakes; });
            (void)component.componentSleep.TryAddLambda(
                [](WeakObjectRef<PrimitiveComponent>) noexcept { ++Counts::sleeps; });
            (void)component.componentHit.TryAddLambda(
                [](WeakObjectRef<PrimitiveComponent>, WeakObjectRef<Actor>,
                   WeakObjectRef<PrimitiveComponent>, Vec3d, const HitResult& hit) noexcept {
                    if (hit.myItem >= 0 && static_cast<usize>(hit.myItem) < TestBodies) {
                        ++Counts::hits[hit.myItem];
                    } else {
                        ++Counts::otherHits;
                    }
                });
        },
        SharedPtr<const PhysicsAssetShared>(Move(physics)));
}

// 래그돌 아래 넓은 Static 바닥 상자다(윗면 FloorTop). 시험 World의 profile 표가 비어 있어 충돌
// 값을 직접 넣는다(모든 채널 Block, WorldStatic).
bool SpawnFloor(Ragdoll& rig) noexcept {
    auto actor = rig.fixture.world->SpawnActor<EmptyActor>(SpawnParams{});
    if (!actor) {
        return false;
    }

    auto added = rig.fixture.world->AddComponent<BoxComponent>(actor.Value());
    if (!added) {
        return false;
    }

    auto configured =
        rig.fixture.world->With<BoxComponent>(added.Value(), [](BoxComponent& box) noexcept {
            const bool placed =
                box.SetBoxExtent(Vec3d(FloorHalfWidth, FloorHalfWidth, FloorHalfHeight)).IsOk() &&
                box.SetRelativeLocation(Vec3d(0.0, 0.0, FloorTop - FloorHalfHeight)).IsOk() &&
                box.SetCollisionEnabled(CollisionEnabled::QueryAndPhysics).IsOk() &&
                box.SetCollisionObjectType(CollisionChannel::WorldStatic).IsOk() &&
                box.SetCollisionResponseToAllChannels(CollisionResponse::Block).IsOk();
            box.SetMobility(ComponentMobility::Static);
            return placed;
        });
    return configured && configured.Value();
}

SoftObjectRef<Object> MaterialRef(Allocator& allocator, AssetId asset) noexcept {
    SoftObjectRef<Object> value(allocator);
    if (!asset.IsNull()) {
        (void)value.TryAssign(asset, {});
    }

    return value;
}

// 뼈 x 자리를 위에서 아래로 질의한다(hit 물리 재질 포함).
bool TraceBone(Ragdoll& rig, double x, const QueryFilter& filter, HitResult& hit) noexcept {
    QueryParams params;
    params.returnPhysicalMaterial = true;
    return LineTraceFirst(*rig.fixture.world, Vec3d(x, 0.0, TraceReach), Vec3d(x, 0.0, -TraceReach),
                          filter, params, hit);
}

} // namespace

// 재우기·깨우기는 handle 있는 모든 body다. IsAnyRigidBodyAwake는 시뮬레이션 중이고 깨어 있는
// body만 본다(Kinematic만 남으면 깨워도 거짓 — UE IsInstanceAwake).
TEST(SkeletalPhysics_BulkSleepAndWake) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnLoose(rig, false, true);
    REQUIRE(!mesh.IsNull());
    const PhysicsBodyHandle root = BodyOf(rig, mesh, RootBody);
    const PhysicsBodyHandle arm = BodyOf(rig, mesh, ArmBody);
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        CHECK(component.IsAnyRigidBodyAwake());
        component.PutAllRigidBodiesToSleep();
        CHECK(!component.IsAnyRigidBodyAwake());
        CHECK(!rig.Read(root).awake && !rig.Read(arm).awake);
        component.WakeAllRigidBodies();
        CHECK(component.IsAnyRigidBodyAwake());
        CHECK(rig.Read(root).awake && rig.Read(arm).awake);

        component.SetAllBodiesSimulatePhysics(false);
        component.WakeAllRigidBodies();
        CHECK(!component.IsAnyRigidBodyAwake());
    });
}

// Below 힘·충격량은 그 뼈와 자손 body다(includeSelf 거짓이면 자기 body 빼기, None이면 모든 body).
// kinematic body(hand)는 바뀌지 않는다. Below 속도는 뼈 body가 있을 때만이고, 뼈 속도는 그 body
// 값이다.
TEST(SkeletalPhysics_BulkForcesAndVelocityBelow) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnLoose(rig, false, true);
    REQUIRE(!mesh.IsNull());
    const PhysicsBodyHandle root = BodyOf(rig, mesh, RootBody);
    const PhysicsBodyHandle arm = BodyOf(rig, mesh, ArmBody);
    const PhysicsBodyHandle hand = BodyOf(rig, mesh, HandBody);
    const Name rootName = rig.assets.Intern("root");
    const Name armName = rig.assets.Intern("arm");
    const Vec3d kick(0.0, 0.0, KickSpeed);

    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        component.AddImpulseToAllBodiesBelow(kick, armName, true);
    });
    rig.Frames(1);
    CHECK(NearSpeed(rig.Read(arm).linearVelocity.z, KickSpeed));
    CHECK(Near(rig.Read(root).linearVelocity.z, 0.0));
    CHECK(Near(rig.Read(hand).linearVelocity.z, 0.0));

    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        component.SetAllPhysicsLinearVelocity(Vec3d::Zero());
        component.AddImpulseToAllBodiesBelow(kick, Name(), true);
    });
    rig.Frames(1);
    CHECK(NearSpeed(rig.Read(arm).linearVelocity.z, KickSpeed));
    CHECK(NearSpeed(rig.Read(root).linearVelocity.z, KickSpeed));

    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        component.SetAllPhysicsLinearVelocity(Vec3d::Zero());
        component.AddImpulseToAllBodiesBelow(kick, rootName, true, false);
    });
    rig.Frames(1);
    CHECK(NearSpeed(rig.Read(arm).linearVelocity.z, KickSpeed));
    CHECK(Near(rig.Read(root).linearVelocity.z, 0.0));

    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        component.SetAllPhysicsLinearVelocity(Vec3d::Zero());
        component.AddForceToAllBodiesBelow(Vec3d(0.0, 0.0, PushAcceleration), rootName, true);
    });
    rig.Frames(1);
    CHECK(NearSpeed(rig.Read(arm).linearVelocity.z, PushAcceleration * FrameSeconds));
    CHECK(NearSpeed(rig.Read(root).linearVelocity.z, PushAcceleration * FrameSeconds));
    CHECK(Near(rig.Read(hand).linearVelocity.z, 0.0));

    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        const Vec3d armVelocity = rig.Read(arm).linearVelocity;
        CHECK(component.GetBoneLinearVelocity(armName).z == armVelocity.z);
        CHECK(component.GetBoneLinearVelocity(Name()).z == rig.Read(root).linearVelocity.z);
        CHECK(component.GetBoneLinearVelocity(rig.assets.Intern("missing")).z == 0.0);

        component.SetAllBodiesBelowLinearVelocity(armName, Vec3d(SetSpeed, 0.0, 0.0));
        CHECK(Near(rig.Read(arm).linearVelocity.x, SetSpeed));
        CHECK(Near(rig.Read(root).linearVelocity.x, 0.0));
        component.SetAllBodiesBelowLinearVelocity(rig.assets.Intern("nobody"),
                                                  Vec3d(-SetSpeed, 0.0, 0.0));
        CHECK(Near(rig.Read(arm).linearVelocity.x, SetSpeed));
    });
}

// 모든 body 선속도는 시뮬레이션 body마다다(addToCurrent면 더한다). 각속도는 도/s 입력을 rad/s로
// 넣는다.
TEST(SkeletalPhysics_BulkAllVelocities) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnLoose(rig, false, true);
    REQUIRE(!mesh.IsNull());
    const PhysicsBodyHandle root = BodyOf(rig, mesh, RootBody);
    const PhysicsBodyHandle arm = BodyOf(rig, mesh, ArmBody);
    const PhysicsBodyHandle hand = BodyOf(rig, mesh, HandBody);
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        component.SetAllPhysicsLinearVelocity(Vec3d(SetSpeed, 0.0, 0.0));
        CHECK(Near(rig.Read(root).linearVelocity.x, SetSpeed));
        CHECK(Near(rig.Read(arm).linearVelocity.x, SetSpeed));
        CHECK(Near(rig.Read(hand).linearVelocity.x, 0.0));
        component.SetAllPhysicsLinearVelocity(Vec3d(SetSpeed, 0.0, 0.0), true);
        CHECK(Near(rig.Read(root).linearVelocity.x, SetSpeed * 2.0));
        CHECK(Near(rig.Read(arm).linearVelocity.x, SetSpeed * 2.0));

        component.SetAllPhysicsAngularVelocityInDegrees(Vec3d(0.0, 0.0, SpinDegrees));
        const double radians = math::DegreesToRadians(SpinDegrees);
        CHECK(Near(rig.Read(root).angularVelocityRadians.z, radians));
        CHECK(Near(rig.Read(arm).angularVelocityRadians.z, radians));
    });
}

// 모든 body 자세는 루트 body 기준이다: 위치는 같은 차로 옮기고, 회전은 다른 body 회전 오른쪽에
// inv(루트 회전) × 목표를 곱하며 위치는 그대로 두고(UE), delta는 회전 왼쪽 곱과 위치 더하기다.
// 루트·arm을 서로 다른 축으로 미리 돌려 두어 곱 순서가 틀리면 arm 회전이 달라진다. 컴포넌트는
// 루트 body를 따라온다. 비유한 입력은 아무것도 옮기지 않는다.
TEST(SkeletalPhysics_BulkAllTransforms) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnLoose(rig, false, true);
    REQUIRE(!mesh.IsNull());
    const PhysicsBodyHandle root = BodyOf(rig, mesh, RootBody);
    const PhysicsBodyHandle arm = BodyOf(rig, mesh, ArmBody);
    auto turn = Quatd::TryFromAxisAngle(Vec3d(0.0, 0.0, 1.0), math::DegreesToRadians(SpinDegrees));
    auto rootTilt =
        Quatd::TryFromAxisAngle(Vec3d(0.0, 1.0, 0.0), math::DegreesToRadians(TiltDegrees));
    auto armTilt =
        Quatd::TryFromAxisAngle(Vec3d(1.0, 0.0, 0.0), math::DegreesToRadians(TiltDegrees));
    REQUIRE(turn && rootTilt && armTilt);
    rig.Scene().SetBodyTransform(root, Transform(rootTilt.Value(), Vec3d::Zero(), Vec3d::One()),
                                 TeleportMode::TeleportPhysics);
    rig.Scene().SetBodyTransform(
        arm, Transform(armTilt.Value(), Vec3d(BoneSpacing, 0.0, 0.0), Vec3d::One()),
        TeleportMode::TeleportPhysics);

    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        component.SetAllPhysicsPosition(Vec3d(0.0, 0.0, LiftHeight));
        CHECK(NearLocation(rig.Read(root).location, Vec3d(0.0, 0.0, LiftHeight)));
        CHECK(NearLocation(rig.Read(arm).location, Vec3d(BoneSpacing, 0.0, LiftHeight)));
        CHECK(NearLocation(component.WorldLocation(), Vec3d(0.0, 0.0, LiftHeight)));
        CHECK(SameRotation(rig.Read(arm).rotation, armTilt.Value()));

        component.SetAllPhysicsRotation(turn.Value());
        const Quatd armTurned = armTilt.Value() * rootTilt.Value().Conjugate() * turn.Value();
        CHECK(SameRotation(rig.Read(root).rotation, turn.Value()));
        CHECK(SameRotation(rig.Read(arm).rotation, armTurned));
        CHECK(NearLocation(rig.Read(arm).location, Vec3d(BoneSpacing, 0.0, LiftHeight)));
        CHECK(SameRotation(component.WorldQuaternion(), turn.Value()));

        const Quatd delta = turn.Value().Conjugate();
        component.ApplyDeltaToAllPhysicsTransforms(Vec3d(0.0, 0.0, DropDelta), delta);
        CHECK(NearLocation(rig.Read(root).location, Vec3d(0.0, 0.0, LiftHeight + DropDelta)));
        CHECK(
            NearLocation(rig.Read(arm).location, Vec3d(BoneSpacing, 0.0, LiftHeight + DropDelta)));
        CHECK(SameRotation(rig.Read(root).rotation, Quatd::Identity()));
        CHECK(SameRotation(rig.Read(arm).rotation, delta * armTurned));
        CHECK(NearLocation(component.WorldLocation(), Vec3d(0.0, 0.0, LiftHeight + DropDelta)));

        const double nan = platform::PlatformMath::QuietNaN<double>();
        component.SetAllPhysicsPosition(Vec3d(nan, 0.0, 0.0));
        component.SetAllPhysicsRotation(Quatd(0.0, 0.0, 0.0, 0.0));
        component.ApplyDeltaToAllPhysicsTransforms(Vec3d(0.0, nan, 0.0), Quatd::Identity());
        CHECK(NearLocation(rig.Read(root).location, Vec3d(0.0, 0.0, LiftHeight + DropDelta)));
        CHECK(SameRotation(rig.Read(root).rotation, Quatd::Identity()));
    });
}

// 물리 상태가 없으면(NoCollision) 일괄 API는 무동작·0·거짓·null이다. 루트 body 값이 없어
// SetGenerateWakeEvents·SetNotifyRigidBodyCollision도 아무것도 바꾸지 않는다.
TEST(SkeletalPhysics_BulkWithoutPhysicsState) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = rig.Spawn([](SkeletalMeshComponent& component) noexcept {
        CHECK(component.SetCollisionEnabled(CollisionEnabled::NoCollision));
    });
    REQUIRE(!mesh.IsNull());
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        REQUIRE(component.PhysicsBodies().IsEmpty());
        const Vec3d start = component.WorldLocation();
        const Quatd startRotation = component.WorldQuaternion();
        auto turn =
            Quatd::TryFromAxisAngle(Vec3d(0.0, 0.0, 1.0), math::DegreesToRadians(SpinDegrees));
        REQUIRE(turn);

        component.SetAllPhysicsPosition(Vec3d(0.0, 0.0, LiftHeight));
        component.SetAllPhysicsRotation(turn.Value());
        component.ApplyDeltaToAllPhysicsTransforms(Vec3d(0.0, 0.0, DropDelta), turn.Value());
        CHECK(NearLocation(component.WorldLocation(), start));
        CHECK(SameRotation(component.WorldQuaternion(), startRotation));

        component.PutAllRigidBodiesToSleep();
        component.SetAllPhysicsLinearVelocity(Vec3d(SetSpeed, 0.0, 0.0));
        component.SetAllMassScale(BulkMassScale);
        component.SetAllUseCCD(true);
        CHECK(!component.IsAnyRigidBodyAwake());
        CHECK(component.GetBoneLinearVelocity(Name()) == Vec3d::Zero());
        CHECK(component.GetBodyInstanceSettings() == nullptr);
        CHECK(!component.IsBodyGravityEnabled(Name()));

        component.SetGenerateWakeEvents(true);
        CHECK(!component.GetGenerateWakeEvents());
        component.SetNotifyRigidBodyCollision(true);
        component.SetBodyNotifyRigidBodyCollision(true);
        CHECK(!component.GetBodySettings().notifyRigidBodyCollision);
    });
}

// 질량 합은 Below body 질량의 합이고, 질량 배율은 handle 있는 모든 body다(비유한 값은 무시). body
// 중력은 body 하나의 값이고(None은 루트 body), Below 중력은 자손 body까지다.
TEST(SkeletalPhysics_BulkMassAndGravity) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnLoose(rig, true, true);
    REQUIRE(!mesh.IsNull());
    const PhysicsBodyHandle root = BodyOf(rig, mesh, RootBody);
    const PhysicsBodyHandle arm = BodyOf(rig, mesh, ArmBody);
    const PhysicsBodyHandle hand = BodyOf(rig, mesh, HandBody);
    const Name rootName = rig.assets.Intern("root");
    const Name armName = rig.assets.Intern("arm");
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        const double rootMass = rig.Read(root).mass;
        const double armMass = rig.Read(arm).mass;
        const double handMass = rig.Read(hand).mass;
        CHECK(Near(component.GetTotalMassBelowBone(rootName), rootMass + armMass + handMass));
        CHECK(Near(component.GetTotalMassBelowBone(armName), armMass + handMass));
        CHECK(Near(component.GetTotalMassBelowBone(Name()), component.GetMass()));

        component.SetAllMassScale(BulkMassScale);
        CHECK(Near(rig.Read(root).mass, rootMass * BulkMassScale));
        CHECK(Near(rig.Read(arm).mass, armMass * BulkMassScale));
        component.SetAllMassScale(platform::PlatformMath::QuietNaN<float>());
        CHECK(Near(rig.Read(root).mass, rootMass * BulkMassScale));
        REQUIRE(component.GetBodyInstanceSettings(armName) != nullptr);
        CHECK(Near(component.GetBodyInstanceSettings(armName)->massScale, BulkMassScale));
        CHECK(!component.GetBodyInstanceSettings(armName)->continuousCollision);
        component.SetAllUseCCD(true);
        CHECK(component.GetBodyInstanceSettings(rootName)->continuousCollision);
        CHECK(component.GetBodyInstanceSettings(armName)->continuousCollision);
        CHECK(component.GetBodyInstanceSettings(rig.assets.Intern("nobody")) == nullptr);

        component.SetEnableBodyGravity(false, armName);
        CHECK(!component.IsBodyGravityEnabled(armName));
        CHECK(component.IsBodyGravityEnabled(Name()));
        CHECK(component.IsGravityEnabled());
    });
    rig.Frames(FallFrames);
    CHECK(rig.Read(root).location.z < -FallenDepth);
    CHECK(Near(rig.Read(arm).location.z, 0.0));

    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        component.SetEnableGravityOnAllBodiesBelow(false, rootName);
        CHECK(!component.IsBodyGravityEnabled(rootName));
        CHECK(!component.IsBodyGravityEnabled(armName));
        CHECK(!component.IsBodyGravityEnabled(rig.assets.Intern("nobody")));
        component.SetEnableBodyGravity(true, armName);
        CHECK(component.IsBodyGravityEnabled(armName));
    });
}

// body 접촉 hit는 body 값과 컴포넌트 값의 AND다: SetNotifyRigidBodyCollision은 컴포넌트 값이
// 거짓이면 hit를 켜지 못한다(UE). SetAllBodiesNotifyRigidBodyCollision은 둘 다 켠다. 뼈
// 하나·Below로 끈 body는 hit가 없다.
TEST(SkeletalPhysics_BulkNotifyCollision) {
    const auto fall = [](auto&& configure) noexcept {
        Ragdoll rig;
        REQUIRE(rig.ready);
        REQUIRE(SpawnFloor(rig));
        const ObjectHandle mesh = SpawnLoose(rig, true, true);
        REQUIRE(!mesh.IsNull());
        rig.Inspect(mesh,
                    [&](SkeletalMeshComponent& component) noexcept { configure(rig, component); });
        Counts::Reset();
        rig.Frames(FallFrames);
    };

    fall([](Ragdoll&, SkeletalMeshComponent& component) noexcept {
        CHECK(!component.GetBodySettings().notifyRigidBodyCollision);
        component.SetNotifyRigidBodyCollision(true);
        CHECK(!component.GetBodySettings().notifyRigidBodyCollision);
    });
    CHECK(Counts::hits[ArmBody] == 0 && Counts::hits[RootBody] == 0);

    fall([](Ragdoll&, SkeletalMeshComponent& component) noexcept {
        component.SetAllBodiesNotifyRigidBodyCollision(true);
        CHECK(component.GetBodySettings().notifyRigidBodyCollision);
    });
    CHECK(Counts::hits[ArmBody] > 0 && Counts::hits[RootBody] > 0);
    CHECK(Counts::hits[HandBody] == 0 && Counts::otherHits == 0);

    fall([](Ragdoll& rig, SkeletalMeshComponent& component) noexcept {
        component.SetAllBodiesNotifyRigidBodyCollision(true);
        component.SetBodyNotifyRigidBodyCollision(false, rig.assets.Intern("arm"));
    });
    CHECK(Counts::hits[ArmBody] == 0 && Counts::hits[RootBody] > 0);

    fall([](Ragdoll& rig, SkeletalMeshComponent& component) noexcept {
        component.SetAllBodiesNotifyRigidBodyCollision(true);
        component.SetNotifyRigidBodyCollisionBelow(false, rig.assets.Intern("root"), false);
    });
    CHECK(Counts::hits[ArmBody] == 0 && Counts::hits[RootBody] > 0);

    fall([](Ragdoll&, SkeletalMeshComponent& component) noexcept {
        component.SetAllBodiesNotifyRigidBodyCollision(true);
        component.SetBodyNotifyRigidBodyCollision(false);
    });
    CHECK(Counts::hits[ArmBody] > 0 && Counts::hits[RootBody] == 0);
}

// object type·응답이 바뀌면 모든 body 필터가 바뀐다(UE OnComponentCollisionSettingsChanged). 응답
// Disabled body(hand)는 PhysicsOnly라 질의에 맞지 않는다.
TEST(SkeletalPhysics_BulkCollisionChange) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = rig.Spawn([](SkeletalMeshComponent&) noexcept {},
                                        rig.MakePhysics(BodyCollisionResponse::Disabled, false));
    REQUIRE(!mesh.IsNull());
    const QueryFilter vehicles =
        QueryFilter::ByObjectTypes(CollisionObjectTypeBit(CollisionChannel::Vehicle));
    const QueryFilter visibility = QueryFilter::ByChannel(CollisionChannel::Visibility);
    HitResult hit;
    CHECK(!TraceBone(rig, BoneSpacing, vehicles, hit));
    CHECK(TraceBone(rig, BoneSpacing, visibility, hit));

    rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
        CHECK(component.SetCollisionObjectType(CollisionChannel::Vehicle));
    });
    REQUIRE(TraceBone(rig, BoneSpacing, vehicles, hit));
    CHECK(hit.component == mesh && hit.item == ArmBody);
    REQUIRE(TraceBone(rig, 0.0, vehicles, hit));
    CHECK(hit.item == RootBody);
    CHECK(!TraceBone(rig, BoneSpacing * 2.0, vehicles, hit));

    rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
        CHECK(component.SetCollisionResponseToChannel(CollisionChannel::Visibility,
                                                      CollisionResponse::Ignore));
    });
    CHECK(!TraceBone(rig, BoneSpacing, visibility, hit));
    CHECK(!TraceBone(rig, 0.0, visibility, hit));
}

// 재질 override가 오면 모든 body 재질이 바뀌고(UE UpdatePhysicalMaterials), 지우면 body 재질로
// 돌아간다(질의 hit 표면·재질 에셋).
TEST(SkeletalPhysics_BulkMaterialOverride) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = rig.Spawn();
    REQUIRE(!mesh.IsNull());
    const QueryFilter visibility = QueryFilter::ByChannel(CollisionChannel::Visibility);
    HitResult hit;
    REQUIRE(TraceBone(rig, BoneSpacing, visibility, hit));
    CHECK(hit.surfaceType == 0 && hit.physicalMaterial.IsNull());

    BodyMaterial surface;
    surface.surfaceType = BulkSurface;
    surface.source = SurfaceAsset;
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        CHECK(component.SetPhysMaterialOverride(MaterialRef(rig.fixture.allocator, SurfaceAsset)));
        CHECK(component.ApplyOverrideBodyMaterial(SurfaceAsset, &surface));
    });
    REQUIRE(TraceBone(rig, BoneSpacing, visibility, hit));
    CHECK(hit.surfaceType == BulkSurface && hit.physicalMaterial == SurfaceAsset);
    REQUIRE(TraceBone(rig, 0.0, visibility, hit));
    CHECK(hit.item == RootBody && hit.surfaceType == BulkSurface);

    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        CHECK(component.SetPhysMaterialOverride(MaterialRef(rig.fixture.allocator, AssetId{})));
    });
    REQUIRE(TraceBone(rig, BoneSpacing, visibility, hit));
    CHECK(hit.surfaceType == 0 && hit.physicalMaterial.IsNull());
}

// 깨움·잠듦 이벤트는 body마다 하나다(UE 5.8 OnSyncBodies). 거르는 값은 루트 body의
// generateWakeEvents다(다른 body 값·컴포넌트 영속 값이 아니다). SetGenerateWakeEvents는 루트 body
// 값을 바꾼다. 컴포넌트 영속 값은 skeletal API로 참이 되지 않아(setter가 루트 body로 간다)
// "컴포넌트 참·루트 거짓" 방향은 직렬화 값으로만 생긴다 — 여기서는 "루트 참·컴포넌트 거짓"과 "arm
// 참·루트 거짓"으로 판정 값이 루트 body임을 본다.
TEST(SkeletalPhysics_BulkWakeEvents) {
    {
        Ragdoll rig;
        REQUIRE(rig.ready);
        const ObjectHandle mesh = SpawnLoose(rig, false, true, true, false);
        REQUIRE(!mesh.IsNull());
        Counts::Reset();
        rig.Frames(SleepFrames);
        CHECK(Counts::sleeps == 2);
        CHECK(Counts::wakes == 0);
        rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
            CHECK(component.GetGenerateWakeEvents());
            CHECK(!component.GetBodySettings().generateWakeEvents);
            component.AddForceToAllBodiesBelow(Vec3d::Zero());
        });
        rig.Frames(1);
        CHECK(Counts::wakes == 2);
    }

    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnLoose(rig, false, true, false, true);
    REQUIRE(!mesh.IsNull());
    Counts::Reset();
    rig.Frames(SleepFrames);
    CHECK(Counts::sleeps == 0);
    rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
        CHECK(!component.IsAnyRigidBodyAwake());
        CHECK(!component.GetGenerateWakeEvents());
        component.SetGenerateWakeEvents(true);
        CHECK(component.GetGenerateWakeEvents());
        CHECK(!component.GetBodySettings().generateWakeEvents);
        component.AddForceToAllBodiesBelow(Vec3d::Zero());
    });
    rig.Frames(1);
    CHECK(Counts::wakes == 2);
}

} // namespace rocks::test::skeletal_mesh_physics_bulk_tests_file

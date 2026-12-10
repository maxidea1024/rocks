// SkeletalMeshComponent의 PrimitiveComponent 경로 시험이다(Docs/Design/PhysicsModule 9.5절 8
// PH9d3a): 컴포넌트 단위 body API가 루트 body로 가는지(충격량·속도·깨움·질량 중심), 루트 body 값
// setter·getter와 장면 값, 루트 body 형상이 없을 때 값만 바꿈, 물리 상태가 없을 때 무동작·0·경고
// 없음, body 전환과 경고 판정, 재생성 뒤 에셋 값, 질량 합, radial 질량 비례·ignore 표지, 중력
// AND, 이동 컴포넌트식 호출, 뼈 이름 body handle.
#include "RagdollTestSupport.h"

#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>

namespace rocks::test::skeletal_mesh_physics_route_tests_file {

using ragdoll_test_support::ArmBody;
using ragdoll_test_support::FrameSeconds;
using ragdoll_test_support::HandBody;
using ragdoll_test_support::Near;
using ragdoll_test_support::Ragdoll;
using ragdoll_test_support::RootBody;

namespace {

// 충격량·속도 값(cm/s)과 radial 세기다.
constexpr double KickSpeed = 100.0;
constexpr double SetSpeed = 50.0;
constexpr double RadialStrength = 600.0;
constexpr double RadialRadius = 1000.0;
// radial 원점은 래그돌 아래 이만큼(cm)이다(모든 body가 위로 밀린다).
constexpr double RadialDepth = 200.0;
// 질량 override 값(kg)이다(arm·root가 서로 다른 질량).
constexpr float ArmMass = 3.0f;
constexpr float RootMass = 1.0f;
constexpr float RootOverrideMass = 5.0f;
// body 값 setter 시험 값이다.
constexpr float RouteDamping = 0.5f;
constexpr float RouteMassScale = 2.0f;
constexpr float RouteMaxAngularDegrees = 90.0f;
// 루트 body만 크게 감쇠해 arm과 속도가 갈리게 하는 값(1/s)과 그 판정 비율이다.
constexpr float HighDamping = 10.0f;
constexpr double DampedRatio = 0.9;
// 질량 중심 이동(cm)이다.
constexpr double CenterOfMassOffset = 1.0;
// 감쇠·적분 오차를 넘는 상대 허용 오차다.
constexpr double SpeedTolerance = 0.02;

bool NearSpeed(double value, double expected) noexcept {
    return math::Abs(value - expected) <= math::Abs(expected) * SpeedTolerance;
}

PhysicsBodyHandle BodyOf(Ragdoll& rig, ObjectHandle mesh, int32 body) noexcept {
    PhysicsBodyHandle handle;
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        REQUIRE(component.PhysicsBodies().Size() > static_cast<usize>(body));
        handle = component.PhysicsBodies()[static_cast<usize>(body)];
    });
    return handle;
}

// 잘못된 물리 호출 경고(PrimitiveComponent::WarnInvalidPhysicsOperation)의 진단 코드별 수다.
class RouteWarnings final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        const StringView message(event.message);
        if (message.Contains("(PhysicsOperationWithoutSimulation)",
                             StringComparison::CaseSensitive)) {
            ++withoutSimulation;
        } else if (message.Contains("(StaticComponentMoved)", StringComparison::CaseSensitive)) {
            ++notMovable;
        }

        return Result<void>::Success();
    }

    uint32 withoutSimulation = 0;
    uint32 notMovable = 0;
};

// 중력이 없고 constraint가 없는 래그돌이다. arm·root body 질량은 서로 다르다.
ObjectHandle SpawnFloating(Ragdoll& rig) noexcept {
    SharedPtr<PhysicsAssetShared> physics =
        rig.MakeMutablePhysics(BodyCollisionResponse::Enabled, false);
    if (!physics) {
        return {};
    }

    physics->bodies[ArmBody].settings.overrideMass = true;
    physics->bodies[ArmBody].settings.massInKgOverride = ArmMass;
    physics->bodies[RootBody].settings.overrideMass = true;
    physics->bodies[RootBody].settings.massInKgOverride = RootMass;
    return rig.Spawn(
        [](SkeletalMeshComponent& component) noexcept { component.SetEnableGravity(false); },
        SharedPtr<const PhysicsAssetShared>(Move(physics)));
}

} // namespace

// 컴포넌트 단위 충격량·속도·깨움·질량 중심은 루트 body다(UE GetBodyInstance()). 다른 시뮬레이션
// body(arm)는 받지 않는다.
TEST(SkeletalPhysics_RouteToRootBody) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnFloating(rig);
    REQUIRE(!mesh.IsNull());
    const PhysicsBodyHandle root = BodyOf(rig, mesh, RootBody);
    const PhysicsBodyHandle arm = BodyOf(rig, mesh, ArmBody);
    rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
        component.SetSimulatePhysics(true);
        REQUIRE(component.IsSimulatingPhysics());
        component.AddImpulse(Vec3d(0.0, 0.0, KickSpeed), true);
    });
    rig.Frames(1);
    CHECK(NearSpeed(rig.Read(root).linearVelocity.z, KickSpeed));
    CHECK(Near(rig.Read(arm).linearVelocity.z, 0.0));
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        CHECK(NearSpeed(component.GetPhysicsLinearVelocity().z, KickSpeed));
        const BodyKinematics kinematics = rig.Read(root);
        CHECK(Near(component.GetCenterOfMass().x, kinematics.centerOfMass.x));
        CHECK(Near(component.GetCenterOfMass().z, kinematics.centerOfMass.z));
        CHECK(component.GetInertiaTensor().x == kinematics.inertia.x);

        component.SetPhysicsLinearVelocity(Vec3d(SetSpeed, 0.0, 0.0));
        CHECK(Near(rig.Read(root).linearVelocity.x, SetSpeed));
        CHECK(Near(rig.Read(arm).linearVelocity.x, 0.0));

        CHECK(component.RigidBodyIsAwake());
        component.PutRigidBodyToSleep();
        CHECK(!component.RigidBodyIsAwake() && !rig.Read(root).awake);
        CHECK(rig.Read(arm).awake);
        component.WakeRigidBody();
        CHECK(component.RigidBodyIsAwake());
    });
}

// body 값 setter·getter는 루트 body 실행 값이다. 컴포넌트 영속 값(GetBodySettings)은 그대로다.
TEST(SkeletalPhysics_RouteRootBodySettings) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnFloating(rig);
    REQUIRE(!mesh.IsNull());
    const PhysicsBodyHandle root = BodyOf(rig, mesh, RootBody);
    const PhysicsBodyHandle arm = BodyOf(rig, mesh, ArmBody);
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        const float componentDamping = component.GetBodySettings().linearDamping;
        component.SetLinearDamping(RouteDamping);
        component.SetAngularDamping(RouteDamping);
        CHECK(component.GetLinearDamping() == RouteDamping);
        CHECK(component.GetAngularDamping() == RouteDamping);
        CHECK(component.GetBodySettings().linearDamping == componentDamping);

        component.SetMassScale(RouteMassScale);
        CHECK(component.GetMassScale() == RouteMassScale);
        CHECK(component.GetBodySettings().massScale == 1.0f);

        component.SetPhysicsMaxAngularVelocityInDegrees(RouteMaxAngularDegrees);
        CHECK(component.GetPhysicsMaxAngularVelocityInDegrees() == RouteMaxAngularDegrees);
        CHECK(!component.GetBodySettings().overrideMaxAngularVelocity);

        component.SetGyroscopicTorqueEnabled(true);
        CHECK(component.GetGyroscopicTorqueEnabled());
        CHECK(!component.GetBodySettings().gyroscopicTorque);

        // 질량 override는 루트 body 질량만 바꾼다(GetMass는 모든 body의 합).
        const double armMass = rig.Read(arm).mass;
        const double handMass = rig.Read(BodyOf(rig, mesh, HandBody)).mass;
        CHECK(Near(rig.Read(root).mass, RootMass));
        component.SetMassOverrideInKg(RootOverrideMass);
        CHECK(Near(rig.Read(root).mass, RootOverrideMass));
        CHECK(Near(rig.Read(arm).mass, armMass));
        CHECK(Near(component.GetMass(), RootOverrideMass + armMass + handMass));
    });
}

// 감쇠·질량 중심 setter는 장면의 루트 body에만 닿는다(다른 body는 그대로다).
TEST(SkeletalPhysics_RouteSettingsReachSceneRootBody) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnFloating(rig);
    REQUIRE(!mesh.IsNull());
    const PhysicsBodyHandle root = BodyOf(rig, mesh, RootBody);
    const PhysicsBodyHandle arm = BodyOf(rig, mesh, ArmBody);
    const Vec3d rootCenter = rig.Read(root).centerOfMass;
    const Vec3d armCenter = rig.Read(arm).centerOfMass;
    rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
        component.SetSimulatePhysics(true);
        component.SetLinearDamping(HighDamping);
        component.SetCenterOfMass(Vec3d(0.0, 0.0, CenterOfMassOffset));
    });
    CHECK(Near(rig.Read(root).centerOfMass.z, rootCenter.z + CenterOfMassOffset));
    CHECK(Near(rig.Read(arm).centerOfMass.z, armCenter.z));

    rig.Scene().SetBodyLinearVelocity(root, Vec3d(SetSpeed, 0.0, 0.0), false);
    rig.Scene().SetBodyLinearVelocity(arm, Vec3d(SetSpeed, 0.0, 0.0), false);
    rig.Frames(1);
    const double rootSpeed = rig.Read(root).linearVelocity.x;
    const double armSpeed = rig.Read(arm).linearVelocity.x;
    CHECK(rootSpeed < armSpeed * DampedRatio);
    CHECK(NearSpeed(armSpeed, SetSpeed));
}

// 질량 합은 handle이 있는 body 전부다. 루트 body 형상이 없어 handle만 비면 body 값은 있어 setter가
// 값만 바꾸고 getter는 그 값이며(UE body instance는 있고 장면 body만 없다), 힘·속도는 무시된다.
// 물리 상태가 없으면 body 값이 없어 setter는 무동작, getter는 0이다(UE GetBodyInstance() null).
TEST(SkeletalPhysics_RouteWithoutRootBody) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    SharedPtr<PhysicsAssetShared> physics = rig.MakeMutablePhysics();
    REQUIRE(physics);
    // 루트 body 형상이 없으면 루트 body 번호는 있고 handle은 비어 있다.
    physics->bodies[RootBody].elements.Clear();
    const ObjectHandle mesh = rig.Spawn([](SkeletalMeshComponent&) noexcept {},
                                        SharedPtr<const PhysicsAssetShared>(Move(physics)));
    REQUIRE(!mesh.IsNull());
    const PhysicsBodyHandle arm = BodyOf(rig, mesh, ArmBody);
    const double expectedMass = rig.Read(arm).mass + rig.Read(BodyOf(rig, mesh, HandBody)).mass;
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        CHECK(component.PhysicsBodies()[RootBody].IsNull());
        CHECK(!component.IsSimulatingPhysics());
        CHECK(Near(component.GetMass(), expectedMass));

        component.SetLinearDamping(RouteDamping);
        CHECK(component.GetLinearDamping() == RouteDamping);
        CHECK(component.GetMassScale() == 1.0f);
        CHECK(component.GetPhysicsMaxAngularVelocityInDegrees() > 0.0f);
        CHECK(!component.GetGyroscopicTorqueEnabled());
        CHECK(!component.RigidBodyIsAwake());
        component.AddImpulse(Vec3d(0.0, 0.0, KickSpeed), true);
        component.SetPhysicsLinearVelocity(Vec3d(SetSpeed, 0.0, 0.0));
        CHECK(component.GetPhysicsLinearVelocity() == Vec3d::Zero());
        CHECK(component.GetCenterOfMass() == Vec3d::Zero());
    });
    rig.Frames(1);
    // arm(Simulated)은 루트 경로의 힘·속도를 받지 않는다.
    CHECK(Near(rig.Read(arm).linearVelocity.x, 0.0));

    const ObjectHandle empty = rig.Spawn([](SkeletalMeshComponent& component) noexcept {
        CHECK(component.SetCollisionEnabled(CollisionEnabled::NoCollision));
    });
    REQUIRE(!empty.IsNull());
    rig.Inspect(empty, [](SkeletalMeshComponent& component) noexcept {
        CHECK(component.PhysicsBodies().IsEmpty());
        CHECK(component.GetMass() == 0.0f);
        CHECK(component.GetLinearDamping() == 0.0f);
        component.SetMassScale(RouteMassScale);
        CHECK(component.GetMassScale() == 0.0f);
    });
}

// 경고 판정은 루트 body 실행 값이다: body 전환으로 루트 body를 켜면 컴포넌트 표지가 꺼져 있어도
// 시뮬레이션 경고가 없고, 끄면 있다. 물리 상태가 없으면(body 값 없음) Static 컴포넌트라도 경고하지
// 않는다(UE는 GetBodyInstance()가 null이면 WarnInvalidPhysicsOperations를 부르지 않는다).
TEST(SkeletalPhysics_RouteWarningsFollowRootBody) {
    RouteWarnings warnings;
    SystemAllocator logAllocator;
    LogSystemConfig logConfig;
    logConfig.mode = LogMode::Manual;
    logConfig.globalMinimum = LogLevel::Debug;
    LogSystem logs(logAllocator, logConfig);
    REQUIRE(logs.Start() && logs.AddSink(warnings));
    LogInstallScope installed(logs);
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnFloating(rig);
    const ObjectHandle still = rig.Spawn([](SkeletalMeshComponent& component) noexcept {
        component.SetMobility(ComponentMobility::Static);
        CHECK(component.SetCollisionEnabled(CollisionEnabled::NoCollision));
    });
    REQUIRE(!mesh.IsNull() && !still.IsNull());
    (void)logs.Pump();
    warnings.withoutSimulation = 0;
    warnings.notMovable = 0;

    rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
        component.SetBodySimulatePhysics(Name(), true);
        CHECK(!component.GetBodySettings().simulatePhysics);
        component.AddImpulse(Vec3d(0.0, 0.0, KickSpeed), true);
    });
    (void)logs.Pump();
    CHECK(warnings.withoutSimulation == 0u);

    rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
        component.SetBodySimulatePhysics(Name(), false);
        component.AddImpulse(Vec3d(0.0, 0.0, KickSpeed), true);
    });
    (void)logs.Pump();
#if !ROCKS_BUILD_RELEASE
    CHECK(warnings.withoutSimulation == 1u);
#else
    CHECK(warnings.withoutSimulation == 0u);
#endif

    const uint32 before = warnings.withoutSimulation;
    rig.Inspect(still, [](SkeletalMeshComponent& component) noexcept {
        CHECK(component.PhysicsBodies().IsEmpty());
        component.AddImpulse(Vec3d(0.0, 0.0, KickSpeed), true);
        component.SetPhysicsLinearVelocity(Vec3d(SetSpeed, 0.0, 0.0));
        CHECK(component.GetMass() == 0.0f);
    });
    (void)logs.Pump();
    CHECK(warnings.notMovable == 0u);
    CHECK(warnings.withoutSimulation == before);
}

// 물리 상태를 다시 만들면 실행 값은 에셋 값(+ 컴포넌트 겹침)으로 돌아간다(UE body instance를 다시
// 만든다). body 수와 실행 값 수는 같다.
TEST(SkeletalPhysics_RouteRecreateRestoresAssetValues) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnFloating(rig);
    REQUIRE(!mesh.IsNull());
    rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
        const float assetDamping = component.GetLinearDamping();
        component.SetLinearDamping(RouteDamping);
        CHECK(component.GetLinearDamping() == RouteDamping);

        CHECK(component.SetCollisionEnabled(CollisionEnabled::NoCollision));
        CHECK(component.PhysicsBodies().IsEmpty());
        CHECK(component.GetLinearDamping() == 0.0f);
        CHECK(component.SetCollisionEnabled(CollisionEnabled::QueryAndPhysics));
        CHECK(component.PhysicsBodies().Size() == ragdoll_test_support::TestBodies);
        CHECK(component.GetLinearDamping() == assetDamping);
    });
}

// RigidBodyIsAwake는 루트 body 시뮬레이션을 본다(컴포넌트 표지가 아니다). 이동 컴포넌트식 호출
// (IsSimulatingPhysics → GetMass·AddImpulse)은 루트 body에 닿는다.
TEST(SkeletalPhysics_RouteMovementStyleCall) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnFloating(rig);
    REQUIRE(!mesh.IsNull());
    const PhysicsBodyHandle root = BodyOf(rig, mesh, RootBody);
    rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
        CHECK(!component.RigidBodyIsAwake());
        component.SetBodySimulatePhysics(Name(), true);
        CHECK(!component.GetBodySettings().simulatePhysics);
        CHECK(component.RigidBodyIsAwake());
        REQUIRE(component.IsSimulatingPhysics());
        // 충격량은 루트 body가 받고, 질량은 모든 body의 합이다(UE와 같다).
        component.AddImpulse(Vec3d(0.0, 0.0, KickSpeed * component.GetMass()));
    });
    double totalMass = 0.0;
    rig.Inspect(
        mesh, [&](SkeletalMeshComponent& component) noexcept { totalMass = component.GetMass(); });
    rig.Frames(1);
    CHECK(NearSpeed(rig.Read(root).linearVelocity.z, KickSpeed * totalMass / RootMass));
}

// radial은 시뮬레이션 중인 body마다 질량 비례로 나눠 준다: 질량이 다른 body가 같은 속도 변화(세기
// ÷ 전체 질량)를 받는다. velocityChange면 body마다 세기 그대로다. kinematic body는 받지 않고,
// ignore 표지면 무시한다.
TEST(SkeletalPhysics_RouteRadialMassProportional) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnFloating(rig);
    REQUIRE(!mesh.IsNull());
    const PhysicsBodyHandle root = BodyOf(rig, mesh, RootBody);
    const PhysicsBodyHandle arm = BodyOf(rig, mesh, ArmBody);
    const PhysicsBodyHandle hand = BodyOf(rig, mesh, HandBody);
    const Vec3d origin(0.0, 0.0, -RadialDepth);
    double totalMass = 0.0;
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        component.SetSimulatePhysics(true);
        totalMass = component.GetMass();
        REQUIRE(totalMass > 0.0);
        component.AddRadialImpulse(origin, RadialRadius, RadialStrength, RadialFalloff::Constant);
    });
    rig.Frames(1);
    const double expected = RadialStrength / totalMass;
    CHECK(NearSpeed(rig.Read(root).linearVelocity.Length(), expected));
    CHECK(NearSpeed(rig.Read(arm).linearVelocity.Length(), expected));
    CHECK(rig.Read(hand).linearVelocity == Vec3d::Zero());

    // velocityChange면 body마다 세기 그대로다.
    rig.Scene().SetBodyLinearVelocity(root, Vec3d::Zero(), false);
    rig.Scene().SetBodyLinearVelocity(arm, Vec3d::Zero(), false);
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        component.AddRadialImpulse(origin, RadialRadius, KickSpeed, RadialFalloff::Constant, true);
    });
    rig.Frames(1);
    CHECK(NearSpeed(rig.Read(root).linearVelocity.Length(), KickSpeed));
    CHECK(NearSpeed(rig.Read(arm).linearVelocity.Length(), KickSpeed));

    // 힘도 같은 나눔이다(가속도 = 세기 ÷ 전체 질량, 한 프레임).
    rig.Scene().SetBodyLinearVelocity(root, Vec3d::Zero(), false);
    rig.Scene().SetBodyLinearVelocity(arm, Vec3d::Zero(), false);
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        component.AddRadialForce(origin, RadialRadius, RadialStrength, RadialFalloff::Constant);
    });
    rig.Frames(1);
    const double forced = RadialStrength / totalMass * FrameSeconds;
    CHECK(NearSpeed(rig.Read(root).linearVelocity.Length(), forced));
    CHECK(NearSpeed(rig.Read(arm).linearVelocity.Length(), forced));

    // ignore 표지면 아무것도 주지 않는다.
    rig.Scene().SetBodyLinearVelocity(root, Vec3d::Zero(), false);
    rig.Scene().SetBodyLinearVelocity(arm, Vec3d::Zero(), false);
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        component.SetIgnoreRadialImpulse(true);
        component.SetIgnoreRadialForce(true);
        component.AddRadialImpulse(origin, RadialRadius, RadialStrength, RadialFalloff::Constant);
        component.AddRadialForce(origin, RadialRadius, RadialStrength, RadialFalloff::Constant);
    });
    rig.Frames(1);
    CHECK(Near(rig.Read(root).linearVelocity.Length(), 0.0));
    CHECK(Near(rig.Read(arm).linearVelocity.Length(), 0.0));
}

// PrimitiveComponent&로 부른 GetBodyHandle(bone)은 skeletal 재정의다: None이면 루트 body, 뼈
// 이름이면 그 body, 없는 뼈면 빈 handle이다(World의 handle·constraint 컴포넌트가 쓰는 경로).
TEST(SkeletalPhysics_RouteBodyHandleByBone) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = rig.Spawn();
    REQUIRE(!mesh.IsNull());
    const PhysicsBodyHandle root = BodyOf(rig, mesh, RootBody);
    const PhysicsBodyHandle hand = BodyOf(rig, mesh, HandBody);
    const Name handName = rig.assets.Intern("hand");
    const Name gripName = rig.assets.Intern("grip");
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        const PrimitiveComponent& primitive = component;
        CHECK(primitive.GetBodyHandle(Name()) == root);
        CHECK(primitive.GetBodyHandle(handName) == hand);
        CHECK(primitive.GetBodyHandle(gripName).IsNull());
        // 자기 body(bodyHandle_)는 없다 — 질의·weld는 자기 body를 쓴다.
        CHECK(primitive.PhysicsBody().IsNull());
    });
}

// 중력은 컴포넌트 값 && 에셋 body 값이다. 에셋에서 끈 body는 컴포넌트가 켜도 켜지지 않고,
// IsGravityEnabled는 컴포넌트 값이다.
TEST(SkeletalPhysics_RouteGravityAnd) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    SharedPtr<PhysicsAssetShared> physics =
        rig.MakeMutablePhysics(BodyCollisionResponse::Enabled, false);
    REQUIRE(physics);
    physics->bodies[ArmBody].settings.enableGravity = false;
    const ObjectHandle mesh = rig.Spawn([](SkeletalMeshComponent&) noexcept {},
                                        SharedPtr<const PhysicsAssetShared>(Move(physics)));
    REQUIRE(!mesh.IsNull());
    const PhysicsBodyHandle root = BodyOf(rig, mesh, RootBody);
    const PhysicsBodyHandle arm = BodyOf(rig, mesh, ArmBody);
    rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
        CHECK(component.IsGravityEnabled());
        component.SetSimulatePhysics(true);
    });
    rig.Frames(1);
    CHECK(rig.Read(root).linearVelocity.z < 0.0);
    CHECK(rig.Read(arm).linearVelocity.z == 0.0);

    rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
        component.SetEnableGravity(false);
        CHECK(!component.IsGravityEnabled() && !component.GetBodySettings().enableGravity);
    });
    const double falling = rig.Read(root).linearVelocity.z;
    rig.Frames(1);
    CHECK(NearSpeed(rig.Read(root).linearVelocity.z, falling));

    rig.Inspect(mesh, [](SkeletalMeshComponent& component) noexcept {
        component.SetEnableGravity(true);
        CHECK(component.IsGravityEnabled());
    });
    rig.Frames(1);
    CHECK(rig.Read(root).linearVelocity.z < falling);
    CHECK(rig.Read(arm).linearVelocity.z == 0.0);
}

} // namespace rocks::test::skeletal_mesh_physics_route_tests_file

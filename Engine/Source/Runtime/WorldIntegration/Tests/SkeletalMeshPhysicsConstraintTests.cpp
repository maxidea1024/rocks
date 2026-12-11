// SkeletalMeshComponent 래그돌 constraint API 시험이다(Docs/Design/PhysicsModule 9.5절 9 PH9d3c):
// 찾기(물리 상태 없이도), 지금 각 읽기, 각 한계(Locked·Limited·Free 값과 효과, 잘못된 각,
// 시뮬레이션 자식 무게 1), 끊기(자식·자손 body 시뮬레이션, 아래 drive 끔·Slerp 그대로, 충격량,
// 두 번째 무동작, 이벤트 없음), 프로필(이름·None·없는 이름·defaultIfNotFound, ForAll), 물리 끊김
// 이벤트 번호, weld 루트(skeletal을 지나치지 않음, 시뮬레이션 뼈 body면 합침 — 9.9.7절).
#include "RagdollTestSupport.h"

#include <Collision/ConstraintValidation.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <World/Primitives/ShapeComponent.generated.h>

namespace rocks::test::skeletal_mesh_physics_constraint_tests_file {

using ragdoll_test_support::ArmBody;
using ragdoll_test_support::BoneSpacing;
using ragdoll_test_support::HandBody;
using ragdoll_test_support::Ragdoll;
using ragdoll_test_support::RootBody;
using skinned_mesh_component_tests_file::EmptyActor;

namespace {

// 각 비교 허용 오차(도)다.
constexpr double AngleTolerance = 0.01;
// 미리 비트는 각(도)과 한계 시험 각(도)이다.
constexpr double TwistDegrees = 30.0;
constexpr float LimitedSwing1 = 30.0f;
constexpr float LimitedTwist = 45.0f;
constexpr float BeyondFree = 200.0f;
// 각 한계 효과 시험: 회전 속도(rad/s)·프레임 수와 Locked가 지키는 각, Free가 넘는 각(도)이다.
constexpr double SpinRadians = 6.0;
constexpr int SpinFrames = 10;
constexpr double LockedSlack = 1.0;
constexpr double FreeTurn = 5.0;
// 섞기 무게 시험 값이다.
constexpr float HalfWeight = 0.5f;
// 끊기 충격량(kg·cm/s)·작용점의 질량 중심 밖 거리(cm)와 상대 허용 오차다.
constexpr double BreakImpulse = 1.0;
constexpr double ImpulseOffset = 1.0;
constexpr double SpeedTolerance = 0.02;
// 끊기 drive 효과 시험: hand twist 속도 drive 목표(rev/s)·감쇠, 프레임 수와 drive가 돌리는
// 각(도)이다.
constexpr double DriveRevolutions = 0.5;
constexpr double DriveDamping = 100.0;
constexpr int DriveFrames = 20;
constexpr double DrivenTurn = 10.0;
// 선형 한계 scale 시험: 컴포넌트 scale, arm을 미는 속도(cm/s)와 프레임 수, 한계 판정 여유(배)다.
constexpr double MeshScale = 2.0;
constexpr double PushSpeed = 100.0;
constexpr int PushFrames = 30;
constexpr double ScaledLimitLow = 1.5;
constexpr double ScaledLimitHigh = 2.5;
// scale을 곱하지 않는 한계 판정의 아래 여유(배)다(위는 ScaledLimitLow).
constexpr double UnscaledLimitLow = 0.5;
// stiff 프로필의 선형 한계(cm)와 물리 끊김 문턱(아주 작음 — 매단 무게로 곧 끊긴다)이다.
constexpr double StiffLinearLimit = 3.0;
constexpr double TinyBreakThreshold = 1.0e-3;
// 끊김을 기다리는 프레임 수다.
constexpr int BreakFrames = 5;
// 출력을 바꾸지 않았는지 보는 표지 값이다.
constexpr float Untouched = -123.0f;
// weld 시험 상자 반 크기(cm)다.
constexpr double WeldBoxHalf = 1.0;

struct Counts {
    static inline int broken = 0;
    static inline int brokenIndex = -1;
    // 재진입 시험: 처리기가 컴포넌트를 부를 World와 끊을 joint, 불렀는지다.
    static inline World* world = nullptr;
    static inline Name joint;
    static inline bool reentered = false;
};

bool NearAngle(double value, double expected) noexcept {
    return math::Abs(value - expected) <= AngleTolerance;
}

PhysicsBodyHandle BodyOf(Ragdoll& rig, ObjectHandle mesh, int32 body) noexcept {
    PhysicsBodyHandle handle;
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        REQUIRE(component.PhysicsBodies().Size() > static_cast<usize>(body));
        handle = component.PhysicsBodies()[static_cast<usize>(body)];
    });
    return handle;
}

// arm constraint(번호 0)에 프로필 "stiff"(각 모두 Locked, 선형 X Limited)를 둔다.
bool AddStiffProfile(Ragdoll& rig, PhysicsAssetShared& physics) noexcept {
    PhysicsAssetConstraint& arm = physics.constraints[0];
    ConstraintProfile stiff;
    stiff.profileName = rig.assets.Intern("stiff");
    stiff.values = arm.defaults;
    stiff.values.limits.swing1 = ConstraintMotion::Locked;
    stiff.values.limits.swing2 = ConstraintMotion::Locked;
    stiff.values.limits.twist = ConstraintMotion::Locked;
    stiff.values.limits.linearX = ConstraintMotion::Limited;
    stiff.values.limits.linearLimit = StiffLinearLimit;
    return arm.profiles.TryPushBack(stiff).IsOk();
}

// hand → arm constraint(번호 1)를 더하고 그 기본 값을 돌려준다(실패면 null).
ConstraintProfileValues* AddHandConstraint(Ragdoll& rig, PhysicsAssetShared& physics) noexcept {
    auto added = physics.constraints.TryEmplaceBack(rig.fixture.allocator);
    if (!added) {
        return nullptr;
    }

    PhysicsAssetConstraint& hand = *added.Value();
    hand.jointName = rig.assets.Intern("hand");
    hand.childBone = hand.jointName;
    hand.parentBone = rig.assets.Intern("arm");
    hand.parentFrame.translation = Vec3d(BoneSpacing, 0.0, 0.0);
    return physics.constraintIndices.Insert(hand.jointName, 1) ? &hand.defaults : nullptr;
}

// constraint 둘(arm → root, hand → arm)의 사본이다. hand constraint 기본 값은 선형 X 속도·twist
// 위치·Slerp 위치 drive를 켠다(Slerp 모드). arm constraint에 프로필 "stiff"를 둔다.
SharedPtr<PhysicsAssetShared> ChainPhysics(Ragdoll& rig) noexcept {
    SharedPtr<PhysicsAssetShared> physics = rig.MakeMutablePhysics();
    if (!physics) {
        return {};
    }

    ConstraintProfileValues* hand = AddHandConstraint(rig, *physics);
    if (hand == nullptr || !AddStiffProfile(rig, *physics)) {
        return {};
    }

    hand->drives.linearX.velocityDrive = true;
    hand->drives.twist.positionDrive = true;
    hand->drives.slerp.positionDrive = true;
    return physics;
}

// 중력 없는 사슬 래그돌이다(root Kinematic·arm Simulated·hand Kinematic).
ObjectHandle SpawnChain(Ragdoll& rig) noexcept {
    SharedPtr<PhysicsAssetShared> physics = ChainPhysics(rig);
    if (!physics) {
        return {};
    }

    return rig.Spawn(
        [](SkeletalMeshComponent& component) noexcept {
            component.SetEnableGravity(false);
            (void)component.constraintBroken.TryAddLambda(
                [](WeakObjectRef<SkeletalMeshComponent>, int32 index) noexcept {
                    ++Counts::broken;
                    Counts::brokenIndex = index;
                });
        },
        SharedPtr<const PhysicsAssetShared>(Move(physics)));
}

// arm을 twist 축(X)으로 돌리고 SpinFrames 뒤 |twist|(도)다.
double SpinTwist(Ragdoll& rig, ObjectHandle mesh, PhysicsBodyHandle arm) noexcept {
    rig.Scene().SetBodyAngularVelocity(arm, Vec3d(SpinRadians, 0.0, 0.0), false);
    rig.Frames(SpinFrames);
    float swing1 = 0.0f;
    float twist = 0.0f;
    float swing2 = 0.0f;
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        CHECK(component.GetCurrentJointAngles(rig.assets.Intern("arm"), swing1, twist, swing2));
    });
    return math::Abs(static_cast<double>(twist));
}

bool ConfigureWeldBox(BoxComponent& box) noexcept {
    return box.SetBoxExtent(Vec3d(WeldBoxHalf, WeldBoxHalf, WeldBoxHalf)).IsOk() &&
           box.SetCollisionEnabled(CollisionEnabled::QueryAndPhysics).IsOk() &&
           box.SetCollisionObjectType(CollisionChannel::PhysicsBody).IsOk() &&
           box.SetCollisionResponseToAllChannels(CollisionResponse::Block).IsOk();
}

} // namespace

// 찾기는 physics asset 사본으로 한다(물리 상태 없이도). 물리 상태가 없으면 각 읽기는 거짓이고
// 출력을 두며, 값은 null, 한계·끊기·프로필은 무동작이다.
TEST(SkeletalPhysics_ConstraintFindWithoutPhysicsState) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    SharedPtr<PhysicsAssetShared> physics = ChainPhysics(rig);
    REQUIRE(physics);
    const ObjectHandle mesh = rig.Spawn(
        [](SkeletalMeshComponent& component) noexcept {
            CHECK(component.SetCollisionEnabled(CollisionEnabled::NoCollision));
        },
        SharedPtr<const PhysicsAssetShared>(Move(physics)));
    REQUIRE(!mesh.IsNull());
    const Name arm = rig.assets.Intern("arm");
    const Name hand = rig.assets.Intern("hand");
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        REQUIRE(component.PhysicsConstraints().IsEmpty());
        CHECK(component.FindConstraintIndex(arm) == 0);
        CHECK(component.FindConstraintIndex(hand) == 1);
        CHECK(component.FindConstraintIndex(rig.assets.Intern("nobody")) ==
              SkeletalMeshComponent::NoConstraintIndex);
        CHECK(component.FindConstraintBoneName(0) == arm);
        CHECK(component.FindConstraintBoneName(1) == hand);
        CHECK(component.FindConstraintBoneName(2).IsNone());
        CHECK(component.FindConstraintBoneName(-1).IsNone());

        float swing1 = Untouched;
        float twist = Untouched;
        float swing2 = Untouched;
        CHECK(!component.GetCurrentJointAngles(arm, swing1, twist, swing2));
        CHECK(swing1 == Untouched && twist == Untouched && swing2 == Untouched);
        CHECK(component.GetConstraintInstanceValues(0) == nullptr);
        CHECK(component.SetAngularLimits(arm, 0.0f, 0.0f, 0.0f));
        component.BreakConstraint(Vec3d(0.0, 0.0, BreakImpulse), Vec3d::Zero(), arm);
        component.SetConstraintProfile(arm, rig.assets.Intern("stiff"));
        component.SetConstraintProfileForAll(Name(), true);
    });
}

// 지금 각은 장면 constraint 각을 도로 바꾼 값이다(자식 frame의 부모 frame 기준). 없는 이름은
// 거짓이고 출력을 두며, 장면 constraint가 없는 칸(만들지 못함)은 0이다.
TEST(SkeletalPhysics_ConstraintJointAngles) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnChain(rig);
    REQUIRE(!mesh.IsNull());
    const PhysicsBodyHandle arm = BodyOf(rig, mesh, ArmBody);
    auto twist =
        Quatd::TryFromAxisAngle(Vec3d(1.0, 0.0, 0.0), math::DegreesToRadians(TwistDegrees));
    REQUIRE(twist);
    rig.Scene().SetBodyTransform(
        arm, Transform(twist.Value(), Vec3d(BoneSpacing, 0.0, 0.0), Vec3d::One()),
        TeleportMode::TeleportPhysics);

    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        float swing1 = Untouched;
        float twistDegrees = Untouched;
        float swing2 = Untouched;
        REQUIRE(component.GetCurrentJointAngles(rig.assets.Intern("arm"), swing1, twistDegrees,
                                                swing2));
        auto state = rig.Scene().ReadConstraint(component.PhysicsConstraints()[0]);
        REQUIRE(state);
        CHECK(NearAngle(twistDegrees, math::RadiansToDegrees(state.Value().twistRadians)));
        CHECK(NearAngle(math::Abs(static_cast<double>(twistDegrees)), TwistDegrees));
        CHECK(NearAngle(swing1, 0.0) && NearAngle(swing2, 0.0));

        swing1 = Untouched;
        CHECK(!component.GetCurrentJointAngles(rig.assets.Intern("nobody"), swing1, twistDegrees,
                                               swing2));
        CHECK(swing1 == Untouched);
    });
}

// 각 한계: 0이면 Locked, 180 이상이면 Free(각은 180으로 자름), 아니면 Limited다. 잘못된 각은
// InvalidArgument이고 값을 두며, 없는 이름은 무동작 성공이다. 시뮬레이션 중인 자식 body는 UE처럼
// 무게가 1로 돌아간다. Locked twist는 돌림을 막고 Free는 둔다.
TEST(SkeletalPhysics_ConstraintAngularLimits) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnChain(rig);
    REQUIRE(!mesh.IsNull());
    const PhysicsBodyHandle arm = BodyOf(rig, mesh, ArmBody);
    const Name armName = rig.assets.Intern("arm");
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        CHECK(component.SetAngularLimits(armName, -1.0f, 0.0f, 0.0f).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(component
                  .SetAngularLimits(armName, 0.0f, platform::PlatformMath::QuietNaN<float>(), 0.0f)
                  .Error() == ErrorCode::InvalidArgument);
        CHECK(component.SetAngularLimits(rig.assets.Intern("nobody"), 0.0f, 0.0f, 0.0f));
        const ConstraintProfileValues* values = component.GetConstraintInstanceValues(0);
        REQUIRE(values != nullptr);
        CHECK(values->limits.twist == ConstraintMotion::Free);

        CHECK(component.SetAllBodiesBelowPhysicsBlendWeight(armName, HalfWeight));
        CHECK(component.BodyBlendWeight(ArmBody) == HalfWeight);
        CHECK(component.SetAngularLimits(armName, LimitedSwing1, LimitedTwist, BeyondFree));
        CHECK(component.BodyBlendWeight(ArmBody) == 1.0f);
        values = component.GetConstraintInstanceValues(0);
        CHECK(values->limits.swing1 == ConstraintMotion::Limited);
        CHECK(values->limits.swing1LimitDegrees == LimitedSwing1);
        CHECK(values->limits.twist == ConstraintMotion::Limited);
        CHECK(values->limits.twistLimitDegrees == LimitedTwist);
        CHECK(values->limits.swing2 == ConstraintMotion::Free);
        CHECK(values->limits.swing2LimitDegrees == ConstraintMaxAngularLimitDegrees);

        CHECK(component.SetAngularLimits(armName, 0.0f, 0.0f, 0.0f));
        values = component.GetConstraintInstanceValues(0);
        CHECK(values->limits.swing1 == ConstraintMotion::Locked);
        CHECK(values->limits.twist == ConstraintMotion::Locked);
        CHECK(values->limits.swing2 == ConstraintMotion::Locked);
    });
    CHECK(SpinTwist(rig, mesh, arm) < LockedSlack);

    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        CHECK(component.SetAngularLimits(armName, BeyondFree, BeyondFree, BeyondFree));
    });
    CHECK(SpinTwist(rig, mesh, arm) > FreeTurn);
}

// 끊기: 장면 constraint를 지우고, 자식 뼈 아래 body(hand Kinematic)를 시뮬레이션으로 켜고, 그 body
// 뼈 constraint의 선형·twist drive를 끈다(Slerp 모드의 slerp는 그대로 — UE). 이벤트는 없다.
TEST(SkeletalPhysics_ConstraintBreak) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    Counts::broken = 0;
    const ObjectHandle mesh = SpawnChain(rig);
    REQUIRE(!mesh.IsNull());
    const Name armName = rig.assets.Intern("arm");
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        CHECK(!component.IsBodySimulating(HandBody));
        CHECK(!component.IsBodySimulating(RootBody));
        component.BreakConstraint(Vec3d::Zero(), Vec3d::Zero(), armName);
        CHECK(component.PhysicsConstraints()[0].IsNull());
        CHECK(!component.PhysicsConstraints()[1].IsNull());
        CHECK(component.IsBodySimulating(ArmBody));
        CHECK(component.IsBodySimulating(HandBody));
        CHECK(component.BodyBlendWeight(HandBody) == 1.0f);
        CHECK(!component.IsBodySimulating(RootBody));

        const ConstraintProfileValues* hand = component.GetConstraintInstanceValues(1);
        REQUIRE(hand != nullptr);
        CHECK(!hand->drives.linearX.velocityDrive);
        CHECK(!hand->drives.twist.positionDrive);
        CHECK(hand->drives.slerp.positionDrive);

        float swing1 = Untouched;
        float twist = Untouched;
        float swing2 = Untouched;
        CHECK(component.GetCurrentJointAngles(armName, swing1, twist, swing2));
        CHECK(swing1 == 0.0f && twist == 0.0f && swing2 == 0.0f);
    });
    rig.Frames(1);
    CHECK(Counts::broken == 0);
}

// 끊기 충격량은 joint 이름 뼈 body(arm)의 작용점에 준다: 질량 중심 밖이면 각속도도 생긴다. 끊긴
// 사슬 아래 hand(이제 Dynamic, arm과 묶이지 않음)는 받지 않는다. 두 번째 끊기는 무동작이다.
TEST(SkeletalPhysics_ConstraintBreakImpulse) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = rig.Spawn(
        [](SkeletalMeshComponent& component) noexcept { component.SetEnableGravity(false); });
    REQUIRE(!mesh.IsNull());
    const PhysicsBodyHandle arm = BodyOf(rig, mesh, ArmBody);
    const PhysicsBodyHandle hand = BodyOf(rig, mesh, HandBody);
    const Name armName = rig.assets.Intern("arm");
    const BodyKinematics start = rig.Read(arm);
    REQUIRE(start.mass > 0.0);
    const Vec3d point = start.centerOfMass + Vec3d(0.0, ImpulseOffset, 0.0);
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        component.BreakConstraint(Vec3d(0.0, 0.0, BreakImpulse), point, armName);
    });
    rig.Frames(1);
    const BodyKinematics kicked = rig.Read(arm);
    const double expected = BreakImpulse / start.mass;
    CHECK(math::Abs(kicked.linearVelocity.z - expected) <= expected * SpeedTolerance);
    // 작용점이 +Y로 비켜 있어 +Z 충격량은 +X 축 회전을 낸다(r × J).
    CHECK(kicked.angularVelocityRadians.x > 0.0);
    CHECK(rig.Read(hand).linearVelocity.Length() <= expected * SpeedTolerance);

    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        component.BreakConstraint(Vec3d(0.0, 0.0, BreakImpulse), point, armName);
    });
    rig.Frames(1);
    CHECK(math::Abs(rig.Read(arm).linearVelocity.z - kicked.linearVelocity.z) <=
          expected * SpeedTolerance);
}

// 끊기가 끈 drive는 장면에도 들어간다: hand constraint의 twist 속도 drive(TwistAndSwing)는 끊지
// 않고 모두 시뮬레이션하면 hand를 arm에 대해 돌리고, arm constraint를 끊으면 꺼져 돌리지 않는다.
TEST(SkeletalPhysics_ConstraintBreakDisablesDrives) {
    const auto measure = [](bool breakArm, double& turn) noexcept {
        Ragdoll rig;
        REQUIRE(rig.ready);
        SharedPtr<PhysicsAssetShared> physics = rig.MakeMutablePhysics();
        REQUIRE(physics);
        ConstraintProfileValues* hand = AddHandConstraint(rig, *physics);
        REQUIRE(hand != nullptr);
        hand->drives.angularMode = AngularDriveMode::TwistAndSwing;
        hand->drives.twist.velocityDrive = true;
        hand->drives.twist.damping = DriveDamping;
        hand->drives.angularVelocityTarget = Vec3d(DriveRevolutions, 0.0, 0.0);
        const ObjectHandle mesh = rig.Spawn(
            [](SkeletalMeshComponent& component) noexcept { component.SetEnableGravity(false); },
            SharedPtr<const PhysicsAssetShared>(Move(physics)));
        REQUIRE(!mesh.IsNull());
        const Name handName = rig.assets.Intern("hand");
        rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
            if (breakArm) {
                component.BreakConstraint(Vec3d::Zero(), Vec3d::Zero(), rig.assets.Intern("arm"));
                CHECK(!component.GetConstraintInstanceValues(1)->drives.twist.velocityDrive);
            } else {
                component.SetAllBodiesSimulatePhysics(true);
            }
        });
        rig.Frames(DriveFrames);
        float swing1 = 0.0f;
        float twist = 0.0f;
        float swing2 = 0.0f;
        rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
            CHECK(component.GetCurrentJointAngles(handName, swing1, twist, swing2));
        });
        turn = math::Abs(static_cast<double>(twist));
    };

    double driven = 0.0;
    double broken = 0.0;
    measure(false, driven);
    measure(true, broken);
    CHECK(driven > DrivenTurn);
    CHECK(broken < LockedSlack);
}

// 프로필: None이면 기본 값, 이름이 있으면 그 값, 없으면 defaultIfNotFound일 때만 기본 값이다.
// ForAll은 constraint마다 같은 규칙이다. 선형 한계는 scale 전 값으로 둔다. Locked 프로필은 twist를
// 막는다.
TEST(SkeletalPhysics_ConstraintProfiles) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = SpawnChain(rig);
    REQUIRE(!mesh.IsNull());
    const PhysicsBodyHandle arm = BodyOf(rig, mesh, ArmBody);
    const Name armName = rig.assets.Intern("arm");
    const Name handName = rig.assets.Intern("hand");
    const Name stiff = rig.assets.Intern("stiff");
    const Name nobody = rig.assets.Intern("nobody");
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        component.SetConstraintProfile(armName, stiff);
        const ConstraintProfileValues* values = component.GetConstraintInstanceValues(0);
        REQUIRE(values != nullptr);
        CHECK(values->limits.twist == ConstraintMotion::Locked);
        CHECK(values->limits.linearX == ConstraintMotion::Limited);
        CHECK(values->limits.linearLimit == StiffLinearLimit);

        component.SetConstraintProfile(armName, nobody);
        CHECK(component.GetConstraintInstanceValues(0)->limits.twist == ConstraintMotion::Locked);
        component.SetConstraintProfile(armName, nobody, true);
        CHECK(component.GetConstraintInstanceValues(0)->limits.twist == ConstraintMotion::Free);
        component.SetConstraintProfile(armName, stiff);
        component.SetConstraintProfile(armName, Name());
        CHECK(component.GetConstraintInstanceValues(0)->limits.twist == ConstraintMotion::Free);

        CHECK(component.SetAngularLimits(handName, 0.0f, 0.0f, 0.0f));
        component.SetConstraintProfileForAll(stiff);
        CHECK(component.GetConstraintInstanceValues(0)->limits.twist == ConstraintMotion::Locked);
        CHECK(component.GetConstraintInstanceValues(1)->limits.twist == ConstraintMotion::Locked);
        component.SetConstraintProfileForAll(stiff, true);
        CHECK(component.GetConstraintInstanceValues(1)->limits.twist == ConstraintMotion::Free);
        CHECK(component.GetConstraintInstanceValues(1)->drives.twist.positionDrive);
    });
    CHECK(SpinTwist(rig, mesh, arm) < LockedSlack);
}

// 프로필 선형 한계에는 생성 scale(컴포넌트 scale 절대 최소)을 곱해 넣는다: scale 2 메시에서 stiff
// 프로필(선형 X 한계 3 cm)은 arm을 부모 frame에서 6 cm까지만 보낸다(곱하지 않으면 3, 두 번이면 12).
TEST(SkeletalPhysics_ConstraintProfileLinearScale) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    SharedPtr<PhysicsAssetShared> physics = rig.MakeMutablePhysics();
    REQUIRE(physics);
    REQUIRE(AddStiffProfile(rig, *physics));
    const ObjectHandle mesh = rig.Spawn(
        [](SkeletalMeshComponent& component) noexcept {
            component.SetEnableGravity(false);
            CHECK(component.SetRelativeScale(Vec3d(MeshScale, MeshScale, MeshScale)));
        },
        SharedPtr<const PhysicsAssetShared>(Move(physics)));
    REQUIRE(!mesh.IsNull());
    const PhysicsBodyHandle arm = BodyOf(rig, mesh, ArmBody);
    const double rest = rig.Read(arm).location.x;
    CHECK(math::Abs(rest - BoneSpacing * MeshScale) <= SpeedTolerance);
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        component.SetConstraintProfile(rig.assets.Intern("arm"), rig.assets.Intern("stiff"));
        CHECK(component.GetConstraintInstanceValues(0)->limits.linearLimit == StiffLinearLimit);
    });
    rig.Scene().SetBodyLinearVelocity(arm, Vec3d(PushSpeed, 0.0, 0.0), false);
    rig.Frames(PushFrames);
    const double reach = rig.Read(arm).location.x - rest;
    CHECK(reach > StiffLinearLimit * ScaledLimitLow);
    CHECK(reach < StiffLinearLimit * ScaledLimitHigh);
}

// 9.9.11절: constraint scaleLinearLimits가 거짓이면 선형 한계에 scale을 곱하지 않는다 — scale 2
// 메시에서 기본 값 선형 X 한계 3 cm(각 Locked)는 arm을 3 cm 근처에서 멈춘다(곱하면 6). 프로필을
// 넣은 뒤(PushConstraintValues)·각 한계를 바꾼 뒤(SetAngularLimits)에도 곱하지 않는다(UE instance
// 칸이라 프로필과 상관없다).
TEST(SkeletalPhysics_ConstraintLinearScaleOff) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    SharedPtr<PhysicsAssetShared> physics = rig.MakeMutablePhysics();
    REQUIRE(physics);
    REQUIRE(AddStiffProfile(rig, *physics));
    PhysicsAssetConstraint& joint = physics->constraints[0];
    joint.defaults = joint.profiles[0].values;
    joint.scaleLinearLimits = false;
    const ObjectHandle mesh = rig.Spawn(
        [](SkeletalMeshComponent& component) noexcept {
            component.SetEnableGravity(false);
            CHECK(component.SetRelativeScale(Vec3d(MeshScale, MeshScale, MeshScale)));
        },
        SharedPtr<const PhysicsAssetShared>(Move(physics)));
    REQUIRE(!mesh.IsNull());
    const PhysicsBodyHandle arm = BodyOf(rig, mesh, ArmBody);
    const double rest = rig.Read(arm).location.x;
    auto reachAfterPush = [&](double speed) noexcept {
        rig.Scene().SetBodyLinearVelocity(arm, Vec3d(speed, 0.0, 0.0), false);
        rig.Frames(PushFrames);
        return math::Abs(rig.Read(arm).location.x - rest);
    };
    auto unscaled = [](double reach) noexcept {
        return reach > StiffLinearLimit * UnscaledLimitLow &&
               reach < StiffLinearLimit * ScaledLimitLow;
    };

    CHECK(unscaled(reachAfterPush(PushSpeed)));

    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        component.SetConstraintProfile(rig.assets.Intern("arm"), rig.assets.Intern("stiff"));
    });
    CHECK(unscaled(reachAfterPush(-PushSpeed)));

    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        CHECK(component.SetAngularLimits(rig.assets.Intern("arm"), 0.0f, 0.0f, 0.0f));
    });
    CHECK(unscaled(reachAfterPush(PushSpeed)));
}

// 장면이 끊으면 constraintBroken이 physics asset 번호와 함께 한 번 난다. 장면 constraint는 남는다
// (끊긴 상태 — UE 물리 끊김은 terminated가 아니다).
TEST(SkeletalPhysics_ConstraintBrokenEvent) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    SharedPtr<PhysicsAssetShared> physics = rig.MakeMutablePhysics();
    REQUIRE(physics);
    REQUIRE(AddStiffProfile(rig, *physics));
    physics->constraints[0].defaults.breaking.linearBreakable = true;
    physics->constraints[0].defaults.breaking.linearThreshold = TinyBreakThreshold;
    Counts::broken = 0;
    Counts::brokenIndex = -1;
    const ObjectHandle mesh = rig.Spawn(
        [](SkeletalMeshComponent& component) noexcept {
            (void)component.constraintBroken.TryAddLambda(
                [](WeakObjectRef<SkeletalMeshComponent>, int32 index) noexcept {
                    ++Counts::broken;
                    Counts::brokenIndex = index;
                });
        },
        SharedPtr<const PhysicsAssetShared>(Move(physics)));
    REQUIRE(!mesh.IsNull());
    rig.Frames(BreakFrames);
    CHECK(Counts::broken == 1);
    CHECK(Counts::brokenIndex == 0);
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        REQUIRE(!component.PhysicsConstraints()[0].IsNull());
        auto state = rig.Scene().ReadConstraint(component.PhysicsConstraints()[0]);
        REQUIRE(state);
        CHECK(state.Value().broken);
        // 끊긴 constraint에는 값만 둔다(UE ExecuteOnUnbrokenConstraint).
        component.SetConstraintProfile(rig.assets.Intern("arm"), rig.assets.Intern("stiff"));
        CHECK(component.GetConstraintInstanceValues(0)->limits.twist == ConstraintMotion::Locked);
        state = rig.Scene().ReadConstraint(component.PhysicsConstraints()[0]);
        REQUIRE(state);
        CHECK(state.Value().broken);
    });
}

// 끊김 처리기는 컴포넌트 API를 다시 불러도 된다: 처리기가 그 constraint를 BreakConstraint로 끊으면
// 장면 constraint가 지워지고 hand가 시뮬레이션으로 바뀐다(이벤트는 한 번).
TEST(SkeletalPhysics_ConstraintBrokenEventReentry) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    SharedPtr<PhysicsAssetShared> physics = rig.MakeMutablePhysics();
    REQUIRE(physics);
    physics->constraints[0].defaults.breaking.linearBreakable = true;
    physics->constraints[0].defaults.breaking.linearThreshold = TinyBreakThreshold;
    Counts::broken = 0;
    Counts::world = rig.fixture.world.Get();
    Counts::joint = rig.assets.Intern("arm");
    Counts::reentered = false;
    const ObjectHandle mesh = rig.Spawn(
        [](SkeletalMeshComponent& component) noexcept {
            (void)component.constraintBroken.TryAddLambda(
                [](WeakObjectRef<SkeletalMeshComponent> source, int32) noexcept {
                    ++Counts::broken;
                    (void)Counts::world->With<SkeletalMeshComponent>(
                        source.Handle(), [](SkeletalMeshComponent& broken) noexcept {
                            broken.BreakConstraint(Vec3d::Zero(), Vec3d::Zero(), Counts::joint);
                            Counts::reentered = true;
                        });
                });
        },
        SharedPtr<const PhysicsAssetShared>(Move(physics)));
    REQUIRE(!mesh.IsNull());
    rig.Frames(BreakFrames);
    CHECK(Counts::broken == 1);
    CHECK(Counts::reentered);
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        CHECK(component.PhysicsConstraints()[0].IsNull());
        CHECK(component.IsBodySimulating(HandBody));
    });
    Counts::world = nullptr;
}

// weld 루트 찾기는 skeletal에서 멈춘다(UE GetRootWelded): skeletal 아래 autoWeld 상자는 그 위의
// 시뮬레이션 루트에 합쳐지지 않는다. 물리 상태가 없으면 경고 없이 자기 body로 남는다.
// 시뮬레이션하지 않는 뼈 body(루트 None·hand)면 UE처럼 합치지 않고 자식 시뮬레이션을 끈다.
// 시뮬레이션하는 뼈 body(arm)면 UE처럼 그 뼈 body에 합친다(9.9.7절 PH9e8a).
TEST(SkeletalPhysics_WeldStopsAtSkeletalMesh) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    World& world = *rig.fixture.world;
    auto actor = world.SpawnActorDeferred<EmptyActor>();
    REQUIRE(actor);
    auto rootAdded = world.AddComponent<BoxComponent>(actor.Value());
    auto meshAdded = world.AddComponent<SkeletalMeshComponent>(actor.Value());
    auto leafAdded = world.AddComponent<BoxComponent>(actor.Value());
    REQUIRE(rootAdded && meshAdded && leafAdded);
    const ObjectHandle root = rootAdded.Value();
    const ObjectHandle mesh = meshAdded.Value();
    const ObjectHandle leaf = leafAdded.Value();
    CHECK(world.With<BoxComponent>(root, [](BoxComponent& box) noexcept {
        CHECK(ConfigureWeldBox(box));
        box.SetSimulatePhysics(true);
        box.SetEnableGravity(false);
    }));
    CHECK(world.With<SkeletalMeshComponent>(
        mesh, [&](SkeletalMeshComponent& component) noexcept { CHECK(component.AttachTo(root)); }));
    CHECK(world.With<BoxComponent>(leaf, [&](BoxComponent& box) noexcept {
        CHECK(ConfigureWeldBox(box));
        box.SetAutoWeld(true);
        CHECK(box.AttachTo(mesh));
    }));
    REQUIRE(world.FinishSpawning(actor.Value()));

    const auto welded = [&]() noexcept {
        bool value = true;
        CHECK(world.With<BoxComponent>(
            leaf, [&](BoxComponent& box) noexcept { value = box.IsWelded(); }));
        return value;
    };
    CHECK(!welded());

    REQUIRE(rig.ApplyMesh(mesh, rig.MakePhysics()));
    const auto weldSimulating = [&](StringView socket) noexcept {
        bool simulating = true;
        CHECK(world.With<BoxComponent>(leaf, [&](BoxComponent& box) noexcept {
            box.SetSimulatePhysics(true);
            box.WeldTo(mesh, socket);
            simulating = box.IsSimulatingPhysics();
        }));
        return simulating;
    };
    CHECK(!weldSimulating(StringView()));
    CHECK(!welded());
    CHECK(!weldSimulating("hand"));
    CHECK(!welded());

    (void)weldSimulating("arm");
    CHECK(welded());
    PhysicsBodyHandle arm;
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        arm = component.PhysicsBodies()[static_cast<usize>(ArmBody)];
    });
    CHECK(world.With<BoxComponent>(leaf, [&](BoxComponent& box) noexcept {
        CHECK(box.WeldRoot() == mesh);
        CHECK(box.PhysicsBody() == arm);
    }));
}

} // namespace rocks::test::skeletal_mesh_physics_constraint_tests_file

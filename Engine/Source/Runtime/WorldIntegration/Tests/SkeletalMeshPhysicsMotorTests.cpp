// SkeletalMeshComponent joint motor 시험이다(Docs/Design/PhysicsModule 9.9.4절 PH9e5 — UE
// UpdateRBJointMotors·SetAllMotors*·SetNamedMotors*): 일괄·이름 drive 표지(slerp는 twist || swing,
// complement, skipCustom), drive 값(세 drive, 잘못된 값 거부), 애니메이션 local 회전 → 각 자세
// 목표(frame 합성, 그래픽 부모 누적, 루트 멈춤, 표지·drive·숨김 조건), 물리 상태 없으면 무동작.
#include "RagdollTestSupport.h"

#include <Core/Math/Rotator.h>

#include <initializer_list>

namespace rocks::test::skeletal_mesh_physics_motor_tests_file {

using ragdoll_test_support::ArmBody;
using ragdoll_test_support::BoneSpacing;
using ragdoll_test_support::HandBody;
using ragdoll_test_support::Ragdoll;
using skinned_mesh_component_tests_file::ClipAsset;

namespace {

// constraint 번호다(physics asset 순).
constexpr usize ArmJoint = 0;
constexpr usize HandJoint = 1;
constexpr usize FingerJoint = 2;
constexpr usize HandRootJoint = 3;
// 클립이 돌리는 arm yaw·hand pitch(도)와 hand constraint frame 회전(도)이다.
constexpr double ArmYaw = 30.0;
constexpr double HandPitch = 20.0;
constexpr double ChildFrameRoll = 40.0;
constexpr double ParentFramePitch = 25.0;
// quaternion 비교 허용 오차(1 − |dot|)다.
constexpr double RotationTolerance = 1.0e-9;
// drive 값 시험 값이다.
constexpr float DriveSpring = 500.0f;
constexpr float DriveDamping = 20.0f;
constexpr float DriveForceLimit = 100.0f;

// 조건을 끄는 시험 변형이다.
enum class MotorCase {
    Normal,
    FlagOff,
    TwistAndSwingSlerpOnly,
    HandHidden
};

bool SameRotation(const Quatd& a, const Quatd& b) noexcept {
    return 1.0 - math::Abs(Dot(a, b)) <= RotationTolerance;
}

Quatd Degrees(double pitch, double yaw, double roll) noexcept {
    return Rotator<double>(pitch, yaw, roll).ToQuaternion();
}

// root·arm·hand 키 하나 클립이다(arm은 yaw ArmYaw, hand는 pitch HandPitch — 자리는 참조 그대로).
SharedPtr<const AnimationClipShared> MakeMotorClip(Allocator& allocator,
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
    const Quat rotations[] = {
        Quat::Identity(), Rotator<float>(0.0f, static_cast<float>(ArmYaw), 0.0f).ToQuaternion(),
        Rotator<float>(static_cast<float>(HandPitch), 0.0f, 0.0f).ToQuaternion()};
    for (uint16 bone = 0; bone < 3; ++bone) {
        ClipPlaybackTrack track(allocator);
        const float x = bone == 0 ? 0.0f : static_cast<float>(BoneSpacing);
        if (!track.translation.TryPushBack(Vec3(x, 0.0f, 0.0f)) ||
            !track.rotation.TryPushBack(rotations[bone]) ||
            !track.scale.TryPushBack(Vec3(1.0f, 1.0f, 1.0f)) ||
            !clip.playback.trackToBone.TryPushBack(bone) ||
            !clip.playback.tracks.TryPushBack(Move(track))) {
            return {};
        }
    }

    return SharedPtr<const AnimationClipShared>(Move(made.Value()));
}

// child → parent constraint를 더한다(기본 값 slerp 위치 drive 켬, frame 회전은 인자).
bool AddJoint(Ragdoll& rig, PhysicsAssetShared& physics, StringView joint, StringView child,
              StringView parent, const Quatd& childFrame, const Quatd& parentFrame,
              bool twistAndSwingSlerpOnly) noexcept {
    auto added = physics.constraints.TryEmplaceBack(rig.fixture.allocator);
    if (!added) {
        return false;
    }

    PhysicsAssetConstraint& constraint = *added.Value();
    constraint.jointName = rig.assets.Intern(joint);
    constraint.childBone = rig.assets.Intern(child);
    constraint.parentBone = rig.assets.Intern(parent);
    constraint.childFrame.rotation = childFrame;
    constraint.parentFrame.rotation = parentFrame;
    constraint.defaults.drives.slerp.positionDrive = true;
    if (twistAndSwingSlerpOnly) {
        constraint.defaults.drives.angularMode = AngularDriveMode::TwistAndSwing;
    }

    return static_cast<bool>(physics.constraintIndices.Insert(
        constraint.jointName, static_cast<int32>(physics.constraints.Size() - 1)));
}

// constraint 넷(arm → root, hand → arm(frame 회전), finger → arm(그래픽 부모 hand 누적), hand →
// root(UE 루트 멈춤))의 사본이다. hand body는 Default다(skipCustom 시험).
SharedPtr<PhysicsAssetShared> MotorPhysics(Ragdoll& rig, bool twistAndSwingSlerpOnly) noexcept {
    SharedPtr<PhysicsAssetShared> physics = rig.MakeMutablePhysics();
    if (!physics) {
        return {};
    }

    physics->bodies[HandBody].physicsType = BodyPhysicsType::Default;
    PhysicsAssetConstraint& arm = physics->constraints[ArmJoint];
    arm.defaults.drives.slerp.positionDrive = true;
    if (twistAndSwingSlerpOnly) {
        arm.defaults.drives.angularMode = AngularDriveMode::TwistAndSwing;
    }

    const Quatd identity = Quatd::Identity();
    const bool added =
        AddJoint(rig, *physics, "hand", "hand", "arm", Degrees(0.0, 0.0, ChildFrameRoll),
                 Degrees(ParentFramePitch, 0.0, 0.0), twistAndSwingSlerpOnly) &&
        AddJoint(rig, *physics, "finger", "finger", "arm", identity, identity,
                 twistAndSwingSlerpOnly) &&
        AddJoint(rig, *physics, "handRoot", "hand", "root", identity, identity,
                 twistAndSwingSlerpOnly);
    return added ? physics : SharedPtr<PhysicsAssetShared>{};
}

// 메시·스켈레톤에 hand 아래 finger 뼈를 더한다(번호 3).
bool AddFinger(Ragdoll& rig) noexcept {
    auto borrowed = rig.assets.Write();
    SkeletalMesh* mesh =
        borrowed ? skinned_mesh_component_tests_file::Get(borrowed.Value()) : nullptr;
    return mesh != nullptr && rig.assets.AddBone(*mesh, "finger", 2, Vec3d(BoneSpacing, 0.0, 0.0));
}

// 메시 사본(스켈레톤 id — 단일 클립 대조, physics 사본)을 넣는다.
bool ApplyMotorMesh(Ragdoll& rig, ObjectHandle mesh,
                    SharedPtr<const PhysicsAssetShared> physics) noexcept {
    Allocator& allocator = rig.fixture.allocator;
    auto made = SharedPtr<SkinnedMeshShared>::TryMake(allocator, allocator);
    auto borrowed = rig.assets.Write();
    SkeletalMesh* skeletal =
        borrowed ? skinned_mesh_component_tests_file::Get(borrowed.Value()) : nullptr;
    if (!made || skeletal == nullptr ||
        !ReadSkinnedMeshShared(*skeletal, rig.assets.skeleton, nullptr, &rig.assets.registry,
                               *made.Value())) {
        return false;
    }

    made.Value()->physicsAsset = Move(physics);
    made.Value()->skeleton = skinned_mesh_component_tests_file::SkeletonAsset;
    SharedPtr<const SkinnedMeshShared> loaded(Move(made.Value()));
    return rig.With(mesh, [&](SkeletalMeshComponent& component) noexcept {
        return component.SetSkinnedAsset(rig.hero).IsOk() &&
               component
                   .ApplyLoadedSkinnedMesh(skinned_mesh_component_tests_file::HeroAsset, loaded)
                   .IsOk();
    });
}

// 중력 없는 motor 래그돌에 멈춘 클립을 붙인다(updateJointsFromAnimation은 FlagOff가 아니면 참).
ObjectHandle SpawnMotors(Ragdoll& rig, MotorCase variant) noexcept {
    SharedPtr<PhysicsAssetShared> physics =
        MotorPhysics(rig, variant == MotorCase::TwistAndSwingSlerpOnly);
    SharedPtr<const AnimationClipShared> clip =
        MakeMotorClip(rig.fixture.allocator, rig.assets.skeleton);
    SoftObjectRef<AnimationAsset> animation(rig.fixture.allocator);
    if (!physics || !clip || !animation.TryAssign(ClipAsset, {}).IsOk()) {
        return {};
    }

    auto spawned =
        rig.fixture.world->SpawnActor<skinned_mesh_component_tests_file::EmptyActor>(SpawnParams{});
    if (!spawned) {
        return {};
    }

    auto added = rig.fixture.world->AddComponent<SkeletalMeshComponent>(spawned.Value());
    if (!added) {
        return {};
    }

    const ObjectHandle mesh = added.Value();
    const bool configured = rig.With(mesh, [&](SkeletalMeshComponent& component) noexcept {
        component.SetEnableGravity(false);
        component.SetUpdateJointsFromAnimation(variant != MotorCase::FlagOff);
        (void)component.SetAnimationToPlay(animation);
        (void)component.SetInitialPosition(0.0f);
        component.SetInitialPlaying(false);
        component.SetAnimationMode(AnimationMode::AnimationSingleNode);
        return true;
    });
    if (!configured ||
        !ApplyMotorMesh(rig, mesh, SharedPtr<const PhysicsAssetShared>(Move(physics)))) {
        return {};
    }

    const bool applied = rig.With(mesh, [&](SkeletalMeshComponent& component) noexcept {
        if (variant == MotorCase::HandHidden && !component.HideBone(2)) {
            return false;
        }

        return component.ApplyLoadedClip(ClipAsset, clip).IsOk();
    });
    return applied ? mesh : ObjectHandle{};
}

const ConstraintDrives& DrivesOf(const SkeletalMeshComponent& component, usize joint) noexcept {
    static const ConstraintDrives Missing;
    const ConstraintProfileValues* values =
        component.GetConstraintInstanceValues(static_cast<int32>(joint));
    CHECK(values != nullptr);
    return values != nullptr ? values->drives : Missing;
}

bool PositionFlags(const ConstraintDrives& drives, bool twist, bool swing, bool slerp) noexcept {
    return drives.twist.positionDrive == twist && drives.swing.positionDrive == swing &&
           drives.slerp.positionDrive == slerp;
}

bool VelocityFlags(const ConstraintDrives& drives, bool twist, bool swing, bool slerp) noexcept {
    return drives.twist.velocityDrive == twist && drives.swing.velocityDrive == swing &&
           drives.slerp.velocityDrive == slerp;
}

} // namespace

// 일괄 drive: twist·swing 표지 그대로, slerp는 twist || swing이다. skipCustom이면 자식 body가
// Default가 아닌 constraint(arm — Simulated)를 건너뛰고, body 없는 자식(finger)은 건너뛰지 않는다.
TEST(SkeletalPhysics_MotorsAllDrives) {
    Ragdoll rig;
    REQUIRE(rig.ready && AddFinger(rig));
    const ObjectHandle mesh = SpawnMotors(rig, MotorCase::Normal);
    REQUIRE(!mesh.IsNull());
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        component.SetAllMotorsAngularPositionDrive(true, false);
        for (usize joint = ArmJoint; joint <= HandRootJoint; ++joint) {
            CHECK(PositionFlags(DrivesOf(component, joint), false, true, true));
        }

        component.SetAllMotorsAngularPositionDrive(false, false);
        CHECK(PositionFlags(DrivesOf(component, ArmJoint), false, false, false));

        component.SetAllMotorsAngularVelocityDrive(false, true, true);
        CHECK(VelocityFlags(DrivesOf(component, ArmJoint), false, false, false));
        CHECK(VelocityFlags(DrivesOf(component, HandJoint), true, false, true));
        CHECK(VelocityFlags(DrivesOf(component, FingerJoint), true, false, true));
        CHECK(VelocityFlags(DrivesOf(component, HandRootJoint), true, false, true));
    });
}

// 이름 drive: 자식 뼈가 목록에 있으면 위 규칙, complement면 나머지에 반대 값(slerp는
// !(twist || swing))이고, 아니면 나머지는 그대로다.
TEST(SkeletalPhysics_MotorsNamedDrives) {
    Ragdoll rig;
    REQUIRE(rig.ready && AddFinger(rig));
    const ObjectHandle mesh = SpawnMotors(rig, MotorCase::Normal);
    REQUIRE(!mesh.IsNull());
    const Name hand = rig.assets.Intern("hand");
    const Name arm = rig.assets.Intern("arm");
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        component.SetNamedMotorsAngularPositionDrive(false, true, Span<const Name>(&hand, 1), true);
        CHECK(PositionFlags(DrivesOf(component, HandJoint), true, false, true));
        CHECK(PositionFlags(DrivesOf(component, HandRootJoint), true, false, true));
        CHECK(PositionFlags(DrivesOf(component, ArmJoint), false, true, false));
        CHECK(PositionFlags(DrivesOf(component, FingerJoint), false, true, false));

        component.SetNamedMotorsAngularVelocityDrive(true, true, Span<const Name>(&arm, 1));
        CHECK(VelocityFlags(DrivesOf(component, ArmJoint), true, true, true));
        CHECK(VelocityFlags(DrivesOf(component, HandJoint), false, false, false));
        CHECK(VelocityFlags(DrivesOf(component, FingerJoint), false, false, false));
    });
}

// drive 값: twist·swing·slerp에 같은 값(선형 drive는 그대로), skipCustom은 arm을 건너뛴다. 음수·
// 비유한 값은 InvalidArgument이고 아무것도 바꾸지 않는다.
TEST(SkeletalPhysics_MotorsDriveParams) {
    Ragdoll rig;
    REQUIRE(rig.ready && AddFinger(rig));
    const ObjectHandle mesh = SpawnMotors(rig, MotorCase::Normal);
    REQUIRE(!mesh.IsNull());
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        CHECK(component.SetAllMotorsAngularDriveParams(DriveSpring, DriveDamping, DriveForceLimit,
                                                       true));
        const ConstraintDrives& hand = DrivesOf(component, HandJoint);
        for (const ConstraintDrive* drive : {&hand.twist, &hand.swing, &hand.slerp}) {
            CHECK(drive->stiffness == DriveSpring && drive->damping == DriveDamping &&
                  drive->maxForce == DriveForceLimit);
        }

        CHECK(hand.linearX.stiffness == DefaultConstraintDriveStiffness);
        CHECK(DrivesOf(component, ArmJoint).slerp.stiffness == DefaultConstraintDriveStiffness);

        CHECK(component.SetAllMotorsAngularDriveParams(-1.0f, DriveDamping, 0.0f).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(component
                  .SetAllMotorsAngularDriveParams(DriveSpring,
                                                  platform::PlatformMath::QuietNaN<float>(), 0.0f)
                  .Error() == ErrorCode::InvalidArgument);
        CHECK(DrivesOf(component, ArmJoint).slerp.stiffness == DefaultConstraintDriveStiffness);
        CHECK(DrivesOf(component, HandJoint).slerp.stiffness == DriveSpring);
    });
}

// 물리 상태가 없으면 무동작이다(instance 값 없음).
TEST(SkeletalPhysics_MotorsWithoutPhysicsState) {
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh = rig.Spawn([](SkeletalMeshComponent& component) noexcept {
        CHECK(component.SetCollisionEnabled(CollisionEnabled::NoCollision));
        component.SetUpdateJointsFromAnimation(true);
    });
    REQUIRE(!mesh.IsNull());
    const Name arm = rig.assets.Intern("arm");
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        component.SetAllMotorsAngularPositionDrive(true, true);
        component.SetAllMotorsAngularVelocityDrive(true, true);
        CHECK(component.SetAllMotorsAngularDriveParams(DriveSpring, DriveDamping, 0.0f));
        component.SetNamedMotorsAngularPositionDrive(true, true, Span<const Name>(&arm, 1), true);
        component.UpdateRBJointMotors();
        CHECK(component.GetConstraintInstanceValues(0) == nullptr);
    });
}

// pose tick이 애니메이션 local 회전을 각 자세 목표로 넣는다: arm은 그 yaw, hand는 Frame1 * local *
// Frame2⁻¹(Transform 합성으로 따로 계산), finger는 그래픽 부모 hand의 회전을 누적한다. hand →
// root는 그래픽 부모(arm)가 루트가 아니라 루트에서 멈춰 그대로다(UE). 같은 자세로 다시 부르면
// 값이 같아 그대로다.
TEST(SkeletalPhysics_MotorsFollowAnimation) {
    Ragdoll rig;
    REQUIRE(rig.ready && AddFinger(rig));
    const ObjectHandle mesh = SpawnMotors(rig, MotorCase::Normal);
    REQUIRE(!mesh.IsNull());
    rig.Frames(1);

    const Transform3d childFrame(Degrees(0.0, 0.0, ChildFrameRoll), Vec3d::Zero(), Vec3d::One());
    const Transform3d parentFrame(Degrees(ParentFramePitch, 0.0, 0.0), Vec3d::Zero(), Vec3d::One());
    const Transform3d handLocal(Degrees(HandPitch, 0.0, 0.0), Vec3d::Zero(), Vec3d::One());
    auto parentInverse = parentFrame.TryInverse();
    REQUIRE(parentInverse);
    auto childInLocal = Transform3d::TryMultiply(childFrame, handLocal);
    REQUIRE(childInLocal);
    auto expectedHand = Transform3d::TryMultiply(childInLocal.Value(), parentInverse.Value());
    REQUIRE(expectedHand);

    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        CHECK(SameRotation(DrivesOf(component, ArmJoint).orientationTarget.ToQuaternion(),
                           Degrees(0.0, ArmYaw, 0.0)));
        CHECK(SameRotation(DrivesOf(component, HandJoint).orientationTarget.ToQuaternion(),
                           expectedHand.Value().rotation));
        CHECK(SameRotation(DrivesOf(component, FingerJoint).orientationTarget.ToQuaternion(),
                           Degrees(HandPitch, 0.0, 0.0)));
        CHECK(DrivesOf(component, HandRootJoint).orientationTarget == Rotator<double>());

        const Rotator<double> before = DrivesOf(component, HandJoint).orientationTarget;
        component.UpdateRBJointMotors();
        CHECK(DrivesOf(component, HandJoint).orientationTarget == before);
    });
}

// 목표를 넣지 않는 조건: 표지 거짓, 각 자세 drive 꺼짐(TwistAndSwing 모드의 slerp만 켬), 자식
// 뼈 숨김(hand — 그 아래 finger도 부모 숨김이라 넣지 않는다).
TEST(SkeletalPhysics_MotorsSkipConditions) {
    Ragdoll rig;
    REQUIRE(rig.ready && AddFinger(rig));
    const ObjectHandle flagOff = SpawnMotors(rig, MotorCase::FlagOff);
    const ObjectHandle slerpOnly = SpawnMotors(rig, MotorCase::TwistAndSwingSlerpOnly);
    const ObjectHandle hidden = SpawnMotors(rig, MotorCase::HandHidden);
    REQUIRE(!flagOff.IsNull() && !slerpOnly.IsNull() && !hidden.IsNull());
    rig.Frames(1);
    const Rotator<double> zero;
    rig.Inspect(flagOff, [&](SkeletalMeshComponent& component) noexcept {
        CHECK(DrivesOf(component, ArmJoint).orientationTarget == zero);
        CHECK(DrivesOf(component, HandJoint).orientationTarget == zero);
    });
    rig.Inspect(slerpOnly, [&](SkeletalMeshComponent& component) noexcept {
        CHECK(DrivesOf(component, ArmJoint).orientationTarget == zero);
        CHECK(DrivesOf(component, FingerJoint).orientationTarget == zero);
    });
    rig.Inspect(hidden, [&](SkeletalMeshComponent& component) noexcept {
        CHECK(SameRotation(DrivesOf(component, ArmJoint).orientationTarget.ToQuaternion(),
                           Degrees(0.0, ArmYaw, 0.0)));
        CHECK(DrivesOf(component, HandJoint).orientationTarget == zero);
        CHECK(DrivesOf(component, FingerJoint).orientationTarget == zero);
    });
}

} // namespace rocks::test::skeletal_mesh_physics_motor_tests_file

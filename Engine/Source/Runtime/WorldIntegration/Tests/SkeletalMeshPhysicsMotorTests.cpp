// SkeletalMeshComponent joint motor 시험이다(Docs/Design/PhysicsModule 9.9.4절 PH9e5 — UE
// UpdateRBJointMotors·SetAllMotors*·SetNamedMotors*): 일괄·이름 drive 표지(slerp는 twist || swing,
// complement, skipCustom), drive 값(세 drive, 잘못된 값 거부), 애니메이션 local 회전 → 각 자세
// 목표(frame 합성, 그래픽 부모 누적 순서, 루트 멈춤, 표지·drive·숨김 조건), 장면 drive 효과, 물리
// 상태 없으면 무동작.
#include "RagdollTestSupport.h"

#include <Core/Math/Rotator.h>
#include <Base/InitializerList.h>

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
constexpr usize TipJoint = 4;
constexpr usize JointCount = 5;
// 시험 뼈 번호다(root 0 → arm 1 → hand 2 → finger 3 → tip 4).
constexpr uint16 HandBone = 2;
constexpr uint16 MotorBoneCount = 5;
// 클립이 돌리는 각(도)이다. 축을 서로 다르게 둬 합성 순서가 바뀌면 값이 달라진다.
constexpr double ArmYaw = 30.0;
constexpr double HandPitch = 20.0;
constexpr double FingerRoll = 35.0;
constexpr double TipYaw = 15.0;
// hand·tip constraint frame 회전(도)이다(Frame1은 자식, Frame2는 부모 — 서로 다른 축).
constexpr double HandChildFrameRoll = 40.0;
constexpr double HandParentFrameYaw = 25.0;
constexpr double TipChildFramePitch = 10.0;
constexpr double TipChildFrameRoll = 40.0;
constexpr double TipParentFrameYaw = 50.0;
// quaternion 비교 허용 오차(1 − |dot|)다(pose는 float라 회전 오차 ~1e-7 → 1 − |dot| ~1e-14).
constexpr double RotationTolerance = 1.0e-9;
// drive 값 시험 값이다.
constexpr float DriveSpring = 500.0f;
constexpr float DriveDamping = 20.0f;
constexpr float DriveForceLimit = 100.0f;
// 장면 효과 시험: 강한 drive 값, 프레임 수, arm swing이 들어야 할 범위와 표지 끈 쪽과의 최소
// 차(도)다(끈 쪽도 kinematic hand의 관절이 애니메이션 자세 쪽으로 끌어 0까지 가지 않는다).
constexpr float StrongSpring = 2000.0f;
constexpr float StrongDamping = 100.0f;
constexpr int DriveFrames = 60;
constexpr double ReachedLow = 20.0;
constexpr double ReachedHigh = 40.0;
constexpr double DrivenGapMin = 5.0;

// 조건을 바꾸는 시험 변형이다.
enum class MotorCase {
    Normal,
    FlagOff,
    // TwistAndSwing 모드에서 slerp 위치 drive만 켬(꺼진 것으로 본다).
    TwistAndSwingSlerpOnly,
    // Slerp 모드에서 twist 위치 drive만 켬(꺼진 것으로 본다).
    SlerpModeTwistOnly,
    HandHidden
};

bool SameRotation(const Quatd& a, const Quatd& b) noexcept {
    return 1.0 - math::Abs(Dot(a, b)) <= RotationTolerance;
}

Quatd Degrees(double pitch, double yaw, double roll) noexcept {
    return Rotator<double>(pitch, yaw, roll).ToQuaternion();
}

Transform3d Turn(double pitch, double yaw, double roll) noexcept {
    return Transform3d(Degrees(pitch, yaw, roll), Vec3d::Zero(), Vec3d::One());
}

// 순서대로 적용한 합성(a 먼저 — UE 행렬 곱 순서)이다.
Transform3d Chain(std::initializer_list<Transform3d> parts) noexcept {
    Transform3d out = Transform3d::Identity();
    for (const Transform3d& part : parts) {
        auto multiplied = Transform3d::TryMultiply(out, part);
        CHECK(multiplied);
        out = multiplied ? multiplied.Value() : out;
    }

    return out;
}

Transform3d Inverse(const Transform3d& value) noexcept {
    auto inverted = value.TryInverse();
    CHECK(inverted);
    return inverted ? inverted.Value() : Transform3d::Identity();
}

// 뼈 다섯의 키 하나 클립이다(자리는 참조 그대로, 회전은 위 각).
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
    const auto turn = [](double pitch, double yaw, double roll) noexcept {
        return Rotator<float>(static_cast<float>(pitch), static_cast<float>(yaw),
                              static_cast<float>(roll))
            .ToQuaternion();
    };
    const Quat rotations[MotorBoneCount] = {Quat::Identity(), turn(0.0, ArmYaw, 0.0),
                                            turn(HandPitch, 0.0, 0.0), turn(0.0, 0.0, FingerRoll),
                                            turn(0.0, TipYaw, 0.0)};
    for (uint16 bone = 0; bone < MotorBoneCount; ++bone) {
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

// child → parent constraint를 더한다(frame 회전은 인자).
bool AddJoint(Ragdoll& rig, PhysicsAssetShared& physics, StringView joint, StringView child,
              StringView parent, const Quatd& childFrame, const Quatd& parentFrame) noexcept {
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
    return static_cast<bool>(physics.constraintIndices.Insert(
        constraint.jointName, static_cast<int32>(physics.constraints.Size() - 1)));
}

// constraint 다섯(arm → root, hand → arm(frame 회전), finger → arm(그래픽 부모 hand 누적), hand →
// root(UE 루트 멈춤), tip → arm(finger·hand 누적, frame 회전))의 사본이다. 기본은 Slerp 모드의
// slerp 위치 drive이고 variant가 바꾼다. hand body는 Default다(skipCustom 시험).
SharedPtr<PhysicsAssetShared> MotorPhysics(Ragdoll& rig, MotorCase variant) noexcept {
    SharedPtr<PhysicsAssetShared> physics = rig.MakeMutablePhysics();
    if (!physics) {
        return {};
    }

    physics->bodies[HandBody].physicsType = BodyPhysicsType::Default;
    const Quatd identity = Quatd::Identity();
    if (!AddJoint(rig, *physics, "hand", "hand", "arm", Degrees(0.0, 0.0, HandChildFrameRoll),
                  Degrees(0.0, HandParentFrameYaw, 0.0)) ||
        !AddJoint(rig, *physics, "finger", "finger", "arm", identity, identity) ||
        !AddJoint(rig, *physics, "handRoot", "hand", "root", identity, identity) ||
        !AddJoint(rig, *physics, "tip", "tip", "arm",
                  Degrees(TipChildFramePitch, 0.0, TipChildFrameRoll),
                  Degrees(0.0, TipParentFrameYaw, 0.0))) {
        return {};
    }

    for (PhysicsAssetConstraint& constraint : physics->constraints) {
        ConstraintDrives& drives = constraint.defaults.drives;
        drives.slerp.positionDrive = variant != MotorCase::SlerpModeTwistOnly;
        drives.twist.positionDrive = variant == MotorCase::SlerpModeTwistOnly;
        if (variant == MotorCase::TwistAndSwingSlerpOnly) {
            drives.angularMode = AngularDriveMode::TwistAndSwing;
        }
    }

    return physics;
}

// 메시·스켈레톤에 hand 아래 finger(3)·tip(4) 뼈를 더한다.
bool AddFingerBones(Ragdoll& rig) noexcept {
    auto borrowed = rig.assets.Write();
    SkeletalMesh* mesh =
        borrowed ? skinned_mesh_component_tests_file::Get(borrowed.Value()) : nullptr;
    const Vec3d offset(BoneSpacing, 0.0, 0.0);
    return mesh != nullptr && rig.assets.AddBone(*mesh, "finger", 2, offset) &&
           rig.assets.AddBone(*mesh, "tip", 3, offset);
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
    SharedPtr<PhysicsAssetShared> physics = MotorPhysics(rig, variant);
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
        if (variant == MotorCase::HandHidden && !component.HideBone(HandBone)) {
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

// arm constraint의 지금 swing1·swing2 가운데 큰 절댓값(도)이다.
double ArmSwing(Ragdoll& rig, ObjectHandle mesh) noexcept {
    float swing1 = 0.0f;
    float twist = 0.0f;
    float swing2 = 0.0f;
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        CHECK(component.GetCurrentJointAngles(rig.assets.Intern("arm"), swing1, twist, swing2));
    });
    return math::Max(math::Abs(static_cast<double>(swing1)),
                     math::Abs(static_cast<double>(swing2)));
}

} // namespace

// 일괄 drive: twist·swing 표지 그대로, slerp는 twist || swing이다. skipCustom이면 자식 body가
// Default가 아닌 constraint(arm — Simulated)를 건너뛰고, body 없는 자식(finger·tip)은 건너뛰지
// 않는다.
TEST(SkeletalPhysics_MotorsAllDrives) {
    Ragdoll rig;
    REQUIRE(rig.ready && AddFingerBones(rig));
    const ObjectHandle mesh = SpawnMotors(rig, MotorCase::Normal);
    REQUIRE(!mesh.IsNull());
    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        component.SetAllMotorsAngularPositionDrive(true, false);
        for (usize joint = 0; joint < JointCount; ++joint) {
            CHECK(PositionFlags(DrivesOf(component, joint), false, true, true));
        }

        component.SetAllMotorsAngularPositionDrive(false, false);
        CHECK(PositionFlags(DrivesOf(component, ArmJoint), false, false, false));
        component.SetAllMotorsAngularPositionDrive(true, true, true);
        CHECK(PositionFlags(DrivesOf(component, ArmJoint), false, false, false));
        CHECK(PositionFlags(DrivesOf(component, HandJoint), true, true, true));
        CHECK(PositionFlags(DrivesOf(component, TipJoint), true, true, true));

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
    REQUIRE(rig.ready && AddFingerBones(rig));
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

        // 나머지를 먼저 켜 두어 "그대로"를 complement와 가른다.
        component.SetAllMotorsAngularVelocityDrive(true, true);
        component.SetNamedMotorsAngularVelocityDrive(false, false, Span<const Name>(&arm, 1));
        CHECK(VelocityFlags(DrivesOf(component, ArmJoint), false, false, false));
        CHECK(VelocityFlags(DrivesOf(component, HandJoint), true, true, true));
        CHECK(VelocityFlags(DrivesOf(component, FingerJoint), true, true, true));
    });
}

// drive 값: twist·swing·slerp에 같은 값(선형 drive는 그대로), skipCustom은 arm을 건너뛴다. 음수·
// 비유한 값은 InvalidArgument이고 아무것도 바꾸지 않는다.
TEST(SkeletalPhysics_MotorsDriveParams) {
    Ragdoll rig;
    REQUIRE(rig.ready && AddFingerBones(rig));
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

// pose tick이 애니메이션 local 회전을 각 자세 목표로 넣는다(기대값은 Transform 합성으로 따로 —
// Frame1 * local * 누적 * Frame2⁻¹, 왼쪽 먼저): arm은 그 yaw, hand는 frame 회전과 함께, finger는
// 그래픽 부모 hand를 누적, tip은 finger·hand를 순서대로 누적한다(축이 달라 순서가 틀리면 값이
// 다르다). hand → root는 그래픽 부모(arm)가 루트가 아니라 루트에서 멈춰 그대로다(UE). 같은 자세로
// 다시 부르면 값이 같아 그대로다.
TEST(SkeletalPhysics_MotorsFollowAnimation) {
    Ragdoll rig;
    REQUIRE(rig.ready && AddFingerBones(rig));
    const ObjectHandle mesh = SpawnMotors(rig, MotorCase::Normal);
    REQUIRE(!mesh.IsNull());
    rig.Frames(1);

    const Transform3d handLocal = Turn(HandPitch, 0.0, 0.0);
    const Transform3d fingerLocal = Turn(0.0, 0.0, FingerRoll);
    const Transform3d tipLocal = Turn(0.0, TipYaw, 0.0);
    const Transform3d expectedHand = Chain({Turn(0.0, 0.0, HandChildFrameRoll), handLocal,
                                            Inverse(Turn(0.0, HandParentFrameYaw, 0.0))});
    const Transform3d expectedFinger = Chain({fingerLocal, handLocal});
    const Transform3d expectedTip =
        Chain({Turn(TipChildFramePitch, 0.0, TipChildFrameRoll), tipLocal, fingerLocal, handLocal,
               Inverse(Turn(0.0, TipParentFrameYaw, 0.0))});

    rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
        CHECK(SameRotation(DrivesOf(component, ArmJoint).orientationTarget.ToQuaternion(),
                           Degrees(0.0, ArmYaw, 0.0)));
        CHECK(SameRotation(DrivesOf(component, HandJoint).orientationTarget.ToQuaternion(),
                           expectedHand.rotation));
        CHECK(SameRotation(DrivesOf(component, FingerJoint).orientationTarget.ToQuaternion(),
                           expectedFinger.rotation));
        CHECK(SameRotation(DrivesOf(component, TipJoint).orientationTarget.ToQuaternion(),
                           expectedTip.rotation));
        CHECK(DrivesOf(component, HandRootJoint).orientationTarget == Rotator<double>());

        const Rotator<double> before = DrivesOf(component, TipJoint).orientationTarget;
        component.UpdateRBJointMotors();
        CHECK(DrivesOf(component, TipJoint).orientationTarget == before);
    });
}

// 목표를 넣지 않는 조건: 표지 거짓, 각 자세 drive 꺼짐(TwistAndSwing 모드의 slerp만, Slerp 모드의
// twist만), 자식 뼈 숨김(hand — 그 아래 finger·tip도 부모 숨김이라 넣지 않는다).
TEST(SkeletalPhysics_MotorsSkipConditions) {
    Ragdoll rig;
    REQUIRE(rig.ready && AddFingerBones(rig));
    const ObjectHandle flagOff = SpawnMotors(rig, MotorCase::FlagOff);
    const ObjectHandle slerpOnly = SpawnMotors(rig, MotorCase::TwistAndSwingSlerpOnly);
    const ObjectHandle twistOnly = SpawnMotors(rig, MotorCase::SlerpModeTwistOnly);
    const ObjectHandle hidden = SpawnMotors(rig, MotorCase::HandHidden);
    REQUIRE(!flagOff.IsNull() && !slerpOnly.IsNull() && !twistOnly.IsNull() && !hidden.IsNull());
    rig.Frames(1);
    const Rotator<double> zero;
    for (const ObjectHandle mesh : {flagOff, slerpOnly, twistOnly}) {
        rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
            for (usize joint = 0; joint < JointCount; ++joint) {
                CHECK(DrivesOf(component, joint).orientationTarget == zero);
            }
        });
    }

    rig.Inspect(hidden, [&](SkeletalMeshComponent& component) noexcept {
        CHECK(SameRotation(DrivesOf(component, ArmJoint).orientationTarget.ToQuaternion(),
                           Degrees(0.0, ArmYaw, 0.0)));
        CHECK(DrivesOf(component, HandJoint).orientationTarget == zero);
        CHECK(DrivesOf(component, FingerJoint).orientationTarget == zero);
        CHECK(DrivesOf(component, TipJoint).orientationTarget == zero);
    });
}

// 장면 효과: 시뮬레이션 arm의 slerp 위치·속도 drive가 애니메이션 yaw 쪽으로 돌린다. 표지가 거짓이면
// 목표가 0이라 drive가 거꾸로 당겨 그만큼 덜 돈다.
TEST(SkeletalPhysics_MotorsDriveScene) {
    Ragdoll rig;
    REQUIRE(rig.ready && AddFingerBones(rig));
    const ObjectHandle driven = SpawnMotors(rig, MotorCase::Normal);
    const ObjectHandle idle = SpawnMotors(rig, MotorCase::FlagOff);
    REQUIRE(!driven.IsNull() && !idle.IsNull());
    for (const ObjectHandle mesh : {driven, idle}) {
        rig.Inspect(mesh, [&](SkeletalMeshComponent& component) noexcept {
            component.SetAllMotorsAngularVelocityDrive(true, true);
            CHECK(component.SetAllMotorsAngularDriveParams(StrongSpring, StrongDamping, 0.0f));
        });
    }

    rig.Frames(DriveFrames);
    const double reached = ArmSwing(rig, driven);
    CHECK(reached >= ReachedLow && reached <= ReachedHigh);
    CHECK(reached - ArmSwing(rig, idle) >= DrivenGapMin);
}

} // namespace rocks::test::skeletal_mesh_physics_motor_tests_file

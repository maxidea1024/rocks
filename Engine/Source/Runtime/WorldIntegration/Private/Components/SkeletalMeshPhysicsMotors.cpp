#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <World/Physics/PhysicsScene.h>
#include <World/Component.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Components/AnimationMode.generated.h>
#include <WorldIntegration/Components/ClipEventPhase.generated.h>
#include <WorldIntegration/Components/KinematicBonesUpdateToPhysics.generated.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/PhysicsTransformUpdateMode.generated.h>
#include <WorldIntegration/Components/SkeletalMeshClipEvent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkinCacheUsage.generated.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.generated.h>
#include <WorldIntegration/Components/VisibilityBasedPoseTick.generated.h>
#include <WorldIntegration/Physics/PhysicsAssetShared.h>
#include <Base/InitializerList.h>

// SkeletalMeshComponent joint motor다(Docs/Design/PhysicsModule 9.9.4절 PH9e5 — UE PhysAnim.cpp
// UpdateRBJointMotors, SkeletalMeshComponentPhysics.cpp SetAllMotors*·SetNamedMotors*).
namespace rocks {

namespace {

constexpr LogCategory LogSkeletalMotors{"WorldIntegration.SkeletalPhysics"};

// 각 자세 drive가 켜졌는지다(UE FAngularDriveConstraint::IsOrientationDriveEnabled — 모드별 표지).
bool IsOrientationDriveEnabled(const ConstraintDrives& drives) noexcept {
    return drives.angularMode == AngularDriveMode::TwistAndSwing
               ? drives.twist.positionDrive || drives.swing.positionDrive
               : drives.slerp.positionDrive;
}

// UE SetOrientationDriveTwistAndSwing + SetOrientationDriveSLERP(twist || swing)다.
void SetPositionDrives(ConstraintDrives& drives, bool swing, bool twist) noexcept {
    drives.twist.positionDrive = twist;
    drives.swing.positionDrive = swing;
    drives.slerp.positionDrive = twist || swing;
}

// UE SetAngularVelocityDriveTwistAndSwing + SetAngularVelocityDriveSLERP(twist || swing)다.
void SetVelocityDrives(ConstraintDrives& drives, bool swing, bool twist) noexcept {
    drives.twist.velocityDrive = twist;
    drives.swing.velocityDrive = swing;
    drives.slerp.velocityDrive = twist || swing;
}

bool IsValidDriveParam(float value) noexcept {
    return math::IsFinite(value) && value >= 0.0f;
}

bool ContainsName(Span<const Name> names, Name name) noexcept {
    for (const Name& candidate : names) {
        if (candidate == name) {
            return true;
        }
    }

    return false;
}

} // namespace

void SkeletalMeshComponent::PushConstraintDrives(usize index) noexcept {
    const PhysicsConstraintHandle constraint = constraints_[index];
    PhysicsScene* scene = HasWorld() ? GetWorld().GetPhysicsScene() : nullptr;
    if (constraint.IsNull() || scene == nullptr || IsConstraintBroken(index)) {
        return;
    }

    if (auto applied = scene->SetConstraintDrives(constraint, constraintValues_[index].drives);
        !applied) {
        Log::Warning(LogSkeletalMotors,
                     "Skeletal mesh component #{Slot} could not apply drives to ragdoll constraint "
                     "{Index} ({Error})",
                     Handle().slot, index, applied.Error());
    }
}

bool SkeletalMeshComponent::SkipsCustomMotor(const PhysicsAssetShared& asset,
                                             usize index) const noexcept {
    // UE: 자식 뼈 body가 있고 그 physicsType이 Default가 아니면 건너뛴다.
    const int32 body = asset.FindBodyIndex(asset.constraints[index].childBone);
    return body >= 0 &&
           asset.bodies[static_cast<usize>(body)].physicsType != BodyPhysicsType::Default;
}

void SkeletalMeshComponent::UpdateRBJointMotors() noexcept {
    // UE: 표지를 함수 안에서 본다(불러도 표지를 따른다).
    if (!updateJointsFromAnimation_) {
        return;
    }

    const PhysicsAssetShared* asset = GetPhysicsAsset();
    const SkinnedMeshShared* mesh = LoadedSkinnedMesh();
    if (asset == nullptr || mesh == nullptr || constraintValues_.IsEmpty()) {
        return;
    }

    const Span<const Transform3f> pose = AnimationComponentPose();
    const Span<const BoneVisibility> visibility = BoneVisibilityStates();
    // 애니메이션 pose의 부모 상대 local 값이다(UE BoneSpaceTransforms).
    auto localOf = [&](int32 bone) noexcept {
        const int32 parent = mesh->bones.ParentIndex(static_cast<uint32>(bone));
        const Transform3f& value = pose[static_cast<usize>(bone)];
        return (parent < 0 ? value : value.RelativeToDiscardShear(pose[static_cast<usize>(parent)]))
            .ToTransform3d();
    };

    const usize count = math::Min(constraintValues_.Size(), asset->constraints.Size());
    for (usize index = 0; index < count; ++index) {
        const PhysicsAssetConstraint& setup = asset->constraints[index];
        ConstraintProfileValues& values = constraintValues_[index];
        const int32 bone = BoneIndex(setup.childBone);
        if (bone <= 0 || static_cast<usize>(bone) >= pose.Size() ||
            static_cast<usize>(bone) >= visibility.Size() ||
            visibility[static_cast<usize>(bone)] != BoneVisibility::Visible ||
            !IsOrientationDriveEnabled(values.drives)) {
            continue;
        }

        // 그래픽 부모에서 위로 올라가며 physics 부모 뼈를 찾고 지나는 뼈의 local 회전을 누적한다
        // (UE — 루트(0)에 닿으면 이름을 보지 않고 그만, 그래픽 부모가 없으면 못 찾음).
        Quatd control = Quatd::Identity();
        int32 test = mesh->bones.ParentIndex(static_cast<uint32>(bone));
        bool found = test >= 0 && BoneName(static_cast<uint32>(test)) == setup.parentBone;
        while (!found && test >= 0) {
            const Transform3d local = localOf(test);
            if (local.scale.x + local.scale.y + local.scale.z < math::KindaSmallNumber<double>) {
                break;
            }

            // UE ControlBodyToParentBoneTM = ControlBodyToParentBoneTM * RelTM(행렬 — 왼쪽 먼저)의
            // quaternion 순서다.
            control = local.rotation * control;
            test = mesh->bones.ParentIndex(static_cast<uint32>(test));
            if (test <= 0) {
                break;
            }

            found = BoneName(static_cast<uint32>(test)) == setup.parentBone;
        }

        if (!found) {
            continue;
        }

        // UE JointRot = Body1TM * (LocalRot * Control) * Body2TM⁻¹(행렬 — 왼쪽 먼저)이다.
        const Quatd joint = setup.parentFrame.rotation.Conjugate() * control *
                            localOf(bone).rotation * setup.childFrame.rotation;
        auto target = Rotator<double>::TryFromQuaternion(joint);
        if (!target) {
            continue;
        }

        // UE SetAngularOrientationTarget: 같은 값이면 무동작이다.
        if (values.drives.orientationTarget == target.Value()) {
            continue;
        }

        values.drives.orientationTarget = target.Value();
        PushConstraintDrives(index);
    }
}

void SkeletalMeshComponent::SetAllMotorsAngularPositionDrive(bool enableSwing, bool enableTwist,
                                                             bool skipCustomPhysicsType) noexcept {
    const PhysicsAssetShared* asset = GetPhysicsAsset();
    if (asset == nullptr) {
        return;
    }

    const usize count = math::Min(constraintValues_.Size(), asset->constraints.Size());
    for (usize index = 0; index < count; ++index) {
        if (skipCustomPhysicsType && SkipsCustomMotor(*asset, index)) {
            continue;
        }

        SetPositionDrives(constraintValues_[index].drives, enableSwing, enableTwist);
        PushConstraintDrives(index);
    }
}

void SkeletalMeshComponent::SetAllMotorsAngularVelocityDrive(bool enableSwing, bool enableTwist,
                                                             bool skipCustomPhysicsType) noexcept {
    const PhysicsAssetShared* asset = GetPhysicsAsset();
    if (asset == nullptr) {
        return;
    }

    const usize count = math::Min(constraintValues_.Size(), asset->constraints.Size());
    for (usize index = 0; index < count; ++index) {
        if (skipCustomPhysicsType && SkipsCustomMotor(*asset, index)) {
            continue;
        }

        SetVelocityDrives(constraintValues_[index].drives, enableSwing, enableTwist);
        PushConstraintDrives(index);
    }
}

Result<void>
SkeletalMeshComponent::SetAllMotorsAngularDriveParams(float spring, float damping, float forceLimit,
                                                      bool skipCustomPhysicsType) noexcept {
    if (!IsValidDriveParam(spring) || !IsValidDriveParam(damping) ||
        !IsValidDriveParam(forceLimit)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const PhysicsAssetShared* asset = GetPhysicsAsset();
    if (asset == nullptr) {
        return Result<void>::Success();
    }

    const usize count = math::Min(constraintValues_.Size(), asset->constraints.Size());
    for (usize index = 0; index < count; ++index) {
        if (skipCustomPhysicsType && SkipsCustomMotor(*asset, index)) {
            continue;
        }

        // UE FAngularDriveConstraint::SetDriveParams: twist·swing·slerp 모두 같은 값이다.
        ConstraintDrives& drives = constraintValues_[index].drives;
        for (ConstraintDrive* drive : {&drives.twist, &drives.swing, &drives.slerp}) {
            drive->stiffness = spring;
            drive->damping = damping;
            drive->maxForce = forceLimit;
        }

        PushConstraintDrives(index);
    }

    return Result<void>::Success();
}

void SkeletalMeshComponent::SetNamedMotorsAngularPositionDrive(
    bool enableSwing, bool enableTwist, Span<const Name> bones,
    bool setOtherBodiesToComplement) noexcept {
    const PhysicsAssetShared* asset = GetPhysicsAsset();
    if (asset == nullptr) {
        return;
    }

    const usize count = math::Min(constraintValues_.Size(), asset->constraints.Size());
    for (usize index = 0; index < count; ++index) {
        ConstraintDrives& drives = constraintValues_[index].drives;
        if (ContainsName(bones, asset->constraints[index].childBone)) {
            SetPositionDrives(drives, enableSwing, enableTwist);
        } else if (setOtherBodiesToComplement) {
            // UE: twist·swing은 각각 반대, slerp는 !(twist || swing)이다.
            SetPositionDrives(drives, !enableSwing, !enableTwist);
            drives.slerp.positionDrive = !(enableTwist || enableSwing);
        } else {
            continue;
        }

        PushConstraintDrives(index);
    }
}

void SkeletalMeshComponent::SetNamedMotorsAngularVelocityDrive(
    bool enableSwing, bool enableTwist, Span<const Name> bones,
    bool setOtherBodiesToComplement) noexcept {
    const PhysicsAssetShared* asset = GetPhysicsAsset();
    if (asset == nullptr) {
        return;
    }

    const usize count = math::Min(constraintValues_.Size(), asset->constraints.Size());
    for (usize index = 0; index < count; ++index) {
        ConstraintDrives& drives = constraintValues_[index].drives;
        if (ContainsName(bones, asset->constraints[index].childBone)) {
            SetVelocityDrives(drives, enableSwing, enableTwist);
        } else if (setOtherBodiesToComplement) {
            SetVelocityDrives(drives, !enableSwing, !enableTwist);
            drives.slerp.velocityDrive = !(enableTwist || enableSwing);
        } else {
            continue;
        }

        PushConstraintDrives(index);
    }
}

} // namespace rocks

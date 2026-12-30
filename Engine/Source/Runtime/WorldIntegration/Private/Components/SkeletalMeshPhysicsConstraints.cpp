#include <Collision/ConstraintValidation.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Object/ObjectRefs.h>
#include <World/Physics/BodyForce.h>
#include <World/Physics/BodyKinematics.h>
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

// SkeletalMeshComponent 래그돌 constraint API와 weld 루트 판정이다(Docs/Design/PhysicsModule 9.5절
// 9 PH9d3c — UE SkeletalMeshComponentPhysics.cpp FindConstraintIndex·FindConstraintBoneName·
// GetCurrentJointAngles·SetAngularLimits·BreakConstraint·UpdateMeshForBrokenConstraints·
// SetConstraintProfile(ForAll)·OnConstraintBrokenWrapper, PrimitiveComponentPhysics.cpp
// GetRootWelded·GetRootBodyAndBoneName).
namespace rocks {

namespace {

constexpr LogCategory LogSkeletalConstraints{"WorldIntegration.SkeletalPhysics"};

// UE SetAngularLimits의 각 → 운동 규칙이다(0이면 Locked, 180 이상이면 Free, 아니면 Limited).
// Free의 각은 쓰지 않으므로 장면 검증 범위 안으로 자른다(9.8절).
void SetAngularAxis(ConstraintMotion& motion, double& limit, double degrees) noexcept {
    if (degrees == 0.0) {
        motion = ConstraintMotion::Locked;
        limit = degrees;
    } else if (degrees >= ConstraintMaxAngularLimitDegrees) {
        motion = ConstraintMotion::Free;
        limit = ConstraintMaxAngularLimitDegrees;
    } else {
        motion = ConstraintMotion::Limited;
        limit = degrees;
    }
}

bool IsValidAngularLimit(float degrees) noexcept {
    return math::IsFinite(degrees) && degrees >= 0.0f;
}

// UE UpdateMeshForBrokenConstraints의 drive 끄기다. 판정과 끄기를 UE 그대로 옮긴다:
// - 선형 위치(속도) drive가 켜져 있으면(X·Y·Z 가운데 하나) X·Y·Z 위치(속도)를 끈다.
// - 각 자세(속도) drive가 켜져 있으면(UE IsOrientationDriveEnabled·IsVelocityDriveEnabled —
//   TwistAndSwing 모드면 twist·swing, Slerp 모드면 slerp 표지를 본다) twist·swing 위치(속도)만
//   끈다(SetOrientationDriveTwistAndSwing·SetAngularVelocityDriveTwistAndSwing). 그래서 Slerp
//   모드의 slerp drive는 켜진 채 남는다.
// 바뀌었으면 참이다.
bool DisableBrokenChainDrives(ConstraintDrives& drives) noexcept {
    const bool twistAndSwing = drives.angularMode == AngularDriveMode::TwistAndSwing;
    const bool linearPosition = drives.linearX.positionDrive || drives.linearY.positionDrive ||
                                drives.linearZ.positionDrive;
    const bool linearVelocity = drives.linearX.velocityDrive || drives.linearY.velocityDrive ||
                                drives.linearZ.velocityDrive;
    const bool orientation = twistAndSwing
                                 ? drives.twist.positionDrive || drives.swing.positionDrive
                                 : drives.slerp.positionDrive;
    const bool angularVelocity = twistAndSwing
                                     ? drives.twist.velocityDrive || drives.swing.velocityDrive
                                     : drives.slerp.velocityDrive;
    for (ConstraintDrive* drive : {&drives.linearX, &drives.linearY, &drives.linearZ}) {
        drive->positionDrive = drive->positionDrive && !linearPosition;
        drive->velocityDrive = drive->velocityDrive && !linearVelocity;
    }

    for (ConstraintDrive* drive : {&drives.twist, &drives.swing}) {
        drive->positionDrive = drive->positionDrive && !orientation;
        drive->velocityDrive = drive->velocityDrive && !angularVelocity;
    }

    return linearPosition || linearVelocity || orientation || angularVelocity;
}

} // namespace

int32 SkeletalMeshComponent::FindConstraintIndex(Name joint) const noexcept {
    const PhysicsAssetShared* asset = GetPhysicsAsset();
    return asset != nullptr ? asset->FindConstraintIndex(joint) : NoConstraintIndex;
}

Name SkeletalMeshComponent::FindConstraintBoneName(int32 index) const noexcept {
    const PhysicsAssetShared* asset = GetPhysicsAsset();
    if (asset == nullptr || index < 0 || static_cast<usize>(index) >= asset->constraints.Size()) {
        return Name();
    }

    return asset->constraints[static_cast<usize>(index)].childBone;
}

const ConstraintProfileValues*
SkeletalMeshComponent::GetConstraintInstanceValues(int32 index) const noexcept {
    if (index < 0 || static_cast<usize>(index) >= constraintValues_.Size()) {
        return nullptr;
    }

    return &constraintValues_[static_cast<usize>(index)];
}

bool SkeletalMeshComponent::GetCurrentJointAngles(Name joint, float& swing1Degrees,
                                                  float& twistDegrees,
                                                  float& swing2Degrees) const noexcept {
    // UE: instance 범위 밖이면 출력을 그대로 둔다.
    const int32 index = FindConstraintIndex(joint);
    if (index < 0 || static_cast<usize>(index) >= constraints_.Size()) {
        return false;
    }

    const PhysicsConstraintHandle constraint = constraints_[static_cast<usize>(index)];
    const PhysicsScene* scene = HasWorld() ? GetWorld().GetPhysicsScene() : nullptr;
    if (constraint.IsNull() || scene == nullptr) {
        // UE: terminated instance의 각은 0이다.
        swing1Degrees = 0.0f;
        twistDegrees = 0.0f;
        swing2Degrees = 0.0f;
        return true;
    }

    auto read = scene->ReadConstraint(constraint);
    if (!read) {
        Log::Warning(LogSkeletalConstraints,
                     "Skeletal mesh component #{Slot} could not read ragdoll constraint {Index} "
                     "({Error})",
                     Handle().slot, index, read.Error());
        return false;
    }

    swing1Degrees = static_cast<float>(math::RadiansToDegrees(read.Value().swing1Radians));
    twistDegrees = static_cast<float>(math::RadiansToDegrees(read.Value().twistRadians));
    swing2Degrees = static_cast<float>(math::RadiansToDegrees(read.Value().swing2Radians));
    return true;
}

bool SkeletalMeshComponent::IsConstraintBroken(usize index) const noexcept {
    const PhysicsConstraintHandle constraint = constraints_[index];
    const PhysicsScene* scene = HasWorld() ? GetWorld().GetPhysicsScene() : nullptr;
    if (constraint.IsNull() || scene == nullptr) {
        return false;
    }

    auto read = scene->ReadConstraint(constraint);
    if (!read) {
        Log::Warning(LogSkeletalConstraints,
                     "Skeletal mesh component #{Slot} could not read ragdoll constraint {Index}; "
                     "keeping its scene values ({Error})",
                     Handle().slot, index, read.Error());
        return true;
    }

    return read.Value().broken;
}

double SkeletalMeshComponent::LinearLimitScale(usize index) const noexcept {
    // UE bScaleLinearLimits ? LastKnownScale : 1(9.9.11절). constraint 칸은 에셋 순이다
    // (불변식). 어긋나면 계약 위반을 드러내고 UE 기본(곱함)으로 둔다.
    const PhysicsAssetShared* asset = GetPhysicsAsset();
    if (asset == nullptr || index >= asset->constraints.Size()) {
        Log::Error(LogSkeletalConstraints,
                   "Skeletal mesh component #{Slot} has ragdoll constraint {Index} without a "
                   "matching physics asset constraint ({Count} in the asset); scaling its "
                   "linear limit",
                   Handle().slot, index, asset == nullptr ? usize{0} : asset->constraints.Size());
        return constraintScale_;
    }

    return asset->constraints[index].scaleLinearLimits ? constraintScale_ : 1.0;
}

void SkeletalMeshComponent::PushConstraintValues(usize index) noexcept {
    // UE CopyProfilePropertiesFrom: 끊기지 않은 constraint에만 넣는다(ExecuteOnUnbrokenConstraint).
    const PhysicsConstraintHandle constraint = constraints_[index];
    PhysicsScene* scene = HasWorld() ? GetWorld().GetPhysicsScene() : nullptr;
    if (constraint.IsNull() || scene == nullptr || IsConstraintBroken(index)) {
        return;
    }

    const ConstraintProfileValues& values = constraintValues_[index];
    ConstraintLimits limits = values.limits;
    limits.linearLimit *= LinearLimitScale(index);
    Result<void> applied = scene->SetConstraintLimits(constraint, limits);
    if (applied) {
        applied = scene->SetConstraintDrives(constraint, values.drives);
    }

    if (applied) {
        applied = scene->SetConstraintBreak(constraint, values.breaking);
    }

    if (applied) {
        applied = scene->SetConstraintDisableCollision(constraint, values.disableCollision);
    }

    if (!applied) {
        Log::Warning(LogSkeletalConstraints,
                     "Skeletal mesh component #{Slot} could not apply profile values to ragdoll "
                     "constraint {Index} ({Error})",
                     Handle().slot, index, applied.Error());
    }
}

Result<void> SkeletalMeshComponent::SetAngularLimits(Name joint, float swing1Degrees,
                                                     float twistDegrees,
                                                     float swing2Degrees) noexcept {
    if (!IsValidAngularLimit(swing1Degrees) || !IsValidAngularLimit(twistDegrees) ||
        !IsValidAngularLimit(swing2Degrees)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // UE: 범위 밖·terminated면 무동작이다.
    const int32 index = FindConstraintIndex(joint);
    if (index < 0 || static_cast<usize>(index) >= constraints_.Size() ||
        constraints_[static_cast<usize>(index)].IsNull()) {
        return Result<void>::Success();
    }

    const usize slot = static_cast<usize>(index);
    const PhysicsAssetShared* asset = GetPhysicsAsset();
    ConstraintLimits limits = constraintValues_[slot].limits;
    SetAngularAxis(limits.swing1, limits.swing1LimitDegrees, swing1Degrees);
    SetAngularAxis(limits.twist, limits.twistLimitDegrees, twistDegrees);
    SetAngularAxis(limits.swing2, limits.swing2LimitDegrees, swing2Degrees);

    // 장면에 먼저 넣는다: 거부되면 아무것도 바꾸지 않고 그 오류다.
    PhysicsScene* scene = HasWorld() ? GetWorld().GetPhysicsScene() : nullptr;
    if (scene != nullptr && !IsConstraintBroken(slot)) {
        ConstraintLimits scaled = limits;
        scaled.linearLimit *= LinearLimitScale(slot);
        if (auto applied = scene->SetConstraintLimits(constraints_[slot], scaled); !applied) {
            return applied;
        }
    }

    constraintValues_[slot].limits = limits;

    // UE: 자식 body가 시뮬레이션 중이면 SetInstanceSimulatePhysics(true, false)다(무게 1).
    if (const int32 child = BodyInstanceIndex(asset->constraints[slot].childBone);
        child != NoPhysicsBody && IsBodySimulating(child)) {
        SetBodySimulate(static_cast<usize>(child), true);
        UpdateEndPhysicsRegistration();
    }

    return Result<void>::Success();
}

void SkeletalMeshComponent::UpdateMeshForBrokenConstraints() noexcept {
    const PhysicsAssetShared* asset = GetPhysicsAsset();
    if (asset == nullptr || LoadedSkinnedMesh() == nullptr) {
        return;
    }

    for (usize index = 0; index < constraints_.Size() && index < asset->constraints.Size();
         ++index) {
        // UE IsTerminated: 장면 constraint가 없다(만들지 못한 것 포함).
        if (!constraints_[index].IsNull()) {
            continue;
        }

        BodiesBelow below;
        below.bone = BoneIndex(asset->constraints[index].childBone);
        below.active = below.bone >= 0;
        below.includeSelf = true;
        if (!below.active) {
            continue;
        }

        for (usize body = 0; body < bodies_.Size() && body < asset->bodies.Size(); ++body) {
            if (!IsBodyBelow(below, body)) {
                continue;
            }

            // UE IsInstanceSimulatingPhysics는 무효 body에서 거짓이라 표지를 다시 켠다
            // (SetBodySimulate는 handle 없으면 값만 둔다).
            if (!IsBodySimulating(static_cast<int32>(body))) {
                SetBodySimulate(body, true);
            }

            const int32 chained = asset->FindConstraintIndex(asset->bodies[body].boneName);
            if (chained >= 0 && static_cast<usize>(chained) < constraintValues_.Size() &&
                DisableBrokenChainDrives(constraintValues_[static_cast<usize>(chained)].drives)) {
                PushConstraintValues(static_cast<usize>(chained));
            }
        }
    }
}

void SkeletalMeshComponent::BreakConstraint(const Vec3d& impulse, const Vec3d& location,
                                            Name joint) noexcept {
    const int32 index = FindConstraintIndex(joint);
    if (index < 0 || static_cast<usize>(index) >= constraints_.Size() ||
        constraints_[static_cast<usize>(index)].IsNull()) {
        return;
    }

    const usize slot = static_cast<usize>(index);
    const PhysicsAssetShared* asset = GetPhysicsAsset();
    PhysicsScene* scene = HasWorld() ? GetWorld().GetPhysicsScene() : nullptr;
    if (asset == nullptr || scene == nullptr) {
        return;
    }

    // UE: 자식 body가 시뮬레이션하지 않으면 켠다(무게 1). 장면 constraint는 Movable 컴포넌트에만
    // 있으므로(9.5절 1) 여기서 Static 전환 경고(AllowsBodySimulation)는 생기지 않는다.
    if (const int32 child = BodyInstanceIndex(asset->constraints[slot].childBone);
        child != NoPhysicsBody && !IsBodySimulating(child)) {
        SetBodySimulate(static_cast<usize>(child), true);
    }

    // UE TermConstraint: 장면 constraint를 놓는다(끊김 통지는 없다).
    scene->DestroyConstraint(constraints_[slot]);
    constraints_[slot] = PhysicsConstraintHandle{};

    UpdateMeshForBrokenConstraints();
    MeasureTransformToRootIfSimulating();
    UpdateEndPhysicsRegistration();

    // UE AddImpulseAtLocation(Impulse, HitLocation, BoneName): joint 이름 뼈 body다.
    if (const int32 body = BodyInstanceIndex(joint);
        body != NoPhysicsBody && !bodies_[static_cast<usize>(body)].IsNull()) {
        BodyForce force;
        force.kind = BodyForceKind::ImpulseAtLocation;
        force.value = impulse;
        force.location = location;
        scene->ApplyBodyForce(bodies_[static_cast<usize>(body)], force);
    }
}

void SkeletalMeshComponent::ApplyConstraintProfile(usize index, Name profile,
                                                   bool defaultIfNotFound) noexcept {
    const PhysicsAssetConstraint& constraint = GetPhysicsAsset()->constraints[index];
    const ConstraintProfileValues* values = nullptr;
    if (profile.IsNone()) {
        values = &constraint.defaults;
    } else {
        for (const ConstraintProfile& candidate : constraint.profiles) {
            if (candidate.profileName == profile) {
                values = &candidate.values;
                break;
            }
        }

        if (values == nullptr && defaultIfNotFound) {
            values = &constraint.defaults;
        }
    }

    if (values == nullptr) {
        return;
    }

    constraintValues_[index] = *values;
    PushConstraintValues(index);
}

void SkeletalMeshComponent::SetConstraintProfile(Name joint, Name profile,
                                                 bool defaultIfNotFound) noexcept {
    // UE: physics asset이 있어야 하고 instance 범위 안이어야 한다.
    const PhysicsAssetShared* asset = GetPhysicsAsset();
    const int32 index = FindConstraintIndex(joint);
    if (asset == nullptr || index < 0 || static_cast<usize>(index) >= constraintValues_.Size() ||
        static_cast<usize>(index) >= asset->constraints.Size()) {
        return;
    }

    ApplyConstraintProfile(static_cast<usize>(index), profile, defaultIfNotFound);
}

void SkeletalMeshComponent::SetConstraintProfileForAll(Name profile,
                                                       bool defaultIfNotFound) noexcept {
    const PhysicsAssetShared* asset = GetPhysicsAsset();
    if (asset == nullptr) {
        return;
    }

    for (usize index = 0; index < constraintValues_.Size() && index < asset->constraints.Size();
         ++index) {
        ApplyConstraintProfile(index, profile, defaultIfNotFound);
    }
}

void SkeletalMeshComponent::OnRagdollConstraintBroken(World& world, ObjectHandle owner,
                                                      PhysicsConstraintHandle constraint) noexcept {
    // UE OnConstraintBrokenWrapper: 그 사이 물리 상태를 다시 만들어 handle이 없으면 내지 않는다.
    (void)world.With<SkeletalMeshComponent>(owner, [&](SkeletalMeshComponent& component) noexcept {
        for (usize index = 0; index < component.constraints_.Size(); ++index) {
            if (component.constraints_[index] == constraint) {
                component.constraintBroken.Broadcast({world.Objects(), world.Access(), owner},
                                                     WeakObjectRef<SkeletalMeshComponent>(owner),
                                                     static_cast<int32>(index));
                return;
            }
        }
    });
}

bool SkeletalMeshComponent::StopsWeldRootSearch(StringView socket, PhysicsBodyHandle& boneBody,
                                                bool& boneSimulating) const noexcept {
    boneBody = PhysicsBodyHandle{};
    boneSimulating = false;
    // UE GetRootBodyAndBoneName: 뼈 이름으로 찾고, 없으면 메시 socket의 뼈로 찾는다. 이름은 사본
    // 이름 pool에서 찾는다(intern하지 않는다 — 없는 원문이면 그런 뼈·socket도 없다).
    Name bone;
    const SkinnedMeshShared* mesh = LoadedSkinnedMesh();
    if (!socket.IsEmpty()) {
        if (mesh == nullptr || mesh->names == nullptr) {
            return true;
        }

        auto found = mesh->names->TryFind(socket);
        if (!found) {
            return true;
        }

        bone = found.Value();
    }

    int32 body = BodyInstanceIndex(bone);
    if (body == NoPhysicsBody && !bone.IsNone()) {
        const int32 socketIndex = mesh->bones.FindSocket(bone);
        if (socketIndex >= 0) {
            const int32 socketBone = mesh->bones.Sockets()[static_cast<usize>(socketIndex)].bone;
            if (socketBone >= 0) {
                body = BodyInstanceIndex(mesh->bones.BoneName(static_cast<uint32>(socketBone)));
            }
        }
    }

    if (body == NoPhysicsBody) {
        return true;
    }

    // UE: body instance가 있고 무효면(뼈가 메시에 없어 만들지 않음) 지나친다.
    if (bodies_[static_cast<usize>(body)].IsNull()) {
        return false;
    }

    boneBody = bodies_[static_cast<usize>(body)];
    // 서버가 위치를 정해 잠시 Kinematic인 뼈에도 서버와 같게 용접한다.
    boneSimulating = IsBodySetToSimulate(body);
    return true;
}

Transform SkeletalMeshComponent::WeldTargetWorldTransform(PhysicsBodyHandle body) const noexcept {
    PhysicsScene* scene = HasWorld() ? GetWorld().GetPhysicsScene() : nullptr;
    for (usize index = 0; index < bodies_.Size() && scene != nullptr; ++index) {
        if (body.IsNull() || bodies_[index] != body) {
            continue;
        }

        // 읽기 실패는 지운 handle뿐이다. 그때는 뒤의 WeldBody가 StaleHandle로 실패하고 Warning
        // WeldFailed를 남기므로(자기 body로 남음) 여기서는 기반 값을 돌려준다.
        auto read = scene->ReadKinematics(body);
        if (!read) {
            break;
        }

        return Transform(read.Value().rotation, read.Value().location, bodyScales_[index]);
    }

    return PrimitiveComponent::WeldTargetWorldTransform(body);
}

BodySettings* SkeletalMeshComponent::WeldBodySettings(PhysicsBodyHandle body) noexcept {
    for (usize index = 0; index < bodies_.Size() && !body.IsNull(); ++index) {
        if (bodies_[index] == body && index < bodyInstanceSettings_.Size()) {
            return &bodyInstanceSettings_[index];
        }
    }

    return nullptr;
}

const BodySettings* SkeletalMeshComponent::WeldBodySettings(PhysicsBodyHandle body) const noexcept {
    for (usize index = 0; index < bodies_.Size() && !body.IsNull(); ++index) {
        if (bodies_[index] == body && index < bodyInstanceSettings_.Size()) {
            return &bodyInstanceSettings_[index];
        }
    }

    return nullptr;
}

} // namespace rocks

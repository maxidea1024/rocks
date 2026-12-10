#include <Collision/BodySettings.generated.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <World/Physics/BodyForce.h>
#include <World/Physics/BodySettingsChange.h>
#include <World/Physics/PhysicsScene.h>
#include <World/World.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>

// SkeletalMeshComponent 래그돌 일괄 API와 충돌 통지다(Docs/Design/PhysicsModule 9.5절 7·8 PH9d3b —
// UE SkeletalMeshComponentPhysics.cpp PutAllRigidBodiesToSleep·IsAnyRigidBodyAwake·
// SetAllPhysics*·ApplyDeltaToAllPhysicsTransforms·Add*ToAllBodiesBelow·SetAllMassScale·SetAllUseCCD·
// SetEnableBodyGravity·SetNotifyRigidBodyCollision 계열).
namespace rocks {

namespace {

constexpr LogCategory LogSkeletalPhysicsBulk{"WorldIntegration.SkeletalPhysics"};

// 고정 스텝 밖의 힘은 그 프레임의 모든 고정 스텝에 준다(PrimitiveComponent::ApplyBodyForce와
// 같다 — UE AddForce의 bAllowSubstepping 참).
void ApplyBulkForce(World& world, PhysicsScene& scene, PhysicsBodyHandle body,
                    const BodyForce& force) noexcept {
    BodyForce command = force;
    command.everyFixedStep = !world.InFixedSteps();
    scene.ApplyBodyForce(body, command);
}

} // namespace

int32 SkeletalMeshComponent::BodyInstanceIndex(Name bone) const noexcept {
    const int32 body = bone.IsNone() ? rootBody_ : BodyIndex(bone);
    return body >= 0 && static_cast<usize>(body) < bodyInstanceSettings_.Size() ? body
                                                                                : NoPhysicsBody;
}

const BodySettings* SkeletalMeshComponent::GetBodyInstanceSettings(Name bone) const noexcept {
    const int32 body = BodyInstanceIndex(bone);
    return body == NoPhysicsBody ? nullptr : &bodyInstanceSettings_[static_cast<usize>(body)];
}

void SkeletalMeshComponent::SetBodyNotifyValue(usize body, bool notify) noexcept {
    // 실행 값은 실효 값(body && 컴포넌트)이다(UE BuildBodyFilterData의 AND — 9.5절 PH9d3b).
    const bool value = notify && GetBodySettings().notifyRigidBodyCollision;
    BodySettings& settings = bodyInstanceSettings_[body];
    if (settings.notifyRigidBodyCollision == value) {
        return;
    }

    settings.notifyRigidBodyCollision = value;
    PhysicsScene* scene = HasWorld() ? GetWorld().GetPhysicsScene() : nullptr;
    if (scene != nullptr && !bodies_[body].IsNull()) {
        scene->SetBodyNotifyContacts(bodies_[body], value);
    }
}

void SkeletalMeshComponent::SetBodyGravityValue(usize body, bool enable) noexcept {
    // UE FBodyInstance::SetEnableGravity: 같은 값이면 아무것도 하지 않는다(깨우지도 않는다).
    BodySettings& settings = bodyInstanceSettings_[body];
    if (settings.enableGravity == enable) {
        return;
    }

    settings.enableGravity = enable;
    PhysicsScene* scene = HasWorld() ? GetWorld().GetPhysicsScene() : nullptr;
    if (scene != nullptr && !bodies_[body].IsNull()) {
        scene->UpdateBodySettings(bodies_[body], settings, BodySettingsChange::Gravity);
    }
}

bool SkeletalMeshComponent::ReadRootBodyPose(BodyKinematics& out) const noexcept {
    // UE RootBI->IsValidBodyInstance(): 루트 body가 장면에 있어야 한다.
    const PhysicsBodyHandle root = RootPhysicsBody();
    const PhysicsScene* scene = HasWorld() ? GetWorld().GetPhysicsScene() : nullptr;
    if (root.IsNull() || scene == nullptr) {
        return false;
    }

    auto read = scene->ReadKinematics(root);
    if (!read) {
        Log::Warning(LogSkeletalPhysicsBulk,
                     "Skeletal mesh component #{Slot} could not read its root body pose ({Error})",
                     Handle().slot, read.Error());
        return false;
    }

    out = read.Value();
    return true;
}

void SkeletalMeshComponent::PutAllRigidBodiesToSleep() noexcept {
    PhysicsScene* scene = HasWorld() ? GetWorld().GetPhysicsScene() : nullptr;
    if (scene == nullptr) {
        return;
    }

    for (const PhysicsBodyHandle body : bodies_) {
        if (!body.IsNull()) {
            scene->SetBodyAwake(body, false);
        }
    }
}

bool SkeletalMeshComponent::IsAnyRigidBodyAwake() const noexcept {
    const PhysicsScene* scene = HasWorld() ? GetWorld().GetPhysicsScene() : nullptr;
    if (scene == nullptr) {
        return false;
    }

    // UE IsInstanceAwake는 Dynamic body만 참이다(Kinematic·Static·무효 body 거짓).
    for (usize body = 0; body < bodies_.Size(); ++body) {
        if (!IsBodySimulating(static_cast<int32>(body))) {
            continue;
        }

        auto read = scene->ReadKinematics(bodies_[body]);
        if (!read) {
            Log::Warning(LogSkeletalPhysicsBulk,
                         "Skeletal mesh component #{Slot} could not read ragdoll body {Body} to "
                         "check whether it is awake ({Error})",
                         Handle().slot, body, read.Error());
            continue;
        }

        if (read.Value().awake) {
            return true;
        }
    }

    return false;
}

void SkeletalMeshComponent::AddForceToAllBodiesBelow(const Vec3d& force, Name bone,
                                                     bool accelChange, bool includeSelf) noexcept {
    PhysicsScene* scene = HasWorld() ? GetWorld().GetPhysicsScene() : nullptr;
    if (scene == nullptr) {
        return;
    }

    BodyForce command;
    command.kind = BodyForceKind::Force;
    command.value = force;
    command.massIndependent = accelChange;
    World& world = GetWorld();
    (void)ForEachBodyBelow(bone, includeSelf, false, [&](int32, PhysicsBodyHandle body) noexcept {
        if (!body.IsNull()) {
            ApplyBulkForce(world, *scene, body, command);
        }
    });
}

void SkeletalMeshComponent::AddImpulseToAllBodiesBelow(const Vec3d& impulse, Name bone,
                                                       bool velChange, bool includeSelf) noexcept {
    PhysicsScene* scene = HasWorld() ? GetWorld().GetPhysicsScene() : nullptr;
    if (scene == nullptr) {
        return;
    }

    BodyForce command;
    command.kind = BodyForceKind::Impulse;
    command.value = impulse;
    command.massIndependent = velChange;
    World& world = GetWorld();
    (void)ForEachBodyBelow(bone, includeSelf, false, [&](int32, PhysicsBodyHandle body) noexcept {
        if (!body.IsNull()) {
            ApplyBulkForce(world, *scene, body, command);
        }
    });
}

void SkeletalMeshComponent::SetAllBodiesBelowLinearVelocity(Name bone, const Vec3d& velocity,
                                                            bool includeSelf) noexcept {
    // UE: 뼈의 body instance가 있을 때만 Below를 돈다.
    PhysicsScene* scene = HasWorld() ? GetWorld().GetPhysicsScene() : nullptr;
    if (scene == nullptr || BodyInstanceIndex(bone) == NoPhysicsBody) {
        return;
    }

    (void)ForEachBodyBelow(bone, includeSelf, false, [&](int32, PhysicsBodyHandle body) noexcept {
        if (!body.IsNull()) {
            scene->SetBodyLinearVelocity(body, velocity, false);
        }
    });
}

Vec3d SkeletalMeshComponent::GetBoneLinearVelocity(Name bone) const noexcept {
    const int32 body = BodyInstanceIndex(bone);
    const PhysicsScene* scene = HasWorld() ? GetWorld().GetPhysicsScene() : nullptr;
    if (body == NoPhysicsBody || scene == nullptr || bodies_[static_cast<usize>(body)].IsNull()) {
        return Vec3d::Zero();
    }

    auto read = scene->ReadKinematics(bodies_[static_cast<usize>(body)]);
    if (!read) {
        Log::Warning(LogSkeletalPhysicsBulk,
                     "Skeletal mesh component #{Slot} could not read the velocity of ragdoll body "
                     "{Body} ({Error})",
                     Handle().slot, body, read.Error());
        return Vec3d::Zero();
    }

    return read.Value().linearVelocity;
}

void SkeletalMeshComponent::SetAllBodiesBelowPhysicsDisabled(Name bone, bool disabled,
                                                             bool includeSelf) noexcept {
    PhysicsScene* scene = HasWorld() ? GetWorld().GetPhysicsScene() : nullptr;
    // UE SMP:1479: ForEachBodyBelow(skipCustomType 거짓)의 body마다 끄고, 다시 켜면 뼈 자세로
    // 순간이동한다(SetBodyTransform TeleportPhysics·autoWake). 물리 상태가 없으면
    // ForEachBodyBelow가 알린다.
    const Transform3d componentWorld =
        Transform(WorldQuaternion(), WorldLocation(), WorldScale3D()).ToTransform3d();
    Span<const Transform3f> pose = ComponentSpaceTransforms();
    (void)ForEachBodyBelow(
        bone, includeSelf, false, [&](int32 body, PhysicsBodyHandle handle) noexcept {
            if (scene == nullptr || handle.IsNull()) {
                return;
            }

            if (auto set = scene->SetBodyPhysicsDisabled(handle, disabled); !set) {
                Log::Warning(LogSkeletalPhysicsBulk,
                             "Skeletal mesh component #{Slot} could not change physics disable of "
                             "ragdoll body {Body} ({Error})",
                             Handle().slot, body, set.Error());
                return;
            }

            const usize index = static_cast<usize>(body);
            const int32 poseBone = bodyBones_[index];
            if (disabled || poseBone < 0 || static_cast<usize>(poseBone) >= pose.Size()) {
                return;
            }

            const Transform3d boneWorld = Transform3d::MultiplyDiscardShear(
                pose[static_cast<usize>(poseBone)].ToTransform3d(), componentWorld);
            if (!boneWorld.IsValid()) {
                Log::Warning(
                    LogSkeletalPhysicsBulk,
                    "Skeletal mesh component #{Slot} left re-enabled ragdoll body {Body} in "
                    "place: its bone transform is invalid",
                    Handle().slot, body);
                return;
            }

            // scale은 body의 지금 값이다(뼈 scale로 형상을 다시 만들지 않는다 — 9.9.5절).
            scene->SetBodyTransform(
                handle, Transform(boneWorld.rotation, boneWorld.translation, bodyScales_[index]),
                TeleportMode::TeleportPhysics);
        });
}

bool SkeletalMeshComponent::IsBodyPhysicsDisabled(Name bone) const noexcept {
    const int32 body = BodyInstanceIndex(bone);
    const PhysicsScene* scene = HasWorld() ? GetWorld().GetPhysicsScene() : nullptr;
    if (body == NoPhysicsBody || scene == nullptr || bodies_[static_cast<usize>(body)].IsNull()) {
        return false;
    }

    auto read = scene->IsBodyPhysicsDisabled(bodies_[static_cast<usize>(body)]);
    if (!read) {
        Log::Warning(LogSkeletalPhysicsBulk,
                     "Skeletal mesh component #{Slot} could not read physics disable of ragdoll "
                     "body {Body} ({Error})",
                     Handle().slot, body, read.Error());
        return false;
    }

    return read.Value();
}

void SkeletalMeshComponent::SetAllPhysicsLinearVelocity(const Vec3d& velocity,
                                                        bool addToCurrent) noexcept {
    PhysicsScene* scene = HasWorld() ? GetWorld().GetPhysicsScene() : nullptr;
    if (scene == nullptr) {
        return;
    }

    for (const PhysicsBodyHandle body : bodies_) {
        if (!body.IsNull()) {
            scene->SetBodyLinearVelocity(body, velocity, addToCurrent);
        }
    }
}

void SkeletalMeshComponent::SetAllPhysicsAngularVelocityInRadians(const Vec3d& velocity,
                                                                  bool addToCurrent) noexcept {
    // UE: 루트 body 번호가 있을 때만 모든 body에 넣는다.
    PhysicsScene* scene = HasWorld() ? GetWorld().GetPhysicsScene() : nullptr;
    if (scene == nullptr || rootBody_ < 0 || static_cast<usize>(rootBody_) >= bodies_.Size()) {
        return;
    }

    for (const PhysicsBodyHandle body : bodies_) {
        if (!body.IsNull()) {
            scene->SetBodyAngularVelocity(body, velocity, addToCurrent);
        }
    }
}

void SkeletalMeshComponent::SetAllPhysicsAngularVelocityInDegrees(const Vec3d& velocity,
                                                                  bool addToCurrent) noexcept {
    SetAllPhysicsAngularVelocityInRadians(Vec3d(math::DegreesToRadians(velocity.x),
                                                math::DegreesToRadians(velocity.y),
                                                math::DegreesToRadians(velocity.z)),
                                          addToCurrent);
}

void SkeletalMeshComponent::MoveAllBodies(const Vec3d& deltaLocation, const Quatd& left,
                                          const Quatd& right) noexcept {
    PhysicsScene* scene = HasWorld() ? GetWorld().GetPhysicsScene() : nullptr;
    if (scene == nullptr) {
        return;
    }

    for (usize body = 0; body < bodies_.Size(); ++body) {
        if (bodies_[body].IsNull()) {
            continue;
        }

        auto read = scene->ReadKinematics(bodies_[body]);
        if (!read) {
            Log::Warning(
                LogSkeletalPhysicsBulk,
                "Skeletal mesh component #{Slot} could not read ragdoll body {Body} to move "
                "it ({Error})",
                Handle().slot, body, read.Error());
            continue;
        }

        // 곱은 단위 quaternion끼리라 반올림만큼만 길이가 다르다. 장면에 넣기 전에 정규화한다.
        const Quatd product = left * read.Value().rotation * right;
        auto rotation = product.TryNormalize();
        if (!rotation) {
            Log::Warning(LogSkeletalPhysicsBulk,
                         "Skeletal mesh component #{Slot} left ragdoll body {Body} in place: its "
                         "new rotation is not finite",
                         Handle().slot, body);
            continue;
        }

        const Transform target(rotation.Value(), read.Value().location + deltaLocation,
                               bodyScales_[body]);
        scene->SetBodyTransform(bodies_[body], target, TeleportMode::TeleportPhysics);
    }

    // UE SyncComponentToRBPhysics: 컴포넌트를 루트 body로 옮긴다(시뮬레이션 중이고 깨어 있을 때).
    SyncComponentToRootBody();
}

void SkeletalMeshComponent::SetAllPhysicsPosition(const Vec3d& location) noexcept {
    if (!location.IsFinite()) {
        Log::Warning(LogSkeletalPhysicsBulk,
                     "Skeletal mesh component #{Slot} ignored a non-finite ragdoll position",
                     Handle().slot);
        return;
    }

    BodyKinematics root;
    if (!ReadRootBodyPose(root)) {
        return;
    }

    MoveAllBodies(location - root.location, Quatd::Identity(), Quatd::Identity());
}

void SkeletalMeshComponent::SetAllPhysicsRotation(const Quatd& rotation) noexcept {
    auto normalized = rotation.TryNormalize();
    if (!normalized) {
        Log::Warning(LogSkeletalPhysicsBulk,
                     "Skeletal mesh component #{Slot} ignored an invalid ragdoll rotation "
                     "(non-finite or zero quaternion)",
                     Handle().slot);
        return;
    }

    BodyKinematics root;
    if (!ReadRootBodyPose(root)) {
        return;
    }

    // UE: DeltaQuat = RootRotation.Inverse() × NewRot, 다른 body는 Rotation × DeltaQuat이다.
    MoveAllBodies(Vec3d::Zero(), Quatd::Identity(), root.rotation.Conjugate() * normalized.Value());
}

void SkeletalMeshComponent::ApplyDeltaToAllPhysicsTransforms(const Vec3d& deltaLocation,
                                                             const Quatd& deltaRotation) noexcept {
    auto normalized = deltaRotation.TryNormalize();
    if (!deltaLocation.IsFinite() || !normalized) {
        Log::Warning(LogSkeletalPhysicsBulk,
                     "Skeletal mesh component #{Slot} ignored an invalid ragdoll transform delta "
                     "(non-finite value or zero quaternion)",
                     Handle().slot);
        return;
    }

    BodyKinematics root;
    if (!ReadRootBodyPose(root)) {
        return;
    }

    MoveAllBodies(deltaLocation, normalized.Value(), Quatd::Identity());
}

void SkeletalMeshComponent::SetAllMassScale(float scale) noexcept {
    if (!math::IsFinite(scale)) {
        WarnInvalidBodyValue("massScale");
        return;
    }

    PhysicsScene* scene = HasWorld() ? GetWorld().GetPhysicsScene() : nullptr;
    if (scene == nullptr) {
        return;
    }

    // UE: 유효한 body(장면 body가 있음)만 바꾼다.
    for (usize body = 0; body < bodies_.Size(); ++body) {
        if (bodies_[body].IsNull()) {
            continue;
        }

        BodySettings& settings = bodyInstanceSettings_[body];
        settings.massScale = scale;
        scene->UpdateBodySettings(bodies_[body], settings, BodySettingsChange::Mass);
    }
}

void SkeletalMeshComponent::SetAllUseCCD(bool useCcd) noexcept {
    PhysicsScene* scene = HasWorld() ? GetWorld().GetPhysicsScene() : nullptr;
    if (scene == nullptr) {
        return;
    }

    for (usize body = 0; body < bodies_.Size(); ++body) {
        BodySettings& settings = bodyInstanceSettings_[body];
        if (bodies_[body].IsNull() || settings.continuousCollision == useCcd) {
            continue;
        }

        settings.continuousCollision = useCcd;
        scene->UpdateBodySettings(bodies_[body], settings, BodySettingsChange::ContinuousCollision);
    }
}

void SkeletalMeshComponent::SetEnableBodyGravity(bool enable, Name bone) noexcept {
    if (const int32 body = BodyInstanceIndex(bone); body != NoPhysicsBody) {
        SetBodyGravityValue(static_cast<usize>(body), enable);
    }
}

bool SkeletalMeshComponent::IsBodyGravityEnabled(Name bone) const noexcept {
    const int32 body = BodyInstanceIndex(bone);
    return body != NoPhysicsBody && bodyInstanceSettings_[static_cast<usize>(body)].enableGravity;
}

void SkeletalMeshComponent::SetEnableGravityOnAllBodiesBelow(bool enable, Name bone,
                                                             bool includeSelf) noexcept {
    (void)ForEachBodyBelow(bone, includeSelf, false, [&](int32 body, PhysicsBodyHandle) noexcept {
        if (static_cast<usize>(body) < bodyInstanceSettings_.Size()) {
            SetBodyGravityValue(static_cast<usize>(body), enable);
        }
    });
}

void SkeletalMeshComponent::SetNotifyRigidBodyCollision(bool notify) noexcept {
    // UE: body마다 값을 바꾸고 컴포넌트 값은 그대로 둔다.
    for (usize body = 0; body < bodyInstanceSettings_.Size(); ++body) {
        SetBodyNotifyValue(body, notify);
    }
}

void SkeletalMeshComponent::SetBodyNotifyRigidBodyCollision(bool notify, Name bone) noexcept {
    if (const int32 body = BodyInstanceIndex(bone); body != NoPhysicsBody) {
        SetBodyNotifyValue(static_cast<usize>(body), notify);
    }
}

void SkeletalMeshComponent::SetNotifyRigidBodyCollisionBelow(bool notify, Name bone,
                                                             bool includeSelf) noexcept {
    (void)ForEachBodyBelow(bone, includeSelf, false, [&](int32 body, PhysicsBodyHandle) noexcept {
        if (static_cast<usize>(body) < bodyInstanceSettings_.Size()) {
            SetBodyNotifyValue(static_cast<usize>(body), notify);
        }
    });
}

void SkeletalMeshComponent::SetAllBodiesNotifyRigidBodyCollision(bool notify) noexcept {
    // UE: 컴포넌트 BodyInstance 값을 먼저 바꾸고(자식 body 필터가 읽는다) body마다 바꾼다.
    SetNotifyRigidBodyCollisionValue(notify);
    for (usize body = 0; body < bodyInstanceSettings_.Size(); ++body) {
        SetBodyNotifyValue(body, notify);
    }
}

} // namespace rocks

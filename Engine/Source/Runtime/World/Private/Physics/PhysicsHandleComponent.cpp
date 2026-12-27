#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <World/Component.generated.h>
#include <World/ComponentValueChecks.h>
#include <Collision/ConstraintDrives.h>
#include <Collision/ConstraintLimits.h>
#include <World/Physics/ConstraintState.h>
#include <World/Physics/PhysicsConstraintDesc.h>
#include <World/Physics/PhysicsHandleComponent.generated.h>
#include <World/Physics/PhysicsHandleComponent.h>
#include <World/Physics/PhysicsScene.h>
#include <World/Physics/TeleportMode.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <World/World.h>
#include <World/WorldLog.h>

// 물리 handle 컴포넌트다(Docs/Design/EngineRuntime 36.10절 — UE PhysicsHandleComponent.cpp).
namespace rocks {

namespace {

// UE FTransform::Blend(TransformVectorized.h): 위치는 선형, 회전은 FQuat::FastLerp(최단 쪽 부호
// 맞춤 선형 보간) 뒤 정규화다.
Transform BlendTransform(const Transform& from, const Transform& to, double alpha) noexcept {
    const Quatd& a = from.rotation;
    const double sign = Dot(a, to.rotation) < 0.0 ? -1.0 : 1.0;
    const Quatd b(to.rotation.x * sign, to.rotation.y * sign, to.rotation.z * sign,
                  to.rotation.w * sign);
    const Quatd blended(a.x + (b.x - a.x) * alpha, a.y + (b.y - a.y) * alpha,
                        a.z + (b.z - a.z) * alpha, a.w + (b.w - a.w) * alpha);
    auto rotation = blended.TryNormalize();
    return Transform(rotation ? rotation.Value() : to.rotation,
                     from.translation + (to.translation - from.translation) * alpha, Vec3d::One());
}

// UE FTransform::Equals: 성분 허용 오차, 회전은 q와 −q를 같게 본다(FQuat::Equals).
bool SameTransform(const Transform& a, const Transform& b, double tolerance) noexcept {
    const Quatd negated(-b.rotation.x, -b.rotation.y, -b.rotation.z, -b.rotation.w);
    return a.translation.Equals(b.translation, tolerance) &&
           (a.rotation.Equals(b.rotation, tolerance) || a.rotation.Equals(negated, tolerance));
}

bool FiniteRotator(const Rotator<double>& rotation) noexcept {
    return math::IsFinite(rotation.pitch) && math::IsFinite(rotation.yaw) &&
           math::IsFinite(rotation.roll);
}

} // namespace

PhysicsHandleComponent::PhysicsHandleComponent(Allocator& allocator) noexcept
    : Component(allocator) {
    // UE TG_PrePhysics·bCanEverTick(PhysicsHandleComponent.cpp:22–23).
    TickSettings& tick = PrimaryTick();
    tick.tick = true;
    tick.phase = TickPhase::PrePhysics;
}

// --- 잡기·놓기 ---

bool PhysicsHandleComponent::GrabComponentAtLocation(ObjectHandle component, rocks::Name bone,
                                                     const Vec3d& location) noexcept {
    return Grab(component, bone, location, Rotator<double>(), false);
}

bool PhysicsHandleComponent::GrabComponentAtLocationWithRotation(
    ObjectHandle component, rocks::Name bone, const Vec3d& location,
    const Rotator<double>& rotation) noexcept {
    return Grab(component, bone, location, rotation, true);
}

bool PhysicsHandleComponent::Grab(ObjectHandle component, rocks::Name bone, const Vec3d& location,
                                  const Rotator<double>& rotation,
                                  bool constrainRotation) noexcept {
    // UE GrabComponentImp(PhysicsHandleComponent.cpp:85–147).
    ReleaseComponent();
    if (!IsRegistered() || !component_checks::FiniteVector(location) || !FiniteRotator(rotation)) {
        return false;
    }

    World& world = GetWorld();
    PhysicsScene* scene = world.GetPhysicsScene();
    if (scene == nullptr) {
        return false;
    }

    // UE GetBodyInstance(InBoneName): skeletal은 그 뼈 body, 다른 Primitive는 자기 body(weld면
    // weld body — 루트 body나 뼈 body, UE WeldParent)다. body가 없으면 잡지 않는다(UE와 같다).
    auto body =
        world.With<PrimitiveComponent>(component, [bone](PrimitiveComponent& value) noexcept {
            return value.GetBodyHandle(bone);
        });
    if (!body || body.Value().IsNull()) {
        return false;
    }

    auto pose = scene->ReadKinematics(body.Value());
    if (!pose) {
        Log::Warning(LogWorld,
                     "Physics handle #{Slot} could not read the grabbed body pose: {Error}",
                     Handle().slot, ErrorCodeName(pose.Error()));
        return false;
    }

    const Transform grab(rotation.ToQuaternion(), location, Vec3d::One());
    auto anchor = scene->CreateAnchorBody(grab);
    if (!anchor) {
        Log::Warning(LogWorld, "Physics handle #{Slot} could not create its anchor body: {Error}",
                     Handle().slot, ErrorCodeName(anchor.Error()));
        return false;
    }

    const Quatd inverse = pose.Value().rotation.Conjugate();
    const Transform local(inverse * grab.rotation,
                          inverse.RotateVector(location - pose.Value().location), Vec3d::One());

    // UE는 다음 Tick에 만든다(36.10 차이 1항). child = anchor(UE body 1), parent = 잡은 body.
    // 상태는 constraint가 생긴 뒤에 둔다 — 실패하면 anchor만 지우고 아무것도 남기지 않는다.
    rotationConstrained_ = constrainRotation;
    PhysicsConstraintDesc desc;
    desc.child = anchor.Value();
    desc.parent = body.Value();
    desc.childFrame = Transform();
    desc.parentFrame = local;
    desc.disableCollision = true;
    BuildSettings(desc.limits, desc.drives);
    auto created = scene->CreateConstraint(desc);
    if (!created) {
        Log::Warning(LogWorld, "Physics handle #{Slot} could not create its constraint: {Error}",
                     Handle().slot, ErrorCodeName(created.Error()));
        scene->DestroyBody(anchor.Value());
        rotationConstrained_ = false;
        return false;
    }

    // 목표·현재를 같이 두어 다음 Tick 없이도 맞다(UE).
    targetTransform_ = currentTransform_ = previousTransform_ = grab;
    constraintLocal_ = local;
    grabbedComponent_ = WeakObjectRef<PrimitiveComponent>(component);
    grabbedBone_ = bone;
    grabbedBody_ = body.Value();
    anchorBody_ = anchor.Value();
    constraint_ = created.Value();
    return true;
}

void PhysicsHandleComponent::BuildSettings(ConstraintLimits& limits,
                                           ConstraintDrives& drives) const noexcept {
    // UE UpdateDriveSettings(PhysicsHandleComponent.cpp:149–190).
    const ConstraintMotion linear =
        softLinearConstraint_ ? ConstraintMotion::Free : ConstraintMotion::Locked;
    const ConstraintMotion angular = (softAngularConstraint_ || !rotationConstrained_)
                                         ? ConstraintMotion::Free
                                         : ConstraintMotion::Locked;
    limits = ConstraintLimits();
    limits.linearX = limits.linearY = limits.linearZ = linear;
    limits.swing1 = limits.swing2 = limits.twist = angular;

    drives = ConstraintDrives();
    // Chaos solver 값 그대로다(물리 8.1절 — UE handle은 FJointConstraint에 바로 넣는다).
    drives.solverValues = true;
    drives.angularMode = AngularDriveMode::Slerp;
    if (linear != ConstraintMotion::Locked) {
        for (ConstraintDrive* drive : {&drives.linearX, &drives.linearY, &drives.linearZ}) {
            drive->positionDrive = true;
            drive->velocityDrive = true;
            drive->stiffness = linearStiffness_;
            drive->damping = linearDamping_;
        }
    }

    if (rotationConstrained_ && angular != ConstraintMotion::Locked) {
        drives.slerp.positionDrive = true;
        drives.slerp.velocityDrive = true;
        drives.slerp.stiffness = angularStiffness_;
        drives.slerp.damping = angularDamping_;
    }
}

Result<void> PhysicsHandleComponent::UpdateDriveSettings() noexcept {
    if (constraint_.IsNull() || !HasWorld()) {
        return Result<void>::Success();
    }

    PhysicsScene* scene = GetWorld().GetPhysicsScene();
    if (scene == nullptr) {
        return Result<void>::Success();
    }

    ConstraintLimits limits;
    ConstraintDrives drives;
    BuildSettings(limits, drives);
    if (auto applied = scene->SetConstraintLimits(constraint_, limits); !applied) {
        return applied;
    }

    return scene->SetConstraintDrives(constraint_, drives);
}

void PhysicsHandleComponent::ReleaseComponent() noexcept {
    // UE ReleaseComponent(PhysicsHandleComponent.cpp:192–215).
    PhysicsScene* scene = HasWorld() ? GetWorld().GetPhysicsScene() : nullptr;
    if (scene != nullptr && !constraint_.IsNull()) {
        scene->DestroyConstraint(constraint_);
    }

    // 뼈를 잡았으면 잡은 그 body를 깨운다(UE는 루트 body만 — 36.10절 차이 4항). 다시 만들어진
    // body의 옛 handle은 장면이 무시한다.
    if (HasWorld() && !grabbedComponent_.Handle().IsNull()) {
        if (grabbedBone_.IsNone()) {
            (void)GetWorld().With<PrimitiveComponent>(
                grabbedComponent_.Handle(),
                [](PrimitiveComponent& value) noexcept { value.WakeRigidBody(); });
        } else if (scene != nullptr) {
            scene->SetBodyAwake(grabbedBody_, true);
        }
    }

    if (scene != nullptr && !anchorBody_.IsNull()) {
        scene->DestroyBody(anchorBody_);
    }

    constraint_ = {};
    anchorBody_ = {};
    grabbedBody_ = {};
    grabbedComponent_ = {};
    grabbedBone_ = {};
    rotationConstrained_ = false;
}

ObjectHandle PhysicsHandleComponent::GetGrabbedComponent() const noexcept {
    return grabbedComponent_.Handle();
}

// --- 목표 ---

Result<void> PhysicsHandleComponent::SetTargetLocation(const Vec3d& location) noexcept {
    if (!component_checks::FiniteVector(location)) {
        return component_checks::Invalid();
    }

    targetTransform_.translation = location;
    return Result<void>::Success();
}

Result<void> PhysicsHandleComponent::SetTargetRotation(const Rotator<double>& rotation) noexcept {
    if (!FiniteRotator(rotation)) {
        return component_checks::Invalid();
    }

    targetTransform_.rotation = rotation.ToQuaternion();
    return Result<void>::Success();
}

Result<void>
PhysicsHandleComponent::SetTargetLocationAndRotation(const Vec3d& location,
                                                     const Rotator<double>& rotation) noexcept {
    if (!component_checks::FiniteVector(location) || !FiniteRotator(rotation)) {
        return component_checks::Invalid();
    }

    targetTransform_ = Transform(rotation.ToQuaternion(), location, Vec3d::One());
    return Result<void>::Success();
}

void PhysicsHandleComponent::GetTargetLocationAndRotation(
    Vec3d& location, Rotator<double>& rotation) const noexcept {
    location = targetTransform_.translation;
    auto converted = Rotator<double>::TryFromQuaternion(targetTransform_.rotation);
    rotation = converted ? converted.Value() : Rotator<double>();
}

// --- 설정 ---

void PhysicsHandleComponent::OnDriveFieldAssigned() noexcept {
    // 실행 중 setter는 장면에 먼저 넘기고 효과를 쥔 채 쓴다.
    if (ConsumeEditEffectHold(EditEffect::Rebuild)) {
        return;
    }

    if (auto applied = UpdateDriveSettings(); !applied) {
        Log::Warning(LogWorld, "Physics handle #{Slot} could not apply its edited drive ({Error})",
                     Handle().slot, ErrorCodeName(applied.Error()));
    }
}

Result<void> PhysicsHandleComponent::SetLinearStiffness(double stiffness) noexcept {
    if (!component_checks::NonNegative(stiffness)) {
        return component_checks::Invalid();
    }

    return ApplyDriveField(linearStiffness_, &PhysicsHandleComponent::AssignLinearStiffness,
                           stiffness);
}

Result<void> PhysicsHandleComponent::SetLinearDamping(double damping) noexcept {
    if (!component_checks::NonNegative(damping)) {
        return component_checks::Invalid();
    }

    return ApplyDriveField(linearDamping_, &PhysicsHandleComponent::AssignLinearDamping, damping);
}

Result<void> PhysicsHandleComponent::SetAngularStiffness(double stiffness) noexcept {
    if (!component_checks::NonNegative(stiffness)) {
        return component_checks::Invalid();
    }

    return ApplyDriveField(angularStiffness_, &PhysicsHandleComponent::AssignAngularStiffness,
                           stiffness);
}

Result<void> PhysicsHandleComponent::SetAngularDamping(double damping) noexcept {
    if (!component_checks::NonNegative(damping)) {
        return component_checks::Invalid();
    }

    return ApplyDriveField(angularDamping_, &PhysicsHandleComponent::AssignAngularDamping, damping);
}

Result<void> PhysicsHandleComponent::SetInterpolationSpeed(double speed) noexcept {
    if (!component_checks::NonNegative(speed)) {
        return component_checks::Invalid();
    }

    return AssignInterpolationSpeed(speed);
}

Result<void> PhysicsHandleComponent::SetSoftLinearConstraint(bool soft) noexcept {
    return ApplyDriveField(softLinearConstraint_,
                           &PhysicsHandleComponent::AssignSoftLinearConstraint, soft);
}

Result<void> PhysicsHandleComponent::SetSoftAngularConstraint(bool soft) noexcept {
    return ApplyDriveField(softAngularConstraint_,
                           &PhysicsHandleComponent::AssignSoftAngularConstraint, soft);
}

// --- Tick ---

bool PhysicsHandleComponent::IsConstraintAttached() const noexcept {
    const PhysicsScene* scene = GetWorld().GetPhysicsScene();
    if (scene == nullptr) {
        return false;
    }

    auto state = scene->ReadConstraint(constraint_);
    return state && state.Value().attached;
}

void PhysicsHandleComponent::UpdateHandleTransform() noexcept {
    // UE UpdateHandleTransform(PhysicsHandleComponent.cpp:237–248).
    if (SameTransform(currentTransform_, previousTransform_, TransformChangeTolerance)) {
        return;
    }

    if (PhysicsScene* scene = GetWorld().GetPhysicsScene(); scene != nullptr) {
        scene->SetBodyTransform(
            anchorBody_,
            Transform(currentTransform_.rotation, currentTransform_.translation, Vec3d::One()),
            TeleportMode::None);
    }

    previousTransform_ = currentTransform_;
}

void PhysicsHandleComponent::OnTick(const TickContext& context) noexcept {
    // UE TickComponent(PhysicsHandleComponent.cpp:250–305).
    if (constraint_.IsNull()) {
        return;
    }

    // 잡은 body가 지워졌으면(물리 8.3절 — 떨어진 constraint) 놓는다(36.10 차이 2항).
    if (!IsConstraintAttached()) {
        ReleaseComponent();
        return;
    }

    if (interpolateTarget_) {
        const double alpha = math::Clamp(context.deltaSeconds * interpolationSpeed_, 0.0, 1.0);
        currentTransform_ = BlendTransform(currentTransform_, targetTransform_, alpha);
    } else {
        currentTransform_ = targetTransform_;
    }

    UpdateHandleTransform();
}

void PhysicsHandleComponent::OnUnregister() noexcept {
    // UE OnUnregister.
    ReleaseComponent();
}

uint32 PhysicsHandleComponent::RemapRegenerationHandles(ActorRegenerationRemap remap,
                                                        void* user) noexcept {
    // 잡은 대상이 재생성되면 놓는다 — joint는 옛 body에 걸려 있어 새 객체로 옮길 수 없다.
    uint32 changed = Component::RemapRegenerationHandles(remap, user);
    const ObjectHandle grabbed = grabbedComponent_.Handle();
    if (grabbed.IsNull() || remap(user, grabbed) == grabbed) {
        return changed;
    }

    Log::Warning(LogWorld,
                 "Physics handle #{Handle} released component #{Grabbed} because it was "
                 "regenerated by a script reload",
                 Handle().slot, grabbed.slot);
    ReleaseComponent();
    return changed + 1;
}

#if ROCKS_WITH_EDITOR_DATA
Result<void> PhysicsHandleComponent::SettleEditedField(Guid field) noexcept {
    using Type = GeneratedType<PhysicsHandleComponent>;
    if (field == Type::NotifyId<&PhysicsHandleComponent::linearDamping_>()) {
        return AssignLinearDamping(math::Max(linearDamping_, 0.0));
    }

    if (field == Type::NotifyId<&PhysicsHandleComponent::linearStiffness_>()) {
        return AssignLinearStiffness(math::Max(linearStiffness_, 0.0));
    }

    if (field == Type::NotifyId<&PhysicsHandleComponent::angularDamping_>()) {
        return AssignAngularDamping(math::Max(angularDamping_, 0.0));
    }

    if (field == Type::NotifyId<&PhysicsHandleComponent::angularStiffness_>()) {
        return AssignAngularStiffness(math::Max(angularStiffness_, 0.0));
    }

    if (field == Type::NotifyId<&PhysicsHandleComponent::interpolationSpeed_>()) {
        return AssignInterpolationSpeed(math::Max(interpolationSpeed_, 0.0));
    }

    return Component::SettleEditedField(field);
}
#endif

} // namespace rocks

#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector4.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Component.generated.h>
#include <World/ComponentValueChecks.h>
#include <Collision/ConstraintBreakSettings.generated.h>
#include <Collision/ConstraintDrive.generated.h>
#include <Collision/ConstraintDrives.generated.h>
#include <Collision/ConstraintLimits.generated.h>
#include <World/Physics/PhysicsConstraintComponent.generated.h>
#include <World/Physics/PhysicsConstraintComponent.h>
#include <World/Physics/PhysicsScene.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <World/WorldLog.h>

// constraint 컴포넌트다(Docs/Design/EngineRuntime 36.7절 — UE PhysicsConstraintComponent.cpp,
// 물리 장면 API는 PhysicsModule 8장).
namespace rocks {

namespace {

// UE 각 한계 상한(도 — FConeConstraint·FTwistConstraint ClampMax)이다.
constexpr double MaxLimitDegrees = 180.0;
constexpr uint32 ChildSlot = 0;
constexpr uint32 ParentSlot = 1;

uint32 SlotOf(ConstraintFrame frame) noexcept {
    return frame == ConstraintFrame::Child ? ChildSlot : ParentSlot;
}

bool ValidSoft(const ConstraintSoftLimit& soft) noexcept {
    return component_checks::NonNegative(soft.stiffness) &&
           component_checks::NonNegative(soft.damping) && math::IsFinite(soft.restitution) &&
           soft.restitution >= 0.0 && soft.restitution <= 1.0;
}

bool ValidAngle(double degrees) noexcept {
    return math::IsFinite(degrees) && degrees >= 0.0 && degrees <= MaxLimitDegrees;
}

bool ValidLimits(const ConstraintLimits& limits) noexcept {
    return component_checks::NonNegative(limits.linearLimit) && ValidSoft(limits.linearSoft) &&
           ValidAngle(limits.swing1LimitDegrees) && ValidAngle(limits.swing2LimitDegrees) &&
           ValidAngle(limits.twistLimitDegrees) && ValidSoft(limits.swingSoft) &&
           ValidSoft(limits.twistSoft);
}

bool ValidBreak(const ConstraintBreakSettings& breaking) noexcept {
    return component_checks::NonNegative(breaking.linearThreshold) &&
           component_checks::NonNegative(breaking.angularThreshold);
}

bool ValidDrive(const ConstraintDrive& drive) noexcept {
    return component_checks::NonNegative(drive.stiffness) &&
           component_checks::NonNegative(drive.damping) &&
           component_checks::NonNegative(drive.maxForce);
}

bool ValidDrives(const ConstraintDrives& drives) noexcept {
    return ValidDrive(drives.linearX) && ValidDrive(drives.linearY) && ValidDrive(drives.linearZ) &&
           ValidDrive(drives.twist) && ValidDrive(drives.swing) && ValidDrive(drives.slerp) &&
           component_checks::FiniteVector(drives.positionTarget) &&
           component_checks::FiniteVector(drives.velocityTarget) &&
           component_checks::FiniteVector(drives.angularVelocityTarget) &&
           math::IsFinite(drives.orientationTarget.pitch) &&
           math::IsFinite(drives.orientationTarget.yaw) &&
           math::IsFinite(drives.orientationTarget.roll);
}

#if ROCKS_WITH_EDITOR_DATA
// 유한하지만 위 검사가 거부하는 값을 가까운 끝으로 옮긴다.
void ClampSoft(ConstraintSoftLimit& soft) noexcept {
    soft.stiffness = math::Max(soft.stiffness, 0.0);
    soft.damping = math::Max(soft.damping, 0.0);
    soft.restitution = math::Clamp(soft.restitution, 0.0, 1.0);
}

void ClampLimits(ConstraintLimits& limits) noexcept {
    limits.linearLimit = math::Max(limits.linearLimit, 0.0);
    limits.swing1LimitDegrees = math::Clamp(limits.swing1LimitDegrees, 0.0, MaxLimitDegrees);
    limits.swing2LimitDegrees = math::Clamp(limits.swing2LimitDegrees, 0.0, MaxLimitDegrees);
    limits.twistLimitDegrees = math::Clamp(limits.twistLimitDegrees, 0.0, MaxLimitDegrees);
    ClampSoft(limits.linearSoft);
    ClampSoft(limits.swingSoft);
    ClampSoft(limits.twistSoft);
}

void ClampDrive(ConstraintDrive& drive) noexcept {
    drive.stiffness = math::Max(drive.stiffness, 0.0);
    drive.damping = math::Max(drive.damping, 0.0);
    drive.maxForce = math::Max(drive.maxForce, 0.0);
}

void ClampDrives(ConstraintDrives& drives) noexcept {
    ClampDrive(drives.linearX);
    ClampDrive(drives.linearY);
    ClampDrive(drives.linearZ);
    ClampDrive(drives.twist);
    ClampDrive(drives.swing);
    ClampDrive(drives.slerp);
}
#endif

// body 원점 자세(scale 없음)의 역으로 월드 자세를 옮긴다.
Transform ToBodySpace(const BodyKinematics& body, const Quatd& rotation,
                      const Vec3d& location) noexcept {
    const Quatd inverse = body.rotation.Conjugate();
    return Transform(inverse * rotation, inverse.RotateVector(location - body.location),
                     Vec3d::One());
}

} // namespace

// --- 대상 ---

ObjectHandle PhysicsConstraintComponent::ResolveTarget(ConstraintFrame frame) noexcept {
    // UE GetComponentInternal(PhysicsConstraintComponent.cpp:50–150).
    World& world = GetWorld();
    const uint32 slot = SlotOf(frame);
    const auto isPrimitive = [&](ObjectHandle handle) noexcept {
        return !handle.IsNull() &&
               world.With<PrimitiveComponent>(handle, [](PrimitiveComponent&) noexcept {}).IsOk();
    };
    if (isPrimitive(overrideComponents_[slot])) {
        return overrideComponents_[slot];
    }

    const WeakObjectRef<Actor>& actorRef =
        slot == ChildSlot ? constraintActor1_ : constraintActor2_;
    const rocks::Name name = slot == ChildSlot ? componentName1_ : componentName2_;
    ObjectHandle actor = actorRef.Handle();
    if (actor.IsNull() && name.IsNone()) {
        return {};
    }

    if (actor.IsNull()) {
        actor = GetOwner();
    }

    const auto primitiveRoot = [&](ObjectHandle owner) noexcept {
        auto root =
            world.With<Actor>(owner, [](Actor& value) noexcept { return value.RootComponent(); });
        return root && isPrimitive(root.Value()) ? root.Value() : ObjectHandle{};
    };
    if (name.IsNone()) {
        return primitiveRoot(actor);
    }

    ObjectHandle found;

    // 이름 원문은 이 Registry의 이름 pool에서 읽는다(Name은 pool 토큰이다).
    NamePool* pool = world.Objects().Names();
    auto lease =
        pool != nullptr ? pool->Acquire(name) : Result<NameLease>::Failure(ErrorCode::Unsupported);
    if (!lease) {
        Log::Warning(LogWorld,
                     "Constraint component #{Slot} could not read its target component name: "
                     "{Error}",
                     Handle().slot, ErrorCodeName(lease.Error()));
        return found;
    }

    const StringView wanted = lease.Value().View();
    String componentName(*allocator_);
    (void)world.With<Actor>(actor, [&](Actor& value) noexcept {
        for (const ObjectHandle component : value.Components()) {
            // UE FName 비교(대소문자 무시·번호 접미사)와 같은 규칙이다.
            if (!world.Objects().GetName(world.Access(), component, componentName) ||
                !NameTextEquals(componentName.View(), wanted)) {
                continue;
            }

            // UE: 이름이 같은 첫 컴포넌트가 자식 Actor를 두면 그 루트다. Primitive가 아니면 대상이
            // 없다.
            const ObjectHandle child = world.ChildActorOf(component);
            if (!child.IsNull()) {
                found = primitiveRoot(child);
            } else if (isPrimitive(component)) {
                found = component;
            }

            break;
        }
    });
    return found;
}

void PhysicsConstraintComponent::SetConstrainedComponents(ObjectHandle component1,
                                                          rocks::Name bone1,
                                                          ObjectHandle component2,
                                                          rocks::Name bone2) noexcept {
    // UE SetConstrainedComponents: null이 아닌 쪽만 덮어쓴다(컴포넌트 이름은 그대로 — 36.8절
    // 12항, 뼈 이름은 UE처럼 바꾼다).
    const ObjectHandle components[TargetCount] = {component1, component2};
    Result<void> (PhysicsConstraintComponent::* const bones[TargetCount])(
        const rocks::Name&) noexcept = {&PhysicsConstraintComponent::AssignConstraintBone1,
                                        &PhysicsConstraintComponent::AssignConstraintBone2};
    const rocks::Name names[TargetCount] = {bone1, bone2};
    for (uint32 slot = 0; slot < TargetCount; ++slot) {
        if (components[slot].IsNull()) {
            continue;
        }

        overrideComponents_[slot] = components[slot];
        ChangeFieldNow(EditEffect::Rebuild, bones[slot], names[slot]);
    }

    InitComponentConstraint();
}

void PhysicsConstraintComponent::GetConstrainedComponents(ObjectHandle& component1,
                                                          rocks::Name& bone1,
                                                          ObjectHandle& component2,
                                                          rocks::Name& bone2) noexcept {
    component1 = HasWorld() ? ResolveTarget(ConstraintFrame::Child) : ObjectHandle{};
    component2 = HasWorld() ? ResolveTarget(ConstraintFrame::Parent) : ObjectHandle{};
    bone1 = constraintBone1_;
    bone2 = constraintBone2_;
}

PhysicsBodyHandle PhysicsConstraintComponent::TargetBody(ObjectHandle target,
                                                         uint32 slot) noexcept {
    // UE GetBodyInstance(ConstraintBone): skeletal은 그 뼈 body(None이면 루트 body), 다른
    // Primitive는 이름과 상관없이 자기 body(weld면 weld body — 루트 body나 뼈 body, UE
    // GetBodyInstance(bGetWelded)의 WeldParent)다.
    World& world = GetWorld();
    const rocks::Name bone = slot == ChildSlot ? constraintBone1_ : constraintBone2_;
    PhysicsBodyHandle root;
    auto body = world.With<PrimitiveComponent>(target, [&](PrimitiveComponent& value) noexcept {
        root = value.GetBodyHandle(rocks::Name());
        return value.GetBodyHandle(bone);
    });
    if (!body) {
        return {};
    }

    // 루트 body는 있는데 뼈 body가 없으면 이름이 틀렸거나 그 뼈에 body가 없다(36.8절 11항).
    if (body.Value().IsNull() && !root.IsNull() && !bone.IsNone() && !boneWarned_[slot]) {
        boneWarned_[slot] = true;
        NamePool* pool = world.Objects().Names();
        auto lease = pool != nullptr ? pool->Acquire(bone)
                                     : Result<NameLease>::Failure(ErrorCode::Unsupported);
        Log::Warning(LogWorld,
                     "Constraint component #{Slot} waits for a body of bone '{Bone}' on its "
                     "target: the bone has no body",
                     Handle().slot, lease ? lease.Value().View() : StringView("?"));
    }

    return body.Value();
}

// --- 수명 ---

void PhysicsConstraintComponent::InitComponentConstraint() noexcept {
    // UE InitComponentConstraint(PhysicsConstraintComponent.cpp:330–352).
    TermComponentConstraint();
    brokenLocal_ = false;
    physicsBroken_ = false;
    framesValid_ = false;
    initialized_ = true;
    boneWarned_[ChildSlot] = boneWarned_[ParentSlot] = false;
    if (!IsRegistered() || GetWorld().GetPhysicsScene() == nullptr) {
        return;
    }

    targets_[ChildSlot] = ResolveTarget(ConstraintFrame::Child);
    targets_[ParentSlot] = ResolveTarget(ConstraintFrame::Parent);
    Subscribe(targets_[ChildSlot], ChildSlot);
    // 두 칸이 같은 대상이면 한 번만 듣는다(장면은 같은 body 둘을 거부한다).
    if (!(targets_[ParentSlot] == targets_[ChildSlot])) {
        Subscribe(targets_[ParentSlot], ParentSlot);
    }

    TryCreate();
}

void PhysicsConstraintComponent::TermComponentConstraint() noexcept {
    initialized_ = false;
    DestroyConstraint();
    Unsubscribe();
    targets_[ChildSlot] = {};
    targets_[ParentSlot] = {};
}

void PhysicsConstraintComponent::BreakConstraint() noexcept {
    DestroyConstraint();
    brokenLocal_ = true;
}

void PhysicsConstraintComponent::DestroyConstraint() noexcept {
    if (constraint_.IsNull()) {
        return;
    }

    if (HasWorld()) {
        if (PhysicsScene* scene = GetWorld().GetPhysicsScene(); scene != nullptr) {
            scene->DestroyConstraint(constraint_);
        }
    }

    constraint_ = {};
}

bool PhysicsConstraintComponent::UpdateConstraintFrames(ObjectHandle child,
                                                        ObjectHandle parent) noexcept {
    // UE UpdateConstraintFrames(PhysicsConstraintComponent.cpp:605–646): 자기 월드 위치·축을 각
    // body 원점 공간으로 옮긴다. 부모 축은 angularRotationOffset만큼 더 돈다. scale은 frame에
    // 넣지 않고 linearLimit에 곱한다(36.7절).
    World& world = GetWorld();
    PhysicsScene* scene = world.GetPhysicsScene();
    const Vec3d location = WorldLocation();
    const Quatd rotations[TargetCount] = {
        WorldQuaternion(), WorldQuaternion() * angularRotationOffset_.ToQuaternion()};
    const ObjectHandle bodies[TargetCount] = {child, parent};
    for (uint32 slot = 0; slot < TargetCount; ++slot) {
        if (bodies[slot].IsNull()) {
            frames_[slot] = Transform(rotations[slot], location, Vec3d::One());
            continue;
        }

        // weld된 대상은 weld 루트 body, 뼈 대상은 그 뼈 body 공간이다(36.8절 11항).
        const PhysicsBodyHandle body = TargetBody(bodies[slot], slot);
        if (body.IsNull()) {
            return false;
        }

        auto pose = scene->ReadKinematics(body);
        if (!pose) {
            Log::Warning(LogWorld,
                         "Constraint component #{Slot} could not read its target body pose: "
                         "{Error}",
                         Handle().slot, ErrorCodeName(pose.Error()));
            return false;
        }

        frames_[slot] = ToBodySpace(pose.Value(), rotations[slot], location);
    }

    // UE GetConstraintScale(LastKnownScale): 하한 없는 가장 작은 축 scale이다(36.8절 14항).
    const Vec3d scale = WorldScale3D();
    constraintScale_ =
        math::Min(math::Abs(scale.x), math::Min(math::Abs(scale.y), math::Abs(scale.z)));
    framesValid_ = true;
    return true;
}

void PhysicsConstraintComponent::TryCreate() noexcept {
    if (!constraint_.IsNull() || IsBroken() || !IsRegistered()) {
        return;
    }

    World& world = GetWorld();
    PhysicsScene* scene = world.GetPhysicsScene();
    const ObjectHandle child = targets_[ChildSlot];
    const ObjectHandle parent = targets_[ParentSlot];
    // UE Object1 || Object2: 둘 다 월드면 묶지 않는다.
    if (scene == nullptr || (child.IsNull() && parent.IsNull())) {
        return;
    }

    PhysicsBodyHandle bodies[TargetCount];
    const ObjectHandle targets[TargetCount] = {child, parent};
    for (uint32 slot = 0; slot < TargetCount; ++slot) {
        if (targets[slot].IsNull()) {
            continue;
        }

        // 36.8절 9항: 대상 컴포넌트에 body가 아직 없으면 Created를 기다린다.
        bodies[slot] = TargetBody(targets[slot], slot);
        if (bodies[slot].IsNull()) {
            return;
        }
    }

    if (!framesValid_ && !UpdateConstraintFrames(child, parent)) {
        return;
    }

    PhysicsConstraintDesc desc;
    desc.child = bodies[ChildSlot];
    desc.parent = bodies[ParentSlot];
    desc.childFrame = frames_[ChildSlot];
    desc.parentFrame = frames_[ParentSlot];
    desc.limits = constraintLimits_;
    if (scaleLinearLimits_) {
        desc.limits.linearLimit *= constraintScale_;
    }

    desc.drives = constraintDrives_;
    desc.breaking = constraintBreak_;
    desc.disableCollision = disableCollision_;
    desc.owner = Handle();
    desc.onBroken = &PhysicsConstraintComponent::OnPhysicsBroken;
    auto created = scene->CreateConstraint(desc);
    if (!created) {
        Log::Warning(LogWorld,
                     "Constraint component #{Slot} could not create its constraint: {Error}",
                     Handle().slot, ErrorCodeName(created.Error()));
        return;
    }

    constraint_ = created.Value();
}

void PhysicsConstraintComponent::OnPhysicsBroken(World& world, ObjectHandle owner,
                                                 PhysicsConstraintHandle constraint) noexcept {
    // UE OnConstraintBrokenWrapper(PhysicsConstraintComponent.cpp:319): 컴포넌트가 사라졌거나
    // 그 뒤 다른 constraint로 다시 묶었으면 통지하지 않는다.
    (void)world.With<PhysicsConstraintComponent>(
        owner, [&](PhysicsConstraintComponent& component) noexcept {
            if (!(component.constraint_ == constraint)) {
                return;
            }

            component.physicsBroken_ = true;
            component.constraintBroken.Broadcast({world.Objects(), world.Access(), owner},
                                                 WeakObjectRef<PhysicsConstraintComponent>(owner));
        });
}

void PhysicsConstraintComponent::Subscribe(ObjectHandle target, uint32 slot) noexcept {
    if (target.IsNull()) {
        return;
    }

    World* world = &GetWorld();
    const ObjectHandle self = Handle();
    auto added =
        world->With<PrimitiveComponent>(target, [&](PrimitiveComponent& primitive) noexcept {
            return primitive.componentPhysicsStateChanged.TryAddLambda(
                [world, self](WeakObjectRef<PrimitiveComponent>,
                              ComponentPhysicsStateChange change) noexcept {
                    (void)world->With<PhysicsConstraintComponent>(
                        self, [change](PhysicsConstraintComponent& constraint) noexcept {
                            constraint.OnTargetPhysicsStateChanged(
                                change == ComponentPhysicsStateChange::Created);
                        });
                });
        });
    if (!added) {
        // 구독이 없으면 대상 body가 다시 만들어질 때 constraint를 다시 묶지 못한다.
        Log::Warning(LogWorld,
                     "Constraint component #{Slot} could not subscribe to target physics state "
                     "changes: {Error}",
                     Handle().slot, ErrorCodeName(added.Error()));
        return;
    }

    subscribed_[slot] = target;
    subscriptions_[slot] = added.Value();
}

void PhysicsConstraintComponent::Unsubscribe() noexcept {
    for (uint32 slot = 0; slot < TargetCount; ++slot) {
        if (!subscribed_[slot].IsNull() && HasWorld()) {
            const DelegateHandle subscription = subscriptions_[slot];
            (void)GetWorld().With<PrimitiveComponent>(
                subscribed_[slot], [subscription](PrimitiveComponent& primitive) noexcept {
                    (void)primitive.componentPhysicsStateChanged.Remove(subscription);
                });
        }

        subscribed_[slot] = {};
        subscriptions_[slot] = {};
    }
}

void PhysicsConstraintComponent::OnTargetPhysicsStateChanged(bool created) noexcept {
    // 36.7절: 물리 장면은 body를 지우면 constraint를 떼어 두기만 하므로(PhysicsModule 8.3절)
    // 지우고, body가 다시 생기면 처음 frame으로 다시 묶는다(UE
    // InitComponentConstraintWithoutUpdatingFrames).
    if (!created) {
        DestroyConstraint();
        return;
    }

    DestroyConstraint();
    TryCreate();
}

Result<void> PhysicsConstraintComponent::OnAwake() noexcept {
    // UE InitializeComponent.
    InitComponentConstraint();
    return Result<void>::Success();
}

void PhysicsConstraintComponent::OnUnregister() noexcept {
    // UE OnUnregister·EndPlay.
    TermComponentConstraint();
}

// --- 편집 ---

void PhysicsConstraintComponent::OnConstraintFieldAssigned() noexcept {
    DeferEditEffect(EditEffect::Rebuild);
}

void PhysicsConstraintComponent::ApplyEditEffects(uint16 effects) noexcept {
    SceneComponent::ApplyEditEffects(effects);
    // 편집한 값으로 다시 묶고 frame도 지금 자세로 다시 잰다(UE PostEditChangeProperty →
    // UpdateConstraintFrames). 만든 적 없거나 끊긴 constraint는 되살리지 않는다.
    if ((effects & EditEffectBit(EditEffect::Rebuild)) != 0 && initialized_ && !IsBroken()) {
        InitComponentConstraint();
    }
}

// --- 한계·설정 ---

PhysicsScene* PhysicsConstraintComponent::LiveScene() noexcept {
    // 물리가 끊은 constraint는 값만 저장한다(UE ExecuteOnUnbrokenConstraintReadWrite — 36.7절).
    // 장면은 고정 스텝 안에서 끊고 통지는 결과 반영 때 오므로, 그 사이(OnFixedTick·앞 통지
    // 처리기)에도 장면 상태로 끊김을 본다. 이벤트는 통지만 낸다.
    if (constraint_.IsNull() || physicsBroken_ || !HasWorld()) {
        return nullptr;
    }

    PhysicsScene* scene = GetWorld().GetPhysicsScene();
    if (scene == nullptr) {
        return nullptr;
    }

    if (auto state = scene->ReadConstraint(constraint_); state && state.Value().broken) {
        physicsBroken_ = true;
        return nullptr;
    }

    return scene;
}

Result<void> PhysicsConstraintComponent::ApplyLimits(const ConstraintLimits& limits) noexcept {
    if (!ValidLimits(limits)) {
        return component_checks::Invalid();
    }

    if (PhysicsScene* scene = LiveScene(); scene != nullptr) {
        ConstraintLimits scaled = limits;
        if (scaleLinearLimits_) {
            scaled.linearLimit *= constraintScale_;
        }

        // 장면이 거부하면(범위 밖 — scale을 곱해 넘친 값 등) 값을 그대로 두고 그 오류를 돌려준다.
        auto applied = scene->SetConstraintLimits(constraint_, scaled);
        if (!applied) {
            return applied;
        }
    }

    ChangeFieldNow(EditEffect::Rebuild, &PhysicsConstraintComponent::AssignConstraintLimits,
                   limits);
    return Result<void>::Success();
}

Result<void>
PhysicsConstraintComponent::SetConstraintLimits(const ConstraintLimits& limits) noexcept {
    return ApplyLimits(limits);
}

Result<void> PhysicsConstraintComponent::SetLinearXLimit(ConstraintMotion motion,
                                                         double limit) noexcept {
    ConstraintLimits limits = constraintLimits_;
    limits.linearX = motion;
    limits.linearLimit = limit;
    return ApplyLimits(limits);
}

Result<void> PhysicsConstraintComponent::SetLinearYLimit(ConstraintMotion motion,
                                                         double limit) noexcept {
    ConstraintLimits limits = constraintLimits_;
    limits.linearY = motion;
    limits.linearLimit = limit;
    return ApplyLimits(limits);
}

Result<void> PhysicsConstraintComponent::SetLinearZLimit(ConstraintMotion motion,
                                                         double limit) noexcept {
    ConstraintLimits limits = constraintLimits_;
    limits.linearZ = motion;
    limits.linearLimit = limit;
    return ApplyLimits(limits);
}

Result<void> PhysicsConstraintComponent::SetAngularSwing1Limit(ConstraintMotion motion,
                                                               double degrees) noexcept {
    ConstraintLimits limits = constraintLimits_;
    limits.swing1 = motion;
    limits.swing1LimitDegrees = degrees;
    return ApplyLimits(limits);
}

Result<void> PhysicsConstraintComponent::SetAngularSwing2Limit(ConstraintMotion motion,
                                                               double degrees) noexcept {
    ConstraintLimits limits = constraintLimits_;
    limits.swing2 = motion;
    limits.swing2LimitDegrees = degrees;
    return ApplyLimits(limits);
}

Result<void> PhysicsConstraintComponent::SetAngularTwistLimit(ConstraintMotion motion,
                                                              double degrees) noexcept {
    ConstraintLimits limits = constraintLimits_;
    limits.twist = motion;
    limits.twistLimitDegrees = degrees;
    return ApplyLimits(limits);
}

void PhysicsConstraintComponent::SetDisableCollision(bool disable) noexcept {
    ChangeFieldNow(EditEffect::Rebuild, &PhysicsConstraintComponent::AssignDisableCollision,
                   disable);
    if (PhysicsScene* scene = LiveScene(); scene != nullptr) {
        // 통지를 들은 쪽이 다시 바꿨을 수 있으므로 지금 필드를 보낸다.
        auto applied = scene->SetConstraintDisableCollision(constraint_, disableCollision_);
        if (!applied) {
            Log::Warning(LogWorld,
                         "Constraint component #{Slot} could not change its collision: {Error}",
                         Handle().slot, ErrorCodeName(applied.Error()));
        }
    }
}

Result<void>
PhysicsConstraintComponent::SetAngularRotationOffset(const Rotator<double>& offset) noexcept {
    if (!math::IsFinite(offset.pitch) || !math::IsFinite(offset.yaw) ||
        !math::IsFinite(offset.roll)) {
        return component_checks::Invalid();
    }

    ChangeFieldNow(EditEffect::Rebuild, &PhysicsConstraintComponent::AssignAngularRotationOffset,
                   offset);
    return Result<void>::Success();
}

// --- 끊김 ---

Result<void>
PhysicsConstraintComponent::SetConstraintBreak(const ConstraintBreakSettings& breaking) noexcept {
    if (!ValidBreak(breaking)) {
        return component_checks::Invalid();
    }

    if (PhysicsScene* scene = LiveScene(); scene != nullptr) {
        auto applied = scene->SetConstraintBreak(constraint_, breaking);
        if (!applied) {
            return applied;
        }
    }

    ChangeFieldNow(EditEffect::Rebuild, &PhysicsConstraintComponent::AssignConstraintBreak,
                   breaking);
    return Result<void>::Success();
}

Result<void> PhysicsConstraintComponent::SetLinearBreakable(bool breakable,
                                                            double threshold) noexcept {
    ConstraintBreakSettings breaking = constraintBreak_;
    breaking.linearBreakable = breakable;
    breaking.linearThreshold = threshold;
    return SetConstraintBreak(breaking);
}

Result<void> PhysicsConstraintComponent::SetAngularBreakable(bool breakable,
                                                             double threshold) noexcept {
    ConstraintBreakSettings breaking = constraintBreak_;
    breaking.angularBreakable = breakable;
    breaking.angularThreshold = threshold;
    return SetConstraintBreak(breaking);
}

// --- drive ---

Result<void> PhysicsConstraintComponent::ApplyDrives(const ConstraintDrives& drives) noexcept {
    if (!ValidDrives(drives)) {
        return component_checks::Invalid();
    }

    if (PhysicsScene* scene = LiveScene(); scene != nullptr) {
        auto applied = scene->SetConstraintDrives(constraint_, drives);
        if (!applied) {
            return applied;
        }
    }

    ChangeFieldNow(EditEffect::Rebuild, &PhysicsConstraintComponent::AssignConstraintDrives,
                   drives);
    return Result<void>::Success();
}

Result<void>
PhysicsConstraintComponent::SetConstraintDrives(const ConstraintDrives& drives) noexcept {
    return ApplyDrives(drives);
}

Result<void> PhysicsConstraintComponent::SetLinearPositionDrive(bool x, bool y, bool z) noexcept {
    ConstraintDrives drives = constraintDrives_;
    drives.linearX.positionDrive = x;
    drives.linearY.positionDrive = y;
    drives.linearZ.positionDrive = z;
    return ApplyDrives(drives);
}

Result<void> PhysicsConstraintComponent::SetLinearVelocityDrive(bool x, bool y, bool z) noexcept {
    ConstraintDrives drives = constraintDrives_;
    drives.linearX.velocityDrive = x;
    drives.linearY.velocityDrive = y;
    drives.linearZ.velocityDrive = z;
    return ApplyDrives(drives);
}

Result<void> PhysicsConstraintComponent::SetOrientationDriveTwistAndSwing(bool twist,
                                                                          bool swing) noexcept {
    ConstraintDrives drives = constraintDrives_;
    drives.twist.positionDrive = twist;
    drives.swing.positionDrive = swing;
    return ApplyDrives(drives);
}

Result<void> PhysicsConstraintComponent::SetOrientationDriveSLERP(bool enable) noexcept {
    ConstraintDrives drives = constraintDrives_;
    drives.slerp.positionDrive = enable;
    return ApplyDrives(drives);
}

Result<void> PhysicsConstraintComponent::SetAngularVelocityDriveTwistAndSwing(bool twist,
                                                                              bool swing) noexcept {
    ConstraintDrives drives = constraintDrives_;
    drives.twist.velocityDrive = twist;
    drives.swing.velocityDrive = swing;
    return ApplyDrives(drives);
}

Result<void> PhysicsConstraintComponent::SetAngularVelocityDriveSLERP(bool enable) noexcept {
    ConstraintDrives drives = constraintDrives_;
    drives.slerp.velocityDrive = enable;
    return ApplyDrives(drives);
}

Result<void> PhysicsConstraintComponent::SetAngularDriveMode(AngularDriveMode mode) noexcept {
    ConstraintDrives drives = constraintDrives_;
    drives.angularMode = mode;
    return ApplyDrives(drives);
}

Result<void>
PhysicsConstraintComponent::SetLinearDriveAccelerationMode(bool accelerationMode) noexcept {
    ConstraintDrives drives = constraintDrives_;
    drives.linearAccelerationMode = accelerationMode;
    return ApplyDrives(drives);
}

Result<void>
PhysicsConstraintComponent::SetAngularDriveAccelerationMode(bool accelerationMode) noexcept {
    ConstraintDrives drives = constraintDrives_;
    drives.angularAccelerationMode = accelerationMode;
    return ApplyDrives(drives);
}

Result<void> PhysicsConstraintComponent::SetLinearPositionTarget(const Vec3d& target) noexcept {
    ConstraintDrives drives = constraintDrives_;
    drives.positionTarget = target;
    return ApplyDrives(drives);
}

Result<void> PhysicsConstraintComponent::SetLinearVelocityTarget(const Vec3d& target) noexcept {
    ConstraintDrives drives = constraintDrives_;
    drives.velocityTarget = target;
    return ApplyDrives(drives);
}

Result<void>
PhysicsConstraintComponent::SetAngularOrientationTarget(const Rotator<double>& target) noexcept {
    ConstraintDrives drives = constraintDrives_;
    drives.orientationTarget = target;
    return ApplyDrives(drives);
}

Result<void>
PhysicsConstraintComponent::SetAngularVelocityTarget(const Vec3d& revolutionsPerSecond) noexcept {
    ConstraintDrives drives = constraintDrives_;
    drives.angularVelocityTarget = revolutionsPerSecond;
    return ApplyDrives(drives);
}

namespace {

void SetDriveParams(ConstraintDrive& drive, double stiffness, double damping,
                    double forceLimit) noexcept {
    drive.stiffness = stiffness;
    drive.damping = damping;
    drive.maxForce = forceLimit;
}

} // namespace

Result<void> PhysicsConstraintComponent::SetLinearDriveParams(double stiffness, double damping,
                                                              double forceLimit) noexcept {
    // UE FLinearDriveConstraint::SetDriveParams(ConstraintDrives.cpp:74–79).
    ConstraintDrives drives = constraintDrives_;
    SetDriveParams(drives.linearX, stiffness, damping, forceLimit);
    SetDriveParams(drives.linearY, stiffness, damping, forceLimit);
    SetDriveParams(drives.linearZ, stiffness, damping, forceLimit);
    return ApplyDrives(drives);
}

Result<void> PhysicsConstraintComponent::SetAngularDriveParams(double stiffness, double damping,
                                                               double forceLimit) noexcept {
    // UE FAngularDriveConstraint::SetDriveParams(ConstraintDrives.cpp:118–123).
    ConstraintDrives drives = constraintDrives_;
    SetDriveParams(drives.twist, stiffness, damping, forceLimit);
    SetDriveParams(drives.swing, stiffness, damping, forceLimit);
    SetDriveParams(drives.slerp, stiffness, damping, forceLimit);
    return ApplyDrives(drives);
}

// --- frame ---

Transform
PhysicsConstraintComponent::ConstraintReferenceFrame(ConstraintFrame frame) const noexcept {
    return framesValid_ ? frames_[SlotOf(frame)] : Transform{};
}

void PhysicsConstraintComponent::ApplyFrames() noexcept {
    if (PhysicsScene* scene = LiveScene(); scene != nullptr) {
        auto applied =
            scene->SetConstraintFrames(constraint_, frames_[ChildSlot], frames_[ParentSlot]);
        if (!applied) {
            Log::Warning(LogWorld,
                         "Constraint component #{Slot} could not update its frames: {Error}",
                         Handle().slot, ErrorCodeName(applied.Error()));
        }
    }
}

Result<void>
PhysicsConstraintComponent::SetConstraintReferenceFrame(ConstraintFrame frame,
                                                        const Transform& reference) noexcept {
    if (!framesValid_) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    auto rotation = reference.rotation.TryNormalize();
    if (!rotation || !component_checks::FiniteVector(reference.translation)) {
        return component_checks::Invalid();
    }

    // UE SetRefFrame: scale은 쓰지 않는다.
    frames_[SlotOf(frame)] = Transform(rotation.Value(), reference.translation, Vec3d::One());
    ApplyFrames();
    return Result<void>::Success();
}

Result<void>
PhysicsConstraintComponent::SetConstraintReferencePosition(ConstraintFrame frame,
                                                           const Vec3d& position) noexcept {
    if (!framesValid_) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    if (!component_checks::FiniteVector(position)) {
        return component_checks::Invalid();
    }

    frames_[SlotOf(frame)].translation = position;
    ApplyFrames();
    return Result<void>::Success();
}

Result<void> PhysicsConstraintComponent::SetConstraintReferenceOrientation(
    ConstraintFrame frame, const Vec3d& primaryAxis, const Vec3d& secondaryAxis) noexcept {
    if (!framesValid_) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    // UE SetRefOrientation은 축을 그대로 쓴다. Rocks는 둘째 축을 주축에 직교화해 Y로 둔다(36.8절
    // 15항).
    auto x = primaryAxis.TryNormalize();
    if (!x || !component_checks::FiniteVector(secondaryAxis)) {
        return component_checks::Invalid();
    }

    auto z = Cross(x.Value(), secondaryAxis).TryNormalize();
    if (!z) {
        return component_checks::Invalid();
    }

    // UE FMatrix(X, Y, Z, 0)처럼 축을 행으로 둔 회전 행렬이다.
    const Vec3d y = Cross(z.Value(), x.Value());
    auto rotation = Quatd::TryFromRotationMatrix(Mat4d::FromRows(
        Vec4d(x.Value().x, x.Value().y, x.Value().z, 0.0), Vec4d(y.x, y.y, y.z, 0.0),
        Vec4d(z.Value().x, z.Value().y, z.Value().z, 0.0), Vec4d(0.0, 0.0, 0.0, 1.0)));
    if (!rotation) {
        return component_checks::Invalid();
    }

    frames_[SlotOf(frame)].rotation = rotation.Value();
    ApplyFrames();
    return Result<void>::Success();
}

// --- 상태 ---

double PhysicsConstraintComponent::CurrentAngle(Angle angle) const noexcept {
    if (constraint_.IsNull() || !HasWorld()) {
        return 0.0;
    }

    const PhysicsScene* scene = GetWorld().GetPhysicsScene();
    if (scene == nullptr) {
        return 0.0;
    }

    auto state = scene->ReadConstraint(constraint_);
    if (!state || !state.Value().attached) {
        return 0.0;
    }

    const double radians = angle == Angle::Twist    ? state.Value().twistRadians
                           : angle == Angle::Swing1 ? state.Value().swing1Radians
                                                    : state.Value().swing2Radians;
    return math::RadiansToDegrees(radians);
}

bool PhysicsConstraintComponent::IsBroken() const noexcept {
    // UE IsBroken(PhysicsConstraintComponent.cpp:668): bIsBrokenLocal || 장면 끊김.
    if (brokenLocal_ || physicsBroken_) {
        return true;
    }

    if (constraint_.IsNull() || !HasWorld()) {
        return false;
    }

    const PhysicsScene* scene = GetWorld().GetPhysicsScene();
    if (scene == nullptr) {
        return false;
    }

    auto state = scene->ReadConstraint(constraint_);
    return state && state.Value().broken;
}

void PhysicsConstraintComponent::GetConstraintForce(Vec3d& linearForce,
                                                    Vec3d& angularTorque) const noexcept {
    // UE GetConstraintForce(PhysicsConstraintComponent.cpp:663): 없으면 0이다.
    linearForce = Vec3d::Zero();
    angularTorque = Vec3d::Zero();
    if (constraint_.IsNull() || !HasWorld()) {
        return;
    }

    const PhysicsScene* scene = GetWorld().GetPhysicsScene();
    if (scene == nullptr) {
        return;
    }

    auto state = scene->ReadConstraint(constraint_);
    if (!state || !state.Value().attached) {
        return;
    }

    linearForce = state.Value().linearForce;
    angularTorque = state.Value().angularTorque;
}

double PhysicsConstraintComponent::GetCurrentTwist() const noexcept {
    return CurrentAngle(Angle::Twist);
}

double PhysicsConstraintComponent::GetCurrentSwing1() const noexcept {
    return CurrentAngle(Angle::Swing1);
}

double PhysicsConstraintComponent::GetCurrentSwing2() const noexcept {
    return CurrentAngle(Angle::Swing2);
}

uint32 PhysicsConstraintComponent::RemapRegenerationHandles(ActorRegenerationRemap remap,
                                                            void* user) noexcept {
    // 직접 준 대상은 값을 옮기고, 묶인 대상(구독·joint)이 재생성됐으면 다시 찾아 새 body를
    // 기다린다(UE InitComponentConstraint — 옛 body의 joint는 이어 쓸 수 없다).
    uint32 changed = SceneComponent::RemapRegenerationHandles(remap, user);
    for (ObjectHandle& component : overrideComponents_) {
        changed += RemapRegenerationHandle(component, remap, user);
    }

    bool moved = false;
    for (const ObjectHandle target : targets_) {
        moved = moved || (!target.IsNull() && remap(user, target) != target);
    }

    if (moved) {
        InitComponentConstraint();
        ++changed;
    }

    return changed;
}

#if ROCKS_WITH_EDITOR_DATA
Result<void> PhysicsConstraintComponent::SettleEditedField(Guid field) noexcept {
    using Type = GeneratedType<PhysicsConstraintComponent>;
    if (field == Type::NotifyId<&PhysicsConstraintComponent::constraintLimits_>()) {
        ConstraintLimits limits = constraintLimits_;
        ClampLimits(limits);
        return AssignConstraintLimits(limits);
    }

    if (field == Type::NotifyId<&PhysicsConstraintComponent::constraintDrives_>()) {
        ConstraintDrives drives = constraintDrives_;
        ClampDrives(drives);
        return AssignConstraintDrives(drives);
    }

    if (field == Type::NotifyId<&PhysicsConstraintComponent::constraintBreak_>()) {
        ConstraintBreakSettings breaking = constraintBreak_;
        breaking.linearThreshold = math::Max(breaking.linearThreshold, 0.0);
        breaking.angularThreshold = math::Max(breaking.angularThreshold, 0.0);
        return AssignConstraintBreak(breaking);
    }

    return SceneComponent::SettleEditedField(field);
}
#endif

} // namespace rocks

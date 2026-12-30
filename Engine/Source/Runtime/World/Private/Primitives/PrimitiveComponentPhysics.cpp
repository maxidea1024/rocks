// PrimitiveComponent의 힘·충격량·속도 API다(Docs/Design/PhysicsModule 2.6절·7.1.17절 — UE
// PrimitiveComponentPhysics.cpp:146-490).
#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogContext.h>
#include <Core/Math/MathUtility.h>
#include <World/Physics/BodyKinematics.h>
#include <World/Component.generated.h>
#include <World/Physics/PhysicsScene.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <World/World.h>
#include <World/WorldLog.h>

namespace rocks {

namespace {

Vec3d DegreesToRadians(const Vec3d& degrees) noexcept {
    return Vec3d(math::DegreesToRadians(degrees.x), math::DegreesToRadians(degrees.y),
                 math::DegreesToRadians(degrees.z));
}

Vec3d RadiansToDegrees(const Vec3d& radians) noexcept {
    return Vec3d(math::RadiansToDegrees(radians.x), math::RadiansToDegrees(radians.y),
                 math::RadiansToDegrees(radians.z));
}

} // namespace

template <class Call>
bool PrimitiveComponent::ForwardToWeldRoot(Call&& call) const noexcept {
    if (!IsWelded()) {
        return false;
    }

    // 루트를 빌리지 못하면(파괴 중) 아무것도 하지 않는다 — weld 상태는 루트 상태 파괴가 먼저 푼다.
    // 호출 동안 루트 API는 weld body(뼈 body면 그 body)와 그 값을 쓴다(UE GetBodyInstance()의
    // WeldParent — PhysicsModule 9.9.7절 PH9e8b).
    const PhysicsBodyHandle body = weldBody_;
    (void)GetWorld().With<PrimitiveComponent>(weldRoot_, [&](PrimitiveComponent& root) noexcept {
        const PhysicsBodyHandle previous = root.forwardedWeldBody_;
        root.forwardedWeldBody_ = body;
        call(root);
        root.forwardedWeldBody_ = previous;
    });
    return true;
}

PhysicsBodyHandle PrimitiveComponent::ApiBody() const noexcept {
    return forwardedWeldBody_.IsNull() ? RootPhysicsBody() : forwardedWeldBody_;
}

BodySettings* PrimitiveComponent::ApiSettings() noexcept {
    return forwardedWeldBody_.IsNull() ? RootBodySettings() : WeldBodySettings(forwardedWeldBody_);
}

const BodySettings* PrimitiveComponent::ApiSettings() const noexcept {
    return forwardedWeldBody_.IsNull() ? RootBodySettings() : WeldBodySettings(forwardedWeldBody_);
}

bool PrimitiveComponent::IsSimulatingPhysics() const noexcept {
    // weld면 weld body 값이다(UE IsSimulatingPhysics → GetBodyInstance()의 WeldParent —
    // PhysicsModule 9.9.7절 PH9e8b).
    bool forwarded = false;
    if (ForwardToWeldRoot(
            [&](PrimitiveComponent& root) noexcept { forwarded = root.ApiSimulating(); })) {
        return forwarded;
    }

    return !PhysicsBody().IsNull() && PhysicsBodyMotion() == BodyMotion::Dynamic;
}

bool PrimitiveComponent::ApiSimulating() const noexcept {
    if (forwardedWeldBody_.IsNull()) {
        return IsSimulatingPhysics();
    }

    // weld body 값이다(UE WeldParent IsInstanceSimulatingPhysics — 기본 판정과 같은 식: Movable,
    // body 있음, simulatePhysics).
    const BodySettings* settings = WeldBodySettings(forwardedWeldBody_);
    return settings != nullptr && settings->simulatePhysics && !ServerHoldsBodies() &&
           Mobility() == ComponentMobility::Movable;
}

void PrimitiveComponent::WarnInvalidPhysicsOperation(const char* action,
                                                     bool checkBody) const noexcept {
    // body 값이 없으면(여러 body를 가진 파생의 루트 body 없음 — 9.5절 8) 경고하지 않는다. UE는
    // GetBodyInstance()가 null이면 WarnInvalidPhysicsOperations를 부르지 않는다. weld 자식은 자기
    // 값이 늘 있다(파생은 weld되지 않는다).
    if (ApiSettings() == nullptr) {
        return;
    }

    // weld 자식이 전달한 호출이면 자식이 이미 자기 이름으로 경고했다(UE — 부른 컴포넌트가
    // WeldParent 값으로 경고, 7.1.23절·PhysicsModule 9.9.7절).
    if (!forwardedWeldBody_.IsNull()) {
        return;
    }

    // 모든 물리 호출은 Movable이어야 한다(UE CheckStaticMobilityAndWarn — 경고는 CheckMovable).
    if (!CheckMovable(action)) {
        return;
    }

#if !ROCKS_BUILD_RELEASE
    if (!checkBody || !HasWorld()) {
        return;
    }

    // body 검사는 weld면 루트 것이고 경고는 부른 컴포넌트로 남긴다(UE
    // WarnInvalidPhysicsOperations_Internal — GetBodyInstance(BoneName), 7.1.23절).
    // 여러 body를 가진 파생은 루트 body 값이다(9.5절 8). weld면 루트 컴포넌트 값을 빌린 동안
    // 복사한다.
    bool simulating = ApiSettings()->simulatePhysics;
    auto resolved = TryResolveCollision();
    (void)ForwardToWeldRoot([&](PrimitiveComponent& root) noexcept {
        const BodySettings* rootSettings = root.ApiSettings();
        simulating = rootSettings != nullptr && rootSettings->simulatePhysics;
        resolved = root.TryResolveCollision();
    });
    if (!simulating) {
        LogContextScope context("World", GetWorld().Name());
        Log::Warning(LogWorld,
                     "Primitive component #{Slot} must simulate physics to {Action} ({Code})",
                     Handle().slot, StringView(action), DiagPhysicsOperationWithoutSimulation);
        return;
    }

    if (resolved && (resolved.Value().collisionEnabled == CollisionEnabled::NoCollision ||
                     resolved.Value().collisionEnabled == CollisionEnabled::QueryOnly)) {
        LogContextScope context("World", GetWorld().Name());
        Log::Warning(
            LogWorld, "Primitive component #{Slot} needs physics collision to {Action} ({Code})",
            Handle().slot, StringView(action), DiagPhysicsOperationWithoutPhysicsCollision);
    }
#else
    // Release는 body 검사 경고를 남기지 않는다(UE도 Shipping에서 뺀다).
    (void)checkBody;
#endif
}

void PrimitiveComponent::ApplyBodyForce(const BodyForce& force) noexcept {
    // weld면 루트 컴포넌트 body, 아니면 컴포넌트 단위 body다(9.5절 8 — skeletal은 루트 body).
    const PhysicsBodyHandle body = IsWelded() ? weldBody_ : RootPhysicsBody();
    if (body.IsNull()) {
        return;
    }

    World& world = GetWorld();
    if (PhysicsScene* scene = world.GetPhysicsScene(); scene != nullptr) {
        // 고정 스텝 밖의 힘은 그 프레임의 모든 고정 스텝에 준다(UE AddForce의 bAllowSubstepping 참
        // — 7.1.17절). Fixed hook 안이면 그 스텝에만 준다.
        BodyForce command = force;
        command.everyFixedStep = !world.InFixedSteps();
        scene->ApplyBodyForce(body, command);
    }
}

void PrimitiveComponent::AddImpulse(const Vec3d& impulse, bool velocityChange) noexcept {
    WarnInvalidPhysicsOperation("AddImpulse", true);
    BodyForce force;
    force.kind = BodyForceKind::Impulse;
    force.value = impulse;
    force.massIndependent = velocityChange;
    ApplyBodyForce(force);
}

void PrimitiveComponent::AddAngularImpulseInRadians(const Vec3d& impulse,
                                                    bool velocityChange) noexcept {
    WarnInvalidPhysicsOperation("AddAngularImpulse", true);
    BodyForce force;
    force.kind = BodyForceKind::AngularImpulse;
    force.value = impulse;
    force.massIndependent = velocityChange;
    ApplyBodyForce(force);
}

void PrimitiveComponent::AddAngularImpulseInDegrees(const Vec3d& impulse,
                                                    bool velocityChange) noexcept {
    AddAngularImpulseInRadians(DegreesToRadians(impulse), velocityChange);
}

void PrimitiveComponent::AddImpulseAtLocation(const Vec3d& impulse,
                                              const Vec3d& location) noexcept {
    WarnInvalidPhysicsOperation("AddImpulseAtLocation", true);
    BodyForce force;
    force.kind = BodyForceKind::ImpulseAtLocation;
    force.value = impulse;
    force.location = location;
    ApplyBodyForce(force);
}

void PrimitiveComponent::AddVelocityChangeImpulseAtLocation(const Vec3d& velocityChange,
                                                            const Vec3d& location) noexcept {
    // UE도 같은 동작 이름으로 경고한다(PrimitiveComponentPhysics.cpp:251).
    WarnInvalidPhysicsOperation("AddImpulseAtLocation", true);
    BodyForce force;
    force.kind = BodyForceKind::ImpulseAtLocation;
    force.value = velocityChange;
    force.location = location;
    force.massIndependent = true;
    ApplyBodyForce(force);
}

void PrimitiveComponent::AddRadialImpulse(const Vec3d& origin, double radius, double strength,
                                          RadialFalloff falloff, bool velocityChange) noexcept {
    if (ignoreRadialImpulse_) {
        return;
    }

    BodyForce force;
    force.kind = BodyForceKind::RadialImpulse;
    force.location = origin;
    force.radius = radius;
    force.strength = strength;
    force.falloff = falloff;
    force.massIndependent = velocityChange;
    ApplyBodyForce(force);
}

void PrimitiveComponent::AddForce(const Vec3d& force, bool accelerationChange) noexcept {
    WarnInvalidPhysicsOperation("AddForce", true);
    BodyForce command;
    command.kind = BodyForceKind::Force;
    command.value = force;
    command.massIndependent = accelerationChange;
    ApplyBodyForce(command);
}

void PrimitiveComponent::AddForceAtLocation(const Vec3d& force, const Vec3d& location) noexcept {
    WarnInvalidPhysicsOperation("AddForceAtLocation", true);
    BodyForce command;
    command.kind = BodyForceKind::ForceAtLocation;
    command.value = force;
    command.location = location;
    ApplyBodyForce(command);
}

void PrimitiveComponent::AddForceAtLocationLocal(const Vec3d& force,
                                                 const Vec3d& location) noexcept {
    WarnInvalidPhysicsOperation("AddForceAtLocationLocal", true);
    BodyForce command;
    command.kind = BodyForceKind::ForceAtLocationLocal;
    command.value = force;
    command.location = location;
    ApplyBodyForce(command);
}

void PrimitiveComponent::AddRadialForce(const Vec3d& origin, double radius, double strength,
                                        RadialFalloff falloff, bool accelerationChange) noexcept {
    if (ignoreRadialForce_) {
        return;
    }

    BodyForce command;
    command.kind = BodyForceKind::RadialForce;
    command.location = origin;
    command.radius = radius;
    command.strength = strength;
    command.falloff = falloff;
    command.massIndependent = accelerationChange;
    ApplyBodyForce(command);
}

void PrimitiveComponent::AddTorqueInRadians(const Vec3d& torque, bool accelerationChange) noexcept {
    WarnInvalidPhysicsOperation("AddTorque", true);
    BodyForce command;
    command.kind = BodyForceKind::Torque;
    command.value = torque;
    command.massIndependent = accelerationChange;
    ApplyBodyForce(command);
}

void PrimitiveComponent::AddTorqueInDegrees(const Vec3d& torque, bool accelerationChange) noexcept {
    AddTorqueInRadians(DegreesToRadians(torque), accelerationChange);
}

void PrimitiveComponent::SetPhysicsLinearVelocity(const Vec3d& velocity,
                                                  bool addToCurrent) noexcept {
    // weld면 루트 body에 한다(UE GetBodyInstance() 기본 weld — 7.1.23절).
    // weld면 부른 이 컴포넌트 이름으로 weld body 값을 보고 경고한다(9.9.7절).
    if (IsWelded()) {
        WarnInvalidPhysicsOperation("SetPhysicsLinearVelocity", false);
    }

    if (ForwardToWeldRoot([&](PrimitiveComponent& root) noexcept {
            root.SetPhysicsLinearVelocity(velocity, addToCurrent);
        })) {
        return;
    }

    WarnInvalidPhysicsOperation("SetPhysicsLinearVelocity", false);
    const PhysicsBodyHandle body = ApiBody();
    if (body.IsNull()) {
        return;
    }

    if (PhysicsScene* scene = GetWorld().GetPhysicsScene(); scene != nullptr) {
        scene->SetBodyLinearVelocity(body, velocity, addToCurrent);
    }
}

Vec3d PrimitiveComponent::CurrentVelocity() const noexcept {
    if (IsSimulatingPhysics()) {
        return GetPhysicsLinearVelocity();
    }

    if (!IsWelded()) {
        return ComponentVelocity();
    }

    auto velocity = GetWorld().With<SceneComponent>(
        weldRoot_, [](SceneComponent& root) noexcept { return root.ComponentVelocity(); });
    return velocity ? velocity.Value() : Vec3d();
}

Vec3d PrimitiveComponent::GetPhysicsLinearVelocity() const noexcept {
    // weld면 루트 body 값이다(UE GetBodyInstance() 기본 weld — 7.1.23절).
    Vec3d forwarded = Vec3d::Zero();
    if (ForwardToWeldRoot([&](PrimitiveComponent& root) noexcept {
            forwarded = root.GetPhysicsLinearVelocity();
        })) {
        return forwarded;
    }

    const PhysicsBodyHandle body = ApiBody();
    if (body.IsNull()) {
        return Vec3d::Zero();
    }

    PhysicsScene* scene = GetWorld().GetPhysicsScene();
    auto read = scene != nullptr ? scene->ReadKinematics(body)
                                 : Result<BodyKinematics>::Failure(ErrorCode::StaleHandle);
    return read ? read.Value().linearVelocity : Vec3d::Zero();
}

Vec3d PrimitiveComponent::GetPhysicsLinearVelocityAtPoint(const Vec3d& point) const noexcept {
    // weld면 루트 body 값이다(UE GetBodyInstance() 기본 weld — 7.1.23절).
    Vec3d forwarded = Vec3d::Zero();
    if (ForwardToWeldRoot([&](PrimitiveComponent& root) noexcept {
            forwarded = root.GetPhysicsLinearVelocityAtPoint(point);
        })) {
        return forwarded;
    }

    const PhysicsBodyHandle body = ApiBody();
    if (body.IsNull()) {
        return Vec3d::Zero();
    }

    PhysicsScene* scene = GetWorld().GetPhysicsScene();
    auto read = scene != nullptr ? scene->ReadKinematics(body)
                                 : Result<BodyKinematics>::Failure(ErrorCode::StaleHandle);
    if (!read) {
        return Vec3d::Zero();
    }

    const BodyKinematics& kinematics = read.Value();
    return kinematics.linearVelocity +
           Cross(kinematics.angularVelocityRadians, point - kinematics.centerOfMass);
}

void PrimitiveComponent::SetPhysicsAngularVelocityInRadians(const Vec3d& velocity,
                                                            bool addToCurrent) noexcept {
    // weld면 루트 body에 한다(UE GetBodyInstance() 기본 weld — 7.1.23절).
    // weld면 부른 이 컴포넌트 이름으로 weld body 값을 보고 경고한다(9.9.7절).
    if (IsWelded()) {
        WarnInvalidPhysicsOperation("SetPhysicsAngularVelocity", false);
    }

    if (ForwardToWeldRoot([&](PrimitiveComponent& root) noexcept {
            root.SetPhysicsAngularVelocityInRadians(velocity, addToCurrent);
        })) {
        return;
    }

    WarnInvalidPhysicsOperation("SetPhysicsAngularVelocity", false);
    const PhysicsBodyHandle body = ApiBody();
    if (body.IsNull()) {
        return;
    }

    if (PhysicsScene* scene = GetWorld().GetPhysicsScene(); scene != nullptr) {
        scene->SetBodyAngularVelocity(body, velocity, addToCurrent);
    }
}

void PrimitiveComponent::SetPhysicsAngularVelocityInDegrees(const Vec3d& velocity,
                                                            bool addToCurrent) noexcept {
    SetPhysicsAngularVelocityInRadians(DegreesToRadians(velocity), addToCurrent);
}

Vec3d PrimitiveComponent::GetPhysicsAngularVelocityInRadians() const noexcept {
    // weld면 루트 body 값이다(UE GetBodyInstance() 기본 weld — 7.1.23절).
    Vec3d forwarded = Vec3d::Zero();
    if (ForwardToWeldRoot([&](PrimitiveComponent& root) noexcept {
            forwarded = root.GetPhysicsAngularVelocityInRadians();
        })) {
        return forwarded;
    }

    const PhysicsBodyHandle body = ApiBody();
    if (body.IsNull()) {
        return Vec3d::Zero();
    }

    PhysicsScene* scene = GetWorld().GetPhysicsScene();
    auto read = scene != nullptr ? scene->ReadKinematics(body)
                                 : Result<BodyKinematics>::Failure(ErrorCode::StaleHandle);
    return read ? read.Value().angularVelocityRadians : Vec3d::Zero();
}

Vec3d PrimitiveComponent::GetPhysicsAngularVelocityInDegrees() const noexcept {
    return RadiansToDegrees(GetPhysicsAngularVelocityInRadians());
}

void PrimitiveComponent::WakeRigidBody() noexcept {
    // weld면 루트 body에 한다(UE GetBodyInstance() 기본 weld — 7.1.23절).
    if (ForwardToWeldRoot([&](PrimitiveComponent& root) noexcept { root.WakeRigidBody(); })) {
        return;
    }

    const PhysicsBodyHandle body = ApiBody();
    if (body.IsNull()) {
        return;
    }

    if (PhysicsScene* scene = GetWorld().GetPhysicsScene(); scene != nullptr) {
        scene->SetBodyAwake(body, true);
    }
}

void PrimitiveComponent::PutRigidBodyToSleep() noexcept {
    // weld면 루트 body에 한다(UE GetBodyInstance() 기본 weld — 7.1.23절).
    if (ForwardToWeldRoot([&](PrimitiveComponent& root) noexcept { root.PutRigidBodyToSleep(); })) {
        return;
    }

    const PhysicsBodyHandle body = ApiBody();
    if (body.IsNull()) {
        return;
    }

    if (PhysicsScene* scene = GetWorld().GetPhysicsScene(); scene != nullptr) {
        scene->SetBodyAwake(body, false);
    }
}

bool PrimitiveComponent::RigidBodyIsAwake() const noexcept {
    // weld면 루트 body 값이다(UE GetBodyInstance() 기본 weld — 7.1.23절).
    bool forwarded = false;
    if (ForwardToWeldRoot(
            [&](PrimitiveComponent& root) noexcept { forwarded = root.RigidBodyIsAwake(); })) {
        return forwarded;
    }

    if (!ApiSimulating()) {
        return false;
    }

    BodyKinematics kinematics;
    return ReadBodyKinematics(kinematics) && kinematics.awake;
}

void PrimitiveComponent::PushBodySettings(BodySettingsChange change) noexcept {
    const PhysicsBodyHandle body = ApiBody();
    const BodySettings* settings = ApiSettings();
    if (body.IsNull() || settings == nullptr) {
        return;
    }

    if (PhysicsScene* scene = GetWorld().GetPhysicsScene(); scene != nullptr) {
        scene->UpdateBodySettings(body, *settings, change);
    }
}

bool PrimitiveComponent::ReadBodyKinematics(BodyKinematics& out) const noexcept {
    const PhysicsBodyHandle body = ApiBody();
    if (body.IsNull()) {
        return false;
    }

    PhysicsScene* scene = GetWorld().GetPhysicsScene();
    if (scene == nullptr) {
        return false;
    }

    auto read = scene->ReadKinematics(body);
    if (!read) {
        return false;
    }

    out = read.Value();
    return true;
}

void PrimitiveComponent::WarnInvalidBodyValue(const char* property) const noexcept {
    const auto emit = [&]() noexcept {
        Log::Warning(LogWorld,
                     "Primitive component #{Slot} ignored an invalid {Property} value ({Code})",
                     Handle().slot, StringView(property), DiagInvalidBodyValue);
    };
    if (!HasWorld()) {
        emit();
        return;
    }

    LogContextScope context("World", GetWorld().Name());
    emit();
}

float PrimitiveComponent::GetMass() const noexcept {
    // weld면 루트 body 값이다(UE GetBodyInstance() 기본 weld — 7.1.23절).
    float forwarded = 0.0f;
    // weld면 부른 이 컴포넌트 이름으로 weld body 값을 보고 경고한다(9.9.7절).
    if (IsWelded()) {
        WarnInvalidPhysicsOperation("GetMass", true);
    }

    if (ForwardToWeldRoot([&](PrimitiveComponent& root) noexcept {
            forwarded = root.PrimitiveComponent::GetMass();
        })) {
        return forwarded;
    }

    WarnInvalidPhysicsOperation("GetMass", true);
    BodyKinematics kinematics;
    return ReadBodyKinematics(kinematics) ? static_cast<float>(kinematics.mass) : 0.0f;
}

void PrimitiveComponent::SetMassOverrideInKg(float massInKg, bool overrideMass) noexcept {
    // weld면 루트 body에 한다(UE GetBodyInstance() 기본 weld — 7.1.23절).
    // weld면 부른 이 컴포넌트 이름으로 weld body 값을 보고 경고한다(9.9.7절).
    if (IsWelded()) {
        WarnInvalidPhysicsOperation("SetMassOverrideInKg", false);
    }

    if (ForwardToWeldRoot([&](PrimitiveComponent& root) noexcept {
            root.SetMassOverrideInKg(massInKg, overrideMass);
        })) {
        return;
    }

    BodySettings* settings = ApiSettings();
    if (settings == nullptr) {
        return;
    }

    WarnInvalidPhysicsOperation("SetMassOverrideInKg", false);
    if (!math::IsFinite(massInKg)) {
        WarnInvalidBodyValue("massInKgOverride");
        return;
    }

    settings->overrideMass = overrideMass;
    settings->massInKgOverride = massInKg;
    PushBodySettings(BodySettingsChange::Mass);
}

void PrimitiveComponent::SetMassScale(float scale) noexcept {
    // weld면 루트 body에 한다(UE GetBodyInstance() 기본 weld — 7.1.23절).
    // weld면 부른 이 컴포넌트 이름으로 weld body 값을 보고 경고한다(9.9.7절).
    if (IsWelded()) {
        WarnInvalidPhysicsOperation("SetMassScale", false);
    }

    if (ForwardToWeldRoot([&](PrimitiveComponent& root) noexcept { root.SetMassScale(scale); })) {
        return;
    }

    BodySettings* settings = ApiSettings();
    if (settings == nullptr) {
        return;
    }

    WarnInvalidPhysicsOperation("SetMassScale", false);
    if (!math::IsFinite(scale)) {
        WarnInvalidBodyValue("massScale");
        return;
    }

    settings->massScale = scale;
    PushBodySettings(BodySettingsChange::Mass);
}

Vec3d PrimitiveComponent::GetCenterOfMass() const noexcept {
    // weld면 루트 body 값이다(UE GetBodyInstance() 기본 weld — 7.1.23절).
    Vec3d forwarded = Vec3d::Zero();
    if (ForwardToWeldRoot(
            [&](PrimitiveComponent& root) noexcept { forwarded = root.GetCenterOfMass(); })) {
        return forwarded;
    }

    BodyKinematics kinematics;
    return ReadBodyKinematics(kinematics) ? kinematics.centerOfMass : Vec3d::Zero();
}

void PrimitiveComponent::SetCenterOfMass(const Vec3d& offset) noexcept {
    // weld면 루트 body에 한다(UE GetBodyInstance() 기본 weld — 7.1.23절).
    // weld면 부른 이 컴포넌트 이름으로 weld body 값을 보고 경고한다(9.9.7절).
    if (IsWelded()) {
        WarnInvalidPhysicsOperation("SetCenterOfMass", false);
    }

    if (ForwardToWeldRoot(
            [&](PrimitiveComponent& root) noexcept { root.SetCenterOfMass(offset); })) {
        return;
    }

    BodySettings* settings = ApiSettings();
    if (settings == nullptr) {
        return;
    }

    WarnInvalidPhysicsOperation("SetCenterOfMass", false);
    if (!math::IsFinite(offset.x) || !math::IsFinite(offset.y) || !math::IsFinite(offset.z)) {
        WarnInvalidBodyValue("centerOfMassOffset");
        return;
    }

    settings->centerOfMassOffset = offset;
    PushBodySettings(BodySettingsChange::Mass);
}

Vec3d PrimitiveComponent::GetInertiaTensor() const noexcept {
    // weld면 루트 body 값이다(UE GetBodyInstance() 기본 weld — 7.1.23절).
    Vec3d forwarded = Vec3d::Zero();
    if (ForwardToWeldRoot(
            [&](PrimitiveComponent& root) noexcept { forwarded = root.GetInertiaTensor(); })) {
        return forwarded;
    }

    BodyKinematics kinematics;
    return ReadBodyKinematics(kinematics) ? kinematics.inertia : Vec3d::Zero();
}

void PrimitiveComponent::SetPhysicsMaxAngularVelocityInDegrees(float maxDegrees,
                                                               bool addToCurrent) noexcept {
    // weld면 루트 body에 한다(UE GetBodyInstance() 기본 weld — 7.1.23절).
    // weld면 부른 이 컴포넌트 이름으로 weld body 값을 보고 경고한다(9.9.7절).
    if (IsWelded()) {
        WarnInvalidPhysicsOperation("SetPhysicsMaxAngularVelocity", false);
    }

    if (ForwardToWeldRoot([&](PrimitiveComponent& root) noexcept {
            root.SetPhysicsMaxAngularVelocityInDegrees(maxDegrees, addToCurrent);
        })) {
        return;
    }

    BodySettings* settings = ApiSettings();
    if (settings == nullptr) {
        return;
    }

    WarnInvalidPhysicsOperation("SetPhysicsMaxAngularVelocity", false);
    // UE는 physics actor가 있을 때만 지금 값에 더한다(BodyInstance.cpp:3677-3686).
    BodyKinematics kinematics;
    const bool hasBody = ReadBodyKinematics(kinematics);
    const float target =
        addToCurrent && hasBody ? GetPhysicsMaxAngularVelocityInDegrees() + maxDegrees : maxDegrees;
    // Jolt는 음수 상한을 assert한다(MotionProperties::SetMaxAngularVelocity).
    if (!math::IsFinite(target) || target < 0.0f) {
        WarnInvalidBodyValue("maxAngularVelocity");
        return;
    }

    settings->maxAngularVelocity = target;
    settings->overrideMaxAngularVelocity = true;
    PushBodySettings(BodySettingsChange::MaxAngularVelocity);
}

void PrimitiveComponent::SetPhysicsMaxAngularVelocityInRadians(float maxRadians,
                                                               bool addToCurrent) noexcept {
    SetPhysicsMaxAngularVelocityInDegrees(math::RadiansToDegrees(maxRadians), addToCurrent);
}

float PrimitiveComponent::GetPhysicsMaxAngularVelocityInDegrees() const noexcept {
    // weld면 루트 body 값이다(UE GetBodyInstance() 기본 weld — 7.1.23절).
    float forwarded = 0.0f;
    if (ForwardToWeldRoot([&](PrimitiveComponent& root) noexcept {
            forwarded = root.GetPhysicsMaxAngularVelocityInDegrees();
        })) {
        return forwarded;
    }

    const BodySettings* settings = ApiSettings();
    if (settings == nullptr) {
        return 0.0f;
    }

    if (settings->overrideMaxAngularVelocity) {
        return settings->maxAngularVelocity;
    }

    const PhysicsScene* scene = HasWorld() ? GetWorld().GetPhysicsScene() : nullptr;
    return scene != nullptr ? static_cast<float>(scene->DefaultMaxAngularVelocityDegrees())
                            : DefaultMaxAngularVelocityDegrees;
}

float PrimitiveComponent::GetPhysicsMaxAngularVelocityInRadians() const noexcept {
    return math::DegreesToRadians(GetPhysicsMaxAngularVelocityInDegrees());
}

void PrimitiveComponent::SetEnableGravity(bool enable) noexcept {
    // weld면 루트 body에 한다(UE GetBodyInstance() 기본 weld — 7.1.23절).
    if (ForwardToWeldRoot([&](PrimitiveComponent& root) noexcept {
            root.PrimitiveComponent::SetEnableGravity(enable);
        })) {
        return;
    }

    BodySettings* settings = ApiSettings();
    if (settings == nullptr) {
        return;
    }

    // UE는 값이 같으면 아무것도 하지 않는다(깨우지도 않는다 — BodyInstance.cpp:3953).
    if (settings->enableGravity == enable) {
        return;
    }

    settings->enableGravity = enable;
    PushBodySettings(BodySettingsChange::Gravity);
}

void PrimitiveComponent::SetLinearDamping(float damping) noexcept {
    // weld면 루트 body에 한다(UE GetBodyInstance() 기본 weld — 7.1.23절).
    if (ForwardToWeldRoot(
            [&](PrimitiveComponent& root) noexcept { root.SetLinearDamping(damping); })) {
        return;
    }

    BodySettings* settings = ApiSettings();
    if (settings == nullptr) {
        return;
    }

    if (!math::IsFinite(damping) || damping < 0.0f) {
        WarnInvalidBodyValue("linearDamping");
        return;
    }

    settings->linearDamping = damping;
    PushBodySettings(BodySettingsChange::Damping);
}

void PrimitiveComponent::SetAngularDamping(float damping) noexcept {
    // weld면 루트 body에 한다(UE GetBodyInstance() 기본 weld — 7.1.23절).
    if (ForwardToWeldRoot(
            [&](PrimitiveComponent& root) noexcept { root.SetAngularDamping(damping); })) {
        return;
    }

    BodySettings* settings = ApiSettings();
    if (settings == nullptr) {
        return;
    }

    if (!math::IsFinite(damping) || damping < 0.0f) {
        WarnInvalidBodyValue("angularDamping");
        return;
    }

    settings->angularDamping = damping;
    PushBodySettings(BodySettingsChange::Damping);
}

void PrimitiveComponent::SetUseCCD(bool useCcd) noexcept {
    // weld면 루트 body에 한다(UE GetBodyInstance() 기본 weld — 7.1.23절).
    if (ForwardToWeldRoot([&](PrimitiveComponent& root) noexcept { root.SetUseCCD(useCcd); })) {
        return;
    }

    BodySettings* settings = ApiSettings();
    if (settings == nullptr) {
        return;
    }

    if (settings->continuousCollision == useCcd) {
        return;
    }

    settings->continuousCollision = useCcd;
    PushBodySettings(BodySettingsChange::ContinuousCollision);
}

void PrimitiveComponent::SetGyroscopicTorqueEnabled(bool enable) noexcept {
    // weld면 루트 body에 한다(UE GetBodyInstance() 기본 weld — 7.1.23절).
    if (ForwardToWeldRoot(
            [&](PrimitiveComponent& root) noexcept { root.SetGyroscopicTorqueEnabled(enable); })) {
        return;
    }

    BodySettings* settings = ApiSettings();
    if (settings == nullptr) {
        return;
    }

    if (settings->gyroscopicTorque == enable) {
        return;
    }

    settings->gyroscopicTorque = enable;
    PushBodySettings(BodySettingsChange::GyroscopicTorque);
}

void PrimitiveComponent::SetConstraintMode(DofMode mode) noexcept {
    BodySettings* settings = ApiSettings();
    if (settings == nullptr) {
        return;
    }

    if (static_cast<uint8>(mode) > static_cast<uint8>(DofMode::None)) {
        WarnInvalidBodyValue("dofMode");
        return;
    }

    // UE SetDOFLock은 같은 방식이어도 잠금을 다시 만든다(BodyInstance.cpp:849-853).
    settings->dofMode = mode;
    PushBodySettings(BodySettingsChange::DegreesOfFreedom);
}

float PrimitiveComponent::GetMassScale() const noexcept {
    float forwarded = 0.0f;
    if (ForwardToWeldRoot(
            [&](PrimitiveComponent& root) noexcept { forwarded = root.GetMassScale(); })) {
        return forwarded;
    }

    const BodySettings* settings = ApiSettings();
    if (settings == nullptr) {
        return 0.0f;
    }

    return settings->massScale;
}

bool PrimitiveComponent::IsGravityEnabled() const noexcept {
    bool forwarded = false;
    if (ForwardToWeldRoot([&](PrimitiveComponent& root) noexcept {
            forwarded = root.PrimitiveComponent::IsGravityEnabled();
        })) {
        return forwarded;
    }

    const BodySettings* settings = ApiSettings();
    if (settings == nullptr) {
        return false;
    }

    return settings->enableGravity;
}

float PrimitiveComponent::GetLinearDamping() const noexcept {
    float forwarded = 0.0f;
    if (ForwardToWeldRoot(
            [&](PrimitiveComponent& root) noexcept { forwarded = root.GetLinearDamping(); })) {
        return forwarded;
    }

    const BodySettings* settings = ApiSettings();
    if (settings == nullptr) {
        return 0.0f;
    }

    return settings->linearDamping;
}

float PrimitiveComponent::GetAngularDamping() const noexcept {
    float forwarded = 0.0f;
    if (ForwardToWeldRoot(
            [&](PrimitiveComponent& root) noexcept { forwarded = root.GetAngularDamping(); })) {
        return forwarded;
    }

    const BodySettings* settings = ApiSettings();
    if (settings == nullptr) {
        return 0.0f;
    }

    return settings->angularDamping;
}

bool PrimitiveComponent::GetGyroscopicTorqueEnabled() const noexcept {
    bool forwarded = false;
    if (ForwardToWeldRoot([&](PrimitiveComponent& root) noexcept {
            forwarded = root.GetGyroscopicTorqueEnabled();
        })) {
        return forwarded;
    }

    const BodySettings* settings = ApiSettings();
    if (settings == nullptr) {
        return false;
    }

    return settings->gyroscopicTorque;
}

} // namespace rocks

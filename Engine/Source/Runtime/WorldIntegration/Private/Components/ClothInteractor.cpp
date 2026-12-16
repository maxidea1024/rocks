#include <WorldIntegration/Components/ClothInteractor.h>

#include <Base/NumericLimits.h>
#include <Cloth/ClothRuntimeProperties.h>
#include <Cloth/ClothSolver.h>
#include <Core/Math/MathUtility.h>

// 천 하나의 interactor다(Docs/Design/ClothSimulation 13.6.5절 — UE UChaosClothingInteractor).
namespace rocks {

namespace {

// 쌓은 칸 표지다(13.6.5절 표의 칸마다 하나 — 같은 칸은 마지막 값이 이긴다).
namespace cloth_interactor_field {

constexpr uint64 EdgeStiffness = uint64(1) << 0;
constexpr uint64 BendingStiffness = uint64(1) << 1;
constexpr uint64 AreaStiffness = uint64(1) << 2;
constexpr uint64 BucklingRatio = uint64(1) << 3;
constexpr uint64 BucklingStiffness = uint64(1) << 4;
constexpr uint64 TetherStiffness = uint64(1) << 5;
constexpr uint64 TetherScale = uint64(1) << 6;
constexpr uint64 CollisionThickness = uint64(1) << 7;
constexpr uint64 FrictionCoefficient = uint64(1) << 8;
constexpr uint64 UseCcd = uint64(1) << 9;
constexpr uint64 SelfCollisionThickness = uint64(1) << 10;
constexpr uint64 Backstop = uint64(1) << 11;
constexpr uint64 DampingCoefficient = uint64(1) << 12;
constexpr uint64 LocalDampingCoefficient = uint64(1) << 13;
constexpr uint64 Drag = uint64(1) << 14;
constexpr uint64 Lift = uint64(1) << 15;
constexpr uint64 OuterDrag = uint64(1) << 16;
constexpr uint64 OuterLift = uint64(1) << 17;
constexpr uint64 FluidDensity = uint64(1) << 18;
constexpr uint64 WindVelocity = uint64(1) << 19;
constexpr uint64 Pressure = uint64(1) << 20;
constexpr uint64 GravityScale = uint64(1) << 21;
constexpr uint64 UseGravityOverride = uint64(1) << 22;
constexpr uint64 Gravity = uint64(1) << 23;
constexpr uint64 AnimDriveStiffness = uint64(1) << 24;
constexpr uint64 AnimDriveDamping = uint64(1) << 25;
constexpr uint64 LinearVelocityScale = uint64(1) << 26;
constexpr uint64 AngularVelocityScale = uint64(1) << 27;
constexpr uint64 FictitiousAngularScale = uint64(1) << 28;
constexpr uint64 MaxLinearVelocity = uint64(1) << 29;
constexpr uint64 MaxLinearAcceleration = uint64(1) << 30;
constexpr uint64 MaxAngularVelocity = uint64(1) << 31;
constexpr uint64 MaxAngularAcceleration = uint64(1) << 32;

} // namespace cloth_interactor_field

// UE 세계 단위(cm)와 m의 비다(ChaosClothingSimulationInteractor.cpp SetWind WorldScale).
constexpr float ClothInteractorWorldScale = 100.0f;
// 옛 선형 값 명령(Set*Linear)이 쓰는 high 값이다(UE FVector2D(L(x), 1.f)).
constexpr float ClothInteractorLinearHigh = 1.0f;
// SetAnimDriveLinear의 low 값(옛 mask와 맞추는 UE 값)과 감쇠다(UE (0, 1)).
constexpr float ClothInteractorAnimDriveLow = 0.0f;
constexpr ClothWeightedValue ClothInteractorAnimDriveDamping{0.0f, 1.0f};

// UE FVector2D → FVector2f 좁히기다.
ClothWeightedValue ClothInteractorWeighted(const Vec2d& value) noexcept {
    return ClothWeightedValue{static_cast<float>(value.x), static_cast<float>(value.y)};
}

// UE FVector → FVector3f 좁히기다.
Vec3 ClothInteractorVector(const Vec3d& value) noexcept {
    return Vec3(static_cast<float>(value.x), static_cast<float>(value.y),
                static_cast<float>(value.z));
}

bool ClothInteractorFinite(float value) noexcept {
    return math::IsFinite(value);
}

bool ClothInteractorFinite(const ClothWeightedValue& value) noexcept {
    return math::IsFinite(value.low) && math::IsFinite(value.high);
}

bool ClothInteractorFinite(const Vec3& value) noexcept {
    return math::IsFinite(value.x) && math::IsFinite(value.y) && math::IsFinite(value.z);
}

// 모든 인자가 유한한지다(좁힌 뒤 값 — float으로 넘치는 double도 거른다).
template <typename... Values>
bool ClothInteractorAllFinite(const Values&... values) noexcept {
    return (ClothInteractorFinite(values) && ...);
}

// 표지가 서 있고 속성이 있으면 쌓은 값을 쓴다.
template <typename Value>
void ClothInteractorCopy(uint64 fields, uint64 field, bool exists, Value& target,
                         const Value& staged) noexcept {
    if ((fields & field) != 0 && exists) {
        target = staged;
    }
}

} // namespace

Result<void> ClothInteractor::SetMaterialLinear(float edgeStiffness, float bendingStiffness,
                                                float areaStiffness) noexcept {
    if (!ClothInteractorAllFinite(edgeStiffness, bendingStiffness, areaStiffness)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    pending_.edgeStiffness =
        ClothWeightedValue{ClothStiffnessFromLinear(edgeStiffness), ClothInteractorLinearHigh};
    pending_.bendingStiffness =
        ClothWeightedValue{ClothStiffnessFromLinear(bendingStiffness), ClothInteractorLinearHigh};
    pending_.areaStiffness =
        ClothWeightedValue{ClothStiffnessFromLinear(areaStiffness), ClothInteractorLinearHigh};
    pendingFields_ |= cloth_interactor_field::EdgeStiffness |
                      cloth_interactor_field::BendingStiffness |
                      cloth_interactor_field::AreaStiffness;
    return Result<void>::Success();
}

Result<void> ClothInteractor::SetMaterial(const Vec2d& edgeStiffness, const Vec2d& bendingStiffness,
                                          const Vec2d& areaStiffness) noexcept {
    const ClothWeightedValue edge = ClothInteractorWeighted(edgeStiffness);
    const ClothWeightedValue bending = ClothInteractorWeighted(bendingStiffness);
    const ClothWeightedValue area = ClothInteractorWeighted(areaStiffness);
    if (!ClothInteractorAllFinite(edge, bending, area)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    pending_.edgeStiffness = edge;
    pending_.bendingStiffness = bending;
    pending_.areaStiffness = area;
    pendingFields_ |= cloth_interactor_field::EdgeStiffness |
                      cloth_interactor_field::BendingStiffness |
                      cloth_interactor_field::AreaStiffness;
    return Result<void>::Success();
}

Result<void> ClothInteractor::SetMaterialBuckling(const Vec2d& bucklingRatio,
                                                  const Vec2d& bucklingStiffness) noexcept {
    // UE는 비율의 x만 쓴다(TODO: weighted — ChaosClothingSimulationInteractor.cpp).
    const float ratio = static_cast<float>(bucklingRatio.x);
    const ClothWeightedValue stiffness = ClothInteractorWeighted(bucklingStiffness);
    if (!ClothInteractorAllFinite(ratio, stiffness)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    pending_.bucklingRatio = ratio;
    pending_.bucklingStiffness = stiffness;
    pendingFields_ |=
        cloth_interactor_field::BucklingRatio | cloth_interactor_field::BucklingStiffness;
    return Result<void>::Success();
}

Result<void> ClothInteractor::SetLongRangeAttachmentLinear(float tetherStiffness,
                                                           float tetherScale) noexcept {
    if (!ClothInteractorAllFinite(tetherStiffness, tetherScale)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    pending_.tetherStiffness =
        ClothWeightedValue{ClothStiffnessFromLinear(tetherStiffness), ClothInteractorLinearHigh};
    pending_.tetherScale = ClothWeightedValue{tetherScale, tetherScale};
    pendingFields_ |= cloth_interactor_field::TetherStiffness | cloth_interactor_field::TetherScale;
    return Result<void>::Success();
}

Result<void> ClothInteractor::SetLongRangeAttachment(const Vec2d& tetherStiffness,
                                                     const Vec2d& tetherScale) noexcept {
    const ClothWeightedValue stiffness = ClothInteractorWeighted(tetherStiffness);
    const ClothWeightedValue scale = ClothInteractorWeighted(tetherScale);
    if (!ClothInteractorAllFinite(stiffness, scale)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    pending_.tetherStiffness = stiffness;
    pending_.tetherScale = scale;
    pendingFields_ |= cloth_interactor_field::TetherStiffness | cloth_interactor_field::TetherScale;
    return Result<void>::Success();
}

Result<void> ClothInteractor::SetCollision(float collisionThickness, float frictionCoefficient,
                                           bool useCcd, float selfCollisionThickness) noexcept {
    if (!ClothInteractorAllFinite(collisionThickness, frictionCoefficient,
                                  selfCollisionThickness)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    pending_.collisionThickness = collisionThickness;
    pending_.frictionCoefficient = frictionCoefficient;
    pending_.useCcd = useCcd;
    pending_.selfCollisionThickness = selfCollisionThickness;
    pendingFields_ |= cloth_interactor_field::CollisionThickness |
                      cloth_interactor_field::FrictionCoefficient | cloth_interactor_field::UseCcd |
                      cloth_interactor_field::SelfCollisionThickness;
    return Result<void>::Success();
}

void ClothInteractor::SetBackstop(bool enabled) noexcept {
    pending_.backstopEnabled = enabled;
    pendingFields_ |= cloth_interactor_field::Backstop;
}

Result<void> ClothInteractor::SetDamping(float dampingCoefficient,
                                         float localDampingCoefficient) noexcept {
    if (!ClothInteractorAllFinite(dampingCoefficient, localDampingCoefficient)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    pending_.dampingCoefficient = dampingCoefficient;
    pending_.localDampingCoefficient = localDampingCoefficient;
    pendingFields_ |= cloth_interactor_field::DampingCoefficient |
                      cloth_interactor_field::LocalDampingCoefficient;
    return Result<void>::Success();
}

Result<void> ClothInteractor::SetAerodynamics(float dragCoefficient, float liftCoefficient,
                                              const Vec3d& windVelocity) noexcept {
    const Vec3 wind = ClothInteractorVector(windVelocity) / ClothInteractorWorldScale;
    if (!ClothInteractorAllFinite(dragCoefficient, liftCoefficient, wind)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    pending_.drag = ClothWeightedValue{dragCoefficient, dragCoefficient};
    pending_.lift = ClothWeightedValue{liftCoefficient, liftCoefficient};
    pending_.fluidDensity = ClothDefaultFluidDensity;
    pending_.windVelocity = wind;
    pendingFields_ |= cloth_interactor_field::Drag | cloth_interactor_field::Lift |
                      cloth_interactor_field::FluidDensity | cloth_interactor_field::WindVelocity;
    return Result<void>::Success();
}

Result<void> ClothInteractor::SetWind(const Vec2d& drag, const Vec2d& lift, float airDensity,
                                      const Vec3d& windVelocity, const Vec2d& outerDrag,
                                      const Vec2d& outerLift) noexcept {
    const ClothWeightedValue dragValue = ClothInteractorWeighted(drag);
    const ClothWeightedValue liftValue = ClothInteractorWeighted(lift);
    const ClothWeightedValue outerDragValue = ClothInteractorWeighted(outerDrag);
    const ClothWeightedValue outerLiftValue = ClothInteractorWeighted(outerLift);
    // UE AirDensity × FMath::Cube(WorldScale)다(kg/cm³ → kg/m³).
    const float density = airDensity * (ClothInteractorWorldScale * ClothInteractorWorldScale *
                                        ClothInteractorWorldScale);
    const Vec3 wind = ClothInteractorVector(windVelocity) / ClothInteractorWorldScale;
    if (!ClothInteractorAllFinite(dragValue, liftValue, outerDragValue, outerLiftValue, density,
                                  wind)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    pending_.drag = dragValue;
    pending_.outerDrag = outerDragValue;
    pending_.lift = liftValue;
    pending_.outerLift = outerLiftValue;
    pending_.fluidDensity = density;
    pending_.windVelocity = wind;
    pendingFields_ |= cloth_interactor_field::Drag | cloth_interactor_field::OuterDrag |
                      cloth_interactor_field::Lift | cloth_interactor_field::OuterLift |
                      cloth_interactor_field::FluidDensity | cloth_interactor_field::WindVelocity;
    return Result<void>::Success();
}

Result<void> ClothInteractor::SetPressure(const Vec2d& pressure) noexcept {
    const ClothWeightedValue value = ClothInteractorWeighted(pressure);
    if (!ClothInteractorAllFinite(value)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    pending_.pressure = value;
    pendingFields_ |= cloth_interactor_field::Pressure;
    return Result<void>::Success();
}

Result<void> ClothInteractor::SetGravity(float gravityScale, bool overridden,
                                         const Vec3d& gravity) noexcept {
    const Vec3 value = ClothInteractorVector(gravity);
    if (!ClothInteractorAllFinite(gravityScale, value)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    pending_.gravityScale = gravityScale;
    pending_.useGravityOverride = overridden;
    pending_.gravity = value;
    pendingFields_ |= cloth_interactor_field::GravityScale |
                      cloth_interactor_field::UseGravityOverride | cloth_interactor_field::Gravity;
    return Result<void>::Success();
}

Result<void> ClothInteractor::SetAnimDriveLinear(float animDriveStiffness) noexcept {
    if (!ClothInteractorAllFinite(animDriveStiffness)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    pending_.animDriveStiffness = ClothWeightedValue{ClothInteractorAnimDriveLow,
                                                     ClothStiffnessFromLinear(animDriveStiffness)};
    pending_.animDriveDamping = ClothInteractorAnimDriveDamping;
    pendingFields_ |=
        cloth_interactor_field::AnimDriveStiffness | cloth_interactor_field::AnimDriveDamping;
    return Result<void>::Success();
}

Result<void> ClothInteractor::SetAnimDrive(const Vec2d& animDriveStiffness,
                                           const Vec2d& animDriveDamping) noexcept {
    const ClothWeightedValue stiffness = ClothInteractorWeighted(animDriveStiffness);
    const ClothWeightedValue damping = ClothInteractorWeighted(animDriveDamping);
    if (!ClothInteractorAllFinite(stiffness, damping)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    pending_.animDriveStiffness = stiffness;
    pending_.animDriveDamping = damping;
    pendingFields_ |=
        cloth_interactor_field::AnimDriveStiffness | cloth_interactor_field::AnimDriveDamping;
    return Result<void>::Success();
}

Result<void> ClothInteractor::SetVelocityScale(const Vec3d& linearVelocityScale,
                                               float angularVelocityScale,
                                               float fictitiousAngularScale) noexcept {
    const Vec3 linear = ClothInteractorVector(linearVelocityScale);
    if (!ClothInteractorAllFinite(linear, angularVelocityScale, fictitiousAngularScale)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    pending_.linearVelocityScale = linear;
    pending_.angularVelocityScale = angularVelocityScale;
    pending_.fictitiousAngularScale = fictitiousAngularScale;
    pendingFields_ |= cloth_interactor_field::LinearVelocityScale |
                      cloth_interactor_field::AngularVelocityScale |
                      cloth_interactor_field::FictitiousAngularScale;
    return Result<void>::Success();
}

Result<void> ClothInteractor::SetVelocityClamps(
    bool linearVelocityClamping, const Vec3d& maxLinearVelocity, bool linearAccelerationClamping,
    const Vec3d& maxLinearAcceleration, bool angularVelocityClamping, float maxAngularVelocity,
    bool angularAccelerationClamping, float maxAngularAcceleration) noexcept {
    const Vec3 linearVelocity = ClothInteractorVector(maxLinearVelocity);
    const Vec3 linearAcceleration = ClothInteractorVector(maxLinearAcceleration);
    if (!ClothInteractorAllFinite(linearVelocity, linearAcceleration, maxAngularVelocity,
                                  maxAngularAcceleration)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 끈 제한은 UE처럼 float 최댓값이다.
    constexpr float NoClamp = NumericLimits<float>::Max();
    const Vec3 noLinearClamp(NoClamp, NoClamp, NoClamp);
    pending_.maxLinearVelocity = linearVelocityClamping ? linearVelocity : noLinearClamp;
    pending_.maxLinearAcceleration =
        linearAccelerationClamping ? linearAcceleration : noLinearClamp;
    pending_.maxAngularVelocity = angularVelocityClamping ? maxAngularVelocity : NoClamp;
    pending_.maxAngularAcceleration =
        angularAccelerationClamping ? maxAngularAcceleration : NoClamp;
    pendingFields_ |=
        cloth_interactor_field::MaxLinearVelocity | cloth_interactor_field::MaxLinearAcceleration |
        cloth_interactor_field::MaxAngularVelocity | cloth_interactor_field::MaxAngularAcceleration;
    return Result<void>::Success();
}

void ClothInteractor::ResetAndTeleport(bool reset, bool teleport) noexcept {
    resetPending_ = resetPending_ || reset;
    teleportPending_ = teleportPending_ || teleport;
}

Result<void> ClothInteractor::Apply(ClothSolver& solver, const ClothConfig& dataConfig) noexcept {
    // 명령은 하든 못 하든 비운다(UE Commands.Reset·ConfigCommands.Reset).
    const uint64 fields = pendingFields_;
    const bool reset = resetPending_;
    const bool teleport = teleportPending_;
    pendingFields_ = 0;
    resetPending_ = false;
    teleportPending_ = false;
    // 명령(reset·teleport)을 설정 값보다 먼저 한다(UE Sync).
    if (reset) {
        if (auto done = solver.ResetCloth(cloth_); !done) {
            return done;
        }
    }

    if (teleport) {
        if (auto done = solver.TeleportCloth(cloth_); !done) {
            return done;
        }
    }

    if (fields == 0) {
        return Result<void>::Success();
    }

    auto current = solver.RuntimeSettings(cloth_);
    if (!current) {
        return Result<void>::Failure(current.Error());
    }

    namespace field = cloth_interactor_field;
    ClothRuntimeSettings settings = current.Value();
    const ClothRuntimeProperties has = MakeClothRuntimeProperties(dataConfig);
    ClothInteractorCopy(fields, field::EdgeStiffness, has.edgeSpring, settings.edgeStiffness,
                        pending_.edgeStiffness);
    // SetMaterial 굽힘은 spring 속성만 쓴다(UE BendingSpringStiffnessName).
    ClothInteractorCopy(fields, field::BendingStiffness, has.bendingSpring,
                        settings.bendingStiffness, pending_.bendingStiffness);
    ClothInteractorCopy(fields, field::AreaStiffness, has.areaSpring, settings.areaStiffness,
                        pending_.areaStiffness);
    ClothInteractorCopy(fields, field::BucklingRatio, has.bendingElement, settings.bucklingRatio,
                        pending_.bucklingRatio);
    ClothInteractorCopy(fields, field::BucklingStiffness, has.bendingElement,
                        settings.bucklingStiffness, pending_.bucklingStiffness);
    ClothInteractorCopy(fields, field::TetherStiffness, has.tether, settings.tetherStiffness,
                        pending_.tetherStiffness);
    ClothInteractorCopy(fields, field::TetherScale, has.tether, settings.tetherScale,
                        pending_.tetherScale);
    ClothInteractorCopy(fields, field::CollisionThickness, true, settings.collisionThickness,
                        pending_.collisionThickness);
    ClothInteractorCopy(fields, field::FrictionCoefficient, true, settings.frictionCoefficient,
                        pending_.frictionCoefficient);
    ClothInteractorCopy(fields, field::UseCcd, true, settings.useCcd, pending_.useCcd);
    ClothInteractorCopy(fields, field::SelfCollisionThickness, true,
                        settings.selfCollisionThickness, pending_.selfCollisionThickness);
    ClothInteractorCopy(fields, field::Backstop, true, settings.backstopEnabled,
                        pending_.backstopEnabled);
    ClothInteractorCopy(fields, field::DampingCoefficient, true, settings.dampingCoefficient,
                        pending_.dampingCoefficient);
    ClothInteractorCopy(fields, field::LocalDampingCoefficient, true,
                        settings.localDampingCoefficient, pending_.localDampingCoefficient);
    ClothInteractorCopy(fields, field::Drag, true, settings.drag, pending_.drag);
    ClothInteractorCopy(fields, field::Lift, true, settings.lift, pending_.lift);
    ClothInteractorCopy(fields, field::OuterDrag, has.outerDrag, settings.outerDrag,
                        pending_.outerDrag);
    ClothInteractorCopy(fields, field::OuterLift, has.outerLift, settings.outerLift,
                        pending_.outerLift);
    ClothInteractorCopy(fields, field::FluidDensity, true, settings.fluidDensity,
                        pending_.fluidDensity);
    ClothInteractorCopy(fields, field::WindVelocity, true, settings.windVelocity,
                        pending_.windVelocity);
    ClothInteractorCopy(fields, field::Pressure, true, settings.pressure, pending_.pressure);
    ClothInteractorCopy(fields, field::GravityScale, true, settings.gravityScale,
                        pending_.gravityScale);
    ClothInteractorCopy(fields, field::UseGravityOverride, true, settings.useGravityOverride,
                        pending_.useGravityOverride);
    ClothInteractorCopy(fields, field::Gravity, true, settings.gravity, pending_.gravity);
    ClothInteractorCopy(fields, field::AnimDriveStiffness, has.animDrive,
                        settings.animDriveStiffness, pending_.animDriveStiffness);
    ClothInteractorCopy(fields, field::AnimDriveDamping, has.animDrive, settings.animDriveDamping,
                        pending_.animDriveDamping);
    ClothInteractorCopy(fields, field::LinearVelocityScale, true, settings.linearVelocityScale,
                        pending_.linearVelocityScale);
    ClothInteractorCopy(fields, field::AngularVelocityScale, true, settings.angularVelocityScale,
                        pending_.angularVelocityScale);
    ClothInteractorCopy(fields, field::FictitiousAngularScale, true,
                        settings.fictitiousAngularScale, pending_.fictitiousAngularScale);
    ClothInteractorCopy(fields, field::MaxLinearVelocity, true, settings.maxLinearVelocity,
                        pending_.maxLinearVelocity);
    ClothInteractorCopy(fields, field::MaxLinearAcceleration, true, settings.maxLinearAcceleration,
                        pending_.maxLinearAcceleration);
    ClothInteractorCopy(fields, field::MaxAngularVelocity, true, settings.maxAngularVelocity,
                        pending_.maxAngularVelocity);
    ClothInteractorCopy(fields, field::MaxAngularAcceleration, true,
                        settings.maxAngularAcceleration, pending_.maxAngularAcceleration);
    return solver.SetRuntimeSettings(cloth_, settings);
}

} // namespace rocks

#include <Cloth/ClothRuntimeProperties.h>
#include <Cloth/ClothRuntimeSettings.h>
#include <Cloth/ClothSolver.h>

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>

#include "ClothSolverInternal.h"

// ClothSolver의 실행 중 설정·반복 설정·천 reset·다시 더하기다(Docs/Design/ClothSimulation 13.6.1–
// 13.6.3절 — UE interactor가 쓰는 설정 속성과 FClothingSimulationSolver::RefreshCloths).
namespace rocks {

namespace {

// UE 옛 선형 강성 변환의 log 밑이다(1e3).
constexpr float ClothLinearStiffnessBase = 1000.0f;

bool ClothRuntimeFinite(const ClothWeightedValue& value) noexcept {
    return math::IsFinite(value.low) && math::IsFinite(value.high);
}

bool ClothRuntimeFinite(const Vec3& value) noexcept {
    return math::IsFinite(value.x) && math::IsFinite(value.y) && math::IsFinite(value.z);
}

bool ClothRuntimeSettingsFinite(const ClothRuntimeSettings& settings) noexcept {
    return ClothRuntimeFinite(settings.edgeStiffness) &&
           ClothRuntimeFinite(settings.bendingStiffness) &&
           ClothRuntimeFinite(settings.areaStiffness) && math::IsFinite(settings.bucklingRatio) &&
           ClothRuntimeFinite(settings.bucklingStiffness) &&
           ClothRuntimeFinite(settings.tetherStiffness) &&
           ClothRuntimeFinite(settings.tetherScale) &&
           ClothRuntimeFinite(settings.animDriveStiffness) &&
           ClothRuntimeFinite(settings.animDriveDamping) &&
           math::IsFinite(settings.collisionThickness) &&
           math::IsFinite(settings.frictionCoefficient) &&
           math::IsFinite(settings.selfCollisionThickness) &&
           math::IsFinite(settings.dampingCoefficient) &&
           math::IsFinite(settings.localDampingCoefficient) && ClothRuntimeFinite(settings.drag) &&
           ClothRuntimeFinite(settings.lift) && ClothRuntimeFinite(settings.outerDrag) &&
           ClothRuntimeFinite(settings.outerLift) && math::IsFinite(settings.fluidDensity) &&
           ClothRuntimeFinite(settings.windVelocity) && ClothRuntimeFinite(settings.pressure) &&
           math::IsFinite(settings.gravityScale) && ClothRuntimeFinite(settings.gravity) &&
           ClothRuntimeFinite(settings.linearVelocityScale) &&
           math::IsFinite(settings.angularVelocityScale) &&
           math::IsFinite(settings.fictitiousAngularScale) &&
           ClothRuntimeFinite(settings.maxLinearVelocity) &&
           ClothRuntimeFinite(settings.maxLinearAcceleration) &&
           math::IsFinite(settings.maxAngularVelocity) &&
           math::IsFinite(settings.maxAngularAcceleration);
}

// 천 칸에 실행 중 설정을 쓴다. 제한은 켬 + 값으로 쓴다(꺼짐은 float 최댓값이라 결과가 같다).
void WriteClothRuntimeSettings(ClothSolverCloth& cloth,
                               const ClothRuntimeSettings& settings) noexcept {
    ClothConfig& config = cloth.config;
    config.edgeStiffnessWeighted = settings.edgeStiffness;
    config.bendingStiffnessWeighted = settings.bendingStiffness;
    config.areaStiffnessWeighted = settings.areaStiffness;
    config.bucklingRatio = settings.bucklingRatio;
    config.bucklingStiffnessWeighted = settings.bucklingStiffness;
    config.tetherStiffness = settings.tetherStiffness;
    config.tetherScale = settings.tetherScale;
    config.animDriveStiffness = settings.animDriveStiffness;
    config.animDriveDamping = settings.animDriveDamping;
    config.collisionThickness = settings.collisionThickness;
    config.frictionCoefficient = settings.frictionCoefficient;
    config.useCcd = settings.useCcd;
    config.selfCollisionThickness = settings.selfCollisionThickness;
    config.dampingCoefficient = settings.dampingCoefficient;
    config.localDampingCoefficient = settings.localDampingCoefficient;
    config.drag = settings.drag;
    config.lift = settings.lift;
    config.outerDrag = settings.outerDrag;
    config.outerLift = settings.outerLift;
    config.pressure = settings.pressure;
    config.gravityScale = settings.gravityScale;
    config.useGravityOverride = settings.useGravityOverride;
    config.gravity = settings.gravity;
    config.linearVelocityScale = settings.linearVelocityScale;
    config.angularVelocityScale = settings.angularVelocityScale;
    config.fictitiousAngularScale = settings.fictitiousAngularScale;
    config.enableLinearVelocityClamping = true;
    config.maxLinearVelocity = settings.maxLinearVelocity;
    config.enableLinearAccelerationClamping = true;
    config.maxLinearAcceleration = settings.maxLinearAcceleration;
    config.enableAngularVelocityClamping = true;
    config.maxAngularVelocity = settings.maxAngularVelocity;
    config.enableAngularAccelerationClamping = true;
    config.maxAngularAcceleration = settings.maxAngularAcceleration;
    cloth.fluidDensity = settings.fluidDensity;
    cloth.windVelocity = settings.windVelocity;
    cloth.backstopEnabled = settings.backstopEnabled;
}

} // namespace

ClothRuntimeSettings MakeClothRuntimeSettings(const ClothConfig& config) noexcept {
    ClothRuntimeSettings settings;
    settings.edgeStiffness = config.edgeStiffnessWeighted;
    settings.bendingStiffness = config.bendingStiffnessWeighted;
    settings.areaStiffness = config.areaStiffnessWeighted;
    settings.bucklingRatio = config.bucklingRatio;
    settings.bucklingStiffness = config.bucklingStiffnessWeighted;
    settings.tetherStiffness = config.tetherStiffness;
    settings.tetherScale = config.tetherScale;
    settings.animDriveStiffness = config.animDriveStiffness;
    settings.animDriveDamping = config.animDriveDamping;
    settings.collisionThickness = config.collisionThickness;
    settings.frictionCoefficient = config.frictionCoefficient;
    settings.useCcd = config.useCcd;
    settings.selfCollisionThickness = config.selfCollisionThickness;
    settings.backstopEnabled = true;
    settings.dampingCoefficient = config.dampingCoefficient;
    settings.localDampingCoefficient = config.localDampingCoefficient;
    settings.drag = config.drag;
    settings.lift = config.lift;
    settings.outerDrag = config.outerDrag;
    settings.outerLift = config.outerLift;
    settings.fluidDensity = ClothDefaultFluidDensity;
    settings.windVelocity = Vec3(0.0f, 0.0f, 0.0f);
    settings.pressure = config.pressure;
    settings.gravityScale = config.gravityScale;
    settings.useGravityOverride = config.useGravityOverride;
    settings.gravity = config.gravity;
    settings.linearVelocityScale = config.linearVelocityScale;
    settings.angularVelocityScale = config.angularVelocityScale;
    settings.fictitiousAngularScale = config.fictitiousAngularScale;
    const bool linearVelocityClamped = config.enableLinearVelocityClamping;
    const bool linearAccelerationClamped = config.enableLinearAccelerationClamping;
    settings.maxLinearVelocity =
        Vec3(cloth_solver::ClothLimitValue(linearVelocityClamped, config.maxLinearVelocity.x),
             cloth_solver::ClothLimitValue(linearVelocityClamped, config.maxLinearVelocity.y),
             cloth_solver::ClothLimitValue(linearVelocityClamped, config.maxLinearVelocity.z));
    settings.maxLinearAcceleration = Vec3(
        cloth_solver::ClothLimitValue(linearAccelerationClamped, config.maxLinearAcceleration.x),
        cloth_solver::ClothLimitValue(linearAccelerationClamped, config.maxLinearAcceleration.y),
        cloth_solver::ClothLimitValue(linearAccelerationClamped, config.maxLinearAcceleration.z));
    settings.maxAngularVelocity = cloth_solver::ClothLimitValue(
        config.enableAngularVelocityClamping, config.maxAngularVelocity);
    settings.maxAngularAcceleration = cloth_solver::ClothLimitValue(
        config.enableAngularAccelerationClamping, config.maxAngularAcceleration);
    return settings;
}

float ClothStiffnessFromLinear(float linear) noexcept {
    // UE InvStiffnessLogBase = 1.f /
    // FMath::Loge(1.e3f)다(ChaosClothingSimulationInteractor.cpp:24).
    const float inverseLogBase = 1.0f / cloth_solver::ClothLoge(ClothLinearStiffnessBase);
    return cloth_solver::ClothClamp(cloth_solver::ClothLoge(linear) * inverseLogBase + 1.0f, 0.0f,
                                    1.0f);
}

ClothRuntimeProperties MakeClothRuntimeProperties(const ClothConfig& config) noexcept {
    // 구속 만들기(ClothSolverConstraints.cpp·ClothSolverAttach.cpp)와 같은 켜짐 규칙이다.
    using cloth_solver::ClothWeightedEnabled;
    const bool bending = ClothWeightedEnabled(config.bendingStiffnessWeighted);
    const bool buckling = ClothWeightedEnabled(config.bucklingStiffnessWeighted);
    ClothRuntimeProperties properties;
    properties.edgeSpring = ClothWeightedEnabled(config.edgeStiffnessWeighted);
    properties.bendingSpring = !config.useBendingElements && bending;
    properties.bendingElement = config.useBendingElements && (bending || buckling);
    properties.areaSpring = ClothWeightedEnabled(config.areaStiffnessWeighted);
    properties.tether = ClothWeightedEnabled(config.tetherStiffness);
    properties.animDrive = ClothWeightedEnabled(config.animDriveStiffness);
    properties.outerDrag = config.enableOuterDrag;
    properties.outerLift = config.enableOuterLift;
    return properties;
}

Result<ClothRuntimeSettings> ClothSolver::RuntimeSettings(uint32 cloth) const noexcept {
    if (!state_ || cloth >= state_->cloths.Size()) {
        return Result<ClothRuntimeSettings>::Failure(ErrorCode::InvalidArgument);
    }

    const ClothSolverCloth& target = state_->cloths[cloth];
    ClothRuntimeSettings settings = MakeClothRuntimeSettings(target.config);
    settings.fluidDensity = target.fluidDensity;
    settings.windVelocity = target.windVelocity;
    settings.backstopEnabled = target.backstopEnabled;
    return Result<ClothRuntimeSettings>::Success(settings);
}

Result<void> ClothSolver::SetRuntimeSettings(uint32 cloth,
                                             const ClothRuntimeSettings& settings) noexcept {
    if (!state_ || cloth >= state_->cloths.Size() || !ClothRuntimeSettingsFinite(settings)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    WriteClothRuntimeSettings(state_->cloths[cloth], settings);
    return Result<void>::Success();
}

ClothSolverIterations ClothSolver::Iterations() const noexcept {
    ClothSolverIterations iterations;
    if (state_) {
        iterations.iterationCount = state_->sharedConfig.iterationCount;
        iterations.maxIterationCount = state_->sharedConfig.maxIterationCount;
        iterations.subdivisionCount = state_->sharedConfig.subdivisionCount;
    }

    return iterations;
}

void ClothSolver::SetIterations(const ClothSolverIterations& iterations) noexcept {
    // 천이 없는 solver는 첫 AddCloth가 데이터 공유 설정으로 정하므로 둘 곳이 없다.
    if (!state_ || state_->cloths.Size() == 0) {
        return;
    }

    state_->sharedConfig.iterationCount = iterations.iterationCount;
    state_->sharedConfig.maxIterationCount = iterations.maxIterationCount;
    state_->sharedConfig.subdivisionCount = iterations.subdivisionCount;
}

Result<void> ClothSolver::ResetCloth(uint32 cloth) noexcept {
    if (!state_ || cloth >= state_->cloths.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    state_->cloths[cloth].needsReset = true;
    return Result<void>::Success();
}

Result<void> ClothSolver::TeleportCloth(uint32 cloth) noexcept {
    if (!state_ || cloth >= state_->cloths.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    state_->cloths[cloth].needsTeleport = true;
    return Result<void>::Success();
}

Result<void> ClothSolver::RebuildCloths(const ClothSolverFrame& frame,
                                        Span<const ClothCollisionData* const> collisions) noexcept {
    const usize count = state_ ? state_->cloths.Size() : 0;
    if (collisions.Size() != count) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (count == 0) {
        return Result<void>::Success();
    }

    const ClothSolverState& previous = *state_;
    // UE RefreshCloths는 solver 지역 공간을 건드리지 않는다. frame의 원점·배율 대신 지금 값으로
    // 다시 더한다.
    ClothSolverFrame rebuildFrame = frame;
    rebuildFrame.solverOrigin = previous.solverOrigin;
    rebuildFrame.solverScale = previous.solverScale;
    for (const ClothSolverCloth& cloth : previous.cloths) {
        if (auto valid = cloth_solver::ValidateClothAdd(*cloth.data, rebuildFrame); !valid) {
            return valid;
        }
    }

    // 새 상태에 다시 더한 뒤 바꿔 끼운다(실패하면 solver는 그대로다 — CXD48).
    auto created = UniquePtr<ClothSolverState>::TryMake(*allocator_, *allocator_);
    if (!created) {
        return Result<void>::Failure(created.Error());
    }

    ClothSolverState& next = *created.Value();
    for (usize index = 0; index < count; ++index) {
        const ClothSolverCloth& cloth = previous.cloths[index];
        if (auto added = cloth_solver::AddClothToState(next, *allocator_, *cloth.data, rebuildFrame,
                                                       collisions[index], &cloth);
            !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    // solver 단위 상태는 그대로다(13.6.3절 2). ClothSolverState에 이어야 할 칸을 더하면 여기와
    // ClothRuntime_Rebuild 시험에 함께 더한다. 외부 형상·작업 배열·CCD 결과는 잇지 않는다(다음
    // Update 자리가 다시 채운다 — UE ResetCollisionParticles).
    next.solverOrigin = previous.solverOrigin;
    next.solverScale = previous.solverScale;
    next.oldSolverOrigin = previous.oldSolverOrigin;
    next.componentRotation = previous.componentRotation;
    next.deltaTime = previous.deltaTime;
    next.velocityScale = previous.velocityScale;
    next.windVelocity = previous.windVelocity;
    next.windAdaptation = previous.windAdaptation;
    next.pointBasedWindDisablesAerodynamics = previous.pointBasedWindDisablesAerodynamics;
    next.triangleIntersectionMaxDelta = previous.triangleIntersectionMaxDelta;
    next.evolutionTime = previous.evolutionTime;
    next.time = previous.time;
    next.simulated = previous.simulated;
    next.sharedConfig = previous.sharedConfig;
    next.lastIterationCount = previous.lastIterationCount;
    next.lastSubstepCount = previous.lastSubstepCount;
    state_ = Move(created.Value());
    return Result<void>::Success();
}

uint32 ClothSolver::KinematicParticleCount(uint32 cloth, int32 lod) const noexcept {
    if (!state_ || cloth >= state_->cloths.Size() || lod < 0 ||
        static_cast<usize>(lod) >= state_->cloths[cloth].lods.Size()) {
        return 0;
    }

    return state_->cloths[cloth].lods[static_cast<usize>(lod)].kinematicCount;
}

uint32 ClothSolver::DynamicParticleCount(uint32 cloth, int32 lod) const noexcept {
    if (!state_ || cloth >= state_->cloths.Size() || lod < 0 ||
        static_cast<usize>(lod) >= state_->cloths[cloth].lods.Size()) {
        return 0;
    }

    const ClothSolverLod& target = state_->cloths[cloth].lods[static_cast<usize>(lod)];
    return target.count - target.kinematicCount;
}

} // namespace rocks

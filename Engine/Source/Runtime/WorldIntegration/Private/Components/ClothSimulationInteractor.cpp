#include <WorldIntegration/Components/ClothSimulationInteractor.h>

#include <Cloth/ClothSolver.h>
#include <Core/Math/MathUtility.h>

// 컴포넌트 천 시뮬레이션 interactor다(Docs/Design/ClothSimulation 13.6.6절 — UE
// UChaosClothingSimulationInteractor).
namespace rocks {

namespace {

// 쌓은 반복 설정 칸 표지다.
constexpr uint32 ClothSimulationIterationField = 1u << 0;
constexpr uint32 ClothSimulationMaxIterationField = 1u << 1;
constexpr uint32 ClothSimulationSubstepField = 1u << 2;

} // namespace

ClothSimulationInteractor::ClothSimulationInteractor(Allocator& allocator) noexcept
    : cloths_(allocator) {
}

void ClothSimulationInteractor::PhysicsAssetUpdated() noexcept {
    physicsAssetUpdated_ = true;
}

void ClothSimulationInteractor::ClothConfigUpdated() noexcept {
    clothConfigUpdated_ = true;
}

Result<void> ClothSimulationInteractor::SetAnimDriveSpringStiffness(float stiffness) noexcept {
    if (!math::IsFinite(stiffness)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (ClothInteractor& cloth : cloths_) {
        // 유한한 값이라 실패하지 않는다.
        (void)cloth.SetAnimDriveLinear(stiffness);
    }

    return Result<void>::Success();
}

Result<void> ClothSimulationInteractor::EnableGravityOverride(const Vec3d& gravity) noexcept {
    // UE FVector → FVector3f(Solver SetGravity)다.
    const Vec3 value(static_cast<float>(gravity.x), static_cast<float>(gravity.y),
                     static_cast<float>(gravity.z));
    if (!math::IsFinite(value.x) || !math::IsFinite(value.y) || !math::IsFinite(value.z)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    gravityOverrideCommand_ = true;
    gravityOverrideEnabled_ = true;
    gravityOverride_ = value;
    return Result<void>::Success();
}

void ClothSimulationInteractor::DisableGravityOverride() noexcept {
    gravityOverrideCommand_ = true;
    gravityOverrideEnabled_ = false;
}

void ClothSimulationInteractor::SetNumIterations(int32 iterationCount) noexcept {
    pendingIterations_.iterationCount = iterationCount;
    pendingIterationFields_ |= ClothSimulationIterationField;
}

void ClothSimulationInteractor::SetMaxNumIterations(int32 maxIterationCount) noexcept {
    pendingIterations_.maxIterationCount = maxIterationCount;
    pendingIterationFields_ |= ClothSimulationMaxIterationField;
}

void ClothSimulationInteractor::SetNumSubsteps(int32 subdivisionCount) noexcept {
    pendingIterations_.subdivisionCount = subdivisionCount;
    pendingIterationFields_ |= ClothSimulationSubstepField;
}

ClothInteractor* ClothSimulationInteractor::GetClothingInteractor(Name clothingDataName) noexcept {
    // 뒤에서 찾는다: 같은 이름이면 마지막 천이다(UE ClothingInteractors.Emplace가 덮는다).
    for (usize index = cloths_.Size(); index > 0; --index) {
        if (cloths_[index - 1].ClothingDataName() == clothingDataName) {
            return &cloths_[index - 1];
        }
    }

    return nullptr;
}

void ClothSimulationInteractor::ApplyIterations(ClothSolver& solver) noexcept {
    const uint32 fields = pendingIterationFields_;
    pendingIterationFields_ = 0;
    if (fields == 0) {
        return;
    }

    ClothSolverIterations iterations = solver.Iterations();
    if ((fields & ClothSimulationIterationField) != 0) {
        iterations.iterationCount = pendingIterations_.iterationCount;
    }

    if ((fields & ClothSimulationMaxIterationField) != 0) {
        iterations.maxIterationCount = pendingIterations_.maxIterationCount;
    }

    if ((fields & ClothSimulationSubstepField) != 0) {
        iterations.subdivisionCount = pendingIterations_.subdivisionCount;
    }

    solver.SetIterations(iterations);
}

} // namespace rocks

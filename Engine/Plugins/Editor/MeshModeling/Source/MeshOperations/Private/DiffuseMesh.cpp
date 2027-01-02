#include "ImplicitMeshSolve.h"

#include <Core/Math/MathUtility.h>
#include <DynamicMesh/DynamicMesh.h>
#include <MeshOperations/DiffuseMesh.h>
#include <MeshOperations/MeshOperationStop.h>

namespace rocks {

Result<void> DiffuseMesh(DynamicMesh& mesh, const MeshDiffusionSettings& settings,
                         const MeshOperationStop& stop) noexcept {
    if (!(settings.strength >= 0.0 && settings.strength <= 1.0) ||
        settings.steps > MeshDiffusionSettings::MaxSteps) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 걸음 하나는 (I + t LᵀL)x' = x다. t로 나누면 지금 자리를 1/√t로 붙든 것과 같다.
    const double pull = 1.0 / math::Sqrt(settings.strength);
    if (settings.steps == 0 || !math::IsFinite(pull * pull)) {
        return Result<void>::Success();
    }

    ImplicitMeshSolve solve(mesh);
    if (auto prepared = solve.Prepare(settings.preserveUvs ? MeshLaplacianWeights::ClampedCotangent
                                                           : MeshLaplacianWeights::MeanValue);
        !prepared) {
        return prepared;
    }

    for (uint32 row = 0; row < solve.Laplacian().RowCount(); ++row) {
        solve.Pull(row, Vec3d(), pull);
    }

    auto factored = solve.Factor(stop);
    if (!factored || !factored.Value()) {
        return factored ? Result<void>::Success() : Result<void>::Failure(factored.Error());
    }

    for (uint32 step = 0; step < settings.steps; ++step) {
        if (stop.IsRequested()) {
            return Result<void>::Success();
        }

        solve.Move(true);
    }

    return solve.Finish();
}

} // namespace rocks

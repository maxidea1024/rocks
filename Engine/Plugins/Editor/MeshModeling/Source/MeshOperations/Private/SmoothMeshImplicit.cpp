#include "ImplicitMeshSolve.h"
#include "MeshVertexMath.h"

#include <Core/Math/MathUtility.h>
#include <DynamicMesh/DynamicMesh.h>
#include <MeshOperations/SmoothMeshImplicit.h>

namespace rocks {

namespace {

// 이보다 약하면 아무것도 하지 않는다.
constexpr double WeakestPower = 0.0001;
// 세기가 0인 정점을 붙드는 무게다.
constexpr double FixedPull = 999999.0;
constexpr double ZeroPower = 1.0e-6;

} // namespace

Result<void> SmoothMeshImplicit(DynamicMesh& mesh, const MeshImplicitSmoothSettings& settings,
                                const MeshOperationStop& stop) noexcept {
    if (!(settings.smoothness >= 0.0 &&
          settings.smoothness <= MeshImplicitSmoothSettings::MaxSmoothness) ||
        !(settings.volumeCorrection >= 0.0 &&
          settings.volumeCorrection <= MeshImplicitSmoothSettings::MaxVolumeCorrection) ||
        !math::IsFinite(settings.weights.minimum)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const double power = ImplicitMeshSolve::Power(mesh, settings.smoothness);
    if (power < WeakestPower) {
        return Result<void>::Success();
    }

    ImplicitMeshSolve solve(mesh);
    if (auto prepared = solve.Prepare(settings.preserveUvs ? MeshLaplacianWeights::ClampedCotangent
                                                           : MeshLaplacianWeights::Uniform);
        !prepared) {
        return prepared;
    }

    const MeshLaplacian& laplacian = solve.Laplacian();
    const double push = settings.volumeCorrection * laplacian.Unit();
    for (uint32 row = 0; row < laplacian.RowCount(); ++row) {
        const uint32 vertex = laplacian.VertexOf(row);
        const double own = mesh_vertex_math::Weighted(mesh, settings.weights, vertex,
                                                      power * settings.weights.minimum, power);
        solve.Pull(row, solve.Normals()[vertex] * push, own < ZeroPower ? FixedPull : 1.0 / own);
    }

    auto factored = solve.Factor(stop);
    if (!factored || !factored.Value()) {
        return factored ? Result<void>::Success() : Result<void>::Failure(factored.Error());
    }

    solve.Move(true);
    return solve.Finish();
}

} // namespace rocks

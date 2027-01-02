#include "ImplicitMeshSolve.h"
#include "MeshVertexMath.h"

#include <Core/Math/MathUtility.h>
#include <DynamicMesh/DynamicMesh.h>
#include <MeshOperations/OffsetMeshImplicit.h>

namespace rocks {

namespace {

// 민 자리에 붙드는 세기다(UE의 식).
constexpr double WeakestPull = 0.001;
constexpr double PullPerPower = 1.0 / 100.0;

} // namespace

Result<void> OffsetMeshImplicit(DynamicMesh& mesh, const MeshImplicitOffsetSettings& settings,
                                const MeshOperationStop& stop) noexcept {
    if (!math::IsFinite(settings.distance) || !math::IsFinite(settings.weights.minimum) ||
        !(settings.smoothness >= 0.0 &&
          settings.smoothness <= MeshImplicitOffsetSettings::MaxSmoothness)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ImplicitMeshSolve solve(mesh);
    if (auto prepared = solve.Prepare(settings.preserveUvs ? MeshLaplacianWeights::ClampedCotangent
                                                           : MeshLaplacianWeights::Uniform);
        !prepared) {
        return prepared;
    }

    const double pull =
        math::Max(ImplicitMeshSolve::Power(mesh, settings.smoothness), WeakestPull) * PullPerPower;
    const double farthest = math::Abs(settings.distance);
    const double nearest = math::Min(math::Abs(settings.weights.minimum), farthest);
    for (uint32 row = 0; row < solve.Laplacian().RowCount(); ++row) {
        const uint32 vertex = solve.Laplacian().VertexOf(row);
        const double distance =
            mesh_vertex_math::Weighted(mesh, settings.weights, vertex, nearest, farthest);
        solve.Pull(row, solve.Normals()[vertex] * (settings.distance < 0.0 ? -distance : distance),
                   pull);
    }

    auto factored = solve.Factor(stop);
    if (!factored || !factored.Value()) {
        return factored ? Result<void>::Success() : Result<void>::Failure(factored.Error());
    }

    solve.Move(false);
    return solve.Finish();
}

} // namespace rocks

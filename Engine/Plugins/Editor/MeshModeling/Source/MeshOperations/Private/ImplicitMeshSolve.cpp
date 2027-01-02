#include "ImplicitMeshSolve.h"

#include "MeshVertexMath.h"

#include <DynamicMesh/DynamicMesh.h>

namespace rocks {

ImplicitMeshSolve::ImplicitMeshSolve(DynamicMesh& mesh) noexcept
    : mesh_(mesh), solver_(mesh.GetAllocator()), positions_(mesh.GetAllocator()),
      normals_(mesh.GetAllocator()), forces_(mesh.GetAllocator()), pulls_(mesh.GetAllocator()) {
}

double ImplicitMeshSolve::Power(const DynamicMesh& mesh, double smoothness) noexcept {
    return smoothness * smoothness / 50.0 * static_cast<double>(mesh.VertexCount());
}

Result<void> ImplicitMeshSolve::Prepare(MeshLaplacianWeights weights) noexcept {
    if (auto read = mesh_vertex_math::ReadPositions(mesh_, positions_); !read) {
        return read;
    }

    if (auto sized = normals_.TryResize(mesh_.VertexIdLimit()); !sized) {
        return sized;
    }

    mesh_vertex_math::ComputeNormals(mesh_, positions_.View(), normals_.View());
    if (auto prepared = solver_.Prepare(mesh_, weights); !prepared) {
        return prepared;
    }

    if (auto sized = forces_.TryResize(Laplacian().RowCount()); !sized) {
        return sized;
    }

    return pulls_.TryResize(Laplacian().RowCount());
}

void ImplicitMeshSolve::Move(bool flatten) noexcept {
    if (flatten) {
        solver_.Bend(positions_.View(), forces_.View());
    }

    solver_.Solve(forces_.View());
    for (uint32 row = 0; row < Laplacian().RowCount(); ++row) {
        positions_[Laplacian().VertexOf(row)] += forces_[row];
        forces_[row] = Vec3d();
    }
}

Result<void> ImplicitMeshSolve::Finish() noexcept {
    return mesh_vertex_math::AreFinite(mesh_, positions_.View())
               ? mesh_vertex_math::WritePositions(mesh_, positions_.View())
               : Result<void>::Failure(ErrorCode::InvalidArgument);
}

} // namespace rocks

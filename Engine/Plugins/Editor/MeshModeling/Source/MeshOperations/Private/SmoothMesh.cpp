#include "MeshVertexMath.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <DynamicMesh/DynamicMesh.h>
#include <MeshOperations/MeshOperationStop.h>
#include <MeshOperations/SmoothMesh.h>

namespace rocks {

namespace {

// 경계의 세기에 곱한다(UE). 경계는 이웃이 둘뿐이라 1이면 걸음마다 두 무리가 자리를 바꾼다.
constexpr double BoundaryStrength = 0.9;

bool IsFraction(double value) noexcept {
    return value >= 0.0 && value <= 1.0;
}

} // namespace

Result<void> SmoothMesh(DynamicMesh& mesh, const MeshSmoothSettings& settings,
                        const MeshOperationStop& stop) noexcept {
    if (!IsFraction(settings.strength) || settings.steps > MeshSmoothSettings::MaxSteps ||
        !math::IsFinite(settings.weights.minimum)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = mesh.GetAllocator();
    Array<Vec3d> positions(allocator);
    Array<Vec3d> next(allocator);
    Array<uint8> boundary(allocator);
    if (auto read = mesh_vertex_math::ReadPositions(mesh, positions); !read) {
        return read;
    }

    if (auto read = mesh_vertex_math::ReadPositions(mesh, next); !read) {
        return read;
    }

    if (auto marked = mesh_vertex_math::MarkBoundary(mesh, boundary); !marked) {
        return marked;
    }

    for (uint32 step = 0; step < settings.steps; ++step) {
        if (stop.IsRequested()) {
            return Result<void>::Success();
        }

        for (const uint32 vertex : mesh.Vertices()) {
            const bool onBoundary = boundary[vertex] != 0;
            if (onBoundary && !settings.smoothBoundary) {
                continue;
            }

            const double full =
                onBoundary ? settings.strength * BoundaryStrength : settings.strength;
            const double strength = mesh_vertex_math::Weighted(
                mesh, settings.weights, vertex, full * settings.weights.minimum, full);
            const Vec3d center = mesh_vertex_math::NeighborCenter(mesh, positions.View(), vertex,
                                                                  boundary.View(), onBoundary);
            next[vertex] = positions[vertex] + (center - positions[vertex]) * strength;
        }

        Array<Vec3d> previous(Move(positions));
        positions = Move(next);
        next = Move(previous);
    }

    if (!mesh_vertex_math::AreFinite(mesh, positions.View())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return mesh_vertex_math::WritePositions(mesh, positions.View());
}

} // namespace rocks

#include "MeshShell.h"
#include "MeshSurfaceTree.h"
#include "MeshVertexMath.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <DynamicMesh/DynamicMesh.h>
#include <DynamicMesh/MeshAttributes.h>
#include <DynamicMesh/MeshNormals.h>
#include <MeshOperations/MeshOperationStop.h>
#include <MeshOperations/OffsetMesh.h>

namespace rocks {

namespace {

// 경계의 정점을 걸음마다 경계의 이웃 쪽으로 당기는 몫이다(UE BoundaryAlpha).
constexpr double BoundarySmoothing = 0.2;

bool IsUsable(const MeshOffsetSettings& settings) noexcept {
    return math::IsFinite(settings.distance) && math::IsFinite(settings.weights.minimum) &&
           settings.smoothing >= 0.0 && settings.smoothing <= 1.0 &&
           settings.steps <= MeshOffsetSettings::MaxSteps;
}

class Offsetter {
public:
    Offsetter(const DynamicMesh& mesh, const MeshOffsetSettings& settings) noexcept
        : mesh_(mesh), settings_(settings), positions_(mesh.GetAllocator()),
          next_(mesh.GetAllocator()), normals_(mesh.GetAllocator()), boundary_(mesh.GetAllocator()),
          surface_(mesh.GetAllocator()) {
    }

    // 민 자리를 센다. stop이 참이 되어 그만뒀으면 거짓이다.
    Result<bool> Run(const MeshOperationStop& stop) noexcept {
        if (auto prepared = Prepare(); !prepared) {
            return Result<bool>::Failure(prepared.Error());
        }

        const uint32 steps = math::Max(settings_.steps, 1u);
        for (uint32 step = 0; step < steps; ++step) {
            if (stop.IsRequested()) {
                return Result<bool>::Success(false);
            }

            mesh_vertex_math::ComputeNormals(mesh_, positions_.View(), normals_.View());
            Push(1.0 / static_cast<double>(steps));
            if (steps > 1 && settings_.smoothing > 0.0) {
                if (auto smoothed = Smooth(); !smoothed) {
                    return Result<bool>::Failure(smoothed.Error());
                }
            }
        }

        return mesh_vertex_math::AreFinite(mesh_, positions_.View())
                   ? Result<bool>::Success(true)
                   : Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    Span<const Vec3d> Positions() const noexcept {
        return positions_.View();
    }

private:
    Result<void> Prepare() noexcept {
        if (auto read = mesh_vertex_math::ReadPositions(mesh_, positions_); !read) {
            return read;
        }

        if (auto read = mesh_vertex_math::ReadPositions(mesh_, next_); !read) {
            return read;
        }

        if (auto sized = normals_.TryResize(mesh_.VertexIdLimit()); !sized) {
            return sized;
        }

        return mesh_vertex_math::MarkBoundary(mesh_, boundary_);
    }

    void Push(double share) noexcept {
        const double farthest = math::Abs(settings_.distance);
        const double nearest = math::Min(math::Abs(settings_.weights.minimum), farthest);
        const double sign = settings_.distance < 0.0 ? -share : share;
        for (const uint32 vertex : mesh_.Vertices()) {
            if (boundary_[vertex] == 0 || settings_.moveBoundary) {
                positions_[vertex] +=
                    normals_[vertex] *
                    (sign * mesh_vertex_math::Weighted(mesh_, settings_.weights, vertex, nearest,
                                                       farthest));
            }
        }
    }

    Result<void> Smooth() noexcept {
        if (settings_.reproject) {
            if (auto built = surface_.Build(mesh_, positions_.View()); !built) {
                return built;
            }
        }

        for (const uint32 vertex : mesh_.Vertices()) {
            const bool onBoundary = boundary_[vertex] != 0;
            next_[vertex] = positions_[vertex];
            if (onBoundary && !settings_.moveBoundary) {
                continue;
            }

            const Vec3d center = mesh_vertex_math::NeighborCenter(mesh_, positions_.View(), vertex,
                                                                  boundary_.View(), onBoundary);
            next_[vertex] += (center - positions_[vertex]) *
                             (onBoundary ? BoundarySmoothing : settings_.smoothing);
            if (settings_.reproject && !onBoundary) {
                next_[vertex] = surface_.Nearest(next_[vertex]);
            }
        }

        Array<Vec3d> previous(Move(positions_));
        positions_ = Move(next_);
        next_ = Move(previous);
        return Result<void>::Success();
    }

    const DynamicMesh& mesh_;
    const MeshOffsetSettings& settings_;
    Array<Vec3d> positions_;
    Array<Vec3d> next_;
    Array<Vec3d> normals_;
    Array<uint8> boundary_;
    MeshSurfaceTree surface_;
};

} // namespace

Result<void> OffsetMesh(DynamicMesh& mesh, const MeshOffsetSettings& settings,
                        const MeshOperationStop& stop) noexcept {
    if (!IsUsable(settings)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Offsetter offsetter(mesh, settings);
    auto moved = offsetter.Run(stop);
    if (!moved || !moved.Value()) {
        return moved ? Result<void>::Success() : Result<void>::Failure(moved.Error());
    }

    if (!settings.createShell) {
        return mesh_vertex_math::WritePositions(mesh, offsetter.Positions());
    }

    DynamicMesh original(mesh.GetAllocator());
    if (auto copied = original.CopyFrom(mesh); !copied) {
        return copied;
    }

    if (auto written = mesh_vertex_math::WritePositions(mesh, offsetter.Positions()); !written) {
        return written;
    }

    // 겉이 밖을 보게 한다. 밖으로 밀면 원래 면이 안쪽이 되고, 안으로 밀면 민 면이 안쪽이 된다.
    (settings.distance >= 0.0 ? original : mesh).ReverseOrientation();
    if (auto closed = CloseMeshShell(mesh, original, !settings.moveBoundary); !closed) {
        return closed;
    }

    return mesh.Attributes().Normals() != nullptr ? RecomputeNormals(mesh)
                                                  : Result<void>::Success();
}

} // namespace rocks

// 자른 면이다(Docs/Design/DynamicMesh 3.5절).
#include "MeshInputChecks.h"
#include "PolygonTriangulator.h"
#include "SliceContacts.h"
#include "SliceLoops.h"
#include "SlicePolygonSet.h"

#include <Base/NumericLimits.h>
#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>
#include <ProceduralMesh/SliceCap.h>

namespace rocks {
namespace {

// UV0의 1이 되는 길이다(cm — UE SliceProceduralMesh의 64).
constexpr double CapUvLength = 64.0;

// 자르는 평면 위의 2차원 좌표다. 원점은 컴포넌트 원점에서 평면에 내린 점이다.
struct CapPlane {
    explicit CapPlane(const Plane<double>& plane) noexcept
        : origin(plane.normal * plane.distance), normal(plane.normal) {
        math::FindBestAxisVectors(plane.normal, axisX, axisY);
    }

    Vec2d Project(const Vec3& position) const noexcept {
        const Vec3d offset = Vec3d(position) - origin;
        return Vec2d(Dot(offset, axisX), Dot(offset, axisY));
    }

    Vec3d origin;
    Vec3d normal;
    Vec3d axisX;
    Vec3d axisY;
};

class CapBuilder {
public:
    CapBuilder(Span<const SectionSliceEdge> edges, const Plane<double>& plane, usize firstVertex,
               ProceduralMeshSection& cap) noexcept
        : edges_(edges), plane_(plane), firstVertex_(firstVertex), cap_(cap),
          sources_(cap.vertices.GetAllocator()), points_(cap.vertices.GetAllocator()),
          vertexOf_(cap.vertices.GetAllocator()), holes_(cap.vertices.GetAllocator()),
          triangles_(cap.vertices.GetAllocator()) {
    }

    Result<void> Build(SliceCapReport& report) noexcept {
        if (auto projected = ProjectEdges(); !projected) {
            return projected;
        }

        Allocator& allocator = points_.GetAllocator();
        detail::SliceLoopSet loops(allocator);
        if (auto found = detail::FindSliceLoops(points_.View(), loops); !found) {
            return found;
        }

        detail::SlicePolygonSet polygons(points_.View(), allocator);
        if (auto built = polygons.Build(loops); !built) {
            return built;
        }

        report.openChains = loops.openChains;
        detail::PolygonTriangulator triangulator(points_.View(), allocator);
        for (usize polygon = 0; polygon < polygons.Count(); ++polygon) {
            if (!polygons.IsOutline(polygon)) {
                continue;
            }
            if (auto filled = FillPolygon(polygons, polygon, triangulator, report); !filled) {
                return filled;
            }
        }

        return Result<void>::Success();
    }

private:
    static constexpr uint32 NoVertex = NumericLimits<uint32>::Max();

    // 다리를 놓는 차례의 구멍이다.
    struct Hole {
        usize polygon = 0;
        double right = 0.0;
    };

    // edges_의 두 끝을 차례로 센 번호의 자리다.
    const Vec3& SourcePosition(usize source) const noexcept {
        const SectionSliceEdge& edge = edges_[source / 2];
        return source % 2 == 0 ? edge.start : edge.end;
    }

    Result<void> ProjectEdges() noexcept {
        if (edges_.Size() > NoVertex / 2) {
            return Result<void>::Failure(ErrorCode::Overflow);
        }

        Array<Vec2d> projected(points_.GetAllocator());
        if (auto resized = projected.TryResize(edges_.Size() * 2); !resized) {
            return resized;
        }
        for (usize source = 0; source < projected.Size(); ++source) {
            projected[source] = plane_.Project(SourcePosition(source));
        }

        if (auto split = detail::SplitAtContacts(projected.View(), sources_); !split) {
            return split;
        }
        if (sources_.Size() >= NoVertex) {
            return Result<void>::Failure(ErrorCode::Overflow);
        }
        if (auto resized = points_.TryResize(sources_.Size()); !resized) {
            return resized;
        }
        if (auto resized = vertexOf_.TryResize(sources_.Size()); !resized) {
            return resized;
        }

        for (usize endpoint = 0; endpoint < sources_.Size(); ++endpoint) {
            points_[endpoint] = projected[sources_[endpoint]];
            vertexOf_[endpoint] = NoVertex;
        }

        return Result<void>::Success();
    }

    Result<void> CollectHoles(const detail::SlicePolygonSet& polygons, usize outer) noexcept {
        holes_.Clear();
        for (usize polygon = 0; polygon < polygons.Count(); ++polygon) {
            if (polygons.Parent(polygon) != outer) {
                continue;
            }

            const Span<const uint32> corners = polygons.Corners(polygon);
            Hole hole;
            hole.polygon = polygon;
            hole.right = points_[corners[0]].x;
            for (const uint32 corner : corners) {
                hole.right = math::Max(hole.right, points_[corner].x);
            }
            if (auto pushed = holes_.TryPushBack(hole); !pushed) {
                return pushed;
            }
        }

        // 오른쪽 구멍부터 이으면 다리가 아직 잇지 않은 구멍을 지나지 않는다.
        algo::Sort(holes_.View(), [](const Hole& a, const Hole& b) noexcept {
            return a.right != b.right ? a.right > b.right : a.polygon < b.polygon;
        });
        return Result<void>::Success();
    }

    Result<void> FillPolygon(const detail::SlicePolygonSet& polygons, usize outer,
                             detail::PolygonTriangulator& triangulator,
                             SliceCapReport& report) noexcept {
        if (auto collected = CollectHoles(polygons, outer); !collected) {
            return collected;
        }
        if (auto begun = triangulator.Begin(polygons.Corners(outer)); !begun) {
            return begun;
        }

        for (const Hole& hole : holes_) {
            auto joined = triangulator.AddHole(polygons.Corners(hole.polygon));
            if (!joined) {
                return Result<void>::Failure(joined.Error());
            }
            if (!joined.Value()) {
                ++report.failedPolygons;
                return Result<void>::Success();
            }
        }

        auto clipped = triangulator.Clip(triangles_);
        if (!clipped) {
            return Result<void>::Failure(clipped.Error());
        }
        if (!clipped.Value()) {
            ++report.failedPolygons;
            return Result<void>::Success();
        }

        ++report.polygons;
        report.holes += holes_.Size();
        return AddTriangles();
    }

    Result<void> AddTriangles() noexcept {
        for (usize first = 0; first < triangles_.Size(); first += 3) {
            // 평면 뒤쪽이 앞면이 되도록 뒤집는다(UE와 같은 A, C, B).
            const uint32 endpoints[] = {triangles_[first], triangles_[first + 2],
                                        triangles_[first + 1]};
            for (const uint32 endpoint : endpoints) {
                auto vertex = VertexOf(endpoint);
                if (!vertex) {
                    return Result<void>::Failure(vertex.Error());
                }
                if (auto pushed = cap_.indices.TryPushBack(vertex.Value()); !pushed) {
                    return pushed;
                }
            }
        }

        return Result<void>::Success();
    }

    // 끝점의 section 안 정점 번호다. 처음 쓰는 끝점이면 정점을 더한다.
    Result<uint32> VertexOf(uint32 endpoint) noexcept {
        if (vertexOf_[endpoint] != NoVertex) {
            return Result<uint32>::Success(vertexOf_[endpoint]);
        }

        const usize index = firstVertex_ + cap_.vertices.Size();
        if (index >= NoVertex) {
            return Result<uint32>::Failure(ErrorCode::Overflow);
        }

        ProceduralMeshVertex vertex;
        vertex.position = SourcePosition(sources_[endpoint]);
        vertex.normal = Vec3(-plane_.normal);
        vertex.tangent = ProceduralMeshTangent(Vec3(plane_.axisX));
        vertex.uv0 = Vec2(points_[endpoint] / CapUvLength);
        if (auto pushed = cap_.vertices.TryPushBack(vertex); !pushed) {
            return Result<uint32>::Failure(pushed.Error());
        }

        vertexOf_[endpoint] = static_cast<uint32>(index);
        return Result<uint32>::Success(vertexOf_[endpoint]);
    }

    Span<const SectionSliceEdge> edges_;
    CapPlane plane_;
    usize firstVertex_;
    ProceduralMeshSection& cap_;
    // 닿은 자리에서 나눈 선의 끝점마다 edges_의 끝점 번호, 평면 위의 자리, section 안 정점 번호다.
    Array<uint32> sources_;
    Array<Vec2d> points_;
    Array<uint32> vertexOf_;
    Array<Hole> holes_;
    Array<uint32> triangles_;
};

// 두 배열을 함께 더한다. 실패하면 section은 그대로다.
Result<void> AppendGeometry(const ProceduralMeshSection& added,
                            ProceduralMeshSection& section) noexcept {
    if (auto grown =
            section.indices.TryEnsureCapacity(section.indices.Size() + added.indices.Size());
        !grown) {
        return grown;
    }
    if (auto appended = section.vertices.TryAppend(added.vertices.View()); !appended) {
        return appended;
    }
    return section.indices.TryAppend(added.indices.View());
}

} // namespace

Result<void> AppendSliceCap(Span<const SectionSliceEdge> edges, const Plane<double>& plane,
                            ProceduralMeshSection& section, SliceCapReport& report) noexcept {
    if (!plane.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }
    for (const SectionSliceEdge& edge : edges) {
        if (!edge.start.IsFinite() || !edge.end.IsFinite()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    ProceduralMeshSection cap(section.vertices.GetAllocator());
    SliceCapReport made;
    CapBuilder builder(edges, plane, section.vertices.Size(), cap);
    if (auto built = builder.Build(made); !built) {
        return built;
    }
    if (auto appended = AppendGeometry(cap, section); !appended) {
        return appended;
    }

    report = made;
    return Result<void>::Success();
}

Result<void> AppendFlippedCap(const ProceduralMeshSection& from, usize firstVertex,
                              usize firstIndex, ProceduralMeshSection& to) noexcept {
    if (firstVertex > from.vertices.Size() || firstIndex > from.indices.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const Span<const ProceduralMeshVertex> vertices =
        from.vertices.View().Slice(firstVertex, from.vertices.Size() - firstVertex);
    const Span<const uint32> indices =
        from.indices.View().Slice(firstIndex, from.indices.Size() - firstIndex);
    if (!detail::AreTriangleIndices(indices, from.vertices.Size())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }
    for (const uint32 index : indices) {
        if (index < firstVertex) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    const usize base = to.vertices.Size();
    if (vertices.Size() >
        NumericLimits<uint32>::Max() - math::Min<usize>(base, NumericLimits<uint32>::Max())) {
        return Result<void>::Failure(ErrorCode::Overflow);
    }

    ProceduralMeshSection flipped(to.vertices.GetAllocator());
    if (auto appended = flipped.vertices.TryAppend(vertices); !appended) {
        return appended;
    }
    if (auto resized = flipped.indices.TryResize(indices.Size()); !resized) {
        return resized;
    }

    for (ProceduralMeshVertex& vertex : flipped.vertices) {
        // 접선 방향을 두고 쌍법선만 되돌리면 UV의 두 방향이 그대로 맞는다.
        vertex.normal = -vertex.normal;
        vertex.tangent.flipBitangent = !vertex.tangent.flipBitangent;
    }
    for (usize first = 0; first < indices.Size(); first += 3) {
        const usize triangle[] = {indices[first], indices[first + 2], indices[first + 1]};
        for (usize corner = 0; corner < 3; ++corner) {
            flipped.indices[first + corner] =
                static_cast<uint32>(triangle[corner] - firstVertex + base);
        }
    }

    return AppendGeometry(flipped, to);
}

} // namespace rocks

#include "MeshLaplacian.h"

#include <Core/Math/MathUtility.h>
#include <DynamicMesh/DynamicMesh.h>

namespace rocks {

namespace {

// 아래 수는 모두 UE의 것이고, Unit으로 나눈 길이에 쓴다.
constexpr double SmallestUnit = 0.01;
constexpr double SmallTriangleArea = 1.0e-8;
constexpr double ShortestEdge = 1.0e-5;
constexpr double AngleRegularization = 1.0e-6;
constexpr double LowestAreaRatio = 0.5;
constexpr double HighestAreaRatio = 5.0;

// 삼각형의 코너마다의 값이다.
struct CornerShape {
    double cotangents[3] = {};
    // 정점에 주는 넓이다. 둔각이 없으면 보로노이 넓이다.
    double areas[3] = {};
    double halfTangents[3] = {};
};

double SurfaceArea(const DynamicMesh& mesh) noexcept {
    double area = 0.0;
    for (const uint32 triangle : mesh.Triangles()) {
        area += mesh.TriangleArea(triangle);
    }

    return area;
}

CornerShape Measure(const DynamicMesh& mesh, uint32 triangle, double unit) noexcept {
    Vec3d points[3];
    mesh.TrianglePositions(triangle, points);
    CornerShape shape;
    double squares[3] = {};
    double dots[3] = {};
    for (uint32 corner = 0; corner < 3; ++corner) {
        const Vec3d toNext = (points[(corner + 1) % 3] - points[corner]) * (1.0 / unit);
        const Vec3d toLast = (points[(corner + 2) % 3] - points[corner]) * (1.0 / unit);
        // 코너의 건너편 변이 아니라 다음 코너로 가는 변이다.
        squares[corner] = Dot(toNext, toNext);
        dots[corner] = Dot(toNext, toLast);
        const double lengths = toNext.Length() * toLast.Length();
        shape.halfTangents[corner] = math::Sqrt(
            math::Abs((lengths - dots[corner]) / (lengths + dots[corner] + AngleRegularization)));
    }

    const double twiceArea =
        Cross(points[1] - points[0], points[2] - points[0]).Length() / (unit * unit);
    if (!(twiceArea > 2.0 * SmallTriangleArea)) {
        for (uint32 corner = 0; corner < 3; ++corner) {
            shape.cotangents[corner] = 1.0 / math::Sqrt(3.0);
            shape.areas[corner] = SmallTriangleArea / 3.0;
        }

        return shape;
    }

    bool obtuse = false;
    for (uint32 corner = 0; corner < 3; ++corner) {
        shape.cotangents[corner] = dots[corner] / twiceArea;
        obtuse = obtuse || shape.cotangents[corner] < 0.0;
    }

    for (uint32 corner = 0; corner < 3; ++corner) {
        const uint32 next = (corner + 1) % 3;
        const uint32 last = (corner + 2) % 3;
        if (obtuse) {
            shape.areas[corner] = twiceArea * (shape.cotangents[corner] < 0.0 ? 0.25 : 0.125);
        } else {
            shape.areas[corner] = 0.125 * (squares[corner] * shape.cotangents[last] +
                                           squares[last] * shape.cotangents[next]);
        }
    }

    return shape;
}

} // namespace

Result<void> MeshLaplacian::Build(const DynamicMesh& mesh, MeshLaplacianWeights weights) noexcept {
    vertices_.Clear();
    rowOf_.Clear();
    starts_.Clear();
    columns_.Clear();
    values_.Clear();
    unit_ = math::Max(SmallestUnit, math::Sqrt(SurfaceArea(mesh) / 6.0));
    if (auto sized = rowOf_.TryResize(mesh.VertexIdLimit()); !sized) {
        return sized;
    }

    for (uint32& row : rowOf_) {
        row = InvalidMeshId;
    }

    for (const uint32 vertex : mesh.Vertices()) {
        if (!mesh.IsBoundaryVertex(vertex)) {
            rowOf_[vertex] = static_cast<uint32>(vertices_.Size());
            if (auto pushed = vertices_.TryPushBack(vertex); !pushed) {
                return pushed;
            }
        }
    }

    Array<CornerShape> shapes(mesh.GetAllocator());
    Array<double> areas(mesh.GetAllocator());
    if (auto sized = shapes.TryResize(mesh.TriangleIdLimit()); !sized) {
        return sized;
    }

    if (auto sized = areas.TryResize(vertices_.Size()); !sized) {
        return sized;
    }

    for (const uint32 triangle : mesh.Triangles()) {
        shapes[triangle] = Measure(mesh, triangle, unit_);
        const MeshIndexTriple corners = mesh.TriangleVertices(triangle);
        for (uint32 corner = 0; corner < 3; ++corner) {
            if (const uint32 row = rowOf_[corners[corner]]; row != InvalidMeshId) {
                areas[row] += shapes[triangle].areas[corner];
            }
        }
    }

    // 삼각형이 없는 정점은 넓이가 없고 이웃도 없다.
    double average = 0.0;
    for (const double area : areas) {
        average += area;
    }

    average /= static_cast<double>(math::Max<usize>(areas.Size(), 1));
    if (auto pushed = starts_.TryPushBack(0u); !pushed) {
        return pushed;
    }

    for (uint32 row = 0; row < RowCount(); ++row) {
        const uint32 vertex = vertices_[row];
        const usize first = columns_.Size();
        if (auto pushed = columns_.TryPushBack(vertex); !pushed) {
            return pushed;
        }

        if (auto pushed = values_.TryPushBack(0.0); !pushed) {
            return pushed;
        }

        const double scale =
            areas[row] > 0.0 ? math::Clamp(average / areas[row], LowestAreaRatio, HighestAreaRatio)
                             : 1.0;
        for (const uint32 edge : mesh.VertexEdges(vertex)) {
            const MeshIndexPair ends = mesh.EdgeVertices(edge);
            const uint32 other = ends[0] == vertex ? ends[1] : ends[0];
            double value = weights == MeshLaplacianWeights::Uniform ? 1.0 : 0.0;
            if (weights != MeshLaplacianWeights::Uniform) {
                // 경계가 아닌 정점의 모서리에는 삼각형이 둘 있다.
                const MeshIndexPair sides = mesh.EdgeTriangles(edge);
                for (uint32 side = 0; side < 2; ++side) {
                    const MeshIndexTriple corners = mesh.TriangleVertices(sides[side]);
                    const CornerShape& shape = shapes[sides[side]];
                    const uint32 own = corners.IndexOf(vertex);
                    const uint32 opposite = 3 - own - corners.IndexOf(other);
                    value += weights == MeshLaplacianWeights::ClampedCotangent
                                 ? 0.5 * scale * shape.cotangents[opposite]
                                 : shape.halfTangents[own];
                }
            }

            if (weights == MeshLaplacianWeights::MeanValue) {
                value /= math::Max(ShortestEdge,
                                   Distance(mesh.Position(vertex), mesh.Position(other)) / unit_);
            }

            values_[first] -= value;
            if (auto pushed = columns_.TryPushBack(other); !pushed) {
                return pushed;
            }

            if (auto pushed = values_.TryPushBack(value); !pushed) {
                return pushed;
            }
        }

        if (auto pushed = starts_.TryPushBack(static_cast<uint32>(columns_.Size())); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Vec3d MeshLaplacian::Apply(uint32 row, Span<const Vec3d> vertexValues) const noexcept {
    const Span<const uint32> columns = Columns(row);
    const Span<const double> values = Values(row);
    // 줄의 합이 0이므로 자기 자신과의 차이로 센다. 원점에서 먼 메시에서도 자릿수를 잃지 않는다.
    const Vec3d own = vertexValues[columns[0]];
    Vec3d sum;
    for (usize index = 1; index < columns.Size(); ++index) {
        sum += (vertexValues[columns[index]] - own) * values[index];
    }

    return sum;
}

} // namespace rocks

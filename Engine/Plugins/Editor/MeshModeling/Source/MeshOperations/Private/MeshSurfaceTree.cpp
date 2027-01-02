#include "MeshSurfaceTree.h"

#include <Base/NumericLimits.h>
#include <Core/Math/IntersectionDistance.h>
#include <Core/Math/MathUtility.h>
#include <DynamicMesh/DynamicMesh.h>

namespace rocks {

namespace {

constexpr uint32 LeafTriangles = 4;
// 이보다 깊으면 자리와 상관없이 반으로 나눈다. 번호가 32비트이므로 전체 깊이는 이것 + 32를 넘지
// 않는다.
constexpr uint32 SpatialDepth = 40;
constexpr uint32 MaxDepth = SpatialDepth + 32;
// 가지의 반지름의 이 배보다 멀면 점 하나로 어림한다(UE FWNBeta).
constexpr double FarRadii = 2.0;

double DistanceToBoxSquared(const Vec3d& min, const Vec3d& max, const Vec3d& point) noexcept {
    const Vec3d inside(math::Clamp(point.x, min.x, max.x), math::Clamp(point.y, min.y, max.y),
                       math::Clamp(point.z, min.z, max.z));
    return DistanceSquared(inside, point);
}

// 겉을 향한 넓이 벡터다(ComputeNormals와 같은 쪽).
Vec3d AreaVector(const Vec3d& a, const Vec3d& b, const Vec3d& c) noexcept {
    return Cross(c - a, b - a) * 0.5;
}

// point에서 본 삼각형의 입체각이다. 겉의 반대쪽에서 보면 양수다.
double SolidAngle(const Vec3d& a, const Vec3d& b, const Vec3d& c, const Vec3d& point) noexcept {
    const Vec3d toA = a - point;
    const Vec3d toB = b - point;
    const Vec3d toC = c - point;
    const double lengthA = toA.Length();
    const double lengthB = toB.Length();
    const double lengthC = toC.Length();
    const double top = Dot(toA, Cross(toC, toB));
    const double bottom = lengthA * lengthB * lengthC + Dot(toA, toB) * lengthC +
                          Dot(toB, toC) * lengthA + Dot(toC, toA) * lengthB;
    return 2.0 * math::Atan2(top, bottom);
}

} // namespace

Result<void> MeshSurfaceTree::Build(const DynamicMesh& mesh, Span<const Vec3d> positions) noexcept {
    nodes_.Clear();
    triangles_.Clear();
    clusters_.Clear();
    if (auto reserved = triangles_.TryReserve(mesh.TriangleCount()); !reserved) {
        return reserved;
    }

    for (const uint32 triangle : mesh.Triangles()) {
        const MeshIndexTriple corners = mesh.TriangleVertices(triangle);
        Face face;
        for (uint32 corner = 0; corner < 3; ++corner) {
            face.corners[corner] = positions[corners[corner]];
            face.center += face.corners[corner] * (1.0 / 3.0);
        }

        if (auto pushed = triangles_.TryPushBack(face); !pushed) {
            return pushed;
        }
    }

    if (triangles_.IsEmpty()) {
        return Result<void>::Success();
    }

    struct Pending {
        uint32 node = 0;
        uint32 depth = 0;
    };
    Pending pending[MaxDepth + 2];
    uint32 waiting = 1;
    Node root;
    root.count = static_cast<uint32>(triangles_.Size());
    if (auto pushed = nodes_.TryPushBack(root); !pushed) {
        return pushed;
    }

    while (waiting > 0) {
        const Pending item = pending[--waiting];
        Fit(nodes_[item.node]);
        const Node node = nodes_[item.node];
        if (node.count <= LeafTriangles) {
            continue;
        }

        Node children[2];
        children[0].first = node.first;
        children[0].count = Split(node, item.depth);
        children[1].first = node.first + children[0].count;
        children[1].count = node.count - children[0].count;
        const uint32 firstChild = static_cast<uint32>(nodes_.Size());
        for (const Node& child : children) {
            if (auto pushed = nodes_.TryPushBack(child); !pushed) {
                return pushed;
            }
        }

        nodes_[item.node].first = firstChild;
        nodes_[item.node].count = 0;
        pending[waiting++] = {firstChild, item.depth + 1};
        pending[waiting++] = {firstChild + 1, item.depth + 1};
    }

    return Result<void>::Success();
}

void MeshSurfaceTree::Fit(Node& node) const noexcept {
    constexpr double Largest = NumericLimits<double>::Max();
    node.min = Vec3d(Largest, Largest, Largest);
    node.max = Vec3d(-Largest, -Largest, -Largest);
    for (uint32 index = node.first; index < node.first + node.count; ++index) {
        for (const Vec3d& corner : triangles_[index].corners) {
            node.min = Vec3d(math::Min(node.min.x, corner.x), math::Min(node.min.y, corner.y),
                             math::Min(node.min.z, corner.z));
            node.max = Vec3d(math::Max(node.max.x, corner.x), math::Max(node.max.y, corner.y),
                             math::Max(node.max.z, corner.z));
        }
    }
}

// 가장 긴 축의 가운데로 나누고 앞쪽의 수를 준다. 양쪽 모두 하나는 갖는다.
uint32 MeshSurfaceTree::Split(const Node& node, uint32 depth) noexcept {
    if (depth >= SpatialDepth) {
        return node.count / 2;
    }

    const Vec3d size = node.max - node.min;
    const auto along = [&](const Vec3d& value) noexcept {
        return size.x >= size.y && size.x >= size.z ? value.x
               : size.y >= size.z                   ? value.y
                                                    : value.z;
    };
    const double middle = along(node.min) + along(size) * 0.5;
    uint32 front = node.first;
    for (uint32 index = node.first; index < node.first + node.count; ++index) {
        if (along(triangles_[index].center) < middle) {
            const Face moved = triangles_[index];
            triangles_[index] = triangles_[front];
            triangles_[front++] = moved;
        }
    }

    const uint32 count = front - node.first;
    return count == 0 || count == node.count ? node.count / 2 : count;
}

Vec3d MeshSurfaceTree::Nearest(const Vec3d& point) const noexcept {
    Vec3d nearest = point;
    double best = NumericLimits<double>::Max();
    uint32 pending[MaxDepth + 2] = {};
    uint32 waiting = nodes_.IsEmpty() ? 0 : 1;
    while (waiting > 0) {
        const Node& node = nodes_[pending[--waiting]];
        if (DistanceToBoxSquared(node.min, node.max, point) >= best) {
            continue;
        }

        if (node.count == 0) {
            // 가까운 쪽을 먼저 본다. 뒤에 넣은 것이 먼저 나온다.
            const Node& left = nodes_[node.first];
            const Node& right = nodes_[node.first + 1];
            const bool leftFirst = DistanceToBoxSquared(left.min, left.max, point) <=
                                   DistanceToBoxSquared(right.min, right.max, point);
            pending[waiting++] = leftFirst ? node.first + 1 : node.first;
            pending[waiting++] = leftFirst ? node.first : node.first + 1;
            continue;
        }

        for (uint32 index = node.first; index < node.first + node.count; ++index) {
            const Face& face = triangles_[index];
            const auto closest = TryClosestPoint(
                Triangle<double>(face.corners[0], face.corners[1], face.corners[2]), point);
            if (!closest) {
                continue;
            }

            const double distance = DistanceSquared(closest.Value(), point);
            if (distance < best) {
                best = distance;
                nearest = closest.Value();
            }
        }
    }

    return nearest;
}

Result<void> MeshSurfaceTree::PrepareWinding() noexcept {
    if (auto sized = clusters_.TryResize(nodes_.Size()); !sized) {
        return sized;
    }

    // 자식의 번호가 늘 크다.
    for (usize index = nodes_.Size(); index > 0; --index) {
        const Node& node = nodes_[index - 1];
        Cluster cluster;
        Vec3d moment;
        const auto add = [&](const Vec3d& area, const Vec3d& center, double size) noexcept {
            cluster.area += area;
            cluster.size += size;
            moment += center * size;
        };
        for (uint32 face = node.first; face < node.first + node.count; ++face) {
            const Face& value = triangles_[face];
            const Vec3d area = AreaVector(value.corners[0], value.corners[1], value.corners[2]);
            add(area, value.center, area.Length());
        }

        for (uint32 child = 0; node.count == 0 && child < 2; ++child) {
            const Cluster& value = clusters_[node.first + child];
            add(value.area, value.center, value.size);
        }

        cluster.center =
            cluster.size > 0.0 ? moment * (1.0 / cluster.size) : (node.min + node.max) * 0.5;
        const Vec3d farthest(
            math::Max(cluster.center.x - node.min.x, node.max.x - cluster.center.x),
            math::Max(cluster.center.y - node.min.y, node.max.y - cluster.center.y),
            math::Max(cluster.center.z - node.min.z, node.max.z - cluster.center.z));
        cluster.nearSquared = farthest.LengthSquared() * (FarRadii * FarRadii);
        clusters_[index - 1] = cluster;
    }

    return Result<void>::Success();
}

double MeshSurfaceTree::Winding(const Vec3d& point) const noexcept {
    double angle = 0.0;
    uint32 pending[MaxDepth + 2] = {};
    uint32 waiting = clusters_.IsEmpty() ? 0 : 1;
    while (waiting > 0) {
        const uint32 index = pending[--waiting];
        const Cluster& cluster = clusters_[index];
        const Vec3d toCenter = cluster.center - point;
        const double squared = toCenter.LengthSquared();
        if (squared > cluster.nearSquared) {
            angle += Dot(cluster.area, toCenter) / (squared * math::Sqrt(squared));
            continue;
        }

        const Node& node = nodes_[index];
        if (node.count == 0) {
            pending[waiting++] = node.first;
            pending[waiting++] = node.first + 1;
            continue;
        }

        for (uint32 face = node.first; face < node.first + node.count; ++face) {
            const Face& value = triangles_[face];
            angle += SolidAngle(value.corners[0], value.corners[1], value.corners[2], point);
        }
    }

    return angle / (4.0 * math::Pi<double>);
}

} // namespace rocks

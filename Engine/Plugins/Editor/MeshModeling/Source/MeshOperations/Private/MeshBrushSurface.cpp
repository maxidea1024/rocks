#include <Base/NumericLimits.h>
#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>
#include <DynamicMesh/DynamicMesh.h>
#include <MeshOperations/MeshBrushSurface.h>

namespace rocks {

namespace mesh_brush_surface_file {

constexpr uint32 LeafTriangles = 4;
// 이보다 깊으면 자리와 상관없이 반으로 나눈다.
constexpr uint32 SpatialDepth = 40;
constexpr uint32 MaxDepth = SpatialDepth + 32;
// 겉을 따라 걸은 길이가 반지름의 이 배를 넘으면 멈춘다(UE SkinWeightsPaintTool). 걸은 길이는 편
// 좌표의 길이보다 길다.
constexpr double WalkReach = 1.5;
// 편 좌표를 이어받을 때 이웃까지의 거리 제곱에 더한다.
constexpr double SmallestSquare = 1.0e-8;

double DistanceToBoxSquared(const Vec3d& min, const Vec3d& max, const Vec3d& point) noexcept {
    const Vec3d inside(math::Clamp(point.x, min.x, max.x), math::Clamp(point.y, min.y, max.y),
                       math::Clamp(point.z, min.z, max.z));
    return DistanceSquared(inside, point);
}

// 겉을 향한 법선이다. 길이는 넓이의 두 배다.
Vec3d Outward(const Vec3d& a, const Vec3d& b, const Vec3d& c) noexcept {
    return Cross(c - a, b - a);
}

Vec3d UnitOr(const Vec3d& value, const Vec3d& fallback) noexcept {
    const double length = value.Length();
    return length > 0.0 && math::IsFinite(length) ? value * (1.0 / length) : fallback;
}

// from을 to로 돌리는 가장 작은 회전으로 value를 돌린다. 둘 다 단위 벡터다.
Vec3d TurnBetween(const Vec3d& value, const Vec3d& from, const Vec3d& to) noexcept {
    const Vec3d middle = from + to;
    const double scale = 1.0 + Dot(from, to);
    if (scale < 1.0e-9) {
        return value;
    }

    return value - middle * (Dot(middle, value) / scale) + to * (2.0 * Dot(from, value));
}

// 광선이 상자에 들어가는 거리다. 만나지 않으면 음수다.
double EnterBox(const Vec3d& min, const Vec3d& max, const Vec3d& origin,
                const Vec3d& direction) noexcept {
    double enter = 0.0;
    double leave = NumericLimits<double>::Max();
    const double lows[3] = {min.x, min.y, min.z};
    const double highs[3] = {max.x, max.y, max.z};
    const double starts[3] = {origin.x, origin.y, origin.z};
    const double steps[3] = {direction.x, direction.y, direction.z};
    for (uint32 axis = 0; axis < 3; ++axis) {
        if (steps[axis] == 0.0) {
            if (starts[axis] < lows[axis] || starts[axis] > highs[axis]) {
                return -1.0;
            }

            continue;
        }

        const double first = (lows[axis] - starts[axis]) / steps[axis];
        const double second = (highs[axis] - starts[axis]) / steps[axis];
        enter = math::Max(enter, math::Min(first, second));
        // 두 잎이 맞닿은 자리에서 반올림으로 둘 다 놓치지 않게 조금 넓힌다.
        leave = math::Min(leave, math::Max(first, second) * (1.0 + 1.0e-12));
    }

    return enter <= leave ? enter : -1.0;
}

// 면과 만나는 거리다. 없으면 음수다.
double HitFace(const Vec3d& a, const Vec3d& b, const Vec3d& c, const Vec3d& origin,
               const Vec3d& direction, MeshFaceSide facing) noexcept {
    const Vec3d toB = b - a;
    const Vec3d toC = c - a;
    const Vec3d side = Cross(direction, toC);
    // 겉(Cross(c - a, b - a))이 광선을 마주 보면 음수다.
    const double scale = Dot(toB, side);
    if (facing == MeshFaceSide::Front ? !(scale < 0.0) : scale == 0.0) {
        return -1.0;
    }

    const Vec3d fromA = origin - a;
    const double u = Dot(fromA, side) / scale;
    const Vec3d other = Cross(fromA, toB);
    const double v = Dot(direction, other) / scale;
    if (!(u >= 0.0) || !(v >= 0.0) || !(u + v <= 1.0)) {
        return -1.0;
    }

    return Dot(toC, other) / scale;
}

} // namespace mesh_brush_surface_file

using namespace mesh_brush_surface_file;

MeshBrushSurface::MeshBrushSurface(Allocator& allocator) noexcept
    : positions_(allocator), nodes_(allocator), triangles_(allocator), leaves_(allocator),
      walks_(allocator), front_(allocator) {
}

Vec3d MeshBrushSurface::CenterOf(uint32 triangle) const noexcept {
    const MeshIndexTriple corners = mesh_->TriangleVertices(triangle);
    return (positions_[corners[0]] + positions_[corners[1]] + positions_[corners[2]]) * (1.0 / 3.0);
}

Result<void> MeshBrushSurface::Build(const DynamicMesh& mesh,
                                     Span<const Vec3d> positions) noexcept {
    if (positions.Size() != mesh.VertexIdLimit()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    mesh_ = &mesh;
    nodes_.Clear();
    triangles_.Clear();
    leaves_.Clear();
    walks_.Clear();
    positions_.Clear();
    round_ = 0;
    auto sized = positions_.TryAppend(positions);
    if (sized) {
        sized = walks_.TryResize(mesh.VertexIdLimit());
    }

    if (sized) {
        sized = leaves_.TryResize(mesh.TriangleIdLimit());
    }

    if (sized) {
        sized = triangles_.TryReserve(mesh.TriangleCount());
    }

    if (!sized) {
        return sized;
    }

    for (const uint32 triangle : mesh.Triangles()) {
        if (auto pushed = triangles_.TryPushBack(triangle); !pushed) {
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
        (void)Fit(nodes_[item.node]);
        const Node node = nodes_[item.node];
        if (node.count <= LeafTriangles) {
            for (uint32 index = node.first; index < node.first + node.count; ++index) {
                leaves_[triangles_[index]] = item.node;
            }

            continue;
        }

        Node children[2];
        children[0].first = node.first;
        children[0].count = Split(node, item.depth);
        children[1].first = node.first + children[0].count;
        children[1].count = node.count - children[0].count;
        const uint32 firstChild = static_cast<uint32>(nodes_.Size());
        for (Node& child : children) {
            child.parent = item.node;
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

bool MeshBrushSurface::Fit(Node& node) const noexcept {
    constexpr double Largest = NumericLimits<double>::Max();
    Vec3d min(Largest, Largest, Largest);
    Vec3d max(-Largest, -Largest, -Largest);
    const auto add = [&](const Vec3d& low, const Vec3d& high) noexcept {
        min = Vec3d(math::Min(min.x, low.x), math::Min(min.y, low.y), math::Min(min.z, low.z));
        max = Vec3d(math::Max(max.x, high.x), math::Max(max.y, high.y), math::Max(max.z, high.z));
    };
    if (node.count == 0) {
        add(nodes_[node.first].min, nodes_[node.first].max);
        add(nodes_[node.first + 1].min, nodes_[node.first + 1].max);
    }

    for (uint32 index = node.first; index < node.first + node.count; ++index) {
        const MeshIndexTriple corners = mesh_->TriangleVertices(triangles_[index]);
        for (uint32 corner = 0; corner < 3; ++corner) {
            add(positions_[corners[corner]], positions_[corners[corner]]);
        }
    }

    const bool changed = !(min == node.min) || !(max == node.max);
    node.min = min;
    node.max = max;
    return changed;
}

// 가장 긴 축의 가운데로 나누고 앞쪽의 수를 준다. 양쪽 모두 하나는 갖는다.
uint32 MeshBrushSurface::Split(const Node& node, uint32 depth) noexcept {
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
        if (along(CenterOf(triangles_[index])) < middle) {
            const uint32 moved = triangles_[index];
            triangles_[index] = triangles_[front];
            triangles_[front++] = moved;
        }
    }

    const uint32 count = front - node.first;
    return count == 0 || count == node.count ? node.count / 2 : count;
}

void MeshBrushSurface::Move(Span<const uint32> vertices, Span<const Vec3d> positions) noexcept {
    for (const uint32 vertex : vertices) {
        positions_[vertex] = positions[vertex];
    }

    if (nodes_.IsEmpty()) {
        return;
    }

    // 많이 바뀌었으면 모두 다시 맞추는 편이 싸다. 자식의 번호가 늘 크다.
    if (vertices.Size() > positions_.Size() / 8) {
        for (usize index = nodes_.Size(); index > 0; --index) {
            (void)Fit(nodes_[index - 1]);
        }

        return;
    }

    for (const uint32 vertex : vertices) {
        for (const uint32 triangle : mesh_->VertexTriangles(vertex)) {
            uint32 node = leaves_[triangle];
            while (Fit(nodes_[node]) && node != 0) {
                node = nodes_[node].parent;
            }
        }
    }
}

Optional<MeshBrushHit> MeshBrushSurface::Trace(const Vec3d& origin, const Vec3d& direction,
                                               MeshFaceSide side) const noexcept {
    const double length = direction.Length();
    if (nodes_.IsEmpty() || !(length > 0.0) || !math::IsFinite(length)) {
        return {};
    }

    const Vec3d step = direction * (1.0 / length);
    double best = NumericLimits<double>::Max();
    uint32 found = InvalidMeshId;
    uint32 pending[MaxDepth + 2] = {};
    uint32 waiting = 1;
    while (waiting > 0) {
        const Node& node = nodes_[pending[--waiting]];
        const double enter = EnterBox(node.min, node.max, origin, step);
        if (enter < 0.0 || enter >= best) {
            continue;
        }

        if (node.count == 0) {
            // 가까운 쪽을 먼저 본다. 뒤에 넣은 것이 먼저 나온다.
            const Node& left = nodes_[node.first];
            const Node& right = nodes_[node.first + 1];
            const bool leftFirst = EnterBox(left.min, left.max, origin, step) <=
                                   EnterBox(right.min, right.max, origin, step);
            pending[waiting++] = leftFirst ? node.first + 1 : node.first;
            pending[waiting++] = leftFirst ? node.first : node.first + 1;
            continue;
        }

        for (uint32 index = node.first; index < node.first + node.count; ++index) {
            const MeshIndexTriple corners = mesh_->TriangleVertices(triangles_[index]);
            const double distance = HitFace(positions_[corners[0]], positions_[corners[1]],
                                            positions_[corners[2]], origin, step, side);
            if (distance >= 0.0 && distance < best) {
                best = distance;
                found = triangles_[index];
            }
        }
    }

    if (found == InvalidMeshId) {
        return {};
    }

    const MeshIndexTriple corners = mesh_->TriangleVertices(found);
    return MeshBrushHit{.triangle = found,
                        .position = origin + step * best,
                        .normal = UnitOr(Outward(positions_[corners[0]], positions_[corners[1]],
                                                 positions_[corners[2]]),
                                         step * -1.0),
                        .distance = best};
}

Result<void> MeshBrushSurface::CollectNearRay(const MeshPickRay& ray,
                                              Array<uint32>& out) const noexcept {
    uint32 pending[MaxDepth + 2] = {};
    uint32 waiting = nodes_.IsEmpty() ? 0 : 1;
    while (waiting > 0) {
        const Node& node = nodes_[pending[--waiting]];
        // 상자를 감싼 공이 광선 둘레의 원뿔에 닿는가다.
        const Vec3d center = (node.min + node.max) * 0.5;
        const double radius = Distance(node.min, node.max) * 0.5;
        const double depth = math::Max(Dot(center - ray.origin, ray.direction), 0.0);
        const double aside = Distance(center, ray.origin + ray.direction * depth);
        if (aside > radius + ray.reach + ray.slope * (depth + radius)) {
            continue;
        }

        if (node.count == 0) {
            pending[waiting++] = node.first;
            pending[waiting++] = node.first + 1;
            continue;
        }

        for (uint32 index = node.first; index < node.first + node.count; ++index) {
            if (auto added = out.TryPushBack(triangles_[index]); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

void MeshBrushSurface::NextRound() noexcept {
    if (++round_ == 0) {
        for (Walk& walk : walks_) {
            walk.round = 0;
        }

        round_ = 1;
    }
}

Result<void> MeshBrushSurface::CollectBall(const Vec3d& center, double radius,
                                           Array<MeshBrushVertex>& out) noexcept {
    out.Clear();
    NextRound();
    const double reach = radius * radius;
    uint32 pending[MaxDepth + 2] = {};
    uint32 waiting = nodes_.IsEmpty() ? 0 : 1;
    while (waiting > 0) {
        const Node& node = nodes_[pending[--waiting]];
        if (!(DistanceToBoxSquared(node.min, node.max, center) < reach)) {
            continue;
        }

        if (node.count == 0) {
            pending[waiting++] = node.first;
            pending[waiting++] = node.first + 1;
            continue;
        }

        for (uint32 index = node.first; index < node.first + node.count; ++index) {
            const MeshIndexTriple corners = mesh_->TriangleVertices(triangles_[index]);
            for (uint32 corner = 0; corner < 3; ++corner) {
                const uint32 vertex = corners[corner];
                const double square = DistanceSquared(positions_[vertex], center);
                if (walks_[vertex].round == round_ || !(square < reach)) {
                    continue;
                }

                walks_[vertex].round = round_;
                if (auto pushed = out.TryPushBack({vertex, math::Sqrt(square)}); !pushed) {
                    return pushed;
                }
            }
        }
    }

    return Result<void>::Success();
}

Vec3d MeshBrushSurface::NormalAt(uint32 vertex, const Vec3d& fallback) const noexcept {
    Vec3d sum;
    for (const uint32 triangle : mesh_->VertexTriangles(vertex)) {
        const MeshIndexTriple corners = mesh_->TriangleVertices(triangle);
        const uint32 own = corners.IndexOf(vertex);
        const Vec3d& at = positions_[vertex];
        const Vec3d toNext = positions_[corners[(own + 1) % 3]] - at;
        const Vec3d toLast = positions_[corners[(own + 2) % 3]] - at;
        const Vec3d area = Cross(toLast, toNext);
        // 넓이와 각의 무게다.
        sum += area * math::Atan2(area.Length(), Dot(toNext, toLast));
    }

    return UnitOr(sum, fallback);
}

MeshBrushSurface::Walk& MeshBrushSurface::WalkOf(uint32 vertex, const Vec3d& fallback) noexcept {
    Walk& walk = walks_[vertex];
    if (walk.round != round_) {
        walk = {};
        walk.round = round_;
        walk.length = NumericLimits<double>::Max();
        walk.normal = NormalAt(vertex, fallback);
    }

    return walk;
}

Result<void> MeshBrushSurface::PushFront(uint32 vertex, double length) noexcept {
    if (auto pushed = front_.TryPushBack({length, vertex}); !pushed) {
        return pushed;
    }

    algo::PushHeap(front_.View(), [](const Front& left, const Front& right) noexcept {
        return left.length > right.length;
    });
    return Result<void>::Success();
}

Result<void> MeshBrushSurface::CollectSurface(const MeshBrushHit& hit, double radius,
                                              Array<MeshBrushVertex>& out) noexcept {
    out.Clear();
    front_.Clear();
    NextRound();
    if (mesh_ == nullptr || !mesh_->IsTriangle(hit.triangle)) {
        return Result<void>::Success();
    }

    Vec3d axisX;
    Vec3d axisY;
    math::FindBestAxisVectors(hit.normal, axisX, axisY);
    const MeshIndexTriple seeds = mesh_->TriangleVertices(hit.triangle);
    for (uint32 corner = 0; corner < 3; ++corner) {
        Walk& walk = WalkOf(seeds[corner], hit.normal);
        const Vec3d offset = positions_[seeds[corner]] - hit.position;
        walk.isSeed = true;
        walk.flat = Vec2d(Dot(offset, axisX), Dot(offset, axisY));
        walk.length = walk.flat.Length();
        if (auto pushed = PushFront(seeds[corner], walk.length); !pushed) {
            return pushed;
        }
    }

    while (!front_.IsEmpty()) {
        algo::PopHeap(front_.View(), [](const Front& left, const Front& right) noexcept {
            return left.length > right.length;
        });
        const Front next = front_.Last();
        (void)front_.TryPopBack();
        if (next.length > radius * WalkReach) {
            break;
        }

        Walk& walk = walks_[next.vertex];
        if (walk.isFixed) {
            continue;
        }

        const Vec3d& at = positions_[next.vertex];
        if (!walk.isSeed) {
            // 이미 편 이웃마다, 가운데의 두 축을 그 이웃의 법선에 맞게 눕혀 좌표를 이어받는다.
            Vec2d sum;
            double total = 0.0;
            for (const uint32 neighbor : mesh_->VertexNeighbors(next.vertex)) {
                const Walk& from = walks_[neighbor];
                if (from.round != round_ || !(from.isFixed || from.isSeed)) {
                    continue;
                }

                const Vec3d offset = at - positions_[neighbor];
                const double weight = 1.0 / (offset.LengthSquared() + SmallestSquare);
                const Vec3d alongX = TurnBetween(axisX, hit.normal, from.normal);
                const Vec3d alongY = TurnBetween(axisY, hit.normal, from.normal);
                sum += (from.flat + Vec2d(Dot(offset, alongX), Dot(offset, alongY))) * weight;
                total += weight;
            }

            walk.flat = sum * (1.0 / total);
        }

        walk.isFixed = true;
        if (const double distance = walk.flat.Length(); distance < radius) {
            if (auto pushed = out.TryPushBack({next.vertex, distance}); !pushed) {
                return pushed;
            }
        }

        const double length = walk.length;
        for (const uint32 neighbor : mesh_->VertexNeighbors(next.vertex)) {
            Walk& to = WalkOf(neighbor, hit.normal);
            const double reached = length + Distance(at, positions_[neighbor]);
            if (to.isFixed || to.isSeed || !(reached < to.length)) {
                continue;
            }

            to.length = reached;
            if (auto pushed = PushFront(neighbor, reached); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

double BrushStrengthAt(double distance, double radius, double falloff) noexcept {
    const double ratio = distance / radius;
    const double inner = math::Clamp(1.0 - falloff, 0.0, 1.0);
    if (!(ratio > inner)) {
        return 1.0;
    }

    if (ratio >= 1.0) {
        return 0.0;
    }

    const double x = (ratio - inner) / (1.0 - inner);
    const double left = 1.0 - x * x;
    return left * left * left;
}

} // namespace rocks

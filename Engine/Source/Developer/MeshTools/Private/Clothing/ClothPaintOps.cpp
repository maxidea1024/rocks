#include <Core/Math/MathUtility.h>
#include <MeshTools/Clothing/ClothPaintOps.h>

namespace rocks {

namespace cloth_paint_ops {

namespace {

// 이 거리 제곱 아래는 브러시 중심으로 본다(UE KINDA_SMALL_NUMBER).
constexpr double CenterDistanceSquared = 1.0e-4;

Vec3d CornerOf(const ClothPaintSurface& surface, usize triangle, usize corner) noexcept {
    return Vec3d(surface.positions[surface.indices[triangle * 3 + corner]]);
}

double DistanceSquaredTo(const ClothPaintSurface& surface, uint32 vertex,
                         const Vec3d& point) noexcept {
    return DistanceSquared(Vec3d(surface.positions[vertex]), point);
}

// 브러시가 고를 수 있는 삼각형인지다(frontFacingOnly면 시점 쪽을 보는 것만 — UE
// SphereIntersectTriangles의 PointPlaneDist < 0). 넓이 0 삼각형은 앞면이 아니다.
bool CanPaintTriangle(const ClothPaintSurface& surface, const ClothPaintBrush& brush,
                      usize triangle) noexcept {
    if (!brush.frontFacingOnly) {
        return true;
    }

    const Vec3d a = CornerOf(surface, triangle, 0);
    const Vec3d normal =
        Cross(CornerOf(surface, triangle, 1) - a, CornerOf(surface, triangle, 2) - a);
    return Dot(Vec3d(brush.viewPosition) - a, normal) < 0.0;
}

// 브러시가 고르는 (정점, 거리 제곱)마다 use를 부른다. 정점은 쓰는 삼각형마다 되풀이된다.
template <class Use>
void ForEachBrushCorner(const ClothPaintSurface& surface, const ClothPaintBrush& brush,
                        Use&& use) noexcept {
    const Vec3d center(brush.position);
    const double radiusSquared = static_cast<double>(brush.radius) * brush.radius;
    for (usize triangle = 0; triangle < surface.indices.Size() / 3; ++triangle) {
        if (!CanPaintTriangle(surface, brush, triangle)) {
            continue;
        }

        for (usize corner = 0; corner < 3; ++corner) {
            const uint32 vertex = surface.indices[triangle * 3 + corner];
            const double distanceSquared = DistanceSquaredTo(surface, vertex, center);
            if (distanceSquared <= radiusSquared) {
                use(vertex, distanceSquared);
            }
        }
    }
}

// UE FMath::LerpStable이다(alpha 1이면 정확히 to).
float LerpStable(float from, float to, float alpha) noexcept {
    return from * (1.0f - alpha) + to * alpha;
}

// 집합까지의 가장 짧은 거리 제곱이다.
double NearestDistanceSquared(Span<const Vec3> positions, Span<const uint32> set,
                              const Vec3d& point) noexcept {
    double nearest = DistanceSquared(Vec3d(positions[set[0]]), point);
    for (const uint32 vertex : set) {
        nearest = math::Min(nearest, DistanceSquared(Vec3d(positions[vertex]), point));
    }

    return nearest;
}

bool AllInside(Span<const uint32> vertices, usize count) noexcept {
    for (const uint32 vertex : vertices) {
        if (vertex >= count) {
            return false;
        }
    }

    return true;
}

} // namespace

} // namespace cloth_paint_ops

Optional<ClothPaintHit> TraceClothPaint(const ClothPaintSurface& surface, const Vec3d& origin,
                                        const Vec3d& direction) noexcept {
    using namespace cloth_paint_ops;
    Optional<ClothPaintHit> nearest;
    double nearestDistance = 0.0;
    for (usize triangle = 0; triangle < surface.indices.Size() / 3; ++triangle) {
        const Vec3d a = CornerOf(surface, triangle, 0);
        const Vec3d b = CornerOf(surface, triangle, 1);
        const Vec3d c = CornerOf(surface, triangle, 2);
        const Vec3d normal = Cross(b - a, c - a);
        const double facing = Dot(direction, normal);
        const double length = normal.Length();
        if (length == 0.0 || facing == 0.0) {
            continue;
        }

        // direction 길이를 단위로 한 거리다(모든 삼각형이 같은 단위라 그대로 견준다).
        const double distance = Dot(a - origin, normal) / facing;
        if (!math::IsFinite(distance) || distance < 0.0 ||
            (nearest.HasValue() && distance >= nearestDistance)) {
            continue;
        }

        // 세 변이 ray의 같은 쪽이면 안이다. 변 위도 받는다(UE는 버린다 — 14.3절 1). 교점이 아니라
        // ray로 재므로 함께 쓰는 변의 값은 두 삼각형에서 부호만 반대다. 그래서 틈이 없다.
        const Vec3d fromA = a - origin;
        const Vec3d fromB = b - origin;
        const Vec3d fromC = c - origin;
        const double sideAb = Dot(direction, Cross(fromA, fromB));
        const double sideBc = Dot(direction, Cross(fromB, fromC));
        const double sideCa = Dot(direction, Cross(fromC, fromA));
        const bool inside = (sideAb >= 0.0 && sideBc >= 0.0 && sideCa >= 0.0) ||
                            (sideAb <= 0.0 && sideBc <= 0.0 && sideCa <= 0.0);
        if (!inside) {
            continue;
        }

        nearestDistance = distance;
        nearest = ClothPaintHit{.position = Vec3(origin + direction * distance),
                                .normal = Vec3(normal * (1.0 / length)),
                                .triangle = static_cast<uint32>(triangle)};
    }

    return nearest;
}

Result<void> CollectClothPaintVertices(const ClothPaintSurface& surface,
                                       const ClothPaintBrush& brush, Array<uint32>& out) noexcept {
    using namespace cloth_paint_ops;
    out.Clear();
    Array<uint8> chosen(out.GetAllocator());
    if (auto resized = chosen.TryResize(surface.positions.Size()); !resized) {
        return resized;
    }

    usize count = 0;
    ForEachBrushCorner(surface, brush, [&](uint32 vertex, double) noexcept {
        count += chosen[vertex] == 0 ? 1 : 0;
        chosen[vertex] = 1;
    });
    if (auto reserved = out.TryReserve(count); !reserved) {
        return reserved;
    }

    for (usize vertex = 0; vertex < chosen.Size(); ++vertex) {
        if (chosen[vertex] != 0) {
            (void)out.TryPushBack(static_cast<uint32>(vertex));
        }
    }

    return Result<void>::Success();
}

Optional<uint32> NearestClothPaintVertex(const ClothPaintSurface& surface,
                                         const ClothPaintBrush& brush) noexcept {
    using namespace cloth_paint_ops;
    Optional<uint32> nearest;
    double nearestSquared = 0.0;
    ForEachBrushCorner(surface, brush, [&](uint32 vertex, double distanceSquared) noexcept {
        if (!nearest.HasValue() || distanceSquared < nearestSquared ||
            (distanceSquared == nearestSquared && vertex < nearest.Value())) {
            nearest = vertex;
            nearestSquared = distanceSquared;
        }
    });
    return nearest;
}

void PaintClothVertices(const ClothPaintSurface& surface, const ClothPaintBrush& brush,
                        Span<const uint32> vertices, float paintValue,
                        Span<float> values) noexcept {
    using namespace cloth_paint_ops;
    const Vec3d center(brush.position);
    const Vec3d normal(brush.normal);
    const double radius = brush.radius;
    const double inner = radius * brush.falloff;
    for (const uint32 vertex : vertices) {
        const Vec3d offset = Vec3d(surface.positions[vertex]) - center;
        const double planarSquared = (offset - normal * Dot(offset, normal)).LengthSquared();
        if (planarSquared > radius * radius) {
            continue;
        }

        const double distance =
            planarSquared > CenterDistanceSquared ? math::Sqrt(planarSquared) : 0.0;
        double amount = 1.0;
        if (distance > inner) {
            amount = 1.0 - (distance - inner) / (radius - inner);
        }

        values[vertex] =
            LerpStable(values[vertex], paintValue, static_cast<float>(amount) * brush.strength);
    }
}

Result<void> SmoothClothVertices(const ClothPaintTopology& topology, Span<const uint32> vertices,
                                 float strength, Span<float> values) noexcept {
    using namespace cloth_paint_ops;
    if (values.Size() != topology.VertexCount() || !AllInside(vertices, values.Size())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<float> averages(topology.GetAllocator());
    if (auto reserved = averages.TryReserve(vertices.Size()); !reserved) {
        return reserved;
    }

    for (const uint32 vertex : vertices) {
        const Span<const uint32> neighbors = topology.Neighbors(vertex);
        float average = values[vertex];
        if (!neighbors.IsEmpty()) {
            float sum = 0.0f;
            for (const uint32 neighbor : neighbors) {
                sum += values[neighbor];
            }

            average = sum / static_cast<float>(neighbors.Size());
        }

        (void)averages.TryPushBack(average);
    }

    for (usize at = 0; at < vertices.Size(); ++at) {
        float& value = values[vertices[at]];
        value += (averages[at] - value) * strength;
    }

    return Result<void>::Success();
}

Result<void> FillClothVertices(const ClothPaintTopology& topology, uint32 start, float threshold,
                               float fillValue, Span<float> values) noexcept {
    if (values.Size() != topology.VertexCount() || start >= values.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 정점은 값이 채움 값이 될 때 한 번만 들어간다.
    Array<uint32> queue(topology.GetAllocator());
    if (auto reserved = queue.TryReserve(values.Size()); !reserved) {
        return reserved;
    }

    const float low = values[start] - threshold;
    const float high = values[start] + threshold;
    values[start] = fillValue;
    (void)queue.TryPushBack(start);
    for (usize at = 0; at < queue.Size(); ++at) {
        for (const uint32 neighbor : topology.Neighbors(queue[at])) {
            float& value = values[neighbor];
            if (value != fillValue && value >= low && value <= high) {
                value = fillValue;
                (void)queue.TryPushBack(neighbor);
            }
        }
    }

    return Result<void>::Success();
}

Result<void> ApplyClothGradient(Span<const Vec3> positions, Span<const uint32> starts,
                                Span<const uint32> ends, float startValue, float endValue,
                                Span<float> values) noexcept {
    using namespace cloth_paint_ops;
    if (values.Size() != positions.Size() || starts.IsEmpty() || ends.IsEmpty() ||
        !AllInside(starts, positions.Size()) || !AllInside(ends, positions.Size())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize vertex = 0; vertex < positions.Size(); ++vertex) {
        const Vec3d point(positions[vertex]);
        const double toStart = NearestDistanceSquared(positions, starts, point);
        const double toEnd = NearestDistanceSquared(positions, ends, point);
        const double sum = toStart + toEnd;
        const float ratio = sum > 0.0 ? static_cast<float>(toStart / sum) : 0.0f;
        values[vertex] = LerpStable(startValue, endValue, ratio);
    }

    return Result<void>::Success();
}

} // namespace rocks

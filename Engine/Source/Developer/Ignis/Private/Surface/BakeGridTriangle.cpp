#include "BakeGridTriangle.h"

#include "../Material/BakeSupplyCanvas.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>

// 격자 삼각형(Docs/Design/Ignis 14.9.9절 "격자 덮기", 결정 IGD59·IGD61).
namespace rocks::bake_surface {

namespace {

namespace bake_grid_triangle {

// 이보다 먼 꼭짓점의 삼각형은 덮지 않는다. 변 함수가 int64를 넘지 않는 범위다(좌표 2^28, 차 2^29,
// 곱의 차 2^59).
constexpr double MaxTexel = 1048576.0;

constexpr double Half = 0.5;

// 가장 가까운 정수다. 가운데면 짝수 쪽이다. |value| ≤ 2^28이라 모든 단계가 정확하다.
int64 RoundToEven(double value) noexcept {
    const double base = math::Floor(value);
    const double fraction = value - base;
    const int64 lower = static_cast<int64>(base);
    const bool up = fraction > Half || (fraction == Half && (lower & 1) != 0);
    return up ? lower + 1 : lower;
}

// UV 성분을 1/256 texel 정수로 바꾼다. 범위 밖이면 거짓이다.
bool ToFixed(float coordinate, uint32 side, int64& out) noexcept {
    if (!math::IsFinite(coordinate)) {
        return false;
    }

    const double texel = static_cast<double>(coordinate) * side;
    if (texel > MaxTexel || texel < -MaxTexel) {
        return false;
    }

    out = RoundToEven(texel * static_cast<double>(BakeGridSubtexels));
    return true;
}

Vec2d CornerTexel(const BakeGridTriangle& triangle, uint32 corner) noexcept {
    constexpr double Scale = static_cast<double>(BakeGridSubtexels);
    return Vec2d(static_cast<double>(triangle.x[corner]) / Scale,
                 static_cast<double>(triangle.y[corner]) / Scale);
}

// 선분 a–b에서 point에 가장 가까운 점이다.
Vec2d ClosestOnSegment(const Vec2d& a, const Vec2d& b, const Vec2d& point) noexcept {
    const double dx = b.x - a.x;
    const double dy = b.y - a.y;
    const double lengthSquared = dx * dx + dy * dy;
    if (lengthSquared == 0.0) {
        return a;
    }

    const double t =
        math::Clamp(((point.x - a.x) * dx + (point.y - a.y) * dy) / lengthSquared, 0.0, 1.0);
    return Vec2d(a.x + dx * t, a.y + dy * t);
}

} // namespace bake_grid_triangle

} // namespace

BakeGridGeometry BakeCanvasGeometry() noexcept {
    using namespace bake_material;
    static constexpr uint32 Vertices = BakeCanvasTriangles * BakeMaterialCorners;
    static constexpr uint32 Indices[Vertices] = {0, 1, 2, 3, 4, 5};
    static constexpr Vec2 Uvs[Vertices] = {BakeCanvasUvs[0][0], BakeCanvasUvs[0][1],
                                           BakeCanvasUvs[0][2], BakeCanvasUvs[1][0],
                                           BakeCanvasUvs[1][1], BakeCanvasUvs[1][2]};
    BakeGridGeometry geometry;
    geometry.indices = Span<const uint32>(Indices, Vertices);
    geometry.uvs = Span<const Vec2>(Uvs, Vertices);
    geometry.triangleCount = BakeCanvasTriangles;
    return geometry;
}

bool MakeBakeGridTriangle(const BakeGridGeometry& geometry, uint32 triangle, uint32 side,
                          BakeGridTriangle& out) noexcept {
    const usize first = static_cast<usize>(triangle) * 3;
    for (uint32 corner = 0; corner < 3; ++corner) {
        const Vec2 uv = geometry.uvs[geometry.indices[first + corner]];
        if (!bake_grid_triangle::ToFixed(uv.x, side, out.x[corner]) ||
            !bake_grid_triangle::ToFixed(uv.y, side, out.y[corner])) {
            return false;
        }
    }

    // 변 0(꼭짓점 1 → 2)의 꼭짓점 0 값이 넓이다.
    out.area = BakeGridEdge(out, 0, out.x[0], out.y[0]);
    return out.area != 0;
}

int64 BakeGridEdge(const BakeGridTriangle& triangle, uint32 edge, int64 px, int64 py) noexcept {
    const uint32 from = (edge + 1) % 3;
    const uint32 to = (edge + 2) % 3;
    return (triangle.x[to] - triangle.x[from]) * (py - triangle.y[from]) -
           (triangle.y[to] - triangle.y[from]) * (px - triangle.x[from]);
}

Vec2 BakeGridBarycentrics(const BakeGridTriangle& triangle, const Vec2d& position) noexcept {
    const Vec2d v0 = bake_grid_triangle::CornerTexel(triangle, 0);
    const Vec2d v1 = bake_grid_triangle::CornerTexel(triangle, 1);
    const Vec2d v2 = bake_grid_triangle::CornerTexel(triangle, 2);
    constexpr double Scale = static_cast<double>(BakeGridSubtexels);
    const double area = static_cast<double>(triangle.area) / (Scale * Scale);
    // 변 1은 v2 → v0, 변 2는 v0 → v1이다(BakeGridEdge와 같은 식).
    const double edge1 = (v0.x - v2.x) * (position.y - v2.y) - (v0.y - v2.y) * (position.x - v2.x);
    const double edge2 = (v1.x - v0.x) * (position.y - v0.y) - (v1.y - v0.y) * (position.x - v0.x);
    return Vec2(static_cast<float>(edge1 / area), static_cast<float>(edge2 / area));
}

Vec2d ClosestBakeGridPoint(const BakeGridTriangle& triangle, const Vec2d& position) noexcept {
    const Vec2d corners[3] = {bake_grid_triangle::CornerTexel(triangle, 0),
                              bake_grid_triangle::CornerTexel(triangle, 1),
                              bake_grid_triangle::CornerTexel(triangle, 2)};
    const double sign = triangle.area > 0 ? 1.0 : -1.0;
    bool inside = true;
    for (uint32 edge = 0; edge < 3; ++edge) {
        const Vec2d& from = corners[(edge + 1) % 3];
        const Vec2d& to = corners[(edge + 2) % 3];
        const double value =
            (to.x - from.x) * (position.y - from.y) - (to.y - from.y) * (position.x - from.x);
        inside = inside && value * sign >= 0.0;
    }

    if (inside) {
        return position;
    }

    // 거리가 같으면 앞 변의 점이다(결정적).
    Vec2d best = corners[0];
    double bestDistance = NumericLimits<double>::Max();
    for (uint32 edge = 0; edge < 3; ++edge) {
        const Vec2d point = bake_grid_triangle::ClosestOnSegment(corners[(edge + 1) % 3],
                                                                 corners[(edge + 2) % 3], position);
        const double dx = point.x - position.x;
        const double dy = point.y - position.y;
        const double distance = dx * dx + dy * dy;
        if (distance < bestDistance) {
            best = point;
            bestDistance = distance;
        }
    }

    return best;
}

} // namespace rocks::bake_surface

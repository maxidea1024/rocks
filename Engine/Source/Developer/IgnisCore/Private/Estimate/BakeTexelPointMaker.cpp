#include "BakeTexelPointMaker.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>

#include "BakeTexelWeights.h"

namespace rocks::ignis {

namespace BakeTexelPointMaker_cpp {

// texel 사각형과 겹친 넓이(texel²)가 이보다 커야 겹친 것이다. 차트가 texel 경계에 딱 맞을 때 옆
// texel이 반올림으로 켜지지 않게 한다.
constexpr double MinimumOverlapArea = 1.0 / 65536;
// 삼각형을 반평면 넷으로 자른 다각형의 최대 꼭짓점 수다.
constexpr usize MaxClippedVertices = 7;

struct ClippedPolygon {
    Vec2d vertices[MaxClippedVertices];
    usize count = 0;
};

// axis(0 = x, 1 = y) 성분이 limit의 side(+1 이상, −1 이하) 쪽인 부분만 남긴다.
ClippedPolygon ClipHalfPlane(const ClippedPolygon& input, uint32 axis, double limit,
                             double side) noexcept {
    ClippedPolygon out;
    for (usize index = 0; index < input.count; ++index) {
        const Vec2d& from = input.vertices[index];
        const Vec2d& to = input.vertices[(index + 1) % input.count];
        const double fromDistance = side * ((axis == 0 ? from.x : from.y) - limit);
        const double toDistance = side * ((axis == 0 ? to.x : to.y) - limit);
        if (fromDistance >= 0.0 && out.count < MaxClippedVertices) {
            out.vertices[out.count] = from;
            ++out.count;
        }

        const bool crosses = (fromDistance >= 0.0) != (toDistance >= 0.0);
        if (crosses && out.count < MaxClippedVertices) {
            const double t = fromDistance / (fromDistance - toDistance);
            out.vertices[out.count] =
                Vec2d(from.x + (to.x - from.x) * t, from.y + (to.y - from.y) * t);
            ++out.count;
        }
    }

    return out;
}

double DoubleAreaOf(const ClippedPolygon& polygon) noexcept {
    double sum = 0.0;
    for (usize index = 2; index < polygon.count; ++index) {
        sum += BakeTexelEdge(polygon.vertices[0], polygon.vertices[index - 1],
                             polygon.vertices[index]);
    }

    return math::Abs(sum);
}

double DistanceSquaredOf(const Vec2d& left, const Vec2d& right) noexcept {
    const double x = left.x - right.x;
    const double y = left.y - right.y;
    return x * x + y * y;
}

// 선분 위에서 point와 가장 가까운 점이다.
Vec2d ClosestOnSegment(const Vec2d& from, const Vec2d& to, const Vec2d& point) noexcept {
    const double x = to.x - from.x;
    const double y = to.y - from.y;
    const double lengthSquared = x * x + y * y;
    if (!(lengthSquared > 0.0)) {
        return from;
    }

    const double along = ((point.x - from.x) * x + (point.y - from.y) * y) / lengthSquared;
    const double t = math::Min(math::Max(along, 0.0), 1.0);
    return Vec2d(from.x + x * t, from.y + y * t);
}

// 삼각형에서 두 모서리가 low와 high인 사각형 안의 부분이다.
ClippedPolygon ClipToBox(const BakeTexelTriangle& triangle, const Vec2d& low,
                         const Vec2d& high) noexcept {
    ClippedPolygon polygon;
    for (const Vec2d& corner : triangle.corners) {
        polygon.vertices[polygon.count] = corner;
        ++polygon.count;
    }

    polygon = ClipHalfPlane(polygon, 0, low.x, 1.0);
    polygon = ClipHalfPlane(polygon, 0, high.x, -1.0);
    polygon = ClipHalfPlane(polygon, 1, low.y, 1.0);
    return ClipHalfPlane(polygon, 1, high.y, -1.0);
}

bool IsNearEdge(const BakeTexelTriangle& triangle, const Vec2d& point, double inset) noexcept {
    for (uint32 corner = 0; corner < 3; ++corner) {
        const Vec2d& from = triangle.corners[corner];
        const Vec2d& to = triangle.corners[(corner + 1) % 3];
        // 변까지의 거리 × 변의 길이다.
        const double scaled = BakeTexelEdge(from, to, point);
        if (scaled * scaled < inset * inset * DistanceSquaredOf(from, to)) {
            return true;
        }
    }

    return false;
}

// 변에 가까운 점을 삼각형 안쪽으로 옮긴다. 축에 나란한 변 위의 점은 inset만큼 안으로 들어가고,
// 기울어진 변과 꼭짓점에서는 조금 덜 들어간다. 둘레의 작은 상자와 삼각형이 겹친 부분의
// 무게중심이라, 길고 얇은 삼각형에서도 inset의 두 배보다 멀리 가지 않는다.
Vec2d InsetFromEdges(const BakeTexelTriangle& triangle, const Vec2d& point, double inset) noexcept {
    if (!IsNearEdge(triangle, point, inset)) {
        return point;
    }

    // 상자의 반폭이다.
    const double extent = 2.0 * inset;
    const ClippedPolygon polygon = ClipToBox(triangle, Vec2d(point.x - extent, point.y - extent),
                                             Vec2d(point.x + extent, point.y + extent));
    double areaSum = 0.0;
    Vec2d weighted;
    for (usize index = 2; index < polygon.count; ++index) {
        const Vec2d& a = polygon.vertices[0];
        const Vec2d& b = polygon.vertices[index - 1];
        const Vec2d& c = polygon.vertices[index];
        const double area = BakeTexelEdge(a, b, c);
        areaSum += area;
        // 상자 중심 기준으로 더해 자릿수를 지킨다.
        weighted.x += area * ((a.x - point.x) + (b.x - point.x) + (c.x - point.x));
        weighted.y += area * ((a.y - point.y) + (b.y - point.y) + (c.y - point.y));
    }

    if (areaSum == 0.0) {
        return point;
    }

    return Vec2d(point.x + weighted.x / (3.0 * areaSum), point.y + weighted.y / (3.0 * areaSum));
}

} // namespace BakeTexelPointMaker_cpp

bool FindNearestBakeTexelPoint(const BakeTexelTriangle& triangle, uint32 x, uint32 y,
                               BakeNearestTexelPoint& out) noexcept {
    using namespace BakeTexelPointMaker_cpp;
    const ClippedPolygon polygon = ClipToBox(triangle, Vec2d(x, y), Vec2d(x + 1.0, y + 1.0));
    if (polygon.count < 3 || !(DoubleAreaOf(polygon) > 2.0 * MinimumOverlapArea)) {
        return false;
    }

    const Vec2d center(x + 0.5, y + 0.5);
    if (BakeTexelWeightsAt(triangle, center).IsInside()) {
        out.point = center;
        out.distanceSquared = 0.0;
        return true;
    }

    out.distanceSquared = NumericLimits<double>::Max();
    for (usize index = 0; index < polygon.count; ++index) {
        const Vec2d point = ClosestOnSegment(polygon.vertices[index],
                                             polygon.vertices[(index + 1) % polygon.count], center);
        const double distance = DistanceSquaredOf(point, center);
        if (distance < out.distanceSquared) {
            out.distanceSquared = distance;
            out.point = point;
        }
    }

    return true;
}

BakeTexelPoint BakeTexelPointMaker::MakePoint(uint32 triangle, const Vec2d& at,
                                              double edgeInset) const noexcept {
    BakeTexelTriangle texels;
    (void)reader_.Read(triangle, texels);
    BakeTexelWeights weights =
        BakeTexelWeightsAt(texels, BakeTexelPointMaker_cpp::InsetFromEdges(texels, at, edgeInset));
    // 아주 얇은 삼각형에서는 반올림으로 조금 벗어날 수 있다.
    for (double& weight : weights.values) {
        weight = math::Max(weight, 0.0);
    }

    const double sum = weights.Sum();
    BakeTexelPoint out;
    out.triangle = triangle;
    out.weightB = sum > 0.0 ? static_cast<float>(weights.values[1] / sum) : 0.0f;
    out.weightC = sum > 0.0 ? static_cast<float>(weights.values[2] / sum) : 0.0f;
    out.position =
        BlendBakeTriangle(reader_.WorldCorner(triangle, 0), reader_.WorldCorner(triangle, 1),
                          reader_.WorldCorner(triangle, 2), out.weightB, out.weightC);
    out.geometricNormal = Vec3(reader_.FrontOf(triangle).NormalizedOr(Vec3d::UnitZ()));
    out.shadingNormal = BakeShadingNormal(*mesh_, *instance_, triangle, out.weightB, out.weightC,
                                          out.geometricNormal);
    return out;
}

} // namespace rocks::ignis

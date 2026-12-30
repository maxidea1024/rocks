#include <MeshTools/Collision/CollisionFit.h>
#include <MeshTools/Collision/CollisionHull.h>

#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Shapes.h>

namespace rocks {

namespace collision_fit_file {

namespace {

// 상자 반폭의 하한이다. UE는 물리 형상을 만들 때 UE_KINDA_SMALL_NUMBER로 올린다.
constexpr double MinFitBoxHalfExtent = 1.0e-4;
// 직선과 구의 판별식이 이 값 이하면 만나지 않는 것으로 본다(UE_KINDA_SMALL_NUMBER).
constexpr double LineSphereTolerance = 1.0e-4;
// 캡슐 길이를 한 번에 늘리는 하한이다(UE CalcBoundingSphyl — 같은 점을 다시 보지 않게).
constexpr double MinCapsuleGrowth = 1.0e-6;
// k-DOP 평면을 점 밖으로 미는 거리와 꼭짓점을 합치는 거리다(cm — UE FitKDOPVertices3 기본값).
constexpr double KDopInflate = 0.1;
constexpr double KDopVertexSnap = 0.1;
// 부피가 있는 형상의 최소 꼭짓점·평면 수와 다각형의 최소 꼭짓점 수다.
constexpr usize MinSolidVertices = 4;
constexpr usize MinPolygonVertices = 3;

// 1/√2와 1/√3이다.
constexpr double KDopEdge = 0.7071067811865475244;
constexpr double KDopCorner = 0.5773502691896257645;

// UE GeomFitUtils.h의 방향과 순서다. 앞 여섯은 축, 다음 넷씩은 X·Y·Z와 나란한 모서리, 끝 여덟은
// 꼭짓점 쪽이다.
constexpr Vec3d KDopDirections[] = {Vec3d(1.0, 0.0, 0.0),
                                    Vec3d(-1.0, 0.0, 0.0),
                                    Vec3d(0.0, 1.0, 0.0),
                                    Vec3d(0.0, -1.0, 0.0),
                                    Vec3d(0.0, 0.0, 1.0),
                                    Vec3d(0.0, 0.0, -1.0),
                                    Vec3d(0.0, KDopEdge, KDopEdge),
                                    Vec3d(0.0, -KDopEdge, -KDopEdge),
                                    Vec3d(0.0, KDopEdge, -KDopEdge),
                                    Vec3d(0.0, -KDopEdge, KDopEdge),
                                    Vec3d(KDopEdge, 0.0, KDopEdge),
                                    Vec3d(-KDopEdge, 0.0, -KDopEdge),
                                    Vec3d(KDopEdge, 0.0, -KDopEdge),
                                    Vec3d(-KDopEdge, 0.0, KDopEdge),
                                    Vec3d(KDopEdge, KDopEdge, 0.0),
                                    Vec3d(-KDopEdge, -KDopEdge, 0.0),
                                    Vec3d(KDopEdge, -KDopEdge, 0.0),
                                    Vec3d(-KDopEdge, KDopEdge, 0.0),
                                    Vec3d(KDopCorner, KDopCorner, KDopCorner),
                                    Vec3d(KDopCorner, KDopCorner, -KDopCorner),
                                    Vec3d(KDopCorner, -KDopCorner, KDopCorner),
                                    Vec3d(KDopCorner, -KDopCorner, -KDopCorner),
                                    Vec3d(-KDopCorner, KDopCorner, KDopCorner),
                                    Vec3d(-KDopCorner, KDopCorner, -KDopCorner),
                                    Vec3d(-KDopCorner, -KDopCorner, KDopCorner),
                                    Vec3d(-KDopCorner, -KDopCorner, -KDopCorner)};
constexpr usize KDopMaxPlanes = sizeof(KDopDirections) / sizeof(KDopDirections[0]);
constexpr usize KDopAxisPlanes = 6;
constexpr usize KDopEdgePlanes = 4;
// 다각형 하나의 꼭짓점 상한이다. 네 꼭짓점에서 시작해 평면마다 하나까지 는다.
constexpr usize KDopMaxPolygon = 4 + KDopMaxPlanes;

struct KDopPlane {
    Vec3d normal;
    double distance = 0.0;

    double DistanceTo(const Vec3d& point) const noexcept {
        return Dot(normal, point) - distance;
    }
};

// 고정 크기 볼록 다각형이다.
struct KDopPolygon {
    Vec3d points[KDopMaxPolygon];
    usize count = 0;

    void Add(const Vec3d& point) noexcept {
        if (count < KDopMaxPolygon) {
            points[count++] = point;
        }
    }
};

Vec3d FitPoint(const CollisionFitPoints& points, usize index) noexcept {
    const Vec3& position = points.positions[index];
    return Vec3d(static_cast<double>(position.x) * points.scale.x,
                 static_cast<double>(position.y) * points.scale.y,
                 static_cast<double>(position.z) * points.scale.z);
}

// 배율을 곱한 점들의 상자다. 점이 없거나 유한하지 않은 점이 있으면 거짓이다.
bool FitBounds(const CollisionFitPoints& points, Box<double>& out) noexcept {
    if (points.positions.IsEmpty()) {
        return false;
    }

    Box<double> bounds = Box<double>::Empty();
    for (usize index = 0; index < points.positions.Size(); ++index) {
        const Vec3d point = FitPoint(points, index);
        if (!point.IsFinite()) {
            return false;
        }

        bounds.min = ComponentMin(bounds.min, point);
        bounds.max = ComponentMax(bounds.max, point);
    }

    out = bounds;
    return true;
}

// 구 후보다. 반지름은 UE와 같이 float로 셈한다.
struct FitBall {
    Vec3d center;
    float radius = 0.0f;
};

// Ritter 1990이다(UE CalcBoundingSphere): 축마다 양 끝 점을 찾아 가장 먼 짝에서 시작하고, 밖의
// 점마다 구를 넓힌다.
FitBall FitRitterBall(const CollisionFitPoints& points) noexcept {
    const Vec3d first = FitPoint(points, 0);
    Vec3d low[3] = {first, first, first};
    Vec3d high[3] = {first, first, first};
    for (usize index = 1; index < points.positions.Size(); ++index) {
        const Vec3d point = FitPoint(points, index);
        const double value[3] = {point.x, point.y, point.z};
        const double lowest[3] = {low[0].x, low[1].y, low[2].z};
        const double highest[3] = {high[0].x, high[1].y, high[2].z};
        for (usize axis = 0; axis < 3; ++axis) {
            if (value[axis] < lowest[axis]) {
                low[axis] = point;
            } else if (value[axis] > highest[axis]) {
                high[axis] = point;
            }
        }
    }

    FitBall ball{.center = first};
    double farthest = 0.0;
    for (usize axis = 0; axis < 3; ++axis) {
        const Vec3d span = high[axis] - low[axis];
        const double lengthSquared = Dot(span, span);
        if (lengthSquared > farthest) {
            farthest = lengthSquared;
            ball.center = low[axis] + span * 0.5;
        }
    }

    const Vec3d extents(high[0].x - low[0].x, high[1].y - low[1].y, high[2].z - low[2].z);
    ball.radius = static_cast<float>(0.5 * extents.MaxComponent());
    for (usize index = 0; index < points.positions.Size(); ++index) {
        const Vec3d toPoint = FitPoint(points, index) - ball.center;
        const double distance = math::Sqrt(Dot(toPoint, toPoint));
        if (distance > static_cast<double>(ball.radius)) {
            ball.radius = static_cast<float>(0.5 * (static_cast<double>(ball.radius) + distance));
            ball.center += toPoint * ((distance - static_cast<double>(ball.radius)) / distance);
        }
    }

    return ball;
}

// 상자 중심에서 가장 먼 점까지다(UE CalcBoundingSphere2).
FitBall FitCenteredBall(const CollisionFitPoints& points, const Box<double>& bounds) noexcept {
    const Vec3d center = bounds.Center();
    double farthest = 0.0;
    for (usize index = 0; index < points.positions.Size(); ++index) {
        const Vec3d toPoint = FitPoint(points, index) - center;
        farthest = math::Max(farthest, Dot(toPoint, toPoint));
    }

    return {.center = center, .radius = static_cast<float>(math::Sqrt(farthest))};
}

// 구(중심 (0, 0, sphereZ))에서 직선 위 가까운 점의 Z다(UE FMath::SphereDistToLine). 직선은
// origin에서 Z 방향 directionZ(±1)로 간다.
double LineSphereZ(double sphereZ, double radius, const Vec3d& origin, double directionZ) noexcept {
    const Vec3d toSphere = Vec3d(0.0, 0.0, sphereZ) - origin;
    const double b = -2.0 * directionZ * toSphere.z;
    const double c = Dot(toSphere, toSphere) - radius * radius;
    const double discriminant = b * b - 4.0 * c;
    if (discriminant <= LineSphereTolerance) {
        // 만나지 않는다. 직선에서 구 중심에 가장 가까운 점 쪽의 구 표면이다. 그 점은 구 중심과
        // 높이가 같으므로 Z도 같다.
        return sphereZ;
    }

    const double root = math::Sqrt(discriminant);
    const double t1 = (-b + root) * 0.5;
    const double t2 = (-b - root) * 0.5;
    const double t = math::Abs(t1) == math::Abs(t2)  ? math::Abs(t1)
                     : math::Abs(t1) < math::Abs(t2) ? t1
                                                     : t2;
    return origin.z + t * directionZ;
}

// polygon에서 plane 안쪽(거리 ≤ 0)만 남긴다(UE CurveUtil::ClipConvexToPlane).
void ClipPolygon(const KDopPlane& plane, KDopPolygon& polygon) noexcept {
    KDopPolygon kept;
    if (polygon.count == 0) {
        return;
    }

    Vec3d previous = polygon.points[polygon.count - 1];
    double previousInside = -plane.DistanceTo(previous);
    for (usize index = 0; index < polygon.count; ++index) {
        const Vec3d current = polygon.points[index];
        const double inside = -plane.DistanceTo(current);
        if ((inside >= 0.0 && previousInside < 0.0 && inside > 0.0) ||
            (inside < 0.0 && previousInside > 0.0)) {
            const double t = inside / (inside - previousInside);
            kept.Add(current + (previous - current) * t);
        }

        if (inside >= 0.0) {
            kept.Add(current);
        }

        previous = current;
        previousInside = inside;
    }

    polygon = kept;
}

// normal에 수직인 두 축이다(UE VectorUtil::MakePerpVectors — Duff 외).
void MakePerpendicular(const Vec3d& normal, Vec3d& first, Vec3d& second) noexcept {
    const double sign = normal.z < 0.0 ? -1.0 : 1.0;
    const double a = 1.0 / (1.0 + sign * normal.z);
    const double b = normal.x * normal.y * a;
    first = Vec3d(1.0 - normal.x * normal.x * a, -b, -sign * normal.x);
    second = Vec3d(-sign * b, sign * (1.0 - normal.y * normal.y * a), -normal.y);
}

// 이 묶음이 KDopDirections의 index번 방향을 쓰는가다.
bool UsesDirection(CollisionKDop directions, usize index) noexcept {
    if (index < KDopAxisPlanes || directions == CollisionKDop::TwentySix) {
        return true;
    }

    const usize group = (index - KDopAxisPlanes) / KDopEdgePlanes;
    switch (directions) {
    case CollisionKDop::TenX:
        return group == 0;
    case CollisionKDop::TenY:
        return group == 1;
    case CollisionKDop::TenZ:
        return group == 2;
    default:
        return group < 3;
    }
}

// 평면 work 위의 면 다각형이다: 큰 정사각형을 나머지 평면으로 자른다.
KDopPolygon FacePolygon(Span<const KDopPlane> planes, usize work, const Vec3d& center,
                        double reach) noexcept {
    const KDopPlane& plane = planes[work];
    Vec3d axisX;
    Vec3d axisY;
    MakePerpendicular(plane.normal, axisX, axisY);
    const Vec3d onPlane = center - plane.normal * plane.DistanceTo(center);
    KDopPolygon polygon;
    polygon.Add(onPlane + axisX * reach + axisY * reach);
    polygon.Add(onPlane - axisX * reach + axisY * reach);
    polygon.Add(onPlane - axisX * reach - axisY * reach);
    polygon.Add(onPlane + axisX * reach - axisY * reach);
    for (usize cut = 0; cut < planes.Size() && polygon.count >= MinPolygonVertices; ++cut) {
        if (cut != work) {
            ClipPolygon(planes[cut], polygon);
        }
    }

    return polygon;
}

// point에 가까운 꼭짓점이 없으면 vertices에 더한다.
Result<void> AddSnapped(const Vec3d& point, Array<Vec3d>& vertices) noexcept {
    for (const Vec3d& vertex : vertices) {
        const Vec3d offset = point - vertex;
        if (Dot(offset, offset) < KDopVertexSnap * KDopVertexSnap) {
            return Result<void>::Success();
        }
    }

    return vertices.TryPushBack(point);
}

Result<bool> BuildKDop(Span<const KDopPlane> planes, const Box<double>& bounds,
                       ConvexGeometry& out) noexcept {
    const Vec3d size = bounds.max - bounds.min;
    // 아주 작은 메시에서도 밀어낸 평면의 면을 다 덮게, 민 거리를 더한다(UE는 대각선 길이만 쓴다).
    const double reach = math::Sqrt(Dot(size, size)) + 4.0 * KDopInflate;
    for (usize work = 0; work < planes.Size(); ++work) {
        const KDopPolygon polygon = FacePolygon(planes, work, bounds.Center(), reach);
        for (usize index = 0; index < polygon.count; ++index) {
            if (auto added = AddSnapped(polygon.points[index], out.vertices); !added) {
                return Result<bool>::Failure(added.Error());
            }
        }
    }

    if (out.vertices.Size() < MinSolidVertices) {
        return Result<bool>::Success(false);
    }

    return BuildCollisionHullTriangles(out.vertices.View(), out.indices);
}

} // namespace

} // namespace collision_fit_file

using namespace collision_fit_file;

bool FitCollisionBox(const CollisionFitPoints& points, CollisionBox& out) noexcept {
    Box<double> bounds;
    if (!FitBounds(points, bounds)) {
        return false;
    }

    out.center = bounds.Center();
    out.rotation = Rotator<double>();
    out.size = ComponentMax(bounds.max - bounds.min, Vec3d::Splat(2.0 * MinFitBoxHalfExtent));
    return true;
}

bool FitCollisionSphere(const CollisionFitPoints& points, CollisionSphere& out) noexcept {
    Box<double> bounds;
    if (!FitBounds(points, bounds)) {
        return false;
    }

    const FitBall ritter = FitRitterBall(points);
    const FitBall centered = FitCenteredBall(points, bounds);
    const FitBall& best = ritter.radius < centered.radius ? ritter : centered;
    if (!(best.radius > 0.0f) || !math::IsFinite(best.radius)) {
        return false;
    }

    out.center = best.center;
    out.radius = best.radius;
    return true;
}

bool FitCollisionCapsule(const CollisionFitPoints& points, CollisionCapsule& out) noexcept {
    Box<double> bounds;
    if (!FitBounds(points, bounds)) {
        return false;
    }

    Vec3d extents = bounds.HalfExtents();
    const double longest = extents.MaxComponent();
    Rotator<double> rotation;
    if (longest == extents.x) {
        rotation = Rotator<double>(90.0, 0.0, 0.0);
        extents.x = 0.0;
    } else if (longest == extents.y) {
        rotation = Rotator<double>(0.0, 0.0, 90.0);
        extents.y = 0.0;
    } else {
        extents.z = 0.0;
    }

    const Vec3d center = bounds.Center();
    const Quatd toWorld = rotation.ToQuaternion();
    float radius = static_cast<float>(extents.MaxComponent());
    for (usize index = 0; index < points.positions.Size(); ++index) {
        const Vec3d local = toWorld.UnrotateVector(FitPoint(points, index) - center);
        const double distance = math::Sqrt(local.x * local.x + local.y * local.y);
        if (distance > static_cast<double>(radius)) {
            radius = static_cast<float>(0.5 * (static_cast<double>(radius) + distance));
        }
    }

    double halfLength = math::Max(0.0, longest - static_cast<double>(radius));
    for (usize index = 0; index < points.positions.Size(); ++index) {
        const Vec3d local = toWorld.UnrotateVector(FitPoint(points, index) - center);
        if (math::Abs(local.z) <= halfLength) {
            continue;
        }

        const double sign = local.z < 0.0 ? -1.0 : 1.0;
        const Vec3d fromCap = local - Vec3d(0.0, 0.0, sign * halfLength);
        const double reach = static_cast<double>(radius);
        if (Dot(fromCap, fromCap) > reach * reach) {
            const double touch = LineSphereZ(sign * halfLength, reach, local, -sign);
            halfLength += math::Max(math::Abs(local.z - touch), MinCapsuleGrowth);
        }
    }

    const float length = static_cast<float>(halfLength * 2.0);
    if (!(radius > 0.0f) || !math::IsFinite(radius) || !math::IsFinite(length)) {
        return false;
    }

    out.center = center;
    out.rotation = rotation;
    out.radius = radius;
    out.length = length;
    return true;
}

Result<bool> FitCollisionKDop(const CollisionFitPoints& points, CollisionKDop directions,
                              ConvexGeometry& out) noexcept {
    out.vertices.Clear();
    out.indices.Clear();
    Box<double> bounds;
    if (!FitBounds(points, bounds)) {
        return Result<bool>::Success(false);
    }

    KDopPlane planes[KDopMaxPlanes];
    usize planeCount = 0;
    for (usize direction = 0; direction < KDopMaxPlanes; ++direction) {
        if (!UsesDirection(directions, direction)) {
            continue;
        }

        const Vec3d& normal = KDopDirections[direction];
        double farthest = Dot(normal, FitPoint(points, 0));
        for (usize index = 1; index < points.positions.Size(); ++index) {
            farthest = math::Max(farthest, Dot(normal, FitPoint(points, index)));
        }

        planes[planeCount++] = {.normal = normal, .distance = farthest + KDopInflate};
    }

    auto built = BuildKDop(Span<const KDopPlane>(planes, planeCount), bounds, out);
    if (!built || !built.Value()) {
        out.vertices.Clear();
        out.indices.Clear();
    }

    return built;
}

} // namespace rocks

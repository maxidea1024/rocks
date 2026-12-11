// 빌드 입력 형상과 area modifier 모양 도우미(Docs/Design/Navigation 2.4·2.6절 — UE
// FAreaNavModifier 생성자·SetBox·FillConvexNavAreaData, NavigationModifier.cpp:337–620).
#include "NavValidation.h"

#include <Base/NumericLimits.h>
#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Navigation/NavAreaTable.h>
#include <Navigation/NavGeometry.h>
#include <Navigation/NavigationAllocator.h>

namespace rocks {

namespace {

// 상자 회전이 축 정렬로 보는 90° 배수와의 차이(도)다(UE IsAngleMatching AngleThreshold).
constexpr double NavAlignedAngleThreshold = 1.0;
constexpr double NavQuarterTurn = 90.0;
// 원기둥 Z축이 수직으로 보는 |Z·위| 와 1의 차이다(UE UE_KINDA_SMALL_NUMBER).
constexpr double NavVerticalTolerance = 1.0e-4;
// 이보다 가까운 수평 점은 하나로 합친다(UE CONVEX_HULL_POINTS_MIN_DISTANCE_SQ — 4 cm).
constexpr double NavHullPointMinDistanceSquared = 16.0;
// hull 꼭짓점 하한이다(UE MIN_NUM_POINTS — GrowConvexHull이 3점 이상을 요구한다).
constexpr usize NavMinHullPoints = 3;
// 상자 꼭짓점 수다.
constexpr usize NavBoxCorners = 8;

// 회전 각이 90° 배수에서 1° 안인지다(UE IsAngleMatching — Fmod(|각|, 90)).
bool IsAxisAlignedAngle(double degrees) noexcept {
    const double remainder = math::Fmod(math::Abs(degrees), NavQuarterTurn);
    return remainder < NavAlignedAngleThreshold ||
           NavQuarterTurn - remainder < NavAlignedAngleThreshold;
}

bool IsValidModifierBox(const Box<double>& box) noexcept {
    return navigation::IsFiniteVector(box.min) && navigation::IsFiniteVector(box.max) &&
           box.min.x <= box.max.x && box.min.y <= box.max.y && box.min.z <= box.max.z;
}

bool IsValidModifierArea(uint8 area, int replaceArea) noexcept {
    return area < NavMaxAreas &&
           (replaceArea == NavNoReplaceArea ||
            (replaceArea >= 0 && replaceArea < static_cast<int>(NavMaxAreas)));
}

Result<void> Fail(ErrorCode error) noexcept {
    return Result<void>::Failure(error);
}

// 2D convex hull을 반시계 순서로 points 앞에 남긴다(Andrew monotone chain — 일직선 점 제외).
// 결과 점 수를 돌려준다. hull은 points.Size() + 1개까지 쓰므로 그만큼 잡혀 있어야 한다.
usize ConvexHull2D(Array<Vec2d>& points, Array<Vec2d>& hull) noexcept {
    algo::Sort(points.View(), [](const Vec2d& a, const Vec2d& b) noexcept {
        return a.x != b.x ? a.x < b.x : a.y < b.y;
    });
    const usize count = points.Size();
    if (count < NavMinHullPoints) {
        return 0;
    }

    usize size = 0;
    for (usize i = 0; i < count; ++i) {
        while (size >= 2 &&
               Cross(hull[size - 1] - hull[size - 2], points[i] - hull[size - 2]) <= 0.0) {
            --size;
        }

        hull[size++] = points[i];
    }

    const usize lower = size + 1;
    for (usize i = count - 1; i > 0; --i) {
        const Vec2d& point = points[i - 1];
        while (size >= lower &&
               Cross(hull[size - 1] - hull[size - 2], point - hull[size - 2]) <= 0.0) {
            --size;
        }

        hull[size++] = point;
    }

    // 마지막 점은 첫 점과 같다.
    return size > 0 ? size - 1 : 0;
}

} // namespace

NavGeometry::NavGeometry() noexcept
    : vertices(NavigationAllocator()), indices(NavigationAllocator()),
      modifiers(NavigationAllocator()), modifierPoints(NavigationAllocator()),
      links(NavigationAllocator()) {
}

Result<void> NavGeometry::AddLink(const NavOffMeshLink& link) noexcept {
    if (!navigation::IsFiniteVector(link.start) || !navigation::IsFiniteVector(link.end) ||
        !math::IsFinite(link.radius) || link.radius < 0.0) {
        return Fail(ErrorCode::InvalidArgument);
    }

    if (!links.TryPushBack(link)) {
        return Fail(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

Result<void> NavGeometry::AddTriangle(const Vec3d& a, const Vec3d& b, const Vec3d& c) noexcept {
    const usize base = vertices.Size();
    if (base > static_cast<usize>(NumericLimits<uint32>::Max()) - 3) {
        return Fail(ErrorCode::Overflow);
    }

    if (!vertices.TryEnsureCapacity(base + 3) || !indices.TryEnsureCapacity(indices.Size() + 3)) {
        return Fail(ErrorCode::OutOfMemory);
    }

    // 용량을 잡았으므로 아래 추가는 실패하지 않는다.
    (void)vertices.TryPushBack(a);
    (void)vertices.TryPushBack(b);
    (void)vertices.TryPushBack(c);
    const uint32 first = static_cast<uint32>(base);
    (void)indices.TryPushBack(first);
    (void)indices.TryPushBack(first + 1);
    (void)indices.TryPushBack(first + 2);
    return Result<void>::Success();
}

Result<void> NavGeometry::AddBoxModifier(const Box<double>& localBox, const Transform& toWorld,
                                         uint8 area, int replaceArea) noexcept {
    if (!IsValidModifierBox(localBox) || !toWorld.IsValid() ||
        !IsValidModifierArea(area, replaceArea)) {
        return Fail(ErrorCode::InvalidArgument);
    }

    auto rotation = Rotator<double>::TryFromQuaternion(toWorld.rotation);
    if (!rotation) {
        return Fail(ErrorCode::InvalidArgument);
    }

    // UE SetBox 꼭짓점 순서다(Dir = (i/4, i/2, i) 홀짝 → ±1).
    const Vec3d center = (localBox.min + localBox.max) * 0.5;
    const Vec3d extent = (localBox.max - localBox.min) * 0.5;
    Vec3d corners[NavBoxCorners];
    for (usize i = 0; i < NavBoxCorners; ++i) {
        const Vec3d direction((i / 4) % 2 != 0 ? 1.0 : -1.0, (i / 2) % 2 != 0 ? 1.0 : -1.0,
                              i % 2 != 0 ? 1.0 : -1.0);
        corners[i] = toWorld.TransformPoint(center + extent * direction);
        if (!navigation::IsFiniteVector(corners[i])) {
            return Fail(ErrorCode::InvalidArgument);
        }
    }

    const Rotator<double>& angles = rotation.Value();
    if (!IsAxisAlignedAngle(angles.pitch) || !IsAxisAlignedAngle(angles.yaw) ||
        !IsAxisAlignedAngle(angles.roll)) {
        return AddWorldConvex(Span<const Vec3d>(corners, NavBoxCorners), area, replaceArea);
    }

    NavAreaModifier modifier;
    modifier.shape = NavAreaShape::Box;
    modifier.bounds = Box<double>(corners[0], corners[0]);
    for (const Vec3d& corner : corners) {
        modifier.bounds.min = Vec3d(math::Min(modifier.bounds.min.x, corner.x),
                                    math::Min(modifier.bounds.min.y, corner.y),
                                    math::Min(modifier.bounds.min.z, corner.z));
        modifier.bounds.max = Vec3d(math::Max(modifier.bounds.max.x, corner.x),
                                    math::Max(modifier.bounds.max.y, corner.y),
                                    math::Max(modifier.bounds.max.z, corner.z));
    }

    modifier.area = area;
    modifier.replaceArea = replaceArea;
    if (!modifiers.TryPushBack(modifier)) {
        return Fail(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

Result<void> NavGeometry::AddCylinderModifier(double radius, double height,
                                              const Transform& toWorld, uint8 area,
                                              int replaceArea) noexcept {
    if (!math::IsFinite(radius) || !math::IsFinite(height) || radius < 0.0 || height < 0.0 ||
        !toWorld.IsValid() || !IsValidModifierArea(area, replaceArea)) {
        return Fail(ErrorCode::InvalidArgument);
    }

    const Vec3d axis = toWorld.TransformDirection(Vec3d::UnitZ());
    if (math::Abs(math::Abs(axis.z) - 1.0) > NavVerticalTolerance) {
        // 수직이 아니면 같은 크기 상자다(밑면이 원점 — UE 중심 (0, 0, h/2)·반 크기 (r, r, h/2)).
        const Box<double> local(Vec3d(-radius, -radius, 0.0), Vec3d(radius, radius, height));
        return AddBoxModifier(local, toWorld, area, replaceArea);
    }

    const double scaledRadius =
        radius * math::Max(math::Abs(toWorld.scale.x), math::Abs(toWorld.scale.y));
    const double scaledHeight = height * math::Abs(toWorld.scale.z);
    const Vec3d origin = toWorld.translation;
    // 원기둥 축(회전한 Z에 scale.z 부호)이 아래면 밑면은 원점에서 높이만큼 아래다(UE는 원점 위를
    // 칠한다 — 4.4절 차이 18). 거울 scale.z도 같다.
    const double base = axis.z * toWorld.scale.z >= 0.0 ? origin.z : origin.z - scaledHeight;
    NavAreaModifier modifier;
    modifier.shape = NavAreaShape::Cylinder;
    modifier.bounds =
        Box<double>(Vec3d(origin.x - scaledRadius, origin.y - scaledRadius, base),
                    Vec3d(origin.x + scaledRadius, origin.y + scaledRadius, base + scaledHeight));
    modifier.radius = scaledRadius;
    modifier.area = area;
    modifier.replaceArea = replaceArea;
    if (!IsValidModifierBox(modifier.bounds) || !math::IsFinite(scaledRadius)) {
        return Fail(ErrorCode::InvalidArgument);
    }

    if (!modifiers.TryPushBack(modifier)) {
        return Fail(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

Result<void> NavGeometry::AddConvexModifier(Span<const Vec3d> points, const Transform& toWorld,
                                            uint8 area, int replaceArea) noexcept {
    if (!toWorld.IsValid() || !IsValidModifierArea(area, replaceArea)) {
        return Fail(ErrorCode::InvalidArgument);
    }

    Array<Vec3d> world(NavigationAllocator());
    if (!world.TryReserve(points.Size())) {
        return Fail(ErrorCode::OutOfMemory);
    }

    for (const Vec3d& point : points) {
        const Vec3d moved = toWorld.TransformPoint(point);
        if (!navigation::IsFiniteVector(point) || !navigation::IsFiniteVector(moved)) {
            return Fail(ErrorCode::InvalidArgument);
        }

        (void)world.TryPushBack(moved);
    }

    return AddWorldConvex(world.View(), area, replaceArea);
}

Result<void> NavGeometry::AddWorldConvex(Span<const Vec3d> worldPoints, uint8 area,
                                         int replaceArea) noexcept {
    Array<Vec2d> unique(NavigationAllocator());
    Array<Vec2d> hull(NavigationAllocator());
    if (!unique.TryReserve(worldPoints.Size()) || !hull.TryResize(worldPoints.Size() + 1)) {
        return Fail(ErrorCode::OutOfMemory);
    }

    double minZ = NumericLimits<double>::Max();
    double maxZ = -NumericLimits<double>::Max();
    for (const Vec3d& point : worldPoints) {
        minZ = math::Min(minZ, point.z);
        maxZ = math::Max(maxZ, point.z);
        const Vec2d flat(point.x, point.y);
        bool near = false;
        for (const Vec2d& kept : unique) {
            const Vec2d delta = kept - flat;
            if (Dot(delta, delta) < NavHullPointMinDistanceSquared) {
                near = true;
                break;
            }
        }

        if (!near) {
            (void)unique.TryPushBack(flat);
        }
    }

    const usize hullCount = ConvexHull2D(unique, hull);
    if (hullCount < NavMinHullPoints) {
        return Fail(ErrorCode::InvalidArgument);
    }

    const usize first = modifierPoints.Size();
    if (first + hullCount > static_cast<usize>(NumericLimits<uint32>::Max())) {
        return Fail(ErrorCode::Overflow);
    }

    if (!modifierPoints.TryEnsureCapacity(first + hullCount) ||
        !modifiers.TryEnsureCapacity(modifiers.Size() + 1)) {
        return Fail(ErrorCode::OutOfMemory);
    }

    NavAreaModifier modifier;
    modifier.shape = NavAreaShape::Convex;
    modifier.bounds =
        Box<double>(Vec3d(hull[0].x, hull[0].y, minZ), Vec3d(hull[0].x, hull[0].y, maxZ));
    for (usize i = 0; i < hullCount; ++i) {
        (void)modifierPoints.TryPushBack(hull[i]);
        modifier.bounds.min.x = math::Min(modifier.bounds.min.x, hull[i].x);
        modifier.bounds.min.y = math::Min(modifier.bounds.min.y, hull[i].y);
        modifier.bounds.max.x = math::Max(modifier.bounds.max.x, hull[i].x);
        modifier.bounds.max.y = math::Max(modifier.bounds.max.y, hull[i].y);
    }

    modifier.firstPoint = static_cast<uint32>(first);
    modifier.pointCount = static_cast<uint32>(hullCount);
    modifier.area = area;
    modifier.replaceArea = replaceArea;
    (void)modifiers.TryPushBack(modifier);
    return Result<void>::Success();
}

} // namespace rocks

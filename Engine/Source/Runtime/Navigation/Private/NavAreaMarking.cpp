// area modifier 칠하기(Docs/Design/Navigation 2.6절 — UE MarkDynamicArea·GrowConvexHull·
// dtMark*Area·dtReplace*Area·SortAreasForGenerator).
#include "NavAreaMarking.h"

#include "NavCoordinates.h"

#include "NavValidation.h"
#include "NavigationLog.h"

#include <Base/NumericLimits.h>
#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <Navigation/NavAreaTable.h>
#include <Navigation/NavGeometry.h>
#include <Navigation/NavigationAllocator.h>
#include <string.h>

#include <Recast.h>

namespace rocks::navigation {

namespace {

// 이보다 짧은 벡터는 0으로 정규화한다(UE GetSafeNormal 기본 UE_SMALL_NUMBER).
constexpr double NavSafeNormalTolerance = 1.0e-8;
// 넓힌 꼭짓점이 원래 꼭짓점에서 2r(NavGrowMiterFactor)보다 멀면 그 방향으로 r·√2에 둔다(UE
// GrowConvexHull 1.4142).
constexpr double NavGrowClampFactor = 1.4142;
// Cylinder 판정 반경에 더하는 cell 비율이다(UE dtMarkCylinderArea r/cs + 0.5).
constexpr double NavCylinderCellPadding = 0.5;
// cell 중심 비율이다.
constexpr double NavCellCenter = 0.5;
// Convex 최소 꼭짓점 수다.
constexpr uint32 NavMinConvexPoints = 3;

Vec2d SafeNormal(const Vec2d& value) noexcept {
    const double squared = value.LengthSquared();
    if (squared < NavSafeNormalTolerance) {
        return Vec2d(0.0, 0.0);
    }

    return value / math::Sqrt(squared);
}

// Z축 둘레로 ±90° 돌린다(UE FQuat(위, ±90°).RotateVector — 오른손).
Vec2d RotateQuarter(const Vec2d& value, bool counterClockwise) noexcept {
    return counterClockwise ? Vec2d(-value.y, value.x) : Vec2d(value.y, -value.x);
}

// 두 직선(점 두 개씩)의 교점이다(UE FSimpleLine::Intersection). 평행이면 거짓이다(UE는 영 벡터로
// 표시해 교점이 월드 원점이면 평행으로 본다 — Rocks는 따로 표시한다).
bool LineIntersection(const Vec2d& a1, const Vec2d& a2, const Vec2d& b1, const Vec2d& b2,
                      Vec2d& out) noexcept {
    const double ax = a2.x - a1.x;
    const double bx = b1.x - b2.x;
    const double cx = b1.x - a1.x;
    const double ay = a2.y - a1.y;
    const double by = b1.y - b2.y;
    const double cy = b1.y - a1.y;
    const double denominator = ay * bx - ax * by;
    if (denominator == 0.0) {
        return false;
    }

    const double t = (bx * cy - by * cx) / denominator;
    out = a1 + (a2 - a1) * t;
    return true;
}

bool FiniteBox(const Box<double>& box) noexcept {
    return IsFiniteVector(box.min) && IsFiniteVector(box.max) && box.min.x <= box.max.x &&
           box.min.y <= box.max.y && box.min.z <= box.max.z;
}

Result<void> RejectModifier(usize index, const char* reason) noexcept {
    Log::Warning(LogNavigation, "Navmesh build rejected: area modifier {Index} {Reason}", index,
                 StringView(reason, strlen(reason)));
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

// 점이 x·z 다각형 안인지다(UE TileCacheFunc::pointInPoly — 교차 수 홀짝).
bool PointInPolygon(const double* points, uint32 count, double px, double pz) noexcept {
    bool inside = false;
    for (uint32 i = 0, j = count - 1; i < count; j = i++) {
        const double* vi = &points[i * 2];
        const double* vj = &points[j * 2];
        if (((vi[1] > pz) != (vj[1] > pz)) &&
            (px < (vj[0] - vi[0]) * (pz - vi[1]) / (vj[1] - vi[1]) + vi[0])) {
            inside = !inside;
        }
    }

    return inside;
}

// 칠하기 순서다(UE SortAreasForGenerator — 바꾸기가 뒤, 이동 비용·진입 비용 오름차순, 같으면 수집
// 순서).
bool MarkBefore(const NavMarkModifier& a, const NavMarkModifier& b,
                const NavAreaTable& areas) noexcept {
    const bool aReplace = a.replaceArea != NavNoReplaceArea;
    const bool bReplace = b.replaceArea != NavNoReplaceArea;
    if (aReplace != bReplace) {
        return bReplace;
    }

    const float aTravel = areas.TravelCost(a.area);
    const float bTravel = areas.TravelCost(b.area);
    if (aTravel != bTravel) {
        return aTravel < bTravel;
    }

    const float aEntering = areas.EnteringCost(a.area);
    const float bEntering = areas.EnteringCost(b.area);
    if (aEntering != bEntering) {
        return aEntering < bEntering;
    }

    return a.source < b.source;
}

// modifier 하나를 검사한다(2.6절 검사 — 직접 넣은 잘못된 입력).
Result<void> CheckModifier(const NavGeometry& geometry, const NavAreaTable& areas,
                           usize index) noexcept {
    const NavAreaModifier& modifier = geometry.modifiers[index];
    if (static_cast<uint8>(modifier.shape) > static_cast<uint8>(NavAreaShape::Convex)) {
        return RejectModifier(index, "has an unknown shape");
    }

    if (!FiniteBox(modifier.bounds) || !math::IsFinite(modifier.radius) || modifier.radius < 0.0) {
        return RejectModifier(index, "has non-finite, inverted or negative bounds");
    }

    if (!areas.IsDefined(modifier.area)) {
        return RejectModifier(index, "uses an area missing from the area table");
    }

    if (modifier.replaceArea != NavNoReplaceArea &&
        (modifier.replaceArea < 0 || !areas.IsDefined(static_cast<usize>(modifier.replaceArea)))) {
        return RejectModifier(index, "replaces an area missing from the area table");
    }

    if (modifier.replaceArea == NavAreaNull) {
        return RejectModifier(index, "replaces the Null area");
    }

    if (modifier.shape == NavAreaShape::Convex) {
        const uint64 end = uint64{modifier.firstPoint} + modifier.pointCount;
        if (modifier.pointCount < NavMinConvexPoints || end > geometry.modifierPoints.Size()) {
            return RejectModifier(index, "has fewer than 3 convex points or points out of range");
        }

        for (uint32 i = 0; i < modifier.pointCount; ++i) {
            if (!geometry.modifierPoints[modifier.firstPoint + i].IsFinite()) {
                return RejectModifier(index, "has a non-finite convex point");
            }
        }
    }

    return Result<void>::Success();
}

} // namespace

NavMarkPlan::NavMarkPlan() noexcept
    : modifiers(NavigationAllocator()), points(NavigationAllocator()) {
}

Result<void> GrowConvexHull(double expandBy, Span<const Vec2d> points, Array<Vec2d>& out) noexcept {
    out.Clear();
    const usize count = points.Size();
    if (count < NavMinConvexPoints) {
        return Result<void>::Success();
    }

    // 처음 두 꼭짓점을 끝에 다시 붙인 순서로 본다(UE AllVerts).
    auto vertex = [&](usize index) noexcept -> const Vec2d& { return points[index % count]; };

    bool found = false;
    bool counterClockwise = false;
    for (usize i = 0; i < count; ++i) {
        const Vec2d edge01 = SafeNormal(vertex(i) - vertex(i + 1));
        const Vec2d edge12 = SafeNormal(vertex(i + 1) - vertex(i + 2));
        const double d = Dot(RotateQuarter(edge01, true), edge12);
        if (d != 0.0) {
            counterClockwise = d > 0.0;
            found = true;
            break;
        }
    }

    if (!found) {
        return Result<void>::Success();
    }

    if (!out.TryReserve(count)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const double thresholdSquared =
        (NavGrowMiterFactor * expandBy) * (NavGrowMiterFactor * expandBy);
    Vec2d previous1;
    Vec2d previous2;
    for (usize i = 0; i < count; ++i) {
        const Vec2d& v1 = vertex(i);
        const Vec2d& v2 = vertex(i + 1);
        const Vec2d& v3 = vertex(i + 2);
        Vec2d line1a = previous1;
        Vec2d line1b = previous2;
        if (i == 0) {
            const Vec2d move1 =
                SafeNormal(RotateQuarter(SafeNormal(v1 - v2), counterClockwise)) * expandBy;
            line1a = v1 + move1;
            line1b = v2 + move1;
        }

        const Vec2d move2 =
            SafeNormal(RotateQuarter(SafeNormal(v2 - v3), counterClockwise)) * expandBy;
        const Vec2d line2a = v2 + move2;
        const Vec2d line2b = v3 + move2;
        Vec2d crossing;
        if (!LineIntersection(line1a, line1b, line2a, line2b, crossing)) {
            // 평행하면 꼭짓점을 넓힘만큼 옮긴다.
            (void)out.TryPushBack(v2 + move2);
        } else {
            const Vec2d toCrossing = crossing - v2;
            if (toCrossing.LengthSquared() > thresholdSquared) {
                (void)out.TryPushBack(v2 +
                                      SafeNormal(toCrossing) * (expandBy * NavGrowClampFactor));
            } else {
                (void)out.TryPushBack(crossing);
            }
        }

        previous1 = line2a;
        previous2 = line2b;
    }

    return Result<void>::Success();
}

Result<void> PrepareAreaModifiers(const NavGeometry& geometry, const NavAreaTable& areas,
                                  const Vec3d& origin, double agentRadius, double agentHeight,
                                  double cellHeight, NavMarkPlan& plan) noexcept {
    plan.modifiers.Clear();
    plan.points.Clear();
    if (geometry.modifiers.Size() > static_cast<usize>(NumericLimits<uint32>::Max())) {
        return Result<void>::Failure(ErrorCode::Overflow);
    }

    if (!plan.modifiers.TryReserve(geometry.modifiers.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    Array<Vec2d> grown(NavigationAllocator());
    for (usize index = 0; index < geometry.modifiers.Size(); ++index) {
        if (Result<void> checked = CheckModifier(geometry, areas, index); !checked) {
            return checked;
        }

        const NavAreaModifier& modifier = geometry.modifiers[index];
        // LowHeight 바꾸기는 효과가 없다(낮은 높이 area 표시가 없다 — 차이 6).
        if (modifier.replaceArea == NavAreaLowHeight) {
            continue;
        }

        NavMarkModifier mark;
        mark.shape = modifier.shape;
        mark.source = static_cast<uint32>(index);
        mark.area = modifier.area;
        mark.replaceArea = modifier.replaceArea;
        const Box<double>& bounds = modifier.bounds;
        // 아래 넓힘은 cellHeight, agent 높이 포함이면 더해 agent 높이다(UE OffsetZMin — 2.7.2절).
        const double below = cellHeight + (modifier.includeAgentHeight ? agentHeight : 0.0);
        switch (modifier.shape) {
        case NavAreaShape::Box:
            // 수평 ±r, 아래로 below, 위로 cellHeight(UE bUseExtraTopCellWhenMarkingAreas 기본 참).
            // Recast x·z는 Rocks X·Y의 부호를 바꾸므로 Rocks 최대 모서리가 Recast 최소다.
            navigation::ToRecastPoint(
                Vec3d(bounds.max.x + agentRadius, bounds.max.y + agentRadius, bounds.min.z - below),
                origin, mark.bmin);
            navigation::ToRecastPoint(Vec3d(bounds.min.x - agentRadius, bounds.min.y - agentRadius,
                                            bounds.max.z + cellHeight),
                                      origin, mark.bmax);
            break;
        case NavAreaShape::Cylinder: {
            // 반경 + r. UE는 밑면을 (위 − 아래 넓힘) / 2 옮기고 높이를 그 두 배만큼 늘린다 — 위·
            // 아래가 같으면 0이고, agent 높이 포함이면 밑면이 그 반만큼 내려가고 위가 그 반만큼
            // 올라간다(UE 식 그대로).
            const double shift = (below - cellHeight) * 0.5;
            mark.radius = modifier.radius + agentRadius;
            navigation::ToRecastPoint(Vec3d((bounds.min.x + bounds.max.x) * 0.5,
                                            (bounds.min.y + bounds.max.y) * 0.5,
                                            bounds.min.z - shift),
                                      origin, mark.center);
            mark.bmin[0] = mark.center[0] - mark.radius;
            mark.bmin[1] = mark.center[1];
            mark.bmin[2] = mark.center[2] - mark.radius;
            mark.bmax[0] = mark.center[0] + mark.radius;
            mark.bmax[1] = bounds.max.z + shift - origin.z;
            mark.bmax[2] = mark.center[2] + mark.radius;
            break;
        }
        case NavAreaShape::Convex: {
            const Span<const Vec2d> source(geometry.modifierPoints.Data() + modifier.firstPoint,
                                           modifier.pointCount);
            if (Result<void> grew = GrowConvexHull(agentRadius, source, grown); !grew) {
                return grew;
            }

            if (grown.IsEmpty()) {
                Log::Warning(LogNavigation,
                             "Navmesh area modifier {Index} skipped: its convex points are "
                             "collinear",
                             index);
                continue;
            }

            const usize first = plan.points.Size() / 2;
            if (first + grown.Size() > static_cast<usize>(NumericLimits<uint32>::Max())) {
                return Result<void>::Failure(ErrorCode::Overflow);
            }

            if (!plan.points.TryEnsureCapacity(plan.points.Size() + grown.Size() * 2)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            mark.firstPoint = static_cast<uint32>(first);
            mark.pointCount = static_cast<uint32>(grown.Size());
            for (usize i = 0; i < grown.Size(); ++i) {
                double point[3];
                navigation::ToRecastPoint(Vec3d(grown[i].x, grown[i].y, bounds.min.z), origin,
                                          point);
                (void)plan.points.TryPushBack(point[0]);
                (void)plan.points.TryPushBack(point[2]);
                mark.bmin[0] = i == 0 ? point[0] : math::Min(mark.bmin[0], point[0]);
                mark.bmin[2] = i == 0 ? point[2] : math::Min(mark.bmin[2], point[2]);
                mark.bmax[0] = i == 0 ? point[0] : math::Max(mark.bmax[0], point[0]);
                mark.bmax[2] = i == 0 ? point[2] : math::Max(mark.bmax[2], point[2]);
            }

            mark.bmin[1] = bounds.min.z - below - origin.z;
            mark.bmax[1] = bounds.max.z + cellHeight - origin.z;
            break;
        }
        }

        (void)plan.modifiers.TryPushBack(mark);
    }

    algo::Sort(plan.modifiers.View(),
               [&areas](const NavMarkModifier& a, const NavMarkModifier& b) noexcept {
                   return MarkBefore(a, b, areas);
               });
    return Result<void>::Success();
}

bool ModifierTouchesTile(const NavMarkModifier& modifier, const float* bmin,
                         const float* bmax) noexcept {
    return modifier.bmin[0] <= static_cast<double>(bmax[0]) &&
           modifier.bmax[0] >= static_cast<double>(bmin[0]) &&
           modifier.bmin[2] <= static_cast<double>(bmax[2]) &&
           modifier.bmax[2] >= static_cast<double>(bmin[2]);
}

void MarkAreaModifier(const NavMarkModifier& modifier, const NavMarkPlan& plan,
                      rcCompactHeightfield& compact) noexcept {
    const double originX = compact.bmin[0];
    const double originY = compact.bmin[1];
    const double originZ = compact.bmin[2];
    const double cs = compact.cs;
    const double inverseCs = 1.0 / cs;
    const double inverseCh = 1.0 / static_cast<double>(compact.ch);
    const int width = compact.width;
    const int height = compact.height;

    // cell 범위는 floor(양 끝 포함), 높이 범위는 span 바닥 y가 그 안이어야 한다(UE dtMark*).
    const double minX = math::Floor((modifier.bmin[0] - originX) * inverseCs);
    const double minY = math::Floor((modifier.bmin[1] - originY) * inverseCh);
    const double minZ = math::Floor((modifier.bmin[2] - originZ) * inverseCs);
    const double maxX = math::Floor((modifier.bmax[0] - originX) * inverseCs);
    const double maxY = math::Floor((modifier.bmax[1] - originY) * inverseCh);
    const double maxZ = math::Floor((modifier.bmax[2] - originZ) * inverseCs);
    if (maxX < 0.0 || minX >= width || maxZ < 0.0 || minZ >= height) {
        return;
    }

    const int x0 = static_cast<int>(math::Max(minX, 0.0));
    const int x1 = static_cast<int>(math::Min(maxX, static_cast<double>(width - 1)));
    const int z0 = static_cast<int>(math::Max(minZ, 0.0));
    const int z1 = static_cast<int>(math::Min(maxZ, static_cast<double>(height - 1)));

    const double cylinderX = (modifier.center[0] - originX) * inverseCs;
    const double cylinderZ = (modifier.center[2] - originZ) * inverseCs;
    const double cellRadius = modifier.radius * inverseCs + NavCylinderCellPadding;
    const double cylinderRadiusSquared = cellRadius * cellRadius;
    const double* convex = plan.points.Data() + usize{modifier.firstPoint} * 2;
    const bool replace = modifier.replaceArea != NavNoReplaceArea;
    const unsigned char replaced = replace ? static_cast<unsigned char>(modifier.replaceArea) : 0;

    for (int z = z0; z <= z1; ++z) {
        for (int x = x0; x <= x1; ++x) {
            if (modifier.shape == NavAreaShape::Cylinder) {
                const double dx = x + NavCellCenter - cylinderX;
                const double dz = z + NavCellCenter - cylinderZ;
                if (dx * dx + dz * dz > cylinderRadiusSquared) {
                    continue;
                }
            } else if (modifier.shape == NavAreaShape::Convex) {
                const double px = originX + (x + NavCellCenter) * cs;
                const double pz = originZ + (z + NavCellCenter) * cs;
                if (!PointInPolygon(convex, modifier.pointCount, px, pz)) {
                    continue;
                }
            }

            const rcCompactCell& cell = compact.cells[x + z * width];
            const unsigned int end = cell.index + cell.count;
            for (unsigned int i = cell.index; i < end; ++i) {
                const unsigned char area = compact.areas[i];
                if (replace ? area != replaced : area == RC_NULL_AREA) {
                    continue;
                }

                const double y = compact.spans[i].y;
                if (y < minY || y > maxY) {
                    continue;
                }

                compact.areas[i] = modifier.area;
            }
        }
    }
}

} // namespace rocks::navigation

#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Navigation/NavAreaModifier.h>

struct rcCompactHeightfield;

namespace rocks {

struct NavGeometry;
class NavAreaTable;

namespace navigation {

// 넓힌 Convex 꼭짓점이 원래 꼭짓점에서 이 배수 × r보다 멀면 r·√2로 줄인다(UE GrowConvexHull).
// 그래서 modifier 칠하기 범위는 원래 모양에서 어느 축으로든 최대 이 배수 × agent 반경까지
// 나간다(원기둥·상자는 r) — tile 입력 범위·dirty tile 고르기의 여유(4.10절 NV4a3a 리뷰 M1).
inline constexpr double NavGrowMiterFactor = 2.0;

// 빌드 한 번에 쓰는 Recast 좌표 modifier다(Docs/Design/Navigation 2.6절 — agent 반경·cellHeight
// 넓힘을 적용했다). bmin·bmax는 칠할 범위(원점 상대 Recast x·y·z)다: Box는 상자, Cylinder는 밑면
// 중심 ± 반경과 밑면–위 높이, Convex는 넓힌 꼭짓점 x·z 범위와 hmin–hmax. Cylinder 밑면 중심은
// center, Convex 꼭짓점은 NavMarkPlan::points의 (x, z) 쌍 [firstPoint, firstPoint + pointCount)다.
// source는 NavGeometry::modifiers 번호다(같은 순위의 순서).
struct NavMarkModifier {
    NavAreaShape shape = NavAreaShape::Box;
    double bmin[3] = {};
    double bmax[3] = {};
    double center[3] = {};
    double radius = 0.0;
    uint32 firstPoint = 0;
    uint32 pointCount = 0;
    uint32 source = 0;
    uint8 area = 0;
    int replaceArea = NavNoReplaceArea;
};

// 칠할 순서(UE SortAreasForGenerator)로 놓은 modifier와 Convex 꼭짓점이다.
struct NavMarkPlan {
    NavMarkPlan() noexcept;

    Array<NavMarkModifier> modifiers;
    Array<double> points;
};

// geometry modifier를 검사하고 넓혀 Recast 좌표로 바꾸고 칠할 순서로 정렬한다(2.6절). LowHeight를
// 바꾸는 modifier는 효과가 없어 조용히 뺀다. 넓힌 hull이 방향을 잃으면(UE GrowConvexHull 실패)
// Warning 뒤 그 modifier만 뺀다. includeAgentHeight modifier는 아래 넓힘에 agentHeight를 더한다
// (2.7.2절 — UE OffsetZMin). 오류: InvalidArgument(모양·좌표·크기·area 번호·Null 바꾸기 —
// Warning), OutOfMemory·Overflow.
Result<void> PrepareAreaModifiers(const NavGeometry& geometry, const NavAreaTable& areas,
                                  const Vec3d& origin, double agentRadius, double agentHeight,
                                  double cellHeight, NavMarkPlan& plan) noexcept;

// 칠할 범위가 tile heightfield 범위(Recast, 가장자리 포함)와 x·z로 겹치는지다.
bool ModifierTouchesTile(const NavMarkModifier& modifier, const float* bmin,
                         const float* bmax) noexcept;

// compact heightfield span을 칠하거나 바꾼다(UE dtMark*Area·dtReplace*Area 판정 —
// DetourTileCacheBuilder.cpp:2442–2796).
void MarkAreaModifier(const NavMarkModifier& modifier, const NavMarkPlan& plan,
                      rcCompactHeightfield& compact) noexcept;

// 수평 convex hull 꼭짓점을 expandBy만큼 바깥으로 넓힌다(UE GrowConvexHull —
// RecastNavMeshGenerator.cpp:1238–1370). 방향을 못 정하면(일직선·점 3개 미만) 빈 결과다.
// 오류: OutOfMemory.
Result<void> GrowConvexHull(double expandBy, Span<const Vec2d> points, Array<Vec2d>& out) noexcept;

} // namespace navigation

} // namespace rocks

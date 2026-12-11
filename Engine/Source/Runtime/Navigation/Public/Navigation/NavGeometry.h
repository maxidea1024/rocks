#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Navigation/NavAreaModifier.h>
#include <Navigation/NavOffMeshLink.h>

namespace rocks {

// navmesh를 지을 월드 삼각형이다(Docs/Design/Navigation 4.2절 NV1b — Rocks 월드 좌표 cm). indices는
// 세 개씩 삼각형이고 감김은 대수적 cross(v1 − v0, v2 − v0)가 걸을 면의 바깥(바닥이면 +Z)을 향한다
// (1.3절 — 반대 감김은 아래를 향한 면이라 걸을 수 없다). modifiers는 area modifier(2.6절 NV3a)이고
// Convex 꼭짓점은 modifierPoints에 있다. 배열은 Navigation 모듈 할당기를 쓴다.
//
// 사용 예(바닥 사각형 — 위에서 보아 반시계):
//   NavGeometry floor;
//   floor.AddTriangle({-500, -500, 0}, {500, -500, 0}, {500, 500, 0});
//   floor.AddTriangle({-500, -500, 0}, {500, 500, 0}, {-500, 500, 0});
struct ROCKS_NAVIGATION_API NavGeometry {
    NavGeometry() noexcept;

    Array<Vec3d> vertices;
    Array<uint32> indices;
    Array<NavAreaModifier> modifiers;
    Array<Vec2d> modifierPoints;
    // off-mesh link다(6.3.1절 NV6a1 — 더한 차례가 Detour 연결 차례다).
    Array<NavOffMeshLink> links;

    // 꼭짓점 셋과 삼각형 하나를 더한다(꼭짓점은 나누지 않는다). 실패(OutOfMemory·Overflow —
    // 꼭짓점 수가 uint32를 넘음)면 배열은 그대로다.
    Result<void> AddTriangle(const Vec3d& a, const Vec3d& b, const Vec3d& c) noexcept;

    usize TriangleCount() const noexcept {
        return indices.Size() / 3;
    }

    // off-mesh link 하나를 더한다(6.3.1절 NV6a1). area 번호는 빌드가 area 표로 검사한다. 오류(배열
    // 그대로): InvalidArgument(비유한 끝점, 비유한·음수 반경), OutOfMemory.
    Result<void> AddLink(const NavOffMeshLink& link) noexcept;

    // 로컬 상자 localBox를 toWorld로 옮긴 modifier를 더한다(UE FAreaNavModifier(Box, LocalToWorld)
    // — SetBox). 회전 pitch·yaw·roll이 모두 90° 배수에서 1° 안이면 꼭짓점 8개의 월드 AABB(Box),
    // 아니면 꼭짓점 8개의 Convex다. area·replaceArea 번호는 빌드가 area 표로 검사한다. 오류(배열
    // 그대로): InvalidArgument(비유한·역전된 상자, 비유한·정규화 안 된 transform, Convex hull 점
    // 3개 미만), OutOfMemory·Overflow.
    Result<void> AddBoxModifier(const Box<double>& localBox, const Transform& toWorld, uint8 area,
                                int replaceArea = NavNoReplaceArea) noexcept;

    // 밑면 중심이 toWorld 원점인 원기둥 modifier를 더한다(UE FAreaNavModifier(Radius, Height,
    // LocalToWorld)). toWorld Z축이 수직(|Z·위| ≈ 1, 1e-4)이면 반경 × max(|sx|, |sy|)·높이 × |sz|의
    // Cylinder다(Z축이 아래면 밑면은 원점에서 높이만큼 아래 — UE와 다르다, 4.4절 차이 18). 아니면
    // 같은 크기 상자(AddBoxModifier). 오류: InvalidArgument(음수·비유한 크기, 비유한 transform),
    // OutOfMemory·Overflow.
    Result<void> AddCylinderModifier(double radius, double height, const Transform& toWorld,
                                     uint8 area, int replaceArea = NavNoReplaceArea) noexcept;

    // 점들을 toWorld로 옮긴 Convex modifier를 더한다(UE SetConvex·FillConvexNavAreaData): 수평 거리
    // 4 cm 안의 점은 합치고 수평 2D convex hull(일직선 점 제외)과 Z 범위를 쓴다. 오류:
    // InvalidArgument(비유한 점·transform, hull 점 3개 미만 — UE는 칠하지 않는다),
    // OutOfMemory·Overflow.
    Result<void> AddConvexModifier(Span<const Vec3d> points, const Transform& toWorld, uint8 area,
                                   int replaceArea = NavNoReplaceArea) noexcept;

private:
    // 월드 점들의 Convex modifier를 더한다(점 합치기·hull — AddConvexModifier와 상자 Convex 공통).
    Result<void> AddWorldConvex(Span<const Vec3d> worldPoints, uint8 area,
                                int replaceArea) noexcept;
};

} // namespace rocks

#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Navigation/NavAreaTable.h>

namespace rocks {

// 지면 다각형의 detail 삼각형 하나다. 감김은 NavGeometry 입력과 같다(걸을 면 쪽에서 보아 반시계).
struct NavDebugTriangle {
    Vec3d a;
    Vec3d b;
    Vec3d c;
    uint8 area = NavAreaDefault;
    // navmesh 기본 filter가 이 다각형을 지날 수 있는가다.
    bool passable = true;
};

// 다각형 변의 한 도막이다. 면의 높이를 따라 detail 정점마다 끊긴다.
struct NavDebugEdge {
    Vec3d start;
    Vec3d end;
};

// off-mesh 연결 하나다. 붙은 끝은 navmesh 위로 옮긴 점이다.
struct NavDebugLink {
    Vec3d start;
    Vec3d end;
    // 두 끝을 다각형에 붙이는 수평 반경(cm)이다.
    double radius = 0.0;
    uint8 area = NavAreaDefault;
    bool bidirectional = false;
    // 그 끝이 다각형에 붙었는가다.
    bool startAttached = false;
    bool endAttached = false;
    // navmesh 기본 filter가 이 연결을 지날 수 있는가다.
    bool passable = true;
};

// 지면 다각형 하나다.
struct NavDebugPolygon {
    // 꼭짓점의 평균이다.
    Vec3d center;
    // navmesh의 tile 자리 번호와 그 tile 안의 다각형 번호다.
    uint32 tile = 0;
    uint32 index = 0;
    uint16 flags = 0;
    uint8 area = NavAreaDefault;
};

// 디버그 표시와 도구가 navmesh에서 꺼내는 형상이다(Docs/Design/Navigation 9.4절 — UE
// FRecastDebugGeometry). 모두 월드 좌표(cm)다.
//
// 사용 예:
//   NavDebugGeometry geometry(allocator);
//   (void)navMesh.AppendDebugGeometry(coord, NavDebugGeometryOptions{}, geometry);
//   for (const NavDebugEdge& edge : geometry.boundaryEdges) { ... }
struct NavDebugGeometry {
    explicit NavDebugGeometry(Allocator& allocator) noexcept
        : triangles(allocator), polyEdges(allocator), boundaryEdges(allocator), links(allocator),
          polygons(allocator) {
    }

    void Clear() noexcept {
        triangles.Clear();
        polyEdges.Clear();
        boundaryEdges.Clear();
        links.Clear();
        polygons.Clear();
    }

    Array<NavDebugTriangle> triangles;
    // 다른 다각형과 이어진 변이다. 한 tile 안의 변은 한 번만 든다. 이웃 tile과 이어진 변은 양쪽
    // tile에 하나씩 있다.
    Array<NavDebugEdge> polyEdges;
    // 이어진 다각형이 없는 변이다. 이웃 tile이 아직 붙지 않은 변도 여기에 든다.
    Array<NavDebugEdge> boundaryEdges;
    Array<NavDebugLink> links;
    Array<NavDebugPolygon> polygons;
};

} // namespace rocks

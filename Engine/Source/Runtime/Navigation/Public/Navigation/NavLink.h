#pragma once

#include <Core/Math/Vector3.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Navigation/NavLinkDirection.h>
#include <Navigation/NavOffMeshLink.h>

namespace rocks {

// 점 navigation link 하나다(Docs/Design/Navigation 6.2절 ND24 — UE FNavigationLink). 두 점은 주인
// 컴포넌트 공간 값(cm)이다. navigation이 쓰기 전에 월드 점으로 바꾸고, 지나는 끝점(right, 방향이
// RightToLeft면 left)은 maxFallDownLength, 시작점은 leftProjectHeight만큼 아래로 WorldStatic
// trace를 쏴 맞힌 높이로 내린다(ND27 — 0이면 내리지 않는다). 끝점은 snapRadius 안의 가장 가까운
// navmesh 다각형에 붙는다(높이는 agent maxStepHeight — ND25).
//
// area가 비면 기본 area다. supportedAgents는 bit i가 설정 agent i다(기본 전부).
//
// 사용 예:
//   NavLink link;
//   link.left = Vec3d(0.0, 0.0, 0.0);
//   link.right = Vec3d(300.0, 0.0, -200.0);  // 앞으로 3 m, 아래로 2 m
//   link.direction = NavLinkDirection::LeftToRight;
ROCKS_STRUCT()
struct NavLink {
    ROCKS_GENERATED_BODY()

    // UE FNavigationLink 기본 점이다(cm).
    static constexpr double DefaultPointOffset = 50.0;
    // UE FNavigationLinkBase 기본 값이다(cm).
    static constexpr double DefaultMaxFallDownLength = 1000.0;
    static constexpr double DefaultSnapRadius = 30.0;

    ROCKS_PROPERTY(Edit, Category = "Link", Units = "Centimeters",
                   Help = "Start point in the owner component space.")
    Vec3d left = Vec3d(0.0, -DefaultPointOffset, 0.0);
    ROCKS_PROPERTY(Edit, Category = "Link", Units = "Centimeters",
                   Help = "End point in the owner component space.")
    Vec3d right = Vec3d(0.0, DefaultPointOffset, 0.0);
    ROCKS_PROPERTY(Edit, Category = "Link")
    NavLinkDirection direction = NavLinkDirection::BothWays;
    ROCKS_PROPERTY(Edit, Category = "Link", Min = 0, Units = "Centimeters",
                   Help = "Downward projection length of the start point; 0 keeps it.")
    double leftProjectHeight = 0.0;
    ROCKS_PROPERTY(Edit, Category = "Link", Min = 0, Units = "Centimeters",
                   Help = "Downward projection length of the end point; 0 keeps it.")
    double maxFallDownLength = DefaultMaxFallDownLength;
    ROCKS_PROPERTY(Edit, Category = "Link", Min = 0, Units = "Centimeters",
                   Help = "Endpoints attach to the nearest navmesh polygon within this radius.")
    double snapRadius = DefaultSnapRadius;
    ROCKS_PROPERTY(Edit, Category = "Link", Help = "Navigation area of the link; empty is Default.")
    Name area;
    ROCKS_PROPERTY(Edit, Category = "Link",
                   Help = "Bit i selects supported agent i of the navigation settings.")
    uint32 supportedAgents = NavAllAgentsMask;
};

} // namespace rocks

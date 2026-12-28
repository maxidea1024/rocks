#pragma once

#include <Core/Math/Color.h>
#include <Core/Math/Vector3.h>
#include <Navigation/NavAreaTable.h>

// navmesh 디버그 표시와 게임플레이 디버거가 함께 쓰는 색과 link의 모양이다(Docs/Design/Navigation
// 9.5·10.5절). UE NavMeshRenderingComponent.cpp의 값이다.
namespace rocks::navigation {

inline constexpr Color NavPolygonEdgeColor(16, 16, 16, 32);
inline constexpr Color NavForbiddenColor(0, 0, 0);

inline constexpr double NavLinkArcHeight = 0.4;
inline constexpr int NavLinkArcSegments = 4;
inline constexpr double NavLinkArrowSize = 30.0; // cm
// 화살촉이 호의 끝 기울기를 따르도록 반대쪽 끝을 올리는 비율이다.
inline constexpr double NavLinkArrowLift = 1.333;

// 경계 변의 색이다. 기본 area 색의 절반 밝기다.
inline Color NavBoundaryColor(const NavAreaTable& areas) noexcept {
    const Color color = areas.DrawColor(NavAreaDefault);
    return Color(static_cast<uint8>(color.r / 2), static_cast<uint8>(color.g / 2),
                 static_cast<uint8>(color.b / 2), color.a);
}

// link의 색이다. area 색의 3/4 밝기다.
inline Color NavLinkColor(const NavAreaTable& areas, uint8 area) noexcept {
    const auto scaled = [](uint8 value) noexcept {
        return static_cast<uint8>(value / 4 + value / 2);
    };
    const Color color = areas.DrawColor(area);
    return Color(scaled(color.r), scaled(color.g), scaled(color.b), color.a);
}

// start에서 end로 가는 호에서 along(0부터 1)인 점이다.
inline Vec3d NavLinkArcPoint(const Vec3d& start, const Vec3d& end, double along) noexcept {
    const Vec3d span = end - start;
    const double centered = along * 2.0 - 1.0;
    Vec3d point = start + span * along;
    point.z += span.Length() * NavLinkArcHeight * (1.0 - centered * centered);
    return point;
}

// 화살촉의 두 날개 끝이다.
struct NavLinkArrowHead {
    Vec3d left;
    Vec3d right;
};

// from에서 온 화살의 tip에 다는 촉이다.
inline NavLinkArrowHead NavLinkArrowHeadAt(const Vec3d& tip, const Vec3d& from) noexcept {
    const Vec3d back = (from - tip).NormalizedOr(Vec3d()) * NavLinkArrowSize;
    const Vec3d side = Cross(Vec3d(0.0, 1.0, 0.0), back) / 3.0;
    return NavLinkArrowHead{tip + back + side, tip + back - side};
}

} // namespace rocks::navigation

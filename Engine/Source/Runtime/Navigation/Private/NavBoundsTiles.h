#pragma once

// 빌드 경계가 덮는 tile 범위 계산이다(Docs/Design/Navigation 4.10절 NV4a2·NV4c — 빌드와 활성 tile
// 판정이 같은 식을 쓴다).
#include <Core/Containers/Span.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Shapes.h>
#include <Navigation/NavTileCoord.h>

namespace rocks::navigation {

// 빌드 경계 하나가 덮는 tile 범위(tile 번호, 양 끝 포함)와 Recast x·z 범위다.
struct NavBoundsTiles {
    double minX = 0.0;
    double maxX = 0.0;
    double minZ = 0.0;
    double maxZ = 0.0;
    double firstX = 0.0;
    double lastX = 0.0;
    double firstY = 0.0;
    double lastY = 0.0;
};

// 빌드 경계 하나의 Recast 범위와 tile 범위다(x = −(X − ox), z = −(Y − oy)).
inline NavBoundsTiles TilesOf(const Box<double>& box, const Vec3d& origin,
                              double tileWidth) noexcept {
    NavBoundsTiles tiles;
    tiles.minX = -(box.max.x - origin.x);
    tiles.maxX = -(box.min.x - origin.x);
    tiles.minZ = -(box.max.y - origin.y);
    tiles.maxZ = -(box.min.y - origin.y);
    tiles.firstX = math::Floor(tiles.minX / tileWidth);
    tiles.lastX = math::Floor(tiles.maxX / tileWidth);
    tiles.firstY = math::Floor(tiles.minZ / tileWidth);
    tiles.lastY = math::Floor(tiles.maxZ / tileWidth);
    return tiles;
}

// tile이 어느 경계 tile 범위 안인지다(처음 빌드가 짓는 좌표).
inline bool InBoundsTiles(Span<const Box<double>> bounds, const Vec3d& origin, double tileWidth,
                          NavTileCoord tile) noexcept {
    const double x = static_cast<double>(tile.x);
    const double y = static_cast<double>(tile.y);
    for (const Box<double>& box : bounds) {
        const NavBoundsTiles range = TilesOf(box, origin, tileWidth);
        if (x >= range.firstX && x <= range.lastX && y >= range.firstY && y <= range.lastY) {
            return true;
        }
    }

    return false;
}

// tile 좌표 열쇠다(x 위 32 bit, y 아래 32 bit — layer는 늘 0).
inline uint64 TileKeyOf(NavTileCoord coord) noexcept {
    return (uint64{static_cast<uint32>(coord.x)} << 32) | uint64{static_cast<uint32>(coord.y)};
}

inline NavTileCoord TileOfKey(uint64 key) noexcept {
    return NavTileCoord{static_cast<int32>(static_cast<uint32>(key >> 32)),
                        static_cast<int32>(static_cast<uint32>(key))};
}

// 좌표 칸의 월드 수평 범위다(z는 0).
inline Box<double> TileAreaOf(NavTileCoord coord, const Vec3d& origin, double tileWidth) noexcept {
    const double maxX = origin.x - static_cast<double>(coord.x) * tileWidth;
    const double maxY = origin.y - static_cast<double>(coord.y) * tileWidth;
    return Box<double>(Vec3d(maxX - tileWidth, maxY - tileWidth, 0.0), Vec3d(maxX, maxY, 0.0));
}

// point에서 좌표 칸까지 수평 거리의 제곱이다. 칸 안이면 0이다.
inline double TileDistanceSquared(NavTileCoord coord, const Vec3d& origin, double tileWidth,
                                  const Vec3d& point) noexcept {
    const Box<double> area = TileAreaOf(coord, origin, tileWidth);
    const double dx = math::Max(math::Max(area.min.x - point.x, point.x - area.max.x), 0.0);
    const double dy = math::Max(math::Max(area.min.y - point.y, point.y - area.max.y), 0.0);
    return dx * dx + dy * dy;
}

// point가 든 좌표 칸에서 가로와 세로로 rings칸 안인 좌표인지다. rings가 0이면 그 칸뿐이다.
inline bool IsWithinRings(NavTileCoord coord, const Vec3d& origin, double tileWidth,
                          const Vec3d& point, int32 rings) noexcept {
    // point가 아주 멀면 정수에 담기지 않으므로 실수로 비교한다.
    const double x = math::Floor(-(point.x - origin.x) / tileWidth);
    const double y = math::Floor(-(point.y - origin.y) / tileWidth);
    return math::Abs(static_cast<double>(coord.x) - x) <= static_cast<double>(rings) &&
           math::Abs(static_cast<double>(coord.y) - y) <= static_cast<double>(rings);
}

inline bool TileCoordBefore(const NavTileCoord& a, const NavTileCoord& b) noexcept {
    return a.y != b.y ? a.y < b.y : a.x < b.x;
}

} // namespace rocks::navigation

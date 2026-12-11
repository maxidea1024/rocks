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

// tile 좌표 순서((y, x) 오름차순 — 레벨 데이터 tile 순서와 정렬·중복 제거에 쓴다)다.
// tile 좌표 열쇠다(x 위 32 bit, y 아래 32 bit — layer는 늘 0).
inline uint64 TileKeyOf(NavTileCoord coord) noexcept {
    return (uint64{static_cast<uint32>(coord.x)} << 32) | uint64{static_cast<uint32>(coord.y)};
}

inline NavTileCoord TileOfKey(uint64 key) noexcept {
    return NavTileCoord{static_cast<int32>(static_cast<uint32>(key >> 32)),
                        static_cast<int32>(static_cast<uint32>(key))};
}

inline bool TileCoordBefore(const NavTileCoord& a, const NavTileCoord& b) noexcept {
    return a.y != b.y ? a.y < b.y : a.x < b.x;
}

} // namespace rocks::navigation

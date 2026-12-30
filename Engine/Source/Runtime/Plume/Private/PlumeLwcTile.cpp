#include <Core/Math/MathUtility.h>
#include <Plume/PlumeLimits.h>
#include <Plume/PlumeLwcTile.h>

namespace rocks {

namespace {

// UE GetTileFor의 반 tile 더하기다(tile 경계를 tile 중심 ±0.5 tile로 둔다).
constexpr double LwcTileHalf = 0.5;

float TileComponent(double position) noexcept {
    const double scaled = position / static_cast<double>(PlumeLwcTileSize) + LwcTileHalf;
    return math::Floor(static_cast<float>(scaled));
}

} // namespace

Vec3 PlumeLwcTileFor(const Vec3d& position) noexcept {
    return Vec3(TileComponent(position.x), TileComponent(position.y), TileComponent(position.z));
}

} // namespace rocks

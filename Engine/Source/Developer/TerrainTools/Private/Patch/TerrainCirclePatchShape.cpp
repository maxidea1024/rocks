// 원 패치의 식(Docs/Design/Terrain 15.5절 — UE LandscapeCircleHeightPatchPS.usf).
#include <Core/Math/MathUtility.h>
#include <TerrainTools/Patch/TerrainCirclePatchShape.h>

namespace rocks {

namespace {

double CirclePatchDistance(const Vec2d& center, int32 x, int32 y) noexcept {
    return (Vec2d(static_cast<double>(x), static_cast<double>(y)) - center).Length();
}

} // namespace

float TerrainCirclePatchShape::AlphaAt(int32 x, int32 y) const noexcept {
    const double distance = CirclePatchDistance(center, x, y);
    if (distance <= radius) {
        return 1.0f;
    }

    return static_cast<float>(
        1.0 - math::Min((distance - radius) / math::Max(falloff, MinimumFalloff), 1.0));
}

bool TerrainCirclePatchShape::Contains(int32 x, int32 y) const noexcept {
    return CirclePatchDistance(center, x, y) <= radius;
}

} // namespace rocks

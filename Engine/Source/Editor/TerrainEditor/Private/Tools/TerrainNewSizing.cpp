// 새 지형 화면의 크기 계산(Docs/Design/Terrain 7.9.6절).
#include "TerrainNewSizing.h"

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <World/WorldSettingsValues.h>

namespace rocks {

namespace {

constexpr double TerrainWorldSide = 2.0 * HalfWorldMax;
constexpr double TerrainScaleFallback = 1.0;

// quads × scale 칸으로 월드 한 변을 덮는 수다. 작은 칸이면 int32를 넘으므로 실수로 자른다.
int32 TerrainFillCount(int32 quads, double scale, int32 most) noexcept {
    const double cell = quads * math::Abs(scale);
    const double count = cell > 0.0 ? platform::PlatformMath::Ceil(TerrainWorldSide / cell) : most;
    return static_cast<int32>(math::Clamp(count, 1.0, static_cast<double>(most)));
}

} // namespace

TerrainSizing TerrainNewSizing::Clamped(const TerrainSizing& sizing) noexcept {
    const int32 most = TerrainSizing::MaxComponentCount(sizing.ComponentSizeQuads());
    TerrainSizing clamped = sizing;
    clamped.componentCountX = math::Clamp(sizing.componentCountX, 1, most);
    clamped.componentCountY = math::Clamp(sizing.componentCountY, 1, most);
    return clamped;
}

int32 TerrainNewSizing::ComponentsFor(int32 resolution, int32 componentQuads) noexcept {
    return math::Clamp(resolution / componentQuads, 1,
                       TerrainSizing::MaxComponentCount(componentQuads));
}

TerrainSizing TerrainNewSizing::FillWorld(const TerrainSizing& sizing,
                                          const Vec3d& scale) noexcept {
    const int32 quads = sizing.ComponentSizeQuads();
    const int32 most = TerrainSizing::MaxComponentCount(quads);
    TerrainSizing filled = sizing;
    filled.componentCountX = TerrainFillCount(quads, scale.x, most);
    filled.componentCountY = TerrainFillCount(quads, scale.y, most);
    return filled;
}

Vec3d TerrainNewSizing::WithScaleAxis(const Vec3d& scale, int32 axis, double value) noexcept {
    const double previous = axis == 0 ? scale.x : axis == 1 ? scale.y : scale.z;
    double wanted = value;
    if (wanted == 0.0) {
        wanted = previous < 0.0 ? -TerrainScaleFallback : TerrainScaleFallback;
    }

    return axis == 2 ? Vec3d(scale.x, scale.y, wanted) : Vec3d(wanted, wanted, scale.z);
}

} // namespace rocks

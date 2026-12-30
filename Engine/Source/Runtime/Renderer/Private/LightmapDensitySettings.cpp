#include <Renderer/LightmapDensitySettings.h>

#include <Core/Math/MathUtility.h>

namespace rocks::render {

bool IsValidLightmapDensitySettings(const LightmapDensitySettings& settings) noexcept {
    return math::IsFinite(settings.max) && settings.ideal > 0.0f && settings.ideal < settings.max;
}

Vec3 ReferenceLightmapDensityColor(float texelsPerCentimeter,
                                   const LightmapDensitySettings& settings) noexcept {
    // 셰이더는 넓이의 비로 센다. 기준도 제곱이다.
    const float ideal = settings.ideal * settings.ideal;
    const float max = settings.max * settings.max;
    const float density = math::Min(texelsPerCentimeter * texelsPerCentimeter, max);
    if (density > ideal) {
        const float over = (density - ideal) / (max - ideal);
        return Vec3(over, 1.0f - over, 0.0f);
    }

    const float reached = density / ideal;
    return Vec3(0.0f, reached, 1.0f - reached);
}

} // namespace rocks::render

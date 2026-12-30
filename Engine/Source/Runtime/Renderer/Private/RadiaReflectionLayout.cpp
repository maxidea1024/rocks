#include <Renderer/RadiaReflectionLayout.h>

#include <Core/Math/MathUtility.h>

namespace rocks::render {

namespace {

constexpr float RadiaReflectionMinQuality = 0.25f;
constexpr float RadiaReflectionMaxQuality = 20.0f;
constexpr float RadiaReflectionMaxSamples = 64.0f;
// view가 고를 수 있는 횟수와, CVar가 고를 수 있는 횟수의 상한이다.
constexpr uint32 RadiaReflectionMaxViewBounces = 8;
constexpr uint32 RadiaReflectionMaxBounces = 64;

uint32 ScaledReflectionSamples(uint32 samples, float quality) noexcept {
    return static_cast<uint32>(
        math::Clamp(static_cast<float>(samples) * quality + 0.5f, 1.0f, RadiaReflectionMaxSamples));
}

int32 DivideReflectionSize(int32 size, uint32 divisor) noexcept {
    const int32 step = static_cast<int32>(divisor);
    return (size + step - 1) / step;
}

} // namespace

RadiaReflectionLayout MakeRadiaReflectionLayout(const RadiaReflectionSettings& settings,
                                                const PostRadiaSettings& quality,
                                                IntVec2 renderSize) noexcept {
    RadiaReflectionLayout layout;
    if (renderSize.x <= 0 || renderSize.y <= 0) {
        return layout;
    }

    const float level = math::Clamp(quality.reflectionQuality, RadiaReflectionMinQuality,
                                    RadiaReflectionMaxQuality);
    // 가장 낮은 품질은 광선도 줄인다.
    layout.factor = settings.downsample > 1 || level <= RadiaReflectionMinQuality ? 2 : 1;
    layout.traceSize = IntVec2{DivideReflectionSize(renderSize.x, layout.factor),
                               DivideReflectionSize(renderSize.y, layout.factor)};
    layout.tiles = IntVec2{DivideReflectionSize(renderSize.x, RadiaReflectionTileSize),
                           DivideReflectionSize(renderSize.y, RadiaReflectionTileSize)};
    layout.maxRoughness = math::Clamp(
        settings.maxRoughness >= 0.0f ? settings.maxRoughness : quality.reflectionMaxRoughness,
        0.0f, 1.0f);
    layout.bounces =
        settings.maxBounces > 0
            ? math::Min(settings.maxBounces, RadiaReflectionMaxBounces)
            : math::Clamp(quality.reflectionMaxBounces, uint32{1}, RadiaReflectionMaxViewBounces);
    layout.gatherSamples = ScaledReflectionSamples(settings.reconstructionSamples, level);
    // 줄여 쏜 view는 광선 사이가 먼 만큼 넓게 모은다.
    layout.gatherRadius = settings.reconstruction
                              ? settings.reconstructionRadius * static_cast<float>(layout.factor)
                              : 0.0f;
    layout.filterSamples = ScaledReflectionSamples(settings.spatialFilterSamples, level);
    layout.filterRadius = settings.spatialFilter ? settings.spatialFilterRadius : 0.0f;
    return layout;
}

} // namespace rocks::render

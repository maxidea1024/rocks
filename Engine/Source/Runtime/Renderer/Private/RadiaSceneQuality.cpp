#include <Renderer/RadiaSceneQuality.h>

#include <Core/Math/MathUtility.h>

namespace rocks::render {

namespace {

// 광선 길이의 범위(cm)다.
constexpr float RadiaShortestTrace = 0.01f;
constexpr float RadiaLongestTrace = 1048576.0f;
constexpr float RadiaMinLightingSpeed = 0.5f;
constexpr float RadiaMaxLightingSpeed = 16.0f;
constexpr float RadiaMaxColorBoost = 4.0f;

} // namespace

float RadiaMaxTraceDistanceOf(const RadiaSettings& settings,
                              const PostRadiaSettings& view) noexcept {
    return math::Clamp(view.maxTraceDistance * settings.traceDistanceScale, RadiaShortestTrace,
                       RadiaLongestTrace);
}

float RadiaColorBoostOf(const PostRadiaSettings& view) noexcept {
    return math::Clamp(view.diffuseColorBoost, 1.0f, RadiaMaxColorBoost);
}

RadiaSceneQuality RadiaSceneQualityOf(const RadiaSettings& settings,
                                      Span<const PostRadiaSettings> views) noexcept {
    RadiaSceneQuality out;
    if (views.IsEmpty()) {
        return out;
    }

    const PostRadiaSettings& first = views[0];
    out.lightingQuality = math::Max(first.sceneLightingQuality, 0.0f);
    out.maxTraceDistance = RadiaMaxTraceDistanceOf(settings, first);
    out.diffuseColorBoost = RadiaColorBoostOf(first);
    out.updateSpeed = RadiaMinLightingSpeed;
    for (const PostRadiaSettings& view : views) {
        out.updateSpeed = math::Max(
            out.updateSpeed, math::Min(view.sceneLightingUpdateSpeed, RadiaMaxLightingSpeed));
    }

    return out;
}

bool WantsRadiaFrontLayer(const RadiaSettings& settings, const PostRadiaSettings& view,
                          const IndirectLightingResolution& methods) noexcept {
    return methods.gi == DynamicGiMethod::Radia && TracesReflections(methods.reflection) &&
           settings.translucency.enabled && settings.reflection.frontLayerAllowed &&
           (settings.reflection.frontLayer || view.reflectionFrontLayer);
}

} // namespace rocks::render

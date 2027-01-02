#include <Renderer/VirtualShadowSettings.h>

#include <Core/Math/MathUtility.h>

namespace rocks::render {

namespace {

float ClampBias(float value) noexcept {
    return math::IsFinite(value)
               ? math::Clamp(value, -VirtualShadowMaxResolutionBias, VirtualShadowMaxResolutionBias)
               : 0.0f;
}

VirtualShadowResolutionBias ClampBias(const VirtualShadowResolutionBias& bias) noexcept {
    return {ClampBias(bias.still), ClampBias(bias.moving)};
}

VirtualShadowRayCounts ClampRays(const VirtualShadowRayCounts& counts) noexcept {
    return {math::Min(counts.rays, VirtualShadowMaxRays),
            math::Clamp(counts.samples, 1u, VirtualShadowMaxRaySamples)};
}

} // namespace

VirtualShadowSettings ClampVirtualShadowSettings(const VirtualShadowSettings& settings) noexcept {
    VirtualShadowSettings out = settings;
    out.maxPages = math::Clamp(settings.maxPages, VirtualShadowMinPages, VirtualShadowMaxPages);
    out.maxPageAge = math::Clamp(settings.maxPageAge, 1u, VirtualShadowMaxPageAge);
    out.firstClipmapLevel =
        math::Clamp(settings.firstClipmapLevel, 0, VirtualShadowMaxClipmapLevel);
    out.lastClipmapLevel =
        math::Clamp(settings.lastClipmapLevel, out.firstClipmapLevel, VirtualShadowMaxClipmapLevel);
    out.worldOffsetLodBias =
        math::Clamp(settings.worldOffsetLodBias, 0, VirtualShadowMaxWorldOffsetLodBias);
    out.directionalBias = ClampBias(settings.directionalBias);
    out.localBias = ClampBias(settings.localBias);
    out.normalBias = math::IsFinite(settings.normalBias)
                         ? math::Clamp(settings.normalBias, 0.0f, VirtualShadowMaxNormalBias)
                         : 0.0f;
    out.directionalRays = ClampRays(settings.directionalRays);
    out.localRays = ClampRays(settings.localRays);
    out.screenRayLength =
        math::IsFinite(settings.screenRayLength)
            ? math::Clamp(settings.screenRayLength, 0.0f, VirtualShadowMaxScreenRayLength)
            : 0.0f;
    out.maxSmallLightUpdates =
        math::Min(settings.maxSmallLightUpdates, VirtualShadowMaxSmallLightUpdates);
    return out;
}

} // namespace rocks::render

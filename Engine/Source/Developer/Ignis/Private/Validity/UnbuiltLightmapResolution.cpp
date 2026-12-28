#include <Ignis/UnbuiltLightmapResolution.h>

#include "UnbuiltComponents.h"

#include <IgnisCore/Atlas/LightmapAtlasPlacement.h>
#include <World/World.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>

namespace rocks {

uint32 FindUnbuiltLightmapResolution(World& world, IgnisValidityProvider& provider,
                                     ObjectHandle component) noexcept {
    bool disabled = false;
    bool forceVolumeLightmapsOnly = false;
    auto read = world.WithWorldSettings<WorldSettings>([&](WorldSettings& settings) noexcept {
        disabled = settings.forceNoPrecomputedLighting;
        forceVolumeLightmapsOnly = settings.forceVolumeLightmapsOnly;
    });
    if (!read || disabled) {
        return 0;
    }

    const int32 resolution = bake_validity::FindReceivedLightmapResolution(
        world, provider, forceVolumeLightmapsOnly, world.GetOwningActor(component), component);
    if (resolution <= 0) {
        return 0;
    }

    // 여백 규칙은 atlas에 넣을 때와 같다. 크기 1인 atlas로 물으면 배율이 곧 texel 수다.
    const auto side = static_cast<uint32>(resolution);
    const Vec4 scaleBias = ignis::LightmapCoordinateScaleBias(
        side, side, ignis::LightmapAtlasPlacement{}, ignis::LightmapAtlasSize{1, 1});
    return static_cast<uint32>(scaleBias.x);
}

} // namespace rocks

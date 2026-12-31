#pragma once

#include <IgnisCore/Lightmap/LightmapLayers.h>
#include <IgnisCore/Scene/BakeScene.h>

namespace rocks::ignis {

// 장면의 할당들이 두는 층이다(Docs/Design/Ignis 14.15.4절).
inline LightmapLayers LightmapLayersOf(const BakeScene& scene) noexcept {
    const Optional<BakeSky>& sky = scene.sky;
    const bool isStationary =
        sky.HasValue() && sky.Value().mobility == BakeLightMobility::Stationary;
    LightmapLayers out;
    out.skyOcclusion = isStationary && sky.Value().castShadow;
    if (scene.settings.supportLowQualityLightmaps) {
        out.lowQuality =
            isStationary ? LightmapLowQuality::Separate : LightmapLowQuality::SameAsHigh;
    }

    return out;
}

} // namespace rocks::ignis

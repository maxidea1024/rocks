#pragma once

#include <AssetRuntime/BulkData.h>
#include <StaticLighting/Lightmap/LightmapConstants.h>

namespace rocks {

struct BakedVolumePart;

} // namespace rocks

namespace rocks::bake_publish {

// 자료 패키지에 넣은 볼륨 한 몫의 층이다. 빈 층은 비어 있다.
struct StagedVolumePart {
    // 모든 층에 fn(ref)을 부른다.
    template <class Fn>
    void ForEachLayer(Fn&& fn) const noexcept {
        fn(indirection);
        fn(ambientVector);
        for (const BulkDataRef& layer : shCoefficients) {
            fn(layer);
        }

        fn(skyBentNormal);
        fn(directionalLightShadowing);
    }

    const BakedVolumePart* part = nullptr;
    BulkDataRef indirection;
    BulkDataRef ambientVector;
    BulkDataRef shCoefficients[VolumeLightmapShLayerCount];
    BulkDataRef skyBentNormal;
    BulkDataRef directionalLightShadowing;
};

} // namespace rocks::bake_publish

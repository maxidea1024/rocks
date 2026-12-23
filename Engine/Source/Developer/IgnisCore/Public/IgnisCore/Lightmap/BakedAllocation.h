#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Vector4.h>
#include <IgnisCore/Lightmap/BakedAllocationKey.h>
#include <IgnisCore/Lightmap/BakedAllocationLayers.h>
#include <IgnisCore/Lightmap/LightmapQuantization.h>

namespace rocks::ignis {

// 할당 하나의 후처리를 마친 texel이다(Docs/Design/Ignis 14.15.2절). 여백까지 채웠고 인코딩했다.
// 게시가 atlas에 옮긴다. texel 배열은 모두 줄 순서이고 layers에 없는 층의 배열은 비어 있다.
//
// 예:
//   if ((baked.layers & BakedHighQualityLayer) != 0) {
//       const uint8* texel = &baked.coefficients[0][(y * baked.key.width + x) * 4]; // R, G, B, A
//   }
struct BakedAllocation {
    explicit BakedAllocation(Allocator& allocator) noexcept
        : relevantStaticLights(allocator), irrelevantLights(allocator), coverage(allocator),
          coefficients{Array<uint8>(allocator), Array<uint8>(allocator), Array<uint8>(allocator),
                       Array<uint8>(allocator)},
          skyOcclusion(allocator), shadows{Array<uint8>(allocator), Array<uint8>(allocator),
                                           Array<uint8>(allocator), Array<uint8>(allocator)} {
        static_assert(LightmapCoefficientCount == 4 && StaticShadowChannelCount == 4);
    }

    usize TexelCount() const noexcept {
        return static_cast<usize>(key.width) * key.height;
    }

    BakedAllocationKey key;
    // Baked…Layer bit다. 0이면 라이트맵도 그림자도 없다(구웠지만 빛이 없다).
    uint32 layers = 0;
    // 표본점이 있는 texel 수와 그 가운데 값을 쓸 수 없는 수다(IGN013).
    uint32 coveredTexels = 0;
    uint32 invalidTexels = 0;
    LightmapQuantization quantization;
    // 채널마다 1 / 반그림자 폭이다. 쓰지 않는 채널은 0이다.
    Vec4 invUniformPenumbraSize;
    // 인스턴스의 상자를 비추는 Static 광원과 영향이 없는 Stationary 광원의 BakeScene::lights
    // 번호다(오름차순).
    Array<uint32> relevantStaticLights;
    Array<uint32> irrelevantLights;
    // texel마다 BakedLightmapCoverage와 BakedShadowLayer bit다.
    Array<uint8> coverage;
    // 계수 0–3(HQ 0·1, LQ 2·3)과 하늘 가림이다. texel마다 RGBA8 4 byte다.
    Array<uint8> coefficients[LightmapCoefficientCount];
    Array<uint8> skyOcclusion;
    // 그림자 채널마다 texel당 1 byte다.
    Array<uint8> shadows[StaticShadowChannelCount];
};

} // namespace rocks::ignis

#include <IgnisCore/Lightmap/ResolveLightmapTexel.h>

namespace rocks::ignis {

namespace ResolveLightmapTexel_cpp {

void AddScaled(GatheredLightmapSample& sum, const GatheredLightmapSample& value,
               float scale) noexcept {
    for (uint32 index = 0; index < GatheredLightmapShCoefficientCount; ++index) {
        sum.sh[index] = sum.sh[index] + value.sh[index] * scale;
    }

    sum.shCorrection += value.shCorrection * scale;
    sum.incidentLighting = sum.incidentLighting + value.incidentLighting * scale;
}

} // namespace ResolveLightmapTexel_cpp

LightmapTexelState GetLightmapTexelState(Span<const BakeTexelAccumulator> hemispheres) noexcept {
    LightmapTexelState state = LightmapTexelState::Empty;
    for (const BakeTexelAccumulator& hemisphere : hemispheres) {
        if (!hemisphere.IsInvalid()) {
            return LightmapTexelState::Valid;
        }

        if (hemisphere.FinishedSamples() != 0) {
            state = LightmapTexelState::Invalid;
        }
    }

    return state;
}

LightmapTexelInput ResolveLightmapTexel(Span<const BakeTexelAccumulator> hemispheres) noexcept {
    using namespace ResolveLightmapTexel_cpp;
    uint32 validCount = 0;
    for (const BakeTexelAccumulator& hemisphere : hemispheres) {
        validCount += hemisphere.IsInvalid() ? 0u : 1u;
    }

    LightmapTexelInput input;
    if (validCount == 0) {
        return input;
    }

    const float weight = 1.0f / static_cast<float>(validCount);
    for (const BakeTexelAccumulator& hemisphere : hemispheres) {
        if (hemisphere.IsInvalid()) {
            continue;
        }

        // 쓸 수 있는 반구는 뒷면이 절반 이하라 openCount가 0이 아니다.
        const uint32 openCount = hemisphere.sampleCount - hemisphere.backfaceCount;
        const float perSample = weight / static_cast<float>(hemisphere.sampleCount);
        const float perOpen = weight / static_cast<float>(openCount);
        AddScaled(input.highQuality, hemisphere.direct, perSample);
        AddScaled(input.highQuality, hemisphere.gathered, perOpen);
        AddScaled(input.lowQuality, hemisphere.stationarySky, perOpen);
        input.skyOcclusion = input.skyOcclusion + hemisphere.skyVisibility * perOpen;
    }

    AddScaled(input.lowQuality, input.highQuality, 1.0f);
    input.mapped = true;
    return input;
}

} // namespace rocks::ignis

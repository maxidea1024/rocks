#include <IgnisCore/Volume/BakeVolumeAccumulator.h>

#include <Core/Math/MathUtility.h>

namespace rocks::ignis {

void BakeVolumeHemisphere::Add(const BakeVolumePathSample& sample) noexcept {
    BakeVolumeHemisphere next = *this;
    next.direct.Add(sample.direct);
    next.gathered.Add(sample.gathered);
    next.skyVisibility += sample.skyVisibility;
    if (!sample.isValid || !next.direct.IsFinite() || !next.gathered.IsFinite() ||
        !math::IsFinite(next.skyVisibility.x) || !math::IsFinite(next.skyVisibility.y) ||
        !math::IsFinite(next.skyVisibility.z)) {
        ++rejectedCount;
        return;
    }

    ++next.sampleCount;
    next.backfaceCount += sample.backface == BakeBackfaceHit::First ? 1u : 0u;
    *this = next;
}

bool BakeVolumeAccumulator::IsInvalid() const noexcept {
    // 뒷면 비율의 상한 3 / 10이다.
    constexpr uint64 BackfaceShare = 3;
    constexpr uint64 SampleShare = 10;
    uint64 samples = 0;
    uint64 backfaces = 0;
    for (const BakeVolumeHemisphere& hemisphere : hemispheres) {
        // 표본이 없는 반구도 여기에 걸린다.
        if (hemisphere.sampleCount == hemisphere.backfaceCount) {
            return true;
        }

        samples += hemisphere.sampleCount;
        backfaces += hemisphere.backfaceCount;
    }

    return backfaces * SampleShare > samples * BackfaceShare;
}

VolumeLightmapSample BakeVolumeAccumulator::Resolve() const noexcept {
    VolumeLightmapSample out;
    for (const BakeVolumeHemisphere& hemisphere : hemispheres) {
        const float directScale = 1.0f / static_cast<float>(hemisphere.sampleCount);
        const float gatheredScale =
            1.0f / static_cast<float>(hemisphere.sampleCount - hemisphere.backfaceCount);
        for (uint32 index = 0; index < VolumeLightmapShCoefficientCount; ++index) {
            out.shCoefficients[index] += hemisphere.direct.coefficients[index] * directScale +
                                         hemisphere.gathered.coefficients[index] * gatheredScale;
        }

        out.skyBentNormal += hemisphere.skyVisibility * gatheredScale;
    }

    out.directionalLightShadowing =
        shadowSampleCount > 0
            ? static_cast<float>(shadowOpenCount) / static_cast<float>(shadowSampleCount)
            : 1.0f;
    return out;
}

} // namespace rocks::ignis

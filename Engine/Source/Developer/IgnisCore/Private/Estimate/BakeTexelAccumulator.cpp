#include <IgnisCore/Estimate/BakeTexelAccumulator.h>

#include <Core/Math/MathUtility.h>
#include <IgnisCore/Estimate/BakeRadianceSum.h>

namespace rocks::ignis {

namespace BakeTexelAccumulator_cpp {

bool IsFinite(const Vec3& value) noexcept {
    return math::IsFinite(value.x) && math::IsFinite(value.y) && math::IsFinite(value.z);
}

bool IsFinite(const GatheredLightmapSample& sample) noexcept {
    bool isFinite = math::IsFinite(sample.shCorrection) && IsFinite(sample.incidentLighting);
    for (const Vec3& coefficient : sample.sh) {
        isFinite = isFinite && IsFinite(coefficient);
    }

    return isFinite;
}

} // namespace BakeTexelAccumulator_cpp

void BakeTexelAccumulator::Add(const BakePathSample& sample) noexcept {
    using namespace BakeTexelAccumulator_cpp;
    BakeTexelAccumulator next = *this;
    AddBakeSample(next.direct, sample.direct);
    AddBakeSample(next.gathered, sample.gathered);
    AddBakeSample(next.stationarySky, sample.stationarySky);
    next.skyVisibility += sample.skyVisibility;
    if (!sample.isValid || !IsFinite(next.direct) || !IsFinite(next.gathered) ||
        !IsFinite(next.stationarySky) || !IsFinite(next.skyVisibility)) {
        ++rejectedCount;
        return;
    }

    ++next.sampleCount;
    next.backfaceCount += sample.backface == BakeBackfaceHit::First ? 1u : 0u;
    next.laterBackfaceCount += sample.backface == BakeBackfaceHit::Later ? 1u : 0u;
    *this = next;
}

} // namespace rocks::ignis

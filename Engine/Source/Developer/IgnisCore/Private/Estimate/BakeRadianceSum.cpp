#include <IgnisCore/Estimate/BakeRadianceSum.h>

#include <Base/NumericLimits.h>
#include <IgnisCore/Estimate/BakeSampling.h>

namespace rocks::ignis {

namespace BakeRadianceSum_cpp {

// SH 띠 0·1의 기저 상수와, cosine 로브를 법선으로 투영한 띠마다의 배율이다(UE FSHVector2 —
// SHMath.h, CalcDiffuseTransfer / π).
constexpr float Band0 = 0.282095f;
constexpr float Band1 = 0.488603f;
constexpr float DiffuseBand0 = 0.282095f;
constexpr float DiffuseBand1 = 0.325735f;

} // namespace BakeRadianceSum_cpp

void AddBakeRadiance(GatheredLightmapSample& sum, const Vec3& direction, float cosine,
                     const Vec3& weightedRadiance) noexcept {
    using namespace BakeRadianceSum_cpp;
    if (cosine < 0.0f) {
        return;
    }

    // 부호는 UE SH 기저를 따른다. 런타임 디코딩이 같은 부호를 쓴다.
    const float basis[GatheredLightmapShCoefficientCount] = {
        Band0, -Band1 * direction.y, Band1 * direction.z, -Band1 * direction.x};
    for (uint32 index = 0; index < GatheredLightmapShCoefficientCount; ++index) {
        sum.sh[index] += weightedRadiance * basis[index];
    }

    sum.shCorrection +=
        BakeLuma(weightedRadiance) * (Band0 * DiffuseBand0 + DiffuseBand1 * Band1 * cosine);
    sum.incidentLighting += weightedRadiance * cosine;
}

bool IsBakeRadiance(const Vec3& value) noexcept {
    constexpr float Largest = NumericLimits<float>::Max();
    // NaN은 비교가 거짓이다.
    return value.x >= 0.0f && value.x <= Largest && value.y >= 0.0f && value.y <= Largest &&
           value.z >= 0.0f && value.z <= Largest;
}

void AddBakeSample(GatheredLightmapSample& sum, const GatheredLightmapSample& value) noexcept {
    for (uint32 index = 0; index < GatheredLightmapShCoefficientCount; ++index) {
        sum.sh[index] += value.sh[index];
    }

    sum.shCorrection += value.shCorrection;
    sum.incidentLighting += value.incidentLighting;
}

} // namespace rocks::ignis

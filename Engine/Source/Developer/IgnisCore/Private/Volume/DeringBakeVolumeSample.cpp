#include <IgnisCore/Volume/DeringBakeVolumeSample.h>

#include <Core/Math/MathUtility.h>
#include <DeterministicMath/DeterministicMath.h>
#include <IgnisCore/Estimate/BakeSampling.h>
#include <IgnisCore/Estimate/BakeVolumeSh.h>

namespace rocks::ignis {

namespace DeringBakeVolumeSample_cpp {

constexpr uint32 DirectionCount = 64;
// 띠마다의 첫 계수다.
constexpr uint32 Band1First = 1;
constexpr uint32 Band2First = 4;
// cos 로브의 띠 계수를 π로 나눈 값이다. 부호만 보므로 π는 필요 없다.
constexpr float Band1Lobe = 2.0f / 3.0f;
constexpr float Band2Lobe = 0.25f;
// 띠의 기저 벡터 길이다: √((2l + 1) / 4π).
constexpr float Band1Length = 0.488603f;
constexpr float Band2Length = 0.630783f;
float LengthOf(const float (&luma)[VolumeLightmapShCoefficientCount], uint32 first,
               uint32 end) noexcept {
    float squares = 0.0f;
    for (uint32 index = first; index < end; ++index) {
        squares += luma[index] * luma[index];
    }

    return math::Sqrt(squares);
}

// 구면 Fibonacci 점이다. C 런타임의 삼각함수는 CPU에 따라 끝 bit가 다를 수 있어 쓰지 않는다.
Vec3 DirectionOf(uint32 index) noexcept {
    // 황금각 / π = 3 − √5.
    constexpr double GoldenHalfTurns = 0.76393202250021030;
    const double z = 1.0 - (2.0 * index + 1.0) / DirectionCount;
    const double radius = math::Sqrt(1.0 - z * z);
    const double angle = GoldenHalfTurns * index;
    return Vec3(
        Vec3d(radius * deterministic::CosPi(angle), radius * deterministic::SinPi(angle), z));
}

} // namespace DeringBakeVolumeSample_cpp

void DeringBakeVolumeSample(VolumeLightmapSample& sample) noexcept {
    using namespace DeringBakeVolumeSample_cpp;
    float luma[VolumeLightmapShCoefficientCount];
    for (uint32 index = 0; index < VolumeLightmapShCoefficientCount; ++index) {
        luma[index] = BakeLuma(sample.shCoefficients[index]);
    }

    constexpr float Band0Length = 0.282095f;
    const float even = luma[0] * Band0Length;
    // 띠의 값은 계수 벡터 길이 × 기저 벡터 길이를 넘지 않는다. 대부분은 여기서 끝난다.
    const float reach =
        LengthOf(luma, Band1First, Band2First) * Band1Length * Band1Lobe +
        LengthOf(luma, Band2First, VolumeLightmapShCoefficientCount) * Band2Length * Band2Lobe;
    if (even >= reach) {
        return;
    }

    float lowest = 0.0f;
    for (uint32 direction = 0; direction < DirectionCount; ++direction) {
        const BakeVolumeShBasis basis = BakeVolumeShBasisOf(DirectionOf(direction));
        float band1 = 0.0f;
        float band2 = 0.0f;
        for (uint32 index = Band1First; index < VolumeLightmapShCoefficientCount; ++index) {
            (index < Band2First ? band1 : band2) += luma[index] * basis.values[index];
        }

        lowest = math::Min(lowest, band1 * Band1Lobe + band2 * Band2Lobe);
    }

    if (even + lowest >= 0.0f) {
        return;
    }

    // 띠 0이 0 이하면 방향을 버린다. 잡음 없는 입력에서는 나오지 않는다.
    const float scale = even > 0.0f ? even / -lowest : 0.0f;
    for (uint32 index = Band1First; index < VolumeLightmapShCoefficientCount; ++index) {
        sample.shCoefficients[index] = sample.shCoefficients[index] * scale;
    }
}

} // namespace rocks::ignis

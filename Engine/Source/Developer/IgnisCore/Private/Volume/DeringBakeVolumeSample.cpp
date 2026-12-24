#include <IgnisCore/Volume/DeringBakeVolumeSample.h>

#include <Core/Math/MathUtility.h>
#include <IgnisCore/Estimate/BakeSampling.h>
#include <IgnisCore/Estimate/BakeVolumeSh.h>
#include <Platform/PlatformMath.h>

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
// l²(l + 1)²이다.
constexpr float Band1Window = 4.0f;
constexpr float Band2Window = 36.0f;
// 음수가 아닌 휘도의 SH는 λ = 1/4이면 어느 방향도 음수가 아니다. 그보다 큰 값은 잡음 없는 입력에서
// 나오지 않는다.
constexpr float FirstStrength = 0.25f;
constexpr uint32 MaxDoublings = 16;
constexpr uint32 Bisections = 20;

// 방향마다의 띠 값이다. 띠 0은 방향과 관계없다.
struct Bands {
    float Lowest(float strength) const noexcept {
        const float window1 = 1.0f / (1.0f + strength * Band1Window);
        const float window2 = 1.0f / (1.0f + strength * Band2Window);
        float lowest = band1[0] * window1 + band2[0] * window2;
        for (uint32 index = 1; index < DirectionCount; ++index) {
            lowest = math::Min(lowest, band1[index] * window1 + band2[index] * window2);
        }

        return band0 + lowest;
    }

    float band0 = 0.0f;
    float band1[DirectionCount];
    float band2[DirectionCount];
};

float LengthOf(const float (&luma)[VolumeLightmapShCoefficientCount], uint32 first,
               uint32 end) noexcept {
    float squares = 0.0f;
    for (uint32 index = first; index < end; ++index) {
        squares += luma[index] * luma[index];
    }

    return math::Sqrt(squares);
}

// 구면 Fibonacci 점이다.
Vec3 DirectionOf(uint32 index) noexcept {
    constexpr float GoldenAngle = 2.39996323f;
    const float z = 1.0f - (2.0f * static_cast<float>(index) + 1.0f) / DirectionCount;
    const float radius = math::Sqrt(1.0f - z * z);
    const float angle = GoldenAngle * static_cast<float>(index);
    return Vec3(radius * platform::PlatformMath::Cos(angle),
                radius * platform::PlatformMath::Sin(angle), z);
}

void Scale(VolumeLightmapSample& sample, float window1, float window2) noexcept {
    for (uint32 index = Band1First; index < VolumeLightmapShCoefficientCount; ++index) {
        sample.shCoefficients[index] =
            sample.shCoefficients[index] * (index < Band2First ? window1 : window2);
    }
}

} // namespace DeringBakeVolumeSample_cpp

void DeringBakeVolumeSample(VolumeLightmapSample& sample) noexcept {
    using namespace DeringBakeVolumeSample_cpp;
    float luma[VolumeLightmapShCoefficientCount];
    for (uint32 index = 0; index < VolumeLightmapShCoefficientCount; ++index) {
        luma[index] = BakeLuma(sample.shCoefficients[index]);
    }

    constexpr float Band0Length = 0.282095f;
    Bands bands;
    bands.band0 = luma[0] * Band0Length;
    // 띠의 값은 계수 벡터 길이 × 기저 벡터 길이를 넘지 않는다. 대부분은 여기서 끝난다.
    const float reach =
        LengthOf(luma, Band1First, Band2First) * Band1Length * Band1Lobe +
        LengthOf(luma, Band2First, VolumeLightmapShCoefficientCount) * Band2Length * Band2Lobe;
    if (bands.band0 >= reach) {
        return;
    }

    for (uint32 direction = 0; direction < DirectionCount; ++direction) {
        const BakeVolumeShBasis basis = BakeVolumeShBasisOf(DirectionOf(direction));
        float band1 = 0.0f;
        float band2 = 0.0f;
        for (uint32 index = Band1First; index < VolumeLightmapShCoefficientCount; ++index) {
            (index < Band2First ? band1 : band2) += luma[index] * basis.values[index];
        }

        bands.band1[direction] = band1 * Band1Lobe;
        bands.band2[direction] = band2 * Band2Lobe;
    }

    if (bands.Lowest(0.0f) >= 0.0f) {
        return;
    }

    float high = FirstStrength;
    for (uint32 step = 0; step < MaxDoublings && bands.Lowest(high) < 0.0f; ++step) {
        high *= 2.0f;
    }

    if (bands.Lowest(high) < 0.0f) {
        // 띠 0이 0 이하인 표본이다. 방향을 버린다.
        Scale(sample, 0.0f, 0.0f);
        return;
    }

    float low = 0.0f;
    for (uint32 step = 0; step < Bisections; ++step) {
        const float middle = (low + high) * 0.5f;
        (bands.Lowest(middle) < 0.0f ? low : high) = middle;
    }

    Scale(sample, 1.0f / (1.0f + high * Band1Window), 1.0f / (1.0f + high * Band2Window));
}

} // namespace rocks::ignis

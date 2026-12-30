#include <Renderer/RoughRefraction.h>

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>

// 거친 굴절의 CPU 참조 식이다(Docs/Design/Renderer 53.10절 FU10).
namespace rocks::render {

namespace {

constexpr double LobeVarianceExponent = 1.1;
constexpr double LobeVarianceMaximumRoughness = 0.999;
constexpr double RoughRefractionMeterToCentimeter = 100.0;
// 밉 k의 흐림은 원래 해상도에서 표준편차 2 × 2^k px다.
constexpr double RoughRefractionMipDeviation = 2.0;
constexpr int32 RoughRefractionBlurRadius = 5;
// 거리를 같이 읽는 흐린 밉이다(셰이더 RoughRefractionDistanceMip).
constexpr double RoughRefractionDistanceMip = 4.0;
constexpr double RoughRefractionPercent = 0.01;

double RoughRefractionGaussian(double x) noexcept {
    const double scaled = x / RoughRefractionMipDeviation;
    return platform::PlatformMath::Exp(-0.5 * scaled * scaled);
}

} // namespace

double LobeRoughnessToVariance(double roughness) noexcept {
    const double spread = platform::PlatformMath::Pow(
        math::Clamp(roughness, 0.0, LobeVarianceMaximumRoughness), LobeVarianceExponent);
    return spread / (1.0 - spread);
}

double LobeVarianceToRoughness(double variance) noexcept {
    return platform::PlatformMath::Pow(variance / (1.0 + variance), 1.0 / LobeVarianceExponent);
}

double RoughRefractionDeviation(double roughness) noexcept {
    // UE GetVarianceFromRoughness의 맞춤 다항식이다.
    const double variance =
        roughness *
        (-0.000332564 + roughness * (-0.0168059 + roughness * (0.115569 - 0.0526336 * roughness)));
    return platform::PlatformMath::Sqrt(math::Clamp(variance, 0.0, 1.0));
}

double RoughRefractionPixelRadius(double distance, const Vec2d& halfExtent,
                                  const IntVec2& renderSize, bool orthographic) noexcept {
    const double scale = orthographic ? 1.0 : distance * RoughRefractionMeterToCentimeter;
    return scale * math::Min(halfExtent.x / static_cast<double>(renderSize.x),
                             halfExtent.y / static_cast<double>(renderSize.y));
}

double RoughRefractionMip(double deviation, double maxMip) noexcept {
    if (!(deviation > RoughRefractionMipDeviation)) {
        return 0.0;
    }

    return math::Min(platform::PlatformMath::Log2(deviation / RoughRefractionMipDeviation), maxMip);
}

double RoughRefractionMaxMip(double maxScreenPercent, int32 renderWidth) noexcept {
    const double fraction = math::Clamp(maxScreenPercent * RoughRefractionPercent, 0.0, 1.0);
    const double deviation = fraction * static_cast<double>(renderWidth);
    return deviation > RoughRefractionMipDeviation
               ? platform::PlatformMath::Log2(deviation / RoughRefractionMipDeviation)
               : 0.0;
}

uint32 RoughRefractionMipCount(double maxMip, const IntVec2& renderSize) noexcept {
    const double wanted =
        math::Max(platform::PlatformMath::Ceil(maxMip), RoughRefractionDistanceMip) + 1.0;
    const double shortSide = static_cast<double>(math::Min(renderSize.x, renderSize.y));
    const double limit = shortSide > 1.0
                             ? platform::PlatformMath::Ceil(platform::PlatformMath::Log2(shortSide))
                             : 1.0;
    return static_cast<uint32>(math::Max(math::Min(wanted, limit), 1.0));
}

RoughRefractionBlurTaps MakeRoughRefractionBlurTaps() noexcept {
    RoughRefractionBlurTaps result;
    double sum = 0.0;
    for (uint32 tap = 0; tap < RoughRefractionBlurTapCount; ++tap) {
        const int32 texel = static_cast<int32>(2 * tap) - RoughRefractionBlurRadius;
        const double first = RoughRefractionGaussian(static_cast<double>(texel));
        const double second = texel < RoughRefractionBlurRadius
                                  ? RoughRefractionGaussian(static_cast<double>(texel + 1))
                                  : 0.0;
        const double weight = first + second;
        result.taps[tap] = Vec2d(static_cast<double>(texel) + second / weight, weight);
        sum += weight;
    }

    for (Vec2d& tap : result.taps) {
        tap.y /= sum;
    }

    return result;
}

} // namespace rocks::render

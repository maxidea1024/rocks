#include <Renderer/PostConvolutionBloom.h>

#include "PostMath.h"

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <RenderData/PostSettings.h>

// convolution bloom의 크기 계획과 커널 규칙이다(Docs/Design/Renderer 51.8.11절 PP5c).
namespace rocks::render {

namespace {

using post_math::Inside;

constexpr double ScreenPercentToFraction = 0.01;
constexpr double DiameterToRadius = 0.5;
// 한 축의 가장 짧은 변환이다(radix-4 단계 하나).
constexpr int32 MinTransformLength = 4;
// 입력을 줄이는 단의 상한(1/8)이다.
constexpr uint32 MaxSourceExponent = 3;
// 가운데 둘레의 고리가 끝나는 거리 − 지름(texel)이다.
constexpr int32 RingMargin = 4;
// 커널을 이 배율 이하가 될 때까지 줄인다(UE).
constexpr double MaxKernelMinification = 2.0;

// 내장 커널의 모양이다: 빛무리의 반지름(texel)과 줄어드는 지수, 빛줄기의 폭·길이(texel)와 세기·
// 지수, 가장자리에서 사라지는 반지름, 전체 에너지 가운데 번지는 몫이다.
constexpr double HaloRadius = 3.0;
constexpr double HaloExponent = 1.25;
constexpr double StreakWidth = 0.8;
constexpr double StreakLength = 8.0;
constexpr double StreakStrength = 0.5;
constexpr double StreakExponent = 1.6;
constexpr uint32 StreakLineCount = 3;
constexpr double KernelFadeRadius = 127.0;
constexpr double KernelScatterShare = 0.35;

// NaN이면 거짓이다.
bool Positive(float value) noexcept {
    return value >= 0.0f && math::IsFinite(value);
}

int32 CeilBloomSize(double value) noexcept {
    return static_cast<int32>(math::Ceil(value));
}

int32 TransformLength(int32 size) noexcept {
    int32 length = MinTransformLength;
    while (length < size) {
        length *= 2;
    }

    return length;
}

double KernelHalo(double x, double y) noexcept {
    const double squared = x * x + y * y;
    const double radius = platform::PlatformMath::Sqrt(squared);
    if (radius >= KernelFadeRadius) {
        return 0.0;
    }

    double value =
        platform::PlatformMath::Pow(1.0 + squared / (HaloRadius * HaloRadius), -HaloExponent);
    for (uint32 line = 0; line < StreakLineCount; ++line) {
        const double angle =
            math::Pi<double> * (static_cast<double>(line) / static_cast<double>(StreakLineCount));
        const double across =
            (x * platform::PlatformMath::Sin(angle) - y * platform::PlatformMath::Cos(angle)) /
            StreakWidth;
        value += StreakStrength * platform::PlatformMath::Exp(-across * across) *
                 platform::PlatformMath::Pow(1.0 + radius / StreakLength, -StreakExponent);
    }

    const double fade = 1.0 - (radius * radius) / (KernelFadeRadius * KernelFadeRadius);
    return value * fade * fade;
}

} // namespace

const char* ValidateBloomSettings(const ViewBloomSettings& settings, BloomMethod method,
                                  const PostConvolutionBloomSettings& bloom) noexcept {
    if (!Inside(settings.screenPercentage, MinBloomScreenPercentage, MaxBloomScreenPercentage)) {
        return "bloom screen percentage is out of range";
    }

    if (static_cast<uint8>(method) > static_cast<uint8>(LastBloomMethod)) {
        return "unknown bloom method";
    }

    if (!Positive(bloom.intensity) || !Positive(bloom.scatterDispersion) ||
        !Positive(bloom.preFilterMin) || !Positive(bloom.preFilterMax) ||
        !Positive(bloom.preFilterMultiplier)) {
        return "a convolution bloom intensity or pre-filter value is negative or not finite";
    }

    if (!Inside(bloom.size, 0.0f, 1.0f) || !Inside(bloom.bufferScale, 0.0f, 1.0f)) {
        return "convolution bloom size or buffer scale is outside 0 to 1";
    }

    return nullptr;
}

bool ConvolutionBloomEnabled(const PostSettings& settings) noexcept {
    return settings.bloomMethod == BloomMethod::Convolution && settings.bloomIntensity > 0.0f &&
           settings.convolutionBloom.intensity > 0.0f;
}

float ConvolutionBloomIntensity(const PostSettings& settings) noexcept {
    const PostConvolutionBloomSettings& bloom = settings.convolutionBloom;
    return bloom.scatterDispersion * settings.bloomIntensity * bloom.intensity;
}

bool PlanConvolutionBloom(IntVec2 renderSize, const PostSettings& settings,
                          const ViewBloomSettings& view, int32 maxLength,
                          ConvolutionBloomPlan& out) noexcept {
    out = ConvolutionBloomPlan{};
    if (!ConvolutionBloomEnabled(settings) || renderSize.x <= 0 || renderSize.y <= 0 ||
        maxLength < MinTransformLength) {
        return false;
    }

    const PostConvolutionBloomSettings& bloom = settings.convolutionBloom;
    const double support = math::Clamp(static_cast<double>(bloom.size), 0.0, 1.0);
    const double clampScale = math::Clamp(static_cast<double>(bloom.bufferScale), 0.0, 1.0);
    const double margin =
        DiameterToRadius * (clampScale > 0.0 ? math::Min(support, clampScale) : support);
    const int32 longSide = math::Max(renderSize.x, renderSize.y);
    double fraction =
        math::Clamp(static_cast<double>(view.screenPercentage) * ScreenPercentToFraction, 0.0, 1.0);
    int32 longImage = CeilBloomSize(static_cast<double>(longSide) * fraction);
    if (longImage >= maxLength) {
        // 여백까지 한 번에 변환할 수 있는 크기로 줄인다.
        longImage =
            static_cast<int32>(math::Floor(static_cast<double>(maxLength) / (1.0 + margin)));
        fraction = static_cast<double>(longImage) / static_cast<double>(longSide);
    }

    out.imageSize = IntVec2(
        math::Clamp(CeilBloomSize(static_cast<double>(renderSize.x) * fraction), 1, longImage),
        math::Clamp(CeilBloomSize(static_cast<double>(renderSize.y) * fraction), 1, longImage));
    longImage = math::Max(out.imageSize.x, out.imageSize.y);
    while (out.sourceExponent < MaxSourceExponent &&
           fraction * static_cast<double>(2u << out.sourceExponent) <= 1.0) {
        ++out.sourceExponent;
    }

    const int32 border = math::Min(CeilBloomSize(margin * static_cast<double>(out.imageSize.x)),
                                   maxLength - longImage);
    const int32 kernelSide = CeilBloomSize(support * static_cast<double>(longImage));
    const IntVec2 padded(math::Max(out.imageSize.x + border, kernelSide),
                         math::Max(out.imageSize.y + border, kernelSide));
    out.frequencySize = IntVec2(TransformLength(padded.x), TransformLength(padded.y));
    // 중간 텍스처에 쓰는 양이 적은 쪽을 먼저 변환한다(UE).
    out.verticalFirst = static_cast<int64>(out.frequencySize.y) * padded.x <=
                        static_cast<int64>(out.frequencySize.x) * padded.y;
    out.kernelPixels = static_cast<float>(math::Max(support * static_cast<double>(longImage), 1.0));
    return true;
}

BloomKernelSurvey SurveyBloomKernel(IntVec2 kernelSize, float kernelPixels) noexcept {
    BloomKernelSurvey survey;
    const double ratio = static_cast<double>(kernelSize.x) / static_cast<double>(kernelPixels);
    survey.diameter = static_cast<float>(math::Max(ratio, 1.0));
    const int32 reach = CeilBloomSize(static_cast<double>(survey.diameter)) + RingMargin + 1;
    survey.windowTiles = 2 * ((reach + BloomReduceSide - 1) / BloomReduceSide);
    const int32 half = survey.windowTiles * BloomReduceSide / 2;
    survey.wrap = IntVec2((half + kernelSize.x - 1) / kernelSize.x * kernelSize.x,
                          (half + kernelSize.y - 1) / kernelSize.y * kernelSize.y);
    IntVec2 size = kernelSize;
    double factor = ratio;
    while (factor > MaxKernelMinification && size.x > 1 && size.y > 1) {
        size = IntVec2(size.x / 2, size.y / 2);
        factor *= 0.5;
        ++survey.halvings;
    }

    return survey;
}

ConvolutionBloomApply ComputeConvolutionBloomApply(const float (&center)[3],
                                                   const float (&scatter)[3],
                                                   float intensity) noexcept {
    ConvolutionBloomApply apply;
    float strongest = 0.0f;
    for (uint32 channel = 0; channel < 3; ++channel) {
        strongest = math::Max(strongest, center[channel] + scatter[channel]);
    }

    for (uint32 channel = 0; channel < 3; ++channel) {
        const float total = center[channel] + scatter[channel];
        if (total <= 0.0f) {
            continue;
        }

        const float share = math::Clamp(scatter[channel] * intensity / total, 0.0f, 1.0f);
        const float tint = math::Clamp(total / strongest, 0.0f, 1.0f);
        apply.scene[channel] = tint * (1.0f - share);
        apply.bloom[channel] = tint * share;
    }

    return apply;
}

bool MakeBuiltinBloomKernel(Span<uint16> out) noexcept {
    if (out.Size() < BuiltinBloomKernelValues) {
        return false;
    }

    constexpr int32 Center = BuiltinBloomKernelSize / 2;
    const uint16 opaque = platform::PlatformMath::FloatToHalf(1.0f);
    double scattered = 0.0;
    usize offset = 0;
    for (int32 y = 0; y < BuiltinBloomKernelSize; ++y) {
        for (int32 x = 0; x < BuiltinBloomKernelSize; ++x) {
            const double value =
                KernelHalo(static_cast<double>(x - Center), static_cast<double>(y - Center));
            scattered += value;
            const uint16 half = platform::PlatformMath::FloatToHalf(static_cast<float>(value));
            out[offset] = half;
            out[offset + 1] = half;
            out[offset + 2] = half;
            out[offset + 3] = opaque;
            offset += 4;
        }
    }

    // 가운데 점이 나머지 에너지를 갖는다.
    const uint16 peak = platform::PlatformMath::FloatToHalf(
        static_cast<float>(scattered * (1.0 - KernelScatterShare) / KernelScatterShare));
    const usize middle =
        (static_cast<usize>(Center) * static_cast<usize>(BuiltinBloomKernelSize) + Center) * 4;
    out[middle] = peak;
    out[middle + 1] = peak;
    out[middle + 2] = peak;
    return true;
}

} // namespace rocks::render

#include <Renderer/PostBloom.h>

#include <Core/Math/MathUtility.h>

#include <Platform/PlatformMath.h>

// bloom 계획과 커널이다(Docs/Design/Renderer 29.7절 RS6b).
namespace rocks::render {

// bloom 단은 장면 사슬 단을 그대로 쓸 수 있다(UE Gaussian bloom 6단 = 장면 사슬 6단).
static_assert(PostBloomStageCount == PostSceneChainStageCount);

namespace {

int32 BloomDivideRoundUp(int32 value, int32 divisor) noexcept {
    return (value + divisor - 1) / divisor;
}

} // namespace

double BloomGaussianWeight(double x, double radius) noexcept {
    const double distance = math::Abs(x) / radius;
    return platform::PlatformMath::Exp(PostBloomGaussianExponent * distance * distance);
}

double BloomBlurRadius(int32 width, double sizePercent) noexcept {
    return static_cast<double>(width) * sizePercent * PostBloomPercentToScale *
           PostBloomDiameterToRadius;
}

void ComputeBloomKernel(double radius, BloomKernel& out) noexcept {
    out = BloomKernel{};
    const double maximum = static_cast<double>(PostBloomMaxSamples - 1);
    const double clamped = math::Clamp(radius, PostBloomMinRadius, maximum);
    const int32 ceiling = static_cast<int32>(math::Ceil(clamped));
    const int32 integer = ceiling < static_cast<int32>(PostBloomMaxSamples - 1)
                              ? ceiling
                              : static_cast<int32>(PostBloomMaxSamples - 1);
    double sum = 0.0;
    for (int32 index = -integer; index <= integer; index += 2) {
        const double weight0 = BloomGaussianWeight(index, clamped);
        const double weight1 = index != integer ? BloomGaussianWeight(index + 1, clamped) : 0.0;
        const double total = weight0 + weight1;
        out.offsets[out.count] = static_cast<double>(index) + weight1 / total;
        out.weights[out.count] = total;
        sum += total;
        ++out.count;
    }

    for (uint32 sample = 0; sample < out.count; ++sample) {
        out.weights[sample] /= sum;
    }
}

IntVec2 BloomDownscaledExtent(IntVec2 extent, IntVec2 divisor) noexcept {
    const int32 x = BloomDivideRoundUp(extent.x, divisor.x);
    const int32 y = BloomDivideRoundUp(extent.y, divisor.y);
    return IntVec2(x > 1 ? x : 1, y > 1 ? y : 1);
}

IntVec2 PostHalfResolutionSize(IntVec2 viewRectMin, IntVec2 renderSize) noexcept {
    if (renderSize.x <= 0 || renderSize.y <= 0) {
        return IntVec2(0, 0);
    }

    const IntVec2 halfMin(viewRectMin.x / 2, viewRectMin.y / 2);
    const IntVec2 halfMax = BloomDownscaledExtent(viewRectMin + renderSize, IntVec2(2, 2));
    const IntVec2 size(halfMax.x - halfMin.x, halfMax.y - halfMin.y);
    return IntVec2(size.x > 1 ? size.x : 1, size.y > 1 ? size.y : 1);
}

void PostSceneChainSizes(IntVec2 viewRectMin, IntVec2 renderSize,
                         IntVec2 (&out)[PostSceneChainStageCount]) noexcept {
    for (IntVec2& size : out) {
        size = IntVec2(0, 0);
    }

    if (renderSize.x <= 0 || renderSize.y <= 0) {
        return;
    }

    const IntVec2 two(2, 2);
    IntVec2 rectMin(viewRectMin.x / 2, viewRectMin.y / 2);
    IntVec2 rectMax = BloomDownscaledExtent(viewRectMin + renderSize, two);
    for (uint32 stage = 0; stage < PostSceneChainStageCount; ++stage) {
        if (stage > 0) {
            rectMin = IntVec2(rectMin.x / 2, rectMin.y / 2);
            rectMax = BloomDownscaledExtent(rectMax, two);
        }

        const IntVec2 size(rectMax.x - rectMin.x, rectMax.y - rectMin.y);
        out[stage] = IntVec2(size.x > 1 ? size.x : 1, size.y > 1 ? size.y : 1);
    }
}

bool PlanBloom(IntVec2 viewRectMin, IntVec2 renderSize, const PostSettings& settings,
               BloomPlan& out) noexcept {
    out = BloomPlan{};
    const double intensity = static_cast<double>(settings.bloomIntensity) *
                             static_cast<double>(settings.bloomGaussianIntensity);
    if (!(intensity > 0.0) || renderSize.x <= 0 || renderSize.y <= 0) {
        return false;
    }

    // 1단은 half-res 장면 색 크기다(51.4.2절 PP1b1 — bloom은 장면 사슬 단 크기를 쓴다).
    IntVec2 sizes[PostSceneChainStageCount];
    PostSceneChainSizes(viewRectMin, renderSize, sizes);
    const double tintScale = intensity / static_cast<double>(PostBloomStageCount);
    for (uint32 stage = 0; stage < PostBloomStageCount; ++stage) {
        BloomStagePlan& plan = out.stages[stage];
        const IntVec2 size = sizes[stage];
        plan.size = size;
        const double percent = static_cast<double>(settings.bloomSizes[stage]) *
                               static_cast<double>(settings.bloomSizeScale);
        plan.blurred = settings.bloomSizes[stage] > PostBloomMinStageSize;
        plan.radius = BloomBlurRadius(size.x, percent);
        plan.fast = plan.radius >= PostBloomFastBlurRadius;
        plan.horizontalSize = plan.fast ? BloomDownscaledExtent(size, IntVec2(2, 1)) : size;
        for (uint32 channel = 0; channel < 3; ++channel) {
            plan.tint[channel] =
                static_cast<float>(settings.bloomTints[stage][channel] * tintScale);
        }
    }

    out.threshold = settings.bloomThreshold > PostBloomThresholdOff;
    out.thresholdValue = settings.bloomThreshold;
    return true;
}

} // namespace rocks::render

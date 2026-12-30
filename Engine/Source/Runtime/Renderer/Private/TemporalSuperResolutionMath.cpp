#include <Renderer/TemporalSuperResolutionMath.h>

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Renderer/TemporalAA.h>

// temporal super resolution의 CPU 계산이다(Docs/Design/Renderer 54.1절 TS1).
namespace rocks::render {

namespace {

// jitter 표본 수로 쓰는 소수다(UE kFirstPrimeNumbers).
constexpr uint8 SuperResolutionPrimes[] = {
    2,   3,   5,   7,   11,  13,  17,  19,  23,  29,  31,  37,  41,  43,  47,  53,  59,  61,
    67,  71,  73,  79,  83,  89,  97,  101, 103, 107, 109, 113, 127, 131, 137, 139, 149, 151,
    157, 163, 167, 173, 179, 181, 191, 193, 197, 199, 211, 223, 227, 229, 233, 239, 241, 251};
constexpr uint32 SuperResolutionPrimeCount =
    sizeof(SuperResolutionPrimes) / sizeof(SuperResolutionPrimes[0]);
// 가장 작은 표본 수(11)의 자리다.
constexpr uint32 SuperResolutionFirstPrime = 4;

bool SuperResolutionInRange(float value, float low, float high) noexcept {
    // NaN은 어느 비교도 참이 아니다.
    return value >= low && value <= high;
}

int32 SuperResolutionScaledSize(int32 size, float scale) noexcept {
    return static_cast<int32>(platform::PlatformMath::Ceil(static_cast<float>(size) * scale));
}

} // namespace

bool IsValidSuperResolutionSettings(const PostSuperResolutionSettings& settings) noexcept {
    return SuperResolutionInRange(settings.historySampleCount, SuperResolutionMinSampleCount,
                                  SuperResolutionMaxSampleCount) &&
           SuperResolutionInRange(settings.historyScreenPercentage, 100.0f, 200.0f) &&
           settings.historyUpdateQuality <= LastSuperResolutionUpdateQuality &&
           static_cast<uint32>(settings.rejectionMode) <=
               static_cast<uint32>(LastSuperResolutionRejectionMode) &&
           SuperResolutionInRange(settings.rejectionSampleCount, 0.0f, 32.0f) &&
           SuperResolutionInRange(settings.rejectionExposureOffset, -20.0f, 20.0f) &&
           settings.rejectionAntiAliasingQuality <= LastSuperResolutionAntiAliasingQuality &&
           SuperResolutionInRange(settings.flickeringFrameRateCap, 1.0f, 1000.0f) &&
           SuperResolutionInRange(settings.flickeringPeriod, 0.0f, 60.0f) &&
           SuperResolutionInRange(settings.flickeringMaxParallaxVelocity, 0.01f, 1000.0f) &&
           SuperResolutionInRange(settings.velocityWeightClampingSampleCount, 0.0f, 32.0f) &&
           SuperResolutionInRange(settings.velocityWeightClampingPixelSpeed, 0.001f, 1000.0f) &&
           SuperResolutionInRange(settings.reprojectionFieldAntiAliasPixelSpeed, 0.0f, 100.0f) &&
           settings.resurrectionPersistentFrameCount >= SuperResolutionMinPersistentFrames &&
           settings.resurrectionPersistentFrameCount <= SuperResolutionMaxPersistentFrames &&
           settings.resurrectionPersistentFrameInterval >= SuperResolutionMinPersistentInterval &&
           settings.resurrectionPersistentFrameInterval <= SuperResolutionMaxPersistentInterval &&
           static_cast<uint32>(settings.thinGeometryRange) <=
               static_cast<uint32>(LastSuperResolutionThinRange) &&
           SuperResolutionInRange(settings.thinGeometryMaxRelaxation, 0.0f, 1.0f) &&
           SuperResolutionInRange(settings.thinGeometryMinLineContrast, 0.0f, 1.0f) &&
           SuperResolutionInRange(settings.thinGeometryLineFadeRate, 0.0f, 1.0f) &&
           SuperResolutionInRange(settings.thinGeometryLineFadeRateInside, 0.0f, 1.0f) &&
           SuperResolutionInRange(settings.thinGeometryLineWeight, 0.0f, 1.0f) &&
           SuperResolutionInRange(settings.thinGeometryErrorMultiplier,
                                  SuperResolutionMinThinErrorScale,
                                  SuperResolutionMaxThinErrorScale) &&
           SuperResolutionInRange(settings.thinGeometryTranslucencyThreshold, 0.0f, 1.0f) &&
           settings.visualizationMode >= FirstSuperResolutionVisualizationMode &&
           settings.visualizationMode <= LastSuperResolutionVisualizationMode;
}

Result<SuperResolutionPlan> MakeSuperResolutionPlan(const PostSuperResolutionSettings& settings,
                                                    const SuperResolutionFrame& frame) noexcept {
    using PlanResult = Result<SuperResolutionPlan>;
    const int32 maxSize = static_cast<int32>(
        math::Min(frame.maxTextureSize, static_cast<uint32>(NumericLimits<int32>::Max())));
    if (!IsValidSuperResolutionSettings(settings) || frame.renderSize.x < 1 ||
        frame.renderSize.y < 1 || frame.outputSize.x < 1 || frame.outputSize.y < 1 ||
        frame.outputSize.x > maxSize || frame.outputSize.y > maxSize ||
        !math::IsFinite(frame.deltaTime) || !(frame.preExposure > 0.0f) ||
        !math::IsFinite(frame.preExposure) || !(frame.historyPreExposure >= 0.0f) ||
        !math::IsFinite(frame.historyPreExposure)) {
        return PlanResult::Failure(ErrorCode::InvalidArgument);
    }

    SuperResolutionPlan plan;
    const float scale = settings.historyScreenPercentage / 100.0f;
    plan.historySize = IntVec2(SuperResolutionScaledSize(frame.outputSize.x, scale),
                               SuperResolutionScaledSize(frame.outputSize.y, scale));
    if (plan.historySize.x > maxSize || plan.historySize.y > maxSize) {
        plan.historySize = frame.outputSize;
    }

    const float historyWidth = static_cast<float>(plan.historySize.x);
    const float outputWidth = static_cast<float>(frame.outputSize.x);
    const float renderWidth = static_cast<float>(frame.renderSize.x);
    plan.inputToHistory = historyWidth / renderWidth;
    plan.outputToHistory = historyWidth / outputWidth;
    plan.outputToInput = renderWidth / outputWidth;
    const float historyArea = math::Square(plan.outputToHistory);
    plan.historySamples = settings.historySampleCount / historyArea;
    plan.hysteresis = 1.0f / plan.historySamples;
    plan.theoreticalBlend =
        1.0f / (1.0f + settings.historySampleCount / math::Square(plan.outputToInput));
    plan.rejectionClamp = 1.0f - (settings.rejectionSampleCount / historyArea) * plan.hysteresis;
    plan.velocityClamp = math::Clamp(
        1.0f - settings.velocityWeightClampingSampleCount * plan.hysteresis, 0.0f, 1.0f);
    plan.inversePixelSpeed =
        1.0f / (settings.velocityWeightClampingPixelSpeed * plan.outputToHistory);
    plan.historyExposureScale =
        frame.historyPreExposure > 0.0f ? frame.preExposure / frame.historyPreExposure : 1.0f;

    const float frameScale = settings.flickeringAdjustToFrameRate && frame.deltaTime > 0.0f
                                 ? frame.deltaTime * settings.flickeringFrameRateCap
                                 : 1.0f;
    plan.flickeringPeriod =
        settings.flickering ? settings.flickeringPeriod / math::Max(frameScale, 1.0f) : 0.0f;
    const float keep = 1.0f - SuperResolutionMinBlend;
    plan.variationThreshold =
        Vec2(1.0f - platform::PlatformMath::Pow(keep, plan.flickeringPeriod),
             1.0f - platform::PlatformMath::Pow(keep, SuperResolutionThinPeriodScale *
                                                          plan.flickeringPeriod));
    plan.inverseMaxParallax = 1.0f / (frameScale * settings.flickeringMaxParallaxVelocity *
                                      renderWidth / SuperResolutionReferenceWidth);
    plan.antiAliasingQuality = settings.historyUpdateQuality == 0
                                   ? 0u
                                   : math::Clamp(settings.rejectionAntiAliasingQuality, 1u, 2u);
    plan.fieldThreshold =
        math::Square(math::Max(settings.reprojectionFieldAntiAliasPixelSpeed / plan.outputToInput,
                               SuperResolutionMinFieldSpeed));
    // 잎이 아닌 것은 깜박임 판정이나 밝기 선이 함께 지켜야 하므로, 둘 다 없으면 잎만 찾는다.
    plan.thinVarying =
        settings.thinGeometryRange == SuperResolutionThinRange::Varying &&
        (plan.flickeringPeriod > 0.0f || settings.thinGeometryMinLineContrast > 0.0f);
    plan.thinDepthScale =
        plan.thinVarying
            ? math::Max(settings.thinGeometryErrorMultiplier * SuperResolutionVaryingErrorScale,
                        1.0f)
            : settings.thinGeometryErrorMultiplier;
    return PlanResult::Success(plan);
}

uint32 SuperResolutionSampleCount(double fractionX) noexcept {
    const uint32 samples = TemporalSampleCount(true, fractionX);
    const uint32 first = math::Max(SuperResolutionFirstPrime, (samples - 1) / 5);
    for (uint32 index = first; index < SuperResolutionPrimeCount; ++index) {
        if (SuperResolutionPrimes[index] >= samples) {
            return SuperResolutionPrimes[index];
        }
    }

    return samples;
}

Mat4d ComputeRotationalClipToPrevClip(const RenderView& current,
                                      const RenderView& previous) noexcept {
    return current.clipToTranslatedWorldNoJitter * previous.translatedWorldToClipNoJitter;
}

} // namespace rocks::render

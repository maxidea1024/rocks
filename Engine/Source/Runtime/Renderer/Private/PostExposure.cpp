#include <Renderer/PostExposure.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Renderer/RendererLog.h>

#include <Platform/PlatformMath.h>

// 노출 파라미터와 CPU 참조다(Docs/Design/Renderer 29.3절 RS6a).
namespace rocks::render {

namespace {

// UE 백분율 → 비율(0.01)이다.
constexpr double PercentToScale = 0.01;

double Exp2(double value) noexcept {
    return platform::PlatformMath::Pow(2.0, value);
}

double Log2(double value) noexcept {
    return platform::PlatformMath::Log2(value);
}

// UE EV100ToLuminance(LuminanceMax × 2^EV100)다.
double Ev100ToLuminance(double luminanceMax, double ev100) noexcept {
    return luminanceMax * Exp2(ev100);
}

double ExponentialAdaption(double current, double target, double frameTime, double speed,
                           double m) noexcept {
    const double factor = 1.0 - Exp2(-frameTime * speed);
    return current + (target - current) * factor * m;
}

double LinearAdaption(double current, double target, double frameTime, double speed) noexcept {
    const double offset = frameTime * speed;
    return current < target ? math::Min(target, current + offset)
                            : math::Max(target, current - offset);
}

} // namespace

double ManualExposureEv100(const PostSettings& settings) noexcept {
    if (!settings.applyPhysicalCameraExposure) {
        return 0.0;
    }

    const double fstop = settings.cameraFstop;
    return Log2(fstop * fstop * static_cast<double>(settings.cameraShutterSpeed) * 100.0 /
                math::Max(1.0, static_cast<double>(settings.cameraIso)));
}

AutoExposureMethod ResolveAutoExposureMethod(AutoExposureMethod method,
                                             const EyeAdaptationOptions& options) noexcept {
    AutoExposureMethod resolved = method;
    if (options.quality == ExposureBasicQuality && resolved != AutoExposureMethod::Manual) {
        resolved = AutoExposureMethod::Basic;
    }

    switch (options.methodOverride) {
    case ExposureOverrideHistogram:
        resolved = AutoExposureMethod::Histogram;
        break;
    case ExposureOverrideBasic:
        resolved = AutoExposureMethod::Basic;
        break;
    case ExposureOverrideManual:
        resolved = AutoExposureMethod::Manual;
        break;
    default:
        break;
    }

    return options.showFlag ? resolved : AutoExposureMethod::Manual;
}

void ExposureLuminanceWeights(int32 method, double (&out)[3]) noexcept {
    for (uint32 channel = 0; channel < 3; ++channel) {
        out[channel] = method == ExposureLuminanceMethodNtsc ? ExposureNtscLuminanceWeights[channel]
                       : method == ExposureLuminanceMethodWorkingColorSpace
                           ? ExposureRec709LuminanceWeights[channel]
                           : ExposureUniformLuminanceWeight;
    }
}

void ExposureCurveLutScaleBias(uint32 samples, double minX, double maxX, double& scale,
                               double& bias) noexcept {
    // 뒤집힌 범위(max < min)는 음의 배율로 내림차순 축을 읽는다(UE
    // GetExposureCompensationCurveLUTScaleBias — 개정 552). 같으면 0으로 나누므로 첫 표본이다.
    const bool valid = maxX != minX && samples > 0;
    scale = valid ? static_cast<double>(samples - 1) / (maxX - minX) : 0.0;
    bias = valid ? -minX * scale : 0.0;
}

double ExposureCompensationFromCurve(const PostCurve& curve, double lastAverageSceneLuminance,
                                     double luminanceMax) noexcept {
    if (!curve.present || !(lastAverageSceneLuminance > 0.0)) {
        return 1.0;
    }

    // UE LuminanceToEV100(LuminanceMax, L) + log2(1 ÷ 0.18)다.
    const double ev =
        Log2(lastAverageSceneLuminance / luminanceMax) + Log2(1.0 / ExposureMiddleGrey);
    return Exp2(static_cast<double>(EvaluatePostCurve(curve, static_cast<float>(ev), 0.0f)));
}

EyeAdaptationParameters ComputeEyeAdaptationParameters(const PostSettings& settings) noexcept {
    return ComputeEyeAdaptationParameters(settings, EyeAdaptationOptions{});
}

EyeAdaptationParameters
ComputeEyeAdaptationParameters(const PostSettings& settings,
                               const EyeAdaptationOptions& options) noexcept {
    EyeAdaptationParameters out;
    const AutoExposureMethod method = ResolveAutoExposureMethod(settings.exposureMethod, options);
    out.manual = method == AutoExposureMethod::Manual;
    out.basic = method == AutoExposureMethod::Basic;
    const bool extended = options.extendLuminanceRange;
    // 확장을 끄면 흰 점 휘도 최대가 1이고 밝기·histogram 범위는 휘도·log2 휘도 그대로다(UE
    // LuminanceMaxFromLensAttenuation·:610–611·:659–668).
    out.luminanceMax = extended ? ExposureLensAttenuationReference /
                                      math::Max(options.lensAttenuation, ExposureMinLensAttenuation)
                                : 1.0;
    const double logShift = extended ? Log2(out.luminanceMax) : 0.0;
    const double logMax = settings.histogramLogMax + logShift;
    const double logMin = math::Min(settings.histogramLogMin + logShift, logMax - 1.0);
    out.highPercent = math::Clamp(static_cast<double>(settings.exposureHighPercent),
                                  ExposureMinPercent, ExposureMaxPercent) *
                      PercentToScale;
    out.lowPercent = math::Min(math::Clamp(static_cast<double>(settings.exposureLowPercent),
                                           ExposureMinPercent, ExposureMaxPercent) *
                                   PercentToScale,
                               out.highPercent);
    // 흰 점과 보정의 갈래 넷(UE :638–689): 디버그 보기 → 1·보정 1, 고정 노출 → 고정 EV100(확장
    // 무시)·보정 1, show flag 켬 → 수동 식 또는 밝기 범위, 끔 → 1·보정 1.
    double minWhite = 1.0;
    double maxWhite = 1.0;
    out.compensation = Exp2(settings.exposureBias);
    out.curveAllowed = !options.debugView && !options.fixedExposure;
    // 커브 LUT(51.4.6절 PP1f2 — UE IsCurveLUTUsed)와 LUT 밖 CPU 커브(UE :633)다.
    out.curveLut = settings.autoExposureBiasCurve.present && options.curveLut && out.curveAllowed;
    out.curveLutSamples = out.curveLut
                              ? static_cast<uint32>(math::Clamp(options.curveLutSamples, 1,
                                                                ExposureCurveLutMaxSamples))
                              : 1u;
    out.curveLutMinX = options.curveLutMinX;
    out.curveLutMaxX = options.curveLutMaxX;
    if (out.curveLut) {
        ExposureCurveLutScaleBias(out.curveLutSamples, out.curveLutMinX, out.curveLutMaxX,
                                  out.curveLutScale, out.curveLutBias);
    }

    out.compensationCurve =
        out.curveLut
            ? 1.0
            : ExposureCompensationFromCurve(settings.autoExposureBiasCurve,
                                            options.lastAverageSceneLuminance, out.luminanceMax);
    ExposureLuminanceWeights(options.luminanceMethod, out.luminanceWeights);
    if (options.debugView) {
        out.compensation = 1.0;
        out.compensationCurve = 1.0;
    } else if (options.fixedExposure) {
        out.compensation = 1.0;
        out.compensationCurve = 1.0;
        minWhite = maxWhite = Ev100ToLuminance(out.luminanceMax, options.fixedEv100);
    } else if (options.showFlag) {
        if (out.manual) {
            minWhite = maxWhite = Ev100ToLuminance(out.luminanceMax, ManualExposureEv100(settings));
        } else if (extended) {
            minWhite = Ev100ToLuminance(out.luminanceMax, settings.exposureMinEv100);
            maxWhite = Ev100ToLuminance(out.luminanceMax, settings.exposureMaxEv100);
        } else {
            minWhite = settings.exposureMinEv100;
            maxWhite = settings.exposureMaxEv100;
        }
    } else {
        out.compensation = 1.0;
        out.compensationCurve = 1.0;
    }

    minWhite = math::Min(minWhite, maxWhite);
    out.histogramScale = 1.0 / (logMax - logMin);
    out.histogramBias = -logMin * out.histogramScale;
    // Basic은 검정이 NaN·아주 작은 값이 되지 않게 작은 하한만 둔다(UE :690–693).
    out.luminanceMin = out.basic ? ExposureBasicLuminanceMin : Exp2(logMin);
    out.speedUp = settings.exposureSpeedUp;
    out.speedDown = settings.exposureSpeedDown;
    out.startDistance = options.transitionDistance;
    out.blackBucketInfluence = options.blackBucketInfluence;
    const double startTimeUp = out.startDistance / math::Max(out.speedUp, ExposureMinSpeed);
    const double startTimeDown = out.startDistance / math::Max(out.speedDown, ExposureMinSpeed);
    out.exponentialUpM = ExposureReferenceFrameTime /
                         ((1.0 - Exp2(-ExposureReferenceFrameTime * out.speedUp)) * startTimeUp);
    out.exponentialDownM =
        ExposureReferenceFrameTime /
        ((1.0 - Exp2(-ExposureReferenceFrameTime * out.speedDown)) * startTimeDown);
    out.minAverageLuminance = minWhite * ExposureMiddleGrey;
    out.maxAverageLuminance = maxWhite * ExposureMiddleGrey;
    // 범위가 비었거나 속도가 음수면 수동처럼 바로 목표다(UE bValidRange·bValidSpeeds).
    out.alwaysForceTarget = out.manual ||
                            !(settings.exposureMinEv100 < settings.exposureMaxEv100) ||
                            settings.exposureSpeedDown < 0.0f || settings.exposureSpeedUp < 0.0f;
    return out;
}

void AccumulateHistogram(double luminance, double weight, const EyeAdaptationParameters& parameters,
                         Span<double> histogram) noexcept {
    const double position =
        math::Clamp(Log2(luminance) * parameters.histogramScale + parameters.histogramBias, 0.0,
                    1.0) *
        static_cast<double>(PostHistogramBucketCount - 1);
    const uint32 last = PostHistogramBucketCount - 1;
    const uint32 floored = static_cast<uint32>(position);
    const uint32 bucket0 = floored < last ? floored : last;
    const uint32 bucket1 = bucket0 < last ? bucket0 + 1 : last;
    const double weight1 = position - math::Floor(position);
    double weight0 = 1.0 - weight1;
    if (bucket0 == 0) {
        weight0 *= parameters.blackBucketInfluence;
    }

    histogram[bucket0] += weight0 * weight;
    histogram[bucket1] += weight1 * weight;
}

double HistogramAverageLuminance(Span<const double> histogram,
                                 const EyeAdaptationParameters& parameters) noexcept {
    if (math::Abs(parameters.lowPercent - parameters.highPercent) < ExposurePercentEqualEpsilon) {
        return 1.0;
    }

    double sum = 0.0;
    for (const double value : histogram) {
        sum += value;
    }

    double minFraction = sum * parameters.lowPercent;
    double maxFraction = sum * parameters.highPercent;
    double weightedLog = 0.0;
    double weight = 0.0;
    for (uint32 index = 0; index < histogram.Size(); ++index) {
        double value = histogram[index];
        const double sub = math::Min(value, minFraction);
        value -= sub;
        minFraction -= sub;
        maxFraction -= sub;
        value = math::Min(value, maxFraction);
        maxFraction -= value;
        const double logLuminance =
            (static_cast<double>(index) / static_cast<double>(PostHistogramBucketCount - 1) -
             parameters.histogramBias) /
            parameters.histogramScale;
        weightedLog += logLuminance * value;
        weight += value;
    }

    if (weight == 0.0) {
        return parameters.minAverageLuminance / ExposureMiddleGrey;
    }

    return Exp2(weightedLog / weight);
}

double BasicLogLuminanceAlpha(double luminance,
                              const EyeAdaptationParameters& parameters) noexcept {
    const double logLuminance =
        math::Clamp(Log2(luminance), ExposureBasicLogMin, ExposureBasicLogMax);
    return parameters.histogramScale * logLuminance + parameters.histogramBias;
}

double MeterMaskWeight(const ExposureMeterMask& mask, double u, double v) noexcept {
    if (mask.values.Size() == 0 || mask.width <= 0 || mask.height <= 0) {
        return 1.0;
    }

    const double px = u * static_cast<double>(mask.width) - 0.5;
    const double py = v * static_cast<double>(mask.height) - 0.5;
    const double bx = math::Floor(px);
    const double by = math::Floor(py);
    const double fx = px - bx;
    const double fy = py - by;
    const auto clampIndex = [](double index, int32 size) noexcept {
        return index < 0.0 ? 0 : (index > size - 1 ? size - 1 : static_cast<int32>(index));
    };
    const int32 x0 = clampIndex(bx, mask.width);
    const int32 x1 = clampIndex(bx + 1.0, mask.width);
    const int32 y0 = clampIndex(by, mask.height);
    const int32 y1 = clampIndex(by + 1.0, mask.height);
    const auto at = [&mask](int32 x, int32 y) noexcept {
        return mask.values[static_cast<usize>(y) * static_cast<usize>(mask.width) + x];
    };
    const double top = math::Lerp(at(x0, y0), at(x1, y0), fx);
    const double bottom = math::Lerp(at(x0, y1), at(x1, y1), fx);
    return math::Lerp(top, bottom, fy);
}

bool BakeExposureCurveLut(const PostCurve& curve, double minX, double maxX,
                          Span<uint16> out) noexcept {
    if (out.Size() == 0) {
        return false;
    }

    const usize count = out.Size();
    const double delta = count > 1 ? (maxX - minX) / static_cast<double>(count - 1) : 0.0;
    for (usize index = 0; index < count; ++index) {
        const float ev = static_cast<float>(minX + delta * static_cast<double>(index));
        const float bias = EvaluatePostCurve(curve, ev, 0.0f);
        out[index] = platform::PlatformMath::FloatToHalf(static_cast<float>(Exp2(bias)));
    }

    return true;
}

bool BakeExposureCurveLut(const PostCurve& curve, Span<uint16> out) noexcept {
    return out.Size() == ExposureCurveLutSize &&
           BakeExposureCurveLut(curve, ExposureCurveLutMinEv, ExposureCurveLutMaxEv, out);
}

double ExposureCurveFactor(Span<const uint16> lut, double averageLuminance,
                           const EyeAdaptationParameters& parameters) noexcept {
    if (lut.Size() == 0) {
        return 1.0;
    }

    const double ev = Log2(averageLuminance / ExposureMiddleGrey / parameters.luminanceMax);
    const double last = static_cast<double>(lut.Size() - 1);
    const double position =
        math::Clamp(ev * parameters.curveLutScale + parameters.curveLutBias, 0.0, last);
    const usize index0 = static_cast<usize>(position);
    const usize index1 = index0 + 1 < lut.Size() ? index0 + 1 : index0;
    const double a = static_cast<double>(platform::PlatformMath::HalfToFloat(lut[index0]));
    const double b = static_cast<double>(platform::PlatformMath::HalfToFloat(lut[index1]));
    return math::Lerp(a, b, position - static_cast<double>(index0));
}

double BasicAverageLuminance(Span<const double> alpha, int32 width, int32 height,
                             const EyeAdaptationParameters& parameters,
                             const ExposureMeterMask& mask) noexcept {
    const uint32 side = ExposureBasicGridSide;
    const uint32 rectWidth = width > 0 ? static_cast<uint32>(width) : 0u;
    const uint32 rectHeight = height > 0 ? static_cast<uint32>(height) : 0u;
    if (alpha.Size() < static_cast<usize>(rectWidth) * rectHeight) {
        Log::Error(LogRenderer,
                   "Basic exposure average got {Count} alpha values for a {Width}x{Height} stage; "
                   "the average is 0",
                   alpha.Size(), width, height);
        return 0.0;
    }
    double value = 0.0;
    double weight = 0.0;
    for (uint32 gridY = 0; gridY < side; ++gridY) {
        for (uint32 gridX = 0; gridX < side; ++gridX) {
            const uint32 minX = rectWidth * gridX / side;
            const uint32 maxX = rectWidth * (gridX + 1) / side;
            const uint32 minY = rectHeight * gridY / side;
            const uint32 maxY = rectHeight * (gridY + 1) / side;
            if (maxX == minX || maxY == minY) {
                weight += ExposureBasicEmptyWeight;
                continue;
            }

            double regionValue = 0.0;
            double regionWeight = 0.0;
            for (uint32 x = minX; x < maxX; ++x) {
                for (uint32 y = minY; y < maxY; ++y) {
                    const double sample = alpha[static_cast<usize>(y) * rectWidth + x];
                    // UE ScreenUV = (i ÷ 폭, j ÷ 높이) — 0.5를 더하지 않는다.
                    const double maskWeight =
                        MeterMaskWeight(mask, static_cast<double>(x) / rectWidth,
                                        static_cast<double>(y) / rectHeight);
                    double sampleWeight = math::Max(maskWeight, ExposureBasicMinWeight);
                    const double position = math::Clamp(sample, 0.0, 1.0) *
                                            static_cast<double>(PostHistogramBucketCount - 1);
                    if (static_cast<uint32>(position) == 0) {
                        sampleWeight *= parameters.blackBucketInfluence;
                    }

                    regionValue += sampleWeight * sample;
                    regionWeight += sampleWeight;
                }
            }

            value += regionValue;
            weight += math::Max(regionWeight, ExposureBasicEmptyWeight);
        }
    }

    const double logAverage =
        (value / weight - parameters.histogramBias) / parameters.histogramScale;
    return Exp2(logAverage);
}

EyeAdaptationResult EyeAdaptationStep(double averageLuminance, double previousExposureScale,
                                      double deltaTime, bool forceTarget,
                                      const EyeAdaptationParameters& parameters,
                                      double curveFactor) noexcept {
    // UE MiddleGreyExposureCompensation = 설정 보정 × 커브 LUT(51.4.2절 PP1b3).
    const double compensation =
        parameters.compensation * parameters.compensationCurve * curveFactor;
    const double target = math::Clamp(averageLuminance, parameters.minAverageLuminance,
                                      parameters.maxAverageLuminance) /
                          ExposureMiddleGrey;
    const double old = compensation / (previousExposureScale != 0.0 ? previousExposureScale : 1.0);
    const double logTarget = Log2(target);
    const double logOld = Log2(old);
    const double logDiff = logTarget - logOld;
    const double speed = logDiff > 0.0 ? parameters.speedUp : parameters.speedDown;
    const double m = logDiff > 0.0 ? parameters.exponentialUpM : parameters.exponentialDownM;
    const double adapted = math::Abs(logDiff) > parameters.startDistance
                               ? LinearAdaption(logOld, logTarget, deltaTime, speed)
                               : ExponentialAdaption(logOld, logTarget, deltaTime, speed, m);
    const bool force = forceTarget || parameters.alwaysForceTarget;
    const double estimated = force ? target : Exp2(adapted);
    const double smoothed =
        math::Clamp(estimated, parameters.minAverageLuminance / ExposureMiddleGrey,
                    parameters.maxAverageLuminance / ExposureMiddleGrey);
    EyeAdaptationResult out;
    out.exposureScale = compensation / math::Max(ExposureMinValue, smoothed);
    out.targetScale = compensation / math::Max(ExposureMinValue, target);
    out.averageLuminance = averageLuminance;
    out.compensation = compensation;
    return out;
}

double FixedExposureScale(const EyeAdaptationParameters& parameters) noexcept {
    const double average = (parameters.minAverageLuminance + parameters.maxAverageLuminance) * 0.5;
    return ExposureMiddleGrey / math::Max(ExposureMinValue, average) * parameters.compensation;
}

} // namespace rocks::render

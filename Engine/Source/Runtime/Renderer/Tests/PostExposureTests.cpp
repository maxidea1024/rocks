#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Renderer/PostExposure.h>
#include <TestSupport/Test.h>

// RS6a 노출 CPU 참조 시험이다(Docs/Design/Renderer 29.3절 — UE GetEyeAdaptationParameters·
// ComputeAverageLuminanceWithoutOutlier·ComputeEyeAdaptation·EyeAdaptationCommon). 기대값은 UE
// 기본값(확장 휘도 범위)에서 손으로 계산한다: histogram 범위 −10..20 EV → scale 1/30, bias 1/3,
// bucket 21이 휘도 1(log 0), bucket 42가 log 10이다.
using namespace rocks;

namespace post_exposure_tests_file {

namespace {

constexpr double Tolerance = 1.0e-9;
// 기본 보정 2^1이다(UE r.DefaultFeature.AutoExposure.Bias 1).
constexpr double DefaultCompensation = 2.0;
// 휘도 1(log 0)과 log 10의 bucket이다.
constexpr uint32 UnitBucket = 21;
constexpr uint32 TenStopBucket = 42;

double Exp2(double value) noexcept {
    return platform::PlatformMath::Pow(2.0, value);
}

double Log2(double value) noexcept {
    return platform::PlatformMath::Log2(value);
}

bool Near(double actual, double expected, double tolerance = Tolerance) noexcept {
    return math::Abs(actual - expected) <= tolerance * math::Max(1.0, math::Abs(expected));
}

render::EyeAdaptationParameters Defaults() noexcept {
    return render::ComputeEyeAdaptationParameters(render::PostSettings{});
}

} // namespace

// UE 기본값의 파라미터다.
TEST(Renderer_PostExposureDefaultParameters) {
    const render::EyeAdaptationParameters p = Defaults();
    CHECK(!p.manual && !p.alwaysForceTarget);
    CHECK(Near(p.luminanceMax, 1.0));
    CHECK(Near(p.histogramScale, 1.0 / 30.0));
    CHECK(Near(p.histogramBias, 1.0 / 3.0));
    CHECK(Near(p.luminanceMin, Exp2(-10.0)));
    CHECK(Near(p.lowPercent, 0.1) && Near(p.highPercent, 0.9));
    CHECK(Near(p.minAverageLuminance, 0.18 * Exp2(-10.0)));
    CHECK(Near(p.maxAverageLuminance, 0.18 * Exp2(20.0)));
    CHECK(Near(p.compensation, DefaultCompensation));
    const double frame = 1.0 / 60.0;
    CHECK(Near(p.exponentialUpM, frame / ((1.0 - Exp2(-frame * 3.0)) * (1.5 / 3.0))));
    CHECK(Near(p.exponentialDownM, frame / ((1.0 - Exp2(-frame * 1.0)) * 1.5)));
    CHECK(Near(p.blackBucketInfluence, 0.0));
}

// 백분율은 [1, 99]로 자르고 낮은 쪽은 높은 쪽을 넘지 않는다, histogram 최소는 최대 − 1 아래다.
TEST(Renderer_PostExposureParameterClamps) {
    render::PostSettings settings;
    settings.exposureLowPercent = 0.0f;
    settings.exposureHighPercent = 150.0f;
    settings.histogramLogMin = 30.0f;
    render::EyeAdaptationParameters p = render::ComputeEyeAdaptationParameters(settings);
    CHECK(Near(p.lowPercent, 0.01) && Near(p.highPercent, 0.99));
    // LogMax 20, LogMin min(30, 19) = 19.
    CHECK(Near(p.histogramScale, 1.0) && Near(p.histogramBias, -19.0));
    settings.exposureLowPercent = 80.0f;
    settings.exposureHighPercent = 60.0f;
    p = render::ComputeEyeAdaptationParameters(settings);
    CHECK(Near(p.lowPercent, 0.6) && Near(p.highPercent, 0.6));
    // 빈 노출 범위·음수 속도는 늘 바로 목표다(UE bValidRange·bValidSpeeds).
    settings = render::PostSettings{};
    settings.exposureMinEv100 = 5.0f;
    settings.exposureMaxEv100 = 5.0f;
    CHECK(render::ComputeEyeAdaptationParameters(settings).alwaysForceTarget);
    settings = render::PostSettings{};
    settings.exposureSpeedDown = -1.0f;
    CHECK(render::ComputeEyeAdaptationParameters(settings).alwaysForceTarget);
}

// 수동 노출: 물리 카메라 f/4·1/60초·ISO 100 → EV100 log2(960), 끄면 0.
TEST(Renderer_PostExposureManual) {
    render::PostSettings settings;
    settings.exposureMethod = render::AutoExposureMethod::Manual;
    CHECK(Near(render::ManualExposureEv100(settings), Log2(960.0)));
    const render::EyeAdaptationParameters p = render::ComputeEyeAdaptationParameters(settings);
    CHECK(p.manual && p.alwaysForceTarget);
    CHECK(Near(p.minAverageLuminance, 0.18 * 960.0) && Near(p.maxAverageLuminance, 0.18 * 960.0));
    CHECK(Near(render::FixedExposureScale(p), DefaultCompensation / 960.0));
    // 한 걸음도 평균과 무관하게 같은 배율이다(수동은 늘 목표).
    const render::EyeAdaptationResult step = render::EyeAdaptationStep(5.0, 0.0, 0.0, false, p);
    CHECK(Near(step.exposureScale, DefaultCompensation / 960.0));
    settings.applyPhysicalCameraExposure = false;
    CHECK(Near(render::ManualExposureEv100(settings), 0.0));
    settings.cameraIso = 0.0f;
    settings.applyPhysicalCameraExposure = true;
    // ISO는 1 아래로 내리지 않는다.
    CHECK(Near(render::ManualExposureEv100(settings), Log2(16.0 * 60.0 * 100.0)));
}

// 휘도 → bucket 둘 나누기(0번 bucket 몫은 흑 bucket 가중 0).
TEST(Renderer_PostExposureAccumulateHistogram) {
    const render::EyeAdaptationParameters p = Defaults();
    double histogram[render::PostHistogramBucketCount] = {};
    render::AccumulateHistogram(1.0, 1.0, p, Span<double>(histogram));
    CHECK(Near(histogram[UnitBucket], 1.0));
    // log 1.5 → 위치 (1.5/30 + 1/3) × 63 = 24.15.
    render::AccumulateHistogram(Exp2(1.5), 2.0, p, Span<double>(histogram));
    CHECK(Near(histogram[24], 0.85 * 2.0, 1.0e-9) && Near(histogram[25], 0.15 * 2.0, 1.0e-9));
    // 최소 휘도(0번 bucket)는 세지 않는다.
    render::AccumulateHistogram(p.luminanceMin, 1.0, p, Span<double>(histogram));
    CHECK(histogram[0] == 0.0 && histogram[1] == 0.0);
    // 범위 위는 마지막 bucket이다.
    render::AccumulateHistogram(Exp2(40.0), 1.0, p, Span<double>(histogram));
    CHECK(Near(histogram[render::PostHistogramBucketCount - 1], 1.0));
}

// 외곽값을 뺀 평균(UE ComputeAverageLuminanceWithoutOutlier).
TEST(Renderer_PostExposureAverageLuminance) {
    const render::EyeAdaptationParameters p = Defaults();
    double histogram[render::PostHistogramBucketCount] = {};
    // 빈 histogram은 최소 평균 ÷ 0.18이다.
    CHECK(Near(render::HistogramAverageLuminance(Span<const double>(histogram), p), Exp2(-10.0)));
    histogram[UnitBucket] = 1.0;
    CHECK(Near(render::HistogramAverageLuminance(Span<const double>(histogram), p), 1.0));
    // 두 bucket(합 2): 아래 0.2·위 0.2를 빼면 둘 다 0.8 — log 평균 5.
    histogram[TenStopBucket] = 1.0;
    CHECK(Near(render::HistogramAverageLuminance(Span<const double>(histogram), p), 32.0));
    // 한쪽이 몰려 있으면 외곽 쪽이 모두 빠진다(합 10: 아래 1, 위 1 — 낮은 bucket 0.05는 다 빠짐).
    double skewed[render::PostHistogramBucketCount] = {};
    skewed[0 + 3] = 0.05;
    skewed[UnitBucket] = 9.95;
    CHECK(Near(render::HistogramAverageLuminance(Span<const double>(skewed), p), 1.0));
    // 백분율이 같으면 1이다(UE 특례).
    render::PostSettings equal;
    equal.exposureLowPercent = 50.0f;
    equal.exposureHighPercent = 50.0f;
    CHECK(Near(render::HistogramAverageLuminance(Span<const double>(histogram),
                                                 render::ComputeEyeAdaptationParameters(equal)),
               1.0));
}

// 적응 한 걸음: 강제·지수(1.5 f-stop 안)·선형(밖)·clamp.
TEST(Renderer_PostExposureAdaptationStep) {
    const render::EyeAdaptationParameters p = Defaults();
    const double target = 1.0 / 0.18;
    render::EyeAdaptationResult forced = render::EyeAdaptationStep(1.0, 0.0, 0.0, true, p);
    CHECK(Near(forced.exposureScale, DefaultCompensation / target));
    CHECK(Near(forced.targetScale, DefaultCompensation / target));
    CHECK(Near(forced.averageLuminance, 1.0) && Near(forced.compensation, DefaultCompensation));
    // 이전 노출이 목표의 2배(1 f-stop 위) → 내림 지수 구간.
    const double frame = 1.0 / 60.0;
    double old = target * 2.0;
    render::EyeAdaptationResult step =
        render::EyeAdaptationStep(1.0, DefaultCompensation / old, frame, false, p);
    double adapted = Log2(old) - (1.0 - Exp2(-frame)) * p.exponentialDownM;
    CHECK(Near(step.exposureScale, DefaultCompensation / Exp2(adapted)));
    // 목표의 8배(3 f-stop) → 선형 0.5초 × 속도 1.
    old = target * 8.0;
    step = render::EyeAdaptationStep(1.0, DefaultCompensation / old, 0.5, false, p);
    CHECK(Near(step.exposureScale, DefaultCompensation / Exp2(Log2(old) - 0.5)));
    // 목표의 1/8 → 선형 올림 0.5초 × 속도 3.
    old = target / 8.0;
    step = render::EyeAdaptationStep(1.0, DefaultCompensation / old, 0.5, false, p);
    CHECK(Near(step.exposureScale, DefaultCompensation / Exp2(Log2(old) + 1.5)));
    // 목표를 넘지 않는다(1/8에서 3초 — 선형이 목표에서 멈춘다).
    step = render::EyeAdaptationStep(1.0, DefaultCompensation / old, 3.0, false, p);
    CHECK(Near(step.exposureScale, DefaultCompensation / target));
    // 평균이 최대 평균보다 밝으면 목표는 최대 ÷ 0.18이다.
    forced = render::EyeAdaptationStep(Exp2(30.0), 0.0, 0.0, true, p);
    CHECK(Near(forced.exposureScale, DefaultCompensation / Exp2(20.0)));
    CHECK(Near(forced.averageLuminance, Exp2(30.0)));
}

// Basic 노출 파라미터와 log 휘도 알파(UE BasicEyeAdaptationSetupPS — 51.4.2절 PP1b2).
TEST(Renderer_PostExposureBasicAlpha) {
    render::PostSettings settings;
    settings.exposureMethod = render::AutoExposureMethod::Basic;
    const render::EyeAdaptationParameters p = render::ComputeEyeAdaptationParameters(settings);
    CHECK(p.basic && !p.manual && !p.alwaysForceTarget);
    CHECK(Near(p.luminanceMin, render::ExposureBasicLuminanceMin));
    CHECK(!Defaults().basic);
    // 휘도 1은 log 0 → bias, 2^5는 5/30 + 1/3이다.
    CHECK(Near(render::BasicLogLuminanceAlpha(1.0, p), 1.0 / 3.0));
    CHECK(Near(render::BasicLogLuminanceAlpha(Exp2(5.0), p), 5.0 / 30.0 + 1.0 / 3.0));
    // log 범위 −10·20 밖은 자른다.
    CHECK(Near(render::BasicLogLuminanceAlpha(Exp2(-14.0), p), 0.0));
    CHECK(Near(render::BasicLogLuminanceAlpha(Exp2(25.0), p), 1.0));
}

// Basic 평균: subregion 가중 합의 비 → log 휘도 → exp2(UE BasicEyeAdaptationCS).
TEST(Renderer_PostExposureBasicAverage) {
    render::PostSettings settings;
    settings.exposureMethod = render::AutoExposureMethod::Basic;
    render::EyeAdaptationParameters p = render::ComputeEyeAdaptationParameters(settings);
    constexpr int32 Width = 20;
    constexpr int32 Height = 12;
    double alpha[Width * Height] = {};
    const double unit = render::BasicLogLuminanceAlpha(1.0, p);
    const double bright = render::BasicLogLuminanceAlpha(Exp2(4.0), p);
    for (double& value : alpha) {
        value = unit;
    }

    // 고른 값은 그 휘도다(빈 subregion 가중 10⁻¹⁰은 무시할 만하다).
    CHECK(Near(render::BasicAverageLuminance(Span<const double>(alpha), Width, Height, p), 1.0,
               1.0e-6));
    // 반은 log 0, 반은 log 4 → log 평균 2.
    for (int32 index = 0; index < Width * Height; index += 2) {
        alpha[index] = bright;
    }

    CHECK(Near(render::BasicAverageLuminance(Span<const double>(alpha), Width, Height, p), 4.0,
               1.0e-6));
    // histogram bucket 0(알파 < 1/63)은 흑 bucket 가중(기본 0)을 곱한다 — 평균에서 빠진다.
    for (int32 index = 1; index < Width * Height; index += 2) {
        alpha[index] = 0.0;
    }

    CHECK(Near(render::BasicAverageLuminance(Span<const double>(alpha), Width, Height, p), 16.0,
               1.0e-6));
    // 가중 1이면 둘이 같은 무게다: log 평균 (4 + (−10)) / 2 = −3.
    p.blackBucketInfluence = 1.0;
    CHECK(Near(render::BasicAverageLuminance(Span<const double>(alpha), Width, Height, p),
               Exp2(-3.0), 1.0e-6));
}

} // namespace post_exposure_tests_file

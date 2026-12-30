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

// 미터링 mask 가중(51.4.2절 PP1b3 — UE AdaptationWeightTexture bilinear·clamp, px = u × 폭 − 0.5).
TEST(Renderer_PostExposureMeterMaskWeight) {
    const double values[] = {0.0, 1.0, 0.5, 0.25};
    render::ExposureMeterMask mask;
    mask.values = Span<const double>(values);
    mask.width = 2;
    mask.height = 2;
    // texel 중심은 그 값, 사이는 선형, 바깥은 가장자리로 자른다.
    CHECK(Near(render::MeterMaskWeight(mask, 0.25, 0.25), 0.0));
    CHECK(Near(render::MeterMaskWeight(mask, 0.75, 0.25), 1.0));
    CHECK(Near(render::MeterMaskWeight(mask, 0.5, 0.25), 0.5));
    CHECK(Near(render::MeterMaskWeight(mask, 0.0, 0.25), 0.0));
    CHECK(Near(render::MeterMaskWeight(mask, 1.0, 0.25), 1.0));
    CHECK(Near(render::MeterMaskWeight(mask, 0.25, 0.75), 0.5));
    CHECK(Near(render::MeterMaskWeight(mask, 0.5, 0.5), (0.0 + 1.0 + 0.5 + 0.25) / 4.0));
    // mask가 없으면 1이다.
    CHECK(Near(render::MeterMaskWeight(render::ExposureMeterMask{}, 0.3, 0.7), 1.0));
}

// Basic 평균의 mask 가중: max(mask, 0.05)를 texel (i, j)의 UV (i ÷ 폭, j ÷ 높이)로 표본한다.
TEST(Renderer_PostExposureBasicAverageMasked) {
    render::PostSettings settings;
    settings.exposureMethod = render::AutoExposureMethod::Basic;
    const render::EyeAdaptationParameters p = render::ComputeEyeAdaptationParameters(settings);
    constexpr int32 Width = 20;
    constexpr int32 Height = 12;
    double alpha[Width * Height] = {};
    const double unit = render::BasicLogLuminanceAlpha(1.0, p);
    const double bright = render::BasicLogLuminanceAlpha(Exp2(4.0), p);
    for (int32 y = 0; y < Height; ++y) {
        for (int32 x = 0; x < Width; ++x) {
            alpha[y * Width + x] = x < Width / 2 ? unit : bright;
        }
    }

    // mask 폭 20(열마다 한 texel): 열 x의 가중은 0.5 × (m[x − 1] + m[x])다. 왼쪽 10열 0 → 0.05,
    // 열 10은 0.5, 열 11–19는 1 → log 평균 (0.5 × 4 + 9 × 4) ÷ (10 × 0.05 + 0.5 + 9) = 3.8.
    double values[Width] = {};
    for (int32 x = Width / 2; x < Width; ++x) {
        values[x] = 1.0;
    }

    render::ExposureMeterMask mask;
    mask.values = Span<const double>(values);
    mask.width = Width;
    mask.height = 1;
    CHECK(Near(render::BasicAverageLuminance(Span<const double>(alpha), Width, Height, p, mask),
               Exp2(3.8), 1.0e-6));
    // 고른 mask(0이어도 하한 0.05)는 mask 없음과 같다: log 평균 2.
    const double zero[1] = {0.0};
    mask.values = Span<const double>(zero);
    mask.width = 1;
    CHECK(Near(render::BasicAverageLuminance(Span<const double>(alpha), Width, Height, p, mask),
               4.0, 1.0e-6));
}

// 노출 보정 커브 LUT(51.4.2절 PP1b3 — UE CreateCurveLUT·EyeAdaptationCommon :175–177).
TEST(Renderer_PostExposureCurveLut) {
    render::PostCurve curve;
    curve.present = true;
    curve.keyCount = 2;
    curve.keys[0].time = -10.0f;
    curve.keys[0].value = 0.0f;
    curve.keys[1].time = 20.0f;
    curve.keys[1].value = 3.0f;
    uint16 lut[render::ExposureCurveLutSize] = {};
    REQUIRE(render::BakeExposureCurveLut(curve, Span<uint16>(lut)));
    // 표본 i는 EV −10 + 30i ÷ 63 → 보정 3i ÷ 63 stop이다.
    const auto at = [&lut](uint32 index) noexcept {
        return static_cast<double>(platform::PlatformMath::HalfToFloat(lut[index]));
    };
    CHECK(Near(at(0), 1.0));
    CHECK(Near(at(21), 2.0));
    CHECK(Near(at(63), 8.0));
    CHECK(Near(at(42), 4.0));
    // 크기가 다르면 쓰지 않는다.
    uint16 small[4] = {7, 7, 7, 7};
    CHECK(!render::BakeExposureCurveLut(curve, Span<uint16>(small)));
    CHECK(small[0] == 7);

    // 배율: EV = log2(평균 ÷ 0.18 ÷ LuminanceMax) → texel (EV + 10) × 63 ÷ 30 두 칸 선형.
    render::EyeAdaptationParameters p = Defaults();
    render::ExposureCurveLutScaleBias(render::ExposureCurveLutSize, render::ExposureCurveLutMinEv,
                                      render::ExposureCurveLutMaxEv, p.curveLutScale,
                                      p.curveLutBias);
    const Span<const uint16> table(lut);
    CHECK(Near(render::ExposureCurveFactor(table, 0.18, p), at(21)));
    CHECK(Near(render::ExposureCurveFactor(table, 0.18 * Exp2(5.0), p), (at(31) + at(32)) * 0.5));
    CHECK(Near(render::ExposureCurveFactor(table, 0.18 * Exp2(5.0), p), Exp2(1.5), 2.0e-3));
    // 범위 밖은 끝 칸이다.
    CHECK(Near(render::ExposureCurveFactor(table, 0.18 * Exp2(-20.0), p), 1.0));
    CHECK(Near(render::ExposureCurveFactor(table, 0.18 * Exp2(40.0), p), 8.0));
    // LUT이 없으면 1이다.
    CHECK(Near(render::ExposureCurveFactor(Span<const uint16>(), 0.18, p), 1.0));

    // 적응 한 걸음: 보정 = 설정 보정 × 커브 배율.
    const render::EyeAdaptationResult plain = render::EyeAdaptationStep(1.0, 0.0, 0.0, true, p);
    const render::EyeAdaptationResult curved =
        render::EyeAdaptationStep(1.0, 0.0, 0.0, true, p, 2.0);
    CHECK(Near(curved.compensation, plain.compensation * 2.0));
    CHECK(Near(curved.exposureScale, plain.exposureScale * 2.0));
    CHECK(Near(curved.targetScale, plain.targetScale * 2.0));
}

// 51.4.6절 PP1f1: 방식 결정(UE GetAutoExposureMethod 순서 — 품질 1 → Basic, override, show flag).
TEST(Renderer_PostExposureResolveMethod) {
    using Method = render::AutoExposureMethod;
    render::EyeAdaptationOptions options;
    CHECK(render::ResolveAutoExposureMethod(Method::Histogram, options) == Method::Histogram);
    CHECK(render::ResolveAutoExposureMethod(Method::Basic, options) == Method::Basic);
    CHECK(render::ResolveAutoExposureMethod(Method::Manual, options) == Method::Manual);
    options.quality = render::ExposureBasicQuality;
    CHECK(render::ResolveAutoExposureMethod(Method::Histogram, options) == Method::Basic);
    CHECK(render::ResolveAutoExposureMethod(Method::Manual, options) == Method::Manual);
    options.quality = render::ExposureMaxQuality;
    CHECK(render::ResolveAutoExposureMethod(Method::Histogram, options) == Method::Histogram);
    options.quality = render::ExposureDefaultQuality;
    const Method overrides[] = {Method::Histogram, Method::Basic, Method::Manual};
    for (int32 value = render::ExposureOverrideHistogram; value <= render::ExposureOverrideManual;
         ++value) {
        options.methodOverride = value;
        for (const Method method : overrides) {
            CHECK(render::ResolveAutoExposureMethod(method, options) == overrides[value - 1]);
        }
    }

    // −2·−1·0은 바꾸지 않는다(UE 도움말의 −2는 코드 갈래가 없다).
    for (int32 value = render::ExposureMinMethodOverride; value <= 0; ++value) {
        options.methodOverride = value;
        CHECK(render::ResolveAutoExposureMethod(Method::Basic, options) == Method::Basic);
    }

    // 품질 1과 override가 같이 있으면 override가 이긴다.
    options.quality = render::ExposureBasicQuality;
    options.methodOverride = render::ExposureOverrideHistogram;
    CHECK(render::ResolveAutoExposureMethod(Method::Histogram, options) == Method::Histogram);
    options.showFlag = false;
    CHECK(render::ResolveAutoExposureMethod(Method::Histogram, options) == Method::Manual);
}

// PP1f1 파라미터 갈래 넷(UE :638–689)과 선택 값 전달이다.
TEST(Renderer_PostExposureOptionBranches) {
    render::PostSettings settings;
    settings.exposureBias = 1.0f;
    const render::EyeAdaptationParameters base = Defaults();

    render::EyeAdaptationOptions debug;
    debug.debugView = true;
    const render::EyeAdaptationParameters debugged =
        render::ComputeEyeAdaptationParameters(settings, debug);
    CHECK(Near(debugged.compensation, 1.0));
    CHECK(Near(debugged.minAverageLuminance, 0.18) && Near(debugged.maxAverageLuminance, 0.18));
    CHECK(!debugged.curveAllowed && !debugged.manual);

    render::EyeAdaptationOptions fixed;
    fixed.fixedExposure = true;
    fixed.fixedEv100 = 3.0f;
    const render::EyeAdaptationParameters fixedParameters =
        render::ComputeEyeAdaptationParameters(settings, fixed);
    CHECK(Near(fixedParameters.compensation, 1.0));
    CHECK(Near(fixedParameters.minAverageLuminance, 0.18 * 8.0));
    CHECK(Near(fixedParameters.maxAverageLuminance, 0.18 * 8.0));
    CHECK(!fixedParameters.curveAllowed);
    // UE GetEyeAdaptationFixedExposure: 0.18 ÷ 평균 × 보정.
    CHECK(Near(render::FixedExposureScale(fixedParameters), 1.0 / 8.0));
    // 고정 노출은 수동이 아니라 설정 범위가 유효하면 적응한다(UE ForceTarget).
    CHECK(!fixedParameters.alwaysForceTarget);

    render::EyeAdaptationOptions off;
    off.showFlag = false;
    const render::EyeAdaptationParameters offParameters =
        render::ComputeEyeAdaptationParameters(settings, off);
    CHECK(offParameters.manual && offParameters.alwaysForceTarget);
    CHECK(Near(offParameters.compensation, 1.0));
    CHECK(Near(offParameters.minAverageLuminance, 0.18));
    CHECK(offParameters.curveAllowed);

    // 확장 끔: luminanceMax 1, 밝기 = 휘도 그대로, histogram 범위 = log2 휘도 그대로.
    render::PostSettings luminance;
    luminance.exposureMinEv100 = 0.03f;
    luminance.exposureMaxEv100 = 2.0f;
    luminance.histogramLogMin = -8.0f;
    luminance.histogramLogMax = 4.0f;
    render::EyeAdaptationOptions narrow;
    narrow.extendLuminanceRange = false;
    narrow.lensAttenuation = 0.65;
    const render::EyeAdaptationParameters narrowParameters =
        render::ComputeEyeAdaptationParameters(luminance, narrow);
    CHECK(Near(narrowParameters.luminanceMax, 1.0));
    CHECK(Near(narrowParameters.minAverageLuminance, 0.18 * 0.03, 1.0e-6));
    CHECK(Near(narrowParameters.maxAverageLuminance, 0.18 * 2.0));
    CHECK(Near(narrowParameters.histogramScale, 1.0 / 12.0));
    CHECK(Near(narrowParameters.histogramBias, 8.0 / 12.0));
    CHECK(Near(narrowParameters.luminanceMin, Exp2(-8.0)));

    // 렌즈 감쇠 0.65 → luminanceMax 0.78 ÷ 0.65 = 1.2, histogram 범위가 log2 1.2만큼 옮긴다.
    render::EyeAdaptationOptions lens;
    lens.lensAttenuation = 0.65;
    const render::EyeAdaptationParameters lensParameters =
        render::ComputeEyeAdaptationParameters(render::PostSettings{}, lens);
    CHECK(Near(lensParameters.luminanceMax, 1.2));
    CHECK(Near(lensParameters.histogramBias, (10.0 - Log2(1.2)) / 30.0));
    CHECK(Near(lensParameters.maxAverageLuminance,
               0.18 * 1.2 * Exp2(render::PostSettings{}.exposureMaxEv100)));

    render::EyeAdaptationOptions tuned;
    tuned.blackBucketInfluence = 0.25;
    tuned.transitionDistance = 3.0;
    const render::EyeAdaptationParameters tunedParameters =
        render::ComputeEyeAdaptationParameters(render::PostSettings{}, tuned);
    CHECK(Near(tunedParameters.blackBucketInfluence, 0.25));
    CHECK(Near(tunedParameters.startDistance, 3.0));
    CHECK(Near(tunedParameters.exponentialUpM, base.exponentialUpM * 0.5));

    // 고정 흰 점은 luminanceMax를 곱한다(렌즈 0.65 → 1.2 × 2^3 — PP1f1 리뷰 S2-4).
    render::EyeAdaptationOptions fixedLens = fixed;
    fixedLens.lensAttenuation = 0.65;
    const render::EyeAdaptationParameters fixedLensParameters =
        render::ComputeEyeAdaptationParameters(settings, fixedLens);
    CHECK(Near(fixedLensParameters.minAverageLuminance, 0.18 * 1.2 * 8.0));
    CHECK(Near(fixedLensParameters.maxAverageLuminance, 0.18 * 1.2 * 8.0));

    // debug와 고정이 함께면 debug가 이긴다(UE :635 갈래 순서).
    render::EyeAdaptationOptions both = fixed;
    both.debugView = true;
    const render::EyeAdaptationParameters bothParameters =
        render::ComputeEyeAdaptationParameters(settings, both);
    CHECK(Near(bothParameters.minAverageLuminance, 0.18));
    CHECK(Near(bothParameters.maxAverageLuminance, 0.18));
}

// 51.4.6절 PP1f2: 휘도 가중 방식(UE r.AutoExposure.LuminanceMethod — 0 균등, 1 NTSC, 2 Rec.709).
TEST(Renderer_PostExposureLuminanceMethod) {
    const double expected[3][3] = {{1.0 / 3.0, 1.0 / 3.0, 1.0 / 3.0},
                                   {0.3, 0.59, 0.11},
                                   {0.2126390059, 0.7151686788, 0.0721923154}};
    for (int32 method = render::ExposureLuminanceMethodUniform;
         method <= render::ExposureLuminanceMethodWorkingColorSpace; ++method) {
        double weights[3] = {};
        render::ExposureLuminanceWeights(method, weights);
        render::EyeAdaptationOptions options;
        options.luminanceMethod = method;
        const render::EyeAdaptationParameters p =
            render::ComputeEyeAdaptationParameters(render::PostSettings{}, options);
        for (uint32 channel = 0; channel < 3; ++channel) {
            CHECK(Near(weights[channel], expected[method][channel]));
            CHECK(Near(p.luminanceWeights[channel], expected[method][channel]));
        }
    }

    // 기본은 균등이다.
    const render::EyeAdaptationParameters p = Defaults();
    CHECK(Near(p.luminanceWeights[0], 1.0 / 3.0) && Near(p.luminanceWeights[2], 1.0 / 3.0));
}

// 51.4.6절 PP1f2: 커브 LUT 배치(UE
// r.EyeAdaptation.ExposureCompensationCurveLUT·NumSamples·MinX·MaxX) 와 LUT를 쓰지 않을 때의 CPU
// 커브(UE GetAutoExposureCompensationFromCurve).
TEST(Renderer_PostExposureCurveLutOptions) {
    render::PostSettings settings;
    settings.autoExposureBiasCurve.present = true;
    settings.autoExposureBiasCurve.keyCount = 2;
    settings.autoExposureBiasCurve.keys[0].time = -10.0f;
    settings.autoExposureBiasCurve.keys[0].value = 0.0f;
    settings.autoExposureBiasCurve.keys[1].time = 20.0f;
    settings.autoExposureBiasCurve.keys[1].value = 3.0f;

    // 기본: LUT 64 표본, 배율 63 ÷ 30, 치우침 10 × 63 ÷ 30, CPU 커브 1.
    render::EyeAdaptationOptions options;
    render::EyeAdaptationParameters p = render::ComputeEyeAdaptationParameters(settings, options);
    CHECK(p.curveLut && p.curveLutSamples == render::ExposureCurveLutSize);
    CHECK(Near(p.curveLutScale, 63.0 / 30.0) && Near(p.curveLutBias, 10.0 * 63.0 / 30.0));
    CHECK(Near(p.compensationCurve, 1.0));

    // 표본 수·범위를 바꾸면 배율·치우침이 따른다.
    options.curveLutSamples = 16;
    options.curveLutMinX = -5.0;
    options.curveLutMaxX = 15.0;
    p = render::ComputeEyeAdaptationParameters(settings, options);
    CHECK(p.curveLutSamples == 16);
    CHECK(Near(p.curveLutScale, 15.0 / 20.0) && Near(p.curveLutBias, 5.0 * 15.0 / 20.0));
    uint16 lut[16] = {};
    REQUIRE(render::BakeExposureCurveLut(settings.autoExposureBiasCurve, p.curveLutMinX,
                                         p.curveLutMaxX, Span<uint16>(lut)));
    // 표본 i는 EV −5 + 20i ÷ 15 → 보정 (EV + 10) ÷ 10 stop이다. EV 0(평균 0.18)은 표본 3과 4
    // 사이 0.75다(배율 lerp라 2^1보다 조금 작다).
    const auto sample = [&lut](uint32 index) noexcept {
        return static_cast<double>(platform::PlatformMath::HalfToFloat(lut[index]));
    };
    const double factor = render::ExposureCurveFactor(Span<const uint16>(lut), 0.18, p);
    CHECK(Near(factor, sample(3) + (sample(4) - sample(3)) * 0.75));
    CHECK(Near(factor, Exp2(1.0), 1.0e-2));
    // 표본 하나는 minX 값(UE는 NaN — 이름 있는 차이), 둘은 minX·maxX 값이다.
    uint16 one[1] = {};
    REQUIRE(render::BakeExposureCurveLut(settings.autoExposureBiasCurve, -5.0, 15.0,
                                         Span<uint16>(one)));
    CHECK(Near(platform::PlatformMath::HalfToFloat(one[0]), Exp2(0.5), 1.0e-3));
    uint16 two[2] = {};
    REQUIRE(render::BakeExposureCurveLut(settings.autoExposureBiasCurve, -5.0, 15.0,
                                         Span<uint16>(two)));
    CHECK(Near(platform::PlatformMath::HalfToFloat(two[0]), Exp2(0.5), 1.0e-3));
    CHECK(Near(platform::PlatformMath::HalfToFloat(two[1]), Exp2(2.5), 1.0e-3));

    // 뒤집힌 범위(min 15, max −5 — 개정 552)는 음의 배율로 내림차순 축을 굽고 읽는다(UE
    // GetExposureCompensationCurveLUTScaleBias·CreateCurveLUT): 표본 i는 EV 15 − 20i ÷ 15라 EV 0은
    // 표본 11과 12 사이 0.25이고, 값은 정방향 범위와 같다.
    options.curveLutMinX = 15.0;
    options.curveLutMaxX = -5.0;
    p = render::ComputeEyeAdaptationParameters(settings, options);
    CHECK(Near(p.curveLutScale, -15.0 / 20.0) && Near(p.curveLutBias, 15.0 * 15.0 / 20.0));
    uint16 reversed[16] = {};
    REQUIRE(render::BakeExposureCurveLut(settings.autoExposureBiasCurve, p.curveLutMinX,
                                         p.curveLutMaxX, Span<uint16>(reversed)));
    CHECK(Near(platform::PlatformMath::HalfToFloat(reversed[0]), Exp2(2.5), 1.0e-3));
    CHECK(Near(platform::PlatformMath::HalfToFloat(reversed[15]), Exp2(0.5), 1.0e-3));
    const double reversedFactor =
        render::ExposureCurveFactor(Span<const uint16>(reversed), 0.18, p);
    const double r11 = platform::PlatformMath::HalfToFloat(reversed[11]);
    const double r12 = platform::PlatformMath::HalfToFloat(reversed[12]);
    CHECK(Near(reversedFactor, r11 + (r12 - r11) * 0.25));
    CHECK(Near(reversedFactor, factor, 1.0e-2));

    // 같은 범위는 배율·치우침 0이다(셰이더가 첫 표본을 읽는다 — UE는 0으로 나눔, Warning은
    // Renderer).
    options.curveLutMaxX = options.curveLutMinX;
    p = render::ComputeEyeAdaptationParameters(settings, options);
    CHECK(Near(p.curveLutScale, 0.0) && Near(p.curveLutBias, 0.0));

    // LUT 끔: 흰 LUT(한 칸)과 직전 평균의 CPU 커브(EV 0 → 1 stop → 2).
    options = render::EyeAdaptationOptions{};
    options.curveLut = false;
    options.lastAverageSceneLuminance = 0.18;
    p = render::ComputeEyeAdaptationParameters(settings, options);
    CHECK(!p.curveLut && p.curveLutSamples == 1);
    CHECK(Near(p.curveLutScale, 0.0) && Near(p.curveLutBias, 0.0));
    CHECK(Near(p.compensationCurve, 2.0, 1.0e-6));
    const render::EyeAdaptationResult step = render::EyeAdaptationStep(1.0, 0.0, 0.0, true, p);
    CHECK(Near(step.compensation, p.compensation * 2.0, 1.0e-6));
    // 직전 평균이 없으면 1이다.
    options.lastAverageSceneLuminance = 0.0;
    p = render::ComputeEyeAdaptationParameters(settings, options);
    CHECK(Near(p.compensationCurve, 1.0));

    // 커브가 없으면 LUT도 CPU 커브도 없다.
    options.lastAverageSceneLuminance = 0.18;
    p = render::ComputeEyeAdaptationParameters(render::PostSettings{}, options);
    CHECK(!p.curveLut && Near(p.compensationCurve, 1.0));

    // debug·고정·show flag 끔에서 CPU 커브는 1이고 LUT은 debug·고정에서만 꺼진다.
    options.debugView = true;
    p = render::ComputeEyeAdaptationParameters(settings, options);
    CHECK(Near(p.compensationCurve, 1.0));
    options.debugView = false;
    options.fixedExposure = true;
    p = render::ComputeEyeAdaptationParameters(settings, options);
    CHECK(Near(p.compensationCurve, 1.0));
    options.fixedExposure = false;
    options.showFlag = false;
    p = render::ComputeEyeAdaptationParameters(settings, options);
    CHECK(Near(p.compensationCurve, 1.0));
    options = render::EyeAdaptationOptions{};
    options.fixedExposure = true;
    p = render::ComputeEyeAdaptationParameters(settings, options);
    CHECK(!p.curveLut);
    options.fixedExposure = false;
    options.showFlag = false;
    p = render::ComputeEyeAdaptationParameters(settings, options);
    CHECK(p.curveLut);
}

} // namespace post_exposure_tests_file

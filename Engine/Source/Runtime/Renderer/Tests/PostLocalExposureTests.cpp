#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Renderer/PostLocalExposure.h>
#include <TestSupport/Test.h>

// PP1c bilateral 지역 노출 CPU 참조 시험이다(Docs/Design/Renderer 51.4.3절 — UE
// GetLocalExposureParameters·CalculateLogLocalExposure·ComputeAverageLocalExposure·BasicEyeAdaptationCS·
// PostProcessHistogram.usf BILATERAL_GRID). 노출 파라미터는 UE 기본값(histogram −10..20 EV → scale
// 1/30, bias 1/3, bucket 21이 log 0)이다.
using namespace rocks;

namespace post_local_exposure_tests_file {

namespace {

constexpr double Tolerance = 1.0e-9;

double Exp2(double value) noexcept {
    return platform::PlatformMath::Pow(2.0, value);
}

double Log2(double value) noexcept {
    return platform::PlatformMath::Log2(value);
}

bool Near(double actual, double expected, double tolerance = Tolerance) noexcept {
    return math::Abs(actual - expected) <= tolerance * math::Max(1.0, math::Abs(expected));
}

// threshold·대비 시험 파라미터다: highlight threshold 1·세기 0.5(역 범위 0.5), shadow threshold 0·
// 세기 1(역 범위 0).
render::LocalExposureParameters ThresholdParameters() noexcept {
    render::LocalExposureParameters local;
    local.enabled = true;
    local.highlightThreshold = 1.0;
    local.highlightThresholdRangeInverse = 0.5;
    local.shadowThreshold = 0.0;
    local.shadowThresholdRangeInverse = 0.0;
    return local;
}

render::PostCurve LinearCurve(float time0, float value0, float time1, float value1) noexcept {
    render::PostCurve curve;
    curve.present = true;
    curve.keyCount = 2;
    curve.keys[0].time = time0;
    curve.keys[0].value = value0;
    curve.keys[1].time = time1;
    curve.keys[1].value = value1;
    return curve;
}

// 고른 grid(모든 칸 (log 휘도 × 가중, 가중))와 1 × 1 blurred의 텍스처다(타일 2 × 1).
constexpr int32 UniformTilesX = 2;
constexpr int32 UniformTilesY = 1;
constexpr usize UniformGridFloats =
    static_cast<usize>(UniformTilesX * UniformTilesY) * render::LocalExposureGridDepth * 4;

void FillGrid(float (&grid)[UniformGridFloats], float logLuminance, float weight) noexcept {
    for (usize cell = 0; cell < UniformGridFloats / 4; ++cell) {
        grid[cell * 4] = logLuminance * weight;
        grid[cell * 4 + 1] = weight;
        grid[cell * 4 + 2] = 0.0f;
        grid[cell * 4 + 3] = 0.0f;
    }
}

} // namespace

// 밑 log 휘도 표본(51.4.3절 PP1c2 — UE CalculateBaseLogLuminance UV판): 고른 grid는 그 log 휘도,
// blend로 blurred와 섞고, 가중 < 0.001이면 blurred, blurred 크기 0이면 blurred 0, 크기가 모자라면
// 0.
TEST(Renderer_PostLocalExposureSampleBase) {
    const render::EyeAdaptationParameters eye =
        render::ComputeEyeAdaptationParameters(render::PostSettings{});
    render::LocalExposureParameters local;
    local.enabled = true;
    local.gridUvScale[0] = 0.75;
    local.gridUvScale[1] = 0.5;
    float grid[UniformGridFloats];
    FillGrid(grid, -2.0f, 4.0f);
    const double blurredValue[1] = {3.0};
    render::LocalExposureTextures textures;
    textures.grid = Span<const float>(grid, UniformGridFloats);
    textures.gridTiles = IntVec2(UniformTilesX, UniformTilesY);
    textures.blurred = Span<const double>(blurredValue, 1);
    textures.blurredSize = IntVec2(1, 1);
    CHECK(Near(render::SampleBaseLogLuminance(0.0, 2.0, 0.3, 0.7, textures, eye, local), -1.0));
    local.blurredLuminanceBlend = 0.25;
    CHECK(Near(render::SampleBaseLogLuminance(0.0, 1.0, 0.3, 0.7, textures, eye, local),
               -2.0 * 0.75 + 3.0 * 0.25));
    FillGrid(grid, -2.0f, 0.0005f);
    CHECK(Near(render::SampleBaseLogLuminance(0.0, 1.0, 0.3, 0.7, textures, eye, local), 3.0));
    textures.blurredSize = IntVec2(0, 0);
    textures.blurred = Span<const double>();
    CHECK(Near(render::SampleBaseLogLuminance(0.0, 1.0, 0.3, 0.7, textures, eye, local), 0.0));
    textures.gridTiles = IntVec2(UniformTilesX + 1, UniformTilesY);
    CHECK(render::SampleBaseLogLuminance(0.0, 1.0, 0.3, 0.7, textures, eye, local) == 0.0);
}

// grid가 그 픽셀 휘도와 같고 대비·detail 1이면 지역 노출은 1이고, 대비 0.5면 middle grey 쪽으로
// 절반 당긴다(UE CalculateLocalExposure). 꺼져 있으면 1이다.
TEST(Renderer_PostLocalExposureAt) {
    const render::EyeAdaptationParameters eye =
        render::ComputeEyeAdaptationParameters(render::PostSettings{});
    render::LocalExposureParameters local;
    local.enabled = true;
    const double color[3] = {4.0, 4.0, 4.0};
    float grid[UniformGridFloats];
    FillGrid(grid, 2.0f, 1.0f);
    render::LocalExposureTextures textures;
    textures.grid = Span<const float>(grid, UniformGridFloats);
    textures.gridTiles = IntVec2(UniformTilesX, UniformTilesY);
    CHECK(Near(render::LocalExposureAt(color, 0.5, 1.0, 0.4, 0.6, textures, eye, local), 1.0));
    local.highlightContrast = 0.5;
    // 밑 = 2 + log2 0.5 = 1, middle = log2 0.18 → 지역 log = (1 − middle) × (0.5 − 1).
    const double middle = Log2(0.18);
    CHECK(Near(render::LocalExposureAt(color, 0.5, 1.0, 0.4, 0.6, textures, eye, local),
               Exp2((1.0 - middle) * -0.5)));
    local.enabled = false;
    CHECK(render::LocalExposureAt(color, 0.5, 1.0, 0.4, 0.6, textures, eye, local) == 1.0);
}

// 켜짐 판정(UE PostProcessing.cpp:799–805 — 10⁻⁸ 경계·커브).
TEST(Renderer_PostLocalExposureEnabled) {
    render::PostSettings settings;
    CHECK(!render::LocalExposureEnabled(settings));
    settings.localExposureHighlightContrastScale = 1.0f + 5.0e-9f;
    CHECK(!render::LocalExposureEnabled(settings));
    settings.localExposureHighlightContrastScale = 0.5f;
    CHECK(render::LocalExposureEnabled(settings));
    settings = render::PostSettings{};
    settings.localExposureShadowContrastScale = 0.8f;
    CHECK(render::LocalExposureEnabled(settings));
    settings = render::PostSettings{};
    settings.localExposureDetailStrength = 1.5f;
    CHECK(render::LocalExposureEnabled(settings));
    settings = render::PostSettings{};
    settings.localExposureShadowContrastCurve = LinearCurve(0.0f, 1.0f, 1.0f, 1.0f);
    CHECK(render::LocalExposureEnabled(settings));
    // 다른 칸(blend·threshold·middle grey)은 켜지 않는다.
    settings = render::PostSettings{};
    settings.localExposureBlurredLuminanceBlend = 0.0f;
    settings.localExposureHighlightThreshold = 2.0f;
    settings.localExposureMiddleGreyBias = 1.0f;
    CHECK(!render::LocalExposureEnabled(settings));
}

// 파라미터(UE GetLocalExposureParameters): 타일 수·UV scale, middle grey(수동 노출 보정 나눔), 대비
// 커브(평균 휘도 0이면 쓰지 않는다), 역 범위, Fusion은 대비를 노출 배율로 바꾼다.
TEST(Renderer_PostLocalExposureParameters) {
    CHECK(render::LocalExposureGridTiles(IntVec2(150, 90)) == IntVec2(3, 2));
    CHECK(render::LocalExposureGridTiles(IntVec2(64, 64)) == IntVec2(1, 1));
    CHECK(render::LocalExposureGridTiles(IntVec2(65, 1)) == IntVec2(2, 1));
    CHECK(render::LocalExposureGridTiles(IntVec2(0, 5)) == IntVec2(0, 0));

    render::PostSettings settings;
    settings.localExposureHighlightContrastScale = 0.5f;
    settings.localExposureShadowContrastScale = 0.8f;
    settings.localExposureMiddleGreyBias = 1.0f;
    settings.localExposureHighlightThresholdStrength = 0.5f;
    settings.localExposureShadowThresholdStrength = 1.5f;
    settings.localExposureHighlightContrastCurve = LinearCurve(-10.0f, 1.0f, 10.0f, 3.0f);
    const render::EyeAdaptationParameters eye = render::ComputeEyeAdaptationParameters(settings);
    render::LocalExposureParameters local =
        render::ComputeLocalExposureParameters(settings, eye, IntVec2(150, 90), 0.0);
    CHECK(local.enabled);
    CHECK(local.gridTiles == IntVec2(3, 2));
    CHECK(Near(local.gridUvScale[0], 150.0 / 64.0 / 3.0));
    CHECK(Near(local.gridUvScale[1], 90.0 / 64.0 / 2.0));
    CHECK(Near(local.middleGreyCompensation, 2.0));
    CHECK(Near(local.highlightContrast, 0.5));
    CHECK(Near(local.shadowContrast, 0.8, 1.0e-6));
    CHECK(Near(local.highlightThresholdRangeInverse, 0.5));
    CHECK(Near(local.shadowThresholdRangeInverse, 0.0));
    CHECK(Near(local.blurredLuminanceBlend, 0.6, 1.0e-6));

    // 평균 0.18 × 4(LuminanceMax 1) → EV = log2(0.72) + log2(1 ÷ 0.18) = 2 → 커브 2.2.
    local = render::ComputeLocalExposureParameters(settings, eye, IntVec2(150, 90), 0.18 * 4.0);
    CHECK(Near(local.highlightContrast, 0.5 * 2.2, 1.0e-6));
    CHECK(Near(local.shadowContrast, 0.8, 1.0e-6));

    // 수동 노출은 middle grey를 노출 보정(2^bias)으로 나눈다.
    render::PostSettings manual = settings;
    manual.exposureMethod = render::AutoExposureMethod::Manual;
    manual.exposureBias = 2.0f;
    const render::EyeAdaptationParameters manualEye =
        render::ComputeEyeAdaptationParameters(manual);
    local = render::ComputeLocalExposureParameters(manual, manualEye, IntVec2(150, 90), 0.0);
    CHECK(Near(local.middleGreyCompensation, 2.0 / 4.0));
    // 스칼라 커브(LUT 끔 — 51.4.6절 PP1f2)도 나눈다(UE PostProcessLocalExposure.cpp:203 — 개정
    // 552): 보정 2 × 커브 4 → 2 ÷ 8.
    render::EyeAdaptationParameters curvedEye = manualEye;
    curvedEye.compensation = 2.0;
    curvedEye.compensationCurve = 4.0;
    local = render::ComputeLocalExposureParameters(manual, curvedEye, IntVec2(150, 90), 0.0);
    CHECK(Near(local.middleGreyCompensation, 2.0 / 8.0));

    // Fusion(51.4.4절 PP1d): enabled 거짓·fusion 참, highlight 0.5 → 2^−(6 − 3), shadow 0.8 →
    // 2^(6 − 4.8). 커브는 변환 전에 곱한다(0.5 × 2.2 → 2^−(6 − 6.6)).
    render::PostSettings fusion = settings;
    fusion.localExposureMethod = render::LocalExposureMethod::Fusion;
    local = render::ComputeLocalExposureParameters(fusion, eye, IntVec2(150, 90), 0.0);
    CHECK(!local.enabled);
    CHECK(local.fusion);
    CHECK(Near(local.highlightContrast, Exp2(-3.0)));
    CHECK(Near(local.shadowContrast, Exp2(1.2), 1.0e-6));
    local = render::ComputeLocalExposureParameters(fusion, eye, IntVec2(150, 90), 0.18 * 4.0);
    CHECK(Near(local.highlightContrast, Exp2(0.6), 1.0e-6));
    CHECK(!render::ComputeLocalExposureParameters(settings, eye, IntVec2(150, 90), 0.0).fusion);
}

// exposure fusion 단 수·단 크기·가중(51.4.4절 PP1d — UE AddLocalExposureFusionPass·
// GetDownscaledViewport·ExposureWeight).
TEST(Renderer_PostLocalExposureFusionChain) {
    CHECK(render::ExposureFusionMipCount(IntVec2(320, 200), 16) == 8);
    CHECK(render::ExposureFusionMipCount(IntVec2(320, 256), 16) == 9);
    CHECK(render::ExposureFusionMipCount(IntVec2(320, 200), 3) == 3);
    CHECK(render::ExposureFusionMipCount(IntVec2(320, 200), 0) == 1);
    CHECK(render::ExposureFusionMipCount(IntVec2(320, 200), -4) == 8);
    CHECK(render::ExposureFusionMipCount(IntVec2(1, 1), 16) == 1);
    CHECK(render::ExposureFusionMipCount(IntVec2(0, 5), 16) == 0);

    // view (3, 2)–300 × 180: 단 1 = (1, 1)–(152, 91), 단 2 = (0, 0)–(76, 46), …, 단 7 = (0, 0)–(3,
    // 2).
    IntVec2 sizes[8];
    REQUIRE(render::ExposureFusionChainSizes(IntVec2(3, 2), IntVec2(300, 180), 8,
                                             Span<IntVec2>(sizes, 8)));
    const IntVec2 expected[8] = {IntVec2(300, 180), IntVec2(151, 90), IntVec2(76, 46),
                                 IntVec2(38, 23),   IntVec2(19, 12),  IntVec2(10, 6),
                                 IntVec2(5, 3),     IntVec2(3, 2)};
    for (uint32 stage = 0; stage < 8; ++stage) {
        CHECK(sizes[stage] == expected[stage]);
    }

    CHECK(!render::ExposureFusionChainSizes(IntVec2(0, 0), IntVec2(300, 180), 9,
                                            Span<IntVec2>(sizes, 8)));
    CHECK(!render::ExposureFusionChainSizes(IntVec2(0, 0), IntVec2(0, 180), 1,
                                            Span<IntVec2>(sizes, 8)));

    CHECK(Near(render::ExposureFusionWeight(0.5, 0.5), 1.0));
    // (0.7 − 0.5)² ÷ (2 × 0.04) = 0.5 → 2^−0.5.
    CHECK(Near(render::ExposureFusionWeight(0.7, 0.5), Exp2(-0.5)));
}

// threshold 규칙(51.4.3절 — 역 범위 0이면 T 0)·대비·detail 손 계산.
TEST(Renderer_PostLocalExposureLogLocalExposure) {
    const render::LocalExposureParameters local = ThresholdParameters();
    // highlight: 밑 3(middle 0) → M 2, t = (3 − 1) × 0.5 = 1 → T 1 → offset 0, log 지역 = 3 × 0.5
    // + detail 0.5 × 1.5 = 2.25.
    CHECK(Near(render::CalculateLogLocalExposure(3.5, 3.0, 0.0, 0.5, 0.8, 1.5, local), 2.25 - 3.5));
    // highlight: 밑 1.5 → M 0.5, t 0.25 → T 0.15625 → offset 0.84375, 가운데 0.65625 → log 지역
    // 0.84375 + 0.328125.
    CHECK(Near(render::CalculateLogLocalExposure(1.5, 1.5, 0.0, 0.5, 0.8, 0.0, local),
               1.171875 - 1.5));
    // shadow(threshold 0, 역 범위 0): 밑 −2 → −2 × 0.8 = −1.6.
    CHECK(Near(render::CalculateLogLocalExposure(-2.0, -2.0, 0.0, 0.5, 0.8, 1.5, local), 0.4));
    // shadow threshold 1·세기 1(역 범위 0): 밑 −0.5는 threshold 안이라 그대로다.
    render::LocalExposureParameters inside = local;
    inside.shadowThreshold = 1.0;
    CHECK(Near(render::CalculateLogLocalExposure(-0.5, -0.5, 0.0, 0.5, 0.8, 0.0, inside), 0.0));
    // middle grey 이동: middle 1이면 밑 1은 shadow 쪽(가운데 0)이다.
    CHECK(Near(render::CalculateLogLocalExposure(1.0, 1.0, 1.0, 0.5, 0.8, 0.0, local), 0.0));
    // 밑 휘도(UE CalculateBaseLogLuminance).
    CHECK(Near(render::CalculateBaseLogLuminance(2.0, 4.0, 0.25, 4.0), 2.5 + 2.0));
}

// 평균 지역 노출(UE ComputeAverageLocalExposure·BasicEyeAdaptationCS): 고른 휘도 1(log 0)이면
// 0.18^(1 − 대비) 하나다.
TEST(Renderer_PostLocalExposureAverage) {
    render::PostSettings settings;
    const render::EyeAdaptationParameters eye = render::ComputeEyeAdaptationParameters(settings);
    render::LocalExposureParameters local;
    local.enabled = true;
    local.highlightContrast = 0.5;
    local.shadowContrast = 0.8;
    const double expected = Exp2(Log2(0.18) * 0.5);
    double histogram[render::PostHistogramBucketCount] = {};
    histogram[21] = 0.7;
    CHECK(Near(render::AverageLocalExposureFromHistogram(Span<const double>(histogram), 1.0, 1.0,
                                                         eye, local),
               expected, 1.0e-9));
    // 노출 배율·보정이 같이 움직이면(밑과 middle grey가 같이 이동) 값이 같다.
    CHECK(Near(render::AverageLocalExposureFromHistogram(Span<const double>(histogram), 4.0, 4.0,
                                                         eye, local),
               expected, 1.0e-9));
    // 빈 histogram(수동 노출)은 1이다.
    const double empty[render::PostHistogramBucketCount] = {};
    CHECK(Near(
        render::AverageLocalExposureFromHistogram(Span<const double>(empty), 1.0, 1.0, eye, local),
        1.0));
    // 꺼져 있으면 1이다.
    render::LocalExposureParameters off = local;
    off.enabled = false;
    CHECK(Near(render::AverageLocalExposureFromHistogram(Span<const double>(histogram), 1.0, 1.0,
                                                         eye, off),
               1.0));

    // Basic: 알파 1/3(log 0) 고른 32 × 12(빈 subregion 있음 — 가중 10⁻¹⁰).
    constexpr int32 Width = 32;
    constexpr int32 Height = 12;
    double alpha[Width * Height];
    for (double& value : alpha) {
        value = 1.0 / 3.0;
    }

    CHECK(Near(render::AverageLocalExposureBasic(Span<const double>(alpha), Width, Height, 1.0, 1.0,
                                                 eye, local),
               expected, 1.0e-6));
    CHECK(Near(render::AverageLocalExposureBasic(Span<const double>(alpha), Width, Height, 1.0, 1.0,
                                                 eye, off),
               1.0));
    CHECK(render::AverageLocalExposureBasic(Span<const double>(alpha, 8), Width, Height, 1.0, 1.0,
                                            eye, local) == 0.0);
}

// 고정소수(UE PackTwoFloatToUINT32 — 음수 0, 16 bit 자름)와 CPU grid 손 계산.
TEST(Renderer_PostLocalExposureGrid) {
    CHECK(render::PackLocalExposureSample(1.0, 0.5) == ((512u << 16) | 256u));
    CHECK(render::PackLocalExposureSample(0.5, -0.1) == (256u << 16));
    CHECK(render::PackLocalExposureSample(0.25, 200.0) == ((128u << 16) | (102400u & 0xFFFFu)));

    // 휘도 1(위치 1/3 → bucket 위치 31/3: bucket 10 가중 2/3, bucket 11 가중 1/3)의 4 × 4. thread
    // 넷이 quad 하나씩: 가중 341·170, 위치 × 가중 113·56(÷ 512 고정소수).
    render::PostSettings settings;
    const render::EyeAdaptationParameters eye = render::ComputeEyeAdaptationParameters(settings);
    constexpr uint32 Cells = render::LocalExposureGridDepth;
    double grid[Cells * 2] = {};
    uint32 counts[Cells] = {};
    double ones[5 * 5];
    for (double& value : ones) {
        value = 1.0;
    }

    REQUIRE(render::BuildLocalExposureGrid(Span<const double>(ones, 16), IntVec2(4, 4), eye,
                                           Span<double>(grid), Span<uint32>(counts)));
    const double scale = eye.histogramScale;
    const double bias = eye.histogramBias;
    const double weight10 = 4.0 * 341.0 / 512.0;
    const double weight11 = 4.0 * 170.0 / 512.0;
    CHECK(Near(grid[10 * 2 + 1], 4.0 * weight10));
    CHECK(Near(grid[11 * 2 + 1], 4.0 * weight11));
    CHECK(Near(grid[10 * 2], 4.0 * (4.0 * 113.0 / 512.0 - weight10 * bias) / scale));
    CHECK(Near(grid[11 * 2], 4.0 * (4.0 * 56.0 / 512.0 - weight11 * bias) / scale));
    CHECK(counts[10] == 16 && counts[11] == 16 && counts[9] == 0);
    CHECK(grid[9 * 2 + 1] == 0.0);

    // 5 × 5는 마지막 행·열이 quad에 들지 않는다(홀수 끝 — UE와 같다): 그 값이 커도 같은 grid다.
    for (int32 index = 0; index < 5; ++index) {
        ones[4 * 5 + index] = 1000.0;
        ones[index * 5 + 4] = 1000.0;
    }

    double odd[Cells * 2] = {};
    uint32 oddCounts[Cells] = {};
    REQUIRE(render::BuildLocalExposureGrid(Span<const double>(ones), IntVec2(5, 5), eye,
                                           Span<double>(odd), Span<uint32>(oddCounts)));
    for (uint32 index = 0; index < Cells * 2; ++index) {
        CHECK(odd[index] == grid[index]);
    }

    // 크기가 맞지 않으면 거짓이다.
    CHECK(!render::BuildLocalExposureGrid(Span<const double>(ones), IntVec2(5, 5), eye,
                                          Span<double>(odd, 4), Span<uint32>(oddCounts)));
}

// mirror 번호(D3D mirror — 0123 3210 0123).
TEST(Renderer_PostLocalExposureMirror) {
    const int32 cases[][2] = {{0, 0}, {3, 3},  {4, 3},  {5, 2},  {7, 0},  {8, 0},
                              {9, 1}, {-1, 0}, {-2, 1}, {-4, 3}, {-5, 3}, {-9, 0}};
    for (const auto& entry : cases) {
        CHECK(render::MirrorTexelIndex(entry[0], 4) == entry[1]);
    }

    CHECK(render::MirrorTexelIndex(5, 1) == 0);
    CHECK(render::MirrorTexelIndex(5, 0) == 0);
}

} // namespace post_local_exposure_tests_file

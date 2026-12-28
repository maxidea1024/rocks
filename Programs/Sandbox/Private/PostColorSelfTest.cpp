#include "PostColorSelfTest.h"

#include "CpuAcesColor.h"
#include "CpuDisplayColor.h"
#include "PostTestImages.h"
#include "SandboxShaders.h"
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <RenderData/PostSettings.h>
#include <Renderer/AcesTransform.h>
#include <Renderer/ColorSpaceMath.h>
#include <Renderer/DisplayOutput.h>
#include <Renderer/PostColor.h>
#include <Renderer/PostColorGpu.h>
#include <math.h>
#include <stdio.h>

namespace sandbox {

namespace {

using namespace rocks;
using post_test::Image;

uint32 failures = 0;
const char* backendName = "";
const char* caseName = "";

void Check(bool condition, const char* what) noexcept {
    if (!condition) {
        ++failures;
        printf("  [FAIL] %s color lookup table (%s): %s\n", backendName, caseName, what);
    }
}

// sRGB로 부호화한 값의 오차다. LUT 텍스처는 8 bit 표본 가중이, ACES는 float 계산이 더해진다.
constexpr double Tolerance = 0.003;
constexpr double AcesTolerance = 0.006;
// PQ 신호는 0 근처에서 기울기가 아주 커서 단정밀도 행렬 곱의 나머지도 신호로는 크게 벌어진다.
// 나머지는 채널끼리 상쇄되고 남은 값이라 그 색에서 가장 밝은 채널에 비례한다. 입력 PQ 해독의
// pow가 1–2 ulp만 틀려도 채널마다 1–2e-4배가 벌어지고, 색역 행렬이 이를 두세 배로 키운다(잰 값
// 2.9e-4배). 이보다 작은 밝기 차이(nit)는 같은 값으로 본다.
constexpr double AcesDarkToleranceNits = 0.05;
constexpr double AcesDarkToleranceRatio = 5.0e-4;
constexpr int32 FirstLutHeight = 16;
constexpr int32 SecondLutHeight = 8;
constexpr double LuminanceAP1[3] = {0.2722287168, 0.6740817658, 0.0536895174};

struct Setup {
    render::PostSettings settings;
    render::PostColorInputs inputs;
    // LUT 텍스처 자리가 첫째(거짓)와 둘째(참) 가운데 무엇인가다.
    bool second[render::GradingLutSelection::MaxLuts] = {false, true, false, true};
};

void SetWarm(Setup& setup) noexcept {
    setup.settings.color.whiteTemperature = 8500.0f;
    setup.settings.color.whiteTint = 0.25f;
}

void SetTinted(Setup& setup) noexcept {
    setup.settings.color.temperatureMethod = render::TemperatureMethod::ColorTemperature;
    setup.settings.color.whiteTemperature = 3200.0f;
    setup.settings.color.whiteTint = -0.5f;
}

void SetGrades(Setup& setup) noexcept {
    render::PostColorSettings& color = setup.settings.color;
    color.global.saturation[3] = 1.25f;
    color.global.contrast[0] = 1.125f;
    color.global.offset[3] = 0.015625f;
    color.shadows.gain[2] = 1.5f;
    color.shadows.saturation[3] = 0.5f;
    color.midtones.gamma[1] = 0.75f;
    color.midtones.contrast[3] = 0.875f;
    color.highlights.gain[0] = 0.5f;
    color.highlights.gain[3] = 1.25f;
    color.highlights.offset[1] = -0.0625f;
    color.shadowsMax = 0.125f;
    color.highlightsMin = 0.375f;
    color.highlightsMax = 2.0f;
}

void SetFilm(Setup& setup) noexcept {
    render::PostSettings& settings = setup.settings;
    settings.filmSlope = 0.75f;
    settings.filmToe = 0.875f;
    settings.filmShoulder = 0.3125f;
    settings.filmBlackClip = 0.03125f;
    settings.filmWhiteClip = 0.0625f;
    settings.blueCorrection = 0.25f;
    settings.expandGamut = 0.5f;
    settings.toneCurveAmount = 0.875f;
}

void SetTwoLuts(Setup& setup) noexcept {
    setup.inputs.lutCount = 2;
    setup.inputs.luts[0].weight = 0.5f;
    setup.inputs.luts[1].weight = 0.25f;
    setup.inputs.neutralWeight = 0.25f;
}

void SetFourLuts(Setup& setup) noexcept {
    setup.inputs.lutCount = 4;
    setup.inputs.luts[0].weight = 0.375f;
    setup.inputs.luts[1].weight = 0.25f;
    setup.inputs.luts[2].weight = 0.1875f;
    setup.inputs.luts[3].weight = 0.125f;
    setup.inputs.neutralWeight = 0.0625f;
}

void SetMappingAndFade(Setup& setup) noexcept {
    render::ViewColorSettings& view = setup.inputs.settings;
    view.colorMin = 0.0625f;
    view.colorMid = 0.375f;
    view.colorMax = 0.875f;
    render::ViewFade& fade = setup.inputs.fade;
    fade.colorScale[0] = 0.5f;
    fade.colorScale[1] = 1.25f;
    fade.overlayColor[0] = 0.75f;
    fade.overlayColor[2] = 0.125f;
    fade.overlayColor[3] = 0.375f;
}

void SetPqShaper(Setup& setup) noexcept {
    SetGrades(setup);
    setup.inputs.settings.lutShaper = 1;
    setup.inputs.settings.lutSize = 24;
}

void SetRec1886(Setup& setup) noexcept {
    setup.inputs.settings.sdrInverseEotf = 1;
}

void SetAces2(Setup& setup) noexcept {
    setup.settings.color.tonemappingMethod = render::TonemappingMethod::StandardAces;
    setup.inputs.settings.innerLutSize = 48;
}

void SetAces2Graded(Setup& setup) noexcept {
    SetAces2(setup);
    SetGrades(setup);
    SetWarm(setup);
    SetMappingAndFade(setup);
    setup.inputs.settings.acesSceneColorMultiplier = 0.75f;
    setup.inputs.settings.sdrInverseEotf = 0;
}

void SetAces1(Setup& setup) noexcept {
    SetAces2(setup);
    setup.inputs.settings.acesVersion = 1;
}

void SetAces1Compressed(Setup& setup) noexcept {
    // 방식은 설정이 덮어쓴다. BT.1886 자동 값은 색 설정을 따르므로 sRGB다.
    setup.inputs.settings.tonemappingMethod =
        static_cast<int32>(render::TonemappingMethod::StandardAces);
    setup.inputs.settings.acesVersion = 1;
    setup.inputs.settings.acesGamutCompression = 0.75f;
    setup.inputs.settings.innerLutSize = 32;
}

void SetHdr(Setup& setup) noexcept {
    setup.inputs.output.encoding = render::DisplayEncoding::Hdr;
    setup.settings.color.tonemappingMethod = render::TonemappingMethod::Filmic;
    setup.inputs.settings.innerLutSize = 48;
}

void SetHdrGraded(Setup& setup) noexcept {
    SetHdr(setup);
    SetGrades(setup);
    SetMappingAndFade(setup);
    SetTwoLuts(setup);
    render::ViewDisplayOutput& output = setup.inputs.output;
    output.peakNits = 2000.0f;
    output.paperWhiteNits = 300.0f;
    output.displayGamma = 2.0f;
    output.limiting = render::GamutChromaticities(render::ColorGamut::Rec2020);
}

void SetHdrAces2(Setup& setup) noexcept {
    SetHdr(setup);
    SetAces2(setup);
    setup.inputs.output.peakNits = 2000.0f;
    setup.inputs.output.paperWhiteNits = 300.0f;
    // ACES에는 쓰지 않는 값이다.
    setup.inputs.output.displayGamma = 2.0f;
}

void SetHdrAces1(Setup& setup) noexcept {
    SetHdr(setup);
    SetAces1(setup);
    render::ViewDisplayOutput& output = setup.inputs.output;
    output.peakNits = 2000.0f;
    output.middleNits = 20.0f;
    output.minNits = 1.0e-3f;
    output.paperWhiteNits = 300.0f;
}

void SetRec709(Setup& setup) noexcept {
    setup.inputs.output.encoding = render::DisplayEncoding::Rec709;
    setup.inputs.output.gamut = render::ColorGamut::DisplayP3;
}

void SetGammaSignal(Setup& setup) noexcept {
    SetGrades(setup);
    setup.inputs.output.encoding = render::DisplayEncoding::Gamma;
    setup.inputs.output.encodingGamma = 1.8f;
    setup.inputs.output.displayGamma = 2.6f;
    setup.inputs.output.gamut = render::ColorGamut::Rec2020;
}

void SetAcesP3(Setup& setup) noexcept {
    SetAces2(setup);
    setup.inputs.output.gamut = render::ColorGamut::DisplayP3;
}

void SetLinearToneCurve(Setup& setup) noexcept {
    SetGrades(setup);
    SetMappingAndFade(setup);
    setup.inputs.output.encoding = render::DisplayEncoding::LinearWithToneCurve;
    // 선형 출력은 쓰지 않는 값이다.
    setup.inputs.output.displayGamma = 1.5f;
}

void SetLinearAces(Setup& setup) noexcept {
    SetAces2(setup);
    setup.inputs.output.encoding = render::DisplayEncoding::LinearWithToneCurve;
}

void SetLinearGraded(Setup& setup) noexcept {
    // 톤 곡선이 없는 출력은 고른 방식과 상관이 없다.
    SetAces2(setup);
    SetGrades(setup);
    SetWarm(setup);
    SetMappingAndFade(setup);
    setup.inputs.output.encoding = render::DisplayEncoding::LinearNoToneCurve;
}

struct Case {
    const char* label;
    void (*configure)(Setup& setup) noexcept;
};

constexpr Case Cases[] = {{"defaults", nullptr},
                          {"white balance", &SetWarm},
                          {"color temperature", &SetTinted},
                          {"grading ranges", &SetGrades},
                          {"film curve", &SetFilm},
                          {"two lookup textures", &SetTwoLuts},
                          {"four lookup textures", &SetFourLuts},
                          {"color mapping and fade", &SetMappingAndFade},
                          {"PQ spacing", &SetPqShaper},
                          {"BT.1886 display", &SetRec1886},
                          {"ACES 2.0", &SetAces2},
                          {"ACES 2.0 with grading", &SetAces2Graded},
                          {"ACES 1.3", &SetAces1},
                          {"ACES 1.3 with gamut compression", &SetAces1Compressed},
                          {"high dynamic range", &SetHdr},
                          {"high dynamic range with grading", &SetHdrGraded},
                          {"high dynamic range ACES 2.0", &SetHdrAces2},
                          {"high dynamic range ACES 1.3", &SetHdrAces1},
                          {"Rec.709 signal on a P3 display", &SetRec709},
                          {"gamma signal on a Rec.2020 display", &SetGammaSignal},
                          {"ACES 2.0 on a P3 display", &SetAcesP3},
                          {"linear with the tone curve", &SetLinearToneCurve},
                          {"linear with the ACES tone curve", &SetLinearAces},
                          {"linear without the tone curve", &SetLinearGraded}};

struct Images {
    explicit Images(Allocator& allocator) noexcept
        : first(allocator), second(allocator), lut(allocator), aces(allocator) {
    }

    // 펼친 LUT 텍스처 둘이다.
    Image first;
    Image second;
    // 3D LUT의 slice를 아래로 이어 붙인 것이다.
    Image lut;
    Image aces;
};

struct Context {
    Allocator& allocator;
    const render::PostColorShaders& opened;
    Setup& setup;
    Images& images;
    render::PostColorOutputs outputs;
};

double Encode(double value) noexcept {
    const double v = math::Max(value, 0.0);
    return v <= 0.0031308 ? v * 12.92 : 1.055 * pow(v, 1.0 / 2.4) - 0.055;
}

double Decode(double value) noexcept {
    const double v = math::Max(value, 0.0);
    return v <= 0.04045 ? v / 12.92 : pow((v + 0.055) / 1.055, 2.4);
}

double PositivePow(double base, double exponent) noexcept {
    return base > 0.0 ? pow(base, exponent) : 0.0;
}

double EncodePq(double nits) noexcept {
    const double y = PositivePow(math::Clamp(nits / 10000.0, 0.0, 1.0), 0.1593017578125);
    return pow((0.8359375 + 18.8515625 * y) / (1.0 + 18.6875 * y), 78.84375);
}

double DecodePq(double signal) noexcept {
    const double e = PositivePow(signal, 1.0 / 78.84375);
    return 10000.0 * PositivePow(math::Max(e - 0.8359375, 0.0) / (18.8515625 - 18.6875 * e),
                                 1.0 / 0.1593017578125);
}

// 100 nit의 PQ 신호다.
constexpr double PqReference = 0.5080784215;

double EncodeRec709(double value) noexcept {
    const double v = math::Max(value, 0.0);
    return math::Min(v * 4.5, 1.099 * pow(math::Max(v, 0.018), 0.45) - 0.099);
}

double LogToLinear(double value) noexcept {
    return exp2((value - 444.0 / 1023.0) * 14.0) * 0.18;
}

// 폭이 height²인 LUT 텍스처다. first는 색을 돌려 놓고, second는 대비를 바꾼다. 값은 부호화한
// 색이다.
bool BuildLutTexture(Image& out, int32 height, bool first) noexcept {
    if (!out.Resize(IntVec2(height * height, height), true)) {
        return false;
    }

    const double last = height - 1;
    for (int32 y = 0; y < height; ++y) {
        for (int32 x = 0; x < height * height; ++x) {
            const double color[3] = {static_cast<double>(x % height) / last, y / last,
                                     static_cast<double>(x / height) / last};
            for (uint32 channel = 0; channel < 3; ++channel) {
                const double value = first ? 0.75 * color[(channel + 1) % 3] + 0.125
                                           : color[channel] * color[channel];
                out.Set(x, y, channel, static_cast<float>(value));
            }

            out.Set(x, y, 3, 1.0f);
        }
    }

    return true;
}

bool AddPasses(void* user, render::RenderGraph& graph, render::PipelineCache& cache,
               post_test::Captures& captures) noexcept {
    Context& context = *static_cast<Context*>(user);
    render::PostColorInputs& inputs = context.setup.inputs;
    render::GraphTexture first;
    render::GraphTexture second;
    if (inputs.lutCount > 0 && (!post_test::Upload(graph, context.allocator, context.images.first,
                                                   "PostColorTestLut", first) ||
                                !post_test::Upload(graph, context.allocator, context.images.second,
                                                   "PostColorTestLut", second))) {
        return false;
    }

    for (uint32 index = 0; index < inputs.lutCount; ++index) {
        const bool useSecond = context.setup.second[index];
        inputs.luts[index].texture = useSecond ? second : first;
        inputs.luts[index].height =
            static_cast<uint32>(useSecond ? SecondLutHeight : FirstLutHeight);
    }

    auto passes =
        render::AddColorLutPasses(graph, cache, context.opened, context.setup.settings, inputs);
    if (!passes) {
        return false;
    }

    context.outputs = passes.Value();
    const int32 side = static_cast<int32>(context.outputs.size);
    const int32 inner = inputs.settings.innerLutSize;
    return captures.Add(context.outputs.lut, context.images.lut, IntVec2(side, side * side),
                        true) &&
           captures.Add(context.outputs.acesLut, context.images.aces, IntVec2(inner, inner * inner),
                        true);
}

// 한 변 size인 LUT(칸 x·y·z, slice마다 rowsPerSlice줄)를 단위 좌표에서 삼선형으로 읽는다. flat이면
// slice가 옆으로 이어진 2D 텍스처다.
void SampleLut(const Image& image, int32 size, bool flat, const double (&unit)[3],
               double (&out)[3]) noexcept {
    int32 low[3];
    double blend[3];
    for (uint32 axis = 0; axis < 3; ++axis) {
        const double position = math::Clamp(unit[axis], 0.0, 1.0) * (size - 1);
        low[axis] = math::Min(static_cast<int32>(position), size - 2);
        blend[axis] = position - low[axis];
    }

    for (double& channel : out) {
        channel = 0.0;
    }

    for (int32 corner = 0; corner < 8; ++corner) {
        const int32 step[3] = {corner & 1, (corner >> 1) & 1, (corner >> 2) & 1};
        double weight = 1.0;
        for (uint32 axis = 0; axis < 3; ++axis) {
            weight *= step[axis] != 0 ? blend[axis] : 1.0 - blend[axis];
        }

        const int32 slice = (low[2] + step[2]) * size;
        const int32 x = low[0] + step[0] + (flat ? slice : 0);
        const int32 y = low[1] + step[1] + (flat ? 0 : slice);
        for (uint32 channel = 0; channel < 3; ++channel) {
            out[channel] += weight * static_cast<double>(image.At(x, y, channel));
        }
    }
}

double Smooth(double t) noexcept {
    const double clamped = math::Clamp(t, 0.0, 1.0);
    return clamped * clamped * (3.0 - 2.0 * clamped);
}

void AddGrade(const double (&color)[3], const render::ColorGradeRange& range,
              const render::ColorGradeRange& global, double weight, double (&sum)[3]) noexcept {
    const double luminance =
        color[0] * LuminanceAP1[0] + color[1] * LuminanceAP1[1] + color[2] * LuminanceAP1[2];
    const auto product = [](const float (&a)[4], const float (&b)[4], uint32 channel) noexcept {
        return static_cast<double>(a[channel]) * a[3] * b[channel] * b[3];
    };
    for (uint32 channel = 0; channel < 3; ++channel) {
        const double saturation = product(range.saturation, global.saturation, channel);
        double value = math::Max(luminance + (color[channel] - luminance) * saturation, 0.0);
        value = PositivePow(value / 0.18, product(range.contrast, global.contrast, channel)) * 0.18;
        value = PositivePow(value, 1.0 / product(range.gamma, global.gamma, channel));
        value = value * product(range.gain, global.gain, channel) + range.offset[channel] +
                range.offset[3] + global.offset[channel] + global.offset[3];
        sum[channel] += value * weight;
    }
}

void ApplyGrades(const render::PostColorSettings& settings, double (&color)[3]) noexcept {
    const double luminance =
        color[0] * LuminanceAP1[0] + color[1] * LuminanceAP1[1] + color[2] * LuminanceAP1[2];
    const double shadows = 1.0 - Smooth(luminance / settings.shadowsMax);
    const double highlights =
        Smooth((luminance - settings.highlightsMin) /
               (static_cast<double>(settings.highlightsMax) - settings.highlightsMin));
    double sum[3] = {};
    AddGrade(color, settings.shadows, settings.global, shadows, sum);
    AddGrade(color, settings.midtones, settings.global, 1.0 - shadows - highlights, sum);
    AddGrade(color, settings.highlights, settings.global, highlights, sum);
    for (uint32 channel = 0; channel < 3; ++channel) {
        color[channel] = sum[channel];
    }
}

void ApplyFade(const render::ViewFade& fade, double (&color)[3]) noexcept {
    for (uint32 channel = 0; channel < 3; ++channel) {
        color[channel] = math::Max(math::Lerp(color[channel] * fade.colorScale[channel],
                                              static_cast<double>(fade.overlayColor[channel]),
                                              static_cast<double>(fade.overlayColor[3])),
                                   0.0);
    }
}

void ApplyLutTextures(const Setup& setup, const Images& images, double (&color)[3]) noexcept {
    double encoded[3];
    double sum[3];
    for (uint32 channel = 0; channel < 3; ++channel) {
        encoded[channel] = math::Clamp(Encode(color[channel]), 0.0, 1.0);
        sum[channel] = encoded[channel] * setup.inputs.neutralWeight;
    }

    for (uint32 index = 0; index < setup.inputs.lutCount; ++index) {
        const bool second = setup.second[index];
        double sample[3];
        SampleLut(second ? images.second : images.first, second ? SecondLutHeight : FirstLutHeight,
                  true, encoded, sample);
        for (uint32 channel = 0; channel < 3; ++channel) {
            sum[channel] += sample[channel] * setup.inputs.luts[index].weight;
        }
    }

    for (uint32 channel = 0; channel < 3; ++channel) {
        color[channel] = Decode(sum[channel]);
    }
}

render::TonemapConstants FilmConstants(const render::PostSettings& settings) noexcept {
    render::TonemapConstants out;
    out.film[0] = settings.filmSlope;
    out.film[1] = settings.filmToe;
    out.film[2] = settings.filmShoulder;
    out.film[3] = settings.filmBlackClip;
    out.filmWhite[0] = settings.filmWhiteClip;
    out.exposure[1] = settings.blueCorrection;
    out.exposure[2] = settings.expandGamut;
    out.exposure[3] = settings.toneCurveAmount;
    return out;
}

bool IsHdr(const Setup& setup) noexcept {
    return setup.inputs.output.encoding == render::DisplayEncoding::Hdr;
}

// SDR 출력이 아니면 LUT 값은 PQ 신호다.
bool UsesPqValues(const Setup& setup) noexcept {
    return render::IsFloatDisplayOutput(setup.inputs.output);
}

struct Reference {
    const Setup& setup;
    const Images& images;
    render::TonemapConstants film;
    render::ColorMatrix whiteBalance;
    bool aces;
};

// SDR 화면이 되돌리는 곡선으로 부호화한 뒤 sRGB 대상이 그 신호를 담도록 푼다.
void ApplySdrSignal(const Setup& setup, double (&display)[3]) noexcept {
    const render::ViewDisplayOutput& output = setup.inputs.output;
    const bool rec1886 = render::UsesRec1886Display(setup.settings.color, setup.inputs.settings);
    for (double& channel : display) {
        if (output.encoding == render::DisplayEncoding::Rec709) {
            channel = Decode(EncodeRec709(channel));
        } else if (output.encoding == render::DisplayEncoding::Gamma) {
            channel = Decode(PositivePow(channel, 1.0 / output.encodingGamma));
        } else if (rec1886) {
            channel = Decode(PositivePow(channel, 1.0 / 2.4));
        }
    }
}

// SDR로 톤 매핑한 색 뒤의 단계다: 사용자 밝기, HDR 화면으로 옮기기, SDR 출력 색역.
void FinishFilmic(const Reference& reference, double (&display)[3]) noexcept {
    const Setup& setup = reference.setup;
    const render::ViewDisplayOutput& output = setup.inputs.output;
    if (output.encoding == render::DisplayEncoding::LinearWithToneCurve) {
        return;
    }

    for (double& channel : display) {
        channel = PositivePow(channel, 2.2 / output.displayGamma);
    }

    if (!IsHdr(setup)) {
        double converted[3];
        render::TransformColor(render::ColorSpaceConversion(render::ColorGamut::Srgb, output.gamut),
                               display, converted);
        for (uint32 channel = 0; channel < 3; ++channel) {
            display[channel] = math::Max(converted[channel], 0.0);
        }

        return;
    }

    double signal[3];
    const bool rec1886 = render::UsesRec1886Display(setup.settings.color, setup.inputs.settings);
    for (uint32 channel = 0; channel < 3; ++channel) {
        const double sdr = rec1886 ? display[channel] : PositivePow(Encode(display[channel]), 2.4);
        signal[channel] = EncodePq(sdr * 100.0) / PqReference;
    }

    SampleLut(reference.images.aces, setup.inputs.settings.innerLutSize, false, signal, display);
}

// LUT 칸 하나의 값이다: SDR 출력은 선형 표시 색, 그 밖은 PQ 신호다.
void ExpectedColor(const Reference& reference, const IntVec3& texel,
                   double (&display)[3]) noexcept {
    const Setup& setup = reference.setup;
    const render::ViewColorSettings& view = setup.inputs.settings;
    const render::PostColorSettings& color = setup.settings.color;
    const double last = view.lutSize - 1;
    const double encoded[3] = {texel.x / last, texel.y / last, texel.z / last};
    double scene[3];
    for (uint32 channel = 0; channel < 3; ++channel) {
        scene[channel] = view.lutShaper == 1
                             ? DecodePq(encoded[channel]) / 100.0
                             : math::Max(LogToLinear(encoded[channel]) - LogToLinear(0.0), 0.0);
    }

    double balanced[3];
    render::TransformColor(reference.whiteBalance, scene, balanced);
    double ap1[3];
    ExpandGamutToAP1(balanced, reference.film, ap1);
    ApplyGrades(color, ap1);
    if (setup.inputs.output.encoding == render::DisplayEncoding::LinearNoToneCurve) {
        render::TransformColor(
            render::ColorSpaceConversion(render::ColorGamut::AcesAP1, render::ColorGamut::Srgb),
            ap1, display);
        ApplyFade(setup.inputs.fade, display);
    } else if (reference.aces) {
        double srgb[3];
        render::TransformColor(
            render::ColorSpaceConversion(render::ColorGamut::AcesAP1, render::ColorGamut::Srgb),
            ap1, srgb);
        ApplyFade(setup.inputs.fade, srgb);
        render::TransformColor(
            render::ColorSpaceConversion(render::ColorGamut::Srgb, render::ColorGamut::AcesAP1),
            srgb, ap1);
        double signal[3];
        for (uint32 channel = 0; channel < 3; ++channel) {
            signal[channel] = EncodePq(ap1[channel] * 100.0);
        }

        SampleLut(reference.images.aces, view.innerLutSize, false, signal, display);
        for (double& channel : display) {
            channel = IsHdr(setup) ? channel : Decode(channel);
        }
    } else {
        FilmicDisplayFromAP1(ap1, reference.film, display);
        if (setup.inputs.lutCount > 0) {
            ApplyLutTextures(setup, reference.images, display);
        }

        const double b = 4.0 * view.colorMid - 3.0 * view.colorMin - view.colorMax;
        const double a = view.colorMax - view.colorMin - b;
        for (double& channel : display) {
            channel = a * channel * channel + b * channel + view.colorMin;
        }

        ApplyFade(setup.inputs.fade, display);
        FinishFilmic(reference, display);
    }

    if (!UsesPqValues(setup)) {
        ApplySdrSignal(setup, display);
    } else if (!IsHdr(setup)) {
        for (double& channel : display) {
            channel = EncodePq(channel * 100.0);
        }
    }
}

struct Worst {
    double error = 0.0;
    IntVec3 texel{0, 0, 0};
    double result[3] = {};
    double expected[3] = {};

    void Add(const IntVec3& where, const double (&value)[3],
             const double (&reference)[3]) noexcept {
        for (uint32 channel = 0; channel < 3; ++channel) {
            const double difference = math::Abs(value[channel] - reference[channel]);
            if (!(difference <= error)) {
                error = difference;
                texel = where;
                for (uint32 index = 0; index < 3; ++index) {
                    result[index] = value[index];
                    expected[index] = reference[index];
                }
            }
        }
    }

    void Report(double tolerance, const char* what) const noexcept {
        const bool matches = error <= tolerance;
        if (!matches) {
            printf("    worst %.6f at (%d, %d, %d): %.6f %.6f %.6f, expected %.6f %.6f %.6f\n",
                   error, texel.x, texel.y, texel.z, result[0], result[1], result[2], expected[0],
                   expected[1], expected[2]);
        }

        Check(matches, what);
    }
};

void CompareLut(const Reference& reference) noexcept {
    const int32 side = reference.setup.inputs.settings.lutSize;
    Worst worst;
    bool opaque = true;
    double brightest = 0.0;
    for (int32 z = 0; z < side; ++z) {
        for (int32 y = 0; y < side; ++y) {
            for (int32 x = 0; x < side; ++x) {
                const float* value = reference.images.lut.Texel(x, z * side + y);
                double expected[3];
                ExpectedColor(reference, IntVec3(x, y, z), expected);
                double result[3];
                for (uint32 channel = 0; channel < 3; ++channel) {
                    const bool pq = UsesPqValues(reference.setup);
                    result[channel] = pq ? value[channel] : Encode(value[channel]);
                    expected[channel] = pq ? expected[channel] : Encode(expected[channel]);
                    brightest = math::Max(brightest, expected[channel]);
                }

                worst.Add(IntVec3(x, y, z), result, expected);
                opaque = opaque && value[3] == 1.0f;
            }
        }
    }

    worst.Report(reference.aces || IsHdr(reference.setup) ? AcesTolerance : Tolerance,
                 "the lookup table matches the CPU reference");
    Check(opaque, "the lookup table alpha is one");
    // 톤 곡선이 있는 선형 출력은 1.0(100 nit)이 PQ 신호 0.508이다.
    Check(brightest > (UsesPqValues(reference.setup) ? 0.45 : 0.5),
          "the lookup table reaches bright colors");
}

// 출력이 고른 ACES 화면이다.
render::AcesDisplay DisplayOf(const render::ViewDisplayOutput& output) noexcept {
    render::AcesDisplay display;
    if (output.encoding == render::DisplayEncoding::Hdr) {
        display.peakNits = output.peakNits;
        display.limiting = output.limiting;
        display.output = render::ColorGamut::Rec2020;
    } else if (!render::IsFloatDisplayOutput(output)) {
        display.limiting = render::GamutChromaticities(output.gamut);
        display.output = output.gamut;
    }

    return display;
}

// ACES LUT 칸 하나의 색(nit)이다. signal은 칸의 좌표(0–1)다. ACES이면 AP1의 PQ 신호이고, filmic
// 색을 HDR 화면으로 옮기는 것이면 SDR 색의 PQ 신호 ÷ PQ(100 nit)다. reachShift는 Aces2Display의
// 것이다.
AcesColor ExpectedAces(const Setup& setup, const render::AcesTransformTables& tables,
                       const render::AcesDisplay& display, bool aces, const double (&signal)[3],
                       double reachShift) noexcept {
    const render::ViewColorSettings& view = setup.inputs.settings;
    const render::ViewDisplayOutput& output = setup.inputs.output;
    const bool version2 = view.acesVersion == 2 || !aces;
    double scale = aces ? static_cast<double>(view.acesSceneColorMultiplier) : 1.0;
    if (version2 && IsHdr(setup)) {
        scale *= output.paperWhiteNits / 203.0;
    }

    AcesColor scene{};
    for (uint32 channel = 0; channel < 3; ++channel) {
        scene.c[channel] = DecodePq(signal[channel] * (aces ? 1.0 : PqReference)) / 100.0;
    }

    if (!aces) {
        scene = Aces2SceneFromSdr(scene, tables.Texels(), reachShift);
    }

    for (double& channel : scene.c) {
        channel *= scale;
    }

    if (version2) {
        return Aces2Display(scene, display, tables.Texels(), reachShift);
    }

    const render::Aces1ToneCurve curve =
        IsHdr(setup)
            ? render::MakeAces1ToneCurve(output.minNits, output.middleNits, output.peakNits)
            : render::MakeAces1ToneCurve(1.0e-4, 15.0, 1000.0);
    return Aces1Display(scene, view.acesGamutCompression, curve, display.output);
}

// ACES LUT의 값은 SDR 화면이면 sRGB 신호, HDR 화면이면 PQ 신호다.
// LUT 한 칸의 기대 신호를 expected에 쓰고 result와의 가장 큰 차이를 돌려준다.
double AcesSignalError(const Setup& setup, const AcesColor& nits, const double (&result)[3],
                       double (&expected)[3]) noexcept {
    const double peak = math::Max(nits.c[0], math::Max(nits.c[1], nits.c[2]));
    const double dark = math::Max(AcesDarkToleranceNits, peak * AcesDarkToleranceRatio);
    double error = 0.0;
    for (uint32 channel = 0; channel < 3; ++channel) {
        if (!IsHdr(setup)) {
            // SDR 신호는 흰색에서 잘린다.
            expected[channel] = Encode(math::Clamp(nits.c[channel] / 100.0, 0.0, 1.0));
        } else {
            const bool same = math::Abs(DecodePq(result[channel]) - nits.c[channel]) <= dark;
            expected[channel] = same ? result[channel] : EncodePq(nits.c[channel]);
        }

        error = math::Max(error, math::Abs(result[channel] - expected[channel]));
    }

    return error;
}

void CompareAces(const Setup& setup, const Images& images,
                 const render::AcesTransformTables& tables, bool aces) noexcept {
    const render::ViewColorSettings& view = setup.inputs.settings;
    const int32 side = view.innerLutSize;
    const double last = side - 1;
    const render::AcesDisplay display = DisplayOf(setup.inputs.output);
    Worst worst;
    for (int32 z = 0; z < side; ++z) {
        for (int32 y = 0; y < side; ++y) {
            for (int32 x = 0; x < side; ++x) {
                const double signal[3] = {x / last, y / last, z / last};
                double result[3];
                for (uint32 channel = 0; channel < 3; ++channel) {
                    result[channel] = images.aces.At(x, z * side + y, channel);
                }

                double expected[3];
                const double error =
                    AcesSignalError(setup, ExpectedAces(setup, tables, display, aces, signal, 0.0),
                                    result, expected);
                if (!(error <= AcesTolerance)) {
                    // 색역 압축의 문턱에 붙은 칸은 어느 쪽 답이든 맞다(AcesGamutReachRounding).
                    for (const double shift : {AcesGamutReachRounding, -AcesGamutReachRounding}) {
                        double other[3];
                        const AcesColor nits =
                            ExpectedAces(setup, tables, display, aces, signal, shift);
                        if (AcesSignalError(setup, nits, result, other) <= AcesTolerance) {
                            for (uint32 channel = 0; channel < 3; ++channel) {
                                expected[channel] = other[channel];
                            }
                        }
                    }
                }

                worst.Add(IntVec3(x, y, z), result, expected);
            }
        }
    }

    worst.Report(AcesTolerance, "the ACES output table matches the CPU reference");
}

void RunCase(graphics::Device& device, Allocator& allocator, const render::PostColorShaders& opened,
             render::AcesTransformTables& tables, const Case& entry) noexcept {
    caseName = entry.label;
    Setup setup;
    setup.inputs.acesTables = &tables;
    if (entry.configure != nullptr) {
        entry.configure(setup);
    }

    Images images(allocator);
    if (!BuildLutTexture(images.first, FirstLutHeight, true) ||
        !BuildLutTexture(images.second, SecondLutHeight, false)) {
        Check(false, "the case fits in memory");
        return;
    }

    Context context{allocator, opened, setup, images, {}};
    post_test::Captures captures;
    if (!post_test::RunGraph(device, allocator, &AddPasses, &context, captures, &Check)) {
        return;
    }

    const render::PostColorSettings& color = setup.settings.color;
    const bool aces = render::EffectiveTonemappingMethod(color, setup.inputs.settings) ==
                      render::TonemappingMethod::StandardAces;
    const bool inner = setup.inputs.output.encoding != render::DisplayEncoding::LinearNoToneCurve &&
                       (aces || IsHdr(setup));
    Check(images.aces.Present() == inner,
          "the ACES output table exists only for ACES and high dynamic range");
    Check(context.outputs.pqShaper == (setup.inputs.settings.lutShaper == 1),
          "the output reports the table spacing");
    if (inner && images.aces.Present()) {
        CompareAces(setup, images, tables, aces);
    }

    CompareLut(Reference{setup, images, FilmConstants(setup.settings),
                         render::WhiteBalanceMatrix(color), aces});
}

} // namespace

uint32 RunPostColorChecks(const char* name, graphics::Device& device,
                          Allocator& allocator) noexcept {
    failures = 0;
    backendName = name;
    caseName = "open";
    render::ShaderSet* set = shaders::ActiveSet();
    if (set == nullptr) {
        Check(false, "the active engine shader set is ready");
        return failures;
    }

    render::PostColorShaders opened;
    Check(render::OpenPostColor(allocator, *set, opened).IsOk() && opened.IsOpen(),
          "the color shaders open");
    if (!opened.IsOpen()) {
        return failures;
    }

    static render::AcesTransformTables tables;
    const uint64 validationBefore = device.ValidationErrorCount();
    for (const Case& entry : Cases) {
        RunCase(device, allocator, opened, tables, entry);
    }

    caseName = "end";
    Check(device.WaitIdle().IsOk(), "the device idles after the color lookup table test");
    Check(device.ValidationErrorCount() == validationBefore,
          "the color lookup table test leaves no validation errors");
    printf("  [%s] %s color lookup table\n", failures == 0 ? "PASS" : "FAIL", name);
    return failures;
}

} // namespace sandbox

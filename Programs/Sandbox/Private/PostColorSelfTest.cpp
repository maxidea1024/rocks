#include "PostColorSelfTest.h"

#include "CpuAcesColor.h"
#include "CpuDisplayColor.h"
#include "PostTestImages.h"
#include "SandboxShaders.h"
#include <Core/Math/MathUtility.h>
#include <RenderData/PostSettings.h>
#include <Renderer/AcesTransform.h>
#include <Renderer/ColorSpaceMath.h>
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
                          {"ACES 1.3 with gamut compression", &SetAces1Compressed}};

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

struct Reference {
    const Setup& setup;
    const Images& images;
    render::TonemapConstants film;
    render::ColorMatrix whiteBalance;
    bool aces;
};

// LUT 칸 하나의 값(선형 표시 색)이다.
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
    if (reference.aces) {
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
            channel = Decode(channel);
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
    }

    if (render::UsesRec1886Display(color, view)) {
        for (double& channel : display) {
            channel = Decode(PositivePow(channel, 1.0 / 2.4));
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
                    result[channel] = Encode(value[channel]);
                    expected[channel] = Encode(expected[channel]);
                    brightest = math::Max(brightest, expected[channel]);
                }

                worst.Add(IntVec3(x, y, z), result, expected);
                opaque = opaque && value[3] == 1.0f;
            }
        }
    }

    worst.Report(reference.aces ? AcesTolerance : Tolerance,
                 "the lookup table matches the CPU reference");
    Check(opaque, "the lookup table alpha is one");
    Check(brightest > 0.5, "the lookup table reaches bright colors");
}

// ACES LUT의 칸은 AP1의 PQ 신호이고 값은 sRGB 신호다.
void CompareAces(const Setup& setup, const Images& images,
                 const render::AcesTransformTables& tables) noexcept {
    const render::ViewColorSettings& view = setup.inputs.settings;
    const int32 side = view.innerLutSize;
    const double last = side - 1;
    Worst worst;
    for (int32 z = 0; z < side; ++z) {
        for (int32 y = 0; y < side; ++y) {
            for (int32 x = 0; x < side; ++x) {
                const double scale = view.acesSceneColorMultiplier / 100.0;
                const AcesColor scene{{DecodePq(x / last) * scale, DecodePq(y / last) * scale,
                                       DecodePq(z / last) * scale}};
                const AcesColor nits = view.acesVersion == 2
                                           ? Aces2Display(scene, tables.Texels())
                                           : Aces1Display(scene, view.acesGamutCompression);
                double result[3];
                double expected[3];
                for (uint32 channel = 0; channel < 3; ++channel) {
                    result[channel] = images.aces.At(x, z * side + y, channel);
                    expected[channel] = Encode(nits.c[channel] / 100.0);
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
    Check(images.aces.Present() == aces, "the ACES output table exists only for ACES");
    Check(context.outputs.pqShaper == (setup.inputs.settings.lutShaper == 1),
          "the output reports the table spacing");
    if (aces && images.aces.Present()) {
        CompareAces(setup, images, tables);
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

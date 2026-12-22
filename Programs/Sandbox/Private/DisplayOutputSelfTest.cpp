#include "DisplayOutputSelfTest.h"

#include "PostTestImages.h"
#include "SandboxShaders.h"
#include <Core/Math/MathUtility.h>
#include <RenderData/PostSettings.h>
#include <Renderer/AcesTransform.h>
#include <Renderer/ColorSpaceMath.h>
#include <Renderer/DisplayOutput.h>
#include <Renderer/PostChainGpu.h>
#include <Renderer/PostExposure.h>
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
        printf("  [FAIL] %s display output (%s): %s\n", backendName, caseName, what);
    }
}

// 색 판의 격자와 판 한 변(픽셀)이다. 가운데 픽셀만 견주므로 FXAA와 upscale이 값을 바꾸지 않는다.
constexpr int32 PatchColumns = 10;
constexpr int32 PatchRows = 4;
constexpr int32 PatchSide = 16;
constexpr IntVec2 RenderSize(PatchColumns* PatchSide, PatchRows* PatchSide);
constexpr int32 UpscaleFactor = 2;
// 첫 열의 밝기다. 열마다 두 배가 된다.
constexpr double DarkestPatch = 1.0 / 16.0;
constexpr double Hues[PatchRows][3] = {
    {1.0, 1.0, 1.0}, {1.0, 0.25, 0.125}, {0.125, 1.0, 0.25}, {0.25, 0.125, 1.0}};
// sRGB 신호(1 위로 이은 것)의 상대 오차다. LUT 표본의 가중은 8 bit이고 화면은 half다.
constexpr double FloatTolerance = 0.01;
constexpr double ByteTolerance = 1.6 / 255.0;
constexpr double ReferenceNits = 100.0;

struct Case {
    const char* label;
    render::DisplayEncoding encoding;
    render::TonemappingMethod method;
    bool fxaa = false;
    bool upscale = false;
    bool gammaOnly = false;
    // 켜면 값은 보지 않고 그림이 유한한지만 본다.
    bool visualizeHdr = false;
    bool visualizeLocalExposure = false;
    bool visualizeColorGrading = false;

    bool Visualizes() const noexcept {
        return visualizeHdr || visualizeLocalExposure || visualizeColorGrading;
    }
};

constexpr render::DisplayEncoding Hdr = render::DisplayEncoding::Hdr;
constexpr render::TonemappingMethod Filmic = render::TonemappingMethod::Filmic;
constexpr render::TonemappingMethod Aces = render::TonemappingMethod::StandardAces;
constexpr Case Cases[] = {
    {.label = "high dynamic range", .encoding = Hdr, .method = Filmic},
    {.label = "high dynamic range ACES", .encoding = Hdr, .method = Aces},
    {.label = "high dynamic range FXAA", .encoding = Hdr, .method = Filmic, .fxaa = true},
    {.label = "high dynamic range upscale", .encoding = Hdr, .method = Aces, .upscale = true},
    {.label = "linear without the tone curve",
     .encoding = render::DisplayEncoding::LinearNoToneCurve,
     .method = Filmic},
    {.label = "linear with the tone curve",
     .encoding = render::DisplayEncoding::LinearWithToneCurve,
     .method = Filmic,
     .fxaa = true},
    {.label = "Rec.709 signal", .encoding = render::DisplayEncoding::Rec709, .method = Filmic},
    {.label = "gamma only", .encoding = Hdr, .method = Filmic, .gammaOnly = true},
    {.label = "gamma only on a standard display",
     .encoding = render::DisplayEncoding::Srgb,
     .method = Filmic,
     .gammaOnly = true},
    {.label = "histogram visualization", .encoding = Hdr, .method = Filmic, .visualizeHdr = true},
    {.label = "local exposure visualization",
     .encoding = Hdr,
     .method = Filmic,
     .fxaa = true,
     .visualizeLocalExposure = true},
    {.label = "color grading visualization",
     .encoding = Hdr,
     .method = Filmic,
     .upscale = true,
     .visualizeColorGrading = true}};

struct Context {
    Allocator& allocator;
    render::ShaderSet& set;
    const Case& entry;
    const render::PostSettings& settings;
    const render::PostColorInputs& color;
    Image& scene;
    Image& lut;
    Image& display;
    IntVec2 outputSize;
    int32 lutSize = 0;
    // 그래프 실행이 자원 지도를 읽으므로 실행이 끝날 때까지 여기 둔다.
    render::PostChainShaders chain{};
};

double PatchValue(int32 column, int32 row, uint32 channel) noexcept {
    return DarkestPatch * static_cast<double>(1 << column) * Hues[row][channel];
}

bool BuildScene(Image& out) noexcept {
    if (!out.Resize(RenderSize, true)) {
        return false;
    }

    for (int32 y = 0; y < RenderSize.y; ++y) {
        for (int32 x = 0; x < RenderSize.x; ++x) {
            for (uint32 channel = 0; channel < 3; ++channel) {
                out.Set(x, y, channel,
                        static_cast<float>(PatchValue(x / PatchSide, y / PatchSide, channel)));
            }

            out.Set(x, y, 3, 1.0f);
        }
    }

    return true;
}

render::PostSettings CaseSettings(const Case& entry) noexcept {
    render::PostSettings settings;
    settings.exposureMethod = render::AutoExposureMethod::Manual;
    settings.applyPhysicalCameraExposure = false;
    settings.quantizationDither = false;
    settings.antiAliasing =
        entry.fxaa ? render::AntiAliasingMethod::Fxaa : render::AntiAliasingMethod::None;
    settings.bloomIntensity = 0.0f;
    settings.vignetteIntensity = 0.0f;
    settings.color.tonemappingMethod = entry.method;
    return settings;
}

bool AddPasses(void* user, render::RenderGraph& graph, render::PipelineCache& cache,
               post_test::Captures& captures) noexcept {
    Context& context = *static_cast<Context*>(user);
    const render::ViewDisplayOutput& output = context.color.output;
    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(context.outputSize.x);
    desc.height = static_cast<uint32>(context.outputSize.y);
    desc.format = render::DisplayOutputFormat(output);
    desc.usage = graphics::TextureUsage::RenderTarget;
    auto display = graph.CreateTexture(desc, "DisplayOutputTestDisplay");
    render::PostChainShaders& post = context.chain;
    render::PostChainInputs inputs;
    if (!display ||
        !post_test::Upload(graph, context.allocator, context.scene, "DisplayOutputTestScene",
                           inputs.sceneColor) ||
        !render::OpenPostChain(context.allocator, context.set, cache, post)) {
        return false;
    }

    inputs.sceneColorExtent = RenderSize;
    inputs.renderSize = RenderSize;
    inputs.outputSize = context.outputSize;
    inputs.settings = &context.settings;
    inputs.outputTexture = display.Value();
    inputs.color = &context.color;
    inputs.gammaOnly = context.entry.gammaOnly;
    inputs.visualizeHdr = context.entry.visualizeHdr;
    inputs.visualizeLocalExposure = context.entry.visualizeLocalExposure;
    inputs.visualizeColorGrading = context.entry.visualizeColorGrading;
    auto chain = render::AddPostChainPasses(graph, cache, post, inputs);
    if (!chain) {
        return false;
    }

    // gamma만 사슬은 LUT를 만들지 않는다.
    context.lutSize = context.color.settings.lutSize;
    const IntVec2 lutSlices(context.lutSize, context.lutSize * context.lutSize);
    const bool lut = captures.Add(chain.Value().lut, context.lut, lutSlices, true);
    return lut && (render::IsFloatDisplayOutput(output)
                       ? captures.Add(display.Value(), context.display, context.outputSize, true)
                       : captures.AddLdr(display.Value(), context.display, context.outputSize));
}

double EncodeSrgb(double value) noexcept {
    const double v = math::Abs(value);
    const double encoded = v <= 0.0031308 ? v * 12.92 : 1.055 * pow(v, 1.0 / 2.4) - 0.055;
    return value < 0.0 ? -encoded : encoded;
}

double DecodePq(double signal) noexcept {
    const double e = signal > 0.0 ? pow(signal, 1.0 / 78.84375) : 0.0;
    const double y = math::Max(e - 0.8359375, 0.0) / (18.8515625 - 18.6875 * e);
    return y > 0.0 ? 10000.0 * pow(y, 1.0 / 0.1593017578125) : 0.0;
}

double LogToLinear(double value) noexcept {
    return exp2((value - 444.0 / 1023.0) * 14.0) * 0.18;
}

double LinearToLog(double value) noexcept {
    return math::Clamp(log2(value / 0.18) / 14.0 + 444.0 / 1023.0, 0.0, 1.0);
}

// LUT(slice를 아래로 이어 붙인 것)를 삼선형으로 읽는다.
void SampleLut(const Image& lut, int32 size, const double (&unit)[3], double (&out)[3]) noexcept {
    int32 low[3];
    double blend[3];
    for (uint32 axis = 0; axis < 3; ++axis) {
        const double position = unit[axis] * (size - 1);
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

        const int32 y = low[1] + step[1] + (low[2] + step[2]) * size;
        for (uint32 channel = 0; channel < 3; ++channel) {
            out[channel] += weight * static_cast<double>(lut.At(low[0] + step[0], y, channel));
        }
    }
}

// 판 하나의 화면 값(sRGB 신호 — 1 위로 이은 것)이다.
void ExpectedSignal(const Context& context, int32 column, int32 row, double (&out)[3]) noexcept {
    const render::ViewDisplayOutput& output = context.color.output;
    if (context.entry.gammaOnly) {
        for (uint32 channel = 0; channel < 3; ++channel) {
            out[channel] = pow(PatchValue(column, row, channel), 1.0 / output.displayGamma);
        }

        return;
    }

    const double exposure = render::FixedExposureScale(
        render::ComputeEyeAdaptationParameters(context.settings, render::EyeAdaptationOptions{}));
    double unit[3];
    for (uint32 channel = 0; channel < 3; ++channel) {
        unit[channel] = LinearToLog(PatchValue(column, row, channel) * exposure + LogToLinear(0.0));
    }

    double color[3];
    SampleLut(context.lut, context.lutSize, unit, color);
    if (render::IsFloatDisplayOutput(output)) {
        const bool hdr = output.encoding == Hdr;
        for (double& channel : color) {
            channel = DecodePq(channel) /
                      (hdr ? static_cast<double>(output.paperWhiteNits) : ReferenceNits);
        }

        if (hdr) {
            const double wide[3] = {color[0], color[1], color[2]};
            render::TransformColor(
                render::ColorSpaceConversion(render::ColorGamut::Rec2020, render::ColorGamut::Srgb),
                wide, color);
        }
    }

    for (uint32 channel = 0; channel < 3; ++channel) {
        out[channel] = EncodeSrgb(color[channel]);
    }
}

void ComparePatches(const Context& context) noexcept {
    const bool isFloat = render::IsFloatDisplayOutput(context.color.output);
    const int32 scale = context.outputSize.x / RenderSize.x;
    double worst = 0.0;
    double brightest = 0.0;
    for (int32 row = 0; row < PatchRows; ++row) {
        for (int32 column = 0; column < PatchColumns; ++column) {
            const int32 x = (column * PatchSide + PatchSide / 2) * scale;
            const int32 y = (row * PatchSide + PatchSide / 2) * scale;
            double expected[3];
            ExpectedSignal(context, column, row, expected);
            for (uint32 channel = 0; channel < 3; ++channel) {
                const double shown = context.display.At(x, y, channel);
                const double result = isFloat ? EncodeSrgb(shown) : shown;
                const double wanted =
                    isFloat ? expected[channel] : math::Clamp(expected[channel], 0.0, 1.0);
                const double error = math::Abs(result - wanted) / math::Max(1.0, math::Abs(wanted));
                brightest = math::Max(brightest, shown);
                if (!(error <= worst)) {
                    worst = error;
                    if (error > (isFloat ? FloatTolerance : ByteTolerance)) {
                        printf("    patch (%d, %d) channel %u: %.5f, expected %.5f\n", column, row,
                               channel, result, wanted);
                    }
                }
            }
        }
    }

    Check(worst <= (isFloat ? FloatTolerance : ByteTolerance),
          "every color patch matches the CPU reference");
    const bool bright = context.color.output.encoding == Hdr ||
                        context.color.output.encoding == render::DisplayEncoding::LinearNoToneCurve;
    Check(!bright || brightest > 1.5, "colors brighter than white survive");
}

void CheckFinite(const Image& image) noexcept {
    bool finite = true;
    bool drawn = false;
    const IntVec2 size = image.Size();
    for (int32 y = 0; y < size.y; ++y) {
        for (int32 x = 0; x < size.x; ++x) {
            for (uint32 channel = 0; channel < 3; ++channel) {
                const float value = image.At(x, y, channel);
                finite = finite && math::IsFinite(value);
                drawn = drawn || value > 0.0f;
            }
        }
    }

    Check(finite, "the visualization writes finite colors");
    Check(drawn, "the visualization draws a picture");
}

void RunCase(graphics::Device& device, Allocator& allocator, render::ShaderSet& set,
             render::AcesTransformTables& tables, const Case& entry) noexcept {
    caseName = entry.label;
    Image scene(allocator);
    Image lut(allocator);
    Image display(allocator);
    if (!BuildScene(scene)) {
        Check(false, "the case fits in memory");
        return;
    }

    const render::PostSettings settings = CaseSettings(entry);
    render::PostColorInputs color;
    color.acesTables = &tables;
    color.settings.innerLutSize = 48;
    color.output.encoding = entry.encoding;
    color.output.peakNits = 1500.0f;
    color.output.paperWhiteNits = 250.0f;
    color.output.displayGamma = entry.gammaOnly ? 2.0f : render::ReferenceDisplayGamma;
    const int32 scale = entry.upscale ? UpscaleFactor : 1;
    Context context{allocator, set,     entry,
                    settings,  color,   scene,
                    lut,       display, IntVec2(RenderSize.x * scale, RenderSize.y * scale)};
    post_test::Captures captures;
    if (!post_test::RunGraph(device, allocator, &AddPasses, &context, captures, &Check)) {
        return;
    }

    if (entry.Visualizes()) {
        CheckFinite(display);
    } else {
        ComparePatches(context);
    }
}

} // namespace

uint32 RunDisplayOutputChecks(const char* name, graphics::Device& device,
                              Allocator& allocator) noexcept {
    failures = 0;
    backendName = name;
    caseName = "open";
    render::ShaderSet* set = shaders::ActiveSet();
    if (set == nullptr) {
        Check(false, "the active engine shader set is ready");
        return failures;
    }

    static render::AcesTransformTables tables;
    const uint64 validationBefore = device.ValidationErrorCount();
    for (const Case& entry : Cases) {
        RunCase(device, allocator, *set, tables, entry);
    }

    caseName = "end";
    Check(device.WaitIdle().IsOk(), "the device idles after the display output test");
    Check(device.ValidationErrorCount() == validationBefore,
          "the display output test leaves no validation errors");
    printf("  [%s] %s display output\n", failures == 0 ? "PASS" : "FAIL", name);
    return failures;
}

} // namespace sandbox

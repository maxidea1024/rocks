#include "HdrCompositeSelfTest.h"

#include "PostTestImages.h"
#include "SandboxShaders.h"
#include <Core/Math/MathUtility.h>
#include <Renderer/ColorSpaceMath.h>
#include <UiRender/UiHdrComposite.h>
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
        printf("  [FAIL] %s HDR composite (%s): %s\n", backendName, caseName, what);
    }
}

// 가로는 장면 색, 세로는 UI 색 × 알파다. 픽셀마다 판 하나다.
constexpr double SceneColors[][3] = {{0.0, 0.0, 0.0}, {0.18, 0.18, 0.18}, {1.0, 1.0, 1.0},
                                     {4.0, 0.5, 0.1}, {-0.2, 1.2, 0.3},   {0.02, 0.05, 6.0}};
constexpr double UiColors[][3] = {
    {1.0, 1.0, 1.0}, {0.5, 0.5, 0.5}, {0.9, 0.1, 0.05}, {0.0, 0.0, 0.0}};
constexpr double Alphas[] = {0.0, 0.25, 0.7, 1.0};
constexpr int32 SceneCount = static_cast<int32>(sizeof(SceneColors) / sizeof(SceneColors[0]));
constexpr int32 UiCount = static_cast<int32>(sizeof(UiColors) / sizeof(UiColors[0]));
constexpr int32 AlphaCount = static_cast<int32>(sizeof(Alphas) / sizeof(Alphas[0]));
constexpr IntVec2 GridSize(SceneCount, UiCount* AlphaCount);
constexpr double PqMaxNits = 10000.0;
constexpr double ScRgbWhiteNits = 80.0;
constexpr double PerceptualGamma = 2.4;
constexpr double Rec2020Luminance[3] = {0.2627, 0.678, 0.0593};
// PQ 신호의 오차다. dither가 10 bit 반 칸, 저장이 반 칸, 나머지는 half 층의 정밀도다.
constexpr double PqTolerance = 1.8 / 1023.0;
// scRGB 값은 PQ 신호로 바꿔 견준다(밝기마다 눈에 같은 크기의 오차다). 음수는 값으로 본다.
constexpr double ScRgbTolerance = 0.0015;
constexpr double ScRgbNegativeTolerance = 0.02;
constexpr double SdrTolerance = 1.6 / 255.0;

struct Case {
    const char* label;
    graphics::SwapChainColorSpace colorSpace;
    ui::UiHdrBlend blend = ui::UiHdrBlend::Perceptual;
    ui::UiHdrTransfer transfer = ui::UiHdrTransfer::Gamma24;
    ui::ColorVisionSettings colorVision{};
    bool scene = true;
    bool layer = true;
};

constexpr graphics::SwapChainColorSpace Sdr = graphics::SwapChainColorSpace::Srgb;
constexpr graphics::SwapChainColorSpace Hdr10 = graphics::SwapChainColorSpace::Hdr10;
constexpr graphics::SwapChainColorSpace ScRgb = graphics::SwapChainColorSpace::ScRgb;
constexpr ui::UiHdrBlend Linear = ui::UiHdrBlend::Linear;
constexpr ui::UiHdrTransfer SrgbCurve = ui::UiHdrTransfer::Srgb;
constexpr ui::ColorVisionSettings Corrected{ui::ColorVisionType::Deuteranope, 1.0f, true, false};
constexpr Case Cases[] = {
    {.label = "HDR10", .colorSpace = Hdr10},
    {.label = "HDR10 sRGB curve", .colorSpace = Hdr10, .transfer = SrgbCurve},
    {.label = "HDR10 linear blend", .colorSpace = Hdr10, .blend = Linear},
    {.label = "HDR10 color vision", .colorSpace = Hdr10, .colorVision = Corrected},
    {.label = "HDR10 without UI", .colorSpace = Hdr10, .layer = false},
    {.label = "HDR10 without a scene", .colorSpace = Hdr10, .scene = false},
    {.label = "scRGB", .colorSpace = ScRgb},
    {.label = "scRGB linear blend sRGB curve",
     .colorSpace = ScRgb,
     .blend = Linear,
     .transfer = SrgbCurve},
    {.label = "scRGB color vision", .colorSpace = ScRgb, .colorVision = Corrected},
    {.label = "standard range", .colorSpace = Sdr},
    {.label = "standard range color vision", .colorSpace = Sdr, .colorVision = Corrected},
    {.label = "standard range without a scene", .colorSpace = Sdr, .scene = false}};

// UI가 겹치는 수다. 프레임 생성을 쓰는 SDR 창은 UI를 8 bit 층에 쌓은 뒤 합치므로, 백버퍼에 바로
// 그린 것과 반올림만큼 다르다(Docs/Design/Renderer 57.7절). 한 겹은 1, 세 겹은 2까지다. 두 값은 이
// 시험의 색으로 두 길을 모두 계산해 얻은 최대다.
constexpr int32 MostLayers = 3;
constexpr Case StackedCases[] = {{.label = "one 8-bit UI layer", .colorSpace = Sdr},
                                 {.label = "three 8-bit UI layers", .colorSpace = Sdr}};
constexpr int32 StackedLayers[] = {1, MostLayers};
constexpr int32 StackedTolerance[] = {1, 2};

struct Context {
    Allocator& allocator;
    render::ShaderSet& set;
    graphics::Device& device;
    ui::UiHdrComposite& composite;
    const Case& entry;
    const ui::UiHdrOutputSettings& settings;
    Image& scene;
    Image& layer;
    Image& result;
};

double EncodeSrgb(double value) noexcept {
    const double v = math::Abs(value);
    const double encoded = v <= 0.0031308 ? v * 12.92 : 1.055 * pow(v, 1.0 / 2.4) - 0.055;
    return value < 0.0 ? -encoded : encoded;
}

double DecodeSrgb(double value) noexcept {
    const double v = math::Abs(value);
    const double decoded = v <= 0.04045 ? v / 12.92 : pow((v + 0.055) / 1.055, 2.4);
    return value < 0.0 ? -decoded : decoded;
}

double EncodePq(double nits) noexcept {
    const double y = pow(math::Clamp(nits / PqMaxNits, 0.0, 1.0), 0.1593017578125);
    return pow((0.8359375 + 18.8515625 * y) / (1.0 + 18.6875 * y), 78.84375);
}

double Perceptual(double nits) noexcept {
    return pow(math::Clamp(nits / PqMaxNits, 0.0, 1.0), 1.0 / PerceptualGamma);
}

void Convert(render::ColorGamut from, render::ColorGamut to, double (&color)[3]) noexcept {
    const double in[3] = {color[0], color[1], color[2]};
    render::TransformColor(render::ColorSpaceConversion(from, to), in, color);
}

void ApplyColorVision(const Case& entry, double (&color)[3]) noexcept {
    if (!ui::ColorVisionChangesImage(entry.colorVision)) {
        return;
    }

    const ui::ColorVisionMatrix matrix = ui::MakeColorVisionMatrix(entry.colorVision);
    const double signal[3] = {EncodeSrgb(color[0]), EncodeSrgb(color[1]), EncodeSrgb(color[2])};
    for (uint32 row = 0; row < 3; ++row) {
        double value = 0.0;
        for (uint32 column = 0; column < 3; ++column) {
            value += static_cast<double>(matrix.m[row][column]) * signal[column];
        }

        color[row] = DecodeSrgb(value);
    }
}

// 판 하나의 SDR 신호다. 부호화한 값끼리 섞는다.
void ExpectedSdr(const Case& entry, const double (&scene)[3], const double (&ui)[3], double alpha,
                 double (&out)[3]) noexcept {
    for (uint32 channel = 0; channel < 3; ++channel) {
        const double behind = EncodeSrgb(math::Clamp(scene[channel], 0.0, 1.0));
        out[channel] = DecodeSrgb(behind * (1.0 - alpha) + EncodeSrgb(ui[channel]) * alpha);
    }

    ApplyColorVision(entry, out);
    for (double& channel : out) {
        channel = EncodeSrgb(math::Clamp(channel, 0.0, 1.0));
    }
}

// 판 하나의 휘도(nit, Rec.2020)다.
void ExpectedNits(const Case& entry, const ui::UiHdrOutputSettings& settings,
                  const double (&scene)[3], const double (&ui)[3], double alpha,
                  double (&out)[3]) noexcept {
    const double paperWhite = static_cast<double>(settings.paperWhiteNits);
    const double uiWhite = static_cast<double>(settings.uiNits * settings.uiLevel);
    double front[3];
    for (uint32 channel = 0; channel < 3; ++channel) {
        front[channel] =
            (entry.transfer == SrgbCurve ? ui[channel] : pow(EncodeSrgb(ui[channel]), 2.4)) *
            uiWhite;
        out[channel] = scene[channel] * paperWhite;
    }

    Convert(render::ColorGamut::Srgb, render::ColorGamut::Rec2020, front);
    Convert(render::ColorGamut::Srgb, render::ColorGamut::Rec2020, out);
    if (alpha > 0.0) {
        double luminance = 0.0;
        for (uint32 channel = 0; channel < 3; ++channel) {
            luminance += Rec2020Luminance[channel] * math::Max(out[channel], 0.0);
        }

        const double pressed = 1.0 + (1.0 / (luminance / uiWhite + 1.0) - 1.0) * alpha;
        for (uint32 channel = 0; channel < 3; ++channel) {
            if (alpha >= 1.0) {
                out[channel] = front[channel];
            } else if (entry.blend == Linear) {
                out[channel] =
                    math::Max(out[channel], 0.0) * pressed * (1.0 - alpha) + front[channel] * alpha;
            } else {
                const double mixed =
                    Perceptual(out[channel]) * (1.0 - alpha) + Perceptual(front[channel]) * alpha;
                out[channel] = pow(mixed, PerceptualGamma) * PqMaxNits;
            }
        }
    }

    if (ui::ColorVisionChangesImage(entry.colorVision)) {
        Convert(render::ColorGamut::Rec2020, render::ColorGamut::Srgb, out);
        for (double& channel : out) {
            channel /= paperWhite;
        }

        ApplyColorVision(entry, out);
        for (double& channel : out) {
            channel *= paperWhite;
        }

        Convert(render::ColorGamut::Srgb, render::ColorGamut::Rec2020, out);
    }
}

// 화면 값과 참조의 오차를 허용 오차로 나눈 값이다.
double RelativeError(graphics::SwapChainColorSpace colorSpace, double shown,
                     double expected) noexcept {
    if (colorSpace == Sdr) {
        return math::Abs(shown - expected) / SdrTolerance;
    }

    if (colorSpace == Hdr10) {
        return math::Abs(shown - EncodePq(expected)) / PqTolerance;
    }

    if (shown < 0.0 || expected < 0.0) {
        return math::Abs(shown - expected) / ScRgbNegativeTolerance;
    }

    return math::Abs(EncodePq(shown * ScRgbWhiteNits) - EncodePq(expected * ScRgbWhiteNits)) /
           ScRgbTolerance;
}

void Compare(const Context& context) noexcept {
    const Case& entry = context.entry;
    double worst = 0.0;
    for (int32 y = 0; y < GridSize.y; ++y) {
        for (int32 x = 0; x < GridSize.x; ++x) {
            const double (&scene)[3] = SceneColors[entry.scene ? x : 0];
            const double (&ui)[3] = UiColors[y / AlphaCount];
            const double alpha = entry.layer ? Alphas[y % AlphaCount] : 0.0;
            double expected[3];
            if (entry.colorSpace == Sdr) {
                ExpectedSdr(entry, scene, ui, alpha, expected);
            } else {
                ExpectedNits(entry, context.settings, scene, ui, alpha, expected);
            }

            if (entry.colorSpace == ScRgb) {
                Convert(render::ColorGamut::Rec2020, render::ColorGamut::Srgb, expected);
                for (double& channel : expected) {
                    channel /= ScRgbWhiteNits;
                }
            }

            for (uint32 channel = 0; channel < 3; ++channel) {
                const double shown = static_cast<double>(context.result.At(x, y, channel));
                const double error = RelativeError(entry.colorSpace, shown, expected[channel]);
                if (!(error <= worst)) {
                    worst = error;
                    if (error > 1.0) {
                        printf("    scene %d, UI row %d, channel %u: %.5f, expected %.5f\n", x, y,
                               channel, shown, expected[channel]);
                    }
                }
            }
        }
    }

    Check(worst <= 1.0, "every color patch matches the CPU reference");
}

bool AddPasses(void* user, render::RenderGraph& graph, render::PipelineCache&,
               post_test::Captures& captures) noexcept {
    Context& context = *static_cast<Context*>(user);
    const Case& entry = context.entry;
    ui::UiHdrCompositeInputs inputs;
    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(GridSize.x);
    desc.height = static_cast<uint32>(GridSize.y);
    // SDR은 부호화한 값을 담는 대상으로 본다. sRGB view는 하드웨어가 같은 일을 한다.
    desc.format = entry.colorSpace == Sdr ? graphics::PixelFormat::RGBA8Unorm
                                          : graphics::SwapChainFormat(entry.colorSpace);
    desc.usage = graphics::TextureUsage::RenderTarget;
    auto target = graph.CreateTexture(desc, "HdrCompositeTestTarget");
    if (!target ||
        (entry.scene && !post_test::Upload(graph, context.allocator, context.scene,
                                           "HdrCompositeTestScene", inputs.scene)) ||
        (entry.layer && !post_test::Upload(graph, context.allocator, context.layer,
                                           "HdrCompositeTestLayer", inputs.ui))) {
        return false;
    }

    inputs.target = target.Value();
    inputs.format = desc.format;
    inputs.width = desc.width;
    inputs.height = desc.height;
    inputs.colorSpace = entry.colorSpace;
    inputs.settings = context.settings;
    inputs.colorVision = entry.colorVision;
    if (!context.composite.AddPass(graph, context.device, context.set, inputs)) {
        return false;
    }

    switch (entry.colorSpace) {
    case Sdr:
        return captures.AddLdr(target.Value(), context.result, GridSize);
    case Hdr10:
        return captures.AddRgb10(target.Value(), context.result, GridSize);
    case ScRgb:
        break;
    }

    return captures.Add(target.Value(), context.result, GridSize, true);
}

bool BuildLayers(Image& scene, Image& layer) noexcept {
    if (!scene.Resize(GridSize, true) || !layer.Resize(GridSize, true)) {
        return false;
    }

    for (int32 y = 0; y < GridSize.y; ++y) {
        for (int32 x = 0; x < GridSize.x; ++x) {
            const double alpha = Alphas[y % AlphaCount];
            for (uint32 channel = 0; channel < 3; ++channel) {
                scene.Set(x, y, channel, static_cast<float>(SceneColors[x][channel]));
                layer.Set(
                    x, y, channel,
                    static_cast<float>(EncodeSrgb(UiColors[y / AlphaCount][channel]) * alpha));
            }

            scene.Set(x, y, 3, 1.0f);
            layer.Set(x, y, 3, static_cast<float>(alpha));
        }
    }

    return true;
}

// 0–1로 자르고 8 bit로 반올림한 값이다(UNORM 렌더 타깃의 저장).
double StoreUnorm(double value) noexcept {
    return floor(math::Clamp(value, 0.0, 1.0) * 255.0 + 0.5) / 255.0;
}

// 줄 row의 index번째 UI 겹이다. 줄마다 겹의 색과 알파가 다르게 섞인다.
void StackedLayer(int32 row, int32 index, double (&encoded)[3], double& alpha) noexcept {
    constexpr int32 Steps[MostLayers] = {1, 5, 7};
    constexpr int32 Starts[MostLayers] = {0, 3, 6};
    const int32 patch = (row * Steps[index] + Starts[index]) % GridSize.y;
    alpha = Alphas[patch % AlphaCount];
    for (uint32 channel = 0; channel < 3; ++channel) {
        encoded[channel] = EncodeSrgb(UiColors[patch / AlphaCount][channel]);
    }
}

// UI count겹을 8 bit 층에 차례로 섞은 것이다(앞에 곱한 알파).
void BuildStackedLayer(int32 count, Image& layer) noexcept {
    for (int32 y = 0; y < GridSize.y; ++y) {
        double stored[4] = {};
        for (int32 index = 0; index < count; ++index) {
            double color[3];
            double alpha = 0.0;
            StackedLayer(y, index, color, alpha);
            for (uint32 channel = 0; channel < 3; ++channel) {
                stored[channel] =
                    StoreUnorm(color[channel] * alpha + stored[channel] * (1.0 - alpha));
            }

            stored[3] = StoreUnorm(alpha + stored[3] * (1.0 - alpha));
        }

        for (int32 x = 0; x < GridSize.x; ++x) {
            for (uint32 channel = 0; channel < 4; ++channel) {
                layer.Set(x, y, channel, static_cast<float>(stored[channel]));
            }
        }
    }
}

// 합친 그림을 같은 UI count겹을 8 bit 백버퍼에 바로 그린 것과 견준다.
void CompareWithDirectDrawing(int32 count, int32 tolerance, const Image& result) noexcept {
    int32 worst = 0;
    for (int32 y = 0; y < GridSize.y; ++y) {
        for (int32 x = 0; x < GridSize.x; ++x) {
            for (uint32 channel = 0; channel < 3; ++channel) {
                double direct =
                    StoreUnorm(EncodeSrgb(math::Clamp(SceneColors[x][channel], 0.0, 1.0)));
                for (int32 index = 0; index < count; ++index) {
                    double color[3];
                    double alpha = 0.0;
                    StackedLayer(y, index, color, alpha);
                    direct = StoreUnorm(color[channel] * alpha + direct * (1.0 - alpha));
                }

                const double shown = static_cast<double>(result.At(x, y, channel));
                const int32 steps = static_cast<int32>(math::Abs(shown - direct) * 255.0 + 0.5);
                if (steps > worst) {
                    worst = steps;
                    if (steps > tolerance) {
                        printf("    scene %d, UI row %d, channel %u: %.5f, drawn directly %.5f\n",
                               x, y, channel, shown, direct);
                    }
                }
            }
        }
    }

    Check(worst <= tolerance, "the 8-bit UI layer matches UI drawn straight into the window");
}

} // namespace

uint32 RunHdrCompositeChecks(const char* name, graphics::Device& device,
                             Allocator& allocator) noexcept {
    failures = 0;
    backendName = name;
    caseName = "open";
    render::ShaderSet* set = shaders::ActiveSet();
    Image scene(allocator);
    Image layer(allocator);
    if (set == nullptr || !BuildLayers(scene, layer)) {
        Check(false, "the active engine shader set is ready and the layers fit in memory");
        return failures;
    }

    ui::UiHdrOutputSettings settings;
    settings.enabled = true;
    settings.paperWhiteNits = 250.0f;
    settings.uiNits = 160.0f;
    settings.uiLevel = 1.25f;
    const uint64 validationBefore = device.ValidationErrorCount();
    ui::UiHdrComposite composite;
    for (const Case& entry : Cases) {
        caseName = entry.label;
        settings.blend = entry.blend;
        settings.transfer = entry.transfer;
        Image result(allocator);
        Context context{allocator, *set, device, composite, entry, settings, scene, layer, result};
        post_test::Captures captures;
        if (post_test::RunGraph(device, allocator, &AddPasses, &context, captures, &Check)) {
            Compare(context);
        }
    }

    for (usize index = 0; index < sizeof(StackedCases) / sizeof(StackedCases[0]); ++index) {
        const Case& entry = StackedCases[index];
        caseName = entry.label;
        settings.blend = entry.blend;
        settings.transfer = entry.transfer;
        BuildStackedLayer(StackedLayers[index], layer);
        Image result(allocator);
        Context context{allocator, *set, device, composite, entry, settings, scene, layer, result};
        post_test::Captures captures;
        if (post_test::RunGraph(device, allocator, &AddPasses, &context, captures, &Check)) {
            CompareWithDirectDrawing(StackedLayers[index], StackedTolerance[index], result);
        }
    }

    caseName = "end";
    composite.Retire(device);
    Check(device.WaitIdle().IsOk(), "the device idles after the HDR composite test");
    Check(device.ValidationErrorCount() == validationBefore,
          "the HDR composite test leaves no validation errors");
    printf("  [%s] %s HDR composite\n", failures == 0 ? "PASS" : "FAIL", name);
    return failures;
}

} // namespace sandbox

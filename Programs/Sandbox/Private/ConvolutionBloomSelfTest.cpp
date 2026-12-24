#include "ConvolutionBloomSelfTest.h"

#include "PostTestImages.h"
#include "SandboxShaders.h"
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Renderer/PostChainGpu.h>
#include <Renderer/PostConvolutionBloom.h>
#include <Renderer/PostConvolutionBloomGpu.h>
#include <Renderer/RendererGpu.h>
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
        printf("  [FAIL] %s convolution bloom (%s): %s\n", backendName, caseName, what);
    }
}

// 8 bit 표본 가중, half 커널과 float FFT의 오차다(가장 밝은 bloom에 대한 비율).
constexpr double BloomTolerance = 0.012;
constexpr double EnergyTolerance = 0.004;
constexpr double ApplyTolerance = 0.004;
// 표시 색(8 bit)의 허용 차이다.
constexpr double DisplayTolerance = 2.5 / 255.0;
constexpr double LuminanceWeights[3] = {0.2126, 0.7152, 0.0722};
// 줄이는 표본 넷이 네 texel의 가운데에서 떨어진 거리다(셰이더와 같다).
constexpr double DownsampleOffset = 0.7;
// 장면 사각형 밖의 값이다. 읽으면 bloom에 드러난다.
constexpr float OutsideValue = 512.0f;

struct Case {
    const char* label;
    IntVec2 renderSize;
    IntVec2 rectMin;
    // 저작한 커널의 크기와 가장 밝은 texel이다. 크기가 0이면 내장 커널이다.
    IntVec2 kernelSize;
    IntVec2 kernelCenter;
    float size;
    float screenPercentage;
    float dispersion;
};

constexpr Case Cases[] = {
    {"landscape, kernel texels on pixels", {40, 24}, {0, 0}, {16, 16}, {8, 8}, 0.4f, 100.0f, 1.0f},
    {"portrait, off-center kernel", {22, 38}, {0, 0}, {24, 24}, {5, 17}, 0.55f, 100.0f, 0.75f},
    {"odd size and rectangle, full-size kernel",
     {37, 29},
     {3, 5},
     {30, 26},
     {19, 9},
     1.0f,
     100.0f,
     1.0f},
    {"minified kernel", {40, 24}, {0, 0}, {48, 48}, {22, 27}, 0.3f, 100.0f, 0.5f},
    {"built-in kernel", {44, 28}, {0, 0}, {0, 0}, {0, 0}, 1.0f, 100.0f, 1.0f},
    {"half resolution", {64, 48}, {0, 0}, {20, 20}, {9, 11}, 0.5f, 50.0f, 1.0f},
    {"scatter only", {40, 24}, {0, 0}, {16, 16}, {8, 8}, 0.4f, 100.0f, 64.0f}};

struct Images {
    explicit Images(Allocator& allocator) noexcept
        : scene(allocator), kernel(allocator), source(allocator), bloom(allocator),
          repeated(allocator), center(allocator), scatter(allocator), apply(allocator),
          display(allocator), composed(allocator), reference(allocator), clipped(allocator),
          shape(allocator), smaller(allocator), expected(allocator) {
    }

    Image scene;
    Image kernel;
    // 합성곱이 읽은 그림(절반 해상도면 사슬의 1/2 단)이다.
    Image source;
    Image bloom;
    // 준비한 커널을 다시 쓴 bloom이다.
    Image repeated;
    Image center;
    Image scatter;
    Image apply;
    Image display;
    // 배율과 bloom을 CPU로 더한 장면과 그것을 그린 결과다.
    Image composed;
    Image reference;
    // CPU 참조의 중간 값이다.
    Image clipped;
    Image shape;
    Image smaller;
    Image expected;
};

struct Context {
    Allocator& allocator;
    render::ShaderSet& set;
    const render::ConvolutionBloomShaders& opened;
    const Case& entry;
    const render::PostSettings& settings;
    render::ConvolutionBloomPlan plan;
    Images& images;
    bool referencePass = false;
    // 그래프 실행이 자원 지도를 읽으므로 실행이 끝날 때까지 여기 둔다.
    render::PostChainShaders chain{};
};

IntVec2 SceneExtent(const Case& entry) noexcept {
    return IntVec2(entry.renderSize.x + entry.rectMin.x * 2, entry.renderSize.y + entry.rectMin.y);
}

// 어두운 바탕에 pre-filter 문턱을 넘는 점 넷이 있는 장면이다.
bool BuildScene(const Case& entry, Image& scene) noexcept {
    const IntVec2 extent = SceneExtent(entry);
    if (!scene.Resize(extent, true)) {
        return false;
    }

    const IntVec2 size = entry.renderSize;
    const IntVec2 lights[] = {{2, 3}, {size.x - 1, size.y - 2}, {size.x / 2, size.y / 3}, {0, 0}};
    for (int32 y = 0; y < extent.y; ++y) {
        for (int32 x = 0; x < extent.x; ++x) {
            const IntVec2 local(x - entry.rectMin.x, y - entry.rectMin.y);
            const bool inside =
                local.x >= 0 && local.y >= 0 && local.x < size.x && local.y < size.y;
            float color[3] = {OutsideValue, OutsideValue, OutsideValue};
            if (inside) {
                color[0] = static_cast<float>((local.x * 5 + local.y * 3) % 16) * 0.0625f;
                color[1] = static_cast<float>((local.x * 3 + local.y * 7) % 8) * 0.0625f;
                color[2] = static_cast<float>((local.x + local.y) % 4) * 0.125f;
                for (uint32 light = 0; light < 4; ++light) {
                    if (local == lights[light]) {
                        color[light % 3] = 16.0f;
                        color[(light + 1) % 3] = 6.0f + static_cast<float>(light) * 4.0f;
                    }
                }
            }

            for (uint32 channel = 0; channel < 3; ++channel) {
                scene.Set(x, y, channel, color[channel]);
            }

            scene.Set(x, y, 3, 1.0f);
        }
    }

    return true;
}

bool BuildAuthoredKernel(const Case& entry, Image& kernel) noexcept {
    if (!kernel.Resize(entry.kernelSize, true)) {
        return false;
    }

    // 채널마다 넓이와 세기가 다른 완만한 봉우리에 가운데 점을 더한다.
    constexpr double Widths[3] = {0.02, 0.035, 0.06};
    constexpr double Strengths[3] = {1.0, 0.75, 0.5};
    constexpr float Peaks[3] = {40.0f, 32.0f, 12.0f};
    for (int32 y = 0; y < entry.kernelSize.y; ++y) {
        for (int32 x = 0; x < entry.kernelSize.x; ++x) {
            const double dx = x - entry.kernelCenter.x;
            const double dy = y - entry.kernelCenter.y;
            const bool middle = x == entry.kernelCenter.x && y == entry.kernelCenter.y;
            for (uint32 channel = 0; channel < 3; ++channel) {
                const double value =
                    Strengths[channel] *
                    platform::PlatformMath::Exp(-(dx * dx + dy * dy * 1.5) * Widths[channel]);
                const float half = platform::PlatformMath::HalfToFloat(
                    platform::PlatformMath::FloatToHalf(static_cast<float>(value)));
                kernel.Set(x, y, channel, middle ? Peaks[channel] : half);
            }

            kernel.Set(x, y, 3, 1.0f);
        }
    }

    return true;
}

bool BuildBuiltinKernel(Allocator& allocator, Image& kernel) noexcept {
    Array<uint16> halves(allocator);
    if (!halves.TryResize(render::BuiltinBloomKernelValues) ||
        !kernel.Resize(IntVec2(render::BuiltinBloomKernelSize, render::BuiltinBloomKernelSize),
                       true) ||
        !render::MakeBuiltinBloomKernel(halves.View())) {
        return false;
    }

    usize offset = 0;
    for (int32 y = 0; y < render::BuiltinBloomKernelSize; ++y) {
        for (int32 x = 0; x < render::BuiltinBloomKernelSize; ++x) {
            for (uint32 channel = 0; channel < 4; ++channel) {
                kernel.Set(x, y, channel, platform::PlatformMath::HalfToFloat(halves[offset]));
                ++offset;
            }
        }
    }

    return true;
}

render::PostSettings CaseSettings(const Case& entry) noexcept {
    render::PostSettings settings;
    settings.exposureMethod = render::AutoExposureMethod::Manual;
    settings.applyPhysicalCameraExposure = false;
    settings.quantizationDither = false;
    settings.antiAliasing = render::AntiAliasingMethod::Fxaa;
    settings.vignetteIntensity = 0.0f;
    settings.bloomIntensity = 0.5f;
    settings.bloomMethod = render::BloomMethod::Convolution;
    settings.convolutionBloom.intensity = 1.25f;
    settings.convolutionBloom.scatterDispersion = entry.dispersion;
    settings.convolutionBloom.size = entry.size;
    return settings;
}

render::GraphTexture CreateDisplay(render::RenderGraph& graph, IntVec2 size,
                                   const char* name) noexcept {
    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(size.x);
    desc.height = static_cast<uint32>(size.y);
    desc.format = render::RendererDisplayFormat;
    desc.usage = graphics::TextureUsage::RenderTarget;
    auto texture = graph.CreateTexture(desc, name);
    return texture ? texture.Value() : render::GraphTexture{};
}

bool AddPasses(void* user, render::RenderGraph& graph, render::PipelineCache& cache,
               post_test::Captures& captures) noexcept {
    Context& context = *static_cast<Context*>(user);
    Images& images = context.images;
    const IntVec2 renderSize = context.entry.renderSize;
    render::PostChainShaders& post = context.chain;
    render::PostChainInputs inputs;
    inputs.sceneColorExtent = SceneExtent(context.entry);
    inputs.viewRectMin = context.entry.rectMin;
    inputs.renderSize = renderSize;
    inputs.outputSize = renderSize;
    inputs.settings = &context.settings;
    inputs.outputTexture = CreateDisplay(graph, renderSize, "ConvolutionBloomTestDisplay");
    inputs.applyLocalExposureToBloom = false;
    const Image& scene = context.referencePass ? images.composed : images.scene;
    if (!post_test::Upload(graph, context.allocator, scene, "ConvolutionBloomTestScene",
                           inputs.sceneColor) ||
        !render::OpenPostChain(context.allocator, context.set, cache, post)) {
        return false;
    }

    render::PostConvolutionBloomInputs bloom;
    if (!context.referencePass) {
        bloom.shaders = &context.opened;
        bloom.shaderSet = &context.set;
        bloom.plan = context.plan;
        if (context.entry.kernelSize.x > 0) {
            bloom.kernel.size = context.entry.kernelSize;
            if (!post_test::Upload(graph, context.allocator, images.kernel,
                                   "ConvolutionBloomTestKernel", bloom.kernel.texture)) {
                return false;
            }
        }

        inputs.convolutionBloom = &bloom;
    }

    auto chain = render::AddPostChainPasses(graph, cache, post, inputs);
    if (!chain) {
        return false;
    }

    const render::PostChainOutputs& outputs = chain.Value();
    if (context.referencePass) {
        return captures.AddLdr(outputs.tonemapLdr, images.reference, renderSize);
    }

    // 준비한 커널을 그대로 주면 커널 pass 없이 같은 bloom이다.
    bloom.prepared = outputs.bloomKernel;
    inputs.outputTexture = CreateDisplay(graph, renderSize, "ConvolutionBloomTestRepeated");
    auto repeated = render::AddPostChainPasses(graph, cache, post, inputs);
    if (!repeated) {
        return false;
    }

    const IntVec2 one(1, 1);
    const IntVec2 imageSize = context.plan.imageSize;
    const bool half = context.plan.sourceExponent != 0;
    return captures.Add(outputs.bloom, images.bloom, outputs.bloomSize, true) &&
           captures.Add(repeated.Value().bloom, images.repeated, outputs.bloomSize, true) &&
           captures.AddFloat(outputs.bloomKernel.centerEnergy, images.center, one) &&
           captures.AddFloat(outputs.bloomKernel.scatterEnergy, images.scatter, one) &&
           captures.AddFloat(outputs.bloomApply, images.apply, IntVec2(2, 1)) &&
           captures.AddLdr(outputs.tonemapLdr, images.display, renderSize) &&
           (!half || captures.Add(outputs.halfResSceneColor, images.source, imageSize, true));
}

int32 WrapIndex(int32 index, int32 size) noexcept {
    const int32 wrapped = index % size;
    return wrapped < 0 ? wrapped + size : wrapped;
}

// u, v(UV) 자리의 bilinear 표본이다. wrap이 거짓이면 가장자리로 자른다.
double Sample(const Image& image, double u, double v, uint32 channel, bool wrap) noexcept {
    const IntVec2 size = image.Size();
    const double px = u * size.x - 0.5;
    const double py = v * size.y - 0.5;
    const double bx = math::Floor(px);
    const double by = math::Floor(py);
    const auto place = [wrap](double base, int32 step, int32 extent) noexcept {
        const int32 index = static_cast<int32>(base) + step;
        return wrap ? WrapIndex(index, extent) : math::Clamp(index, 0, extent - 1);
    };
    const int32 x0 = place(bx, 0, size.x);
    const int32 x1 = place(bx, 1, size.x);
    const int32 y0 = place(by, 0, size.y);
    const int32 y1 = place(by, 1, size.y);
    const double top = math::Lerp(static_cast<double>(image.At(x0, y0, channel)),
                                  static_cast<double>(image.At(x1, y0, channel)), px - bx);
    const double bottom = math::Lerp(static_cast<double>(image.At(x0, y1, channel)),
                                     static_cast<double>(image.At(x1, y1, channel)), px - bx);
    return math::Lerp(top, bottom, py - by);
}

double Luminance(const float* texel) noexcept {
    return texel[0] * LuminanceWeights[0] + texel[1] * LuminanceWeights[1] +
           texel[2] * LuminanceWeights[2];
}

struct KernelReference {
    IntVec2 brightest;
    double limit = 0.0;
    double center[3] = {};
    double scatter[3] = {};
};

// 커널의 가운데·상한·에너지다(51.8.11절 커널 준비 1–3).
KernelReference SurveyReference(const Image& kernel, double diameter) noexcept {
    KernelReference result;
    const IntVec2 size = kernel.Size();
    double strongest = -1.0;
    for (int32 y = 0; y < size.y; ++y) {
        for (int32 x = 0; x < size.x; ++x) {
            const double luminance = Luminance(kernel.Texel(x, y));
            if (luminance > strongest) {
                strongest = luminance;
                result.brightest = IntVec2(x, y);
            }
        }
    }

    const int32 reach = static_cast<int32>(math::Ceil(diameter)) + 5;
    const auto texel = [&](int32 x, int32 y) noexcept {
        return kernel.Texel(WrapIndex(result.brightest.x + x, size.x),
                            WrapIndex(result.brightest.y + y, size.y));
    };
    for (int32 y = -reach; y <= reach; ++y) {
        for (int32 x = -reach; x <= reach; ++x) {
            const double distance = math::Max(math::Abs(x), math::Abs(y));
            const double inner = math::Clamp(diameter + 1.0 - distance, 0.0, 1.0);
            const double outer = math::Clamp(diameter + 4.0 - distance, 0.0, 1.0);
            const float* const color = texel(x, y);
            const double value = math::Max(color[0], math::Max(color[1], color[2]));
            result.limit = math::Max(result.limit, value * (1.0 - inner) * outer);
        }
    }

    for (int32 y = -reach; y <= reach; ++y) {
        for (int32 x = -reach; x <= reach; ++x) {
            const double distance = math::Max(math::Abs(x), math::Abs(y));
            const double inside = math::Clamp(diameter * 0.5 + 0.5 - distance, 0.0, 1.0);
            for (uint32 channel = 0; channel < 3; ++channel) {
                const double value = static_cast<double>(texel(x, y)[channel]);
                result.center[channel] += math::Max(value - result.limit, 0.0) * inside;
            }
        }
    }

    for (int32 y = 0; y < size.y; ++y) {
        for (int32 x = 0; x < size.x; ++x) {
            for (uint32 channel = 0; channel < 3; ++channel) {
                result.scatter[channel] +=
                    math::Min(static_cast<double>(kernel.At(x, y, channel)), result.limit);
            }
        }
    }

    return result;
}

// 자르고, 줄이고, 가운데가 원점에 오는 그림(images.shape, 주기 frequencySize)으로 옮긴다(커널 준비
// 4의 앞부분).
bool BuildShape(const Context& context, const render::BloomKernelSurvey& survey,
                const KernelReference& kernel) noexcept {
    Images& images = context.images;
    const IntVec2 full = images.kernel.Size();
    if (!images.clipped.Resize(full, true)) {
        return false;
    }

    for (int32 y = 0; y < full.y; ++y) {
        for (int32 x = 0; x < full.x; ++x) {
            for (uint32 channel = 0; channel < 3; ++channel) {
                images.clipped.Set(
                    x, y, channel,
                    math::Min(images.kernel.At(x, y, channel), static_cast<float>(kernel.limit)));
            }
        }
    }

    Image* input = &images.clipped;
    Image* output = &images.smaller;
    IntVec2 size = full;
    for (uint32 step = 0; step < survey.halvings; ++step) {
        const IntVec2 half(size.x / 2, size.y / 2);
        if (!output->Resize(half, true)) {
            return false;
        }

        for (int32 y = 0; y < half.y; ++y) {
            for (int32 x = 0; x < half.x; ++x) {
                for (uint32 channel = 0; channel < 3; ++channel) {
                    double sum = 0.0;
                    for (uint32 tap = 0; tap < 4; ++tap) {
                        const double u =
                            x * 2.0 + 1.0 + ((tap & 1) != 0 ? DownsampleOffset : -DownsampleOffset);
                        const double v =
                            y * 2.0 + 1.0 + ((tap & 2) != 0 ? DownsampleOffset : -DownsampleOffset);
                        sum += Sample(*input, u / size.x, v / size.y, channel, false);
                    }

                    output->Set(x, y, channel, static_cast<float>(sum * 0.25));
                }
            }
        }

        Image* const swapped = input;
        input = output;
        output = swapped;
        size = half;
    }

    const render::ConvolutionBloomPlan& plan = context.plan;
    if (!images.shape.Resize(plan.frequencySize, true)) {
        return false;
    }

    const double pixels = static_cast<double>(plan.kernelPixels);
    const double centerU = (kernel.brightest.x + 0.5) / full.x;
    const double centerV = (kernel.brightest.y + 0.5) / full.y;
    for (int32 y = 0; y < plan.frequencySize.y; ++y) {
        for (int32 x = 0; x < plan.frequencySize.x; ++x) {
            const double periodU = plan.frequencySize.x / pixels;
            const double periodV = plan.frequencySize.y / pixels;
            double u = x / pixels + centerU;
            double v = y / pixels + centerV;
            u -= math::Floor(u / periodU) * periodU;
            v -= math::Floor(v / periodV) * periodV;
            const bool inside = u < 1.0 && v < 1.0;
            for (uint32 channel = 0; channel < 3; ++channel) {
                images.shape.Set(x, y, channel,
                                 inside ? static_cast<float>(Sample(*input, u, v, channel, true))
                                        : 0.0f);
            }
        }
    }

    return true;
}

// 합성곱의 입력에 pre-filter를 건 값이다.
void FilteredSource(const Context& context, int32 x, int32 y, double (&out)[3]) noexcept {
    const bool half = context.plan.sourceExponent != 0;
    const float* const texel =
        half ? context.images.source.Texel(x, y)
             : context.images.scene.Texel(x + context.entry.rectMin.x, y + context.entry.rectMin.y);
    const render::PostConvolutionBloomSettings& bloom = context.settings.convolutionBloom;
    const double luminance = Luminance(texel);
    double scale = 1.0;
    if (luminance > bloom.preFilterMin) {
        const double boosted = math::Min(
            bloom.preFilterMultiplier * (luminance - bloom.preFilterMin) + bloom.preFilterMin,
            static_cast<double>(bloom.preFilterMax));
        scale = boosted / luminance;
    }

    for (uint32 channel = 0; channel < 3; ++channel) {
        out[channel] = static_cast<double>(texel[channel]) * scale;
    }
}

// 정의대로 더한 순환 합성곱이다(images.expected).
bool BuildExpected(const Context& context, const render::ConvolutionBloomApply& apply) noexcept {
    Images& images = context.images;
    const IntVec2 size = context.plan.imageSize;
    const IntVec2 period = context.plan.frequencySize;
    Array<double> sums(context.allocator);
    const usize count = static_cast<usize>(size.x) * static_cast<usize>(size.y) * 3;
    if (!images.expected.Resize(size, true) || !sums.TryResize(count)) {
        return false;
    }

    for (double& value : sums) {
        value = 0.0;
    }

    double total[3] = {};
    for (int32 y = 0; y < period.y; ++y) {
        for (int32 x = 0; x < period.x; ++x) {
            for (uint32 channel = 0; channel < 3; ++channel) {
                total[channel] += static_cast<double>(images.shape.At(x, y, channel));
            }
        }
    }

    for (int32 sourceY = 0; sourceY < size.y; ++sourceY) {
        for (int32 sourceX = 0; sourceX < size.x; ++sourceX) {
            double color[3];
            FilteredSource(context, sourceX, sourceY, color);
            usize offset = 0;
            for (int32 y = 0; y < size.y; ++y) {
                for (int32 x = 0; x < size.x; ++x) {
                    const float* const weight = images.shape.Texel(
                        WrapIndex(x - sourceX, period.x), WrapIndex(y - sourceY, period.y));
                    for (uint32 channel = 0; channel < 3; ++channel) {
                        sums[offset] += color[channel] * static_cast<double>(weight[channel]);
                        ++offset;
                    }
                }
            }
        }
    }

    usize offset = 0;
    for (int32 y = 0; y < size.y; ++y) {
        for (int32 x = 0; x < size.x; ++x) {
            for (uint32 channel = 0; channel < 3; ++channel) {
                images.expected.Set(x, y, channel,
                                    static_cast<float>(sums[offset] / total[channel] *
                                                       static_cast<double>(apply.bloom[channel])));
                ++offset;
            }
        }
    }

    return true;
}

// 두 그림의 rgb가 가장 밝은 값 × tolerance 안에서 같은지 본다. relative가 거짓이면 tolerance
// 그대로다.
void Compare(const Image& result, const Image& expected, double tolerance, bool relative,
             const char* what) noexcept {
    const IntVec2 size = expected.Size();
    if (!result.Present() || !(result.Size() == size)) {
        Check(false, what);
        return;
    }

    double brightest = 0.0;
    double largest = 0.0;
    IntVec2 worst(0, 0);
    for (int32 y = 0; y < size.y; ++y) {
        for (int32 x = 0; x < size.x; ++x) {
            for (uint32 channel = 0; channel < 3; ++channel) {
                const double wanted = static_cast<double>(expected.At(x, y, channel));
                const double difference =
                    math::Abs(static_cast<double>(result.At(x, y, channel)) - wanted);
                brightest = math::Max(brightest, math::Abs(wanted));
                // NaN도 어긋남이다.
                if (!(difference <= largest)) {
                    largest = difference;
                    worst = IntVec2(x, y);
                }
            }
        }
    }

    const double allowed = relative ? tolerance * brightest : tolerance;
    printf("    %s convolution bloom (%s): %s, largest difference %.6f at (%d, %d), brightest "
           "%.6f\n",
           backendName, caseName, what, largest, worst.x, worst.y, brightest);
    Check(largest <= allowed, what);
}

bool Near(double actual, double expected, double tolerance) noexcept {
    return math::Abs(actual - expected) <= tolerance * math::Max(math::Abs(expected), 1.0);
}

void CompareEnergy(const Context& context, const KernelReference& kernel,
                   const render::ConvolutionBloomApply& apply) noexcept {
    const Images& images = context.images;
    bool energies = true;
    bool scales = true;
    for (uint32 channel = 0; channel < 3; ++channel) {
        energies = energies &&
                   Near(images.center.At(0, 0, channel), kernel.center[channel], EnergyTolerance) &&
                   Near(images.scatter.At(0, 0, channel), kernel.scatter[channel], EnergyTolerance);
        scales = scales &&
                 Near(images.apply.At(0, 0, channel), apply.scene[channel], ApplyTolerance) &&
                 Near(images.apply.At(1, 0, channel), apply.bloom[channel], ApplyTolerance);
    }

    if (!energies || !scales) {
        printf("    center GPU (%g, %g, %g) CPU (%g, %g, %g), scatter GPU (%g, %g, %g) CPU (%g, "
               "%g, %g)\n",
               images.center.At(0, 0, 0), images.center.At(0, 0, 1), images.center.At(0, 0, 2),
               kernel.center[0], kernel.center[1], kernel.center[2], images.scatter.At(0, 0, 0),
               images.scatter.At(0, 0, 1), images.scatter.At(0, 0, 2), kernel.scatter[0],
               kernel.scatter[1], kernel.scatter[2]);
    }

    Check(energies, "the kernel energies match the CPU sums");
    Check(scales, "the scene and bloom scales match the CPU values");
}

// 장면 × 배율 + bloom을 CPU로 만들어 bloom 없이 그리고, 사슬의 결과와 견준다.
void CompareDisplay(graphics::Device& device, const Context& context) noexcept {
    Images& images = context.images;
    if (!images.composed.Resize(images.scene.Size(), true)) {
        Check(false, "the composed scene fits in memory");
        return;
    }

    const IntVec2 size = images.scene.Size();
    const IntVec2 rectMin = context.entry.rectMin;
    for (int32 y = 0; y < size.y; ++y) {
        for (int32 x = 0; x < size.x; ++x) {
            const IntVec2 local(x - rectMin.x, y - rectMin.y);
            const bool inside = local.x >= 0 && local.y >= 0 &&
                                local.x < context.entry.renderSize.x &&
                                local.y < context.entry.renderSize.y;
            for (uint32 channel = 0; channel < 3; ++channel) {
                const float scene = images.scene.At(x, y, channel);
                images.composed.Set(x, y, channel,
                                    inside ? scene * images.apply.At(0, 0, channel) +
                                                 images.bloom.At(local.x, local.y, channel)
                                           : scene);
            }

            images.composed.Set(x, y, 3, 1.0f);
        }
    }

    render::PostSettings plain = context.settings;
    plain.bloomIntensity = 0.0f;
    Context reference{context.allocator,
                      context.set,
                      context.opened,
                      context.entry,
                      plain,
                      context.plan,
                      images,
                      true};
    post_test::Captures captures;
    if (post_test::RunGraph(device, context.allocator, &AddPasses, &reference, captures, &Check)) {
        Compare(images.display, images.reference, DisplayTolerance, false,
                "the tone map adds the bloom to the scaled scene");
    }
}

void RunCase(graphics::Device& device, Allocator& allocator, render::ShaderSet& set,
             const render::ConvolutionBloomShaders& opened, const Case& entry) noexcept {
    caseName = entry.label;
    Images images(allocator);
    const bool authored = entry.kernelSize.x > 0;
    if (!BuildScene(entry, images.scene) ||
        !(authored ? BuildAuthoredKernel(entry, images.kernel)
                   : BuildBuiltinKernel(allocator, images.kernel))) {
        Check(false, "the case fits in memory");
        return;
    }

    const render::PostSettings settings = CaseSettings(entry);
    render::ViewBloomSettings view;
    view.screenPercentage = entry.screenPercentage;
    render::ConvolutionBloomPlan plan;
    if (!render::PlanConvolutionBloom(entry.renderSize, settings, view,
                                      render::ConvolutionBloomMaxLength(device.Caps()), plan)) {
        Check(false, "the convolution bloom is planned");
        return;
    }

    Context context{allocator, set, opened, entry, settings, plan, images};
    {
        post_test::Captures captures;
        if (!post_test::RunGraph(device, allocator, &AddPasses, &context, captures, &Check)) {
            return;
        }
    }

    const render::BloomKernelSurvey survey =
        render::SurveyBloomKernel(images.kernel.Size(), plan.kernelPixels);
    const KernelReference kernel = SurveyReference(images.kernel, survey.diameter);
    float center[3];
    float scatter[3];
    for (uint32 channel = 0; channel < 3; ++channel) {
        center[channel] = static_cast<float>(kernel.center[channel]);
        scatter[channel] = static_cast<float>(kernel.scatter[channel]);
    }

    const render::ConvolutionBloomApply apply = render::ComputeConvolutionBloomApply(
        center, scatter, render::ConvolutionBloomIntensity(settings));
    CompareEnergy(context, kernel, apply);
    if (!BuildShape(context, survey, kernel) || !BuildExpected(context, apply)) {
        Check(false, "the CPU reference fits in memory");
        return;
    }

    Compare(images.bloom, images.expected, BloomTolerance, true,
            "the bloom matches the CPU convolution");
    Compare(images.repeated, images.bloom, 0.0, false, "the prepared kernel draws the same bloom");
    if (plan.imageSize == entry.renderSize) {
        CompareDisplay(device, context);
    }
}

} // namespace

uint32 RunConvolutionBloomChecks(const char* name, graphics::Device& device,
                                 Allocator& allocator) noexcept {
    failures = 0;
    backendName = name;
    caseName = "open";
    render::ShaderSet* set = shaders::ActiveSet();
    if (set == nullptr) {
        Check(false, "the active engine shader set is ready");
        return failures;
    }

    render::ConvolutionBloomShaders opened;
    Check(render::OpenConvolutionBloom(allocator, *set, opened).IsOk() && opened.IsOpen(),
          "the convolution bloom shaders open");
    if (!opened.IsOpen()) {
        return failures;
    }

    const uint64 validationBefore = device.ValidationErrorCount();
    for (const Case& entry : Cases) {
        RunCase(device, allocator, *set, opened, entry);
    }

    caseName = "end";
    Check(device.WaitIdle().IsOk(), "the device idles after the convolution bloom test");
    Check(device.ValidationErrorCount() == validationBefore,
          "the convolution bloom test leaves no validation errors");
    printf("  [%s] %s convolution bloom\n", failures == 0 ? "PASS" : "FAIL", name);
    return failures;
}

} // namespace sandbox

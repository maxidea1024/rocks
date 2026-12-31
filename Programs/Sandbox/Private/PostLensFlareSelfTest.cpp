#include "PostLensFlareSelfTest.h"

#include "PostTestImages.h"
#include "SandboxShaders.h"
#include <Core/Math/MathUtility.h>
#include <Renderer/PostBloom.h>
#include <Renderer/PostChainGpu.h>
#include <Renderer/PostLens.h>
#include <Renderer/PostLensFlareGpu.h>
#include <Renderer/PostLensGpu.h>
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
        printf("  [FAIL] %s lens flare (%s): %s\n", backendName, caseName, what);
    }
}

constexpr IntVec2 RenderSize(160, 96);
constexpr IntVec2 BokehSize(8, 8);
// 8 bit 표본 가중과 half로 더하는 오차다(가장 밝은 값에 대한 비율).
// 대상이 R11G11B10Float라 밝은 값 하나의 간격이 1.2%다. 섞을 때 버림을 하는 장치(WARP)는 한 간격
// 넘게 어둡다.
constexpr double Tolerance = 0.02;
// 화면 전체가 밝으면 한 픽셀에 보케가 수백 겹 쌓여 half 반올림 오차가 커진다.
constexpr double FloodTolerance = 0.06;
// 섞을 때 버림을 하는 장치(WARP)는 겹친 수만큼 어두워진다. 같은 차례로 half에 버리며 더한 CPU
// 계산이 정답보다 13.1% 어둡고 WARP의 결과와 같다.
constexpr double TruncatingFloodTolerance = 0.15;
// 칸으로 묶은 그림과 texel마다 그린 그림의 차이다.
constexpr double GroupingTolerance = 0.05;

struct Case {
    const char* label;
    int32 quality;
    // 보케 폭(%)이다. 사각형 가장자리가 픽셀 중심에 오지 않는 값이다.
    float bokehSize;
    bool authored;
    // bloom 단을 그리는가와 문턱을 쓰는가다.
    bool bloom;
    bool threshold;
    float intensity;
    // 화면 전체를 한 밝기로 채운다. 원판 마스크 때문에 가운데는 문턱을 넘고 구석은 넘지 않는다.
    bool flood = false;
};

constexpr Case Cases[] = {{"high, built-in bokeh", 3, 9.0f, false, true, false, 2.0f},
                          {"medium, authored bokeh, no bloom", 2, 17.0f, true, false, false, 2.0f},
                          {"low, authored bokeh", 1, 37.0f, true, true, false, 2.0f},
                          {"bloom threshold", 3, 9.0f, true, true, true, 2.0f},
                          {"cells of 2", 3, 43.0f, true, true, false, 2.0f},
                          {"cells of 4, built-in bokeh", 3, 61.0f, false, true, false, 2.0f},
                          {"bright everywhere", 3, 43.0f, true, true, false, 2.0f, true},
                          {"off", 3, 9.0f, true, true, false, 0.0f}};

struct Images {
    explicit Images(Allocator& allocator) noexcept
        : scene(allocator), bokeh(allocator), builtin(allocator), source(allocator),
          bloom(allocator), blur(allocator), result(allocator), expected(allocator) {
    }

    Image scene;
    Image bokeh;
    // 내장 보케에서 셰이더가 고른 밉의 값이다.
    Image builtin;
    // 사슬이 읽은 축소 단, lens flare 앞의 bloom, 보케를 그린 그림, 결과다.
    Image source;
    Image bloom;
    Image blur;
    Image result;
    Image expected;
};

struct Context {
    Allocator& allocator;
    render::ShaderSet& set;
    const render::PostLensShaders& opened;
    const Case& entry;
    const render::PostSettings& settings;
    Images& images;
    bool flares = false;
    // 그래프 실행이 자원 지도를 읽으므로 실행이 끝날 때까지 여기 둔다.
    render::PostChainShaders chain{};
};

// 어두운 바탕에 크기와 색이 다른 밝은 점 넷이다. 하나는 화면 모서리에 있다. flood면 한 색이다.
bool BuildImages(Images& out, bool flood) noexcept {
    if (!out.scene.Resize(RenderSize, true) || !out.bokeh.Resize(BokehSize, true)) {
        return false;
    }

    struct Spot {
        int32 x;
        int32 y;
        int32 size;
        float color[3];
    };

    constexpr Spot Spots[] = {{40, 24, 8, {64.0f, 32.0f, 8.0f}},
                              {112, 56, 8, {16.0f, 64.0f, 128.0f}},
                              {72, 40, 16, {96.0f, 96.0f, 64.0f}},
                              {0, 0, 8, {128.0f, 16.0f, 16.0f}}};
    for (int32 y = 0; y < RenderSize.y; ++y) {
        for (int32 x = 0; x < RenderSize.x; ++x) {
            float color[4] = {0.25f, 0.125f, 0.5f, 1.0f};
            if (flood) {
                color[0] = 24.0f;
                color[1] = 16.0f;
                color[2] = 8.0f;
            }

            for (const Spot& spot : Spots) {
                if (!flood && x >= spot.x && y >= spot.y && x < spot.x + spot.size &&
                    y < spot.y + spot.size) {
                    color[0] = spot.color[0];
                    color[1] = spot.color[1];
                    color[2] = spot.color[2];
                }
            }

            for (uint32 channel = 0; channel < 4; ++channel) {
                out.scene.Set(x, y, channel, color[channel]);
            }
        }
    }

    // 위아래와 좌우가 다른 모양이다.
    for (int32 y = 0; y < BokehSize.y; ++y) {
        for (int32 x = 0; x < BokehSize.x; ++x) {
            out.bokeh.Set(x, y, 0, static_cast<float>(1 + x) * 0.125f);
            out.bokeh.Set(x, y, 1, static_cast<float>(1 + y) * 0.125f);
            out.bokeh.Set(x, y, 2, static_cast<float>(16 - x - y) * 0.0625f);
            out.bokeh.Set(x, y, 3, 1.0f);
        }
    }

    return true;
}

bool BuildBuiltinBokeh(Images& out, uint32 mip) noexcept {
    static uint8 pixels[render::BuiltinBokehBytes];
    const int32 side = render::BuiltinBokehSize >> mip;
    if (!render::MakeBuiltinLensFlareBokeh(Span<uint8>(pixels, sizeof(pixels))) ||
        !out.builtin.Resize(IntVec2(side, side), true)) {
        return false;
    }

    usize offset = 0;
    for (uint32 before = 0; before < mip; ++before) {
        const usize extent = static_cast<usize>(render::BuiltinBokehSize) >> before;
        offset += extent * extent * 4;
    }

    for (int32 y = 0; y < side; ++y) {
        for (int32 x = 0; x < side; ++x) {
            for (uint32 channel = 0; channel < 4; ++channel) {
                out.builtin.Set(x, y, channel, static_cast<float>(pixels[offset]) / 255.0f);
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
    settings.antiAliasing = render::AntiAliasingMethod::None;
    settings.vignetteIntensity = 0.0f;
    settings.bloomIntensity = 0.5f;
    settings.bloomThreshold = entry.threshold ? 1.0f : render::PostBloomThresholdOff;
    if (!entry.bloom) {
        for (float& size : settings.bloomSizes) {
            size = 0.0f;
        }
    }

    render::PostLensSettings& lens = settings.lens;
    lens.lensFlareIntensity = entry.intensity;
    lens.lensFlareTint[1] = 0.5f;
    lens.lensFlareBokehSize = entry.bokehSize;
    lens.lensFlareThreshold = 24.0f;
    // 가운데 점이라 그리지 않는 상이다.
    lens.lensFlareTints[3].position = 0.5f;
    return settings;
}

bool AddPasses(void* user, render::RenderGraph& graph, render::PipelineCache& cache,
               post_test::Captures& captures) noexcept {
    Context& context = *static_cast<Context*>(user);
    Images& images = context.images;
    render::PostChainShaders& post = context.chain;
    render::PostChainInputs inputs;
    inputs.sceneColorExtent = RenderSize;
    inputs.renderSize = RenderSize;
    inputs.outputSize = RenderSize;
    inputs.settings = &context.settings;
    inputs.applyLocalExposureToBloom = false;
    graphics::TextureDesc display;
    display.width = static_cast<uint32>(RenderSize.x);
    display.height = static_cast<uint32>(RenderSize.y);
    display.format = render::RendererDisplayFormat;
    display.usage = graphics::TextureUsage::RenderTarget;
    auto output = graph.CreateTexture(display, "LensFlareTestDisplay");
    render::PostLensInputs lens;
    lens.shaders = &context.opened;
    lens.shaderSet = &context.set;
    lens.settings.lensFlareQuality = context.entry.quality;
    lens.lensFlareBokeh.size = BokehSize;
    if (!output ||
        !post_test::Upload(graph, context.allocator, images.scene, "LensFlareTestScene",
                           inputs.sceneColor) ||
        !render::OpenPostChain(context.allocator, context.set, cache, post) ||
        (context.entry.authored &&
         !post_test::Upload(graph, context.allocator, images.bokeh, "LensFlareTestBokeh",
                            lens.lensFlareBokeh.texture))) {
        return false;
    }

    inputs.outputTexture = output.Value();
    inputs.lens = &lens;
    auto chain = render::AddPostChainPasses(graph, cache, post, inputs);
    if (!chain) {
        return false;
    }

    const render::PostChainOutputs& outputs = chain.Value();
    context.flares = !outputs.lensFlareBlur.IsNull();
    if (!context.flares) {
        return captures.Add(outputs.bloom, images.bloom, outputs.bloomSize, true);
    }

    IntVec2 sizes[render::PostSceneChainStageCount];
    render::PostSceneChainSizes(inputs.viewRectMin, inputs.renderSize, sizes);
    const uint32 stage = render::LensFlareSourceStage(context.entry.quality);
    // 문턱이 있으면 bloom 전용 사슬의 첫 단(setup)을 읽는다.
    const render::GraphTexture source =
        context.entry.threshold ? outputs.bloomSetup : outputs.sceneChain[stage];
    return captures.Add(source, images.source, sizes[stage], true) &&
           captures.Add(outputs.lensFlareBlur, images.blur, sizes[stage], true) &&
           captures.Add(outputs.bloomBeforeLensFlare, images.bloom, outputs.bloomSize, true) &&
           captures.Add(outputs.bloom, images.result, outputs.bloomSize, true);
}

// clamp bilinear 표본이다.
double Sample(const Image& image, double u, double v, uint32 channel) noexcept {
    const IntVec2 size = image.Size();
    const double px = math::Clamp(u * size.x - 0.5, 0.0, size.x - 1.0);
    const double py = math::Clamp(v * size.y - 0.5, 0.0, size.y - 1.0);
    const int32 x0 = static_cast<int32>(px);
    const int32 y0 = static_cast<int32>(py);
    const int32 x1 = math::Min(x0 + 1, size.x - 1);
    const int32 y1 = math::Min(y0 + 1, size.y - 1);
    const double top = math::Lerp(static_cast<double>(image.At(x0, y0, channel)),
                                  static_cast<double>(image.At(x1, y0, channel)), px - x0);
    const double bottom = math::Lerp(static_cast<double>(image.At(x0, y1, channel)),
                                     static_cast<double>(image.At(x1, y1, channel)), px - x0);
    return math::Lerp(top, bottom, py - y0);
}

double DiscMask(double x, double y) noexcept {
    const double inside = math::Clamp(1.0 - x * x - y * y, 0.0, 1.0);
    return inside * inside;
}

bool ClearExpected(Image& expected, IntVec2 size) noexcept {
    if (!expected.Resize(size, true)) {
        return false;
    }

    for (int32 y = 0; y < size.y; ++y) {
        for (int32 x = 0; x < size.x; ++x) {
            for (uint32 channel = 0; channel < 4; ++channel) {
                expected.Set(x, y, channel, 0.0f);
            }
        }
    }

    return true;
}

// 자리 (sourceX, sourceY)(texel)의 보케 하나를 images.expected에 더한다.
void AddBokeh(Image& expected, const Image& bokeh, double kernel, double sourceX, double sourceY,
              const double (&color)[3]) noexcept {
    const IntVec2 size = expected.Size();
    // 화면을 반으로 줄인 자리의 픽셀 좌표다.
    const double left = sourceX * 0.5 + size.x * 0.25 - kernel * 0.5;
    const double top = sourceY * 0.5 + size.y * 0.25 - kernel * 0.5;
    for (int32 row = 0; row < size.y; ++row) {
        for (int32 column = 0; column < size.x; ++column) {
            const double u = (column + 0.5 - left) / kernel;
            const double v = (row + 0.5 - top) / kernel;
            if (u < 0.0 || v < 0.0 || u >= 1.0 || v >= 1.0) {
                continue;
            }

            for (uint32 channel = 0; channel < 3; ++channel) {
                const double added = color[channel] * Sample(bokeh, u, 1.0 - v, channel) * 0.25 /
                                     math::Max(kernel * kernel, 1.0);
                expected.Set(column, row, channel,
                             expected.At(column, row, channel) + static_cast<float>(added));
            }
        }
    }
}

// 축소 단의 texel 모서리를 cellSize 칸으로 묶어 보케를 그린 그림을 images.expected에 만든다. 문턱을
// 넘은 texel 수를 준다.
uint32 DrawBokeh(const Context& context, const Image& bokeh, int32 cellSize) noexcept {
    Images& images = context.images;
    const render::PostLensSettings& lens = context.settings.lens;
    const IntVec2 size = images.source.Size();
    if (!ClearExpected(images.expected, size)) {
        return 0;
    }

    const double kernel = lens.lensFlareBokehSize * 0.01 * size.x;
    uint32 lit = 0;
    for (int32 cellY = 0; cellY < size.y; cellY += cellSize) {
        for (int32 cellX = 0; cellX < size.x; cellX += cellSize) {
            double color[3] = {0.0, 0.0, 0.0};
            double weight = 0.0;
            double weightedX = 0.0;
            double weightedY = 0.0;
            for (int32 y = cellY; y < math::Min(cellY + cellSize, size.y); ++y) {
                for (int32 x = cellX; x < math::Min(cellX + cellSize, size.x); ++x) {
                    const double u = static_cast<double>(x) / size.x;
                    const double v = static_cast<double>(y) / size.y;
                    const double mask = DiscMask(u - 0.5, v - 0.5);
                    double texel[3];
                    double sum = 0.0;
                    for (uint32 channel = 0; channel < 3; ++channel) {
                        texel[channel] = Sample(images.source, u, v, channel) * mask;
                        sum += texel[channel];
                    }

                    if (sum < lens.lensFlareThreshold) {
                        continue;
                    }

                    ++lit;
                    weight += sum;
                    weightedX += x * sum;
                    weightedY += y * sum;
                    for (uint32 channel = 0; channel < 3; ++channel) {
                        color[channel] += texel[channel];
                    }
                }
            }

            if (weight > 0.0) {
                AddBokeh(images.expected, bokeh, kernel, weightedX / weight, weightedY / weight,
                         color);
            }
        }
    }

    return lit;
}

// GPU가 그린 보케 그림으로 상을 만들어 bloom에 더한 결과를 images.expected에 만든다.
bool ComposeFlares(const Context& context) noexcept {
    Images& images = context.images;
    const render::PostSettings& settings = context.settings;
    const render::PostLensSettings& lens = settings.lens;
    const IntVec2 size = images.result.Size();
    if (!ClearExpected(images.expected, size)) {
        return false;
    }

    for (int32 y = 0; y < size.y; ++y) {
        for (int32 x = 0; x < size.x; ++x) {
            const double sx = (x + 0.5) / size.x * 2.0 - 1.0;
            const double sy = (y + 0.5) / size.y * 2.0 - 1.0;
            const double mask = DiscMask(sx, sy) * DiscMask(sx * 0.8, sy * 0.8);
            for (uint32 channel = 0; channel < 3; ++channel) {
                double sum = 0.0;
                for (const render::LensFlareTint& flare : lens.lensFlareTints) {
                    const double scale = (static_cast<double>(flare.position) * 7.0 - 3.5) * 2.0;
                    if (math::Abs(scale) < 1.0e-4) {
                        continue;
                    }

                    const double u = sx / scale * 0.5 + 0.5;
                    const double v = sy / scale * 0.5 + 0.5;
                    if (u >= 0.0 && v >= 0.0 && u <= 1.0 && v <= 1.0) {
                        sum += Sample(images.blur, u, v, channel) * flare.color[channel];
                    }
                }

                const double base = images.bloom.Present()
                                        ? static_cast<double>(images.bloom.At(x, y, channel))
                                        : 0.0;
                images.expected.Set(
                    x, y, channel,
                    static_cast<float>(base + sum * mask * lens.lensFlareTint[channel] *
                                                  lens.lensFlareIntensity *
                                                  settings.bloomIntensity * 0.25));
            }
        }
    }

    return true;
}

// 정답 그림에서 (x, y) 둘레 radius 픽셀 안의 가장 작은 값과 가장 큰 값이다.
struct Range {
    double low = 0.0;
    double high = 0.0;
};

Range NeighborRange(const Image& expected, int32 x, int32 y, uint32 channel,
                    int32 radius) noexcept {
    const IntVec2 size = expected.Size();
    Range range;
    range.low = range.high = expected.At(x, y, channel);
    for (int32 row = math::Max(y - radius, 0); row <= math::Min(y + radius, size.y - 1); ++row) {
        for (int32 column = math::Max(x - radius, 0); column <= math::Min(x + radius, size.x - 1);
             ++column) {
            const double value = expected.At(column, row, channel);
            range.low = math::Min(range.low, value);
            range.high = math::Max(range.high, value);
        }
    }

    return range;
}

// radius가 0보다 크면 그만큼 옮겨진 그림도 받는다: 값이 이웃의 범위를 벗어난 만큼이 오차다.
void Compare(const Image& result, const Image& expected, double tolerance, const char* what,
             int32 radius = 0) noexcept {
    const IntVec2 size = expected.Size();
    double peak = 0.0;
    double worst = 0.0;
    bool finite = true;
    IntVec2 where(0, 0);
    for (int32 y = 0; y < size.y; ++y) {
        for (int32 x = 0; x < size.x; ++x) {
            for (uint32 channel = 0; channel < 3; ++channel) {
                const double value = expected.At(x, y, channel);
                const Range range = NeighborRange(expected, x, y, channel, radius);
                const double actual = result.At(x, y, channel);
                const double error = actual >= range.low && actual <= range.high ? 0.0
                                     : actual < range.low ? range.low - actual
                                                          : actual - range.high;
                peak = math::Max(peak, value);
                // NaN은 이 비교에서 거짓이다.
                finite = finite && error >= 0.0;
                if (error > worst) {
                    worst = error;
                    where = IntVec2(x, y);
                }
            }
        }
    }

    const bool matches = finite && worst <= peak * tolerance && peak > 0.0;
    if (!matches) {
        printf("    worst %.6f of peak %.6f at (%d, %d): %.6f %.6f %.6f, expected %.6f %.6f %.6f\n",
               worst, peak, where.x, where.y, result.At(where.x, where.y, 0),
               result.At(where.x, where.y, 1), result.At(where.x, where.y, 2),
               expected.At(where.x, where.y, 0), expected.At(where.x, where.y, 1),
               expected.At(where.x, where.y, 2));
    }

    Check(matches, what);
}

void RunCase(graphics::Device& device, Allocator& allocator, render::ShaderSet& set,
             const render::PostLensShaders& opened, const Case& entry) noexcept {
    caseName = entry.label;
    Images images(allocator);
    if (!BuildImages(images, entry.flood)) {
        Check(false, "the case fits in memory");
        return;
    }

    const render::PostSettings settings = CaseSettings(entry);
    Context context{allocator, set, opened, entry, settings, images};
    post_test::Captures captures;
    if (!post_test::RunGraph(device, allocator, &AddPasses, &context, captures, &Check)) {
        return;
    }

    Check(context.flares == (entry.intensity > 0.0f), "flares are drawn only when they are on");
    Check(images.bloom.Present() == entry.bloom, "bloom is drawn only when a stage is on");
    if (!context.flares) {
        return;
    }

    render::PostLensTexture texture;
    texture.size = BokehSize;
    if (!entry.authored) {
        texture.size = IntVec2(render::BuiltinBokehSize, render::BuiltinBokehSize);
        texture.mips = render::BuiltinBokehMips;
    }

    const render::LensFlareBlurConstants constants =
        render::MakeLensFlareBlurConstants(settings.lens, images.source.Size(), texture);
    if (!entry.authored &&
        !BuildBuiltinBokeh(images, static_cast<uint32>(constants.flareBlurShape.w))) {
        Check(false, "the built-in bokeh fits in memory");
        return;
    }

    const Image& bokeh = entry.authored ? images.bokeh : images.builtin;
    const int32 cellSize = constants.flareBlurSize.z;
    const double tolerance = !entry.flood             ? Tolerance
                             : device.Info().software ? TruncatingFloodTolerance
                                                      : FloodTolerance;
    Check(DrawBokeh(context, bokeh, cellSize) > 4, "the case has bright texels");
    Compare(images.blur, images.expected, tolerance, "the bokeh image matches the CPU reference");
    if (cellSize > 1) {
        // 묶어도 texel마다 그린 그림과 같아 보여야 한다. 묶으면 보케의 자리가 칸 절반까지 옮겨져서,
        // 가장자리가 또렷한 보케는 테두리 픽셀의 값이 크게 다르다.
        const int32 shift = cellSize / 2;
        (void)DrawBokeh(context, bokeh, 1);
        Compare(images.blur, images.expected, tolerance + GroupingTolerance,
                "grouping texels keeps the bokeh image", shift);
    }

    if (ComposeFlares(context)) {
        Compare(images.result, images.expected, Tolerance,
                "bloom with flares matches the CPU reference");
    } else {
        Check(false, "the reference fits in memory");
    }
}

} // namespace

uint32 RunPostLensFlareChecks(const char* name, graphics::Device& device,
                              Allocator& allocator) noexcept {
    failures = 0;
    backendName = name;
    caseName = "open";
    render::ShaderSet* set = shaders::ActiveSet();
    if (set == nullptr) {
        Check(false, "the active engine shader set is ready");
        return failures;
    }

    render::PostLensShaders opened;
    Check(render::OpenPostLens(allocator, *set, opened).IsOk() && opened.IsOpen(),
          "the lens shaders open");
    if (!opened.IsOpen()) {
        return failures;
    }

    const uint64 validationBefore = device.ValidationErrorCount();
    for (const Case& entry : Cases) {
        RunCase(device, allocator, *set, opened, entry);
    }

    caseName = "end";
    Check(device.WaitIdle().IsOk(), "the device idles after the lens flare test");
    Check(device.ValidationErrorCount() == validationBefore,
          "the lens flare test leaves no validation errors");
    printf("  [%s] %s lens flare\n", failures == 0 ? "PASS" : "FAIL", name);
    return failures;
}

} // namespace sandbox

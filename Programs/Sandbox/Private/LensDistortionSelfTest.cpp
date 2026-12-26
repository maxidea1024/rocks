#include "LensDistortionSelfTest.h"

#include "PostTestImages.h"
#include "SandboxShaders.h"
#include "UpscaleReference.h"
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector4.h>
#include <Platform/PlatformMath.h>
#include <Renderer/LensDistortion.h>
#include <Renderer/LensDistortionGpu.h>
#include <Renderer/RendererGpu.h>
#include <stdio.h>

namespace sandbox {

namespace {

using namespace rocks;
using platform::PlatformMath;
using post_test::Image;

uint32 failures = 0;
const char* backendName = "";
const char* caseName = "";

void Check(bool condition, const char* what) noexcept {
    if (!condition) {
        ++failures;
        printf("  [FAIL] %s lens distortion (%s): %s\n", backendName, caseName, what);
    }
}

// 출력 사각형은 표시 대상의 일부다. 밖은 지운 색 그대로여야 한다.
constexpr IntVec2 TargetSize(112, 72);
constexpr IntVec2 RectMin(8, 6);
constexpr IntVec2 RectSize(96, 54);
constexpr float ClearValue = 1.0f;
// float로 푼 역투영의 오차(UV)다. 가운데에서 가장 크다.
constexpr double LutTolerance = 2.0e-4;
constexpr double ColorTolerance = 2.0 / 255.0;
constexpr double DepthTolerance = 1.0e-6;
// 가장 가까운 texel을 고를 때 GPU와 CPU가 다른 쪽을 고를 수 있는 경계의 폭(texel)이다.
constexpr double NearestEdge = 0.01;
// AddLensWarpPass가 화면 밖에 쓰는 값이다.
constexpr Vec4 WarpOutside(0.75f, 0.0f, 0.25f, 0.5f);

struct Case {
    const char* label;
    double tanHalfFovX;
    float distance;
    float vertical;
    float screenFit;
    // LUT 크기(출력의 %)다.
    float lutPercentage;
    render::UpscaleMethod method;
    float outsideAlpha;
};

constexpr Case Cases[] = {
    {"nearest", 1.0, 1.0f, 0.0f, 1.0f, 100.0f, render::UpscaleMethod::Nearest, 1.0f},
    {"bilinear, half LUT", 1.5, 1.0f, 0.5f, 1.0f, 50.0f, render::UpscaleMethod::Bilinear, 0.0f},
    {"Catmull-Rom", 2.0, 0.75f, 1.0f, 1.0f, 100.0f, render::UpscaleMethod::CatmullRom, 0.0f},
    {"directional", 1.5, 1.0f, 0.0f, 1.0f, 100.0f, render::UpscaleMethod::Directional, 0.0f},
    {"Lanczos", 1.5, 1.0f, 0.5f, 1.0f, 100.0f, render::UpscaleMethod::Lanczos, 0.0f},
    {"Gaussian", 2.0, 0.75f, 0.0f, 1.0f, 100.0f, render::UpscaleMethod::Gaussian, 0.0f},
    // 끝을 다 맞추지 않아 화면 밖이 보인다.
    {"border", 2.0, 1.0f, 0.0f, 0.7f, 100.0f, render::UpscaleMethod::Bilinear, 0.25f}};

struct Images {
    explicit Images(Allocator& allocator) noexcept
        : scene(allocator), ids(allocator), sections(allocator), depth(allocator), lut(allocator),
          result(allocator), distortedIds(allocator), distortedSections(allocator),
          distortedDepth(allocator), warped(allocator), straightened(allocator) {
    }

    Image scene;
    Image ids;
    // 섹션 번호 대상(49.10절 SP-RN2d)이다.
    Image sections;
    Image depth;
    Image lut;
    Image result;
    Image distortedIds;
    Image distortedSections;
    Image distortedDepth;
    Image warped;
    Image straightened;
};

struct Context {
    Allocator& allocator;
    render::ShaderSet& set;
    const render::LensDistortionShaders& opened;
    const Case& entry;
    render::LensDistortionPlan plan;
    Images& images;
};

struct Color {
    double channel[4] = {};
};

double LinearToEncoded(double value) noexcept {
    const double clamped = math::Clamp(value, 0.0, 1.0);
    return clamped <= 0.0031308 ? clamped * 12.92
                                : 1.055 * PlatformMath::Pow(clamped, 1.0 / 2.4) - 0.055;
}

// 장면은 표시 대상 크기의 선형 색이다. 출력 사각형 밖은 초록이라 섞이면 드러난다.
bool BuildImages(Images& out) noexcept {
    if (!out.scene.Resize(TargetSize, true) || !out.ids.Resize(RectSize, true) ||
        !out.sections.Resize(RectSize, true) || !out.depth.Resize(RectSize, false)) {
        return false;
    }

    for (int32 y = 0; y < TargetSize.y; ++y) {
        for (int32 x = 0; x < TargetSize.x; ++x) {
            const int32 column = x - RectMin.x;
            const int32 row = y - RectMin.y;
            const bool inside = column >= 0 && row >= 0 && column < RectSize.x && row < RectSize.y;
            const bool bright = ((column / 6) + (row / 6)) % 2 == 0;
            out.scene.Set(x, y, 0,
                          inside ? 0.05f + 0.9f * static_cast<float>(column) / RectSize.x : 0.0f);
            out.scene.Set(x, y, 1, inside ? (bright ? 0.6f : 0.02f) : 1.0f);
            out.scene.Set(x, y, 2,
                          inside ? 0.02f + 0.7f * static_cast<float>(row) / RectSize.y : 0.0f);
            out.scene.Set(x, y, 3, inside && !bright ? 0.5f : 1.0f);
        }
    }

    // texel마다 다른 id·섹션·깊이다(id와 섹션은 서로 다른 식이라 같은 texel에서 왔는지 드러난다).
    for (int32 y = 0; y < RectSize.y; ++y) {
        for (int32 x = 0; x < RectSize.x; ++x) {
            out.ids.Set(x, y, 0, static_cast<float>(x + 1) / 255.0f);
            out.ids.Set(x, y, 1, static_cast<float>(y + 1) / 255.0f);
            out.ids.Set(x, y, 2, static_cast<float>((x * 7 + y * 13) % 256) / 255.0f);
            out.ids.Set(x, y, 3, 1.0f);
            out.sections.Set(x, y, 0, static_cast<float>((x * 11 + y * 3 + 1) % 256) / 255.0f);
            out.sections.Set(x, y, 1, static_cast<float>((x + y * 5) % 256) / 255.0f);
            out.sections.Set(x, y, 2, 0.0f);
            out.sections.Set(x, y, 3, 0.0f);
            out.depth.Set(x, y, 0, static_cast<float>(1 + x + y * RectSize.x) / 8192.0f);
        }
    }

    return true;
}

bool AddPasses(void* user, render::RenderGraph& graph, render::PipelineCache& cache,
               post_test::Captures& captures) noexcept {
    Context& context = *static_cast<Context*>(user);
    Images& images = context.images;
    const render::LensDistortionPlan& plan = context.plan;
    render::GraphTexture scene;
    render::GraphTexture ids;
    render::GraphTexture sections;
    render::GraphTexture depth;
    graphics::TextureDesc display;
    display.width = static_cast<uint32>(TargetSize.x);
    display.height = static_cast<uint32>(TargetSize.y);
    display.format = render::RendererDisplayFormat;
    display.usage = graphics::TextureUsage::RenderTarget;
    auto output = graph.CreateTexture(display, "LensDistortionTestDisplay");
    if (!output ||
        !post_test::Upload(graph, context.allocator, images.scene, "LensDistortionTestScene",
                           scene) ||
        !post_test::Upload(graph, context.allocator, images.ids, "LensDistortionTestIds", ids) ||
        !post_test::Upload(graph, context.allocator, images.sections, "LensDistortionTestSections",
                           sections) ||
        !post_test::Upload(graph, context.allocator, images.depth, "LensDistortionTestDepth",
                           depth)) {
        return false;
    }

    auto lut = render::AddLensDistortionLutPass(graph, cache, context.set, context.opened, plan);
    if (!lut) {
        return false;
    }

    render::LensDistortionInputs inputs;
    inputs.sceneColor = scene;
    inputs.lut = lut.Value();
    inputs.lutSize = plan.lutSize;
    inputs.outputTexture = output.Value();
    inputs.clearOutput = true;
    inputs.clear = graphics::ClearColor{0.0f, 0.0f, ClearValue, 1.0f};
    inputs.outputRectMin = RectMin;
    inputs.outputSize = RectSize;
    inputs.method = context.entry.method;
    inputs.outsideAlpha = context.entry.outsideAlpha;
    if (!render::AddLensDistortionPass(graph, cache, context.set, context.opened, inputs)) {
        return false;
    }

    auto proxies =
        render::AddHitProxyDistortPass(graph, cache, context.set, context.opened, ids, sections,
                                       depth, RectSize, lut.Value(), plan.lutSize);
    render::LensWarpInputs warp;
    warp.color = scene;
    warp.extent = TargetSize;
    warp.rectMin = RectMin;
    warp.rectSize = RectSize;
    warp.lut = lut.Value();
    warp.lutSize = plan.lutSize;
    warp.outside = WarpOutside;
    auto warped = render::AddLensWarpPass(graph, cache, context.set, context.opened, warp);
    warp.straighten = true;
    auto straightened = render::AddLensWarpPass(graph, cache, context.set, context.opened, warp);
    warp.rectSize = TargetSize;
    auto rejected = render::AddLensWarpPass(graph, cache, context.set, context.opened, warp);
    Check(!rejected && rejected.Error() == ErrorCode::InvalidArgument,
          "a warp rect outside the texture is rejected");
    if (!warped || !straightened || !captures.Add(warped.Value(), images.warped, RectSize, true) ||
        !captures.Add(straightened.Value(), images.straightened, RectSize, true)) {
        return false;
    }

    return proxies && captures.AddFloat(lut.Value(), images.lut, plan.lutSize) &&
           captures.AddLdr(output.Value(), images.result, TargetSize) &&
           captures.AddLdr(proxies.Value().ids, images.distortedIds, RectSize) &&
           captures.AddLdr(proxies.Value().sections, images.distortedSections, RectSize) &&
           captures.Add(proxies.Value().depth, images.distortedDepth, RectSize, false);
}

void CheckLut(const Context& context) noexcept {
    const render::LensDistortionPlan& plan = context.plan;
    const Image& lut = context.images.lut;
    double worst = 0.0;
    IntVec2 where(0, 0);
    double moved = 0.0;
    for (int32 y = 0; y < plan.lutSize.y; ++y) {
        for (int32 x = 0; x < plan.lutSize.x; ++x) {
            const render::PaniniPoint uv{(x + 0.5) / plan.lutSize.x, (y + 0.5) / plan.lutSize.y};
            const render::PaniniPoint distorted = render::DistortScreenUv(plan, uv);
            const render::PaniniPoint straight = render::UndistortScreenUv(plan, uv);
            const double expected[] = {distorted.x - uv.x, distorted.y - uv.y, straight.x - uv.x,
                                       straight.y - uv.y};
            for (uint32 channel = 0; channel < 4; ++channel) {
                const double error = math::Abs(lut.At(x, y, channel) - expected[channel]);
                moved = math::Max(moved, math::Abs(expected[channel]));
                if (!(error <= worst)) {
                    worst = error;
                    where = IntVec2(x, y);
                }
            }
        }
    }

    const bool matches = worst <= LutTolerance && moved > 0.02;
    if (!matches) {
        printf("    LUT worst %.7f at (%d, %d), largest offset %.4f\n", worst, where.x, where.y,
               moved);
    }

    Check(matches, "the LUT matches the CPU projection");
}

// 픽셀의 UV에 LUT의 두 칸(clamp bilinear 표본)을 더한 것이다.
render::PaniniPoint LutUv(const Context& context, int32 x, int32 y, uint32 first) noexcept {
    const Image& lut = context.images.lut;
    const IntVec2 size = lut.Size();
    const double u = (x + 0.5) / RectSize.x;
    const double v = (y + 0.5) / RectSize.y;
    const double px = math::Clamp(u * size.x - 0.5, 0.0, size.x - 1.0);
    const double py = math::Clamp(v * size.y - 0.5, 0.0, size.y - 1.0);
    const int32 x0 = static_cast<int32>(px);
    const int32 y0 = static_cast<int32>(py);
    const int32 x1 = math::Min(x0 + 1, size.x - 1);
    const int32 y1 = math::Min(y0 + 1, size.y - 1);
    const auto read = [&](uint32 channel) noexcept {
        const double top = math::Lerp(static_cast<double>(lut.At(x0, y0, channel)),
                                      static_cast<double>(lut.At(x1, y0, channel)), px - x0);
        const double bottom = math::Lerp(static_cast<double>(lut.At(x0, y1, channel)),
                                         static_cast<double>(lut.At(x1, y1, channel)), px - x0);
        return math::Lerp(top, bottom, py - y0);
    };
    return {u + read(first), v + read(first + 1)};
}

// 출력 사각형 픽셀이 보는 곧은 화면의 UV다.
render::PaniniPoint StraightUv(const Context& context, int32 x, int32 y) noexcept {
    return LutUv(context, x, y, 2);
}

bool InsideScreen(render::PaniniPoint uv) noexcept {
    return uv.x >= 0.0 && uv.y >= 0.0 && uv.x <= 1.0 && uv.y <= 1.0;
}

// UV가 화면 경계에 붙어 있으면 GPU와 CPU의 안팎이 다를 수 있다.
bool OnScreenEdge(render::PaniniPoint uv) noexcept {
    constexpr double Edge = 1.0e-5;
    return math::Abs(uv.x) < Edge || math::Abs(uv.y) < Edge || math::Abs(uv.x - 1.0) < Edge ||
           math::Abs(uv.y - 1.0) < Edge;
}

// 출력 사각형 안 texel의 색이다(밖은 가장자리로 자름).
Color LoadLinear(const Image& scene, int32 x, int32 y) noexcept {
    const int32 column = math::Clamp(x, 0, RectSize.x - 1) + RectMin.x;
    const int32 row = math::Clamp(y, 0, RectSize.y - 1) + RectMin.y;
    Color color;
    for (uint32 channel = 0; channel < 4; ++channel) {
        color.channel[channel] =
            PlatformMath::HalfToFloat(PlatformMath::FloatToHalf(scene.At(column, row, channel)));
    }

    return color;
}

// 표시 대상에 쓰기 앞의 부호화 색이다.
Color LoadEncoded(const Image& scene, int32 x, int32 y) noexcept {
    Color color = LoadLinear(scene, x, y);
    for (uint32 channel = 0; channel < 3; ++channel) {
        color.channel[channel] = LinearToEncoded(color.channel[channel]);
    }

    return color;
}

template <class Load>
Color SampleBilinear(Load&& load, double u, double v) noexcept {
    const double px = math::Clamp(u * RectSize.x - 0.5, 0.0, RectSize.x - 1.0);
    const double py = math::Clamp(v * RectSize.y - 0.5, 0.0, RectSize.y - 1.0);
    const int32 x0 = static_cast<int32>(px);
    const int32 y0 = static_cast<int32>(py);
    const Color corners[] = {load(x0, y0), load(x0 + 1, y0), load(x0, y0 + 1),
                             load(x0 + 1, y0 + 1)};
    Color color;
    for (uint32 channel = 0; channel < 4; ++channel) {
        const double top =
            math::Lerp(corners[0].channel[channel], corners[1].channel[channel], px - x0);
        const double bottom =
            math::Lerp(corners[2].channel[channel], corners[3].channel[channel], px - x0);
        color.channel[channel] = math::Lerp(top, bottom, py - y0);
    }

    return color;
}

Color SampleEncoded(const Image& scene, double u, double v) noexcept {
    return SampleBilinear([&scene](int32 x, int32 y) noexcept { return LoadEncoded(scene, x, y); },
                          u, v);
}

// 모서리 넷을 뺀 Catmull-Rom이다. 축마다 가중 넷을 바로 계산하므로 셰이더의 표본 다섯과 유도가
// 다르다: 가운데 두 줄은 축마다 합친 bilinear 표본이고, 바깥 네 줄은 가운데 자리에서만 읽는다.
Color SampleCatmullRom(const Image& scene, double u, double v) noexcept {
    const double position[] = {u * RectSize.x - 0.5, v * RectSize.y - 0.5};
    double weights[2][4];
    double base[2];
    double shift[2];
    for (uint32 axis = 0; axis < 2; ++axis) {
        base[axis] = math::Floor(position[axis]);
        const double t = position[axis] - base[axis];
        weights[axis][0] = 0.5 * (-t + 2.0 * t * t - t * t * t);
        weights[axis][1] = 0.5 * (2.0 - 5.0 * t * t + 3.0 * t * t * t);
        weights[axis][2] = 0.5 * (t + 4.0 * t * t - 3.0 * t * t * t);
        weights[axis][3] = 0.5 * (-t * t + t * t * t);
        shift[axis] = weights[axis][2] / (weights[axis][1] + weights[axis][2]);
    }

    const double middle[] = {weights[0][1] + weights[0][2], weights[1][1] + weights[1][2]};
    const auto at = [&](double x, double y) noexcept {
        return SampleEncoded(scene, (x + 0.5) / RectSize.x, (y + 0.5) / RectSize.y);
    };
    const double centerX = base[0] + shift[0];
    const double centerY = base[1] + shift[1];
    const Color taps[] = {at(base[0] - 1.0, centerY), at(base[0] + 2.0, centerY),
                          at(centerX, base[1] - 1.0), at(centerX, base[1] + 2.0),
                          at(centerX, centerY)};
    double tapWeights[] = {weights[0][0] * middle[1], weights[0][3] * middle[1],
                           weights[1][0] * middle[0], weights[1][3] * middle[0], 1.0};
    // 뺀 모서리의 몫은 가운데 표본이 갖는다(UE).
    for (uint32 tap = 0; tap < 4; ++tap) {
        tapWeights[4] -= tapWeights[tap];
    }

    Color color;
    for (uint32 channel = 0; channel < 4; ++channel) {
        for (uint32 tap = 0; tap < 5; ++tap) {
            color.channel[channel] += taps[tap].channel[channel] * tapWeights[tap];
        }

        color.channel[channel] = math::Clamp(color.channel[channel], 0.0, 1.0);
    }

    return color;
}

// 가장 가까운 texel을 고르는 자리 근처의 후보마다 matches를 부른다. 하나라도 맞으면 참이다.
template <class Matches>
bool AnyNearest(render::PaniniPoint uv, Matches&& matches) noexcept {
    for (int32 corner = 0; corner < 4; ++corner) {
        const double x = uv.x * RectSize.x + (corner % 2 == 0 ? -NearestEdge : NearestEdge);
        const double y = uv.y * RectSize.y + (corner / 2 == 0 ? -NearestEdge : NearestEdge);
        const int32 column = math::Clamp(static_cast<int32>(math::Floor(x)), 0, RectSize.x - 1);
        const int32 row = math::Clamp(static_cast<int32>(math::Floor(y)), 0, RectSize.y - 1);
        if (matches(column, row)) {
            return true;
        }
    }

    return false;
}

bool PixelNear(const Image& result, IntVec2 pixel, const Color& expected) noexcept {
    for (uint32 channel = 0; channel < 4; ++channel) {
        if (math::Abs(result.At(pixel.x, pixel.y, channel) - expected.channel[channel]) >
            ColorTolerance) {
            return false;
        }
    }

    return true;
}

// 최근접이 아닌 필터의 CPU 값이다. 크기가 같아 Gaussian에서 빼는 양은 0이다.
Color FilterReference(const Image& scene, render::UpscaleMethod method, double u,
                      double v) noexcept {
    if (method == render::UpscaleMethod::Bilinear) {
        return SampleEncoded(scene, u, v);
    }

    if (method == render::UpscaleMethod::CatmullRom) {
        return SampleCatmullRom(scene, u, v);
    }

    const UpscaleColor filtered = UpscaleFilterReference(
        method,
        [&](int32 x, int32 y) noexcept {
            const Color loaded = LoadEncoded(scene, x, y);
            return UpscaleColor{
                {loaded.channel[0], loaded.channel[1], loaded.channel[2], loaded.channel[3]}};
        },
        u * RectSize.x, v * RectSize.y, 0.0);
    Color color;
    for (uint32 channel = 0; channel < 4; ++channel) {
        color.channel[channel] = math::Clamp(filtered.channel[channel], 0.0, 1.0);
    }

    return color;
}

void CheckColor(const Context& context) noexcept {
    const Image& scene = context.images.scene;
    const Image& result = context.images.result;
    uint32 wrong = 0;
    uint32 wrongOutside = 0;
    uint32 border = 0;
    for (int32 y = 0; y < TargetSize.y; ++y) {
        for (int32 x = 0; x < TargetSize.x; ++x) {
            const int32 column = x - RectMin.x;
            const int32 row = y - RectMin.y;
            const IntVec2 pixel(x, y);
            if (column < 0 || row < 0 || column >= RectSize.x || row >= RectSize.y) {
                wrongOutside +=
                    PixelNear(result, pixel, Color{{0.0, 0.0, ClearValue, 1.0}}) ? 0u : 1u;
                continue;
            }

            const render::PaniniPoint uv = StraightUv(context, column, row);
            if (OnScreenEdge(uv)) {
                continue;
            }

            bool matches = false;
            if (!InsideScreen(uv)) {
                ++border;
                matches = PixelNear(result, pixel,
                                    Color{{0.0, 0.0, 0.0, double{context.entry.outsideAlpha}}});
            } else if (context.entry.method == render::UpscaleMethod::Nearest) {
                matches = AnyNearest(uv, [&](int32 texelX, int32 texelY) noexcept {
                    return PixelNear(result, pixel, LoadEncoded(scene, texelX, texelY));
                });
            } else {
                matches = PixelNear(result, pixel,
                                    FilterReference(scene, context.entry.method, uv.x, uv.y));
            }

            if (!matches && wrong++ == 0) {
                const Color bilinear = SampleEncoded(scene, uv.x, uv.y);
                printf(
                    "    first wrong pixel (%d, %d), uv %.5f %.5f: %.4f %.4f %.4f %.4f, bilinear "
                    "reference %.4f %.4f %.4f %.4f\n",
                    x, y, uv.x, uv.y, result.At(x, y, 0), result.At(x, y, 1), result.At(x, y, 2),
                    result.At(x, y, 3), bilinear.channel[0], bilinear.channel[1],
                    bilinear.channel[2], bilinear.channel[3]);
            }
        }
    }

    if (wrong != 0 || wrongOutside != 0) {
        printf("    %u pixels in the rect and %u outside it differ\n", wrong, wrongOutside);
    }

    Check(wrong == 0, "the distorted view matches the CPU reference");
    Check(wrongOutside == 0, "pixels outside the output rect keep the clear color");
    Check((border > 0) == (context.entry.screenFit < 1.0f),
          "pixels off the straight view show only when the edges are not fitted");
}

// 장면 색을 옮기는 pass 둘이다: 곧은 색을 왜곡한 화면으로, 왜곡한 색을 곧은 화면으로.
void CheckWarp(const Context& context, bool straighten) noexcept {
    const Image& scene = context.images.scene;
    const Image& result = straighten ? context.images.straightened : context.images.warped;
    if (!result.Present()) {
        Check(false, "the warped colors are read back");
        return;
    }

    uint32 wrong = 0;
    for (int32 y = 0; y < RectSize.y; ++y) {
        for (int32 x = 0; x < RectSize.x; ++x) {
            const render::PaniniPoint uv = LutUv(context, x, y, straighten ? 0 : 2);
            if (!straighten && OnScreenEdge(uv)) {
                continue;
            }

            const Color expected = straighten || InsideScreen(uv)
                                       ? SampleBilinear(
                                             [&scene](int32 texelX, int32 texelY) noexcept {
                                                 return LoadLinear(scene, texelX, texelY);
                                             },
                                             uv.x, uv.y)
                                       : Color{{double{WarpOutside.x}, double{WarpOutside.y},
                                                double{WarpOutside.z}, double{WarpOutside.w}}};
            wrong += PixelNear(result, IntVec2(x, y), expected) ? 0u : 1u;
        }
    }

    if (wrong != 0) {
        printf("    %u warped pixels differ\n", wrong);
    }

    Check(wrong == 0, straighten ? "a distorted color is straightened"
                                 : "a straight color moves with the distorted view");
}

void CheckHitProxies(const Context& context) noexcept {
    const Images& images = context.images;
    uint32 wrong = 0;
    for (int32 y = 0; y < RectSize.y; ++y) {
        for (int32 x = 0; x < RectSize.x; ++x) {
            const render::PaniniPoint uv = StraightUv(context, x, y);
            if (OnScreenEdge(uv)) {
                continue;
            }

            // id·섹션·깊이가 모두 한 texel에서 왔는가다.
            const float zero[4] = {};
            const auto equals = [&](const float* expectedId, const float* expectedSection,
                                    double depth) noexcept {
                const float* id = images.distortedIds.Texel(x, y);
                const float* section = images.distortedSections.Texel(x, y);
                constexpr double IdTolerance = 0.25 / 255.0;
                bool same = true;
                for (uint32 channel = 0; channel < 4; ++channel) {
                    same = same && math::Abs(id[channel] - expectedId[channel]) < IdTolerance &&
                           math::Abs(section[channel] - expectedSection[channel]) < IdTolerance;
                }

                return same &&
                       math::Abs(images.distortedDepth.At(x, y, 0) - depth) < DepthTolerance;
            };
            const bool matches =
                InsideScreen(uv) ? AnyNearest(uv,
                                              [&](int32 column, int32 row) noexcept {
                                                  return equals(images.ids.Texel(column, row),
                                                                images.sections.Texel(column, row),
                                                                images.depth.At(column, row, 0));
                                              })
                                 : equals(zero, zero, 0.0);
            wrong += matches ? 0u : 1u;
        }
    }

    if (wrong != 0) {
        printf("    %u hit proxy pixels differ\n", wrong);
    }

    Check(wrong == 0, "hit proxies move with the distorted view");
}

void RunCase(graphics::Device& device, Allocator& allocator, render::ShaderSet& set,
             const render::LensDistortionShaders& opened, const Case& entry) noexcept {
    caseName = entry.label;
    Images images(allocator);
    if (!BuildImages(images)) {
        Check(false, "the case fits in memory");
        return;
    }

    render::ViewLensSettings settings;
    settings.paniniDistance = entry.distance;
    settings.paniniVerticalCompression = entry.vertical;
    settings.paniniScreenFit = entry.screenFit;
    settings.distortionLutPercentage = entry.lutPercentage;
    const render::LensDistortionPlan plan = render::MakeLensDistortionPlan(
        settings, entry.tanHalfFovX, entry.tanHalfFovX * RectSize.y / RectSize.x, RectSize);
    Check(plan.enabled, "the case distorts");
    if (!plan.enabled) {
        return;
    }

    Context context{allocator, set, opened, entry, plan, images};
    post_test::Captures captures;
    if (!post_test::RunGraph(device, allocator, &AddPasses, &context, captures, &Check)) {
        return;
    }

    CheckLut(context);
    CheckColor(context);
    CheckHitProxies(context);
    CheckWarp(context, false);
    CheckWarp(context, true);
}

} // namespace

uint32 RunLensDistortionChecks(const char* name, graphics::Device& device,
                               Allocator& allocator) noexcept {
    failures = 0;
    backendName = name;
    caseName = "open";
    render::ShaderSet* set = shaders::ActiveSet();
    if (set == nullptr) {
        Check(false, "the active engine shader set is ready");
        return failures;
    }

    render::LensDistortionShaders opened;
    Check(render::OpenLensDistortion(allocator, *set, shaders::Host().SharedConstantSlots(), opened)
                  .IsOk() &&
              opened.IsOpen(),
          "the lens distortion shaders open");
    if (!opened.IsOpen()) {
        return failures;
    }

    const uint64 validationBefore = device.ValidationErrorCount();
    for (const Case& entry : Cases) {
        RunCase(device, allocator, *set, opened, entry);
    }

    caseName = "end";
    Check(device.WaitIdle().IsOk(), "the device idles after the lens distortion test");
    Check(device.ValidationErrorCount() == validationBefore,
          "the lens distortion test leaves no validation errors");
    printf("  [%s] %s lens distortion\n", failures == 0 ? "PASS" : "FAIL", name);
    return failures;
}

} // namespace sandbox

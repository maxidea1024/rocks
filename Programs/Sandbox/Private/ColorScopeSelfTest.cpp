#include "ColorScopeSelfTest.h"

#include "ColorScopeReference.h"
#include "PostTestImages.h"
#include "SandboxShaders.h"
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Renderer/PostChainGpu.h>
#include <Renderer/PostVisualizeColorGradingGpu.h>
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
        printf("  [FAIL] %s color scopes (%s): %s\n", backendName, caseName, what);
    }
}

// 출력은 8 bit다. 칸이 float 오차로 갈린 표본이 드물게 있다.
constexpr float ColorTolerance = 3.0f / 255.0f;
constexpr double AllowedMismatch = 0.005;

struct Case {
    const char* label;
    IntVec2 size;
};

// 세 번째는 parade 열 하나가 픽셀 열 둘을 평균하는 가로로 긴 화면이다.
constexpr Case Cases[] = {
    {"landscape", {320, 180}}, {"portrait", {150, 266}}, {"wide", {660, 200}}};
constexpr IntVec2 ChainSize(320, 180);

struct Images {
    explicit Images(Allocator& allocator) noexcept
        : color(allocator), direct(allocator), chain(allocator), finished(allocator) {
    }

    Image color;
    Image direct;
    Image chain;
    Image finished;
};

float Encoded(int32 value) noexcept {
    const float unit = static_cast<float>(math::Clamp(value, 0, 255)) / 255.0f;
    return platform::PlatformMath::HalfToFloat(platform::PlatformMath::FloatToHalf(unit));
}

// 왼쪽은 회색 계단, 가운데는 세로로 바뀌는 색, 오른쪽은 한 색이다. 알파도 자리마다 다르다.
bool BuildColor(IntVec2 size, Image& out) noexcept {
    if (!out.Resize(size, true)) {
        return false;
    }

    const int32 third = size.x / 3;
    for (int32 y = 0; y < size.y; ++y) {
        for (int32 x = 0; x < size.x; ++x) {
            int32 values[3] = {204, 51, 102};
            if (x < third) {
                values[0] = values[1] = values[2] = x * 16 / third * 17;
            } else if (x < 2 * third) {
                values[0] = (x - third) * 255 / third;
                values[1] = y * 255 / size.y;
                values[2] = 255 - values[0] / 2;
            }

            for (uint32 channel = 0; channel < 3; ++channel) {
                out.Set(x, y, channel, Encoded(values[channel]));
            }

            out.Set(x, y, 3, Encoded((x + y) % 256));
        }
    }

    return true;
}

struct Context {
    Allocator& allocator;
    render::ShaderSet& set;
    Images& images;
    // 그래프 실행이 자원 지도를 읽으므로 실행이 끝날 때까지 여기 둔다.
    render::PostChainShaders chain{};
    render::ColorScopeShaders scopes{};
};

bool AddScopes(void* user, render::RenderGraph& graph, render::PipelineCache& cache,
               post_test::Captures& captures) noexcept {
    Context& context = *static_cast<Context*>(user);
    const IntVec2 size = context.images.color.Size();
    render::ColorScopeShaders& opened = context.scopes;
    render::ColorScopeInputs inputs;
    inputs.layout = render::MakeColorScopeLayout(size);
    if (!post_test::Upload(graph, context.allocator, context.images.color, "ColorScopeTestColor",
                           inputs.color) ||
        !render::OpenColorScopes(context.allocator, context.set, opened)) {
        return false;
    }

    render::ColorScopeInputs missing = inputs;
    missing.color = render::GraphTexture{};
    Check(!render::AddColorScopePasses(graph, cache, opened, missing).IsOk(),
          "scopes without a color texture are rejected");
    auto scopes = render::AddColorScopePasses(graph, cache, opened, inputs);
    return scopes.IsOk() && captures.Add(scopes.Value().color, context.images.direct, size, true);
}

void Compare(const Context& context) noexcept {
    const Images& images = context.images;
    const IntVec2 size = images.color.Size();
    color_scope_test::Reference reference(context.allocator);
    const render::ColorScopeLayout layout = render::MakeColorScopeLayout(size);
    if (!reference.Count(images.color, layout)) {
        Check(false, "the reference fits in memory");
        return;
    }

    uint32 mismatches = 0;
    uint32 outside = 0;
    // parade, vector scope, histogram 자리에 그린 밝은 픽셀 수다.
    const IntVec2 scopeMin[3] = {layout.paradeMin, layout.vectorMin, layout.histogramMin};
    const IntVec2 scopeSize[3] = {
        layout.paradeSize, {layout.vectorSize, layout.vectorSize}, layout.histogramSize};
    uint32 drawn[3] = {};
    float worst = 0.0f;
    for (int32 y = 0; y < size.y; ++y) {
        for (int32 x = 0; x < size.x; ++x) {
            float expected[4];
            bool covered = false;
            reference.Pixel(images.color, x, y, expected, covered);
            float difference = 0.0f;
            for (uint32 channel = 0; channel < 4; ++channel) {
                difference = math::Max(
                    difference, math::Abs(images.direct.At(x, y, channel) - expected[channel]));
            }

            const bool differs = difference > ColorTolerance;
            worst = math::Max(worst, difference);
            mismatches += differs ? 1u : 0u;
            outside += differs && !covered ? 1u : 0u;
            const bool bright = covered && expected[0] + expected[1] + expected[2] > 0.1f;
            for (uint32 scope = 0; bright && scope < 3; ++scope) {
                const IntVec2 at = IntVec2(x, y) - scopeMin[scope];
                drawn[scope] +=
                    at.x >= 0 && at.y >= 0 && at.x < scopeSize[scope].x && at.y < scopeSize[scope].y
                        ? 1u
                        : 0u;
            }
        }
    }

    const uint32 total = static_cast<uint32>(size.x * size.y);
    if (mismatches != 0) {
        printf("    %u of %u color scope pixels differ (largest %.4f)\n", mismatches, total, worst);
    }

    Check(outside == 0, "the scene color is unchanged outside the scopes");
    Check(mismatches <= static_cast<uint32>(total * AllowedMismatch),
          "the scopes match the CPU reference");
    constexpr uint32 LeastDrawn = 32;
    Check(drawn[0] >= LeastDrawn && drawn[1] >= LeastDrawn && drawn[2] >= LeastDrawn &&
              reference.LargestVectorCount() > total / 4,
          "the case draws all three scopes");
}

void RunCase(graphics::Device& device, Allocator& allocator, render::ShaderSet& set,
             const Case& entry) noexcept {
    caseName = entry.label;
    Images images(allocator);
    if (!BuildColor(entry.size, images.color)) {
        Check(false, "the case fits in memory");
        return;
    }

    Context context{allocator, set, images};
    post_test::Captures captures;
    if (post_test::RunGraph(device, allocator, &AddScopes, &context, captures, &Check)) {
        Compare(context);
    }
}

struct ChainCase {
    const char* label;
    bool gammaOnly;
    // 뒤 단이 있어 가시화가 표시 대상에 쓰지 않는다.
    bool upscale;
};

constexpr ChainCase ChainCases[] = {{"chain", false, false},
                                    {"chain with an upscale", false, true},
                                    {"chain gamma only", true, false}};

struct ChainContext {
    Context pass;
    const ChainCase& entry;
    render::PostSettings settings;
};

bool AddChain(void* user, render::RenderGraph& graph, render::PipelineCache& cache,
              post_test::Captures& captures) noexcept {
    ChainContext& context = *static_cast<ChainContext*>(user);
    Images& images = context.pass.images;
    const IntVec2 outputSize =
        context.entry.upscale ? IntVec2(ChainSize.x * 3 / 2, ChainSize.y * 3 / 2) : ChainSize;
    render::GraphTexture scene;
    render::PostChainShaders& post = context.pass.chain;
    graphics::TextureDesc display;
    display.width = static_cast<uint32>(outputSize.x);
    display.height = static_cast<uint32>(outputSize.y);
    display.format = render::RendererDisplayFormat;
    display.usage = graphics::TextureUsage::RenderTarget;
    auto output = graph.CreateTexture(display, "ColorScopeTestDisplay");
    if (!output ||
        !post_test::Upload(graph, context.pass.allocator, images.color, "ColorScopeTestScene",
                           scene) ||
        !render::OpenPostChain(context.pass.allocator, context.pass.set, cache, post)) {
        return false;
    }

    render::PostChainInputs inputs;
    inputs.sceneColor = scene;
    inputs.sceneColorExtent = ChainSize;
    inputs.renderSize = ChainSize;
    inputs.outputSize = outputSize;
    inputs.settings = &context.settings;
    inputs.outputTexture = output.Value();
    inputs.gammaOnly = context.entry.gammaOnly;
    inputs.visualizeColorGrading = true;
    auto chain = render::AddPostChainPasses(graph, cache, post, inputs);
    if (!chain) {
        return false;
    }

    const render::PostChainOutputs& outputs = chain.Value();
    const bool drawn = !context.entry.gammaOnly;
    Check(outputs.visualizeColorGradingPixels.IsNull() != drawn,
          "the scopes are drawn except in the gamma only chain");
    Check(outputs.visualizeColorGradingLdr.IsNull() == !context.entry.upscale,
          "the scopes are the last stage without an upscale");
    if (!drawn) {
        return true;
    }

    Check(!outputs.fxaaLdr.IsNull(), "the scopes keep FXAA");
    render::ColorScopeInputs direct;
    direct.layout = render::MakeColorScopeLayout(ChainSize);
    direct.color = outputs.fxaaLdr;
    auto scopes = render::AddColorScopePasses(graph, cache, post.visualizeColorGrading, direct);
    return scopes.IsOk() && captures.Add(scopes.Value().color, images.direct, ChainSize, true) &&
           captures.Add(outputs.visualizeColorGradingPixels, images.chain, ChainSize, true) &&
           (outputs.visualizeColorGradingLdr.IsNull() ||
            captures.AddLdr(outputs.visualizeColorGradingLdr, images.finished, ChainSize));
}

void CompareChain(const ChainContext& context) noexcept {
    const Images& images = context.pass.images;
    if (!images.chain.Present()) {
        return;
    }

    const render::ColorScopeLayout layout = render::MakeColorScopeLayout(ChainSize);
    uint32 different = 0;
    uint32 labeled = 0;
    for (int32 y = 0; y < ChainSize.y; ++y) {
        for (int32 x = 0; x < ChainSize.x; ++x) {
            const bool panel = x < layout.paradeMin.x && y >= layout.paradeMin.y;
            for (uint32 channel = 0; channel < 4; ++channel) {
                different +=
                    images.chain.At(x, y, channel) != images.direct.At(x, y, channel) ? 1u : 0u;
                // 뒤 단의 중간은 8 bit이고 가시화 그림은 half다.
                labeled += images.finished.Present() && panel && channel < 3 &&
                                   math::Abs(images.finished.At(x, y, channel) -
                                             images.chain.At(x, y, channel)) > ColorTolerance
                               ? 1u
                               : 0u;
            }
        }
    }

    Check(different == 0, "the chain draws the same scopes as the direct passes");
    Check(!images.finished.Present() || labeled > 100, "the tick labels are drawn on the panel");
}

void RunChainCase(graphics::Device& device, Allocator& allocator, render::ShaderSet& set,
                  const ChainCase& entry) noexcept {
    caseName = entry.label;
    Images images(allocator);
    if (!BuildColor(ChainSize, images.color)) {
        Check(false, "the case fits in memory");
        return;
    }

    ChainContext context{{allocator, set, images}, entry, {}};
    context.settings.antiAliasing = render::AntiAliasingMethod::Fxaa;
    post_test::Captures captures;
    if (post_test::RunGraph(device, allocator, &AddChain, &context, captures, &Check)) {
        CompareChain(context);
    }
}

} // namespace

uint32 RunColorScopeChecks(const char* name, graphics::Device& device,
                           Allocator& allocator) noexcept {
    failures = 0;
    backendName = name;
    caseName = "open";
    render::ShaderSet* set = shaders::ActiveSet();
    if (set == nullptr) {
        Check(false, "the active engine shader set is ready");
        return failures;
    }

    const uint64 validationBefore = device.ValidationErrorCount();
    for (const Case& entry : Cases) {
        RunCase(device, allocator, *set, entry);
    }

    for (const ChainCase& entry : ChainCases) {
        RunChainCase(device, allocator, *set, entry);
    }

    caseName = "end";
    Check(device.WaitIdle().IsOk(), "the device idles after the color scope test");
    Check(device.ValidationErrorCount() == validationBefore,
          "the color scope test leaves no validation errors");
    printf("  [%s] %s color scopes\n", failures == 0 ? "PASS" : "FAIL", name);
    return failures;
}

} // namespace sandbox

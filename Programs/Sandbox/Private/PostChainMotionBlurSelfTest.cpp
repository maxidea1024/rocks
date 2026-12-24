#include "PostChainMotionBlurSelfTest.h"

#include "PostTestImages.h"
#include "SandboxShaders.h"
#include <Core/Math/MathUtility.h>
#include <Renderer/PostChainGpu.h>
#include <Renderer/PostMotionBlur.h>
#include <Renderer/PostMotionBlurGpu.h>
#include <Renderer/RenderView.h>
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
        printf("  [FAIL] %s post chain motion blur (%s): %s\n", backendName, caseName, what);
    }
}

constexpr IntVec2 RenderSize(160, 96);
constexpr IntVec2 UpsampledSize(240, 144);
constexpr IntVec2 RectMin(6, 4);
constexpr IntVec2 Extent(176, 104);
constexpr float NearPlane = 10.0f;
constexpr float SurfaceDepth = 400.0f;
constexpr float TranslucencyAlpha = 0.5f;

struct Case {
    const char* label;
    // TAA가 출력 크기로 올린다. 아니면 AA가 없다.
    bool temporal;
    bool motionBlur;
    bool translucency;
    bool propagateAlpha;
};

constexpr Case Cases[] = {{"motion blur without TAA", false, true, false, false},
                          {"motion blur under translucency", false, true, true, true},
                          {"motion blur after upsampling TAA", true, true, true, false},
                          {"TAA only", true, false, true, false},
                          {"off", false, false, false, false}};

struct Images {
    explicit Images(Allocator& allocator) noexcept
        : color(allocator), depth(allocator), velocity(allocator), translucency(allocator),
          chainInput(allocator), blurred(allocator), reference(allocator), composed(allocator) {
    }

    Image color;
    Image depth;
    Image velocity;
    Image translucency;
    // motion blur가 읽은 색이다(TAA 출력 — TAA가 없으면 비어 있고 color가 그 색이다).
    Image chainInput;
    Image blurred;
    // 사슬 밖에서 바로 부른 pass의 결과다.
    Image reference;
    Image composed;
};

struct Context {
    Allocator& allocator;
    render::ShaderSet& set;
    const render::MotionBlurShaders& opened;
    const render::RenderView& view;
    const Case& entry;
    Images& images;
    // 그래프 실행이 자원 지도를 읽으므로 실행이 끝날 때까지 여기 둔다.
    render::PostChainShaders chain{};
};

IntVec2 ColorSize(const Case& entry) noexcept {
    return entry.temporal ? UpsampledSize : RenderSize;
}

// 가운데 띠가 옆으로 움직이는 장면이다. 사각형 밖은 읽으면 드러나는 값이다.
bool BuildImages(const Case& entry, Images& out) noexcept {
    if (!out.color.Resize(Extent, true) || !out.depth.Resize(Extent, false) ||
        !out.velocity.Resize(Extent, true) || !out.translucency.Resize(Extent, true)) {
        return false;
    }

    for (int32 y = 0; y < Extent.y; ++y) {
        for (int32 x = 0; x < Extent.x; ++x) {
            const int32 localX = x - RectMin.x;
            const int32 localY = y - RectMin.y;
            const bool inside =
                localX >= 0 && localY >= 0 && localX < RenderSize.x && localY < RenderSize.y;
            const bool moving = localY >= RenderSize.y / 4 && localY < RenderSize.y * 3 / 4;
            const float stripe = ((localX + 1024) / 8) % 2 == 0 ? 2.0f : 0.25f;
            const float tint = ((localX + localY + 1024) % 4) * 0.25f;
            const float color[4] = {stripe, 0.5f, 2.25f - stripe, 1.0f};
            // 크기가 다르면 bilinear로 읽으므로 한 값만 쓴다.
            const float over[4] = {entry.temporal ? 0.25f : tint, 0.125f, 0.0f, TranslucencyAlpha};
            for (uint32 channel = 0; channel < 4; ++channel) {
                out.color.Set(x, y, channel, inside ? color[channel] : 50.0f);
                out.translucency.Set(x, y, channel,
                                     inside || entry.temporal ? over[channel] : 50.0f);
                out.velocity.Set(x, y, channel, 0.0f);
            }

            out.velocity.Set(x, y, 0, inside && moving ? 0.125f : 0.0f);
            out.depth.Set(x, y, 0, NearPlane / SurfaceDepth);
        }
    }

    return true;
}

render::GraphTexture CreateDisplay(render::RenderGraph& graph, IntVec2 size) noexcept {
    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(size.x);
    desc.height = static_cast<uint32>(size.y);
    desc.format = render::RendererDisplayFormat;
    desc.usage = graphics::TextureUsage::RenderTarget;
    auto texture = graph.CreateTexture(desc, "PostChainMotionBlurTestDisplay");
    return texture ? texture.Value() : render::GraphTexture{};
}

bool Rejected(render::RenderGraph& graph, render::PipelineCache& cache,
              const render::PostChainShaders& post,
              const render::PostChainInputs& inputs) noexcept {
    auto added = render::AddPostChainPasses(graph, cache, post, inputs);
    return !added && added.Error() == ErrorCode::InvalidArgument;
}

// 사슬이 받지 않는 입력이다.
void CheckRejected(render::RenderGraph& graph, render::PipelineCache& cache,
                   const render::PostChainShaders& post, const render::PostChainInputs& inputs,
                   render::GraphTexture translucency) noexcept {
    if (inputs.motionBlur != nullptr) {
        render::PostMotionBlurInputs source = *inputs.motionBlur;
        source.shaders = nullptr;
        render::PostChainInputs bad = inputs;
        bad.motionBlur = &source;
        bool rejected = Rejected(graph, cache, post, bad);
        source = *inputs.motionBlur;
        source.velocity = render::GraphTexture{};
        rejected &= Rejected(graph, cache, post, bad);
        Check(rejected, "motion blur without shaders or velocity is rejected");
    } else if (inputs.settings->antiAliasing == render::AntiAliasingMethod::None) {
        render::PostChainInputs bad = inputs;
        bad.afterMotionBlurTranslucency = translucency;
        Check(Rejected(graph, cache, post, bad),
              "After Motion Blur translucency without TAA or motion blur is rejected");
    }
}

bool AddPasses(void* user, render::RenderGraph& graph, render::PipelineCache& cache,
               post_test::Captures& captures) noexcept {
    Context& context = *static_cast<Context*>(user);
    const Case& entry = context.entry;
    Images& images = context.images;
    render::GraphTexture color;
    render::GraphTexture depth;
    render::GraphTexture velocity;
    render::GraphTexture translucency;
    if (!post_test::Upload(graph, context.allocator, images.color, "PostChainTestColor", color) ||
        !post_test::Upload(graph, context.allocator, images.depth, "PostChainTestDepth", depth) ||
        !post_test::Upload(graph, context.allocator, images.velocity, "PostChainTestVelocity",
                           velocity) ||
        !post_test::Upload(graph, context.allocator, images.translucency,
                           "PostChainTestTranslucency", translucency)) {
        return false;
    }

    render::PostChainShaders& post = context.chain;
    if (!render::OpenPostChain(context.allocator, context.set, cache, post)) {
        return false;
    }

    render::PostMotionBlurInputs blur;
    blur.shaders = &context.opened;
    blur.shaderSet = &context.set;
    blur.view = &context.view;
    blur.depth = depth;
    blur.velocity = velocity;

    const IntVec2 colorSize = ColorSize(entry);
    render::PostChainInputs inputs;
    inputs.sceneColor = color;
    inputs.sceneColorExtent = Extent;
    inputs.viewRectMin = RectMin;
    inputs.renderSize = RenderSize;
    inputs.outputSize = colorSize;
    inputs.settings = &context.view.post;
    inputs.outputTexture = CreateDisplay(graph, colorSize);
    inputs.temporal.depth = depth;
    inputs.temporal.velocity = velocity;
    inputs.motionBlur = entry.motionBlur ? &blur : nullptr;
    if (entry.translucency) {
        inputs.afterMotionBlurTranslucency = translucency;
    }

    CheckRejected(graph, cache, post, inputs, translucency);
    auto chain = render::AddPostChainPasses(graph, cache, post, inputs);
    if (!chain) {
        return false;
    }

    const render::PostChainOutputs& outputs = chain.Value();
    Check(outputs.motionBlurred.IsNull() != entry.motionBlur,
          "the chain blurs only when motion blur is given");
    Check(outputs.translucencyComposed.IsNull() != entry.translucency,
          "the chain composes After Motion Blur translucency only when it is given");
    if (entry.motionBlur) {
        const render::MotionBlurPlan plan =
            render::PlanMotionBlur(context.view, RenderSize, colorSize, 1.0f);
        render::MotionBlurInputs direct;
        direct.sceneColor = entry.temporal ? outputs.temporalHistory : color;
        direct.colorExtent = entry.temporal ? colorSize : Extent;
        direct.colorRectMin = entry.temporal ? IntVec2(0, 0) : RectMin;
        direct.sceneDepth = depth;
        direct.velocity = velocity;
        direct.viewRectMin = RectMin;
        direct.depthTransform =
            render::ComputeInvDeviceZToWorldZTransform(context.view.viewToClipNoJitter);
        direct.propagateAlpha = context.view.post.propagateAlpha;
        direct.plan = &plan;
        auto reference =
            render::AddMotionBlurPasses(graph, cache, context.set, context.opened, direct);
        if (!reference || !captures.Add(reference.Value(), images.reference, colorSize, true)) {
            return false;
        }
    }

    // 없는 결과는 captures가 건너뛴다.
    return captures.Add(outputs.temporalHistory, images.chainInput, colorSize, true) &&
           captures.Add(outputs.motionBlurred, images.blurred, colorSize, true) &&
           captures.Add(outputs.translucencyComposed, images.composed, colorSize, true);
}

void CompareImages(const Case& entry, const Images& images) noexcept {
    const IntVec2 size = ColorSize(entry);
    const bool upsampled = images.chainInput.Present();
    uint32 different = 0;
    uint32 changed = 0;
    uint32 miscomposed = 0;
    for (int32 y = 0; y < size.y; ++y) {
        for (int32 x = 0; x < size.x; ++x) {
            for (uint32 channel = 0; channel < 4; ++channel) {
                float value = upsampled ? images.chainInput.At(x, y, channel)
                                        : images.color.At(x + RectMin.x, y + RectMin.y, channel);
                if (entry.motionBlur) {
                    const float blurred = images.blurred.At(x, y, channel);
                    different += blurred != images.reference.At(x, y, channel) ? 1u : 0u;
                    changed += math::Abs(blurred - value) > 0.05f ? 1u : 0u;
                    value = blurred;
                }

                if (!entry.translucency) {
                    continue;
                }

                const float over =
                    channel == 3
                        ? 0.0f
                        : images.translucency.At(
                              x + RectMin.x < Extent.x ? x + RectMin.x : RectMin.x,
                              y + RectMin.y < Extent.y ? y + RectMin.y : RectMin.y, channel);
                const float expected = value * TranslucencyAlpha + over;
                miscomposed += math::Abs(images.composed.At(x, y, channel) - expected) >
                                       0.002f * math::Max(1.0f, expected)
                                   ? 1u
                                   : 0u;
            }
        }
    }

    if (entry.motionBlur) {
        Check(different == 0, "the chain result is the motion blur of the scene color");
        Check(changed > static_cast<uint32>(size.x * size.y) / 4, "the moving band is blurred");
    }

    if (miscomposed != 0) {
        printf("    %u composed values are wrong\n", miscomposed);
    }

    Check(miscomposed == 0, "After Motion Blur translucency lies over the blurred color");
}

void RunCase(graphics::Device& device, Allocator& allocator, render::ShaderSet& set,
             const render::MotionBlurShaders& opened, const Case& entry) noexcept {
    caseName = entry.label;
    render::RenderView view;
    view.viewToClipNoJitter = Mat4d::Identity();
    view.viewToClipNoJitter.At(2, 2) = 0.0;
    view.viewToClipNoJitter.At(3, 2) = NearPlane;
    view.viewToClipNoJitter.At(2, 3) = 1.0;
    view.viewToClipNoJitter.At(3, 3) = 0.0;
    view.post.motionBlur.amount = 1.0f;
    view.post.motionBlur.max = 40.0f;
    view.post.propagateAlpha = entry.propagateAlpha;
    view.post.antiAliasing =
        entry.temporal ? render::AntiAliasingMethod::TemporalAA : render::AntiAliasingMethod::None;
    view.motionBlurSettings.quality = 4;
    Images images(allocator);
    if (!BuildImages(entry, images)) {
        Check(false, "the case fits in memory");
        return;
    }

    Context context{allocator, set, opened, view, entry, images};
    post_test::Captures captures;
    if (post_test::RunGraph(device, allocator, &AddPasses, &context, captures, &Check)) {
        CompareImages(entry, images);
    }
}

} // namespace

uint32 RunPostChainMotionBlurChecks(const char* name, graphics::Device& device,
                                    Allocator& allocator) noexcept {
    failures = 0;
    backendName = name;
    caseName = "open";
    render::ShaderSet* set = shaders::ActiveSet();
    if (set == nullptr) {
        Check(false, "the active engine shader set is ready");
        return failures;
    }

    render::MotionBlurShaders opened;
    Check(render::OpenMotionBlur(allocator, *set, opened).IsOk() && opened.IsOpen(),
          "the motion blur shaders open");
    if (!opened.IsOpen()) {
        return failures;
    }

    const uint64 validationBefore = device.ValidationErrorCount();
    for (const Case& entry : Cases) {
        RunCase(device, allocator, *set, opened, entry);
    }

    caseName = "end";
    Check(device.WaitIdle().IsOk(), "the device idles after the post chain motion blur test");
    Check(device.ValidationErrorCount() == validationBefore,
          "the post chain motion blur test leaves no validation errors");
    printf("  [%s] %s post chain motion blur\n", failures == 0 ? "PASS" : "FAIL", name);
    return failures;
}

} // namespace sandbox

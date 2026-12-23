#include "DepthOfFieldRecombineSelfTest.h"

#include "DepthOfFieldRecombineReference.h"
#include "PostTestImages.h"
#include "SandboxShaders.h"
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Renderer/PostDepthOfField.h>
#include <Renderer/PostDepthOfFieldChain.h>
#include <Renderer/PostDepthOfFieldGather.h>
#include <Renderer/PostDepthOfFieldGpu.h>
#include <Renderer/PostDepthOfFieldRecombine.h>
#include <Renderer/RenderView.h>
#include <Renderer/RendererGpu.h>
#include <stdio.h>

namespace sandbox {

namespace {

using namespace rocks;
using dof_test::RecombinePixel;
using dof_test::RecombineSource;
using platform::PlatformMath;
using post_test::Image;

uint32 failures = 0;
const char* backendName = "";
const char* caseName = "";

void Check(bool condition, const char* what) noexcept {
    if (!condition) {
        ++failures;
        printf("  [FAIL] %s depth of field recombine (%s): %s\n", backendName, caseName, what);
    }
}

// view는 장면 텍스처 안의 사각형이고 크기가 묶음(8)의 배수가 아니다.
constexpr IntVec2 ViewSize(107, 75);
constexpr IntVec2 RectMin(5, 3);
constexpr IntVec2 BufferSize(120, 88);
constexpr IntVec2 UpsampledOutput(160, 112);
constexpr float NearPlane = 10.0f;
constexpr float FocusDistance = 200.0f;
constexpr float Fstop = 0.025f;
constexpr float MaxRadius = 0.2f;
constexpr uint32 FrameIndex = 13;

struct Case {
    const char* label;
    // 0이면 원, 1이면 곧은 날이다.
    int32 shape;
    float squeeze;
    bool alpha;
    bool temporal;
    bool upsampled;
    int32 divisor;
    int32 quality;
    bool foreground;
    bool background;
    float rejectionBoost;
};

constexpr Case Cases[] = {
    {"both layers, circle", 0, 1.0f, false, false, false, 2, 2, true, true, 0.0f},
    {"both layers, squeezed blades, 12 pairs", 1, 1.5f, false, true, false, 2, 1, true, true, 0.0f},
    {"alpha, blades, widened clamp", 1, 1.0f, true, true, false, 2, 2, true, true, 0.25f},
    {"alpha, circle, upsampled layers", 0, 1.0f, true, true, true, 2, 1, true, true, 0.0f},
    {"stretched blades past the LUT", 1, 0.375f, false, false, false, 2, 2, false, true, 0.0f},
    {"foreground only, upsampled layers", 0, 1.0f, false, true, true, 2, 2, true, false, 0.0f},
    {"slight blur only", 0, 1.0f, false, false, false, 2, 2, false, false, 0.0f},
    {"full resolution layers, blades", 1, 1.0f, false, false, false, 1, 2, true, true, 0.0f},
    {"no full resolution gather", 0, 1.0f, false, true, false, 2, 0, true, true, 0.0f},
    {"no full resolution gather, alpha, background only", 0, 1.0f, true, false, false, 2, 0, false,
     true, 0.0f},
    {"no full resolution gather, foreground only", 0, 1.0f, false, false, false, 1, 0, true, false,
     0.0f}};

float RoundHalf(float value) noexcept {
    return PlatformMath::HalfToFloat(PlatformMath::FloatToHalf(value));
}

// 픽셀마다 정해진 [0, 1) 값이다.
float Noise(int32 x, int32 y, uint32 channel) noexcept {
    uint32 value = static_cast<uint32>(x) * 73856093u ^ static_cast<uint32>(y) * 19349663u ^
                   (channel + 1u) * 83492791u;
    value ^= value >> 13;
    value *= 1274126177u;
    value ^= value >> 16;
    return static_cast<float>(value & 1023u) / 1024.0f;
}

// view 픽셀의 CoC(gather 픽셀)다. 큰 띠와 작은 조각이 섞여 앞·뒤·초점이 서로 이웃한다.
float SceneCoc(int32 x, int32 y) noexcept {
    constexpr float Levels[] = {0.0f, 0.375f, 0.875f, 1.625f, 2.625f, 5.0f};
    constexpr int32 LevelCount = 6;
    if (x < 24 && y < 24) {
        return 0.0f;
    }

    const int32 band = (x / 13 + y / 11 * 5) % LevelCount;
    const bool speck = (x / 3 + y / 2 * 7) % 9 == 0;
    const float level = Levels[speck ? (band + 2) % LevelCount : band];
    return (x / 20 + y / 17) % 2 == 0 ? level : -level;
}

struct Outputs {
    explicit Outputs(Allocator& allocator) noexcept
        : sceneColor(allocator), sceneDepth(allocator), setupFull(allocator), foreground(allocator),
          foregroundAlpha(allocator), holes(allocator), holesAlpha(allocator), slight(allocator),
          background(allocator), backgroundAlpha(allocator), pixelToCoc(allocator),
          result(allocator) {
    }

    Image sceneColor;
    Image sceneDepth;
    Image setupFull;
    Image foreground;
    Image foregroundAlpha;
    Image holes;
    Image holesAlpha;
    Image slight;
    Image background;
    Image backgroundAlpha;
    Image pixelToCoc;
    Image result;
};

// 그 CoC가 되는 깊이다(얇은 렌즈 식의 역).
float DeviceZOf(const render::DepthOfFieldPlan& plan, const render::DepthOfFieldCocModel& model,
                float coc) noexcept {
    const float ratio = coc / (model.infinityRadius * plan.gatherBasis);
    return NearPlane * (1.0f - ratio) / model.focusDistance;
}

bool BuildScene(const Case& entry, const render::DepthOfFieldPlan& plan,
                const render::DepthOfFieldCocModel& model, Outputs& out) noexcept {
    if (!out.sceneColor.Resize(BufferSize, true) || !out.sceneDepth.Resize(BufferSize, false) ||
        !out.setupFull.Resize(plan.fullSize, true)) {
        return false;
    }

    for (int32 y = 0; y < BufferSize.y; ++y) {
        for (int32 x = 0; x < BufferSize.x; ++x) {
            const IntVec2 at(x - RectMin.x, y - RectMin.y);
            const bool inside =
                at.x >= 0 && at.y >= 0 && at.x < plan.fullSize.x && at.y < plan.fullSize.y;
            // 사각형 밖은 읽으면 드러나는 값이다.
            const float coc = inside ? SceneCoc(at.x, at.y) : 2.0f;
            out.sceneDepth.Set(x, y, 0, DeviceZOf(plan, model, coc));
            for (uint32 channel = 0; channel < 3; ++channel) {
                const float value = inside ? RoundHalf(Noise(at.x, at.y, channel) * 4.0f) : 500.0f;
                out.sceneColor.Set(x, y, channel, value);
                if (inside) {
                    out.setupFull.Set(at.x, at.y, channel, value);
                }
            }

            const float transmittance =
                entry.alpha ? PlatformMath::Floor(Noise(at.x / 3, at.y / 3, 3) * 5.0f) / 4.0f
                            : 1.0f;
            out.sceneColor.Set(x, y, 3, math::Min(transmittance, 1.0f));
            if (inside) {
                out.setupFull.Set(at.x, at.y, 3, RoundHalf(coc / plan.EncodedToGather()));
            }
        }
    }

    return true;
}

// 층마다 완만한 기울기와, 비었거나 가득 찬 구역을 둔다. scale은 불투명도(더하는 색에 곱해진 몫)다.
bool BuildLayers(const Case& entry, const render::DepthOfFieldPlan& plan, Outputs& out) noexcept {
    const IntVec2 size = plan.gatherSize;
    const bool sized =
        (!plan.gatherForeground || (out.foreground.Resize(size, true) &&
                                    (!entry.alpha || out.foregroundAlpha.Resize(size, false)))) &&
        (!plan.gatherHoleFilling ||
         (out.holes.Resize(size, true) && (!entry.alpha || out.holesAlpha.Resize(size, false)))) &&
        (!plan.gatherSlightOutOfFocus || out.slight.Resize(size, true)) &&
        (!plan.gatherBackground || (out.background.Resize(size, true) &&
                                    (!entry.alpha || out.backgroundAlpha.Resize(size, false))));
    if (!sized) {
        return false;
    }

    // color = 바탕색 × scale이고, 알파 view가 아니면 그 알파가 층 알파다.
    const auto write = [&](Image& color, Image& alpha, int32 x, int32 y, float base, float scale,
                           float layerAlpha) noexcept {
        for (uint32 channel = 0; channel < 4; ++channel) {
            const float value =
                channel < 3 ? base * (1.0f + 0.25f * static_cast<float>(channel)) : 0.75f;
            color.Set(x, y, channel, RoundHalf(value * scale));
        }

        if (entry.alpha) {
            alpha.Set(x, y, 0, layerAlpha);
        } else {
            color.Set(x, y, 3, RoundHalf(layerAlpha));
        }
    };
    for (int32 y = 0; y < size.y; ++y) {
        for (int32 x = 0; x < size.x; ++x) {
            const float u = static_cast<float>(x) / static_cast<float>(size.x);
            const float v = static_cast<float>(y) / static_cast<float>(size.y);
            if (plan.gatherForeground) {
                const float covered = v < 0.35f ? 0.0f : v > 0.85f ? 1.0f : 0.2f + 0.5f * v;
                write(out.foreground, out.foregroundAlpha, x, y, 1.0f + 0.5f * u, covered, covered);
            }

            if (plan.gatherHoleFilling) {
                const float transmittance = u + v < 0.7f ? 1.0f : 0.3f + 0.25f * u;
                write(out.holes, out.holesAlpha, x, y, 0.5f + 0.5f * v, 1.0f - transmittance,
                      transmittance);
            }

            if (plan.gatherBackground) {
                const float validity = u > 0.65f ? 0.0f : u < 0.25f ? 1.0f : 0.4f + 0.3f * v;
                write(out.background, out.backgroundAlpha, x, y, 2.0f - u, validity, validity);
            }

            if (plan.gatherSlightOutOfFocus) {
                for (uint32 channel = 0; channel < 4; ++channel) {
                    const float value = Noise(x / 2, y / 2, channel + 8);
                    out.slight.Set(x, y, channel, channel < 3 ? value * 4.0f : value);
                }
            }
        }
    }

    return true;
}

struct Context {
    graphics::Device& device;
    Allocator& allocator;
    render::ShaderSet& set;
    const render::DepthOfFieldShaders& opened;
    const render::DepthOfFieldPlan& plan;
    const render::DepthOfFieldCocModel& model;
    const render::DepthOfFieldBokehModel& bokeh;
    const render::RenderView& view;
    const Case& entry;
    Outputs& out;
};

void CheckRejected(const Context& context, render::RenderGraph& graph, render::PipelineCache& cache,
                   const render::DepthOfFieldRecombineInputs& inputs) noexcept {
    render::DepthOfFieldPlan disabled = context.plan;
    disabled.enabled = false;
    render::DepthOfFieldRecombineInputs bad[6] = {inputs, inputs, inputs, inputs, inputs, inputs};
    bad[0].plan = &disabled;
    bad[1].sceneDepth = render::GraphTexture{};
    bad[2].bufferSize = ViewSize;
    bad[3].depthTransform.z = 0.0f;
    bad[4].bokeh = nullptr;
    bad[5].viewRectMin = IntVec2(-1, 0);
    bool rejected = true;
    for (const render::DepthOfFieldRecombineInputs& entry : bad) {
        auto added =
            render::AddDepthOfFieldRecombinePass(graph, cache, context.set, context.opened, entry);
        rejected &= !added && added.Error() == ErrorCode::InvalidArgument;
    }

    render::DepthOfFieldRecombineInputs missing = inputs;
    missing.layers = render::DepthOfFieldGatherLayers{};
    const render::DepthOfFieldPlan& plan = context.plan;
    if (plan.gatherForeground || plan.gatherBackground || plan.gatherSlightOutOfFocus) {
        auto added = render::AddDepthOfFieldRecombinePass(graph, cache, context.set, context.opened,
                                                          missing);
        rejected &= !added && added.Error() == ErrorCode::InvalidArgument;
    }

    Check(rejected, "incomplete recombine inputs are rejected with InvalidArgument");
}

bool AddRecombine(void* user, render::RenderGraph& graph, render::PipelineCache& cache,
                  post_test::Captures& captures) noexcept {
    Context& context = *static_cast<Context*>(user);
    const render::DepthOfFieldPlan& plan = context.plan;
    Outputs& out = context.out;
    render::DepthOfFieldRecombineInputs inputs;
    render::DepthOfFieldGatherLayers& layers = inputs.layers;
    struct Item {
        const Image* image;
        const char* name;
        render::GraphTexture* texture;
    };

    const Item items[] = {
        {&out.sceneColor, "DepthOfFieldTestSceneColor", &inputs.sceneColor},
        {&out.sceneDepth, "DepthOfFieldTestSceneDepth", &inputs.sceneDepth},
        {&out.setupFull, "DepthOfFieldTestSetup", &inputs.setupFull},
        {&out.foreground, "DepthOfFieldTestForeground", &layers.foreground.color},
        {&out.foregroundAlpha, "DepthOfFieldTestForegroundAlpha", &layers.foreground.alpha},
        {&out.holes, "DepthOfFieldTestHoles", &layers.holeFilling.color},
        {&out.holesAlpha, "DepthOfFieldTestHolesAlpha", &layers.holeFilling.alpha},
        {&out.slight, "DepthOfFieldTestSlight", &layers.slightOutOfFocus.color},
        {&out.background, "DepthOfFieldTestBackground", &layers.background.color},
        {&out.backgroundAlpha, "DepthOfFieldTestBackgroundAlpha", &layers.background.alpha}};
    for (const Item& item : items) {
        if (item.image->Present() &&
            !post_test::Upload(graph, context.allocator, *item.image, item.name, *item.texture)) {
            return false;
        }
    }

    auto luts = render::AddDepthOfFieldBokehLutPasses(graph, cache, context.set, context.opened,
                                                      plan, context.bokeh);
    if (!luts) {
        return false;
    }

    inputs.viewRectMin = RectMin;
    inputs.bufferSize = BufferSize;
    inputs.depthTransform =
        render::ComputeInvDeviceZToWorldZTransform(context.view.viewToClipNoJitter);
    inputs.jitter = context.view.temporalJitter;
    inputs.frameIndex = FrameIndex;
    inputs.historyRejectionBoost = context.entry.rejectionBoost;
    inputs.plan = &plan;
    inputs.model = &context.model;
    inputs.bokeh = &context.bokeh;
    inputs.luts = luts.Value();
    CheckRejected(context, graph, cache, inputs);
    auto recombined =
        render::AddDepthOfFieldRecombinePass(graph, cache, context.set, context.opened, inputs);
    if (!recombined) {
        return false;
    }

    constexpr int32 LutSide = static_cast<int32>(render::DepthOfFieldBokehLutSize);
    bool added =
        captures.Add(luts.Value().pixelToCoc, out.pixelToCoc, IntVec2(LutSide, LutSide), true);
    added &= captures.Add(recombined.Value(), out.result, BufferSize, true);
    return added;
}

void Compare(const Case& entry, const render::DepthOfFieldPlan& plan, const RecombineSource& source,
             const Outputs& out) noexcept {
    uint32 compared = 0;
    uint32 gathered = 0;
    uint32 mismatches = 0;
    bool outside = true;
    for (int32 y = 0; y < BufferSize.y; ++y) {
        for (int32 x = 0; x < BufferSize.x; ++x) {
            const IntVec2 at(x - RectMin.x, y - RectMin.y);
            if (at.x < 0 || at.y < 0 || at.x >= plan.fullSize.x || at.y >= plan.fullSize.y) {
                outside &= out.result.At(x, y, 0) == render::RendererSceneColorClear.r &&
                           out.result.At(x, y, 3) == render::RendererSceneColorClear.a;
            }
        }
    }

    for (int32 groupY = 0; groupY * 8 < plan.fullSize.y; ++groupY) {
        for (int32 groupX = 0; groupX * 8 < plan.fullSize.x; ++groupX) {
            const float tileCoc = dof_test::RecombineTileCoc(source, IntVec2(groupX, groupY));
            const int32 endX = math::Min((groupX + 1) * 8, plan.fullSize.x);
            const int32 endY = math::Min((groupY + 1) * 8, plan.fullSize.y);
            for (int32 y = groupY * 8; y < endY; ++y) {
                for (int32 x = groupX * 8; x < endX; ++x) {
                    const RecombinePixel expected =
                        dof_test::RecombineReference(source, IntVec2(x, y), tileCoc);
                    if (expected.ambiguous) {
                        continue;
                    }

                    ++compared;
                    gathered += expected.gathered ? 1u : 0u;
                    bool matches = true;
                    for (uint32 channel = 0; channel < 4; ++channel) {
                        const float actual = out.result.At(RectMin.x + x, RectMin.y + y, channel);
                        const float wanted = expected.color[channel];
                        matches &=
                            math::Abs(actual - wanted) <= 6.0e-3f * (1.0f + math::Abs(wanted));
                    }

                    if (!matches && mismatches++ < 4) {
                        printf("    %s (%d, %d): got %.5g %.5g %.5g %.5g, expected %.5g %.5g %.5g "
                               "%.5g\n",
                               entry.label, x, y,
                               double{out.result.At(RectMin.x + x, RectMin.y + y, 0)},
                               double{out.result.At(RectMin.x + x, RectMin.y + y, 1)},
                               double{out.result.At(RectMin.x + x, RectMin.y + y, 2)},
                               double{out.result.At(RectMin.x + x, RectMin.y + y, 3)},
                               double{expected.color[0]}, double{expected.color[1]},
                               double{expected.color[2]}, double{expected.color[3]});
                    }
                }
            }
        }
    }

    const uint32 total = static_cast<uint32>(plan.fullSize.x * plan.fullSize.y);
    Check(outside, "pixels outside the view keep the scene color clear value");
    Check(mismatches == 0, "the recombined color matches the CPU reference");
    Check(compared * 4 >= total * 3, "most pixels have an unambiguous reference");
    Check((gathered > 0) == (plan.recombineQuality > 0),
          "only plans with a recombine quality gather at full resolution");
    if (mismatches > 0) {
        printf("    %s: %u of %u pixels differ\n", entry.label, mismatches, compared);
    }
}

render::ViewDesc MakeDesc(const Case& entry) noexcept {
    render::ViewDesc desc;
    desc.id = render::ViewId{SlotHandle{0, 1}};
    desc.horizontalFov = math::Pi<double> / 6.0;
    desc.nearPlane = NearPlane;
    desc.renderSize = ViewSize;
    desc.viewRectMin = RectMin;
    desc.bufferSize = BufferSize;
    desc.post.cameraFstop = Fstop;
    desc.post.propagateAlpha = entry.alpha;
    render::PostDepthOfFieldSettings& lens = desc.post.depthOfField;
    lens.focalDistance = FocusDistance;
    lens.squeezeFactor = entry.squeeze;
    // f-stop이 최소 f-stop 이하면 원이고, 최소가 0이면 곧은 날이다.
    lens.minFstop = entry.shape == 0 ? Fstop : 0.0f;
    render::ViewDepthOfFieldSettings& settings = desc.depthOfFieldSettings;
    settings.gatherResolutionDivisor = entry.divisor;
    settings.recombineQuality = entry.quality;
    settings.scatterForegroundCompositing = 0;
    settings.scatterBackgroundCompositing = 0;
    settings.maxForegroundRadius = MaxRadius;
    settings.maxBackgroundRadius = MaxRadius;
    return desc;
}

// 시간 AA view로 바꾼다(jitter와 upsampling만 — TAA는 돌리지 않는다).
void MakeTemporal(render::RenderView& view, bool upsampled) noexcept {
    view.temporalAA = true;
    view.temporalJitter = Vec2(0.3125f, -0.1875f);
    if (upsampled) {
        view.temporalUpsampling = true;
        view.outputSize = UpsampledOutput;
    }
}

void RunCase(graphics::Device& device, Allocator& allocator, render::ShaderSet& set,
             const render::DepthOfFieldShaders& opened, const Case& entry) noexcept {
    caseName = entry.label;
    auto made = render::MakeRenderView(MakeDesc(entry));
    Check(made.IsOk(), "the depth of field recombine test view is valid");
    if (!made) {
        return;
    }

    render::RenderView view = made.Value();
    if (entry.temporal) {
        MakeTemporal(view, entry.upsampled);
    }

    const render::DepthOfFieldCocModel model = render::MakeDepthOfFieldCocModel(view);
    const render::DepthOfFieldBokehModel bokeh =
        render::MakeDepthOfFieldBokehModel(view.post.depthOfField, view.post.cameraFstop);
    render::DepthOfFieldPlan plan = render::PlanDepthOfField(view, model);
    const bool planned = plan.enabled && plan.gatherForeground && plan.gatherBackground &&
                         plan.recombineQuality == entry.quality && plan.divisor == entry.divisor;
    Check(planned, "the plan blurs both layers with the recombine quality of the case");
    // 이 시험은 층을 손으로 만들므로 case가 뺀 층은 계획에서 지운다.
    plan.gatherForeground = entry.foreground;
    plan.gatherBackground = entry.background;
    plan.gatherHoleFilling = plan.gatherHoleFilling && entry.foreground;
    Outputs out(allocator);
    if (!planned || !BuildScene(entry, plan, model, out) || !BuildLayers(entry, plan, out)) {
        Check(false, "the depth of field recombine case is ready");
        return;
    }

    Context context{device, allocator, set, opened, plan, model, bokeh, view, entry, out};
    post_test::Captures captures;
    if (!post_test::RunGraph(device, allocator, &AddRecombine, &context, captures, &Check)) {
        return;
    }

    const bool shaped = entry.shape != 0 && entry.quality > 0;
    Check(out.pixelToCoc.Present() == shaped, "shaped apertures make the pixel to CoC LUT");
    if (out.pixelToCoc.Present() != shaped) {
        return;
    }

    const auto present = [](const Image& image) noexcept {
        return image.Present() ? &image : nullptr;
    };
    RecombineSource source;
    source.color = entry.quality > 0 && !entry.alpha ? &out.setupFull : &out.sceneColor;
    source.depth = &out.sceneDepth;
    source.pixelToCoc = present(out.pixelToCoc);
    source.foreground = present(out.foreground);
    source.foregroundAlpha = present(out.foregroundAlpha);
    source.holes = present(out.holes);
    source.holesAlpha = present(out.holesAlpha);
    source.slight = present(out.slight);
    source.background = present(out.background);
    source.backgroundAlpha = present(out.backgroundAlpha);
    source.plan = &plan;
    source.model = &model;
    source.rectMin = RectMin;
    source.jitter = view.temporalJitter;
    source.nearPlane = NearPlane;
    source.squeeze = entry.squeeze;
    source.rejectionBoost = entry.rejectionBoost;
    source.frameIndex = FrameIndex;
    Compare(entry, plan, source, out);
}

// ---- 전체 사슬 ----

struct ChainCase {
    const char* label;
    // 참이면 모든 픽셀이 초점 면이고 색이 픽셀마다 다르다. 거짓이면 깊이가 섞인 한 색 장면이다.
    bool focused;
    bool temporal;
    bool alpha;
    bool scatters;
};

constexpr ChainCase ChainCases[] = {
    {"chain, scene in focus", true, false, false, true},
    {"chain, uniform color", false, false, false, true},
    {"chain, uniform color, two temporal frames", false, true, false, false},
    {"chain, uniform color, alpha", false, true, true, true}};

constexpr float UniformColor[4] = {1.0f, 0.5f, 2.0f, 0.0f};

struct ChainContext {
    graphics::Device& device;
    Allocator& allocator;
    render::ShaderSet& set;
    const render::DepthOfFieldShaders& opened;
    const render::RenderView& view;
    const ChainCase& entry;
    Image& color;
    Image& depth;
    Image& result;
};

bool AddChain(void* user, render::RenderGraph& graph, render::PipelineCache& cache,
              post_test::Captures& captures) noexcept {
    ChainContext& context = *static_cast<ChainContext*>(user);
    render::DepthOfFieldChainInputs inputs;
    if (!post_test::Upload(graph, context.allocator, context.color, "DepthOfFieldTestSceneColor",
                           inputs.sceneColor) ||
        !post_test::Upload(graph, context.allocator, context.depth, "DepthOfFieldTestSceneDepth",
                           inputs.sceneDepth)) {
        return false;
    }

    inputs.view = &context.view;
    inputs.bufferSize = BufferSize;
    // 흐림이 거의 없는 렌즈는 입력을 그대로 준다.
    render::RenderView sharp = context.view;
    sharp.post.cameraFstop = 1.0e6f;
    render::DepthOfFieldChainInputs unchanged = inputs;
    unchanged.view = &sharp;
    auto kept = render::AddDepthOfFieldPasses(graph, context.device, cache, context.set,
                                              context.opened, unchanged);
    Check(kept.IsOk() && kept.Value().sceneColor == inputs.sceneColor &&
              kept.Value().history.texture.color.IsNull(),
          "a lens without visible blur returns the input scene color");
    render::RenderView off = context.view;
    off.post.depthOfField.enabled = false;
    unchanged.view = &off;
    auto rejected = render::AddDepthOfFieldPasses(graph, context.device, cache, context.set,
                                                  context.opened, unchanged);
    Check(!rejected && rejected.Error() == ErrorCode::InvalidArgument,
          "a view with depth of field off is rejected");
    auto drawn = render::AddDepthOfFieldPasses(graph, context.device, cache, context.set,
                                               context.opened, inputs);
    if (!drawn) {
        return false;
    }

    const bool history = !drawn.Value().history.texture.color.IsNull();
    Check(history == context.entry.temporal, "only temporal views leave a history");
    if (history) {
        inputs.history = drawn.Value().history;
        drawn = render::AddDepthOfFieldPasses(graph, context.device, cache, context.set,
                                              context.opened, inputs);
        if (!drawn) {
            return false;
        }
    }

    return captures.Add(drawn.Value().sceneColor, context.result, BufferSize, true);
}

void RunChainCase(graphics::Device& device, Allocator& allocator, render::ShaderSet& set,
                  const render::DepthOfFieldShaders& opened, const ChainCase& entry) noexcept {
    caseName = entry.label;
    const Case lens{entry.label, 1,    1.0f, entry.alpha, entry.temporal, false, 2,
                    2,           true, true, 0.0f};
    render::ViewDesc desc = MakeDesc(lens);
    if (entry.scatters) {
        desc.depthOfFieldSettings.scatterForegroundCompositing = 1;
        desc.depthOfFieldSettings.scatterBackgroundCompositing = 2;
    }

    auto made = render::MakeRenderView(desc);
    Check(made.IsOk(), "the depth of field chain test view is valid");
    if (!made) {
        return;
    }

    render::RenderView view = made.Value();
    if (entry.temporal) {
        MakeTemporal(view, false);
    }

    const render::DepthOfFieldCocModel model = render::MakeDepthOfFieldCocModel(view);
    const render::DepthOfFieldPlan plan = render::PlanDepthOfField(view, model);
    Image color(allocator);
    Image depth(allocator);
    Image result(allocator);
    if (!color.Resize(BufferSize, true) || !depth.Resize(BufferSize, false)) {
        Check(false, "the depth of field chain images fit in memory");
        return;
    }

    for (int32 y = 0; y < BufferSize.y; ++y) {
        for (int32 x = 0; x < BufferSize.x; ++x) {
            const float coc =
                entry.focused ? 0.0f
                              : SceneCoc(math::Max(x - RectMin.x, 0), math::Max(y - RectMin.y, 0));
            depth.Set(x, y, 0, DeviceZOf(plan, model, coc));
            for (uint32 channel = 0; channel < 4; ++channel) {
                const float value = entry.focused && channel < 3
                                        ? RoundHalf(Noise(x, y, channel) * 4.0f)
                                        : UniformColor[channel];
                color.Set(x, y, channel, value);
            }
        }
    }

    ChainContext context{device, allocator, set, opened, view, entry, color, depth, result};
    post_test::Captures captures;
    if (!post_test::RunGraph(device, allocator, &AddChain, &context, captures, &Check) ||
        !result.Present()) {
        return;
    }

    // 초점 면은 그대로고, 한 색 장면은 흐려도 그 색이다.
    const float tolerance = entry.focused ? 2.0e-3f : 1.0e-2f;
    float worst = 0.0f;
    for (int32 y = 0; y < ViewSize.y; ++y) {
        for (int32 x = 0; x < ViewSize.x; ++x) {
            for (uint32 channel = 0; channel < (entry.alpha ? 4u : 3u); ++channel) {
                const float wanted = color.At(RectMin.x + x, RectMin.y + y, channel);
                const float actual = result.At(RectMin.x + x, RectMin.y + y, channel);
                const float difference = math::Abs(actual - wanted) / (1.0f + math::Abs(wanted));
                // NaN도 실패다.
                worst = difference <= worst ? worst : difference;
            }
        }
    }

    const bool kept = worst <= tolerance;
    if (!kept) {
        printf("    %s: worst relative difference %.5g\n", entry.label, double{worst});
    }

    Check(kept, entry.focused ? "a scene in focus passes through unchanged"
                              : "a scene of one color keeps that color when blurred");
}

} // namespace

uint32 RunDepthOfFieldRecombineChecks(const char* name, graphics::Device& device,
                                      Allocator& allocator) noexcept {
    failures = 0;
    backendName = name;
    caseName = "open";
    render::ShaderSet* set = shaders::ActiveSet();
    if (set == nullptr) {
        Check(false, "the active engine shader set is ready");
        return failures;
    }

    render::DepthOfFieldShaders opened;
    Check(render::OpenDepthOfField(allocator, *set, opened).IsOk() && opened.IsOpen(),
          "the depth of field shaders open");
    if (!opened.IsOpen()) {
        return failures;
    }

    const uint64 validationBefore = device.ValidationErrorCount();
    for (const Case& entry : Cases) {
        RunCase(device, allocator, *set, opened, entry);
    }

    for (const ChainCase& entry : ChainCases) {
        RunChainCase(device, allocator, *set, opened, entry);
    }

    caseName = "end";
    Check(device.WaitIdle().IsOk(), "the device idles after the depth of field recombine test");
    Check(device.ValidationErrorCount() == validationBefore,
          "the depth of field recombine test leaves no validation errors");
    printf("  [%s] %s depth of field recombine\n", failures == 0 ? "PASS" : "FAIL", name);
    return failures;
}

} // namespace sandbox

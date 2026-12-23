#include "VisualizeMotionSelfTest.h"

#include "PostTestImages.h"
#include "SandboxShaders.h"
#include "VisualizeMotionReference.h"
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Renderer/PostChainGpu.h>
#include <Renderer/PostVisualizeMotionGpu.h>
#include <Renderer/RendererGpu.h>
#include <stdio.h>

namespace sandbox {

namespace {

using namespace rocks;
using post_test::Image;
using visualize_motion_test::Source;

uint32 failures = 0;
const char* backendName = "";
const char* caseName = "";

void Check(bool condition, const char* what) noexcept {
    if (!condition) {
        ++failures;
        printf("  [FAIL] %s visualize motion (%s): %s\n", backendName, caseName, what);
    }
}

constexpr IntVec2 RenderSize(192, 144);
constexpr IntVec2 UpsampledSize(288, 216);
constexpr IntVec2 PreviousSize(160, 120);
constexpr IntVec2 RectMin(6, 4);
constexpr IntVec2 Extent(208, 152);
constexpr double NearPlane = 10.0;
constexpr float NotWritten = 65504.0f;
// 화면 밖 texel의 깊이다. 읽으면 움직임이 크게 달라진다.
constexpr float OutsideDeviceZ = 0.9f;
// 출력은 8 bit이고, 화살표·격자의 경계 픽셀은 float 오차로 갈릴 수 있다.
constexpr float ColorTolerance = 2.5f / 255.0f;
constexpr double AllowedMismatch = 0.01;

struct Case {
    const char* label;
    int32 mode;
    bool debugInformation;
    bool orthographic;
    bool velocity;
    // 출력이 깊이보다 크다(temporal upsampling).
    bool upsampled;
};

constexpr Case Cases[] = {{"arrows", 0, false, false, true, false},
                          {"arrows on the world grid", 0, true, false, true, false},
                          {"direction colors", 1, false, false, true, false},
                          {"speed colors", 2, false, false, true, false},
                          {"orthographic", 2, false, true, true, false},
                          {"camera motion only", 0, false, false, false, false},
                          {"upsampled", 1, false, false, true, true}};

struct Images {
    explicit Images(Allocator& allocator) noexcept
        : depth(allocator), velocity(allocator), scene(allocator), color(allocator),
          previous(allocator), motionBlur(allocator), reprojection(allocator), chainBlur(allocator),
          chainReprojection(allocator), chainColor(allocator) {
    }

    Image depth;
    Image velocity;
    // 사슬 입력 장면 색(깊이와 같은 extent)이다.
    Image scene;
    Image color;
    Image previous;
    Image motionBlur;
    Image reprojection;
    Image chainBlur;
    Image chainReprojection;
    Image chainColor;
};

float Half(float value) noexcept {
    return platform::PlatformMath::HalfToFloat(platform::PlatformMath::FloatToHalf(value));
}

// 줄무늬 색이다. 채널마다 주기가 달라 자리가 어긋나면 드러난다.
void FillPattern(Image& image, int32 shift) noexcept {
    const IntVec2 size = image.Size();
    for (int32 y = 0; y < size.y; ++y) {
        for (int32 x = 0; x < size.x; ++x) {
            const float values[4] = {static_cast<float>((x + shift) % 24) / 24.0f,
                                     static_cast<float>((y + 2 * shift) % 18) / 18.0f,
                                     static_cast<float>((x + y) % 40) / 40.0f,
                                     static_cast<float>((x + 3 * y + shift) % 32) / 32.0f};
            for (uint32 channel = 0; channel < 4; ++channel) {
                image.Set(x, y, channel, Half(values[channel]));
            }
        }
    }
}

// 위쪽은 velocity pass가 쓴 픽셀(왼쪽 카메라 움직임, 가운데 물체 움직임, 오른쪽 정지), 아래쪽은
// 쓰지 않은 픽셀이다. 깊이는 줄마다 멀어지고 오른쪽 아래는 하늘이다.
bool BuildImages(IntVec2 outputSize, Images& out) noexcept {
    if (!out.depth.Resize(Extent, false) || !out.velocity.Resize(Extent, true) ||
        !out.scene.Resize(Extent, true) || !out.color.Resize(outputSize, true) ||
        !out.previous.Resize(PreviousSize, true)) {
        return false;
    }

    for (int32 y = 0; y < Extent.y; ++y) {
        for (int32 x = 0; x < Extent.x; ++x) {
            const int32 localX = x - RectMin.x;
            const int32 localY = y - RectMin.y;
            const bool inside =
                localX >= 0 && localY >= 0 && localX < RenderSize.x && localY < RenderSize.y;
            const bool sky = localX >= 160 && localY >= 100;
            const double surface = 200.0 + 4.0 * localY + 0.5 * localX;
            const float deviceZ = sky ? 0.0f : static_cast<float>(NearPlane / surface);
            out.depth.Set(x, y, 0, inside ? deviceZ : OutsideDeviceZ);
            const bool written = inside && localX >= 48 && localY < 96;
            const bool moving = localX < 136;
            out.velocity.Set(x, y, 0,
                             !written ? NotWritten
                             : moving ? Half(-13.0f / static_cast<float>(RenderSize.x))
                                      : 0.0f);
            out.velocity.Set(x, y, 1,
                             written && moving ? Half((localY < 48 ? 7.0f : -10.0f) /
                                                      static_cast<float>(RenderSize.y))
                                               : 0.0f);
            out.velocity.Set(x, y, 2, 0.0f);
            out.velocity.Set(x, y, 3, 0.0f);
        }
    }

    FillPattern(out.scene, 5);
    FillPattern(out.color, 0);
    FillPattern(out.previous, 11);
    return true;
}

// 원점 카메라(view +Z 전방, tan 반각 1)가 한 프레임에 옆으로 옮긴 행렬이다.
struct Matrices {
    Mat4d clipToPrevClip;
    Mat4d clipToTranslatedWorld;
};

Matrices MakeMatrices() noexcept {
    Mat4d project = Mat4d::Identity();
    project.At(2, 2) = 0.0;
    project.At(3, 2) = NearPlane;
    project.At(2, 3) = 1.0;
    project.At(3, 3) = 0.0;
    Mat4d unproject = Mat4d::Identity();
    unproject.At(2, 2) = 0.0;
    unproject.At(3, 2) = 1.0;
    unproject.At(2, 3) = 1.0 / NearPlane;
    unproject.At(3, 3) = 0.0;
    return Matrices{unproject * Mat4d::Translation(Vec3d(31.0, -17.0, 0.0)) * project, unproject};
}

struct Context {
    Allocator& allocator;
    render::ShaderSet& set;
    const Source& source;
    const render::MotionBlurVisualization& visualization;
    IntVec2 size;
    Images& images;
    // 그래프 실행이 자원 지도를 읽으므로 실행이 끝날 때까지 여기 둔다.
    render::PostChainShaders chain{};
    render::VisualizeMotionShaders motion{};
};

render::GraphTexture CreateTarget(render::RenderGraph& graph, IntVec2 size,
                                  graphics::PixelFormat format) noexcept {
    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(size.x);
    desc.height = static_cast<uint32>(size.y);
    desc.format = format;
    desc.usage = graphics::TextureUsage::RenderTarget;
    auto texture = graph.CreateTexture(desc, "VisualizeMotionTestTarget");
    return texture ? texture.Value() : render::GraphTexture{};
}

struct Uploaded {
    render::VisualizeMotionSource source;
    render::GraphTexture previous;
};

bool UploadSource(Context& context, render::RenderGraph& graph, Uploaded& out) noexcept {
    const Source& source = context.source;
    if (!post_test::Upload(graph, context.allocator, *source.depth, "VisualizeMotionTestDepth",
                           out.source.depth) ||
        (source.velocity != nullptr &&
         !post_test::Upload(graph, context.allocator, *source.velocity,
                            "VisualizeMotionTestVelocity", out.source.velocity))) {
        return false;
    }

    out.source.rectMin = source.rectMin;
    out.source.rectSize = source.rectSize;
    out.source.clipToPrevClip = source.clipToPrevClip;
    out.source.orthographic = source.orthographic;
    return post_test::Upload(graph, context.allocator, context.images.previous,
                             "VisualizeMotionTestPrevious", out.previous);
}

bool AddPasses(void* user, render::RenderGraph& graph, render::PipelineCache& cache,
               post_test::Captures& captures) noexcept {
    Context& context = *static_cast<Context*>(user);
    Uploaded uploaded;
    render::VisualizeReprojectionInputs inputs;
    render::VisualizeMotionShaders& opened = context.motion;
    if (!UploadSource(context, graph, uploaded) ||
        !post_test::Upload(graph, context.allocator, context.images.color,
                           "VisualizeMotionTestColor", inputs.color) ||
        !render::OpenVisualizeMotion(context.set, opened)) {
        return false;
    }

    inputs.previous = uploaded.previous;
    inputs.previousSize = PreviousSize;
    const render::GraphTexture blur = CreateTarget(graph, context.size, render::PostLdrFormat);
    const render::GraphTexture reprojection =
        CreateTarget(graph, context.size, render::PostLdrFormat);
    return render::AddVisualizeMotionBlurPass(graph, cache, opened, uploaded.source,
                                              context.visualization, blur, context.size)
               .IsOk() &&
           render::AddVisualizeReprojectionPass(graph, cache, opened, uploaded.source, inputs,
                                                reprojection, context.size)
               .IsOk() &&
           captures.AddLdr(blur, context.images.motionBlur, context.size) &&
           captures.AddLdr(reprojection, context.images.reprojection, context.size);
}

bool Near(const float* got, const float* expected, uint32 channels) noexcept {
    bool near = true;
    for (uint32 channel = 0; channel < channels; ++channel) {
        near &=
            math::Abs(got[channel] - math::Clamp(expected[channel], 0.0f, 1.0f)) <= ColorTolerance;
    }

    return near;
}

void CompareImages(const Context& context) noexcept {
    const Images& images = context.images;
    uint32 compared = 0;
    uint32 blurMismatches = 0;
    uint32 reprojectionMismatches = 0;
    uint32 arrows = 0;
    uint32 written = 0;
    for (int32 y = 0; y < context.size.y; ++y) {
        for (int32 x = 0; x < context.size.x; ++x) {
            const visualize_motion_test::MotionBlurPixel blur =
                visualize_motion_test::MotionBlurReference(context.source, context.visualization,
                                                           context.size, x, y);
            const visualize_motion_test::ReprojectionPixel reprojection =
                visualize_motion_test::ReprojectionReference(context.source, images.color,
                                                             images.previous, x, y);
            ++compared;
            arrows += blur.arrow > 0.5f ? 1u : 0u;
            written += blur.written ? 1u : 0u;
            const float expected[4] = {blur.color.x, blur.color.y, blur.color.z, 1.0f};
            const bool compares = !(blur.sky && context.visualization.debugInformation);
            blurMismatches +=
                compares && !Near(images.motionBlur.Texel(x, y), expected, 4) ? 1u : 0u;
            reprojectionMismatches +=
                !Near(images.reprojection.Texel(x, y), reprojection.color, 4) ? 1u : 0u;
        }
    }

    const uint32 allowed = static_cast<uint32>(compared * AllowedMismatch);
    if (blurMismatches > allowed || reprojectionMismatches > allowed) {
        printf("    %u motion blur and %u reprojection pixels of %u differ\n", blurMismatches,
               reprojectionMismatches, compared);
    }

    Check(blurMismatches <= allowed, "the motion blur view matches the CPU reference");
    Check(reprojectionMismatches <= allowed, "the reprojection view matches the CPU reference");
    Check(arrows > 50, "the case draws motion arrows");
    Check((written > 0) == (context.source.velocity != nullptr) && written < compared,
          "the case has pixels with and without written velocity");
}

void RunCase(graphics::Device& device, Allocator& allocator, render::ShaderSet& set,
             const Case& entry) noexcept {
    caseName = entry.label;
    const IntVec2 size = entry.upsampled ? UpsampledSize : RenderSize;
    Images images(allocator);
    if (!BuildImages(size, images)) {
        Check(false, "the case fits in memory");
        return;
    }

    const Matrices matrices = MakeMatrices();
    Source source;
    source.depth = &images.depth;
    source.velocity = entry.velocity ? &images.velocity : nullptr;
    source.rectMin = RectMin;
    source.rectSize = RenderSize;
    source.clipToPrevClip = matrices.clipToPrevClip;
    source.orthographic = entry.orthographic;
    render::MotionBlurVisualization visualization;
    visualization.mode = entry.mode;
    visualization.debugInformation = entry.debugInformation;
    visualization.clipToTranslatedWorld = matrices.clipToTranslatedWorld;
    visualization.worldOrigin = Vec3(100.37f, -50.61f, 3001.43f);
    Context context{allocator, set, source, visualization, size, images};
    post_test::Captures captures;
    if (post_test::RunGraph(device, allocator, &AddPasses, &context, captures, &Check)) {
        CompareImages(context);
    }
}

struct ChainCase {
    const char* label;
    bool motionBlur;
    bool reprojection;
    bool previous;
    bool gammaOnly;
};

constexpr ChainCase ChainCases[] = {{"chain motion blur", true, false, false, false},
                                    {"chain reprojection", false, true, true, false},
                                    {"chain first reprojection frame", false, true, false, false},
                                    {"chain both", true, true, true, false},
                                    {"chain gamma only", true, true, true, true}};

struct ChainContext {
    Context pass;
    const ChainCase& entry;
    render::PostSettings settings;
};

void CheckChainStages(const ChainCase& entry, const render::PostChainOutputs& outputs) noexcept {
    const bool blurred = entry.motionBlur && !entry.gammaOnly;
    Check(outputs.fxaaLdr.IsNull() == blurred, "FXAA runs only without the motion blur view");
    Check(outputs.visualizeMotionBlurPixels.IsNull() != blurred,
          "the motion blur view is drawn except in the gamma only chain");
    Check(outputs.visualizeMotionBlurLdr.IsNull() != (blurred && entry.reprojection),
          "the motion blur view is not the last stage under the reprojection view");
    Check(outputs.visualizeReprojectionPixels.IsNull() != entry.reprojection &&
              outputs.visualizeReprojectionLdr.IsNull(),
          "the reprojection view is the last stage");
    render::GraphTexture stage = outputs.fxaaLdr;
    if (blurred) {
        stage = outputs.visualizeMotionBlurLdr;
    }

    Check(entry.reprojection ? outputs.reprojectionColor == stage &&
                                   outputs.reprojectionColorSize.x == RenderSize.x &&
                                   outputs.reprojectionColorSize.y == RenderSize.y
                             : outputs.reprojectionColor.IsNull(),
          "the reprojection view reads the color of the stage before it");
}

bool AddChain(void* user, render::RenderGraph& graph, render::PipelineCache& cache,
              post_test::Captures& captures) noexcept {
    ChainContext& context = *static_cast<ChainContext*>(user);
    const ChainCase& entry = context.entry;
    Images& images = context.pass.images;
    Uploaded uploaded;
    render::GraphTexture scene;
    render::PostChainShaders& post = context.pass.chain;
    if (!UploadSource(context.pass, graph, uploaded) ||
        !post_test::Upload(graph, context.pass.allocator, images.scene, "VisualizeMotionTestScene",
                           scene) ||
        !render::OpenPostChain(context.pass.allocator, context.pass.set, cache, post)) {
        return false;
    }

    render::PostMotionVisualizationInputs motion;
    motion.motionBlur = entry.motionBlur ? &context.pass.visualization : nullptr;
    motion.reprojection = entry.reprojection;
    motion.depth = uploaded.source.depth;
    motion.velocity = uploaded.source.velocity;
    motion.clipToPrevClip = uploaded.source.clipToPrevClip;
    if (entry.previous) {
        motion.previousColor = uploaded.previous;
        motion.previousColorSize = PreviousSize;
    }

    render::PostChainInputs inputs;
    inputs.sceneColor = scene;
    inputs.sceneColorExtent = Extent;
    inputs.viewRectMin = RectMin;
    inputs.renderSize = RenderSize;
    inputs.outputSize = RenderSize;
    inputs.settings = &context.settings;
    inputs.outputTexture = CreateTarget(graph, RenderSize, render::RendererDisplayFormat);
    inputs.gammaOnly = entry.gammaOnly;
    inputs.motionVisualization = &motion;

    render::PostMotionVisualizationInputs noDepth = motion;
    noDepth.depth = render::GraphTexture{};
    render::PostChainInputs rejected = inputs;
    rejected.motionVisualization = &noDepth;
    auto bad = render::AddPostChainPasses(graph, cache, post, rejected);
    Check(!bad && bad.Error() == ErrorCode::InvalidArgument,
          "a motion view without scene depth is rejected");

    auto chain = render::AddPostChainPasses(graph, cache, post, inputs);
    if (!chain) {
        return false;
    }

    const render::PostChainOutputs& outputs = chain.Value();
    CheckChainStages(entry, outputs);
    if (!outputs.visualizeMotionBlurPixels.IsNull()) {
        const render::GraphTexture direct = CreateTarget(graph, RenderSize, render::PostLdrFormat);
        if (!render::AddVisualizeMotionBlurPass(graph, cache, post.visualizeMotion, uploaded.source,
                                                context.pass.visualization, direct, RenderSize) ||
            !captures.AddLdr(direct, images.motionBlur, RenderSize) ||
            !captures.AddLdr(outputs.visualizeMotionBlurPixels, images.chainBlur, RenderSize)) {
            return false;
        }
    }

    return captures.AddLdr(outputs.reprojectionColor, images.chainColor, RenderSize) &&
           captures.AddLdr(outputs.visualizeReprojectionPixels, images.chainReprojection,
                           RenderSize);
}

void CompareChain(const ChainContext& context) noexcept {
    const Images& images = context.pass.images;
    const Image& previous = context.entry.previous ? images.previous : images.chainColor;
    uint32 different = 0;
    uint32 mismatches = 0;
    for (int32 y = 0; y < RenderSize.y; ++y) {
        for (int32 x = 0; x < RenderSize.x; ++x) {
            if (images.chainBlur.Present()) {
                for (uint32 channel = 0; channel < 4; ++channel) {
                    different +=
                        images.chainBlur.At(x, y, channel) != images.motionBlur.At(x, y, channel)
                            ? 1u
                            : 0u;
                }
            }

            if (images.chainReprojection.Present()) {
                const visualize_motion_test::ReprojectionPixel expected =
                    visualize_motion_test::ReprojectionReference(context.pass.source,
                                                                 images.chainColor, previous, x, y);
                mismatches +=
                    !Near(images.chainReprojection.Texel(x, y), expected.color, 4) ? 1u : 0u;
            }
        }
    }

    Check(different == 0, "the chain motion blur view is the directly drawn one");
    if (mismatches != 0) {
        printf("    %u chain reprojection pixels differ\n", mismatches);
    }

    Check(mismatches <= static_cast<uint32>(RenderSize.x * RenderSize.y * AllowedMismatch),
          "the chain reprojection view overlaps the previous and the current color");
}

void RunChainCase(graphics::Device& device, Allocator& allocator, render::ShaderSet& set,
                  const ChainCase& entry) noexcept {
    caseName = entry.label;
    Images images(allocator);
    if (!BuildImages(RenderSize, images)) {
        Check(false, "the case fits in memory");
        return;
    }

    const Matrices matrices = MakeMatrices();
    Source source;
    source.depth = &images.depth;
    source.velocity = &images.velocity;
    source.rectMin = RectMin;
    source.rectSize = RenderSize;
    source.clipToPrevClip = matrices.clipToPrevClip;
    render::MotionBlurVisualization visualization;
    visualization.clipToTranslatedWorld = matrices.clipToTranslatedWorld;
    ChainContext context{{allocator, set, source, visualization, RenderSize, images}, entry, {}};
    context.settings.antiAliasing = render::AntiAliasingMethod::Fxaa;
    post_test::Captures captures;
    if (post_test::RunGraph(device, allocator, &AddChain, &context, captures, &Check)) {
        CompareChain(context);
    }
}

} // namespace

uint32 RunVisualizeMotionChecks(const char* name, graphics::Device& device,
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
    Check(device.WaitIdle().IsOk(), "the device idles after the visualize motion test");
    Check(device.ValidationErrorCount() == validationBefore,
          "the visualize motion test leaves no validation errors");
    printf("  [%s] %s visualize motion\n", failures == 0 ? "PASS" : "FAIL", name);
    return failures;
}

} // namespace sandbox

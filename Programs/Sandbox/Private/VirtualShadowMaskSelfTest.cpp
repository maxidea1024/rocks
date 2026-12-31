#include "VirtualShadowMaskSelfTest.h"

#include "SandboxShaders.h"
#include "VirtualShadowMaskExpectation.h"
#include "VirtualShadowMaskScene.h"

#include <Core/Containers/Array.h>
#include <Core/Math/Float16.h>
#include <Core/Memory/FrameArena.h>
#include <RenderBase/ShaderParameters.h>
#include <RenderBase/NoiseTextures.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderGraph/GraphResourcePool.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/PolyteGpu.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/VirtualShadowMaskGpu.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <Shared/VirtualShadowPageLayout.h>
#include <stdio.h>

namespace rocks::virtual_shadow_mask_self_test {

using ::sandbox::VirtualShadowMaskExpectation;
using ::sandbox::VirtualShadowMaskScene;
using Settings = VirtualShadowMaskExpectation::Settings;

constexpr uint32 Rounds = 20;
constexpr IntVec2 ViewSize(VirtualShadowMaskScene::ViewWidth, VirtualShadowMaskScene::ViewHeight);
constexpr usize ViewPixels = usize{VirtualShadowMaskScene::ViewWidth} * ViewSize.y;
constexpr uint32 LightCount = VirtualShadowMaskScene::LightCount;
constexpr uint32 PoolTexels =
    VirtualShadowMaskScene::PoolRowPages * render::virtual_shadow_layout::VirtualShadowPageTexels;
// 마스크의 층 차례다. 광원 번호와 다르다.
constexpr uint32 LayerLights[LightCount] = {1, 0};
// 그림 하나와 모든 그림에서 기대와 달라도 되는 화소의 비율이다. CPU에서 float의 반올림만큼 흔들면
// 0.0015와 0.0002이고, 난수나 표본 수, 광원의 크기를 틀리면 모든 그림에서 0.007을 넘는다.
constexpr double ImageShare = 0.01;
constexpr double TotalShare = 0.003;
// 그림의 평균이 달라도 되는 폭이다. 같은 흔들기에서 0.022, 이웃한 화소가 함께 일찍 끝내면 0.008까지
// 다르다.
constexpr double MeanLimit = 0.04;

class MaskTest {
public:
    MaskTest(const char* name, graphics::Device& device, Allocator& allocator,
             render::ShaderSet& shaders) noexcept
        : name_(name), device_(device), allocator_(allocator), shaders_(shaders),
          handles_(allocator), pool_(allocator, device), arena_(allocator),
          cache_(allocator, device),
          viewBlock_(allocator, shader::ShaderParameterLayoutOf<render::ViewConstants>(),
                     render::ConstantBlockLifetime::PerFrame),
          bindings_(::sandbox::shaders::Host().SharedConstantSlots()), scene_(allocator),
          expected_(allocator, scene_), texels_(allocator), values_(allocator) {
    }

    bool Open() noexcept;
    void RunRound() noexcept;
    void Close() noexcept;

    bool Check(bool condition, const char* what) noexcept;

    uint32 Failures() const noexcept {
        return failures_;
    }

private:
    static Settings SettingsOf(uint32 round) noexcept;
    bool CommitView() noexcept;
    Result<render::GraphBufferView> UploadWords(render::RenderGraph& graph) const noexcept;
    Result<render::GraphBufferView> UploadLights(render::RenderGraph& graph) const noexcept;
    // 화소마다의 값에서 한 항목을 골라 화면 크기의 텍스처를 만든다. layered면 층이 하나인 배열이다.
    template <typename Get>
    Result<render::GraphTexture> UploadScreen(render::RenderGraph& graph,
                                              graphics::PixelFormat format, const char* name,
                                              bool layered, const Get& get) noexcept;
    bool AddMask(render::RenderGraph& graph, const Settings& settings,
                 render::GraphTexture& out) noexcept;
    bool Record(const Settings& settings) noexcept;
    bool ReadMask() noexcept;
    void Compare(const Settings& settings) noexcept;
    void Release() noexcept;

    const char* name_;
    graphics::Device& device_;
    Allocator& allocator_;
    render::ShaderSet& shaders_;
    render::RenderHandleTable handles_;
    render::GraphResourcePool pool_;
    FrameArena arena_;
    render::PipelineCache cache_;
    render::ConstantBlock viewBlock_;
    render::SharedConstantBindings bindings_;
    render::VirtualShadowMaskShaders mask_;
    VirtualShadowMaskScene scene_;
    VirtualShadowMaskExpectation expected_;
    Array<uint32> texels_;
    // 층마다 ViewPixels개다.
    Array<float> values_;
    render::RenderHandle result_;
    uint32 round_ = 0;
    uint32 failures_ = 0;
    // 모든 판의 합이다. 시험이 빈 채로 통과하지 않게 한다.
    uint32 pixels_ = 0;
    uint32 different_ = 0;
    uint32 partial_ = 0;
};

bool MaskTest::Check(bool condition, const char* what) noexcept {
    if (!condition) {
        ++failures_;
        printf("  [FAIL] %s virtual shadow mask, round %u: %s\n", name_, round_, what);
    }

    return condition;
}

bool MaskTest::Open() noexcept {
    return Check(render::OpenVirtualShadowMask(
                     allocator_, shaders_, ::sandbox::shaders::Host().SharedConstantSlots(), mask_)
                     .IsOk(),
                 "the mask shader opens") &&
           Check(viewBlock_.Initialize().IsOk() && bindings_.Bind("View", &viewBlock_).IsOk(),
                 "the view constants are bound");
}

Settings MaskTest::SettingsOf(uint32 round) noexcept {
    Settings settings;
    settings.noiseFrame = round * 3;
    if (round % 4 == 1) {
        // 광선 하나는 일찍 끝낼 수 없다.
        settings.counts.rays = 1;
        settings.counts.samples = 5;
    } else if (round % 4 == 2) {
        settings.sourceAngleScale = 1.5;
    }

    if (round % 7 == 3) {
        settings.screenRayLength = 0.0;
    }

    return settings;
}

bool MaskTest::CommitView() noexcept {
    render::ViewConstants constants{};
    render::FillViewConstants(scene_.View(), scene_.View(), round_, constants);
    constants.forwardLightCounts.x = LightCount;
    return Check(viewBlock_.SetStruct(constants).IsOk() && viewBlock_.Commit(device_).IsOk(),
                 "the view constants are committed");
}

Result<render::GraphBufferView> MaskTest::UploadWords(render::RenderGraph& graph) const noexcept {
    using Out = Result<render::GraphBufferView>;
    const Span<const uint32> words = scene_.Words();
    graphics::BufferDesc desc;
    desc.size = words.Size() * sizeof(uint32);
    desc.usage = graphics::BufferUsage::ShaderRead | graphics::BufferUsage::Raw;
    auto buffer = graph.CreateBuffer(desc, "MaskTestPages");
    if (!buffer) {
        return Out::Failure(buffer.Error());
    }

    if (auto uploaded = graph.UploadBuffer(
            buffer.Value(),
            Span<const uint8>(reinterpret_cast<const uint8*>(words.Data()), desc.size));
        !uploaded) {
        return Out::Failure(uploaded.Error());
    }

    graphics::BufferViewDesc view;
    view.kind = graphics::BufferViewKind::Raw;
    return graph.CreateBufferView(buffer.Value(), view);
}

Result<render::GraphBufferView> MaskTest::UploadLights(render::RenderGraph& graph) const noexcept {
    using Out = Result<render::GraphBufferView>;
    const Span<const shader::ShaderFloat4> cells = scene_.LightData();
    graphics::BufferDesc desc;
    desc.size = cells.Size() * sizeof(shader::ShaderFloat4);
    desc.usage = graphics::BufferUsage::ShaderRead;
    auto buffer = graph.CreateBuffer(desc, "MaskTestLights");
    if (!buffer) {
        return Out::Failure(buffer.Error());
    }

    if (auto uploaded = graph.UploadBuffer(
            buffer.Value(),
            Span<const uint8>(reinterpret_cast<const uint8*>(cells.Data()), desc.size));
        !uploaded) {
        return Out::Failure(uploaded.Error());
    }

    graphics::BufferViewDesc view;
    view.format = graphics::PixelFormat::RGBA32Float;
    return graph.CreateBufferView(buffer.Value(), view);
}

Result<render::GraphTexture> UploadPixels(render::RenderGraph& graph, IntVec2 size,
                                          graphics::PixelFormat format, bool layered,
                                          Span<const uint8> bytes, const char* name) noexcept {
    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(size.x);
    desc.height = static_cast<uint32>(size.y);
    desc.format = format;
    desc.usage = graphics::TextureUsage::Sampled;
    if (layered) {
        desc.dimension = graphics::TextureDimension::Texture2DArray;
    }

    auto texture = graph.CreateTexture(desc, name);
    if (!texture) {
        return texture;
    }

    if (auto uploaded = graph.UploadTexture(texture.Value(), 0, bytes); !uploaded) {
        return Result<render::GraphTexture>::Failure(uploaded.Error());
    }

    return texture;
}

template <typename Get>
Result<render::GraphTexture> MaskTest::UploadScreen(render::RenderGraph& graph,
                                                    graphics::PixelFormat format, const char* name,
                                                    bool layered, const Get& get) noexcept {
    static_assert(sizeof(get(scene_.Pixels()[0])) == sizeof(uint32), "a texel is four bytes");
    texels_.Clear();
    for (const VirtualShadowMaskScene::Texels& pixel : scene_.Pixels()) {
        if (auto added = texels_.TryPushBack(platform::BitCast<uint32>(get(pixel))); !added) {
            return Result<render::GraphTexture>::Failure(added.Error());
        }
    }

    return UploadPixels(
        graph, IntVec2(VirtualShadowMaskScene::SceneWidth, VirtualShadowMaskScene::SceneHeight),
        format, layered,
        Span<const uint8>(reinterpret_cast<const uint8*>(texels_.Data()),
                          texels_.Size() * sizeof(uint32)),
        name);
}

// RGBA8 텍스처의 화소 하나를 uint로 담는다. 메모리의 차례 그대로다.
uint32 PackBytes(const uint8 (&bytes)[4]) noexcept {
    uint32 packed = 0;
    platform::MemoryCopy(&packed, bytes, sizeof(packed));
    return packed;
}

bool MaskTest::AddMask(render::RenderGraph& graph, const Settings& settings,
                       render::GraphTexture& out) noexcept {
    using Texels = VirtualShadowMaskScene::Texels;
    const Span<const uint32> depths = scene_.Depths();
    auto words = UploadWords(graph);
    auto lights = UploadLights(graph);
    auto pool =
        UploadPixels(graph, IntVec2(static_cast<int32>(PoolTexels), static_cast<int32>(PoolTexels)),
                     graphics::PixelFormat::R32Uint, true,
                     Span<const uint8>(reinterpret_cast<const uint8*>(depths.Data()),
                                       depths.Size() * sizeof(uint32)),
                     "MaskTestPool");
    auto noise = UploadPixels(graph,
                              IntVec2(static_cast<int32>(render::BlueNoise2DExtent),
                                      static_cast<int32>(render::BlueNoise2DExtent)),
                              graphics::PixelFormat::R8Unorm, false, render::BlueNoise2DTexels(),
                              "MaskTestNoise");
    auto depth = UploadScreen(graph, graphics::PixelFormat::R32Float, "MaskTestDepth", false,
                              [](const Texels& pixel) noexcept { return pixel.depth; });
    auto gbufferA = UploadScreen(graph, render::RendererGBufferAFormat, "MaskTestGBufferA", false,
                                 [](const Texels& pixel) noexcept { return pixel.a; });
    auto gbufferB = UploadScreen(graph, render::RendererGBufferBFormat, "MaskTestGBufferB", false,
                                 [](const Texels& pixel) noexcept { return PackBytes(pixel.b); });
    if (!words || !lights || !pool || !noise || !depth || !gbufferA || !gbufferB) {
        return false;
    }

    render::VirtualShadowMaskInputs inputs;
    if (scene_.HasOpacity()) {
        auto gbufferD =
            UploadScreen(graph, render::RendererGBufferDFormat, "MaskTestGBufferD", true,
                         [](const Texels& pixel) noexcept { return PackBytes(pixel.d); });
        if (!gbufferD) {
            return false;
        }

        inputs.gbufferD = gbufferD.Value();
    }

    inputs.reads.pages = words.Value();
    inputs.reads.pool = pool.Value();
    inputs.bindings = &bindings_;
    inputs.lightData = lights.Value();
    inputs.depth = depth.Value();
    inputs.gbufferA = gbufferA.Value();
    inputs.gbufferB = gbufferB.Value();
    inputs.blueNoise = noise.Value();
    inputs.renderSize = ViewSize;
    inputs.directionalLights = Span<const uint32>(LayerLights, LightCount);
    inputs.directional = settings.counts;
    inputs.sourceAngleScale = static_cast<float>(settings.sourceAngleScale);
    inputs.screenRayLength = static_cast<float>(settings.screenRayLength);
    inputs.noiseFrame = settings.noiseFrame;
    auto added = render::AddVirtualShadowMaskPasses(graph, cache_, shaders_, mask_, inputs);
    if (!added) {
        return false;
    }

    out = added.Value().directional;
    return true;
}

bool MaskTest::Record(const Settings& settings) noexcept {
    render::RenderGraphDesc graphDesc;
    graphDesc.device = &device_;
    graphDesc.handles = &handles_;
    graphDesc.pool = &pool_;
    graphDesc.arena = &arena_;
    graphDesc.frame = round_;
    render::RenderGraph graph(graphDesc);
    render::GraphTexture mask;
    bool ok = AddMask(graph, settings, mask);
    if (ok) {
        auto exported = graph.ExportTexture(mask, graphics::ResourceAccess::CopySource);
        ok = exported.IsOk();
        result_ = ok ? exported.Value() : render::RenderHandle{};
    }

    ok = ok && graph.Execute().IsOk();
    if (!ok) {
        printf("    graph error: %.*s\n", static_cast<int>(graph.LastError().ByteCount()),
               graph.LastError().Data());
    }

    return Check(ok && device_.WaitIdle().IsOk(), "the mask pass is recorded and executed");
}

bool MaskTest::ReadMask() noexcept {
    constexpr usize Count = ViewPixels * LightCount;
    auto texture = handles_.Texture(result_);
    Array<uint16> halves(allocator_);
    if (!Check(texture.IsOk() && halves.TryResize(Count).IsOk() &&
                   values_.TryResize(Count).IsOk() &&
                   device_
                       .ReadTexture(texture.Value(), 0, 0,
                                    Span<uint8>(reinterpret_cast<uint8*>(halves.Data()),
                                                Count * sizeof(uint16)))
                       .IsOk(),
               "the mask reads back")) {
        return false;
    }

    for (usize index = 0; index < Count; ++index) {
        values_[index] = platform::PlatformMath::HalfToFloat(halves[index]);
    }

    return true;
}

void MaskTest::Compare(const Settings& settings) noexcept {
    for (uint32 layer = 0; layer < LightCount; ++layer) {
        if (!Check(expected_.Compute(LayerLights[layer], layer, settings),
                   "the expected mask allocates")) {
            return;
        }

        const VirtualShadowMaskExpectation::Difference difference =
            expected_.Compare(values_.View().Slice(layer * ViewPixels, ViewPixels));
        pixels_ += difference.pixels;
        different_ += difference.different;
        partial_ += difference.partial;
        const bool same = difference.unreceived == 0 &&
                          difference.different <= difference.pixels * ImageShare &&
                          difference.meanDifference <= MeanLimit;
        if (!same) {
            printf("    layer %u: %u of %u pixels differ (%u unlit), mean %.4f, worst (%d, %d) is "
                   "%.4f instead of %.4f\n",
                   layer, difference.different, difference.pixels, difference.unreceived,
                   difference.meanDifference, difference.worst.x, difference.worst.y,
                   difference.worstActual, difference.worstExpected);
        }

        (void)Check(same, "the mask matches the traced rays");
    }
}

void MaskTest::Release() noexcept {
    if (!result_.IsNull()) {
        auto begun = handles_.BeginRetire(result_);
        if (begun) {
            render::ReleaseRetiredResource(device_, result_, begun.Value());
            (void)handles_.Remove(result_);
        }

        result_ = render::RenderHandle{};
    }
}

void MaskTest::RunRound() noexcept {
    ++round_;
    const Settings settings = SettingsOf(round_);
    if (Check(scene_.Build(round_), "the scene is built") && CommitView() && Record(settings) &&
        ReadMask()) {
        Compare(settings);
    }

    Release();
    (void)Check(arena_.Reset().IsOk(), "the arena resets");
}

void MaskTest::Close() noexcept {
    (void)Check(pixels_ > Rounds * 1000 && partial_ > Rounds * 50,
                "the scenes have enough soft shadows");
    (void)Check(different_ <= pixels_ * TotalShare, "the masks match in all rounds");
    (void)Check(device_.WaitIdle().IsOk() && handles_.Count() == 0,
                "the handle table is empty at the end");
    printf("    %u of %u pixels differ, %u are partly shadowed\n", different_, pixels_, partial_);
}

uint32 RunChecks(const char* name, graphics::Device& device, Allocator& allocator) noexcept {
    // 셰이더가 같은 장치에서만 컴파일된다(VirtualShadowShaderTypeDescs.h).
    if (!render::PolyteCapsOf(device).supported) {
        printf("  [NOT RUN] %s virtual shadow mask: the device has no virtual shadows\n", name);
        return 0;
    }

    render::ShaderSet* const set = ::sandbox::shaders::ActiveSet();
    if (set == nullptr) {
        printf("  [FAIL] %s virtual shadow mask: the engine shader set is not ready\n", name);
        return 1;
    }

    const uint64 validationBefore = device.ValidationErrorCount();
    MaskTest test(name, device, allocator, *set);
    if (test.Open()) {
        for (uint32 round = 0; round < Rounds; ++round) {
            test.RunRound();
        }

        test.Close();
    }

    (void)test.Check(device.ValidationErrorCount() == validationBefore, "no validation errors");
    return test.Failures();
}

} // namespace rocks::virtual_shadow_mask_self_test

namespace sandbox {

rocks::uint32 RunVirtualShadowMaskChecks(const char* name, rocks::graphics::Device& device,
                                         rocks::Allocator& allocator) noexcept {
    return rocks::virtual_shadow_mask_self_test::RunChecks(name, device, allocator);
}

} // namespace sandbox

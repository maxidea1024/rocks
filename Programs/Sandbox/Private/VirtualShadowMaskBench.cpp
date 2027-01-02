#include "VirtualShadowMaskBench.h"

#include "SandboxShaders.h"

#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <RenderBase/NoiseTextures.h>
#include <Renderer/RendererGpu.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <Shared/VirtualShadowPageLayout.h>
#include <stdio.h>

namespace sandbox {

using namespace rocks;

namespace virtual_shadow_mask_bench {

constexpr IntVec2 ViewSize(VirtualShadowMaskWorld::ViewWidth, VirtualShadowMaskWorld::ViewHeight);
constexpr uint32 PoolTexels =
    VirtualShadowMaskPages::PoolRowPages * render::virtual_shadow_layout::VirtualShadowPageTexels;

template <typename Element>
Span<const uint8> BytesOf(Span<const Element> elements) noexcept {
    return Span<const uint8>(reinterpret_cast<const uint8*>(elements.Data()),
                             elements.Size() * sizeof(Element));
}

// 버퍼를 만들어 올리고 읽기 view를 준다. format이 Unknown이면 raw view다.
Result<render::GraphBufferView> UploadBuffer(render::RenderGraph& graph, Span<const uint8> bytes,
                                             graphics::PixelFormat format,
                                             const char* name) noexcept {
    using Out = Result<render::GraphBufferView>;
    const bool raw = format == graphics::PixelFormat::Unknown;
    graphics::BufferDesc desc;
    desc.size = bytes.Size();
    desc.usage = graphics::BufferUsage::ShaderRead;
    if (raw) {
        desc.usage = desc.usage | graphics::BufferUsage::Raw;
    }

    auto buffer = graph.CreateBuffer(desc, name);
    if (!buffer) {
        return Out::Failure(buffer.Error());
    }

    if (auto uploaded = graph.UploadBuffer(buffer.Value(), bytes); !uploaded) {
        return Out::Failure(uploaded.Error());
    }

    graphics::BufferViewDesc view;
    if (raw) {
        view.kind = graphics::BufferViewKind::Raw;
    } else {
        view.format = format;
    }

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

// RGBA8 텍스처의 화소 하나를 uint로 담는다. 메모리의 차례 그대로다.
uint32 PackBytes(const uint8 (&bytes)[4]) noexcept {
    uint32 packed = 0;
    platform::MemoryCopy(&packed, bytes, sizeof(packed));
    return packed;
}

} // namespace virtual_shadow_mask_bench

VirtualShadowMaskBench::VirtualShadowMaskBench(const char* name, graphics::Device& device,
                                               Allocator& allocator,
                                               render::ShaderSet& shaders) noexcept
    : name_(name), device_(device), allocator_(allocator), shaders_(shaders), handles_(allocator),
      pool_(allocator, device), arena_(allocator), cache_(allocator, device),
      viewBlock_(allocator, shader::ShaderParameterLayoutOf<render::ViewConstants>(),
                 render::ConstantBlockLifetime::PerFrame),
      bindings_(shaders::Host().SharedConstantSlots()), texels_(allocator) {
}

bool VirtualShadowMaskBench::Check(bool condition, const char* what) noexcept {
    if (!condition) {
        ++failures_;
        printf("  [FAIL] %s virtual shadow mask, round %u: %s\n", name_, round_, what);
    }

    return condition;
}

bool VirtualShadowMaskBench::Open() noexcept {
    return Check(render::OpenVirtualShadowMask(allocator_, shaders_,
                                               shaders::Host().SharedConstantSlots(), mask_)
                     .IsOk(),
                 "the mask shaders open") &&
           Check(render::OpenVirtualShadowVisualize(
                     allocator_, shaders_, shaders::Host().SharedConstantSlots(), visualize_)
                     .IsOk(),
                 "the visualization shader opens") &&
           Check(viewBlock_.Initialize().IsOk() && bindings_.Bind("View", &viewBlock_).IsOk(),
                 "the view constants are bound");
}

void VirtualShadowMaskBench::BeginRound(uint32 round) noexcept {
    round_ = round;
}

bool VirtualShadowMaskBench::CommitView(const Frame& frame) noexcept {
    render::ViewConstants constants{};
    render::FillViewConstants(frame.world->View(), frame.world->View(), round_, constants);
    constants.forwardLightCounts.x = frame.directionalCount;
    if (frame.layout != nullptr) {
        const render::LightGridLayout& layout = *frame.layout;
        constants.forwardLightCounts.y = frame.localCount;
        constants.forwardLightCounts.z = layout.pixelSize;
        constants.lightGridSize = {layout.sizeX, layout.sizeY, layout.sizeZ, 0u};
        constants.lightGridZParams = {
            static_cast<float>(layout.zParams.b), static_cast<float>(layout.zParams.o),
            static_cast<float>(layout.zParams.s), constants.lightGridZParams.w};
        constants.reflectionCaptureParameters.y = layout.headerSets - 1;
    }

    return Check(viewBlock_.SetStruct(constants).IsOk() && viewBlock_.Commit(device_).IsOk(),
                 "the view constants are committed");
}

template <typename Get>
Result<render::GraphTexture> VirtualShadowMaskBench::UploadScreen(
    render::RenderGraph& graph, const VirtualShadowMaskWorld& world, graphics::PixelFormat format,
    const char* name, bool layered, const Get& get) noexcept {
    static_assert(sizeof(get(world.Pixels()[0])) == sizeof(uint32), "a texel is four bytes");
    texels_.Clear();
    for (const VirtualShadowMaskWorld::Texels& pixel : world.Pixels()) {
        if (auto added = texels_.TryPushBack(platform::BitCast<uint32>(get(pixel))); !added) {
            return Result<render::GraphTexture>::Failure(added.Error());
        }
    }

    return virtual_shadow_mask_bench::UploadPixels(
        graph, IntVec2(VirtualShadowMaskWorld::SceneWidth, VirtualShadowMaskWorld::SceneHeight),
        format, layered, virtual_shadow_mask_bench::BytesOf(Span<const uint32>(texels_.View())),
        name);
}

bool VirtualShadowMaskBench::Upload(render::RenderGraph& graph, const Frame& frame,
                                    Uploads& out) noexcept {
    using namespace virtual_shadow_mask_bench;
    using Texels = VirtualShadowMaskWorld::Texels;
    const VirtualShadowMaskWorld& world = *frame.world;
    auto words = UploadBuffer(graph, BytesOf(frame.pages->Words()), graphics::PixelFormat::Unknown,
                              "MaskTestPages");
    auto lights = UploadBuffer(graph, BytesOf(frame.lightData), graphics::PixelFormat::RGBA32Float,
                               "MaskTestLights");
    auto pool = UploadPixels(
        graph, IntVec2(static_cast<int32>(PoolTexels), static_cast<int32>(PoolTexels)),
        graphics::PixelFormat::R32Uint, true, BytesOf(frame.pages->Depths()), "MaskTestPool");
    auto depth = UploadScreen(graph, world, graphics::PixelFormat::R32Float, "MaskTestDepth", false,
                              [](const Texels& pixel) noexcept { return pixel.depth; });
    auto gbufferA = UploadScreen(graph, world, render::RendererGBufferAFormat, "MaskTestGBufferA",
                                 false, [](const Texels& pixel) noexcept { return pixel.a; });
    auto gbufferB =
        UploadScreen(graph, world, render::RendererGBufferBFormat, "MaskTestGBufferB", false,
                     [](const Texels& pixel) noexcept { return PackBytes(pixel.b); });
    if (!words || !lights || !pool || !depth || !gbufferA || !gbufferB) {
        return false;
    }

    out.reads.pages = words.Value();
    out.reads.pool = pool.Value();
    out.lightData = lights.Value();
    out.depth = depth.Value();
    out.gbufferA = gbufferA.Value();
    out.gbufferB = gbufferB.Value();
    return true;
}

bool VirtualShadowMaskBench::AddColors(render::RenderGraph& graph, const Frame& frame,
                                       render::GraphTexture& out) noexcept {
    using namespace virtual_shadow_mask_bench;
    // light grid가 없는 장면은 지역 광원의 수가 0이라 읽지 않는다.
    constexpr uint32 EmptyGrid[4] = {};
    Uploads uploads;
    if (!Upload(graph, frame, uploads)) {
        return false;
    }

    auto records = UploadBuffer(graph, BytesOf(frame.pages->Records()),
                                graphics::PixelFormat::Unknown, "MaskTestRecords");
    auto grid = UploadBuffer(
        graph, BytesOf(frame.layout != nullptr ? frame.grid : Span<const uint32>(EmptyGrid)),
        graphics::PixelFormat::R32Uint, "MaskTestGrid");
    if (!records || !grid) {
        return false;
    }

    render::VirtualShadowVisualizeInputs inputs;
    inputs.mode = frame.visualization;
    inputs.reads = uploads.reads;
    inputs.records = records.Value();
    inputs.bindings = &bindings_;
    inputs.lightData = uploads.lightData;
    inputs.lightGrid = grid.Value();
    inputs.depth = uploads.depth;
    inputs.gbufferA = uploads.gbufferA;
    inputs.gbufferB = uploads.gbufferB;
    inputs.targetSize = frame.colorSize;
    auto added = render::AddVirtualShadowVisualizePass(graph, cache_, shaders_, visualize_, inputs);
    if (!added) {
        return false;
    }

    out = added.Value();
    return true;
}

bool VirtualShadowMaskBench::AddMasks(render::RenderGraph& graph, const Frame& frame,
                                      render::VirtualShadowMaskTargets& out) noexcept {
    using namespace virtual_shadow_mask_bench;
    using Texels = VirtualShadowMaskWorld::Texels;
    const VirtualShadowMaskWorld& world = *frame.world;
    auto noise = UploadPixels(graph,
                              IntVec2(static_cast<int32>(render::BlueNoise2DExtent),
                                      static_cast<int32>(render::BlueNoise2DExtent)),
                              graphics::PixelFormat::R8Unorm, false, render::BlueNoise2DTexels(),
                              "MaskTestNoise");
    Uploads uploads;
    if (!noise || !Upload(graph, frame, uploads)) {
        return false;
    }

    render::VirtualShadowMaskInputs inputs;
    if (world.HasOpacity()) {
        auto gbufferD =
            UploadScreen(graph, world, render::RendererGBufferDFormat, "MaskTestGBufferD", true,
                         [](const Texels& pixel) noexcept { return PackBytes(pixel.d); });
        if (!gbufferD) {
            return false;
        }

        inputs.gbufferD = gbufferD.Value();
    }

    if (frame.layout != nullptr) {
        auto grid = UploadBuffer(graph, BytesOf(frame.grid), graphics::PixelFormat::R32Uint,
                                 "MaskTestGrid");
        if (!grid) {
            return false;
        }

        inputs.lightGrid = grid.Value();
    }

    inputs.reads = uploads.reads;
    inputs.bindings = &bindings_;
    inputs.lightData = uploads.lightData;
    inputs.depth = uploads.depth;
    inputs.gbufferA = uploads.gbufferA;
    inputs.gbufferB = uploads.gbufferB;
    inputs.blueNoise = noise.Value();
    inputs.renderSize = ViewSize;
    inputs.directionalLights = frame.directionalLights;
    inputs.directional = frame.counts;
    inputs.local = frame.counts;
    inputs.screenRayLength = static_cast<float>(frame.screenRayLength);
    inputs.noiseFrame = frame.noiseFrame;
    auto added = render::AddVirtualShadowMaskPasses(graph, cache_, shaders_, mask_, inputs);
    if (!added) {
        return false;
    }

    out = added.Value();
    // 주지 않은 종류의 마스크는 없어야 한다.
    return out.directional.IsNull() == frame.directionalLights.IsEmpty() &&
           out.local.IsNull() == (frame.layout == nullptr);
}

bool VirtualShadowMaskBench::Run(const Frame& frame) noexcept {
    if (!CommitView(frame)) {
        return false;
    }

    render::RenderGraphDesc graphDesc;
    graphDesc.device = &device_;
    graphDesc.handles = &handles_;
    graphDesc.pool = &pool_;
    graphDesc.arena = &arena_;
    graphDesc.frame = round_;
    render::RenderGraph graph(graphDesc);
    render::VirtualShadowMaskTargets targets;
    const auto keep = [&graph](render::GraphTexture texture, render::RenderHandle& out) noexcept {
        if (texture.IsNull()) {
            return true;
        }

        auto exported = graph.ExportTexture(texture, graphics::ResourceAccess::CopySource);
        if (exported) {
            out = exported.Value();
        }

        return exported.IsOk();
    };
    render::GraphTexture colors;
    const bool added = frame.visualization != render::VirtualShadowVisualization::None
                           ? AddColors(graph, frame, colors)
                           : AddMasks(graph, frame, targets);
    const bool ok = added && keep(targets.directional, directional_) &&
                    keep(targets.local, local_) && keep(colors, colors_) && graph.Execute().IsOk();
    if (!ok) {
        printf("    graph error: %.*s\n", static_cast<int>(graph.LastError().ByteCount()),
               graph.LastError().Data());
    }

    return Check(ok && device_.WaitIdle().IsOk(), "the mask pass is recorded and executed");
}

bool VirtualShadowMaskBench::Read(render::RenderHandle handle, Span<uint8> out) noexcept {
    auto texture = handles_.Texture(handle);
    return Check(texture.IsOk() && device_.ReadTexture(texture.Value(), 0, 0, out).IsOk(),
                 "the mask reads back");
}

bool VirtualShadowMaskBench::ReadDirectional(uint32 layers, Array<float>& out) noexcept {
    const usize count = VirtualShadowMaskWorld::ViewPixels * layers;
    Array<uint16> halves(allocator_);
    if (!Check(halves.TryResize(count).IsOk() && out.TryResize(count).IsOk(),
               "the mask values allocate") ||
        !Read(directional_,
              Span<uint8>(reinterpret_cast<uint8*>(halves.Data()), count * sizeof(uint16)))) {
        return false;
    }

    for (usize index = 0; index < count; ++index) {
        out[index] = platform::PlatformMath::HalfToFloat(halves[index]);
    }

    return true;
}

bool VirtualShadowMaskBench::ReadLocal(Array<uint16>& out) noexcept {
    constexpr usize Count = VirtualShadowMaskWorld::ViewPixels * 4;
    return Check(out.TryResize(Count).IsOk(), "the mask values allocate") &&
           Read(local_, Span<uint8>(reinterpret_cast<uint8*>(out.Data()), Count * sizeof(uint16)));
}

bool VirtualShadowMaskBench::ReadColors(const IntVec2& size, Array<uint32>& out) noexcept {
    const usize count = static_cast<usize>(size.x) * static_cast<usize>(size.y);
    return Check(out.TryResize(count).IsOk(), "the colors allocate") &&
           Read(colors_, Span<uint8>(reinterpret_cast<uint8*>(out.Data()), count * sizeof(uint32)));
}

void VirtualShadowMaskBench::Release(render::RenderHandle& handle) noexcept {
    if (handle.IsNull()) {
        return;
    }

    auto begun = handles_.BeginRetire(handle);
    if (begun) {
        render::ReleaseRetiredResource(device_, handle, begun.Value());
        (void)handles_.Remove(handle);
    }

    handle = render::RenderHandle{};
}

void VirtualShadowMaskBench::EndRound() noexcept {
    Release(directional_);
    Release(local_);
    Release(colors_);
    (void)Check(arena_.Reset().IsOk(), "the arena resets");
}

void VirtualShadowMaskBench::Close() noexcept {
    (void)Check(device_.WaitIdle().IsOk() && handles_.Count() == 0,
                "the handle table is empty at the end");
}

} // namespace sandbox

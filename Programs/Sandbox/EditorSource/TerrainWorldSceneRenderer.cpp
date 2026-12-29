#include "TerrainWorldSceneRenderer.h"

#include <RenderBase/RenderHandle.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantSlotTable.h>
#include <RenderGraph/RenderGraph.h>

#include <stdio.h>
#include <string.h>

// 장면 TW의 렌더러다(Docs/Design/Terrain 3.10.4절).
namespace sandbox {

using namespace rocks;

namespace {

constexpr uint32 TerrainWorldGpuSceneCapacity = 64;
constexpr usize TerrainWorldPixelBytes = 4;
// D24의 깊이 24 bit다(나머지 8 bit는 정해지지 않은 값이다).
constexpr uint32 TerrainWorldDepth24Mask = 0x00FFFFFFu;

} // namespace

usize TerrainWorldSceneFrame::ClearPixels() const noexcept {
    usize count = 0;
    for (const uint32 bits : depth) {
        count += bits == 0 ? 1 : 0;
    }

    return count;
}

bool TerrainWorldSceneFrame::HasLod(uint32 lod) const noexcept {
    for (const render::TerrainDrawRecord& draw : draws) {
        if (draw.lod == lod) {
            return true;
        }
    }

    return false;
}

bool TerrainWorldSceneFrame::HeightmapsReady() const noexcept {
    for (const render::TerrainDrawRecord& draw : draws) {
        if (draw.fallbackHeightmap) {
            return false;
        }
    }

    return !draws.IsEmpty();
}

uint32 TerrainWorldSceneFrame::DrawnComponents() const noexcept {
    uint32 count = 0;
    for (usize index = 0; index < draws.Size(); ++index) {
        bool first = true;
        for (usize before = 0; first && before < index; ++before) {
            first = draws[before].row != draws[index].row;
        }

        count += first ? 1 : 0;
    }

    return count;
}

render::RendererDesc TerrainWorldSceneRenderer::MakeDesc(WorkerScheduler& scheduler) noexcept {
    render::RendererDesc desc;
    desc.scheduler = &scheduler;
    desc.frameSlots = render::DefaultFrameSlots;
    desc.gpuSceneCapacity = TerrainWorldGpuSceneCapacity;
    return desc;
}

TerrainWorldSceneRenderer::TerrainWorldSceneRenderer(const TerrainWorldSceneInput& input) noexcept
    : input_(input), pool_(*input.allocator, *input.device), arena_(*input.allocator),
      cache_(*input.allocator, *input.device), scheduler_(*input.allocator),
      renderer_(*input.allocator, MakeDesc(scheduler_)),
      gpu_(*input.allocator, renderer_, input.gpuDesc) {
}

bool TerrainWorldSceneRenderer::Open() noexcept {
    renderer_.SetWireframeFill(input_.device->Caps().features.wireframeFill);
    renderer_.SetMaxTerrainDataElements(input_.device->Caps().limits.texelBufferElements);
    return gpu_.Open(*input_.engineShaders, input_.projectShaders, *input_.slots).IsOk() &&
           gpu_.InstallMaterialContext(input_.lane->Handles()).IsOk();
}

bool TerrainWorldSceneRenderer::Draw(const render::RendererFramePacket& packet, IntVec2 size,
                                     TerrainWorldSceneFrame& out) noexcept {
    graphics::Device& device = *input_.device;
    Allocator& allocator = *input_.allocator;
    render::RenderHandleTable& handles = input_.lane->Handles();
    ++frame_;
    render::RenderGraphDesc graphDesc;
    graphDesc.device = &device;
    graphDesc.handles = &handles;
    graphDesc.pool = &pool_;
    graphDesc.arena = &arena_;
    graphDesc.frame = frame_;
    Array<render::RenderHandle> retired(allocator);
    render::RenderHandle depth;
    render::RenderHandle display;
    bool ok = false;
    {
        render::RenderGraph graph(graphDesc);
        Array<render::RendererSceneOutput> outputs(allocator);
        ok = renderer_.ApplyFrame(packet, frame_).IsOk() &&
             gpu_.UploadScene(device, handles, packet.scene).IsOk() &&
             gpu_.AddScenePasses(device, handles, graph, cache_, packet.scene, outputs, retired)
                 .IsOk() &&
             outputs.Size() == 1;
        if (!ok) {
            printf("    scene %s could not record its frame\n", input_.scene);
        } else {
            auto depthExport = graph.ExportTexture(outputs[0].depth);
            auto displayExport = graph.ExportTexture(outputs[0].displayColor);
            depth = depthExport ? depthExport.Value() : render::RenderHandle{};
            display = displayExport ? displayExport.Value() : render::RenderHandle{};
            out.draws.Clear();
            ok = depthExport.IsOk() && displayExport.IsOk() &&
                 out.draws.TryAppend(gpu_.LastFrameTerrainDraws()).IsOk();
            auto executed =
                ok ? graph.Execute() : Result<void>::Failure(ErrorCode::InvalidArgument);
            if (!executed) {
                printf("    scene %s graph error: %.*s\n", input_.scene,
                       static_cast<int>(graph.LastError().ByteCount()), graph.LastError().Data());
            }

            ok = executed.IsOk();
        }
    }

    ok = device.WaitIdle().IsOk() && ok;
    const usize pixels = static_cast<usize>(size.x) * static_cast<usize>(size.y);
    const usize bytes = pixels * TerrainWorldPixelBytes;
    Array<uint8> depthBytes(allocator);
    ok = ok && ReadTarget(depth, bytes, depthBytes) && ReadTarget(display, bytes, out.display) &&
         out.depth.TryResize(pixels).IsOk();
    if (ok) {
        memcpy(out.depth.Data(), depthBytes.Data(), bytes);
        if (gpu_.SceneDepthFormat() == graphics::PixelFormat::D24UnormS8Uint) {
            for (uint32& bits : out.depth) {
                bits &= TerrainWorldDepth24Mask;
            }
        }
    }

    Retire(depth);
    Retire(display);
    for (const render::RenderHandle handle : retired) {
        Retire(handle);
    }

    return ok;
}

void TerrainWorldSceneRenderer::Close() noexcept {
    Array<render::RenderHandle> closed(*input_.allocator);
    gpu_.Close(*input_.device, closed);
    for (const render::RenderHandle handle : closed) {
        Retire(handle);
    }
}

bool TerrainWorldSceneRenderer::ReadTarget(render::RenderHandle handle, usize bytes,
                                           Array<uint8>& out) noexcept {
    auto texture = input_.lane->Handles().Texture(handle);
    const bool ok = texture && out.TryResize(bytes) &&
                    input_.device->ReadTexture(texture.Value(), 0, 0, out.View()).IsOk();
    if (!ok) {
        printf("    scene %s could not read back a render target\n", input_.scene);
    }

    return ok;
}

void TerrainWorldSceneRenderer::Retire(render::RenderHandle handle) noexcept {
    if (handle.IsNull()) {
        return;
    }

    auto retired = input_.lane->Handles().BeginRetire(handle);
    if (!retired) {
        printf("    scene %s could not retire a render handle\n", input_.scene);
        return;
    }

    render::ReleaseRetiredResource(*input_.device, handle, retired.Value());
    if (!input_.removals->TryPushBack(handle)) {
        printf("    scene %s could not record a retired render handle\n", input_.scene);
    }
}

} // namespace sandbox

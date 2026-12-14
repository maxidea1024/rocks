#include <Renderer/RendererGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Graphics/Device.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/RectLightAtlasGpu.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererLog.h>

// rect light source texture atlas 텍스처다(Docs/Design/Renderer 32.14.5절 RS9e2c).
namespace rocks::render {

namespace {

// texture 있는 rect가 없을 때 셰이딩이 묶는 1×1 검은 atlas다(셰이더는 최대 mip이 무효면 읽지
// 않는다).
Result<GraphTexture> CreateEmptyRectLightAtlas(RenderGraph& graph) noexcept {
    graphics::TextureDesc desc;
    desc.width = 1;
    desc.height = 1;
    desc.format = RectLightAtlasFormat;
    desc.usage = graphics::TextureUsage::Sampled;
    auto texture = graph.CreateTexture(desc, "RectLightAtlasEmpty");
    if (!texture) {
        return texture;
    }

    // RG11B10 한 texel(4 byte) 0이다.
    const uint8 black[4] = {};
    if (auto uploaded = graph.UploadTexture(texture.Value(), 0, Span<const uint8>(black, 4));
        !uploaded) {
        return Result<GraphTexture>::Failure(uploaded.Error());
    }

    return texture;
}

} // namespace

Result<void> RendererGpu::PrepareRectLightAtlas(graphics::Device& device,
                                                const RenderHandleTable& handles,
                                                RenderGraph& graph, PipelineCache& cache,
                                                SceneBuffers& buffers, Array<RenderHandle>& retired,
                                                GraphTexture& out) noexcept {
    out = GraphTexture{};
    const RectLightAtlasLayout& layout = renderer_->RectLightAtlas();
    bool build = layout.resolution > 0;
    // OpenGL ES 형식은 source texture를 쓰지 않는다(UE 모바일 USE_SOURCE_TEXTURE 0 — 셰이더도 읽지
    // 않는다).
    if (build && device.Info().backend == graphics::Backend::OpenGL) {
        build = false;
        if (!rectAtlasGlesReported_) {
            rectAtlasGlesReported_ = true;
            Log::Info(LogRenderer, "Rect light source textures are not used on OpenGL ES (as on "
                                   "UE mobile); those rect lights are drawn without their texture");
        }
    }

    if (build && !rectAtlasOpen_) {
        build = false;
        if (!rectAtlasMissingReported_) {
            rectAtlasMissingReported_ = true;
            Log::Error(LogRenderer, "Renderer has rect light source textures but the engine shader "
                                    "set has no rect light atlas shaders (an old cook); those rect "
                                    "lights are drawn without their texture");
        }
    }

    if (!build) {
        auto empty = CreateEmptyRectLightAtlas(graph);
        if (!empty) {
            return Result<void>::Failure(empty.Error());
        }

        out = empty.Value();
        return Result<void>::Success();
    }

    if (!buffers.rectLightAtlas.IsNull() &&
        SameRectLightAtlasLayout(buffers.rectLightAtlasLayout, layout)) {
        auto state = handles.State(buffers.rectLightAtlas);
        // 셰이딩이 읽으므로 장치 자원이 이어진 handle만 import한다(subsurface atlas와 같다).
        if (state && state.Value() == RenderResourceState::Ready) {
            GraphImportOptions options;
            options.mipLevels = layout.mipCount;
            auto imported = graph.ImportTexture(buffers.rectLightAtlas, "RectLightAtlas", options);
            if (!imported) {
                return Result<void>::Failure(imported.Error());
            }

            out = imported.Value();
            return Result<void>::Success();
        }

        Log::Warning(LogRenderer, "Rect light atlas texture is not ready; it is redrawn");
    }

    // 옛 handle을 넘길 자리를 그래프에 무엇을 더하기 전에 잡는다(export 뒤에는 실패하지 않는다).
    const RenderHandle previous = buffers.rectLightAtlas;
    if (!previous.IsNull()) {
        if (auto reserved = retired.TryEnsureCapacity(retired.Size() + 1); !reserved) {
            return reserved;
        }
    }

    // 배치를 먼저 복사한다(실패하면 다음 프레임에 다시 그린다 — 옛 handle은 그대로 둔다).
    RectLightAtlasLayout& stored = buffers.rectLightAtlasLayout;
    if (auto sized = stored.slots.TryResize(layout.slots.Size()); !sized) {
        return sized;
    }

    auto texture = graph.CreateTexture(RectLightAtlasTextureDesc(layout), "RectLightAtlas");
    if (!texture) {
        return Result<void>::Failure(texture.Error());
    }

    if (auto added =
            AddRectLightAtlasPasses(graph, cache, *shaders_, rectAtlas_, layout, texture.Value());
        !added) {
        return added;
    }

    auto exported = graph.ExportTexture(texture.Value());
    if (!exported) {
        return Result<void>::Failure(exported.Error());
    }

    if (!previous.IsNull()) {
        (void)retired.TryPushBack(previous);
    }

    for (usize index = 0; index < layout.slots.Size(); ++index) {
        stored.slots[index] = layout.slots[index];
    }

    stored.resolution = layout.resolution;
    stored.mipCount = layout.mipCount;
    stored.mipBias = layout.mipBias;
    buffers.rectLightAtlas = exported.Value();
    out = texture.Value();
    return Result<void>::Success();
}

} // namespace rocks::render

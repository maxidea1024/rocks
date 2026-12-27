#include <Renderer/RendererGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Graphics/Device.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererLog.h>
#include <Renderer/SpecularProfileAtlasGpu.h>

#include "ReadyProfileTexture.h"

// 장면의 specular profile atlas를 두는 쪽이다(Docs/Design/LayeredSurface 12.3절).
namespace rocks::render {

Result<void> RendererGpu::PrepareSpecularProfileAtlas(const RenderHandleTable& handles,
                                                      RenderGraph& graph, PipelineCache& cache,
                                                      SceneBuffers& buffers,
                                                      Array<RenderHandle>& retired,
                                                      GraphTexture& out) noexcept {
    out = GraphTexture{};
    const RenderSpecularProfileTable& table = renderer_->SpecularProfiles();
    const uint32 slices = table.RowCount();
    if (slices == 0) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const uint32 resolution = ResolveProfileAtlasResolution(desc_.specularProfileResolution);
    specularProfileTextures_.Clear();
    if (auto reserved = specularProfileTextures_.TryEnsureCapacity(slices); !reserved) {
        return reserved;
    }

    for (uint32 slice = 0; slice < slices; ++slice) {
        (void)specularProfileTextures_.TryPushBack(
            ReadyProfileTexture(handles, table.Row(slice).texture));
    }

    SpecularProfileAtlasLayout& stored = buffers.specularProfileAtlasLayout;
    bool same = !buffers.specularProfileAtlas.IsNull() && stored.resolution == resolution &&
                stored.revision == table.Revision() && stored.textures.Size() == slices;
    for (uint32 slice = 0; same && slice < slices; ++slice) {
        same = stored.textures[slice] == specularProfileTextures_[slice];
    }

    if (same) {
        auto state = handles.State(buffers.specularProfileAtlas);
        // 셰이딩이 읽으므로 장치 자원이 이어진 handle만 import한다(다른 profile atlas와 같다).
        if (state && state.Value() == RenderResourceState::Ready) {
            GraphImportOptions options;
            options.slices = slices;
            auto imported =
                graph.ImportTexture(buffers.specularProfileAtlas, "SpecularProfileAtlas", options);
            if (!imported) {
                return Result<void>::Failure(imported.Error());
            }

            out = imported.Value();
            return Result<void>::Success();
        }

        Log::Warning(LogRenderer, "Specular profile atlas texture is not ready; it is rebuilt");
    }

    if (table.LiveCount() != 0 && !specularProfileAtlasOpen_ &&
        !specularProfileAtlasMissingReported_) {
        specularProfileAtlasMissingReported_ = true;
        Log::Error(LogRenderer, "Renderer has specular profiles but the engine shader set has no "
                                "specular profile atlas shader (an old cook); they are drawn "
                                "white");
    }

    // 옛 handle을 넘길 자리를 그래프에 무엇을 더하기 전에 잡는다(export 뒤에는 실패하지 않는다).
    const RenderHandle previous = buffers.specularProfileAtlas;
    if (!previous.IsNull()) {
        if (auto reserved = retired.TryEnsureCapacity(retired.Size() + 1); !reserved) {
            return reserved;
        }
    }

    if (auto reserved = stored.textures.TryEnsureCapacity(slices); !reserved) {
        return reserved;
    }

    auto atlas = AddSpecularProfileAtlas(
        graph, cache, *shaders_, specularProfileAtlasOpen_ ? &specularProfileAtlas_ : nullptr,
        table, specularProfileTextures_.View(), resolution);
    if (!atlas) {
        return Result<void>::Failure(atlas.Error());
    }

    auto exported = graph.ExportTexture(atlas.Value());
    if (!exported) {
        return Result<void>::Failure(exported.Error());
    }

    if (!previous.IsNull()) {
        (void)retired.TryPushBack(previous);
    }

    stored.textures.Clear();
    (void)stored.textures.TryAppend(specularProfileTextures_.View());
    stored.resolution = resolution;
    stored.revision = table.Revision();
    buffers.specularProfileAtlas = exported.Value();
    out = atlas.Value();
    return Result<void>::Success();
}

RendererGpu::SpecularProfileAtlasHandles
RendererGpu::LatestSpecularProfileAtlas(RenderSceneId scene) const noexcept {
    SpecularProfileAtlasHandles out;
    if (const SceneBuffers* buffers = FindScene(scene); buffers != nullptr) {
        out.texture = buffers->specularProfileAtlas;
        out.resolution = buffers->specularProfileAtlasLayout.resolution;
        out.slices = static_cast<uint32>(buffers->specularProfileAtlasLayout.textures.Size());
    }

    return out;
}

} // namespace rocks::render

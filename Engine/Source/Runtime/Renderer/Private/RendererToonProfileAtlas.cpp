#include <Renderer/RendererGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Graphics/Device.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererLog.h>
#include <Renderer/ToonProfileAtlasGpu.h>

// 장면의 toon profile atlas를 두는 쪽이다(Docs/Design/ToonShading 5절).
namespace rocks::render {

namespace {

// 이번 프레임에 읽을 수 있는 패턴 texture만 남긴다.
RenderTextureRef ReadyToonPattern(const RenderHandleTable& handles,
                                  const RenderToonProfileTexture& pattern) noexcept {
    if (pattern.texture.IsNull()) {
        return RenderTextureRef{};
    }

    auto state = handles.State(RenderHandle{pattern.texture.slot});
    return state && state.Value() == RenderResourceState::Ready ? pattern.texture
                                                                : RenderTextureRef{};
}

} // namespace

Result<void> RendererGpu::PrepareToonProfileAtlas(const RenderHandleTable& handles,
                                                  RenderGraph& graph, PipelineCache& cache,
                                                  SceneBuffers& buffers,
                                                  Array<RenderHandle>& retired,
                                                  GraphTexture& out) noexcept {
    out = GraphTexture{};
    const RenderToonProfileTable& table = renderer_->ToonProfiles();
    const uint32 slices = table.RowCount();
    if (slices == 0) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const uint32 resolution = ResolveToonProfileResolution(desc_.toonProfileResolution);
    toonSources_.Clear();
    if (auto reserved = toonSources_.TryEnsureCapacity(slices); !reserved) {
        return reserved;
    }

    bool textured = false;
    for (uint32 slice = 0; slice < slices; ++slice) {
        const RenderToonProfileRow& profile = table.Row(slice);
        ToonProfileAtlasSource source;
        source.diffuseOffset = ReadyToonPattern(handles, profile.diffuseOffset);
        source.specularOffset = ReadyToonPattern(handles, profile.specularOffset);
        source.hatching = ReadyToonPattern(handles, profile.hatching);
        textured = textured || source.HasTexture();
        (void)toonSources_.TryPushBack(source);
    }

    ToonProfileAtlasLayout& stored = buffers.toonProfileAtlasLayout;
    bool same = !buffers.toonProfileAtlas.IsNull() && stored.resolution == resolution &&
                stored.revision == table.Revision() && stored.sources.Size() == slices;
    for (uint32 slice = 0; same && slice < slices; ++slice) {
        same = stored.sources[slice] == toonSources_[slice];
    }

    if (same) {
        auto state = handles.State(buffers.toonProfileAtlas);
        // 셰이딩이 읽으므로 장치 자원이 이어진 handle만 import한다(다른 profile atlas와 같다).
        if (state && state.Value() == RenderResourceState::Ready) {
            GraphImportOptions options;
            options.slices = slices;
            auto imported =
                graph.ImportTexture(buffers.toonProfileAtlas, "ToonProfileAtlas", options);
            if (!imported) {
                return Result<void>::Failure(imported.Error());
            }

            out = imported.Value();
            return Result<void>::Success();
        }

        Log::Warning(LogRenderer, "Toon profile atlas texture is not ready; it is rebuilt");
    }

    if (textured && !toonProfileAtlasOpen_ && !toonProfileAtlasMissingReported_) {
        toonProfileAtlasMissingReported_ = true;
        Log::Error(LogRenderer, "Renderer has toon profiles with pattern textures but the engine "
                                "shader set has no toon profile atlas shader (an old cook); they "
                                "are drawn without their patterns");
    }

    // 옛 handle을 넘길 자리를 그래프에 무엇을 더하기 전에 잡는다(export 뒤에는 실패하지 않는다).
    const RenderHandle previous = buffers.toonProfileAtlas;
    if (!previous.IsNull()) {
        if (auto reserved = retired.TryEnsureCapacity(retired.Size() + 1); !reserved) {
            return reserved;
        }
    }

    if (auto reserved = stored.sources.TryEnsureCapacity(slices); !reserved) {
        return reserved;
    }

    auto atlas = AddToonProfileAtlas(graph, cache, *shaders_,
                                     toonProfileAtlasOpen_ ? &toonProfileAtlas_ : nullptr, table,
                                     toonSources_.View(), resolution);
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

    stored.sources.Clear();
    (void)stored.sources.TryAppend(toonSources_.View());
    stored.resolution = resolution;
    stored.revision = table.Revision();
    buffers.toonProfileAtlas = exported.Value();
    out = atlas.Value();
    return Result<void>::Success();
}

RendererGpu::ToonProfileAtlasHandles
RendererGpu::LatestToonProfileAtlas(RenderSceneId scene) const noexcept {
    ToonProfileAtlasHandles out;
    if (const SceneBuffers* buffers = FindScene(scene); buffers != nullptr) {
        out.texture = buffers->toonProfileAtlas;
        out.resolution = buffers->toonProfileAtlasLayout.resolution;
        out.slices = static_cast<uint32>(buffers->toonProfileAtlasLayout.sources.Size());
    }

    return out;
}

} // namespace rocks::render

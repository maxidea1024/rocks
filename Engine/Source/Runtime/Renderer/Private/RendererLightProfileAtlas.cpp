#include <Renderer/RendererGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Graphics/Device.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/LightProfileAtlasGpu.h>
#include <Renderer/RectLightLtc.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererLog.h>

// 광원 profile atlas 텍스처다(Docs/Design/Renderer 32.14.6절 RS9e3 — slice 0 LTC 표, 1부터 IES).
namespace rocks::render {

Result<void> RendererGpu::PrepareLightProfileAtlas(const RenderHandleTable& handles,
                                                   RenderGraph& graph, PipelineCache& cache,
                                                   SceneBuffers& buffers,
                                                   Array<RenderHandle>& retired,
                                                   GraphTexture& out) noexcept {
    out = GraphTexture{};
    const LightProfileAtlasLayout& layout = renderer_->LightProfileAtlas();
    if (layout.resolution == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!buffers.lightProfileAtlas.IsNull() &&
        SameLightProfileAtlasLayout(buffers.lightProfileAtlasLayout, layout)) {
        auto state = handles.State(buffers.lightProfileAtlas);
        // 셰이딩이 읽으므로 장치 자원이 이어진 handle만 import한다(rect atlas와 같다).
        if (state && state.Value() == RenderResourceState::Ready) {
            GraphImportOptions options;
            options.slices = layout.SliceCount();
            auto imported =
                graph.ImportTexture(buffers.lightProfileAtlas, "LightProfileAtlas", options);
            if (!imported) {
                return Result<void>::Failure(imported.Error());
            }

            out = imported.Value();
            return Result<void>::Success();
        }

        Log::Warning(LogRenderer, "Light profile atlas texture is not ready; it is rebuilt");
    }

    // LTC 표 원 byte(32.14절 RS9e2b — 64 × 128 RGBA16Float)다.
    if (ltcTable_.IsEmpty()) {
        const usize bytes = usize{LtcTableSize} * LtcTableTextureHeight *
                            graphics::GetPixelFormatInfo(LtcTableFormat).blockBytes;
        if (!ltcTable_.TryResize(bytes) || !BuildLtcTableTexels(ltcTable_.View())) {
            ltcTable_.Clear();
            Log::Error(LogRenderer, "Renderer could not build the rect light LTC table");
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    // 옛 handle을 넘길 자리를 그래프에 무엇을 더하기 전에 잡는다(export 뒤에는 실패하지 않는다).
    const RenderHandle previous = buffers.lightProfileAtlas;
    if (!previous.IsNull()) {
        if (auto reserved = retired.TryEnsureCapacity(retired.Size() + 1); !reserved) {
            return reserved;
        }
    }

    LightProfileAtlasLayout& stored = buffers.lightProfileAtlasLayout;
    if (auto sized = stored.sources.TryResize(layout.sources.Size()); !sized) {
        return sized;
    }

    // IES가 있고 채우기 셰이더가 열렸으면 slice마다 그린다. 아니면 CPU byte(LTC slice와 IES 자리의
    // 1 — IES 없이 그린 것과 같다)를 올린다.
    // 광원 함수 slot(32.14.7절 RS9e4)도 그려야 하므로 RenderTarget 배열(채우기 길)이 필요하다.
    const bool profiles = !layout.sources.IsEmpty() || layout.lightFunctions > 0;
    const bool fill = profiles && lightProfileAtlasOpen_;
    if (profiles && !lightProfileAtlasOpen_ && !lightProfileAtlasMissingReported_) {
        lightProfileAtlasMissingReported_ = true;
        Log::Error(LogRenderer, "Renderer has IES light profiles or light functions but the engine "
                                "shader set has no light profile atlas shader (an old cook); those "
                                "lights are drawn without their profile or light function");
    }

    graphics::TextureDesc desc = LightProfileAtlasTextureDesc(layout);
    GraphTexture atlas{};
    if (fill) {
        graphics::TextureDesc ltcDesc;
        ltcDesc.width = LtcTableSize;
        ltcDesc.height = LtcTableTextureHeight;
        ltcDesc.usage = graphics::TextureUsage::Sampled;
        ltcDesc.format = LtcTableFormat;
        auto ltc = graph.CreateTexture(ltcDesc, "RectLightLtcTable");
        if (!ltc) {
            return Result<void>::Failure(ltc.Error());
        }

        if (auto uploaded = graph.UploadTexture(
                ltc.Value(), 0, Span<const uint8>(ltcTable_.Data(), ltcTable_.Size()));
            !uploaded) {
            return uploaded;
        }

        auto texture = graph.CreateTexture(desc, "LightProfileAtlas");
        if (!texture) {
            return Result<void>::Failure(texture.Error());
        }

        atlas = texture.Value();
        if (auto added = AddLightProfileAtlasPasses(graph, cache, *shaders_, lightProfileAtlas_,
                                                    layout, ltc.Value(), atlas);
            !added) {
            return added;
        }
    } else {
        desc.usage = graphics::TextureUsage::Sampled;
        auto texture = graph.CreateTexture(desc, "LightProfileAtlas");
        if (!texture) {
            return Result<void>::Failure(texture.Error());
        }

        atlas = texture.Value();
        // 올림 byte는 그래프 실행까지 살아야 해서 그래프 arena에 둔다.
        const usize sliceBytes = LightProfileAtlasSliceBytes(layout.resolution);
        const usize totalBytes = sliceBytes * layout.SliceCount();
        auto bytes = graph.Arena().TryNewArray<uint8>(totalBytes);
        if (!bytes) {
            return Result<void>::Failure(bytes.Error());
        }

        uint8* data = bytes.Value().Data();
        if (auto built = BuildLightProfileAtlasLtcSlice(ltcTable_.View(), layout.resolution,
                                                        Span<uint8>(data, sliceBytes));
            !built) {
            return built;
        }

        for (uint32 slice = LightProfileAtlasFirstProfileSlice; slice < layout.SliceCount();
             ++slice) {
            if (auto built = BuildLightProfileAtlasUnitSlice(
                    layout.resolution, Span<uint8>(data + sliceBytes * slice, sliceBytes));
                !built) {
                return built;
            }
        }

        if (auto uploaded = graph.UploadTexture(atlas, 0, Span<const uint8>(data, totalBytes));
            !uploaded) {
            return uploaded;
        }
    }

    auto exported = graph.ExportTexture(atlas);
    if (!exported) {
        return Result<void>::Failure(exported.Error());
    }

    if (!previous.IsNull()) {
        (void)retired.TryPushBack(previous);
    }

    for (usize index = 0; index < layout.sources.Size(); ++index) {
        stored.sources[index] = layout.sources[index];
    }

    stored.resolution = layout.resolution;
    stored.lightFunctions = layout.lightFunctions;
    buffers.lightProfileAtlasRenderTarget = fill;
    buffers.lightProfileAtlas = exported.Value();
    out = atlas;
    return Result<void>::Success();
}

} // namespace rocks::render

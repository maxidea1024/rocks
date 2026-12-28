#include <Renderer/ToonProfileAtlasGpu.h>

#include "RecordedTextureImport.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <Platform/Atomics.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/FullscreenPass.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>

namespace rocks::render {

namespace {

TraceScopeName ToonProfileAtlasFillPassName("Renderer.ToonProfileAtlasFill");

struct ToonProfileAtlasRecord {
    const ShaderResourceMap* resourceMap = nullptr;
    const ToonProfileAtlasParameters* parameters = nullptr;
    ToonProfileAtlasConstants constants{};
    graphics::Viewport viewport;
    graphics::ScissorRect scissor;
    graphics::PipelineHandle pipeline;
    uint32* failures = nullptr;
};

void ExecuteToonProfileAtlasPass(GraphPassContext& pass,
                                 const ToonProfileAtlasRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    commands.SetPipeline(record.pipeline);
    commands.SetViewport(record.viewport);
    commands.SetScissor(record.scissor);
    if (!pass.SetParameters(*record.resourceMap, record.parameters) ||
        !commands.SetDrawConstants(graphics::DrawConstantBytes(record.constants))) {
        if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
            Log::Error(LogRenderer, "Renderer toon profile atlas could not bind its constants or "
                                    "resources; the atlas slice stays undefined");
        }

        return;
    }

    DrawFullscreenTriangle(commands);
}

graphics::TextureDesc ToonProfileAtlasTextureDesc(uint32 resolution, uint32 slices,
                                                  graphics::TextureUsage usage) noexcept {
    graphics::TextureDesc desc;
    desc.dimension = graphics::TextureDimension::Texture2DArray;
    desc.width = resolution;
    desc.height = ToonProfileAtlasHeight(resolution);
    desc.arraySize = slices;
    desc.format = ToonProfileAtlasFormat;
    desc.usage = usage;
    return desc;
}

graphics::SamplerDesc ToonPatternSampler() noexcept {
    graphics::SamplerDesc sampler;
    sampler.filter = graphics::Filter::Trilinear;
    sampler.addressU = graphics::AddressMode::Wrap;
    sampler.addressV = graphics::AddressMode::Wrap;
    sampler.addressW = graphics::AddressMode::Wrap;
    return sampler;
}

// 패턴 없이 CPU 값만 올린 atlas다. 패턴 타일은 0이고 세기도 0이다.
Result<GraphTexture> UploadToonProfileAtlas(RenderGraph& graph, const RenderToonProfileTable& table,
                                            uint32 resolution) noexcept {
    const uint32 slices = table.RowCount();
    const usize sliceValues = ToonProfileSliceValues(resolution);
    auto values = graph.Arena().TryNewArray<uint16>(sliceValues * slices);
    if (!values) {
        return Result<GraphTexture>::Failure(values.Error());
    }

    const Span<uint16> all = values.Value();
    for (uint16& value : all) {
        value = 0;
    }

    for (uint32 slice = 0; slice < slices; ++slice) {
        const Span<uint16> rows(all.Data() + sliceValues * slice, ToonProfileRowValues(resolution));
        if (auto built =
                BuildToonProfileRows(table.Row(slice), ToonPatternAvailability{}, resolution, rows);
            !built) {
            return Result<GraphTexture>::Failure(built.Error());
        }
    }

    auto atlas = graph.CreateTexture(
        ToonProfileAtlasTextureDesc(resolution, slices, graphics::TextureUsage::Sampled),
        "ToonProfileAtlas");
    if (!atlas) {
        return atlas;
    }

    if (auto uploaded = graph.UploadTexture(atlas.Value(), 0,
                                            AsBytes(Span<const uint16>(all.Data(), all.Size())));
        !uploaded) {
        return Result<GraphTexture>::Failure(uploaded.Error());
    }

    return atlas;
}

// slice마다의 앞 다섯 행을 세로로 이은 텍스처다(폭 N, 높이 5 × slice 수).
Result<GraphTexture> UploadToonProfileRows(RenderGraph& graph, const RenderToonProfileTable& table,
                                           Span<const ToonProfileAtlasSource> sources,
                                           uint32 resolution) noexcept {
    const usize rowValues = ToonProfileRowValues(resolution);
    auto values = graph.Arena().TryNewArray<uint16>(rowValues * sources.Size());
    if (!values) {
        return Result<GraphTexture>::Failure(values.Error());
    }

    const Span<uint16> all = values.Value();
    for (usize slice = 0; slice < sources.Size(); ++slice) {
        const ToonProfileAtlasSource& source = sources[slice];
        ToonPatternAvailability patterns;
        patterns.diffuseOffset = !source.diffuseOffset.IsNull();
        patterns.specularOffset = !source.specularOffset.IsNull();
        patterns.hatching = !source.hatching.IsNull();
        if (auto built =
                BuildToonProfileRows(table.Row(static_cast<uint32>(slice)), patterns, resolution,
                                     Span<uint16>(all.Data() + rowValues * slice, rowValues));
            !built) {
            return Result<GraphTexture>::Failure(built.Error());
        }
    }

    graphics::TextureDesc desc;
    desc.width = resolution;
    desc.height = ToonProfileRowCount * static_cast<uint32>(sources.Size());
    desc.format = ToonProfileAtlasFormat;
    desc.usage = graphics::TextureUsage::Sampled;
    auto texture = graph.CreateTexture(desc, "ToonProfileRows");
    if (!texture) {
        return texture;
    }

    if (auto uploaded = graph.UploadTexture(texture.Value(), 0,
                                            AsBytes(Span<const uint16>(all.Data(), all.Size())));
        !uploaded) {
        return Result<GraphTexture>::Failure(uploaded.Error());
    }

    return texture;
}

// 패턴이 없는 자리에 넣는 검정 1 × 1이다(세기가 0이라 값은 쓰이지 않는다).
Result<GraphTexture> UploadToonBlackPattern(RenderGraph& graph) noexcept {
    graphics::TextureDesc desc;
    desc.width = 1;
    desc.height = 1;
    desc.format = graphics::PixelFormat::RGBA8Unorm;
    desc.usage = graphics::TextureUsage::Sampled;
    auto texture = graph.CreateTexture(desc, "ToonPatternBlack");
    if (!texture) {
        return texture;
    }

    const uint8 texel[4] = {};
    if (auto uploaded = graph.UploadTexture(texture.Value(), 0, Span<const uint8>(texel, 4));
        !uploaded) {
        return Result<GraphTexture>::Failure(uploaded.Error());
    }

    return texture;
}

// 패턴 하나를 import한다(null이면 black).
Result<GraphTexture> ImportToonPattern(RenderGraph& graph, const RenderTextureRef& pattern,
                                       uint32 mips, GraphTexture black) noexcept {
    if (pattern.IsNull()) {
        return Result<GraphTexture>::Success(black);
    }

    return ImportRecordedTexture(graph, pattern, mips, 1, "ToonPatternTexture");
}

// 들인 패턴에서 읽을 밉이다(패턴이 없으면 0).
float ImportedPatternMip(const RenderGraph& graph, const RenderTextureRef& pattern,
                         const RenderProfileTexture& recorded, GraphTexture imported,
                         uint32 resolution) noexcept {
    return pattern.IsNull()
               ? 0.0f
               : ToonPatternMip(WithDeviceMips(recorded, graph.MipLevels(imported)), resolution);
}

} // namespace

Result<void> OpenToonProfileAtlas(Allocator& allocator, ShaderSet& shaders,
                                  ToonProfileAtlasShaders& out) noexcept {
    auto fill = shaders.FindEntry(ToonProfileAtlasFillPixelType.hash, shader::NoVertexInputType);
    if (!fill && fill.Error() == ErrorCode::NotFound) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto vertex = shaders.FindEntry(FullscreenTriangleVertexType.hash, shader::NoVertexInputType);
    if (!fill || !vertex) {
        const ErrorCode error = !fill ? fill.Error() : vertex.Error();
        Log::Error(LogRenderer,
                   "Renderer toon profile atlas needs ToonProfileAtlasFillPixel and "
                   "FullscreenTriangleVertex in the engine shader set: {Error}",
                   ErrorCodeName(error));
        return Result<void>::Failure(error);
    }

    const shader::ShaderBindingLayout* stages[] = {shaders.BindingLayout(vertex.Value()),
                                                   shaders.BindingLayout(fill.Value())};
    const char* reason = nullptr;
    auto map = ShaderResourceMap::Build(
        allocator, shader::ShaderParameterLayoutOf<ToonProfileAtlasParameters>(), stages,
        graphics::PipelineBindingNames{}, &reason);
    if (!map) {
        Log::Error(LogRenderer, "Renderer toon profile atlas resource map failed: {Reason}",
                   reason != nullptr ? reason : "no reason");
        return Result<void>::Failure(map.Error());
    }

    auto owned = UniquePtr<ShaderResourceMap>::TryMake(allocator, Move(map.Value()));
    if (!owned) {
        return Result<void>::Failure(owned.Error());
    }

    out.vertexEntry = vertex.Value();
    out.fillEntry = fill.Value();
    out.fillMap = Move(owned.Value());
    return Result<void>::Success();
}

graphics::SamplerDesc ToonProfileAtlasSampler() noexcept {
    graphics::SamplerDesc sampler;
    sampler.filter = graphics::Filter::Bilinear;
    sampler.addressU = graphics::AddressMode::Clamp;
    sampler.addressV = graphics::AddressMode::Clamp;
    sampler.addressW = graphics::AddressMode::Clamp;
    return sampler;
}

Result<GraphTexture> AddToonProfileAtlas(RenderGraph& graph, PipelineCache& cache,
                                         ShaderSet& shaders, const ToonProfileAtlasShaders* opened,
                                         const RenderToonProfileTable& table,
                                         Span<const ToonProfileAtlasSource> sources,
                                         uint32 resolution) noexcept {
    if (sources.IsEmpty() || sources.Size() != table.RowCount() || resolution == 0 ||
        resolution != ResolveProfileAtlasResolution(resolution) ||
        (opened != nullptr && opened->fillMap == nullptr)) {
        return Result<GraphTexture>::Failure(ErrorCode::InvalidArgument);
    }

    bool textured = false;
    for (const ToonProfileAtlasSource& source : sources) {
        textured = textured || source.HasTexture();
    }

    if (!textured || opened == nullptr) {
        return UploadToonProfileAtlas(graph, table, resolution);
    }

    auto request = FullscreenPipelineRequest(shaders, opened->fillEntry, ToonProfileAtlasFormat);
    if (!request) {
        return Result<GraphTexture>::Failure(request.Error());
    }

    GraphicsPipelineRequest pipelineRequest = request.Value();
    pipelineRequest.vertexEntry = opened->vertexEntry;
    pipelineRequest.state.drawConstantBytes = sizeof(ToonProfileAtlasConstants);
    auto pipeline = cache.FindOrCreate(pipelineRequest);
    if (!pipeline) {
        Log::Error(LogRenderer,
                   "Renderer toon profile atlas pipeline could not be created: {Error}",
                   ErrorCodeName(pipeline.Error()));
        return Result<GraphTexture>::Failure(pipeline.Error());
    }

    auto rows = UploadToonProfileRows(graph, table, sources, resolution);
    if (!rows) {
        return rows;
    }

    auto black = UploadToonBlackPattern(graph);
    if (!black) {
        return black;
    }

    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (!failures) {
        return Result<GraphTexture>::Failure(failures.Error());
    }

    auto rowsView = graph.CreateTextureView(rows.Value(), graphics::TextureViewDesc{});
    if (!rowsView) {
        return Result<GraphTexture>::Failure(rowsView.Error());
    }

    const uint32 slices = table.RowCount();
    auto atlas = graph.CreateTexture(
        ToonProfileAtlasTextureDesc(resolution, slices, graphics::TextureUsage::RenderTarget),
        "ToonProfileAtlas");
    if (!atlas) {
        return atlas;
    }

    const uint32 height = ToonProfileAtlasHeight(resolution);
    for (uint32 slice = 0; slice < slices; ++slice) {
        const RenderToonProfileRow& profile = table.Row(slice);
        const ToonProfileAtlasSource& source = sources[slice];
        auto diffuse = ImportToonPattern(graph, source.diffuseOffset, profile.diffuseOffset.mips,
                                         black.Value());
        auto specular = ImportToonPattern(graph, source.specularOffset, profile.specularOffset.mips,
                                          black.Value());
        auto hatching =
            ImportToonPattern(graph, source.hatching, profile.hatching.mips, black.Value());
        const Result<GraphTexture>* const patterns[] = {&diffuse, &specular, &hatching};
        for (const Result<GraphTexture>* imported : patterns) {
            if (!*imported) {
                return Result<GraphTexture>::Failure(imported->Error());
            }
        }

        ToonProfileAtlasParameters* parameters =
            graph.AllocateParameters<ToonProfileAtlasParameters>();
        if (parameters == nullptr) {
            return Result<GraphTexture>::Failure(ErrorCode::OutOfMemory);
        }

        parameters->profileRows.view = rowsView.Value();
        parameters->diffuseOffsetTexture.texture = diffuse.Value();
        parameters->diffuseOffsetTexture.sampler = SamplerOverride::Of(ToonPatternSampler());
        parameters->specularOffsetTexture.texture = specular.Value();
        parameters->specularOffsetTexture.sampler = SamplerOverride::Of(ToonPatternSampler());
        parameters->hatchingTexture.texture = hatching.Value();
        parameters->hatchingTexture.sampler = SamplerOverride::Of(ToonPatternSampler());

        ToonProfileAtlasRecord record;
        record.constants.atlas = shader::ShaderInt4{
            static_cast<int32>(resolution), static_cast<int32>(slice * ToonProfileRowCount), 0, 0};
        record.constants.patternMips = shader::ShaderFloat4{
            ImportedPatternMip(graph, source.diffuseOffset, profile.diffuseOffset, diffuse.Value(),
                               resolution),
            ImportedPatternMip(graph, source.specularOffset, profile.specularOffset,
                               specular.Value(), resolution),
            ImportedPatternMip(graph, source.hatching, profile.hatching, hatching.Value(),
                               resolution),
            0.0f};
        record.resourceMap = opened->fillMap.Get();
        record.parameters = parameters;
        record.pipeline = pipeline.Value();
        record.failures = failures.Value();
        record.viewport = graphics::Viewport{
            0.0f, 0.0f, static_cast<float>(resolution), static_cast<float>(height), 0.0f, 1.0f};
        record.scissor = graphics::ScissorRect{0, 0, resolution, height};

        GraphPassAccesses accesses(graph);
        accesses.TextureView(rowsView.Value(), graphics::ResourceAccess::SrvGraphics);
        accesses.Texture(diffuse.Value(), graphics::ResourceAccess::SrvGraphics);
        if (specular.Value() != diffuse.Value()) {
            accesses.Texture(specular.Value(), graphics::ResourceAccess::SrvGraphics);
        }

        if (hatching.Value() != diffuse.Value() && hatching.Value() != specular.Value()) {
            accesses.Texture(hatching.Value(), graphics::ResourceAccess::SrvGraphics);
        }

        GraphColorTarget target;
        target.texture = atlas.Value();
        target.slice = slice;
        target.load = GraphLoadAction::DontCare;
        accesses.ColorTarget(target);
        auto added =
            graph.AddPass(ToonProfileAtlasFillPassName, GraphPassKind::Raster, GraphPassFlags::None,
                          accesses, [record](GraphPassContext& pass) noexcept {
                              ExecuteToonProfileAtlasPass(pass, record);
                          });
        if (!added) {
            return Result<GraphTexture>::Failure(added.Error());
        }
    }

    return atlas;
}

} // namespace rocks::render

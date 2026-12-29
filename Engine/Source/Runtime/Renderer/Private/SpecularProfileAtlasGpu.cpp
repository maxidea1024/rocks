#include <Renderer/SpecularProfileAtlasGpu.h>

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
#include <Shared/SpecularProfileLayout.h>

namespace rocks::render {

namespace {

TraceScopeName SpecularProfileAtlasFillPassName("Renderer.SpecularProfileAtlasFill");

struct SpecularProfileAtlasRecord {
    const ShaderResourceMap* resourceMap = nullptr;
    const SpecularProfileAtlasParameters* parameters = nullptr;
    SpecularProfileAtlasConstants constants{};
    graphics::Viewport viewport;
    graphics::ScissorRect scissor;
    graphics::PipelineHandle pipeline;
    uint32* failures = nullptr;
};

void ExecuteSpecularProfileAtlasPass(GraphPassContext& pass,
                                     const SpecularProfileAtlasRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    commands.SetPipeline(record.pipeline);
    commands.SetViewport(record.viewport);
    commands.SetScissor(record.scissor);
    if (!pass.SetParameters(*record.resourceMap, record.parameters) ||
        !commands.SetDrawConstants(graphics::DrawConstantBytes(record.constants))) {
        if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
            Log::Error(LogRenderer, "Renderer specular profile atlas could not bind its constants "
                                    "or resources; the atlas slice stays undefined");
        }

        return;
    }

    DrawFullscreenTriangle(commands);
}

graphics::TextureDesc SpecularProfileAtlasTextureDesc(uint32 resolution, uint32 slices,
                                                      graphics::TextureUsage usage) noexcept {
    graphics::TextureDesc desc;
    desc.dimension = graphics::TextureDimension::Texture2DArray;
    desc.width = resolution;
    desc.height = SpecularProfileAtlasHeight(resolution);
    desc.arraySize = slices;
    desc.format = SpecularProfileAtlasFormat;
    desc.usage = usage;
    return desc;
}

graphics::SamplerDesc SpecularProfileSourceSampler() noexcept {
    graphics::SamplerDesc sampler;
    sampler.filter = graphics::Filter::Trilinear;
    sampler.addressU = graphics::AddressMode::Clamp;
    sampler.addressV = graphics::AddressMode::Clamp;
    sampler.addressW = graphics::AddressMode::Clamp;
    return sampler;
}

// 모든 slice가 흰색인 atlas다.
Result<GraphTexture> UploadWhiteSpecularProfiles(RenderGraph& graph, uint32 slices,
                                                 uint32 resolution) noexcept {
    const usize sliceValues = SpecularProfileSliceValues(resolution);
    auto values = graph.Arena().TryNewArray<uint16>(sliceValues * slices);
    if (!values) {
        return Result<GraphTexture>::Failure(values.Error());
    }

    const Span<uint16> all = values.Value();
    for (uint32 slice = 0; slice < slices; ++slice) {
        if (auto built = BuildWhiteSpecularProfile(
                resolution, Span<uint16>(all.Data() + sliceValues * slice, sliceValues));
            !built) {
            return Result<GraphTexture>::Failure(built.Error());
        }
    }

    auto atlas = graph.CreateTexture(
        SpecularProfileAtlasTextureDesc(resolution, slices, graphics::TextureUsage::Sampled),
        "SpecularProfileAtlas");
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

// slice마다의 두 곡선 행을 세로로 이은 텍스처다(폭 = 표본 수, 높이 = 2 × slice 수).
Result<GraphTexture> UploadSpecularProfileCurves(RenderGraph& graph,
                                                 const RenderSpecularProfileTable& table) noexcept {
    const uint32 slices = table.RowCount();
    auto values = graph.Arena().TryNewArray<uint16>(SpecularProfileCurveValues * slices);
    if (!values) {
        return Result<GraphTexture>::Failure(values.Error());
    }

    const Span<uint16> all = values.Value();
    for (uint32 slice = 0; slice < slices; ++slice) {
        if (auto built = BuildSpecularProfileCurves(
                table.Row(slice), Span<uint16>(all.Data() + SpecularProfileCurveValues * slice,
                                               SpecularProfileCurveValues));
            !built) {
            return Result<GraphTexture>::Failure(built.Error());
        }
    }

    graphics::TextureDesc desc;
    desc.width = RenderSpecularProfileSamples;
    desc.height = SpecularProfileCurveRows * slices;
    desc.format = SpecularProfileAtlasFormat;
    desc.usage = graphics::TextureUsage::Sampled;
    auto texture = graph.CreateTexture(desc, "SpecularProfileCurves");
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

// 원본 텍스처가 없는 slice에 묶는 흰색 1 × 1이다(읽지 않는다).
Result<GraphTexture> UploadSpecularProfileBlank(RenderGraph& graph) noexcept {
    graphics::TextureDesc desc;
    desc.width = 1;
    desc.height = 1;
    desc.format = graphics::PixelFormat::RGBA8Unorm;
    desc.usage = graphics::TextureUsage::Sampled;
    auto texture = graph.CreateTexture(desc, "SpecularProfileBlank");
    if (!texture) {
        return texture;
    }

    const uint8 texel[4] = {255, 255, 255, 255};
    if (auto uploaded = graph.UploadTexture(texture.Value(), 0, Span<const uint8>(texel, 4));
        !uploaded) {
        return Result<GraphTexture>::Failure(uploaded.Error());
    }

    return texture;
}

} // namespace

Result<void> OpenSpecularProfileAtlas(Allocator& allocator, ShaderSet& shaders,
                                      SpecularProfileAtlasShaders& out) noexcept {
    auto fill =
        shaders.FindEntry(SpecularProfileAtlasFillPixelType.hash, shader::NoVertexInputType);
    if (!fill && fill.Error() == ErrorCode::NotFound) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto vertex = shaders.FindEntry(FullscreenTriangleVertexType.hash, shader::NoVertexInputType);
    if (!fill || !vertex) {
        const ErrorCode error = !fill ? fill.Error() : vertex.Error();
        Log::Error(LogRenderer,
                   "Renderer specular profile atlas needs SpecularProfileAtlasFillPixel and "
                   "FullscreenTriangleVertex in the engine shader set: {Error}",
                   ErrorCodeName(error));
        return Result<void>::Failure(error);
    }

    const shader::ShaderBindingLayout* stages[] = {shaders.BindingLayout(vertex.Value()),
                                                   shaders.BindingLayout(fill.Value())};
    const char* reason = nullptr;
    auto map = ShaderResourceMap::Build(
        allocator, shader::ShaderParameterLayoutOf<SpecularProfileAtlasParameters>(), stages,
        graphics::PipelineBindingNames{}, &reason);
    if (!map) {
        Log::Error(LogRenderer, "Renderer specular profile atlas resource map failed: {Reason}",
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

Result<GraphTexture> AddSpecularProfileAtlas(RenderGraph& graph, PipelineCache& cache,
                                             ShaderSet& shaders,
                                             const SpecularProfileAtlasShaders* opened,
                                             const RenderSpecularProfileTable& table,
                                             Span<const RenderTextureRef> textures,
                                             uint32 resolution) noexcept {
    const uint32 slices = table.RowCount();
    if (textures.IsEmpty() || textures.Size() != slices || resolution == 0 ||
        resolution != ResolveProfileAtlasResolution(resolution) ||
        (opened != nullptr && opened->fillMap == nullptr)) {
        return Result<GraphTexture>::Failure(ErrorCode::InvalidArgument);
    }

    if (table.LiveCount() == 0 || opened == nullptr) {
        return UploadWhiteSpecularProfiles(graph, slices, resolution);
    }

    auto request =
        FullscreenPipelineRequest(shaders, opened->fillEntry, SpecularProfileAtlasFormat);
    if (!request) {
        return Result<GraphTexture>::Failure(request.Error());
    }

    GraphicsPipelineRequest pipelineRequest = request.Value();
    pipelineRequest.vertexEntry = opened->vertexEntry;
    pipelineRequest.state.drawConstantBytes = sizeof(SpecularProfileAtlasConstants);
    auto pipeline = cache.FindOrCreate(pipelineRequest);
    if (!pipeline) {
        Log::Error(LogRenderer,
                   "Renderer specular profile atlas pipeline could not be created: {Error}",
                   ErrorCodeName(pipeline.Error()));
        return Result<GraphTexture>::Failure(pipeline.Error());
    }

    auto curves = UploadSpecularProfileCurves(graph, table);
    if (!curves) {
        return curves;
    }

    auto blank = UploadSpecularProfileBlank(graph);
    if (!blank) {
        return blank;
    }

    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (!failures) {
        return Result<GraphTexture>::Failure(failures.Error());
    }

    auto curvesView = graph.CreateTextureView(curves.Value(), graphics::TextureViewDesc{});
    if (!curvesView) {
        return Result<GraphTexture>::Failure(curvesView.Error());
    }

    auto atlas = graph.CreateTexture(
        SpecularProfileAtlasTextureDesc(resolution, slices, graphics::TextureUsage::RenderTarget),
        "SpecularProfileAtlas");
    if (!atlas) {
        return atlas;
    }

    const uint32 height = SpecularProfileAtlasHeight(resolution);
    for (uint32 slice = 0; slice < slices; ++slice) {
        const RenderSpecularProfileRow& profile = table.Row(slice);
        const bool textured = !textures[slice].IsNull();
        GraphTexture source = blank.Value();
        if (textured) {
            auto imported = ImportRecordedTexture(graph, textures[slice], profile.texture.mips, 1,
                                                  "SpecularProfileTexture");
            if (!imported) {
                return imported;
            }

            source = imported.Value();
        }

        SpecularProfileAtlasParameters* parameters =
            graph.AllocateParameters<SpecularProfileAtlasParameters>();
        if (parameters == nullptr) {
            return Result<GraphTexture>::Failure(ErrorCode::OutOfMemory);
        }

        parameters->profileCurves.view = curvesView.Value();
        parameters->profileTexture.texture = source;
        parameters->profileTexture.sampler = SamplerOverride::Of(SpecularProfileSourceSampler());

        SpecularProfileAtlasRecord record;
        record.constants.atlas = shader::ShaderInt4{
            static_cast<int32>(resolution), static_cast<int32>(slice * SpecularProfileCurveRows),
            static_cast<int32>(profile.halfVector ? SpecularProfileHalfVector
                                                  : SpecularProfileViewLight),
            static_cast<int32>(RenderSpecularProfileSamples)};
        record.constants.source = shader::ShaderFloat4{
            textured ? SpecularProfileMip(WithDeviceMips(profile.texture, graph.MipLevels(source)),
                                          resolution)
                     : 0.0f,
            textured ? 1.0f : 0.0f, static_cast<float>(SpecularProfileFilterSamples), 0.0f};
        record.resourceMap = opened->fillMap.Get();
        record.parameters = parameters;
        record.pipeline = pipeline.Value();
        record.failures = failures.Value();
        record.viewport = graphics::Viewport{
            0.0f, 0.0f, static_cast<float>(resolution), static_cast<float>(height), 0.0f, 1.0f};
        record.scissor = graphics::ScissorRect{0, 0, resolution, height};

        GraphPassAccesses accesses(graph);
        accesses.TextureView(curvesView.Value(), graphics::ResourceAccess::SrvGraphics);
        accesses.Texture(source, graphics::ResourceAccess::SrvGraphics);
        GraphColorTarget target;
        target.texture = atlas.Value();
        target.slice = slice;
        target.load = GraphLoadAction::DontCare;
        accesses.ColorTarget(target);
        auto added = graph.AddPass(SpecularProfileAtlasFillPassName, GraphPassKind::Raster,
                                   GraphPassFlags::None, accesses,
                                   [record](GraphPassContext& pass) noexcept {
                                       ExecuteSpecularProfileAtlasPass(pass, record);
                                   });
        if (!added) {
            return Result<GraphTexture>::Failure(added.Error());
        }
    }

    return atlas;
}

} // namespace rocks::render

#include <Renderer/LightProfileAtlasGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <Platform/Atomics.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/FullscreenPass.h>
#include <Renderer/RectLightLtc.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>

// 광원 profile atlas 채우기 pass다(Docs/Design/Renderer 32.14.6절 RS9e3).
namespace rocks::render {

namespace {

TraceScopeName LightProfileAtlasFillPassName("Renderer.LightProfileAtlasFill");

// 채우기 모드다(LightProfileAtlasConstants::controls.x — 셰이더와 같은 값).
constexpr float LightProfileAtlasModeLtc = 0.0f;
constexpr float LightProfileAtlasModeIes = 1.0f;

// pass 람다가 값으로 잡는 기록이다.
struct LightProfileAtlasRecord {
    const ShaderResourceMap* resourceMap = nullptr;
    const LightProfileAtlasParameters* parameters = nullptr;
    LightProfileAtlasConstants constants{};
    graphics::Viewport viewport;
    graphics::ScissorRect scissor;
    graphics::PipelineHandle pipeline;
    uint32* failures = nullptr;
};

void ExecuteLightProfileAtlasPass(GraphPassContext& pass,
                                  const LightProfileAtlasRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    commands.SetPipeline(record.pipeline);
    commands.SetViewport(record.viewport);
    commands.SetScissor(record.scissor);
    if (!pass.SetParameters(*record.resourceMap, record.parameters) ||
        !commands.SetDrawConstants(graphics::DrawConstantBytes(record.constants))) {
        if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
            Log::Error(LogRenderer, "Renderer light profile atlas could not bind its constants or "
                                    "resources; the atlas slice stays black");
        }

        return;
    }

    DrawFullscreenTriangle(commands);
}

} // namespace

Result<void> OpenLightProfileAtlas(Allocator& allocator, ShaderSet& shaders,
                                   LightProfileAtlasShaders& out) noexcept {
    auto fill = shaders.FindEntry(LightProfileAtlasFillPixelType.hash, shader::NoVertexInputType);
    if (!fill && fill.Error() == ErrorCode::NotFound) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto vertex = shaders.FindEntry(FullscreenTriangleVertexType.hash, shader::NoVertexInputType);
    if (!fill || !vertex) {
        Log::Error(LogRenderer,
                   "Renderer light profile atlas needs LightProfileAtlasFillPixel and "
                   "FullscreenTriangleVertex in the engine shader set: {Error}",
                   ErrorCodeName(!fill ? fill.Error() : vertex.Error()));
        return Result<void>::Failure(!fill ? fill.Error() : vertex.Error());
    }

    const shader::ShaderBindingLayout* stages[] = {shaders.BindingLayout(vertex.Value()),
                                                   shaders.BindingLayout(fill.Value())};
    const char* reason = nullptr;
    auto map = ShaderResourceMap::Build(
        allocator, shader::ShaderParameterLayoutOf<LightProfileAtlasParameters>(), stages,
        graphics::PipelineBindingNames{}, &reason);
    if (!map) {
        Log::Error(LogRenderer, "Renderer light profile atlas resource map failed: {Reason}",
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

graphics::TextureDesc LightProfileAtlasTextureDesc(const LightProfileAtlasLayout& layout) noexcept {
    graphics::TextureDesc desc;
    desc.dimension = graphics::TextureDimension::Texture2DArray;
    desc.width = layout.resolution;
    desc.height = layout.resolution;
    desc.arraySize = layout.SliceCount();
    desc.format = LightProfileAtlasFormat;
    desc.usage = graphics::TextureUsage::RenderTarget;
    return desc;
}

graphics::SamplerDesc LightProfileAtlasSampler() noexcept {
    graphics::SamplerDesc sampler;
    sampler.filter = graphics::Filter::Bilinear;
    sampler.addressU = graphics::AddressMode::Clamp;
    sampler.addressV = graphics::AddressMode::Clamp;
    sampler.addressW = graphics::AddressMode::Clamp;
    return sampler;
}

Result<void> AddLightProfileAtlasPasses(RenderGraph& graph, PipelineCache& cache,
                                        ShaderSet& shaders, const LightProfileAtlasShaders& opened,
                                        const LightProfileAtlasLayout& layout,
                                        GraphTexture ltcTable, GraphTexture atlas) noexcept {
    if (opened.fillMap == nullptr || layout.resolution == 0 || ltcTable.IsNull() ||
        atlas.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto request = FullscreenPipelineRequest(shaders, opened.fillEntry, LightProfileAtlasFormat);
    if (!request) {
        return Result<void>::Failure(request.Error());
    }

    GraphicsPipelineRequest pipelineRequest = request.Value();
    pipelineRequest.vertexEntry = opened.vertexEntry;
    pipelineRequest.state.drawConstantBytes = sizeof(LightProfileAtlasConstants);
    auto pipeline = cache.FindOrCreate(pipelineRequest);
    if (!pipeline) {
        Log::Error(LogRenderer,
                   "Renderer light profile atlas pipeline could not be created: {Error}",
                   ErrorCodeName(pipeline.Error()));
        return Result<void>::Failure(pipeline.Error());
    }

    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (!failures) {
        return Result<void>::Failure(failures.Error());
    }

    const float resolution = static_cast<float>(layout.resolution);
    // 광원 함수 slice(32.14.7절 RS9e4)는 매 프레임 따로 그린다.
    for (uint32 slice = 0; slice < layout.FirstLightFunctionSlice(); ++slice) {
        GraphTexture source = ltcTable;
        LightProfileAtlasRecord record;
        record.constants.controls =
            shader::ShaderFloat4{LightProfileAtlasModeLtc, static_cast<float>(LtcTableSize - 1),
                                 static_cast<float>(LtcTableTextureHeight - 1), resolution};
        if (slice >= LightProfileAtlasFirstProfileSlice) {
            const LightProfileAtlasSource& profile =
                layout.sources[slice - LightProfileAtlasFirstProfileSlice];
            GraphImportOptions options;
            options.mipLevels = profile.mips;
            auto imported = graph.ImportTexture(RenderHandle{profile.texture.slot},
                                                "LightProfileSourceTexture", options);
            if (!imported) {
                return Result<void>::Failure(imported.Error());
            }

            source = imported.Value();
            record.constants.controls =
                shader::ShaderFloat4{LightProfileAtlasModeIes, 0.0f, 0.0f, resolution};
        }

        LightProfileAtlasParameters* parameters =
            graph.AllocateParameters<LightProfileAtlasParameters>();
        if (parameters == nullptr) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        parameters->sourceTexture.texture = source;
        parameters->sourceTexture.sampler = SamplerOverride::Of(LightProfileAtlasSampler());
        record.resourceMap = opened.fillMap.Get();
        record.parameters = parameters;
        record.pipeline = pipeline.Value();
        record.failures = failures.Value();
        record.viewport = graphics::Viewport{0.0f, 0.0f, resolution, resolution, 0.0f, 1.0f};
        record.scissor = graphics::ScissorRect{0, 0, layout.resolution, layout.resolution};
        GraphPassAccesses accesses(graph);
        accesses.Texture(source, graphics::ResourceAccess::SrvGraphics);
        GraphColorTarget target;
        target.texture = atlas;
        target.slice = slice;
        target.load = GraphLoadAction::DontCare;
        accesses.ColorTarget(target);
        auto added = graph.AddPass(LightProfileAtlasFillPassName, GraphPassKind::Raster,
                                   GraphPassFlags::None, accesses,
                                   [record](GraphPassContext& pass) noexcept {
                                       ExecuteLightProfileAtlasPass(pass, record);
                                   });
        if (!added) {
            return Result<void>::Failure(added.Error());
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::render

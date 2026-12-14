#include <Renderer/RectLightAtlasGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <Platform/Atomics.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/FullscreenPass.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>

// rect light source texture atlas 채우기·필터 pass다(Docs/Design/Renderer 32.14.5절 RS9e2c).
namespace rocks::render {

namespace {

TraceScopeName RectLightAtlasFillPassName("Renderer.RectLightAtlasFill");
TraceScopeName RectLightAtlasFilterPassName("Renderer.RectLightAtlasFilter");
TraceScopeName RectLightAtlasClearPassName("Renderer.RectLightAtlasClear");

// pass 람다가 값으로 잡는 기록이다.
struct RectAtlasRecord {
    const ShaderResourceMap* resourceMap = nullptr;
    const RectLightAtlasParameters* parameters = nullptr;
    RectLightAtlasConstants constants{};
    graphics::Viewport viewport;
    graphics::ScissorRect scissor;
    graphics::PipelineHandle pipeline;
    // 필터의 읽기 view(기준 mip은 기록 때 장치 능력으로 정한다 — ViewBaseMip)다.
    GraphTextureView sourceView;
    bool filter = false;
    uint32* failures = nullptr;
};

Result<UniquePtr<ShaderResourceMap>> BuildAtlasMap(Allocator& allocator, ShaderSet& shaders,
                                                   uint32 vertex, uint32 pixel,
                                                   const char* what) noexcept {
    const shader::ShaderBindingLayout* stages[] = {shaders.BindingLayout(vertex),
                                                   shaders.BindingLayout(pixel)};
    const char* reason = nullptr;
    auto map = ShaderResourceMap::Build(allocator,
                                        shader::ShaderParameterLayoutOf<RectLightAtlasParameters>(),
                                        stages, graphics::PipelineBindingNames{}, &reason);
    if (!map) {
        Log::Error(LogRenderer, "Renderer rect light atlas {Pass} resource map failed: {Reason}",
                   StringView(what), reason != nullptr ? reason : "no reason");
        return Result<UniquePtr<ShaderResourceMap>>::Failure(map.Error());
    }

    return UniquePtr<ShaderResourceMap>::TryMake(allocator, Move(map.Value()));
}

graphics::Viewport AtlasViewport(IntVec2 origin, IntVec2 size) noexcept {
    return graphics::Viewport{static_cast<float>(origin.x),
                              static_cast<float>(origin.y),
                              static_cast<float>(size.x),
                              static_cast<float>(size.y),
                              0.0f,
                              1.0f};
}

graphics::ScissorRect AtlasScissor(IntVec2 origin, IntVec2 size) noexcept {
    return graphics::ScissorRect{static_cast<uint32>(origin.x), static_cast<uint32>(origin.y),
                                 static_cast<uint32>(size.x), static_cast<uint32>(size.y)};
}

shader::ShaderFloat4 RectOf(IntVec2 origin, IntVec2 size) noexcept {
    return shader::ShaderFloat4{static_cast<float>(origin.x), static_cast<float>(origin.y),
                                static_cast<float>(size.x), static_cast<float>(size.y)};
}

IntVec2 AtMip(IntVec2 value, uint32 mip) noexcept {
    return IntVec2(value.x >> mip, value.y >> mip);
}

void ExecuteAtlasPass(GraphPassContext& pass, const RectAtlasRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    commands.SetPipeline(record.pipeline);
    commands.SetViewport(record.viewport);
    commands.SetScissor(record.scissor);
    RectLightAtlasConstants constants = record.constants;
    if (record.filter) {
        constants.controls.y = static_cast<float>(pass.ViewBaseMip(record.sourceView));
    }

    if (!pass.SetParameters(*record.resourceMap, record.parameters) ||
        !commands.SetDrawConstants(graphics::DrawConstantBytes(constants))) {
        if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
            Log::Error(LogRenderer, "Renderer rect light atlas could not bind its constants or "
                                    "resources; the atlas slot stays black");
        }

        return;
    }

    DrawFullscreenTriangle(commands);
}

} // namespace

Result<void> OpenRectLightAtlas(Allocator& allocator, ShaderSet& shaders,
                                RectLightAtlasShaders& out) noexcept {
    auto fill = shaders.FindEntry(RectLightAtlasFillPixelType.hash, shader::NoVertexInputType);
    if (!fill) {
        return Result<void>::Failure(fill.Error());
    }

    auto filter = shaders.FindEntry(RectLightAtlasFilterPixelType.hash, shader::NoVertexInputType);
    auto vertex = shaders.FindEntry(FullscreenTriangleVertexType.hash, shader::NoVertexInputType);
    if (!filter || !vertex) {
        Log::Error(LogRenderer,
                   "Renderer rect light atlas needs RectLightAtlasFilterPixel and "
                   "FullscreenTriangleVertex in the engine shader set: {Error}",
                   ErrorCodeName(!filter ? filter.Error() : vertex.Error()));
        return Result<void>::Failure(!filter ? filter.Error() : vertex.Error());
    }

    auto fillMap = BuildAtlasMap(allocator, shaders, vertex.Value(), fill.Value(), "fill");
    auto filterMap = BuildAtlasMap(allocator, shaders, vertex.Value(), filter.Value(), "filter");
    if (!fillMap || !filterMap) {
        return Result<void>::Failure(!fillMap ? fillMap.Error() : filterMap.Error());
    }

    out.vertexEntry = vertex.Value();
    out.fillEntry = fill.Value();
    out.filterEntry = filter.Value();
    out.fillMap = Move(fillMap.Value());
    out.filterMap = Move(filterMap.Value());
    return Result<void>::Success();
}

graphics::TextureDesc RectLightAtlasTextureDesc(const RectLightAtlasLayout& layout) noexcept {
    graphics::TextureDesc desc;
    desc.width = layout.resolution;
    desc.height = layout.resolution;
    desc.mipLevels = layout.mipCount;
    desc.format = RectLightAtlasFormat;
    desc.usage = graphics::TextureUsage::RenderTarget;
    return desc;
}

graphics::SamplerDesc RectLightAtlasSampler() noexcept {
    graphics::SamplerDesc sampler;
    sampler.filter = graphics::Filter::Trilinear;
    sampler.addressU = graphics::AddressMode::Clamp;
    sampler.addressV = graphics::AddressMode::Clamp;
    sampler.addressW = graphics::AddressMode::Clamp;
    return sampler;
}

Result<void> AddRectLightAtlasPasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                     const RectLightAtlasShaders& opened,
                                     const RectLightAtlasLayout& layout,
                                     GraphTexture atlas) noexcept {
    if (opened.fillMap == nullptr || opened.filterMap == nullptr || layout.resolution == 0 ||
        layout.slots.IsEmpty() || atlas.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Result<graphics::PipelineHandle> pipelines[2] = {
        Result<graphics::PipelineHandle>::Failure(ErrorCode::NotReady),
        Result<graphics::PipelineHandle>::Failure(ErrorCode::NotReady)};
    const uint32 entries[2] = {opened.fillEntry, opened.filterEntry};
    for (uint32 index = 0; index < 2; ++index) {
        auto request = FullscreenPipelineRequest(shaders, entries[index], RectLightAtlasFormat);
        if (!request) {
            return Result<void>::Failure(request.Error());
        }

        GraphicsPipelineRequest pipeline = request.Value();
        pipeline.vertexEntry = opened.vertexEntry;
        pipeline.state.drawConstantBytes = sizeof(RectLightAtlasConstants);
        pipelines[index] = cache.FindOrCreate(pipeline);
        if (!pipelines[index]) {
            Log::Error(LogRenderer,
                       "Renderer rect light atlas pipeline could not be created: {Error}",
                       ErrorCodeName(pipelines[index].Error()));
            return Result<void>::Failure(pipelines[index].Error());
        }
    }

    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (!failures) {
        return Result<void>::Failure(failures.Error());
    }

    // 원 texture import(같은 handle은 한 번)다.
    struct Imported {
        RenderTextureRef texture;
        GraphTexture imported;
    };

    auto imported = graph.Arena().TryNewArray<Imported>(layout.slots.Size());
    if (!imported) {
        return Result<void>::Failure(imported.Error());
    }

    usize importedCount = 0;
    // mip마다 처음 그리는 pass는 대상 mip 전체를 지운다(이 mip의 나머지 자리는 0 — 셰이더는 슬롯
    // 안만 읽는다).
    bool cleared[RectLightAtlasMaxMipCount] = {};
    for (const RectLightAtlasSlot& slot : layout.slots) {
        GraphTexture source{};
        for (usize index = 0; index < importedCount; ++index) {
            if (imported.Value()[index].texture == slot.source.texture) {
                source = imported.Value()[index].imported;
            }
        }

        if (source.IsNull()) {
            GraphImportOptions options;
            options.mipLevels = slot.source.mips;
            auto texture = graph.ImportTexture(RenderHandle{slot.source.texture.slot},
                                               "RectLightSourceTexture", options);
            if (!texture) {
                return Result<void>::Failure(texture.Error());
            }

            source = texture.Value();
            imported.Value()[importedCount++] = Imported{slot.source.texture, source};
        }

        for (uint32 mip = 0; mip <= slot.maxMip && mip < layout.mipCount; ++mip) {
            const bool filter = mip > 0;
            RectLightAtlasParameters* parameters =
                graph.AllocateParameters<RectLightAtlasParameters>();
            if (parameters == nullptr) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            RectAtlasRecord record;
            record.resourceMap = filter ? opened.filterMap.Get() : opened.fillMap.Get();
            record.parameters = parameters;
            record.pipeline = pipelines[filter ? 1 : 0].Value();
            record.failures = failures.Value();
            record.filter = filter;
            const IntVec2 origin = AtMip(slot.origin, mip);
            const IntVec2 size = AtMip(slot.size, mip);
            record.viewport = AtlasViewport(origin, size);
            record.scissor = AtlasScissor(origin, size);
            record.constants.targetRect = RectOf(origin, size);
            GraphPassAccesses accesses(graph);
            if (filter) {
                graphics::TextureViewDesc read;
                read.firstMip = mip - 1;
                read.mipCount = 1;
                auto view = graph.CreateTextureView(atlas, read);
                if (!view) {
                    return Result<void>::Failure(view.Error());
                }

                parameters->sourceAtlas.view = view.Value();
                record.sourceView = view.Value();
                record.constants.sourceRect =
                    RectOf(AtMip(slot.origin, mip - 1), AtMip(slot.size, mip - 1));
                accesses.TextureView(view.Value(), graphics::ResourceAccess::SrvGraphics);
            } else {
                parameters->sourceTexture.texture = source;
                parameters->sourceTexture.sampler = SamplerOverride::Of(RectLightAtlasSampler());
                const float* scaleOffset = slot.source.scaleOffset;
                record.constants.sourceRect = shader::ShaderFloat4{scaleOffset[0], scaleOffset[1],
                                                                   scaleOffset[2], scaleOffset[3]};
                const graphics::ChannelSwizzle& swizzle = slot.source.swizzle;
                record.constants.swizzle = shader::ShaderFloat4{
                    static_cast<float>(swizzle.red), static_cast<float>(swizzle.green),
                    static_cast<float>(swizzle.blue), static_cast<float>(swizzle.alpha)};
                record.constants.controls =
                    shader::ShaderFloat4{static_cast<float>(layout.mipBias), 0.0f, 0.0f, 0.0f};
                accesses.Texture(source, graphics::ResourceAccess::SrvGraphics);
            }

            GraphColorTarget target;
            target.texture = atlas;
            target.mipLevel = mip;
            target.load = cleared[mip] ? GraphLoadAction::Load : GraphLoadAction::Clear;
            cleared[mip] = true;
            accesses.ColorTarget(target);
            auto added = graph.AddPass(
                filter ? RectLightAtlasFilterPassName : RectLightAtlasFillPassName,
                GraphPassKind::Raster, GraphPassFlags::None, accesses,
                [record](GraphPassContext& pass) noexcept { ExecuteAtlasPass(pass, record); });
            if (!added) {
                return Result<void>::Failure(added.Error());
            }
        }
    }

    // 슬롯이 닿지 않은 mip은 지운다(atlas 전체가 정해진 값이다).
    for (uint32 mip = 0; mip < layout.mipCount; ++mip) {
        if (cleared[mip]) {
            continue;
        }

        GraphPassAccesses accesses(graph);
        GraphColorTarget target;
        target.texture = atlas;
        target.mipLevel = mip;
        target.load = GraphLoadAction::Clear;
        accesses.ColorTarget(target);
        auto added =
            graph.AddPass(RectLightAtlasClearPassName, GraphPassKind::Raster, GraphPassFlags::None,
                          accesses, [](GraphPassContext&) noexcept {});
        if (!added) {
            return Result<void>::Failure(added.Error());
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::render

#include <Renderer/AmbientCubemapGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <Platform/Atomics.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/FullscreenPass.h>
#include <RenderBase/PipelineStatePresets.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/RendererLog.h>
#include <Renderer/SkyLightGpu.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>

// ambient cubemap 합성 pass다(Docs/Design/Renderer 52.9절 TLV4b).
namespace rocks::render {

namespace {

TraceScopeName AmbientCubemapCompositePassName("Renderer.AmbientCubemapComposite");

// pass 람다가 값으로 잡는 기록이다(항목마다 자원·상수 — 배열은 그래프 arena).
struct AmbientCubemapCompositeRecord {
    SharedConstantBindings bindings;
    SharedConstantSlotMap slotMap;
    const ShaderResourceMap* resourceMap = nullptr;
    const AmbientCubemapCompositeParameters* parameters = nullptr;
    const AmbientCubemapCompositeConstants* constants = nullptr;
    uint32 drawCount = 0;
    graphics::Viewport viewport;
    graphics::ScissorRect scissor;
    graphics::PipelineHandle pipeline;
    uint32* failures = nullptr;
};

} // namespace

Result<void> OpenAmbientCubemapComposite(Allocator& allocator, ShaderSet& shaders,
                                         const SharedConstantSlotTable& slots,
                                         bool clearCoatBottomNormal, bool irisNormal,
                                         AmbientCubemapCompositeShaders& out) noexcept {
    // Deferred를 쿠킹하지 않은 집합에는 기본 퍼뮤테이션도 없다(NotFound — 로그 없음).
    if (auto present =
            shaders.FindEntry(AmbientCubemapCompositePixelType.hash, shader::NoVertexInputType);
        !present) {
        return Result<void>::Failure(present.Error());
    }

    const uint32 permutation =
        (clearCoatBottomNormal ? DeferredLightingClearCoatBottomNormal : 0u) |
        (irisNormal ? DeferredLightingIrisNormal : 0u);
    auto pixel = shaders.FindEntry(AmbientCubemapCompositePixelType.hash, shader::NoVertexInputType,
                                   permutation);
    if (!pixel) {
        Log::Error(LogRenderer,
                   "Renderer ambient cubemap composite needs the permutation {Permutation} "
                   "(CLEAR_COAT_BOTTOM_NORMAL={ClearCoat}, IRIS_NORMAL={Iris}) in the engine "
                   "shader set: {Error}",
                   permutation, clearCoatBottomNormal ? 1u : 0u, irisNormal ? 1u : 0u,
                   ErrorCodeName(pixel.Error()));
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    auto vertex = shaders.FindEntry(FullscreenTriangleVertexType.hash, shader::NoVertexInputType);
    if (!vertex) {
        Log::Error(LogRenderer,
                   "Renderer ambient cubemap composite needs FullscreenTriangleVertex in the "
                   "engine shader set: {Error}",
                   ErrorCodeName(vertex.Error()));
        return Result<void>::Failure(vertex.Error());
    }

    const shader::ShaderBindingLayout* stages[] = {shaders.BindingLayout(vertex.Value()),
                                                   shaders.BindingLayout(pixel.Value())};
    const char* reason = nullptr;
    auto slotMap = SharedConstantSlotMap::Build(slots, stages, &reason);
    if (!slotMap) {
        Log::Error(LogRenderer,
                   "Renderer ambient cubemap composite shared constant map failed: {Reason}",
                   reason != nullptr ? reason : "no reason");
        return Result<void>::Failure(slotMap.Error());
    }

    auto resourceMap = ShaderResourceMap::Build(
        allocator, shader::ShaderParameterLayoutOf<AmbientCubemapCompositeParameters>(), stages,
        graphics::PipelineBindingNames{}, &reason);
    if (!resourceMap) {
        Log::Error(LogRenderer, "Renderer ambient cubemap composite resource map failed: {Reason}",
                   reason != nullptr ? reason : "no reason");
        return Result<void>::Failure(resourceMap.Error());
    }

    auto map = UniquePtr<ShaderResourceMap>::TryMake(allocator, Move(resourceMap.Value()));
    if (!map) {
        return Result<void>::Failure(map.Error());
    }

    out.vertexEntry = vertex.Value();
    out.pixelEntry = pixel.Value();
    out.slotMap = slotMap.Value();
    out.resourceMap = Move(map.Value());
    return Result<void>::Success();
}

Result<void> AddAmbientCubemapCompositePass(RenderGraph& graph, PipelineCache& cache,
                                            ShaderSet& shaders,
                                            const AmbientCubemapCompositeShaders& opened,
                                            const DeferredLightingInputs& lighting,
                                            Span<const AmbientCubemapDraw> draws) noexcept {
    if (!opened.IsOpen() || lighting.bindings == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (draws.IsEmpty()) {
        return Result<void>::Success();
    }

    for (const AmbientCubemapDraw& draw : draws) {
        if (draw.cubemap.IsNull()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    auto request = FullscreenPipelineRequest(shaders, opened.pixelEntry, RendererSceneColorFormat);
    if (!request) {
        return Result<void>::Failure(request.Error());
    }

    GraphicsPipelineRequest pipeline = request.Value();
    pipeline.vertexEntry = opened.vertexEntry;
    pipeline.state.drawConstantBytes = sizeof(AmbientCubemapCompositeConstants);
    // UE TStaticBlendState<CW_RGBA, BO_Add, BF_One, BF_One, BO_Add, BF_One, BF_One>(가산 —
    // 산란 알파도 더한다).
    SetBlend(pipeline.state, AdditiveBlend());
    auto handle = cache.FindOrCreate(pipeline);
    if (!handle) {
        Log::Error(LogRenderer,
                   "Renderer ambient cubemap composite pipeline could not be created: {Error}",
                   ErrorCodeName(handle.Error()));
        return Result<void>::Failure(handle.Error());
    }

    const uint32 count = static_cast<uint32>(draws.Size());
    auto parameters = graph.Arena().TryNewArray<AmbientCubemapCompositeParameters>(count);
    auto constants = graph.Arena().TryNewArray<AmbientCubemapCompositeConstants>(count);
    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (!parameters || !constants || !failures) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const SamplerOverride sampler = SamplerOverride::Of(SkyLightCubeSampler());
    GraphColorTarget color;
    color.texture = lighting.sceneColor;
    color.load = GraphLoadAction::Load;
    GraphPassAccesses accesses(graph);
    accesses.ColorTarget(color)
        .Texture(lighting.depth, graphics::ResourceAccess::SrvGraphics)
        .Texture(lighting.gbufferA, graphics::ResourceAccess::SrvGraphics)
        .Texture(lighting.gbufferB, graphics::ResourceAccess::SrvGraphics)
        .Texture(lighting.gbufferC, graphics::ResourceAccess::SrvGraphics)
        .Texture(lighting.gbufferD, graphics::ResourceAccess::SrvGraphics)
        .Texture(lighting.screenAmbientOcclusion, graphics::ResourceAccess::SrvGraphics)
        .Texture(lighting.preintegratedGf, graphics::ResourceAccess::SrvGraphics);
    for (uint32 index = 0; index < count; ++index) {
        AmbientCubemapCompositeParameters& entry = parameters.Value()[index];
        entry = AmbientCubemapCompositeParameters{};
        entry.sceneDepth.texture = lighting.depth;
        entry.gbufferA.texture = lighting.gbufferA;
        entry.gbufferB.texture = lighting.gbufferB;
        entry.gbufferC.texture = lighting.gbufferC;
        entry.gbufferD.texture = lighting.gbufferD;
        entry.screenAmbientOcclusion.texture = lighting.screenAmbientOcclusion;
        entry.preintegratedGf.texture = lighting.preintegratedGf;
        entry.ambientCubemap.texture = draws[index].cubemap;
        entry.ambientCubemap.sampler = sampler;
        constants.Value()[index].tintMulScale =
            shader::ShaderFloat4{draws[index].tintMulScale[0], draws[index].tintMulScale[1],
                                 draws[index].tintMulScale[2], 0.0f};
        // 같은 cube를 두 번 적어도 그래프가 합친다.
        accesses.Texture(draws[index].cubemap, graphics::ResourceAccess::SrvGraphics);
    }

    AmbientCubemapCompositeRecord record{
        *lighting.bindings,
        opened.slotMap,
        opened.resourceMap.Get(),
        parameters.Value().Data(),
        constants.Value().Data(),
        count,
        graphics::Viewport{static_cast<float>(lighting.viewRectMin.x),
                           static_cast<float>(lighting.viewRectMin.y),
                           static_cast<float>(lighting.renderSize.x),
                           static_cast<float>(lighting.renderSize.y), 0.0f, 1.0f},
        graphics::ScissorRect{static_cast<uint32>(lighting.viewRectMin.x),
                              static_cast<uint32>(lighting.viewRectMin.y),
                              static_cast<uint32>(lighting.renderSize.x),
                              static_cast<uint32>(lighting.renderSize.y)},
        handle.Value(),
        failures.Value()};
    auto added = graph.AddPass(
        AmbientCubemapCompositePassName, GraphPassKind::Raster, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept {
            graphics::CommandContext& commands = pass.Commands();
            commands.SetPipeline(record.pipeline);
            commands.SetViewport(record.viewport);
            commands.SetScissor(record.scissor);
            if (!record.bindings.Apply(commands, record.slotMap)) {
                if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
                    Log::Error(LogRenderer, "Renderer ambient cubemap composite could not bind its "
                                            "constants; the pass adds no ambient cubemap");
                }

                return;
            }

            for (uint32 index = 0; index < record.drawCount; ++index) {
                const bool bound =
                    commands.SetDrawConstants(graphics::DrawConstantBytes(record.constants[index]))
                        .IsOk() &&
                    pass.SetParameters(*record.resourceMap, &record.parameters[index]).IsOk();
                if (!bound) {
                    // 틀린 값을 조용히 쓰지 않는다(그 항목은 빠진다 — 그래프마다 Error 한 번).
                    if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
                        Log::Error(LogRenderer,
                                   "Renderer ambient cubemap composite could not bind the "
                                   "resources of entry {Index}; the entry adds nothing",
                                   index);
                    }

                    continue;
                }

                DrawFullscreenTriangle(commands);
            }
        });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

} // namespace rocks::render

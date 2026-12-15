#include <Renderer/HeightFogGpu.h>
#include <Renderer/LightShaftGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <Platform/Atomics.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/FullscreenPass.h>
#include <RenderBase/PipelineStatePresets.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>

// height fog pass다(Docs/Design/Renderer 28.2절 RS5a, 표본별 판 31.9절 RS8b1).
namespace rocks::render {

namespace {

TraceScopeName HeightFogPassName("Renderer.HeightFog");
// 지역 안개 볼륨 buffer view의 이름 자리다(Renderer 40.5e절 LFV1 — 1표본·표본별 판이 같은 HLSL
// 이름).
constexpr uint32 HeightFogLocalFogVolumeDataSlot = 0;
constexpr uint32 HeightFogLocalFogVolumeTilesSlot = 1;

graphics::PipelineBindingNames HeightFogBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[HeightFogLocalFogVolumeDataSlot] = "localFogVolumeData";
    names.bufferViews[HeightFogLocalFogVolumeTilesSlot] = "localFogVolumeTiles";
    return names;
}

// UE 안개 블렌드다(TStaticBlendState<CW_RGB, BO_Add, BF_One, BF_SourceAlpha>).
constexpr graphics::ColorTargetBlend HeightFogBlend() noexcept {
    graphics::ColorTargetBlend blend;
    blend.enable = true;
    blend.sourceColor = graphics::BlendFactor::One;
    blend.destinationColor = graphics::BlendFactor::SourceAlpha;
    blend.sourceAlpha = graphics::BlendFactor::Zero;
    blend.destinationAlpha = graphics::BlendFactor::One;
    blend.writeMask = graphics::ColorWriteMask::Red | graphics::ColorWriteMask::Green |
                      graphics::ColorWriteMask::Blue;
    return blend;
}

// pass 람다가 값으로 잡는 기록이다. parameters는 표본 수에 맞는 파라미터 구조체(HeightFogParameters
// 또는 HeightFogMsaaParameters)다.
struct HeightFogRecord {
    SharedConstantBindings bindings;
    SharedConstantSlotMap slotMap;
    const ShaderResourceMap* resourceMap = nullptr;
    const void* parameters = nullptr;
    graphics::Viewport viewport;
    graphics::ScissorRect scissor;
    graphics::PipelineHandle pipeline;
    uint32* failures = nullptr;
};

} // namespace

Result<void> OpenHeightFog(Allocator& allocator, ShaderSet& shaders,
                           const SharedConstantSlotTable& slots, HeightFogShaders& out) noexcept {
    auto vertex = shaders.FindEntry(FullscreenTriangleVertexType.hash, shader::NoVertexInputType);
    if (!vertex) {
        Log::Error(LogRenderer,
                   "Renderer height fog needs FullscreenTriangleVertex in the engine shader set "
                   "(recook the engine shaders): {Error}",
                   ErrorCodeName(vertex.Error()));
        return Result<void>::Failure(vertex.Error());
    }

    HeightFogShaders opened;
    opened.vertexEntry = vertex.Value();
    const FullscreenPixelType single{HeightFogPixelType,
                                     shader::ShaderParameterLayoutOf<HeightFogParameters>(),
                                     HeightFogBindingNames()};
    const FullscreenPixelType msaa{HeightFogMsaaPixelType,
                                   shader::ShaderParameterLayoutOf<HeightFogMsaaParameters>(),
                                   HeightFogBindingNames()};
    if (auto pixels =
            OpenSampledFullscreenPixelShaders(allocator, shaders, slots, opened.vertexEntry, single,
                                              msaa, "height fog", opened.pixel);
        !pixels) {
        return pixels;
    }

    out = Move(opened);
    return Result<void>::Success();
}

Result<void> AddHeightFogPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                              const HeightFogShaders& opened,
                              const HeightFogInputs& inputs) noexcept {
    if (!opened.pixel.single.IsOpen() || inputs.bindings == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (inputs.volumetricFogIntegrated.IsNull()) {
        Log::Error(LogRenderer, "Renderer height fog needs the volumetric fog volume (or the empty "
                                "volume when it is off); the pass adds no fog");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (inputs.localFogVolumeData.IsNull() || inputs.localFogVolumeTiles.IsNull() ||
        inputs.localFogVolumeSkyIrradiance.IsNull()) {
        Log::Error(LogRenderer,
                   "Renderer height fog needs the local fog volume data, tiles and sky "
                   "irradiance (a header with no volumes when there are none); the "
                   "pass adds no fog");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (inputs.lightShaftOcclusion.IsNull()) {
        Log::Error(LogRenderer, "Renderer height fog needs the light shaft occlusion (or the white "
                                "texture without occlusion); the pass adds no fog");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (inputs.distantSkyLightLut.IsNull()) {
        Log::Error(LogRenderer, "Renderer height fog needs the distant sky light LUT (or the "
                                "black LUT without an atmosphere); the pass adds no fog");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const FullscreenPixelShader* pixel = opened.pixel.For(inputs.sampleCount);
    // 렌더러는 표본 수 판정에서 sampleRateShading과 열린 표본별 판을 요구하므로(31.9절 RS8b2) 이
    // Error는 호출 계약 위반에서만 난다(프레임마다 반복되지 않는다).
    if (pixel == nullptr) {
        Log::Error(LogRenderer,
                   "Renderer height fog has no shader for {Samples} samples (sample rate shading "
                   "is missing or the count is not 1, 2 or 4); the pass adds no fog",
                   inputs.sampleCount);
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    auto request = FullscreenPipelineRequest(shaders, pixel->entry, RendererSceneColorFormat);
    if (!request) {
        return Result<void>::Failure(request.Error());
    }

    GraphicsPipelineRequest pipeline = request.Value();
    pipeline.vertexEntry = opened.vertexEntry;
    pipeline.state.sampleCount = inputs.sampleCount;
    SetBlend(pipeline.state, HeightFogBlend());
    pipeline.state.bindings = HeightFogBindingNames();
    // 파이프라인은 이 자리(소유 스레드)에서 얻는다(기록 함수는 worker에서 돌 수 있다 — RG3).
    auto handle = cache.FindOrCreate(pipeline);
    if (!handle) {
        Log::Error(LogRenderer, "Renderer height fog pipeline could not be created: {Error}",
                   ErrorCodeName(handle.Error()));
        return Result<void>::Failure(handle.Error());
    }

    const void* parameters = nullptr;
    if (inputs.sampleCount == 1) {
        HeightFogParameters* single = graph.AllocateParameters<HeightFogParameters>();
        if (single != nullptr) {
            single->sceneDepth.texture = inputs.depth;
            single->skyDistantLightLut.texture = inputs.distantSkyLightLut;
            single->volumetricFogIntegrated.texture = inputs.volumetricFogIntegrated;
            single->localFogVolumeData.view = inputs.localFogVolumeData;
            single->localFogVolumeTiles.view = inputs.localFogVolumeTiles;
            single->localFogVolumeSkyIrradiance.texture = inputs.localFogVolumeSkyIrradiance;
            single->lightShaftOcclusion.texture = inputs.lightShaftOcclusion;
            single->lightShaftOcclusion.sampler = SamplerOverride::Of(LightShaftSampler());
        }

        parameters = single;
    } else {
        HeightFogMsaaParameters* msaa = graph.AllocateParameters<HeightFogMsaaParameters>();
        if (msaa != nullptr) {
            msaa->sceneDepth.texture = inputs.depth;
            msaa->skyDistantLightLut.texture = inputs.distantSkyLightLut;
            msaa->volumetricFogIntegrated.texture = inputs.volumetricFogIntegrated;
            msaa->localFogVolumeData.view = inputs.localFogVolumeData;
            msaa->localFogVolumeTiles.view = inputs.localFogVolumeTiles;
            msaa->localFogVolumeSkyIrradiance.texture = inputs.localFogVolumeSkyIrradiance;
            msaa->lightShaftOcclusion.texture = inputs.lightShaftOcclusion;
            msaa->lightShaftOcclusion.sampler = SamplerOverride::Of(LightShaftSampler());
        }

        parameters = msaa;
    }

    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (parameters == nullptr || !failures) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    GraphColorTarget color;
    color.texture = inputs.sceneColor;
    color.load = GraphLoadAction::Load;
    GraphPassAccesses accesses(graph);
    accesses.ColorTarget(color)
        .Texture(inputs.depth, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.distantSkyLightLut, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.volumetricFogIntegrated, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.localFogVolumeSkyIrradiance, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.lightShaftOcclusion, graphics::ResourceAccess::SrvGraphics)
        .BufferView(inputs.localFogVolumeData, graphics::ResourceAccess::SrvGraphics)
        .BufferView(inputs.localFogVolumeTiles, graphics::ResourceAccess::SrvGraphics);

    HeightFogRecord record{*inputs.bindings,
                           pixel->slotMap,
                           pixel->resourceMap.Get(),
                           parameters,
                           graphics::Viewport{static_cast<float>(inputs.viewRectMin.x),
                                              static_cast<float>(inputs.viewRectMin.y),
                                              static_cast<float>(inputs.renderSize.x),
                                              static_cast<float>(inputs.renderSize.y), 0.0f, 1.0f},
                           graphics::ScissorRect{static_cast<uint32>(inputs.viewRectMin.x),
                                                 static_cast<uint32>(inputs.viewRectMin.y),
                                                 static_cast<uint32>(inputs.renderSize.x),
                                                 static_cast<uint32>(inputs.renderSize.y)},
                           handle.Value(),
                           failures.Value()};
    auto added = graph.AddPass(
        HeightFogPassName, GraphPassKind::Raster, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept {
            graphics::CommandContext& commands = pass.Commands();
            commands.SetPipeline(record.pipeline);
            commands.SetViewport(record.viewport);
            commands.SetScissor(record.scissor);
            // 묶기가 실패하면 그리지 않는다(틀린 값을 조용히 쓰지 않는다 — 그래프마다 Error 한 번).
            if (!record.bindings.Apply(commands, record.slotMap) ||
                !pass.SetParameters(*record.resourceMap, record.parameters)) {
                if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
                    Log::Error(LogRenderer, "Renderer height fog could not bind its constants or "
                                            "resources; the pass adds no fog");
                }

                return;
            }

            DrawFullscreenTriangle(commands);
        });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

} // namespace rocks::render

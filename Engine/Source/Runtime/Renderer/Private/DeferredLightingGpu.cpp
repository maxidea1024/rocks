#include <Renderer/DeferredLightingGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <Platform/Atomics.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/FullscreenPass.h>
#include <RenderBase/PipelineStatePresets.h>
#include <RenderData/MaterialEnums.h>
#include <Renderer/HeterogeneousVolumeShadowGpu.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/RendererLog.h>
#include <Renderer/SkyLightGpu.h>
#include <Renderer/VolumetricCloudGpu.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <Renderer/LightProfileAtlasGpu.h>
#include <Renderer/RectLightAtlasGpu.h>
#include <Renderer/RectLightLtc.h>
#include <RendererShaders/RendererShaderTypes.h>

// Deferred 조명 pass다(Docs/Design/Renderer 25.4절 RS2b).
namespace rocks::render {

namespace {

TraceScopeName DeferredLightingPassName("Renderer.DeferredLighting");
TraceScopeName ReflectionEnvironmentPassName("Renderer.ReflectionEnvironment");
TraceScopeName LayeredClosureLightingPassName("Renderer.LayeredClosureLighting");
TraceScopeName LayeredClosureReflectionPassName("Renderer.LayeredClosureReflection");
TraceScopeName DeferredToonLightingPassName("Renderer.DeferredToonLighting");
TraceScopeName ReflectionEnvironmentToonPassName("Renderer.ReflectionEnvironmentToon");
// 광원 자원의 버퍼 view 이름 자리다(Forward+ base pass와 같은 HLSL 이름 — 24.5절).
constexpr uint32 DeferredLightDataSlot = 0;
constexpr uint32 DeferredLightGridSlot = 1;
// 이종 볼륨 AVSM 버퍼 자리다(47.5e절 HV6b — 직접광 PS).
constexpr uint32 DeferredHeterogeneousVolumeShadowAvsmSlot = 2;
// 가상 그림자의 표와 맵 자료다(Docs/Design/VirtualShadows 8.3절).
constexpr uint32 DeferredVirtualShadowPagesSlot = 3;

graphics::PipelineBindingNames DeferredLightingBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[DeferredLightDataSlot] = "forwardLight_lightData";
    names.bufferViews[DeferredLightGridSlot] = "forwardLight_lightGrid";
    names.bufferViews[DeferredHeterogeneousVolumeShadowAvsmSlot] =
        HeterogeneousVolumeShadowAvsmName;
    names.bufferViews[DeferredVirtualShadowPagesSlot] = "forwardLight_virtualShadowPages";
    return names;
}

// pass 람다가 값으로 잡는 기록이다.
struct DeferredLightingRecord {
    SharedConstantBindings bindings;
    SharedConstantSlotMap slotMap;
    const ShaderResourceMap* resourceMap = nullptr;
    const DeferredLightingParameters* parameters = nullptr;
    // 여러 겹 화소의 조명 pass만 draw 상수가 있다.
    bool layered = false;
    LayeredClosureLightingConstants constants{};
    graphics::Viewport viewport;
    graphics::ScissorRect scissor;
    graphics::PipelineHandle pipeline;
    uint32* failures = nullptr;
};

} // namespace

bool DeferredLightingUsesDefaultLitPixel(uint32 shadingModelMask, bool hasCustomData) noexcept {
    constexpr uint32 simpleModels = (1u << static_cast<uint32>(ShadingModel::DefaultLit)) |
                                    (1u << static_cast<uint32>(ShadingModel::Unlit));
    return shadingModelMask != 0 && (shadingModelMask & ~simpleModels) == 0 && !hasCustomData;
}

Result<void> OpenDeferredLighting(Allocator& allocator, ShaderSet& shaders,
                                  const SharedConstantSlotTable& slots, bool clearCoatBottomNormal,
                                  bool irisNormal, DeferredLightingShaders& out,
                                  const shader::ShaderTypeName& type,
                                  uint32 typePermutation) noexcept {
    // Deferred를 쿠킹하지 않은 집합은 기본 퍼뮤테이션도 없다(NotFound — 로그 없음).
    if (auto present = shaders.FindEntry(type.hash, shader::NoVertexInputType); !present) {
        return Result<void>::Failure(present.Error());
    }

    // 그 타입의 결과를 바꾸지 않는 비트는 쿠킹하지 않는다(ShaderSystem 16.7절 SSD112).
    const uint32 permutation =
        ((clearCoatBottomNormal ? DeferredLightingClearCoatBottomNormal : 0u) |
         (irisNormal ? DeferredLightingIrisNormal : 0u) | typePermutation) &
        DeferredLightingPermutationMask(type);
    auto pixel = shaders.FindEntry(type.hash, shader::NoVertexInputType, permutation);
    if (!pixel) {
        Log::Error(
            LogRenderer,
            "Renderer deferred lighting needs the {Type} permutation {Permutation} "
            "(CLEAR_COAT_BOTTOM_NORMAL={ClearCoat}, IRIS_NORMAL={Iris}) in the engine shader set: "
            "{Error}",
            StringView(type.name), permutation, clearCoatBottomNormal ? 1u : 0u,
            irisNormal ? 1u : 0u, ErrorCodeName(pixel.Error()));
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    auto vertex = shaders.FindEntry(FullscreenTriangleVertexType.hash, shader::NoVertexInputType);
    if (!vertex) {
        Log::Error(LogRenderer,
                   "Renderer deferred lighting needs FullscreenTriangleVertex in the engine shader "
                   "set: {Error}",
                   ErrorCodeName(vertex.Error()));
        return Result<void>::Failure(vertex.Error());
    }

    const shader::ShaderBindingLayout* stages[] = {shaders.BindingLayout(vertex.Value()),
                                                   shaders.BindingLayout(pixel.Value())};
    const char* reason = nullptr;
    auto slotMap = SharedConstantSlotMap::Build(slots, stages, &reason);
    if (!slotMap) {
        Log::Error(LogRenderer, "Renderer deferred lighting shared constant map failed: {Reason}",
                   reason != nullptr ? reason : "no reason");
        return Result<void>::Failure(slotMap.Error());
    }

    auto resourceMap = ShaderResourceMap::Build(
        allocator, shader::ShaderParameterLayoutOf<DeferredLightingParameters>(), stages,
        DeferredLightingBindingNames(), &reason);
    if (!resourceMap) {
        Log::Error(LogRenderer, "Renderer deferred lighting resource map failed: {Reason}",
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

Result<void> AddDeferredLightingPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                     const DeferredLightingShaders& opened,
                                     const DeferredLightingInputs& inputs,
                                     bool reflection) noexcept {
    if (opened.resourceMap == nullptr || inputs.bindings == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const bool layered = !inputs.layeredSurface.IsNull();
    const bool toon = !inputs.toonProfileAtlas.IsNull();
    if (layered && toon) {
        Log::Error(LogRenderer, "Renderer deferred lighting pass takes either the layered surface "
                                "words or the toon profile atlas, not both");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (layered && inputs.specularProfileAtlas.IsNull()) {
        Log::Error(LogRenderer, "Renderer closure lighting pass needs the specular profile atlas "
                                "(a white one when there is no profile)");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 구름 그림자 맵은 직접광 pass만 읽는다(44.5d절 VC4b3 — 없는 광원도 검정 1×1).
    if (!reflection && (inputs.cloudShadowMaps[0].IsNull() || inputs.cloudShadowMaps[1].IsNull())) {
        Log::Error(LogRenderer,
                   "Renderer deferred lighting pass needs both cloud shadow maps (black when "
                   "absent)");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 이종 볼륨 그림자 맵은 직접광 pass만 읽는다(47.5e절 HV6a — 맵이 없는 view도 1×1×1).
    if (!reflection && (inputs.heterogeneousVolumeShadowMaps.IsNull() ||
                        inputs.heterogeneousVolumeShadowAvsm.IsNull())) {
        Log::Error(LogRenderer,
                   "Renderer deferred lighting pass needs the heterogeneous volume shadow maps "
                   "and adaptive shadow map buffer (empty ones when absent)");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 물체별 반투명 그림자 atlas는 직접광 pass만 읽는다(52.12절 TLV6c4 — 없으면 빈 atlas).
    if (!reflection && inputs.translucentShadowAtlas.IsNull()) {
        Log::Error(LogRenderer,
                   "Renderer deferred lighting pass needs the translucent shadow atlas (an empty "
                   "one when absent)");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!reflection && inputs.rayShadowMask.IsNull()) {
        Log::Error(LogRenderer, "Renderer deferred lighting pass needs the ray shadow mask (an "
                                "empty one when absent)");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!reflection && inputs.virtualShadows.pages.IsNull()) {
        Log::Error(LogRenderer, "Renderer deferred lighting pass needs the virtual shadow pages "
                                "(empty ones when absent)");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!reflection &&
        (inputs.virtualShadowDirectionalMask.IsNull() || inputs.virtualShadowLocalMask.IsNull())) {
        Log::Error(LogRenderer, "Renderer deferred lighting pass needs both virtual shadow screen "
                                "masks (empty ones when absent)");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // SSR 결과는 반사 합성 pass만 읽는다(직접 조명 pass는 SSR보다 먼저 돈다 — 34.2절 RS10b).
    if (reflection && inputs.screenSpaceReflections.IsNull()) {
        Log::Error(
            LogRenderer,
            "Renderer reflection environment pass needs the screen space reflections texture");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto request = FullscreenPipelineRequest(shaders, opened.pixelEntry, RendererSceneColorFormat);
    if (!request) {
        return Result<void>::Failure(request.Error());
    }

    GraphicsPipelineRequest pipeline = request.Value();
    pipeline.vertexEntry = opened.vertexEntry;
    SetBlend(pipeline.state, AdditiveBlend());
    pipeline.state.bindings = DeferredLightingBindingNames();
    pipeline.state.drawConstantBytes = layered ? sizeof(LayeredClosureLightingConstants) : 0;
    // 파이프라인은 이 자리(소유 스레드)에서 얻는다(기록 함수는 worker에서 돌 수 있다 — RG3).
    auto handle = cache.FindOrCreate(pipeline);
    if (!handle) {
        Log::Error(LogRenderer, "Renderer deferred lighting pipeline could not be created: {Error}",
                   ErrorCodeName(handle.Error()));
        return Result<void>::Failure(handle.Error());
    }

    DeferredLightingParameters* parameters = graph.AllocateParameters<DeferredLightingParameters>();
    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (parameters == nullptr || !failures) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    parameters->sceneDepth.texture = inputs.depth;
    parameters->gbufferA.texture = inputs.gbufferA;
    parameters->gbufferB.texture = inputs.gbufferB;
    parameters->gbufferC.texture = inputs.gbufferC;
    parameters->gbufferD.texture = inputs.gbufferD;
    parameters->screenAmbientOcclusion.texture = inputs.screenAmbientOcclusion;
    parameters->screenSpaceReflections.texture = inputs.screenSpaceReflections;
    parameters->forwardLight.lightData.view = inputs.lightData;
    parameters->forwardLight.lightGrid.view = inputs.lightGrid;
    parameters->forwardLight.shadowAtlas.texture = inputs.shadowAtlas;
    parameters->forwardLight.skyLightCube.texture = inputs.skyLightCube;
    parameters->forwardLight.skyLightCube.sampler = SamplerOverride::Of(SkyLightCubeSampler());
    parameters->forwardLight.skyIrradiance.texture = inputs.skyIrradiance;
    parameters->forwardLight.reflectionCubeArray.texture = inputs.reflectionCubeArray;
    parameters->forwardLight.reflectionCubeArray.sampler =
        SamplerOverride::Of(SkyLightCubeSampler());
    parameters->forwardLight.preintegratedGf.texture = inputs.preintegratedGf;
    // Forward+ 화면 AO 칸은 읽지 않는다(Deferred는 screenAmbientOcclusion — 이미 읽는 자원을
    // 묶는다).
    parameters->forwardLight.indirectOcclusion.texture = inputs.screenAmbientOcclusion;
    parameters->forwardLight.indirectIrradiance.texture = inputs.screenIndirectIrradiance;
    parameters->screenVoxelSpecular.texture = inputs.screenVoxelSpecular;
    parameters->forwardLight.subsurfaceProfileAtlas.texture = inputs.subsurfaceProfileAtlas;
    parameters->forwardLight.lightProfileAtlas.texture = inputs.lightProfileAtlas;
    parameters->forwardLight.lightProfileAtlas.sampler =
        SamplerOverride::Of(LightProfileAtlasSampler());
    parameters->forwardLight.rectLightAtlas.texture = inputs.rectLightAtlas;
    parameters->forwardLight.rectLightAtlas.sampler = SamplerOverride::Of(RectLightAtlasSampler());
    if (!reflection) {
        parameters->cloudShadowMaps.map0.texture = inputs.cloudShadowMaps[0];
        parameters->cloudShadowMaps.map0.sampler = SamplerOverride::Of(VolumetricCloudSampler());
        parameters->cloudShadowMaps.map1.texture = inputs.cloudShadowMaps[1];
        parameters->cloudShadowMaps.map1.sampler = SamplerOverride::Of(VolumetricCloudSampler());
        parameters->heterogeneousVolumeShadowMaps.texture = inputs.heterogeneousVolumeShadowMaps;
        parameters->heterogeneousVolumeShadowMaps.sampler =
            SamplerOverride::Of(HeterogeneousVolumeShadowMapSampler());
        parameters->heterogeneousVolumeShadowAvsm.view = inputs.heterogeneousVolumeShadowAvsm;
        parameters->translucentShadow.atlas.texture = inputs.translucentShadowAtlas;
        parameters->translucentShadow.atlas.sampler =
            SamplerOverride::Of(TranslucentShadowAtlasSampler());
        parameters->rayShadowMask.texture = inputs.rayShadowMask;
        parameters->virtualShadowDirectionalMask.texture = inputs.virtualShadowDirectionalMask;
        parameters->virtualShadowLocalMask.texture = inputs.virtualShadowLocalMask;
        parameters->forwardLight.virtualShadowPages.view = inputs.virtualShadows.pages;
        parameters->forwardLight.virtualShadowPool.texture = inputs.virtualShadows.pool;
    }

    if (layered) {
        parameters->layeredSurface.texture = inputs.layeredSurface;
        parameters->forwardLight.specularProfileAtlas.texture = inputs.specularProfileAtlas;
    }

    if (toon) {
        parameters->forwardLight.toonProfileAtlas.texture = inputs.toonProfileAtlas;
    }

    GraphColorTarget color;
    color.texture = inputs.sceneColor;
    color.load = inputs.clearSceneColor ? GraphLoadAction::Clear : GraphLoadAction::Load;
    GraphPassAccesses accesses(graph);
    accesses.ColorTarget(color)
        .Texture(inputs.depth, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.gbufferA, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.gbufferB, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.gbufferC, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.gbufferD, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.screenAmbientOcclusion, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.screenIndirectIrradiance, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.screenVoxelSpecular, graphics::ResourceAccess::SrvGraphics)
        .BufferView(inputs.lightData, graphics::ResourceAccess::SrvGraphics)
        .BufferView(inputs.lightGrid, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.shadowAtlas, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.skyLightCube, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.skyIrradiance, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.reflectionCubeArray, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.preintegratedGf, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.subsurfaceProfileAtlas, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.lightProfileAtlas, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.rectLightAtlas, graphics::ResourceAccess::SrvGraphics);
    if (reflection) {
        accesses.Texture(inputs.screenSpaceReflections, graphics::ResourceAccess::SrvGraphics);
    } else {
        accesses.Texture(inputs.cloudShadowMaps[0], graphics::ResourceAccess::SrvGraphics);
        if (inputs.cloudShadowMaps[1] != inputs.cloudShadowMaps[0]) {
            accesses.Texture(inputs.cloudShadowMaps[1], graphics::ResourceAccess::SrvGraphics);
        }

        accesses
            .Texture(inputs.heterogeneousVolumeShadowMaps, graphics::ResourceAccess::SrvGraphics)
            .BufferView(inputs.heterogeneousVolumeShadowAvsm, graphics::ResourceAccess::SrvGraphics)
            .Texture(inputs.translucentShadowAtlas, graphics::ResourceAccess::SrvGraphics)
            .Texture(inputs.rayShadowMask, graphics::ResourceAccess::SrvGraphics)
            .Texture(inputs.virtualShadowDirectionalMask, graphics::ResourceAccess::SrvGraphics)
            .Texture(inputs.virtualShadowLocalMask, graphics::ResourceAccess::SrvGraphics);
        DeclareVirtualShadowReads(inputs.virtualShadows, graphics::ResourceAccess::SrvGraphics,
                                  accesses);
    }

    if (layered) {
        accesses.Texture(inputs.layeredSurface, graphics::ResourceAccess::SrvGraphics)
            .Texture(inputs.specularProfileAtlas, graphics::ResourceAccess::SrvGraphics);
    }

    if (toon) {
        accesses.Texture(inputs.toonProfileAtlas, graphics::ResourceAccess::SrvGraphics);
    }

    TraceScopeName& directName = layered ? LayeredClosureLightingPassName
                                 : toon  ? DeferredToonLightingPassName
                                         : DeferredLightingPassName;
    TraceScopeName& reflectionName = layered ? LayeredClosureReflectionPassName
                                     : toon  ? ReflectionEnvironmentToonPassName
                                             : ReflectionEnvironmentPassName;
    DeferredLightingRecord record{
        *inputs.bindings,
        opened.slotMap,
        opened.resourceMap.Get(),
        parameters,
        layered,
        LayeredClosureLightingConstants{{inputs.layeredLight, inputs.layeredClosureFirst,
                                         inputs.layeredClosureEnd, inputs.layeredIndirect}},
        graphics::Viewport{static_cast<float>(inputs.viewRectMin.x),
                           static_cast<float>(inputs.viewRectMin.y),
                           static_cast<float>(inputs.renderSize.x),
                           static_cast<float>(inputs.renderSize.y), 0.0f, 1.0f},
        graphics::ScissorRect{
            static_cast<uint32>(inputs.viewRectMin.x), static_cast<uint32>(inputs.viewRectMin.y),
            static_cast<uint32>(inputs.renderSize.x), static_cast<uint32>(inputs.renderSize.y)},
        handle.Value(),
        failures.Value()};
    auto added = graph.AddPass(
        reflection ? reflectionName : directName, GraphPassKind::Raster, GraphPassFlags::None,
        accesses, [record](GraphPassContext& pass) noexcept {
            graphics::CommandContext& commands = pass.Commands();
            commands.SetPipeline(record.pipeline);
            commands.SetViewport(record.viewport);
            commands.SetScissor(record.scissor);
            // 묶기가 실패하면 그리지 않는다(틀린 값을 조용히 쓰지 않는다 — 그래프마다 Error 한 번).
            const bool constants =
                !record.layered ||
                commands.SetDrawConstants(graphics::DrawConstantBytes(record.constants)).IsOk();
            if (!constants || !record.bindings.Apply(commands, record.slotMap) ||
                !pass.SetParameters(*record.resourceMap, record.parameters)) {
                if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
                    Log::Error(LogRenderer, "Renderer deferred lighting could not bind its "
                                            "constants or resources; the pass adds no light");
                }

                return;
            }

            DrawFullscreenTriangle(commands);
        });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

Result<GraphTexture> CreateGBufferDEmptyTexture(RenderGraph& graph) noexcept {
    graphics::TextureDesc desc;
    desc.width = 1;
    desc.height = 1;
    desc.dimension = graphics::TextureDimension::Texture2DArray;
    desc.format = RendererGBufferDFormat;
    desc.usage = graphics::TextureUsage::Sampled;
    auto texture = graph.CreateTexture(desc, "GBufferDEmpty");
    if (!texture) {
        return texture;
    }

    const uint8 zero[4] = {0, 0, 0, 0};
    if (auto uploaded = graph.UploadTexture(texture.Value(), 0, Span<const uint8>(zero, 4));
        !uploaded) {
        return Result<GraphTexture>::Failure(uploaded.Error());
    }

    return texture;
}

} // namespace rocks::render

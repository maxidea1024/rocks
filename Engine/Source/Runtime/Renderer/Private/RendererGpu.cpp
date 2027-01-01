#include <Renderer/RendererGpu.h>

#include "EmptyShadowPool.h"
#include "OwnedBuffer.h"
#include "PolyteBinDraws.h"
#include "PostPassHelpers.h"
#include "PowerOfTwo.h"
#include "RendererGpuRayDecals.h"
#include "RendererGpuRayHit.h"
#include "RendererMaterialDraw.h"
#include "RendererMaterialPassState.h"
#include "RendererMeshDraw.h"
#include "RendererParticleGeometry.h"
#include "RendererPostMaterials.h"
#include "RendererSimpleElements.h"
#include "RendererVirtualShadowDraws.h"

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/ScopeExit.h>
#include <Graphics/ConstantBuffer.h>
#include <Graphics/Device.h>
#include <Graphics/ShaderBindings.h>
#include <MaterialRuntime/MaterialRuntime.h>
#include <MaterialSchema/MaterialBindingNames.h>
#include <MaterialSchema/MaterialTextureKind.h>
#include <MaterialSchema/MaterialContextFeature.h>
#include <Platform/Atomics.h>
#include <RenderBase/BuiltinResources.h>
#include <RenderBase/ComputeDispatch.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/FullscreenPass.h>
#include <RenderBase/PipelineStatePresets.h>
#include <RenderBase/RenderLane.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderBase/UtilityShaderTypes.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/Distortion.h>
#include <Renderer/GpuScene.h>
#include <Renderer/HeightFog.h>
#include <Renderer/HeterogeneousVolumeShadow.h>
#include <Renderer/HeterogeneousVolumeShadowGpu.h>
#include <Renderer/InstanceCullLists.h>
#include <Renderer/InstanceVisibility.h>
#include <Renderer/MaterialVertexLayout.h>
#include <Renderer/RuntimeVirtualTextureDraws.h>
#include <Renderer/RuntimeVirtualTexturePageTargets.h>
#include <Renderer/TerrainVirtualTexture.h>
#include <Renderer/ShadowViewConstants.h>
#include <Renderer/SingleLayerWaterDepth.h>
#include <Renderer/SkinRecords.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/Renderer.h>
#include <Renderer/MsaaResolve.h>
#include <Renderer/PolyteShadowView.h>
#include <Renderer/PostCanvasText.h>
#include <Renderer/PostDepthOfField.h>
#include <Renderer/PostLocalExposure.h>
#include <Renderer/PostVisualizeColorGrading.h>
#include <Renderer/PostVisualizeDepthOfField.h>
#include <Renderer/PostVisualizeHdr.h>
#include <Renderer/PostVisualizeSuperResolution.h>
#include <Renderer/RadiaCaptureDraws.h>
#include <Renderer/PolyteFallbackRows.h>
#include <Renderer/PolyteRowSource.h>
#include <Renderer/RadiaCardView.h>
#include <Renderer/RadiaScene.h>
#include <Renderer/RectLightLtc.h>
#include <Renderer/ReflectionBrightnessGpu.h>
#include <Renderer/RendererLog.h>
#include <Renderer/RendererSettings.h>
#include <Renderer/SceneSupply.h>
#include <Renderer/SkyLight.h>
#include <Renderer/SubsurfaceSeparable.h>
#include <Renderer/TemporalUpscalerSelection.h>
#include <Renderer/TranslucencyComposition.h>
#include <RendererShaders/PolyteShaderParameters.h>
#include <RendererShaders/PolyteShaderParameters.shaderparams.h>
#include <RendererShaders/VirtualShadowShaderParameters.h>
#include <RendererShaders/VirtualShadowShaderParameters.shaderparams.h>
#include <RendererShaders/RadiaShaderTypes.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <Shared/EditorPickLayout.h>
#include <Shared/GpuSceneLayout.h>
#include <Shared/SubsurfaceSeparableLayout.h>
#include <Shared/VelocityLayout.h>
#include <Shared/LayeredSurfaceLayout.h>

namespace rocks::render {

static_assert(RendererVelocityNotWrittenMarker == VelocityNotWrittenMarker &&
                  RendererVelocityMaxMagnitude == VelocityMaxMagnitude &&
                  RendererVelocityMinClipW == VelocityMinClipW,
              "Renderer velocity constants must match Shared/VelocityLayout.h");
static_assert(MeshDrawFlagPixelAnimation == MESH_DRAW_FLAG_PIXEL_ANIMATION);
static_assert(MeshDrawFlagVelocityFromDepth == MESH_DRAW_FLAG_VELOCITY_FROM_DEPTH);

namespace {

// 투명 pass에서 이 머티리얼이 쓰는 투과 블렌드다.
TransmittanceBlend MaterialTransmittanceBlend(const material::MaterialShaderTraitsFixed& traits,
                                              bool formatDualSource) noexcept {
    return TransmittanceBlendOf(traits.blendMode, traits.shadingModels,
                                traits.composesTransmittance, formatDualSource);
}

// 그리기 상수에 섹션 + 1과 LOD + 1을 싣는다(hit proxy pass만 — 다른 pass는 0, 49.10절 SP-RN2d).
// 메시 섹션은 65535개까지(MeshSource MeshMaxPolygonGroups)라 16 bit에 든다. 넘는 번호는 섹션
// 없음(0)이다.
void SetHitProxyValues(MeshPass pass, const InstanceBatch& batch, DrawBatch& draw) noexcept {
    if (pass != MeshPass::HitProxy && pass != MeshPass::HitProxyTranslucent) {
        draw.hitProxySection = 0;
        draw.hitProxyLod = 0;
        return;
    }

    draw.hitProxySection = batch.section < EditorPickMaxSectionValue ? batch.section + 1u : 0u;
    draw.hitProxyLod = batch.hitProxyLod;
}

// 위치 전용·편집 pass의 로그 이름이다.
const char* PositionPassLabel(MeshPass pass) noexcept {
    switch (pass) {
    case MeshPass::Velocity:
        return "velocity pass";
    case MeshPass::ShadowDepth:
        return "shadow depth pass";
    case MeshPass::VirtualShadowDepth:
        return "virtual shadow pass";
    case MeshPass::Wireframe:
        return "wireframe pass";
    case MeshPass::LightmapDensity:
        return "lightmap density pass";
    case MeshPass::HitProxy:
    case MeshPass::HitProxyTranslucent:
        return "hit proxy pass";
    case MeshPass::EditorSelection:
        return "editor selection depth pass";
    case MeshPass::CustomDepth:
        return "custom depth pass";
    default:
        return "depth prepass";
    }
}

TraceScopeName DepthPrepassName("Renderer.DepthPrepass");
TraceScopeName VelocityPassName("Renderer.Velocity");
TraceScopeName HzbPassName("Renderer.Hzb");
TraceScopeName TranslucencyVolumeMarkPassName("Renderer.TranslucencyVolumeMark");
TraceScopeName MorphGatherPassName("Renderer.MorphGather");
TraceScopeName ClothDeformPassName("Renderer.ClothDeform");
TraceScopeName BasePassName("Renderer.BasePass");
TraceScopeName IlluminanceMeterStampPassName("Renderer.IlluminanceMeterStamp");
TraceScopeName WireframePassName("Renderer.Wireframe");
TraceScopeName LightmapDensityPassName("Renderer.LightmapDensity");
TraceScopeName HitProxyPassName("Renderer.HitProxy");
TraceScopeName EditorSelectionPassName("Renderer.EditorSelectionDepth");
TraceScopeName CustomDepthPassName("Renderer.CustomDepth");
TraceScopeName VirtualShadowWaterDepthPassName("Renderer.VirtualShadowWaterDepth");
TraceScopeName TranslucentPassName("Renderer.Translucent");
TraceScopeName SingleLayerWaterPassName("Renderer.SingleLayerWater");
TraceScopeName SingleLayerWaterCopyPassName("Renderer.SingleLayerWaterCopy");
TraceScopeName SceneColorHistoryPassName("Renderer.SceneColorHistory");
TraceScopeName VoxelMaterialPassName("Renderer.VoxelMaterial");
TraceScopeName RadiaCardCapturePassName("Renderer.RadiaCardCapture");
TraceScopeName VirtualTexturePagePassName("Renderer.RuntimeVirtualTexturePages");
TraceScopeName TranslucentModulatePassName("Renderer.TranslucentModulate");
TraceScopeName TranslucentAfterDofPassName("Renderer.TranslucentAfterDOF");
TraceScopeName TranslucentAfterDofModulatePassName("Renderer.TranslucentAfterDOFModulate");
TraceScopeName TranslucentAfterMotionBlurPassName("Renderer.TranslucentAfterMotionBlur");
TraceScopeName TranslucencyResolvePassName("Renderer.TranslucencyResolve");
TraceScopeName TranslucentHoldoutPassName("Renderer.TranslucentHoldout");
// 분리 반투명 버퍼 clear 값이다(28.4.1·28.4.2절 — 색 α는 배경 가시도, 투과는 흰색).
constexpr graphics::ClearColor SeparatedTranslucencyColorClear{0.0f, 0.0f, 0.0f, 1.0f};
constexpr graphics::ClearColor SeparatedTranslucencyTransmittanceClear{1.0f, 1.0f, 1.0f, 1.0f};
TraceScopeName DistortionPassName("Renderer.DistortionAccumulate");
TraceScopeName MotionVectorOffsetPassName("Renderer.MotionVectorOffset");
TraceScopeName TranslucentVelocityPassName("Renderer.TranslucentVelocity");
TraceScopeName RadiaFrontLayerPassName("Renderer.RadiaFrontLayer");
TraceScopeName ShadowDepthPassName("Renderer.ShadowDepth");
TraceScopeName TranslucentShadowDepthPassName("Renderer.TranslucentShadowDepth");
TraceScopeName ShadowCacheStaticPassName("Renderer.ShadowCacheStatic");
TraceScopeName VirtualShadowMeshPassName("Renderer.VirtualShadowMeshes");
constexpr const char* InstanceDataLabel = "GPU Scene instance data";
constexpr uint64 GpuSceneEntryBytes = GpuSceneInstanceFloat4Count * sizeof(shader::ShaderFloat4);
// 0인 RGBA16Float texel 둘(빈 반투명 그림자 atlas의 두 층 — 52.12절 TLV6c3)이다.
constexpr uint8 TranslucentShadowEmptyTexels[16] = {};

// 그림자 깊이 pass가 atlas를 만들지 않은 프레임의 빈 atlas(0인 1 × 1, 층 둘 — 밀도 0, 투과 1)다.
Result<GraphTexture> CreateTranslucentShadowAtlasEmpty(RenderGraph& graph) noexcept {
    graphics::TextureDesc desc;
    desc.dimension = graphics::TextureDimension::Texture2DArray;
    desc.width = 1;
    desc.height = 1;
    desc.arraySize = TranslucentShadowSurfaceCount;
    desc.format = TranslucentShadowAtlasFormat;
    desc.usage = graphics::TextureUsage::Sampled;
    auto texture = graph.CreateTexture(desc, "TranslucentShadowAtlasEmpty");
    if (!texture) {
        return texture;
    }

    if (auto uploaded = graph.UploadTexture(
            texture.Value(), 0,
            Span<const uint8>(TranslucentShadowEmptyTexels, sizeof(TranslucentShadowEmptyTexels)));
        !uploaded) {
        return Result<GraphTexture>::Failure(uploaded.Error());
    }

    return texture;
}

// sky light 아래 반구 덮기 값이다(rgb 색, w 비율 — 덮지 않으면 −1, 30.2절).
Vec4 SkyLowerHemisphere(const RenderSkyLightDesc& desc) noexcept {
    return desc.lowerHemisphereIsBlack ? Vec4(static_cast<float>(desc.lowerHemisphereColor.x),
                                              static_cast<float>(desc.lowerHemisphereColor.y),
                                              static_cast<float>(desc.lowerHemisphereColor.z),
                                              static_cast<float>(desc.lowerHemisphereCoverage))
                                       : Vec4(0.0f, 0.0f, 0.0f, -1.0f);
}

// sky light 기여가 없는 셰이딩 자원(1×1 검은 cube, 0 irradiance)을 만든다.
Result<void> CreateSkyLightBlackResources(RenderGraph& graph, GraphTexture& cube,
                                          GraphTexture& irradiance) noexcept {
    graphics::TextureDesc blackDesc;
    blackDesc.dimension = graphics::TextureDimension::TextureCube;
    blackDesc.width = 1;
    blackDesc.height = 1;
    blackDesc.format = SkyLightCubeFormat;
    blackDesc.usage = graphics::TextureUsage::Sampled;
    auto black = graph.CreateTexture(blackDesc, "SkyLightBlackCube");
    if (!black) {
        return Result<void>::Failure(black.Error());
    }

    const uint16 blackTexels[CubeFaceCount * 4] = {};
    if (auto uploaded = graph.UploadTexture(
            black.Value(), 0,
            Span<const uint8>(reinterpret_cast<const uint8*>(blackTexels), sizeof(blackTexels)));
        !uploaded) {
        return uploaded;
    }

    graphics::TextureDesc zeroDesc;
    zeroDesc.width = SkyIrradianceElementCount;
    zeroDesc.height = 1;
    zeroDesc.format = SkyIrradianceFormat;
    zeroDesc.usage = graphics::TextureUsage::Sampled;
    auto zero = graph.CreateTexture(zeroDesc, "SkyLightZeroIrradiance");
    if (!zero) {
        return Result<void>::Failure(zero.Error());
    }

    const shader::ShaderFloat4 zeros[SkyIrradianceElementCount] = {};
    if (auto uploaded = graph.UploadTexture(
            zero.Value(), 0,
            Span<const uint8>(reinterpret_cast<const uint8*>(zeros), sizeof(zeros)));
        !uploaded) {
        return uploaded;
    }

    cube = black.Value();
    irradiance = zero.Value();
    return Result<void>::Success();
}

// 공용 기본 stream 버퍼의 흰색 byte다.
constexpr uint8 DefaultStreamWhite = 0xFF;
// 공용 기본 stream의 처음 정점 수다(그 뒤 2의 거듭제곱으로 늘린다).
constexpr uint32 MinDefaultStreamVertices = 1024;

// 색을 쓰지 않는 위치 전용 pass(depth prepass·custom depth)의 깊이 상태다.
graphics::DepthStencilState DepthOnlyStateFor(MeshPass pass,
                                              const CustomDepthStencil& customStencil) noexcept {
    return pass == MeshPass::CustomDepth ? CustomDepthStencilState(customStencil)
                                         : DepthReadWrite();
}

// RendererGpu::DeformedMeshInput 값의 정점 입력 이름이다.
const shader::ShaderTypeName& DeformedVertexInputOf(uint32 input) noexcept {
    static const shader::ShaderTypeName* const names[] = {
        &SkinnedMeshVertexInputName, &SkinnedMeshMorphVertexInputName,
        &SkinnedMeshClothVertexInputName, &SplineMeshVertexInputName};
    ROCKS_ASSERT(input < sizeof(names) / sizeof(names[0]));
    return *names[input];
}

// 모양의 정점 입력 타입이다(이름은 머티리얼 사용 대상 이름과 같다).
const shader::ShaderTypeName& ParticleVertexInputOf(RenderParticleShape shape) noexcept {
    switch (shape) {
    case RenderParticleShape::Ribbon:
        return PlumeRibbonVertexInputName;
    case RenderParticleShape::Mesh:
        return PlumeMeshVertexInputName;
    case RenderParticleShape::Sprite:
        break;
    }

    return PlumeSpriteVertexInputName;
}

// 위치 전용 velocity 묶음은 화소 애니메이션 머티리얼만 번호를 갖는다(54.1절 5 —
// RenderScene::RebuildDrawItems).
bool IsPixelAnimationVelocity(const InstanceBatch& batch) noexcept {
    return batch.pass == MeshPass::Velocity && !batch.material.IsNull();
}

// morph gather dispatch 하나다(38.5c절 RS12c — pass 람다가 값으로 잡는다).
struct MorphGatherDispatch {
    graphics::PipelineHandle pipeline;
    GraphBufferView offsets;
    GraphBufferView entries;
    GraphBufferView weights;
    GraphBufferView deltas;
    MorphGatherConstants constants;
    ComputeGroupCount groups;
};

// gather 파이프라인 이름 자리다(읽기 offsets·entries·weights, 쓰기 deltas).
constexpr uint32 MorphGatherOffsetsSlot = 0;
constexpr uint32 MorphGatherEntriesSlot = 1;
constexpr uint32 MorphGatherWeightsSlot = 2;
constexpr uint32 MorphGatherDeltasSlot = 0;

void ExecuteMorphGather(GraphPassContext& pass, const MorphGatherDispatch& dispatch) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    commands.SetPipeline(dispatch.pipeline);
    commands.SetBufferView(MorphGatherOffsetsSlot, pass.View(dispatch.offsets));
    commands.SetBufferView(MorphGatherEntriesSlot, pass.View(dispatch.entries));
    commands.SetBufferView(MorphGatherWeightsSlot, pass.View(dispatch.weights));
    commands.SetWritableBufferView(MorphGatherDeltasSlot, pass.View(dispatch.deltas));
    if (!commands.SetDrawConstants(graphics::DrawConstantBytes(dispatch.constants))) {
        Log::Error(LogRenderer, "Renderer morph gather constants could not be set; the dispatch "
                                "is skipped");
        return;
    }

    commands.Dispatch(dispatch.groups.x, dispatch.groups.y, dispatch.groups.z);
}

// 천 변형 dispatch 하나다(38.5e절 RS12e — pass 람다가 값으로 잡는다).
struct ClothDeformDispatch {
    graphics::PipelineHandle pipeline;
    GraphBufferView mappings;
    GraphBufferView simData;
    GraphBufferView vertices;
    ClothDeformConstants constants;
    ComputeGroupCount groups;
};

// 천 변형 파이프라인 이름 자리다(읽기 mappings·simData, 쓰기 vertices).
constexpr uint32 ClothDeformMappingsSlot = 0;
constexpr uint32 ClothDeformSimDataSlot = 1;
constexpr uint32 ClothDeformVerticesSlot = 0;

void ExecuteClothDeform(GraphPassContext& pass, const ClothDeformDispatch& dispatch) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    commands.SetPipeline(dispatch.pipeline);
    commands.SetBufferView(ClothDeformMappingsSlot, pass.View(dispatch.mappings));
    commands.SetBufferView(ClothDeformSimDataSlot, pass.View(dispatch.simData));
    commands.SetWritableBufferView(ClothDeformVerticesSlot, pass.View(dispatch.vertices));
    if (!commands.SetDrawConstants(graphics::DrawConstantBytes(dispatch.constants))) {
        Log::Error(LogRenderer, "Renderer cloth deform constants could not be set; the dispatch "
                                "is skipped");
        return;
    }

    commands.Dispatch(dispatch.groups.x, dispatch.groups.y, dispatch.groups.z);
}

// 천 결과 buffer의 0 대체(천 변형 pass가 없는 프레임 — 그래프는 쓰지 않은 buffer 읽기를
// 거부한다)다. 천 결과가 없는 섹션(헤더 w = -1)도 VS가 quad 0–2를 읽고 0을 곱하므로 정점 하나의
// 현재 quad만큼 둔다(범위 밖 읽기 없음 — robust access가 없는 GLES·Vulkan).
Result<GraphBufferView> UploadZeroClothVertices(RenderGraph& graph) noexcept {
    const uint32 zeros[ClothVertexCurrentQuads * ClothVertexQuadUints] = {};
    graphics::BufferDesc zeroDesc;
    zeroDesc.size = sizeof(zeros);
    zeroDesc.usage = graphics::BufferUsage::ShaderRead;
    auto buffer = graph.CreateBuffer(zeroDesc, "ClothVertices");
    if (!buffer) {
        return Result<GraphBufferView>::Failure(buffer.Error());
    }

    if (auto uploaded = graph.UploadBuffer(
            buffer.Value(),
            Span<const uint8>(reinterpret_cast<const uint8*>(zeros), sizeof(zeros)));
        !uploaded) {
        return Result<GraphBufferView>::Failure(uploaded.Error());
    }

    graphics::BufferViewDesc zeroView;
    zeroView.format = graphics::PixelFormat::R32Uint;
    return graph.CreateBufferView(buffer.Value(), zeroView);
}

// pass 실행 상태다(그래프 arena — 묶기 실패를 pass마다 한 번 로그).
struct PassFailures {
    uint32 bindFailures = 0;
};

// 메시 pass 하나를 실행할 값이다(pass 람다가 값으로 잡는다).
struct MeshPassRecord {
    Span<const DrawBatch> draws;
    SharedConstantBindings bindings;
    SharedConstantSlotMap slotMap;
    const ShaderResourceMap* resourceMap = nullptr;
    const MeshPassParameters* parameters = nullptr;
    graphics::Viewport viewport;
    graphics::ScissorRect scissor;
    PassFailures* failures = nullptr;
    // 묶기 실패 Log Error의 pass 이름이다.
    const char* passLabel = nullptr;
    // PS가 쓰는 storage 텍스처 view(쓰기 slot 순 — 52.11절 TLV5b2 표지 pass, 그 밖은 0개)다.
    // 그리기마다 파라미터 묶기 뒤에 묶는다.
    static constexpr uint32 MaxWritableTextures = 2;
    GraphTextureView writableTextures[MaxWritableTextures] = {};
    uint32 writableTextureCount = 0;
    // 가상 그림자의 풀에도 그리는 셰이더가 읽고 쓰는 풀이다. 그런 그리기가 없으면 null이다.
    const VirtualShadowDrawParameters* shadowPool = nullptr;
};

void ExecuteMeshPass(GraphPassContext& pass, const MeshPassRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    commands.SetViewport(record.viewport);
    commands.SetScissor(record.scissor);
    // 스텐실 기준 값은 바뀔 때만 설정한다(장치가 파이프라인 사이에 유지한다 — D3D11은 설정마다
    // 깊이·스텐실 상태를 다시 묶는다).
    bool stencilSet = false;
    uint32 stencilReference = 0;
    for (const DrawBatch& draw : record.draws) {
        if (draw.viewport != nullptr) {
            commands.SetViewport(*draw.viewport);
            commands.SetScissor(*draw.scissor);
        }

        commands.SetPipeline(draw.pipeline);
        if (!stencilSet || draw.stencilReference != stencilReference) {
            commands.SetStencilReference(draw.stencilReference);
            stencilReference = draw.stencilReference;
            stencilSet = true;
        }

        const MaterialDraw* material = draw.material;
        const SharedConstantSlotMap& slotMap = material != nullptr       ? material->slotMap
                                               : draw.slotMap != nullptr ? *draw.slotMap
                                                                         : record.slotMap;
        const ShaderResourceMap& resources = material != nullptr           ? *material->resourceMap
                                             : draw.resourceMap != nullptr ? *draw.resourceMap
                                                                           : *record.resourceMap;
        const ShaderResourceMap* const passMap =
            material != nullptr ? material->passMap : draw.passMap;
        // 상수·자원 묶기가 실패한 그리기는 건너뛴다(틀린 값을 조용히 쓰지 않는다).
        const SharedConstantBindings& bindings =
            draw.bindings != nullptr ? *draw.bindings : record.bindings;
        if (!bindings.Apply(commands, slotMap) ||
            !pass.SetParameters(resources, record.parameters) ||
            (passMap != nullptr && !pass.SetParameters(*passMap, record.shadowPool)) ||
            (material != nullptr && !BindMaterial(pass, *material))) {
            if (platform::AtomicFetchAdd(&record.failures->bindFailures, 1u) == 0) {
                Log::Error(LogRenderer,
                           "Renderer {Pass} could not bind its constants or scene resources; "
                           "the draw is skipped",
                           record.passLabel);
            }

            continue;
        }

        // 지형 그리기는 머티리얼 다음에 heightmap 텍스처·샘플러를 묶는다(45.2.10절 TNR1b3b2).
        if (draw.terrainSlots != nullptr &&
            !BindTerrainHeightmap(pass, *draw.terrainSlots, draw.terrainHeightmap,
                                  TerrainHeightmapUse::Draw)) {
            if (platform::AtomicFetchAdd(&record.failures->bindFailures, 1u) == 0) {
                Log::Error(LogRenderer,
                           "Renderer {Pass} could not bind a terrain heightmap sampler; the "
                           "draw is skipped",
                           record.passLabel);
            }

            // 일부만 묶였을 수 있으므로 푼다(다음 그리기가 지형 샘플러를 이어받지 않게).
            UnbindTerrainHeightmap(commands, *draw.terrainSlots, false);
            continue;
        }

        for (uint32 slot = 0; slot < record.writableTextureCount; ++slot) {
            commands.SetWritableTexture(slot, pass.View(record.writableTextures[slot]));
        }

        // 수신 flag는 base pass 묶음의 스텐실 기준 값과 같은 조건이다(30.5절 RS7d3). custom depth
        // 묶음은 그 bit가 물체의 값이지만 depth 셰이더가 이 flag를 읽지 않는다.
        const uint32 drawFlags =
            ((draw.stencilReference & RendererStencilReceiveDecal) != 0 ? MeshDrawFlagReceivesDecals
                                                                        : 0u) |
            (draw.castContactShadow ? MeshDrawFlagCastContactShadow : 0u) |
            (draw.alphaHoldout ? MeshDrawFlagAlphaHoldout : 0u) |
            (draw.translucentHoldoutPass ? MeshDrawFlagTranslucentHoldoutPass : 0u) |
            (draw.selfShadowOnly ? MeshDrawFlagSelfShadowOnly : 0u) |
            (draw.particleIdentity ? MeshDrawFlagParticleIdentity : 0u) |
            (draw.pixelAnimation ? MeshDrawFlagPixelAnimation : 0u) |
            (draw.velocityFromDepth ? MeshDrawFlagVelocityFromDepth : 0u) |
            (draw.hitProxyLod << EditorPickDrawLodShift) |
            (draw.hitProxySection << EditorPickDrawSectionShift) |
            (draw.virtualShadowSlot << virtual_shadow_layout::VirtualShadowMeshDrawShift);
        const MeshDrawConstants constants{draw.instanceOffset, draw.texCoordCount, drawFlags,
                                          draw.vertexInputRecord};
        (void)commands.SetDrawConstants(
            Span<const uint8>(reinterpret_cast<const uint8*>(&constants), sizeof(constants)));
        graphics::VertexBufferBinding streams[graphics::MaxVertexStreams];
        for (uint32 index = 0; index < draw.streamCount; ++index) {
            streams[index] = {pass.Buffer(draw.streams[index]), draw.streamOffsets[index]};
        }

        // 입자는 정점 stream이 없다(SV_VertexID로 모서리를 고른다).
        if (draw.streamCount > 0) {
            commands.SetVertexBuffers(
                0, Span<const graphics::VertexBufferBinding>(streams, draw.streamCount));
        }

        commands.SetIndexBuffer(pass.Buffer(draw.indexBuffer), draw.indexFormat, draw.indexOffset);
        for (uint32 index = 0; index < draw.sectionCount; ++index) {
            if (draw.indirect) {
                commands.DrawIndexedIndirect(
                    pass.Buffer(draw.indirectArgs),
                    draw.indirectOffset + static_cast<uint64>(draw.firstArg + index) *
                                              sizeof(graphics::DrawIndexedIndirectArguments));
            } else {
                commands.DrawIndexed(draw.sections[index].indexCount, draw.instanceCount,
                                     draw.sections[index].firstIndex);
            }
        }

        // 지형 샘플러 값이 다음 머티리얼 그리기의 같은 자리 자기 샘플러를 덮지 않게 푼다.
        if (draw.terrainSlots != nullptr) {
            UnbindTerrainHeightmap(commands, *draw.terrainSlots, false);
        }
    }
}

// HZB mip 하나의 dispatch다(pass 람다가 값으로 잡는다).
struct HzbDispatch {
    graphics::PipelineHandle pipeline;
    uint32 furthestSourceSlot = 0;
    uint32 closestSourceSlot = 0;
    GraphTextureView furthestSource;
    GraphTextureView closestSource;
    GraphTextureView furthestTarget;
    GraphTextureView closestTarget;
    HzbBuildConstants constants;
    ComputeGroupCount groups;
};

void ExecuteHzb(GraphPassContext& pass, const HzbDispatch& dispatch) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    commands.SetPipeline(dispatch.pipeline);
    commands.SetTexture(graphics::ShaderStage::Compute, dispatch.furthestSourceSlot,
                        pass.View(dispatch.furthestSource));
    commands.SetTexture(graphics::ShaderStage::Compute, dispatch.closestSourceSlot,
                        pass.View(dispatch.closestSource));
    commands.SetWritableTexture(0, pass.View(dispatch.furthestTarget));
    commands.SetWritableTexture(1, pass.View(dispatch.closestTarget));
    if (!commands.SetDrawConstants(graphics::DrawConstantBytes(dispatch.constants))) {
        Log::Error(LogRenderer, "Renderer HZB constants could not be set; the mip is skipped");
        return;
    }

    commands.Dispatch(dispatch.groups.x, dispatch.groups.y, dispatch.groups.z);
}

// view 장면 색의 용도다(23.5절 RB5). 볼륨 구름 직접 배치 CS가 장면 색을 읽고 섞으면(44.5g절 VC8b —
// VolumetricCloudSceneColorStorage) Storage를 더한다.
graphics::TextureUsage SceneColorUsageFor(graphics::Device& device, const RenderViewResult& view,
                                          uint32 sampleCount) noexcept {
    if (!view.volumetricCloud) {
        return graphics::TextureUsage::RenderTarget;
    }

    const bool direct =
        view.reflectionCapture || view.view.projection == ViewProjection::Orthographic;
    const bool highQuality = VolumetricCloudUsesHighQualityAerialPerspective(
        view.volumetricCloudSettings, view.skyAtmosphere, view.reflectionCapture);
    const bool colorStorage = graphics::HasPixelFormatCaps(
        device.GetPixelFormatCaps(RendererSceneColorFormat),
        graphics::PixelFormatCaps::StorageRead | graphics::PixelFormatCaps::StorageWrite);
    return VolumetricCloudSceneColorStorage(direct && !highQuality, sampleCount,
                                            view.volumetricCloudSettings.disableCompute,
                                            colorStorage)
               ? graphics::TextureUsage::RenderTarget | graphics::TextureUsage::Storage
               : graphics::TextureUsage::RenderTarget;
}

// 빌린 장치 자원 handle의 retire sink다(21.13절 — 내장 팩 텍스처는 팩 주인이 retire한다).
class BorrowedResourceSink final : public RenderRetireSink {
public:
    void OnRenderRetire(RenderHandle, RenderResourceKind, SlotHandle,
                        graphics::GpuFencePoint) noexcept override {
    }
};

BorrowedResourceSink borrowedResourceSink;

} // namespace

IntVec2 HzbSizeFor(IntVec2 renderSize) noexcept {
    const uint32 width = renderSize.x > 0 ? static_cast<uint32>(renderSize.x) : 1u;
    const uint32 height = renderSize.y > 0 ? static_cast<uint32>(renderSize.y) : 1u;
    const uint32 x = RoundUpToPowerOfTwo(width) >> 1;
    const uint32 y = RoundUpToPowerOfTwo(height) >> 1;
    return IntVec2(static_cast<int32>(x > 0 ? x : 1u), static_cast<int32>(y > 0 ? y : 1u));
}

uint32 HzbMipCountFor(IntVec2 hzbSize) noexcept {
    const uint32 largest = static_cast<uint32>(hzbSize.x > hzbSize.y ? hzbSize.x : hzbSize.y);
    uint32 log2 = 0;
    while ((largest >> (log2 + 1)) != 0) {
        ++log2;
    }

    return log2 > 1 ? log2 : 1u;
}

shader::VertexInputTypeId RendererGpu::EditorMeshInputOf(uint32 input) noexcept {
    return input == 0                    ? StaticMeshVertexInputName.hash
           : input == EditorTerrainInput ? TerrainVertexInputName.hash
                                         : DeformedVertexInputOf(input - 1).hash;
}

RendererGpu::RendererGpu(Allocator& allocator, Renderer& renderer,
                         const RendererGpuDesc& desc) noexcept
    : allocator_(&allocator), renderer_(&renderer), desc_(desc), frameCloth_(allocator),
      lastFrameShadowCacheModes_(allocator), toonSources_(allocator),
      specularProfileTextures_(allocator), decalSkipReports_(allocator), aoRandom_(allocator),
      pathTracingGlassEnergy_(allocator), sparseVolumeTextureGpu_(allocator),
      sparseVolumeTextureUpdates_(allocator), outputTargetsWritten_(allocator),
      temporalUpscalerRetired_(allocator), editorPickResults_(allocator),
      terrainGrassResults_(allocator), surfaceTraceResults_(allocator),
      targetDrawResults_(allocator), targetDrawOrder_(allocator), editorPickAnswered_(allocator),
      preintegratedGf_(allocator), ltcTable_(allocator), subsurfaceAtlas_(allocator),
      scenes_(allocator), pipelines_(allocator), meshStates_(allocator), materials_(allocator),
      retiringMaterials_(allocator), simpleSpriteFailedReports_(allocator),
      terrainGeometry_(allocator), terrainRayGrids_(allocator), lastFrameTerrainDraws_(allocator),
      distanceFields_(allocator), globalDistanceFields_(allocator), polyte_(allocator),
      layeredRadiaSurface_(allocator), layeredVisualize_(allocator), polyteViews_(allocator),
      virtualTextures_(allocator), virtualTextureBindings_(allocator),
      polyteShadowLists_(allocator), polyteViewLists_(allocator), polyteCardLists_(allocator),
      virtualShadows_(allocator), rayScenes_(allocator), radiaScenes_(allocator),
      radiaSurfaces_(allocator), radiaLighting_(allocator), radiaWorldProbes_(allocator),
      radiaTranslucencyProbes_(allocator), radiaPlacementCards_(allocator) {
    // VoxelSun 그림자 view는 CPU 그림자 frame이 만든다(36.6e절 BW5e).
    renderer.SetVoxelConeTracingSettings(desc.voxelConeTracing);
    // Automatic 노출 전 배율은 이 객체의 readback 값으로 정한다(51.4.1절 PP1a).
    renderer.SetExposureFeedbackSource(this);
}

void RendererGpu::SetSystemSettings(const RendererSystemSettings& settings) noexcept {
    desc_.screenSpaceReflectionQuality = settings.screenSpaceReflectionQuality;
    desc_.screenSpaceReflectionTemporal = settings.screenSpaceReflectionTemporal;
    desc_.forwardScreenSpaceReflectionIntensity = settings.forwardScreenSpaceReflectionIntensity;
    desc_.skyLightTimeSlice = settings.skyLightTimeSlice;
    desc_.voxelConeTracing = settings.voxelConeTracing;
    desc_.volumeLightmapMaxUploadKib = settings.volumeLightmapMaxUploadKib;
    desc_.volumeLightmapSamples = settings.volumeLightmapSamples;
    virtualTextures_.SetSettings(settings.virtualTexture);
}

RendererGpu::~RendererGpu() {
    renderer_->SetExposureFeedbackSource(nullptr);
}

ViewExposureFeedback RendererGpu::ExposureFeedbackOf(RenderSceneId scene,
                                                     ViewId view) const noexcept {
    if (const SceneBuffers* buffers = FindScene(scene)) {
        for (const ExposureReadbackState& state : buffers->exposureReadbacks) {
            if (state.view == view) {
                return state.feedback;
            }
        }
    }

    return ViewExposureFeedback{};
}

namespace {

// light grid 넘침을 볼 view 번호다(53.4절 FU4): 목록을 만드는 view를 turn마다 돌아가며 고른다.
// 없으면 view 수다.
usize SelectLightGridFeedbackView(Span<const RenderViewResult> views, uint32 turn) noexcept {
    const auto hasLists = [](const RenderViewResult& view) noexcept {
        return view.lightGrid.localCount > 0 || view.lightGrid.captureCount > 0;
    };
    usize count = 0;
    for (const RenderViewResult& view : views) {
        count += hasLists(view) ? 1u : 0u;
    }

    usize skip = count > 0 ? turn % count : 0;
    for (usize index = 0; index < views.Size(); ++index) {
        if (hasLists(views[index]) && skip-- == 0) {
            return index;
        }
    }

    return views.Size();
}

} // namespace

PolyteStatistics RendererGpu::PolyteStatisticsNow() const noexcept {
    PolyteStatistics statistics;
    statistics.culling = polyteViews_.Culling().Counters();
    statistics.overflows = polyteViews_.Culling().Overflows();
    statistics.streaming = renderer_->Polyte().Streaming().Stats();
    statistics.quality = renderer_->Polyte().Streaming().Quality();
    return statistics;
}

void RendererGpu::CollectSceneReadbacks(graphics::Device& device, RenderSceneId scene) noexcept {
    lastFrameExposureReadbacksCollected_ = 0;
    // 장면과 상관없이 하나다. 뒤 장면의 호출에는 남은 것이 없다.
    polyte_.CollectRequests(device, renderer_->Polyte());
    SceneBuffers* buffers = FindScene(scene);
    if (buffers == nullptr) {
        return;
    }

    CollectLightGridFeedback(device, *buffers);
    CollectRadiaFeedback(device, *buffers, scene);
    for (ExposureReadbackState& state : buffers->exposureReadbacks) {
        const ExposureReadbackCollect collected = CollectExposureReadbacks(
            state.ring,
            [&device](graphics::ReadbackHandle handle, Span<uint8> bytes) noexcept {
                return device.TryReadback(handle, bytes);
            },
            [&device](graphics::ReadbackHandle handle) noexcept {
                device.ReleaseReadback(handle);
            });
        if (collected.failed > 0 && !state.collectFailureReported) {
            state.collectFailureReported = true;
            Log::Error(LogRenderer,
                       "{Count} exposure readbacks of view {Index} failed; the last exposure "
                       "value stays",
                       collected.failed, state.view.slot.index);
        }

        if (!collected.ready) {
            continue;
        }

        ++lastFrameExposureReadbacksCollected_;
        if (ExposureReadbackUsable(collected.latest)) {
            state.feedback = ExposureFeedbackFrom(collected.latest);
        } else if (!state.badValueReported) {
            state.badValueReported = true;
            Log::Warning(LogRenderer,
                         "Exposure readback of view {Index} is not finite or not positive "
                         "(exposure {Exposure}, average local exposure {Local}); the last "
                         "exposure value stays",
                         state.view.slot.index, collected.latest.exposure[0],
                         collected.latest.averageLocalExposure);
        }
    }
}

void RendererGpu::UpdateExposureReadbacks(graphics::Device& device, RenderHandleTable& handles,
                                          SceneBuffers& buffers,
                                          Span<const RenderViewResult> frameViews,
                                          Array<RenderHandle>& retired) noexcept {
    lastFrameExposureReadbackRequests_ = 0;
    // 이번 프레임에 없는 view의 상태는 놓는다(다른 view 이력과 같은 규칙 — 51.4.1절).
    for (usize index = buffers.exposureReadbacks.Size(); index > 0; --index) {
        ExposureReadbackState& state = buffers.exposureReadbacks[index - 1];
        bool present = false;
        for (const RenderViewResult& view : frameViews) {
            present = present || view.view.id == state.view;
        }

        if (present) {
            continue;
        }

        while (state.ring.pending > 0) {
            device.ReleaseReadback(state.ring.Oldest());
            state.ring.PopOldest();
        }

        (void)buffers.exposureReadbacks.TryRemoveAt(index - 1);
    }

    for (const RenderViewResult& view : frameViews) {
        ExposureReadbackState* state = nullptr;
        for (ExposureReadbackState& candidate : buffers.exposureReadbacks) {
            if (candidate.view == view.view.id) {
                state = &candidate;
            }
        }

        // readback을 끈 view(Fixed·override로 바뀜)는 ring을 놓고 feedback만 둔다 — 다시 켜졌을 때
        // 오래된 칸을 회수하지 않는다.
        if (!view.view.exposureReadback) {
            while (state != nullptr && state->ring.pending > 0) {
                device.ReleaseReadback(state->ring.Oldest());
                state->ring.PopOldest();
            }

            continue;
        }

        if (state == nullptr) {
            ExposureReadbackState added;
            added.view = view.view.id;
            if (auto pushed = buffers.exposureReadbacks.TryPushBack(added); !pushed) {
                Log::Error(LogRenderer,
                           "Exposure readback state of view {Index} could not be added: {Error}; "
                           "its pre-exposure stays at the first value",
                           view.view.id.slot.index, ErrorCodeName(pushed.Error()));
                continue;
            }

            state = &buffers.exposureReadbacks[buffers.exposureReadbacks.Size() - 1];
        }

        // 직전 프레임 판을 요청한다(ring이 차면 이번 프레임은 건너뛴다 — UE). 오래 이어지면 회수가
        // 빠졌거나 GPU가 멈춘 것이므로 한 번 알린다.
        for (const ExposureEntry& entry : buffers.latestExposureReadback) {
            if (!(entry.view == view.view.id)) {
                continue;
            }

            if (state->ring.Full()) {
                ++state->fullSkips;
                if (state->fullSkips >= ExposureReadbackStallFrames && !state->stallReported) {
                    state->stallReported = true;
                    Log::Warning(LogRenderer,
                                 "Exposure readback ring of view {Index} stayed full for {Frames} "
                                 "frames; is CollectSceneReadbacks called before "
                                 "ApplyFrame? The last exposure value stays",
                                 view.view.id.slot.index, state->fullSkips);
                }

                continue;
            }

            state->fullSkips = 0;
            state->stallReported = false;

            // 직전 프레임에 export한 판은 Ready여야 한다(아니면 계약 위반 — 한 번 알린다).
            auto ready = handles.State(entry.handle);
            if (!ready || ready.Value() != RenderResourceState::Ready) {
                if (!state->boardStateReported) {
                    state->boardStateReported = true;
                    Log::Error(LogRenderer,
                               "Exposure readback board of view {Index} is not ready ({State}); "
                               "the last exposure value stays",
                               view.view.id.slot.index,
                               ready ? static_cast<int32>(ready.Value()) : -1);
                }

                continue;
            }

            auto texture = handles.Texture(entry.handle);
            auto requested = texture ? device.RequestReadback(texture.Value())
                                     : Result<graphics::ReadbackRequest>::Failure(texture.Error());
            if (!requested) {
                if (!state->requestFailureReported) {
                    state->requestFailureReported = true;
                    Log::Error(LogRenderer,
                               "Exposure readback of view {Index} could not be requested: "
                               "{Error}; the last exposure value stays",
                               view.view.id.slot.index, ErrorCodeName(requested.Error()));
                }

                continue;
            }

            state->ring.Push(requested.Value().handle);
            ++lastFrameExposureReadbackRequests_;
        }
    }

    // 판 handle은 요청 뒤 이번 프레임에 회수한다(장치 FIFO — 복사가 먼저다).
    for (const ExposureEntry& entry : buffers.latestExposureReadback) {
        if (auto pushed = retired.TryPushBack(entry.handle); !pushed) {
            Log::Error(LogRenderer,
                       "Exposure readback handle {Index} could not be handed back for retire: "
                       "{Error}",
                       entry.handle.slot.index, ErrorCodeName(pushed.Error()));
        }
    }

    buffers.latestExposureReadback.Clear();
}

Result<void> RendererGpu::OpenPass(ShaderSet& shaders, const SharedConstantSlotTable& slots,
                                   const shader::ShaderTypeName& vertexType,
                                   const shader::ShaderTypeName& pixelType,
                                   shader::VertexInputTypeId pixelVertexInput, PassShaders& out,
                                   shader::VertexInputTypeId vertexInput,
                                   const shader::ShaderParameterLayout* passLayout) noexcept {
    auto vertex = shaders.FindEntry(vertexType.hash, vertexInput);
    auto pixel = shaders.FindEntry(pixelType.hash, pixelVertexInput);
    if (!vertex || !pixel) {
        const ErrorCode error = !vertex ? vertex.Error() : pixel.Error();
        Log::Error(LogRenderer,
                   "Renderer shader {Type} is missing from the engine shader set: {Error}",
                   !vertex ? vertexType.name : pixelType.name, ErrorCodeName(error));
        return Result<void>::Failure(error);
    }

    const shader::ShaderBindingLayout* stages[] = {shaders.BindingLayout(vertex.Value()),
                                                   shaders.BindingLayout(pixel.Value())};
    const char* reason = nullptr;
    auto slotMap = SharedConstantSlotMap::Build(slots, stages, &reason);
    if (!slotMap) {
        Log::Error(LogRenderer, "Renderer {Type} shared constant map failed: {Reason}",
                   vertexType.name, reason != nullptr ? reason : "no reason");
        return Result<void>::Failure(slotMap.Error());
    }

    const graphics::PipelineBindingNames names =
        passLayout == nullptr ? MeshPassBindingNames() : ShadowMaterialBindingNames();
    auto resourceMap = ShaderResourceMap::Build(
        *allocator_, shader::ShaderParameterLayoutOf<MeshPassParameters>(), stages, names, &reason,
        passLayout == nullptr ? &IsTerrainHeightmapResource : &IsShadowMaterialExternalResource);
    if (!resourceMap) {
        Log::Error(LogRenderer, "Renderer {Type} resource map failed: {Reason}", vertexType.name,
                   reason != nullptr ? reason : "no reason");
        return Result<void>::Failure(resourceMap.Error());
    }

    out.passMap.Reset();
    if (passLayout != nullptr) {
        auto passMap = BuildPassResourceMap(*allocator_, *passLayout, stages, names, &reason);
        if (!passMap) {
            Log::Error(LogRenderer, "Renderer {Type} pass resource map failed: {Reason}",
                       vertexType.name, reason != nullptr ? reason : "no reason");
            return Result<void>::Failure(passMap.Error());
        }

        out.passMap = Move(passMap.Value());
    }

    auto map = UniquePtr<ShaderResourceMap>::TryMake(*allocator_, Move(resourceMap.Value()));
    if (!map) {
        return Result<void>::Failure(map.Error());
    }

    out.vertexEntry = vertex.Value();
    out.pixelEntry = pixel.Value();
    out.attributeMask = stages[0]->attributeMask;
    out.slotMap = slotMap.Value();
    out.resourceMap = Move(map.Value());
    out.terrainSlots = FindTerrainBindingSlots(*stages[0], *stages[1]);
    return Result<void>::Success();
}

Result<void> RendererGpu::Open(ShaderSet& shaders, ShaderSet* projectShaders,
                               const SharedConstantSlotTable& slots) noexcept {
    // Project 집합 lease를 먼저 잡는다(MaterialSystem 11.6절 MDS-3 세부 — 다른 처리기가 교체한
    // 옛 집합이 Close·ReplaceProjectShaders 전에 파괴되지 않게).
    if (projectShaders != nullptr && !projectShaders->TryAcquireLease()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (auto opened = OpenEngineShaders(shaders, slots); !opened) {
        if (projectShaders != nullptr) {
            projectShaders->ReleaseLease();
        }

        return opened;
    }

    project_ = projectShaders;
    projectEpoch_ = projectShaders != nullptr ? projectShaders->Epoch() : 0;
    if (project_ == nullptr) {
        Log::Info(LogRenderer, "Renderer has no project shader set: the base pass and material "
                               "depth passes are not drawn");
    } else if (!desc_.depthPrepass && desc_.dbufferDecals) {
        // DBuffer 허용이면 Forward+ view는 늘 prepass다(30.5절 개정 148 — 정적 결정이라 여기서
        // 한 번 알린다).
        Log::Info(LogRenderer,
                  "Renderer depth prepass is off: the base pass writes depth in Deferred views; "
                  "Forward+ views draw the prepass because DBuffer decals are on (render.dbuffer)");
    } else if (!desc_.depthPrepass) {
        Log::Info(LogRenderer, "Renderer depth prepass is off: the base pass writes depth");
    }

    return Result<void>::Success();
}

Result<void> RendererGpu::ReplaceEngineShaders(PipelineCache& cache, ShaderSet& shaders) noexcept {
    if (shaders_ == nullptr || slots_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (&shaders == shaders_ && shaders.Epoch() == engineEpoch_) {
        return Result<void>::Success();
    }

    // 머티리얼 GPU 자원(데칼·광원 함수 pass는 엔진 VS를 머티리얼마다 든다)은 놓을 목록으로 옮긴다.
    if (!retiringMaterials_.TryEnsureCapacity(retiringMaterials_.Size() + materials_.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    // 옛 집합의 cache 항목을 회수한다(호스트 교체가 이미 했으면 빈 일 — 옛 집합은 아직 lease로
    // 살아 있다).
    if (shaders_ != &shaders) {
        cache.RetireSet(*shaders_);
    }

    if (auto opened = OpenEngineShaders(shaders, *slots_); !opened) {
        Log::Error(LogRenderer,
                   "Renderer could not open the new engine shader set (epoch {Epoch}): {Error}; "
                   "the current one stays",
                   shaders.Epoch(), ErrorCodeName(opened.Error()));
        return opened;
    }

    for (UniquePtr<MaterialGpu>& material : materials_) {
        if (material != nullptr) {
            RetireMaterial(Move(material));
        }
    }

    materials_.Clear();
    Log::Info(LogRenderer, "Renderer engine shader set replaced (epoch {Epoch}, {Entries} entries)",
              engineEpoch_, static_cast<uint64>(shaders_->EntryCount()));
    // 판정 문맥을 다시 걸어 모든 머티리얼을 새 집합으로 다시 판정한다.
    if (contextInstalled_) {
        renderer_->SetMaterialContext(&context_);
    }

    return Result<void>::Success();
}

Result<void> RendererGpu::OpenEngineShaders(ShaderSet& shaders,
                                            const SharedConstantSlotTable& slots) noexcept {
    // 깊이 픽셀 셰이더는 정점 입력 축이 없는 유틸리티 타입이고 velocity 픽셀은 메시 pass 타입이다.
    PassShaders depth;
    PassShaders velocity;
    if (auto opened = OpenPass(shaders, slots, DepthPositionOnlyVertexType, DepthOnlyPixelType,
                               shader::NoVertexInputType, depth, StaticMeshVertexInputName.hash);
        !opened) {
        return opened;
    }

    if (auto opened =
            OpenPass(shaders, slots, VelocityPositionOnlyVertexType, VelocityPositionOnlyPixelType,
                     StaticMeshVertexInputName.hash, velocity, StaticMeshVertexInputName.hash);
        !opened) {
        return opened;
    }

    // 위치 전용 그림자 depth(26.6절 RS3b — VS·PS 모두 정점 입력 축의 메시 pass 타입)다.
    PassShaders shadow;
    if (auto opened =
            OpenPass(shaders, slots, ShadowDepthPositionOnlyVertexType, ShadowDepthLinearPixelType,
                     StaticMeshVertexInputName.hash, shadow, StaticMeshVertexInputName.hash);
        !opened) {
        return opened;
    }

    // Deferred 조명 pass(25.4절 RS2b): 엔진 집합이 Deferred를 쿠킹했을 때만 열린다(NotFound면
    // Deferred view를 만날 때 알린다).
    DeferredLightingShaders deferred;
    // DefaultLit 전용 조명 PS(43.5b절 BW2)도 같은 원문이라 함께 쿠킹된다.
    DeferredLightingShaders defaultLit;
    DeferredLightingShaders toonLighting;
    DeferredLightingShaders toonReflection;
    bool deferredOpen = false;
    // 반사 합성 pass(34.2절 RS10a)는 같은 원문이라 함께 쿠킹된다(둘 다 있어야 Deferred가 열린다).
    DeferredLightingShaders reflection;
    if (auto opened = OpenDeferredLighting(*allocator_, shaders, slots, desc_.clearCoatBottomNormal,
                                           desc_.irisNormal, deferred, DeferredLightingPixelType);
        opened) {
        if (auto reflected =
                OpenDeferredLighting(*allocator_, shaders, slots, desc_.clearCoatBottomNormal,
                                     desc_.irisNormal, reflection, ReflectionEnvironmentPixelType);
            !reflected) {
            // 조명 PS가 있는데 반사 PS가 없으면 옛 쿠킹이다(Deferred view의 sky·반사가 빠진다).
            if (reflected.Error() == ErrorCode::NotFound) {
                Log::Error(LogRenderer, "Renderer has DeferredLightingPixel but no "
                                        "ReflectionEnvironmentPixel in the engine shader set "
                                        "(recook the engine shaders)");
                return Result<void>::Failure(ErrorCode::Unsupported);
            }

            return Result<void>::Failure(reflected.Error());
        }

        if (auto simple =
                OpenDeferredLighting(*allocator_, shaders, slots, desc_.clearCoatBottomNormal,
                                     desc_.irisNormal, defaultLit, DeferredDefaultLitPixelType);
            !simple) {
            if (simple.Error() == ErrorCode::NotFound) {
                Log::Error(LogRenderer, "Renderer has DeferredLightingPixel but no "
                                        "DeferredDefaultLitPixel in the engine shader set "
                                        "(recook the engine shaders)");
                return Result<void>::Failure(ErrorCode::Unsupported);
            }

            return Result<void>::Failure(simple.Error());
        }

        // Toon 픽셀의 조명(ToonShading 6.5절)도 같은 렌더 경로라 함께 쿠킹된다.
        auto toon =
            OpenDeferredLighting(*allocator_, shaders, slots, desc_.clearCoatBottomNormal,
                                 desc_.irisNormal, toonLighting, DeferredToonLightingPixelType,
                                 desc_.toonUnifiedDiffuse ? DeferredToonUnifiedDiffuse : 0u);
        if (toon) {
            toon = OpenDeferredLighting(
                *allocator_, shaders, slots, desc_.clearCoatBottomNormal, desc_.irisNormal,
                toonReflection, ReflectionEnvironmentToonPixelType,
                desc_.toonReflectionQuantization ? ReflectionEnvironmentToonQuantization : 0u);
        }

        if (!toon) {
            if (toon.Error() == ErrorCode::NotFound) {
                Log::Error(LogRenderer,
                           "Renderer has {Lit} but no {Direct} or {Reflection} in the engine "
                           "shader set (recook the engine shaders)",
                           DeferredLightingPixelType.name, DeferredToonLightingPixelType.name,
                           ReflectionEnvironmentToonPixelType.name);
                return Result<void>::Failure(ErrorCode::Unsupported);
            }

            return Result<void>::Failure(toon.Error());
        }

        deferredOpen = true;
    } else if (opened.Error() != ErrorCode::NotFound) {
        return opened;
    }

    // screen-space 반사(34.2절 RS10b): Deferred와 같이 쿠킹된다(NotFound면 SSR 없이 그린다 —
    // Deferred가 열렸는데 없으면 옛 쿠킹 Error).
    ScreenSpaceReflectionShaders ssr;
    bool ssrOpen = false;
    if (auto opened = OpenScreenSpaceReflections(*allocator_, shaders, slots, ssr); opened) {
        ssrOpen = true;
    } else if (opened.Error() != ErrorCode::NotFound) {
        return opened;
    } else if (deferredOpen) {
        Log::Error(LogRenderer,
                   "Renderer has DeferredLightingPixel but no ScreenSpaceReflectionsPixel "
                   "in the engine shader set (recook the engine shaders); Deferred views "
                   "draw without screen space reflections");
    }

    // SSR 시간 필터(34.2절 RS10c): SSR과 같이 쿠킹된다. SSR이 열렸는데 없으면 옛 쿠킹 Error이고
    // 시간 AA가 아닌 view는 SSR을 그리지 않는다(거친 SSR을 조용히 쓰지 않는다).
    ScreenSpaceReflectionTemporalShaders ssrTemporal;
    bool ssrTemporalOpen = false;
    if (auto opened = OpenScreenSpaceReflectionsTemporal(*allocator_, shaders, slots, ssrTemporal);
        opened) {
        ssrTemporalOpen = true;
    } else if (opened.Error() != ErrorCode::NotFound) {
        return opened;
    } else if (ssrOpen) {
        Log::Error(LogRenderer,
                   "Renderer has ScreenSpaceReflectionsPixel but no "
                   "ScreenSpaceReflectionsTemporalPixel in the engine shader set (recook the "
                   "engine shaders); views without temporal anti-aliasing draw without screen "
                   "space reflections");
    }

    // 물 반사 합성(32.13절 RS9d3c): Deferred와 같이 쿠킹된다(NotFound면 물이 있는 Deferred view에서
    // 알린다).
    SingleLayerWaterCompositeShaders waterComposite;
    bool waterCompositeOpen = false;
    if (auto opened = OpenSingleLayerWaterComposite(*allocator_, shaders, slots, waterComposite);
        opened) {
        waterCompositeOpen = true;
    } else if (opened.Error() != ErrorCode::NotFound) {
        return opened;
    }

    // ambient cubemap 합성(52.9절 TLV4b): Deferred와 같이 쿠킹된다(NotFound면 항목이 있는 Deferred
    // view에서 알린다).
    AmbientCubemapCompositeShaders ambientCubemapComposite;
    if (auto opened =
            OpenAmbientCubemapComposite(*allocator_, shaders, slots, desc_.clearCoatBottomNormal,
                                        desc_.irisNormal, ambientCubemapComposite);
        !opened && opened.Error() != ErrorCode::NotFound) {
        return opened;
    }

    // Stationary Light Overlap(Ignis 14.19.4절)은 개발 전용이다(NotFound면 렌더러가 그 view를
    // Lit으로 바꾼다).
    StationaryLightOverlapShaders stationaryLightOverlap;
    // 볼륨 라이트맵 표본 구(Ignis 14.19.5절)도 개발 전용이다(NotFound면 그 표시를 켠 view를 만날 때
    // Error 한 번이다).
    VolumeLightmapSamplesShaders volumeLightmapSamples;
    if (auto opened = OpenVolumeLightmapSamples(*allocator_, shaders, slots, volumeLightmapSamples);
        !opened && opened.Error() != ErrorCode::NotFound) {
        return opened;
    }

    if (auto opened =
            OpenStationaryLightOverlap(*allocator_, shaders, slots, stationaryLightOverlap);
        !opened && opened.Error() != ErrorCode::NotFound) {
        return opened;
    }

    // 구운 조명의 화면 AO(30.6.8절 RS7e3): Deferred와 같이 쿠킹된다(NotFound면 구운 조명이 있는
    // Deferred view에서 알린다).
    StaticAmbientOcclusionShaders staticAmbientOcclusion;
    if (auto opened =
            OpenStaticAmbientOcclusion(*allocator_, shaders, slots, staticAmbientOcclusion);
        !opened && opened.Error() != ErrorCode::NotFound) {
        return opened;
    }

    // 다층 표면 화소 데이터 해독(LayeredSurface 8.7절): DeferredLayered와 같이 쿠킹된다(NotFound면
    // Project가 DeferredLayered를 쿠킹한 Deferred view에서 알린다).
    LayeredGBufferResolveShaders layeredGBufferResolve;
    if (auto opened = OpenLayeredGBufferResolve(*allocator_, shaders, desc_.clearCoatBottomNormal,
                                                desc_.irisNormal, layeredGBufferResolve);
        !opened && opened.Error() != ErrorCode::NotFound) {
        return opened;
    }

    // 여러 겹 화소의 조명(8.7절)은 해독과 같은 렌더 경로라 함께 쿠킹된다.
    DeferredLightingShaders layeredClosureLighting;
    DeferredLightingShaders layeredClosureReflection;
    LayeredRoughRefractionShaders layeredRoughRefraction;
    layeredRadiaSurface_.Close();
    if (layeredGBufferResolve.IsOpen()) {
        auto opened = OpenDeferredLighting(*allocator_, shaders, slots, desc_.clearCoatBottomNormal,
                                           desc_.irisNormal, layeredClosureLighting,
                                           LayeredClosureLightingPixelType);
        if (opened) {
            opened = OpenDeferredLighting(*allocator_, shaders, slots, desc_.clearCoatBottomNormal,
                                          desc_.irisNormal, layeredClosureReflection,
                                          LayeredClosureReflectionPixelType);
        }

        if (opened) {
            opened =
                OpenLayeredRoughRefraction(*allocator_, shaders, slots, layeredRoughRefraction);
        }

        if (opened) {
            opened = layeredRadiaSurface_.Open(shaders);
        }

        if (!opened) {
            if (opened.Error() != ErrorCode::NotFound) {
                return opened;
            }

            Log::Error(LogRenderer,
                       "Renderer has {Resolve} but no {Direct}, {Reflection}, {RoughRefraction} or "
                       "{RadiaSurface} in the engine shader set (recook the engine shaders)",
                       LayeredGBufferResolvePixelType.name, LayeredClosureLightingPixelType.name,
                       LayeredClosureReflectionPixelType.name, LayeredRoughRefractionPixelType.name,
                       LayeredRadiaSurfacePixelType.name);
            return Result<void>::Failure(ErrorCode::Unsupported);
        }
    }

    // toon profile atlas 채우기(ToonShading 5절): NotFound(옛 쿠킹)면 패턴 texture를 만날 때 Error
    // 한 번이다(ramp는 CPU로 올린다).
    ToonProfileAtlasShaders toonProfileAtlas;
    bool toonProfileAtlasOpen = false;
    if (auto opened = OpenToonProfileAtlas(*allocator_, shaders, toonProfileAtlas); opened) {
        toonProfileAtlasOpen = true;
    } else if (opened.Error() != ErrorCode::NotFound) {
        return opened;
    }

    // specular profile atlas 채우기(LayeredSurface 12.3절): NotFound(옛 쿠킹)면 profile을 만날 때
    // Error 한 번이고 흰색으로 그린다.
    SpecularProfileAtlasShaders specularProfileAtlas;
    bool specularProfileAtlasOpen = false;
    if (auto opened = OpenSpecularProfileAtlas(*allocator_, shaders, specularProfileAtlas);
        opened) {
        specularProfileAtlasOpen = true;
    } else if (opened.Error() != ErrorCode::NotFound) {
        return opened;
    }

    // rect light atlas 채우기·필터(32.14.5절 RS9e2c): NotFound(옛 쿠킹)면 texture 있는 rect를 만날
    // 때 Error 한 번이다.
    // 광원 profile atlas 채우기(32.14.6절 RS9e3): NotFound(옛 쿠킹)면 IES 광원을 만날 때 Error 한
    // 번이다(LTC slice는 CPU로 올린다).
    LightProfileAtlasShaders lightProfileAtlas;
    bool lightProfileAtlasOpen = false;
    if (auto opened = OpenLightProfileAtlas(*allocator_, shaders, lightProfileAtlas); opened) {
        lightProfileAtlasOpen = true;
    } else if (opened.Error() != ErrorCode::NotFound) {
        return opened;
    }

    RectLightAtlasShaders rectAtlas;
    bool rectAtlasOpen = false;
    if (auto opened = OpenRectLightAtlas(*allocator_, shaders, rectAtlas); opened) {
        rectAtlasOpen = true;
    } else if (opened.Error() != ErrorCode::NotFound) {
        return opened;
    }

    // VoxelConeTracing voxel화 CS(36.5절 VC2b): NotFound(옛 쿠킹)면 요청한 view를 만날 때 Error 한
    // 번이다.
    VoxelizeShaders voxelize;
    bool voxelizeOpen = false;
    if (auto opened = OpenVoxelize(*allocator_, shaders, voxelize); opened) {
        voxelizeOpen = true;
    } else if (opened.Error() != ErrorCode::NotFound) {
        return opened;
    }

    // 지형 voxel화 CS(45.2.12절 TNR1d3c): NotFound(옛 쿠킹)면 지형이 있는 장면을 만날 때 Error 한
    // 번 뒤 지형을 voxel에서 뺀다.
    VoxelizeTerrainShaders voxelizeTerrain;
    bool voxelizeTerrainOpen = false;
    if (auto opened = OpenVoxelizeTerrain(*allocator_, shaders, voxelizeTerrain); opened) {
        voxelizeTerrainOpen = true;
    } else if (opened.Error() != ErrorCode::NotFound) {
        return opened;
    }

    // voxel AO CS(36.4a절 VC3b): NotFound(옛 쿠킹)면 결정 GI가 VoxelConeTracing인 view를 만날 때
    // Error 한 번이다.
    // 재질 모으기 CS(36.4b절 VC4a): NotFound(옛 쿠킹)면 재질 voxel화를 하지 않는다(그때 재질 atlas
    // 없음 — 모드 1 단계에서 알린다).
    VoxelGatherShaders voxelGather;
    bool voxelGatherOpen = false;
    if (auto opened = OpenVoxelGather(*allocator_, shaders, voxelGather); opened) {
        voxelGatherOpen = true;
    } else if (opened.Error() != ErrorCode::NotFound) {
        return opened;
    }

    // 직접광 주입 CS(36.4b절 VC4b): NotFound(옛 쿠킹)면 radiance 없이 그린다(재질 voxel화와 같이
    // 쿠킹된다).
    VoxelInjectShaders voxelInject;
    bool voxelInjectOpen = false;
    if (auto opened = OpenVoxelInject(*allocator_, shaders, voxelInject); opened) {
        voxelInjectOpen = true;
    } else if (opened.Error() != ErrorCode::NotFound) {
        return opened;
    }

    // 6방향 축소 CS(36.6d절 BW5d): NotFound(옛 쿠킹)면 방향 voxel을 쓰는 view가 Error 한 번 뒤
    // 무방향으로 그린다.
    VoxelReduceShaders voxelReduce;
    bool voxelReduceOpen = false;
    if (auto opened = OpenVoxelReduce(*allocator_, shaders, voxelReduce); opened) {
        voxelReduceOpen = true;
    } else if (opened.Error() != ErrorCode::NotFound) {
        return opened;
    }

    VoxelAmbientOcclusionShaders voxelAmbientOcclusion;
    bool voxelAmbientOcclusionOpen = false;
    if (auto opened = OpenVoxelAmbientOcclusion(*allocator_, shaders, slots, voxelAmbientOcclusion);
        opened) {
        voxelAmbientOcclusionOpen = true;
    } else if (opened.Error() != ErrorCode::NotFound) {
        return opened;
    }

    // 화면 AO CS(30.4절 RS7c1): Deferred와 같이 쿠킹된다. 없으면(NotFound — 옛 쿠킹) AO를 켠
    // Deferred view를 만날 때 Error 한 번이다.
    AmbientOcclusionShaders ambientOcclusion;
    bool ambientOcclusionOpen = false;
    if (deferredOpen) {
        if (auto opened = OpenAmbientOcclusion(*allocator_, shaders, slots, ambientOcclusion);
            opened) {
            ambientOcclusionOpen = true;
        } else if (opened.Error() != ErrorCode::NotFound) {
            return opened;
        }
    }

    // SubsurfaceProfile 재합성 PS(32.6.13절 RS9b2b): Deferred와 같이 쿠킹된다. 없으면(NotFound — 옛
    // 쿠킹) 재합성이 필요한 view를 만날 때 Error 한 번이다.
    SubsurfaceRecombineShaders recombine;
    bool recombineOpen = false;
    if (deferredOpen) {
        if (auto opened = OpenSubsurfaceRecombine(*allocator_, shaders, slots, recombine); opened) {
            recombineOpen = true;
        } else if (opened.Error() != ErrorCode::NotFound) {
            return opened;
        }
    }

    // 편집 picking 모음 CS·선택 외곽선 PS(49.4·49.5절 SP-RN2): 없으면(NotFound — 옛 쿠킹) 편집
    // view가 picking·외곽선을 만날 때 Error 한 번이다.
    EditorPickShaders editorPick;
    bool editorPickOpen = false;
    if (auto opened = OpenEditorPick(*allocator_, shaders, editorPick); opened) {
        editorPickOpen = true;
    } else if (opened.Error() != ErrorCode::NotFound) {
        return opened;
    }

    SelectionOutlineShaders selectionOutline;
    bool selectionOutlineOpen = false;
    if (auto opened = OpenSelectionOutline(*allocator_, shaders, slots, selectionOutline); opened) {
        selectionOutlineOpen = true;
    } else if (opened.Error() != ErrorCode::NotFound) {
        return opened;
    }

    // 화면 공간 산란 타일 분류 CS(32.8.3절 RS9b3a): Deferred와 같이 쿠킹된다. 없으면(NotFound — 옛
    // 쿠킹) 산란 모드 view를 만날 때 Error 한 번이다.
    SubsurfaceTileShaders subsurfaceTiles;
    bool subsurfaceTilesOpen = false;
    if (deferredOpen) {
        if (auto opened = OpenSubsurfaceTiles(*allocator_, shaders, slots, subsurfaceTiles);
            opened) {
            subsurfaceTilesOpen = true;
        } else if (opened.Error() != ErrorCode::NotFound) {
            return opened;
        }
    }

    // 화면 공간 산란 setup·분리형 CS(32.8.4절 RS9b3b): 타일 분류와 같다.
    SubsurfaceSeparableShaders subsurfaceSeparable;
    bool subsurfaceSeparableOpen = false;
    if (deferredOpen) {
        if (auto opened = OpenSubsurfaceSeparable(*allocator_, shaders, slots, subsurfaceSeparable);
            opened) {
            subsurfaceSeparableOpen = true;
        } else if (opened.Error() != ErrorCode::NotFound) {
            return opened;
        }
    }

    // 화면 공간 산란 Burley AFIS CS(32.9절 RS9b4): 타일 분류와 같다.
    SubsurfaceBurleyShaders subsurfaceBurley;
    bool subsurfaceBurleyOpen = false;
    if (deferredOpen) {
        if (auto opened = OpenSubsurfaceBurley(*allocator_, shaders, slots, subsurfaceBurley);
            opened) {
            subsurfaceBurleyOpen = true;
        } else if (opened.Error() != ErrorCode::NotFound) {
            return opened;
        }
    }

    if (aoRandom_.IsEmpty()) {
        if (auto sized =
                aoRandom_.TryResize(static_cast<usize>(AmbientOcclusionRandomSize) *
                                    AmbientOcclusionRandomSize * AmbientOcclusionRandomTexelBytes);
            !sized || !FillAmbientOcclusionRandomTexture(aoRandom_.View())) {
            Log::Error(LogRenderer,
                       "Renderer could not build the ambient occlusion random texture");
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    // height fog pass(28.2절 RS5a): 두 경로 모두 쓰는 엔진 타입이다.
    HeightFogShaders fog;
    if (auto opened = OpenHeightFog(*allocator_, shaders, slots, fog); !opened) {
        return opened;
    }

    // 볼륨 안개(40.5b절 VF2): 없으면(옛 쿠킹) 볼륨 안개를 그리지 않는다 — 쓰려는 view에서 Error 한
    // 번.
    VolumetricFogShaders volumetricFog;
    if (auto opened = OpenVolumetricFog(*allocator_, shaders, slots, volumetricFog);
        !opened && opened.Error() != ErrorCode::NotFound) {
        return opened;
    }

    // 광선 축(40.5g절 LS1b): 두 경로 모두 쓰는 엔진 타입이다.
    LightShaftShaders lightShafts;
    if (auto opened = OpenLightShafts(*allocator_, shaders, slots, lightShafts); !opened) {
        return opened;
    }

    // 볼륨 구름(44.5b절 VC2): 없으면(옛 쿠킹) 구름을 그리지 않는다 — 쓰려는 view에서 Error 한 번.
    VolumetricCloudShaders volumetricCloud;
    if (auto opened = OpenVolumetricCloud(*allocator_, shaders, slots, volumetricCloud);
        !opened && opened.Error() != ErrorCode::NotFound) {
        return opened;
    }

    // 이종 볼륨 합성(47.5b절 HV2): 없으면(옛 쿠킹) 그리려는 view에서 Error 한 번이다.
    FullscreenPixelShader heterogeneousVolumeCompose;
    uint32 heterogeneousVolumeVertex = NoShaderSetEntry;
    auto composeVertex =
        shaders.FindEntry(FullscreenTriangleVertexType.hash, shader::NoVertexInputType);
    auto composePixel =
        shaders.FindEntry(HeterogeneousVolumeComposePixelType.hash, shader::NoVertexInputType);
    if (composeVertex && composePixel) {
        if (auto opened = OpenFullscreenPixelShader(
                *allocator_, shaders, slots, composeVertex.Value(), composePixel.Value(),
                shader::ShaderParameterLayoutOf<HeterogeneousVolumeComposeParameters>(),
                HeterogeneousVolumeComposeBindingNames(), "heterogeneous volume compose",
                heterogeneousVolumeCompose);
            !opened) {
            return opened;
        }

        heterogeneousVolumeVertex = composeVertex.Value();
    } else if (!composePixel && composePixel.Error() != ErrorCode::NotFound) {
        return Result<void>::Failure(composePixel.Error());
    }

    // 이종 볼륨 holdout 합성 PS·업샘플·필터 CS(47.5d절 HV5): 없으면(옛 쿠킹) 쓰려는 view에서 Error
    // 한 번이다.
    FullscreenPixelShader heterogeneousVolumeHoldoutCompose;
    auto holdoutPixel = shaders.FindEntry(HeterogeneousVolumeHoldoutComposePixelType.hash,
                                          shader::NoVertexInputType);
    if (composeVertex && holdoutPixel) {
        if (auto opened = OpenFullscreenPixelShader(
                *allocator_, shaders, slots, composeVertex.Value(), holdoutPixel.Value(),
                shader::ShaderParameterLayoutOf<HeterogeneousVolumeComposeParameters>(),
                HeterogeneousVolumeComposeBindingNames(), "heterogeneous volume holdout compose",
                heterogeneousVolumeHoldoutCompose);
            !opened) {
            return opened;
        }
    } else if (!holdoutPixel && holdoutPixel.Error() != ErrorCode::NotFound) {
        return Result<void>::Failure(holdoutPixel.Error());
    }

    HeterogeneousVolumeUpsampleShaders heterogeneousVolumeUpsample;
    if (auto opened =
            OpenHeterogeneousVolumeUpsample(*allocator_, shaders, heterogeneousVolumeUpsample);
        !opened && opened.Error() != ErrorCode::NotFound) {
        return opened;
    }

    HeterogeneousVolumeAvsmShaders heterogeneousVolumeAvsm;
    if (auto opened = OpenHeterogeneousVolumeAvsm(*allocator_, shaders, heterogeneousVolumeAvsm);
        !opened && opened.Error() != ErrorCode::NotFound) {
        return opened;
    }

    // voxel 격자 엔진 CS(47.5f절 HV7b1·HV7b2)다. 옛 쿠킹이면 없다(격자 pipeline view와 디버그
    // view가 알린다).
    HeterogeneousVolumeVoxelGridShaders heterogeneousVolumeVoxelGrid;
    if (auto opened = OpenHeterogeneousVolumeVoxelGrid(*allocator_, shaders, slots,
                                                       heterogeneousVolumeVoxelGrid);
        !opened && opened.Error() != ErrorCode::NotFound) {
        return opened;
    }

    // sparse volume texture 엔진 CS(48.8절 8)다. 옛 쿠킹이면 없다(SVT 준비가 알린다).
    SparseVolumeTextureShaders sparseVolumeTextureShaders;
    if (auto opened =
            OpenSparseVolumeTextureShaders(*allocator_, shaders, sparseVolumeTextureShaders);
        !opened && opened.Error() != ErrorCode::NotFound) {
        return opened;
    }

    VolumeLightmapShaders volumeLightmapShaders;
    if (auto opened = OpenVolumeLightmap(*allocator_, shaders, volumeLightmapShaders); !opened) {
        return opened;
    }

    // 장면 거리장 CS(37.5b절)다. 옛 쿠킹이거나 OpenGL이면 없다(거리장 준비가 알린다).
    DistanceFieldShaders distanceFieldShaders;
    if (auto opened = OpenDistanceFieldShaders(*allocator_, shaders, distanceFieldShaders);
        !opened && opened.Error() != ErrorCode::NotFound) {
        return opened;
    }

    // 전역 거리장 CS(37.5c절)다. 옛 쿠킹이거나 OpenGL이면 없다(전역 거리장 준비가 알린다).
    GlobalDistanceFieldShaders globalDistanceFieldShaders;
    if (auto opened =
            OpenGlobalDistanceFieldShaders(*allocator_, shaders, globalDistanceFieldShaders);
        !opened && opened.Error() != ErrorCode::NotFound) {
        return opened;
    }

    // 거리장 시각화(37.5d절)다. 옛 쿠킹이거나 OpenGL이면 없다(켠 view에서 Warning 한 번).
    DistanceFieldVisualizeShaders distanceFieldVisualize;
    if (auto opened =
            OpenDistanceFieldVisualize(*allocator_, shaders, slots, distanceFieldVisualize);
        !opened && opened.Error() != ErrorCode::NotFound) {
        return opened;
    }

    // Radia 장면 표의 대조 CS(37.5f절 4.2)다. 옛 쿠킹이거나 OpenGL이면 없다.
    RadiaSceneShaders radiaSceneShaders;
    if (auto opened = OpenRadiaSceneShaders(*allocator_, shaders, radiaSceneShaders);
        !opened && opened.Error() != ErrorCode::NotFound) {
        return opened;
    }

    // Radia surface cache(37.5g절 3.2)다. 옛 쿠킹이거나 OpenGL이면 없다(카드를 찍지 않는다).
    RadiaSurfaceShaders radiaSurfaceShaders;
    if (auto opened = OpenRadiaSurfaceShaders(*allocator_, shaders, radiaSurfaceShaders);
        !opened && opened.Error() != ErrorCode::NotFound) {
        return opened;
    }

    // surface cache 직접광(37.5h절)이다. 옛 쿠킹이거나 OpenGL이면 없다(비추지 않는다).
    RadiaLightingShaders radiaLightingShaders;
    if (auto opened = OpenRadiaLightingShaders(*allocator_, shaders, slots, radiaLightingShaders);
        !opened && opened.Error() != ErrorCode::NotFound) {
        return opened;
    }

    // Radia 카드 배치 시각화(37.5f절 4.3)다. 옛 쿠킹이거나 OpenGL이면 없다(켠 view에서 Warning 한
    // 번).
    RadiaCardPlacementShaders radiaCardPlacement;
    if (auto opened = OpenRadiaCardPlacement(*allocator_, shaders, radiaCardPlacement);
        !opened && opened.Error() != ErrorCode::NotFound) {
        return opened;
    }

    // surface cache 시각화(37.5j절 5)다. 없는 까닭과 알림은 위와 같다.
    RadiaVisualizeShaders radiaVisualize;
    if (auto opened = OpenRadiaVisualize(*allocator_, shaders, slots, radiaVisualize);
        !opened && opened.Error() != ErrorCode::NotFound) {
        return opened;
    }

    // Radia 화면 probe(37.5m절)다. 옛 쿠킹이거나 OpenGL이면 없다(Radia view에서 Error 한 번).
    RadiaProbeShaders radiaProbes;
    if (auto opened = OpenRadiaProbes(*allocator_, shaders, slots, radiaProbes);
        !opened && opened.Error() != ErrorCode::NotFound) {
        return opened;
    }

    // 추적하는 반사(37.5o절)다. 없으면 반사를 요청한 view에서 Error 한 번이다.
    RadiaReflectionShaders radiaReflections;
    if (auto opened = OpenRadiaReflections(*allocator_, shaders, slots, radiaReflections);
        !opened && opened.Error() != ErrorCode::NotFound) {
        return opened;
    }

    // 화면 probe가 읽는 world probe(37.5n절)다. 없는 까닭과 알림은 위와 같다.
    RadiaWorldProbeShaders radiaWorldProbes;
    if (auto opened = OpenRadiaWorldProbes(*allocator_, shaders, slots, radiaWorldProbes);
        !opened && opened.Error() != ErrorCode::NotFound) {
        return opened;
    }

    // 반투명 간접광 볼륨(37.5p절)과, 그 볼륨만의 world probe다. 없으면 Radia view에서 Error 한
    // 번이다.
    RadiaTranslucencyShaders radiaTranslucency;
    if (auto opened = OpenRadiaTranslucency(*allocator_, shaders, slots, radiaTranslucency);
        !opened && opened.Error() != ErrorCode::NotFound) {
        return opened;
    }

    RadiaWorldProbeShaders radiaTranslucencyProbes;
    if (auto opened = OpenRadiaWorldProbes(*allocator_, shaders, slots, radiaTranslucencyProbes);
        !opened && opened.Error() != ErrorCode::NotFound) {
        return opened;
    }

    // 반투명 조명 볼륨 CS(52.5절 TLV1·52.6절 TLV2 — Deferred만)다. Deferred를 쿠킹하지 않은
    // 집합이면 없다(볼륨을 쓰려는 view에서 Error 한 번).
    TranslucencyLightingVolumeShaders translucencyLightingVolume;
    if (auto opened =
            OpenTranslucencyLightingVolume(*allocator_, shaders, slots, translucencyLightingVolume);
        !opened && opened.Error() != ErrorCode::NotFound) {
        return opened;
    }

    // 그 볼륨의 voxel 구 시각화(52.12절 TLV7a)다. 없으면 켠 view에서 Error 한 번이다.
    TranslucencyLightingVolumeVisualizeShaders translucencyLightingVolumeVisualize;
    if (auto opened = OpenTranslucencyLightingVolumeVisualize(*allocator_, shaders,
                                                              translucencyLightingVolumeVisualize);
        !opened && opened.Error() != ErrorCode::NotFound) {
        return opened;
    }

    // 그 볼륨의 debug 출력(52.12절 TLV7b2)과 셰이더 print(TLV7b1)다. 없으면 켠 view에서 Error 한
    // 번이다.
    TranslucencyLightingVolumeDebugShaders translucencyLightingVolumeDebug;
    if (auto opened = OpenTranslucencyLightingVolumeDebug(*allocator_, shaders,
                                                          translucencyLightingVolumeDebug);
        !opened && opened.Error() != ErrorCode::NotFound) {
        return opened;
    }

    DebugPrintShaders debugPrint;
    if (auto opened = OpenDebugPrint(*allocator_, shaders, debugPrint);
        !opened && opened.Error() != ErrorCode::NotFound) {
        return opened;
    }

    // illuminance 노출 CS 둘(51.4.6절 PP1f4)이다. 없으면 켠 view에서 Error 한 번이다.
    ExposureIlluminanceShaders exposureIlluminance;
    if (auto opened =
            OpenExposureIlluminance(*allocator_, shaders, slots, desc_.clearCoatBottomNormal,
                                    desc_.irisNormal, exposureIlluminance);
        !opened && opened.Error() != ErrorCode::NotFound) {
        return opened;
    }

    // DOF(51.5.9절 PP2d)다. 없으면 켠 view에서 Error 한 번이다.
    DepthOfFieldShaders depthOfField;
    if (auto opened = OpenDepthOfField(*allocator_, shaders, depthOfField);
        !opened && opened.Error() != ErrorCode::NotFound) {
        return opened;
    }

    // motion blur(51.6.7절 PP3c)다. 없으면 켠 view에서 Error 한 번이다.
    MotionBlurShaders motionBlur;
    if (auto opened = OpenMotionBlur(*allocator_, shaders, motionBlur);
        !opened && opened.Error() != ErrorCode::NotFound) {
        return opened;
    }

    // 렌즈·필름(51.7절 PP4)이다. 없으면 켠 view에서 Error 한 번이다.
    PostLensShaders lens;
    if (auto opened = OpenPostLens(*allocator_, shaders, lens);
        !opened && opened.Error() != ErrorCode::NotFound) {
        return opened;
    }

    // convolution bloom(51.8.11절 PP5c)이다. 없으면 켠 view에서 Error 한 번이다.
    ConvolutionBloomShaders convolutionBloom;
    if (auto opened = OpenConvolutionBloom(*allocator_, shaders, convolutionBloom);
        !opened && opened.Error() != ErrorCode::NotFound) {
        return opened;
    }

    LensDistortionShaders lensDistortion;
    if (auto opened = OpenLensDistortion(*allocator_, shaders, slots, lensDistortion);
        !opened && opened.Error() != ErrorCode::NotFound) {
        return opened;
    }

    // sky atmosphere(28.5절 RS5d2): 두 경로 모두 쓰는 엔진 타입이다.
    SkyAtmosphereShaders sky;
    if (auto opened = OpenSkyAtmosphere(*allocator_, shaders, slots, sky); !opened) {
        return opened;
    }

    // sky light capture(30.2절 RS7a1)다.
    SkyLightShaders skyLight;
    if (auto opened = OpenSkyLight(*allocator_, shaders, slots, skyLight); !opened) {
        return opened;
    }

    // 굴절 적용 pass(28.4절 RS5c)다.
    DistortionShaders distortion;
    if (auto opened = OpenDistortion(*allocator_, shaders, slots, distortion); !opened) {
        return opened;
    }

    RoughRefractionShaders roughRefraction;
    if (auto opened = OpenRoughRefraction(*allocator_, shaders, roughRefraction); !opened) {
        return opened;
    }

    // 반투명 scene 공급의 장면 색 복사(28.7절 RS5f)다.
    SceneColorCopyShaders sceneColorCopy;
    if (auto opened = OpenSceneColorCopy(*allocator_, shaders, slots, sceneColorCopy); !opened) {
        return opened;
    }

    // motion vector offset 합치기(54.7절 TS5b)다.
    MotionVectorOffsetShaders motionVectorOffset;
    if (auto opened = OpenMotionVectorOffset(shaders, motionVectorOffset); !opened) {
        return opened;
    }

    // custom stencil 복사(51.9.5절 PP6b)는 texture view가 없는 장치만 쓴다(없으면 쓸 때 알린다).
    CustomStencilCopyShaders customStencilCopy;
    if (auto opened = OpenCustomStencilCopy(*allocator_, shaders, slots, customStencilCopy);
        !opened && opened.Error() != ErrorCode::NotFound) {
        return opened;
    }

    // 그림자 캐시 복사 PS(43.5c절 BW3a — 두 경로 엔진 타입)다.
    FullscreenPixelShader shadowCacheCopy;
    uint32 shadowCacheCopyVertex = NoShaderSetEntry;
    if (auto opened = OpenShadowCacheCopy(shaders, slots, shadowCacheCopyVertex, shadowCacheCopy);
        !opened) {
        return opened;
    }

    // 분리 반투명 합성(28.4.2절 RS5c3)이다.
    TranslucencyComposeShaders translucencyCompose;
    if (auto opened = OpenTranslucencyCompose(*allocator_, shaders, slots, translucencyCompose);
        !opened) {
        return opened;
    }

    // 반투명 holdout 초기화·합성(46.7절 HO4)이다.
    TranslucentHoldoutShaders translucentHoldout;
    if (auto opened = OpenTranslucentHoldout(*allocator_, shaders, slots, translucentHoldout);
        !opened) {
        return opened;
    }

    // MSAA resolve(31.9절 RS8b2): 요청이 2 이상이면 연다. 열리지 않으면(옛 쿠킹 — 원인은
    // OpenMsaaResolve가 Error로 남긴다) 표본 수 판정이 1과 Warning이다.
    MsaaResolveShaders msaaResolve;
    bool msaaResolveOpen = false;
    if (desc_.msaaSampleCount > 1) {
        msaaResolveOpen = OpenMsaaResolve(shaders, msaaResolve).IsOk();
    }

    // 깊이 복사 PS(물 없는 장면 깊이 32.13절 RS9d3a, Radia 앞층의 깊이 37.5r절)는 표본 수와
    // 무관하게 연다. 없으면(옛 쿠킹 — 원인은 OpenDepthCopies가 Error로 남긴다) 물 pass는 복사 pass
    // 거부(Error)로 빠지고 앞층의 반사는 없다.
    if (!msaaResolveOpen) {
        static_cast<void>(OpenDepthCopies(shaders, msaaResolve).IsOk());
    }

    // 엔진 집합 lease를 잡는다(MaterialSystem 11.6절 MDS-3 세부 — 다른 처리기가 교체한 옛 집합이
    // Close·ReplaceEngineShaders 전에 파괴되지 않게). 교체면 옛 집합 lease를 놓는다(23.10절 RS0b6).
    if (!shaders.TryAcquireLease()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (shaders_ != nullptr) {
        shaders_->ReleaseLease();
    }

    shaders_ = &shaders;
    engineEpoch_ = shaders.Epoch();
    msaaResolve_ = msaaResolve;
    msaaResolveOpen_ = msaaResolveOpen;
    msaaSamples_ = 1;
    msaaDecided_ = false;
    msaaDeferredReported_ = false;
    decalCustomDepthReported_ = false;
    forwardGBufferReadsReported_ = false;
    lightmapUnavailableReported_ = false;
    volumeLightmapUnavailableReported_ = false;
    translucentBakedUnavailableReported_ = false;
    terrainBakedUnavailableReported_ = false;
    deferredDBufferLookupReported_ = false;
    heightFog_ = Move(fog);
    volumetricFog_ = Move(volumetricFog);
    lightShafts_ = Move(lightShafts);
    volumetricFogMissingReported_ = false;
    volumetricCloud_ = Move(volumetricCloud);
    volumetricCloudMissingReported_ = false;
    heterogeneousVolumeCompose_ = Move(heterogeneousVolumeCompose);
    heterogeneousVolumeVertexEntry_ = heterogeneousVolumeVertex;
    heterogeneousVolumeComposeMissingReported_ = false;
    heterogeneousVolumeUnsupportedReported_ = false;
    heterogeneousVolumeHoldoutCompose_ = Move(heterogeneousVolumeHoldoutCompose);
    heterogeneousVolumeUpsample_ = Move(heterogeneousVolumeUpsample);
    heterogeneousVolumeAvsm_ = Move(heterogeneousVolumeAvsm);
    heterogeneousVolumeVoxelGrid_ = Move(heterogeneousVolumeVoxelGrid);
    heterogeneousVolumeVoxelGridMissingReported_ = false;
    sparseVolumeTextureShaders_ = Move(sparseVolumeTextureShaders);
    volumeLightmapShaders_ = Move(volumeLightmapShaders);
    distanceFields_.SetShaders(Move(distanceFieldShaders));
    globalDistanceFields_.SetShaders(Move(globalDistanceFieldShaders));
    distanceFieldVisualize_ = Move(distanceFieldVisualize);
    distanceFieldVisualizeReported_ = false;
    polyteVisualizeReported_ = false;
    // Deferred를 쿠킹하지 않았으면 NotFound이고 닫혀 있다.
    layeredVisualize_.Close();
    layeredVisualizeReported_ = false;
    if (auto opened = layeredVisualize_.Open(shaders);
        !opened && opened.Error() != ErrorCode::NotFound) {
        Log::Error(LogRenderer, "The layered surface visualization could not be opened: {Error}",
                   ErrorCodeName(opened.Error()));
    }

    // Polyte를 쿠킹하지 않는 backend면 NotFound이고 닫혀 있다.
    if (auto opened = polyteViews_.Open(shaders);
        !opened && opened.Error() != ErrorCode::NotFound) {
        Log::Error(LogRenderer, "Polyte shaders could not be opened: {Error}",
                   ErrorCodeName(opened.Error()));
    }

    // 픽셀 단계의 저장 이미지가 없는 형식이면 NotFound이고 닫혀 있다.
    if (auto opened = virtualTextures_.Open(shaders);
        !opened && opened.Error() != ErrorCode::NotFound) {
        Log::Error(LogRenderer, "Runtime virtual texture shaders could not be opened: {Error}",
                   ErrorCodeName(opened.Error()));
    }

    virtualTextureLimitReported_ = false;
    if (auto opened = OpenPolyteLists(shaders, slots);
        !opened && opened.Error() != ErrorCode::NotFound) {
        Log::Error(LogRenderer, "Polyte cluster list shaders could not be opened: {Error}",
                   ErrorCodeName(opened.Error()));
    }

    OpenRayScene(shaders, slots);
    radiaScenes_.SetShaders(Move(radiaSceneShaders));
    radiaSurfaces_.SetShaders(Move(radiaSurfaceShaders));
    radiaLighting_.SetShaders(Move(radiaLightingShaders));
    radiaBatchLimitReported_ = false;
    radiaCardPlacement_ = Move(radiaCardPlacement);
    radiaVisualize_ = Move(radiaVisualize);
    radiaVisualizeReported_ = false;
    radiaProbes_ = Move(radiaProbes);
    radiaReflections_ = Move(radiaReflections);
    radiaReflectionsReported_ = false;
    radiaWorldProbes_.SetShaders(Move(radiaWorldProbes));
    radiaTranslucency_ = Move(radiaTranslucency);
    radiaTranslucencyReported_ = false;
    radiaTranslucencyProbes_.SetShaders(Move(radiaTranslucencyProbes));
    radiaGatherReported_ = false;
    translucencyLightingVolume_ = Move(translucencyLightingVolume);
    translucencyLightingVolumeMissingReported_ = false;
    translucencyLightingVolumeUnsupportedReported_ = false;
    translucencyLightingVolumeVisualize_ = Move(translucencyLightingVolumeVisualize);
    translucencyLightingVolumeVisualizeMissingReported_ = false;
    translucencyLightingVolumeDebug_ = Move(translucencyLightingVolumeDebug);
    translucencyLightingVolumeDebugMissingReported_ = false;
    debugPrint_ = Move(debugPrint);
    debugPrintMissingReported_ = false;
    exposureIlluminance_ = Move(exposureIlluminance);
    exposureIlluminanceMissingReported_ = false;
    depthOfField_ = Move(depthOfField);
    depthOfFieldMissingReported_ = false;
    motionBlur_ = Move(motionBlur);
    motionBlurMissingReported_ = false;
    lens_ = Move(lens);
    lensMissingReported_ = false;
    convolutionBloom_ = Move(convolutionBloom);
    convolutionBloomMissingReported_ = false;
    lensDistortion_ = Move(lensDistortion);
    lensDistortionMissingReported_ = false;
    sparseVolumeTextureShadersMissingReported_ = false;
    heterogeneousVolumeVoxelGridDebugMissingReported_ = false;
    heterogeneousVolumeHoldoutMissingReported_ = false;
    heterogeneousVolumeUpsampleMissingReported_ = false;
    skyAtmosphere_ = Move(sky);
    skyLight_ = Move(skyLight);
    distortion_ = Move(distortion);
    roughRefraction_ = Move(roughRefraction);
    sceneColorCopy_ = Move(sceneColorCopy);
    motionVectorOffset_ = motionVectorOffset;
    customStencilCopy_ = Move(customStencilCopy);
    customStencilCopyMissingReported_ = false;
    postMaterialCopyMissingReported_ = false;
    shadowCacheCopy_ = Move(shadowCacheCopy);
    shadowCacheCopyVertex_ = shadowCacheCopyVertex;
    translucencyCompose_ = Move(translucencyCompose);
    translucentHoldout_ = Move(translucentHoldout);
    deferredLighting_ = Move(deferred);
    defaultLitLighting_ = Move(defaultLit);
    toonLighting_ = Move(toonLighting);
    toonReflection_ = Move(toonReflection);
    reflectionEnvironment_ = Move(reflection);
    screenSpaceReflections_ = Move(ssr);
    screenSpaceReflectionsOpen_ = ssrOpen;
    screenSpaceReflectionsTemporal_ = Move(ssrTemporal);
    screenSpaceReflectionsTemporalOpen_ = ssrTemporalOpen;
    deferredLightingOpen_ = deferredOpen;
    waterComposite_ = Move(waterComposite);
    waterCompositeOpen_ = waterCompositeOpen;
    waterCompositeMissingReported_ = false;
    ambientCubemapComposite_ = Move(ambientCubemapComposite);
    stationaryLightOverlap_ = Move(stationaryLightOverlap);
    volumeLightmapSamples_ = Move(volumeLightmapSamples);
    volumeLightmapSamplesMissingReported_ = false;
    ambientCubemapCompositeMissingReported_ = false;
    staticAmbientOcclusion_ = Move(staticAmbientOcclusion);
    staticAmbientOcclusionMissingReported_ = false;
    layeredGBufferResolve_ = Move(layeredGBufferResolve);
    layeredClosureLighting_ = Move(layeredClosureLighting);
    layeredClosureReflection_ = Move(layeredClosureReflection);
    layeredRoughRefraction_ = Move(layeredRoughRefraction);
    layeredGBufferResolveMissingReported_ = false;
    rectAtlas_ = Move(rectAtlas);
    rectAtlasOpen_ = rectAtlasOpen;
    rectAtlasMissingReported_ = false;
    rectAtlasGlesReported_ = false;
    voxelize_ = Move(voxelize);
    voxelizeTerrain_ = Move(voxelizeTerrain);
    voxelizeTerrainOpen_ = voxelizeTerrainOpen;
    voxelizeTerrainMissingReported_ = false;
    voxelAmbientOcclusion_ = Move(voxelAmbientOcclusion);
    voxelGather_ = Move(voxelGather);
    voxelGatherOpen_ = voxelGatherOpen;
    voxelInject_ = Move(voxelInject);
    voxelInjectOpen_ = voxelInjectOpen;
    voxelReduce_ = Move(voxelReduce);
    voxelReduceOpen_ = voxelReduceOpen;
    voxelReduceMissingReported_ = false;
    platform::AtomicStore(&voxelReduceBindFailures_, 0u);
    platform::AtomicStore(&voxelInjectBindFailures_, 0u);
    voxelMaterialMissingReported_ = false;
    voxelBatchLimitReported_ = false;
    platform::AtomicStore(&voxelGatherBindFailures_, 0u);
    voxelAmbientOcclusionOpen_ = voxelAmbientOcclusionOpen;
    voxelAmbientOcclusionMissingReported_ = false;
    voxelAmbientOcclusionPrepassReported_ = false;
    platform::AtomicStore(&voxelAmbientOcclusionBindFailures_, 0u);
    voxelizeOpen_ = voxelizeOpen;
    voxelizeMissingReported_ = false;
    voxelDeviceReported_ = false;
    voxelSettingsReported_ = false;
    voxelMeshReported_ = false;
    toonProfileAtlas_ = Move(toonProfileAtlas);
    toonProfileAtlasOpen_ = toonProfileAtlasOpen;
    toonProfileAtlasMissingReported_ = false;
    specularProfileAtlas_ = Move(specularProfileAtlas);
    specularProfileAtlasOpen_ = specularProfileAtlasOpen;
    specularProfileAtlasMissingReported_ = false;
    lightProfileAtlas_ = Move(lightProfileAtlas);
    lightProfileAtlasOpen_ = lightProfileAtlasOpen;
    lightProfileAtlasMissingReported_ = false;
    ambientOcclusion_ = Move(ambientOcclusion);
    ambientOcclusionOpen_ = ambientOcclusionOpen;
    ambientOcclusionMissingReported_ = false;
    subsurfaceRecombine_ = Move(recombine);
    subsurfaceRecombineOpen_ = recombineOpen;
    subsurfaceRecombineMissingReported_ = false;
    subsurfaceTiles_ = Move(subsurfaceTiles);
    subsurfaceTilesOpen_ = subsurfaceTilesOpen;
    subsurfaceTilesMissingReported_ = false;
    editorPick_ = Move(editorPick);
    editorPickOpen_ = editorPickOpen;
    editorPickMissingReported_ = false;
    selectionOutline_ = Move(selectionOutline);
    selectionOutlineOpen_ = selectionOutlineOpen;
    selectionOutlineMissingReported_ = false;
    platform::AtomicStore(&subsurfaceTileBindFailures_, 0u);
    subsurfaceSeparable_ = Move(subsurfaceSeparable);
    subsurfaceSeparableOpen_ = subsurfaceSeparableOpen;
    subsurfaceSeparableMissingReported_ = false;
    platform::AtomicStore(&subsurfaceSeparableBindFailures_, 0u);
    subsurfaceBurley_ = Move(subsurfaceBurley);
    subsurfaceBurleyOpen_ = subsurfaceBurleyOpen;
    subsurfaceBurleyMissingReported_ = false;
    platform::AtomicStore(&subsurfaceBurleyBindFailures_, 0u);
    platform::AtomicStore(&subsurfaceRecombineBindFailures_, 0u);
    platform::AtomicStore(&ambientOcclusionBindFailures_, 0u);
    ambientOcclusionDisabledReported_ = false;
    ambientOcclusionForwardPrepassReported_ = false;
    renderPathMissingReported_[0] = false;
    renderPathMissingReported_[1] = false;
    deferredBlendMissingReported_ = false;
    slots_ = &slots;
    depthShaders_ = Move(depth);
    velocityShaders_ = Move(velocity);
    shadowShaders_ = Move(shadow);
    // 정점을 옮기는 정점 입력마다 위치 전용 pass와 편집 Wireframe pass다(38.5절·56.4절). 엔진
    // 집합에 없으면(옛 쿠킹) 그 입력을 그릴 때 Error 한 번이다.
    for (uint32 index = 0; index < DeformedMeshInputCount; ++index) {
        const shader::VertexInputTypeId input = DeformedVertexInputOf(index).hash;
        DeformedPositionPasses& passes = deformedPositions_[index];
        passes.isOpen = OpenPass(shaders, slots, DepthPositionOnlyVertexType, DepthOnlyPixelType,
                                 shader::NoVertexInputType, passes.depth, input)
                            .IsOk() &&
                        OpenPass(shaders, slots, VelocityPositionOnlyVertexType,
                                 VelocityPositionOnlyPixelType, input, passes.velocity, input)
                            .IsOk() &&
                        OpenPass(shaders, slots, ShadowDepthPositionOnlyVertexType,
                                 ShadowDepthLinearPixelType, input, passes.shadow, input)
                            .IsOk();
        passes.isWireframeOpen = OpenPass(shaders, slots, WireframeVertexType, WireframePixelType,
                                          input, passes.wireframe, input)
                                     .IsOk();
        passes.isMissingReported = false;
    }

    // 지형 위치 전용 pass(45.2.10절 TNR1b3b1 — velocity 없음, 45.2.6)다. 없으면 지형 그리기 때
    // Error 한 번이다.
    terrainPositionOpen_ =
        OpenPass(shaders, slots, DepthPositionOnlyVertexType, DepthOnlyPixelType,
                 shader::NoVertexInputType, depthTerrainShaders_, TerrainVertexInputName.hash)
            .IsOk() &&
        OpenPass(shaders, slots, ShadowDepthPositionOnlyVertexType, ShadowDepthLinearPixelType,
                 TerrainVertexInputName.hash, shadowTerrainShaders_, TerrainVertexInputName.hash)
            .IsOk();
    terrainPositionMissingReported_ = false;
    terrainWireframeMissingReported_ = false;
    // 편집 Wireframe pass(42.5c절 RN6c)다. 엔진 집합에 없으면(옛 쿠킹) Wireframe view 때 Error
    // 한 번이다.
    wireframeOpen_ =
        OpenPass(shaders, slots, WireframeVertexType, WireframePixelType,
                 StaticMeshVertexInputName.hash, wireframeShaders_, StaticMeshVertexInputName.hash)
            .IsOk();
    wireframeTerrainOpen_ =
        OpenPass(shaders, slots, WireframeVertexType, WireframePixelType,
                 TerrainVertexInputName.hash, wireframeTerrainShaders_, TerrainVertexInputName.hash)
            .IsOk();
    wireframeMissingReported_ = false;
    // illuminance 계 stamp PS 둘(51.4.5절 PP1e4)이다. 엔진 집합에 없으면(옛 쿠킹 — GBuffer D 판은
    // GLES에 없다) 그 판이 필요한 HDR 가시화 Deferred view 때 Error 한 번이다.
    const shader::ShaderTypeName* stampTypes[] = {&IlluminanceMeterStampPixelType,
                                                  &IlluminanceMeterStampGBufferDPixelType};
    for (uint32 index = 0; index < 2; ++index) {
        auto entry = shaders.FindEntry(stampTypes[index]->hash, shader::NoVertexInputType);
        illuminanceMeterStampEntries_[index] = entry ? entry.Value() : NoShaderSetEntry;
    }

    illuminanceMeterStampMissingReported_[0] = false;
    illuminanceMeterStampMissingReported_[1] = false;
    // 편집 hit proxy·선택 깊이 pass(49.4·49.5절 SP-RN2)다. 엔진 집합에 없으면(옛 쿠킹) 편집 view
    // 때 Error 한 번이다.
    for (uint32 input = 0; input < EditorMeshInputCount; ++input) {
        const shader::VertexInputTypeId vertexInput = EditorMeshInputOf(input);
        hitProxyOpen_[input] = OpenPass(shaders, slots, HitProxyVertexType, HitProxyPixelType,
                                        vertexInput, hitProxyShaders_[input], vertexInput)
                                   .IsOk();
        editorSelectionOpen_[input] =
            OpenPass(shaders, slots, HitProxyVertexType, EditorSelectionPixelType, vertexInput,
                     editorSelectionShaders_[input], vertexInput)
                .IsOk();
        // Lightmap Density(Ignis 14.19.3절)는 개발 전용이라 Shipping과 개발 셰이더를 뺀 집합에는
        // 없다. 없는 것이 정상이므로 여기서는 알리지 않고, 보기를 청할 때 Error를 한 번 낸다.
        lightmapDensityOpen_[input] =
            shaders.FindEntry(LightmapDensityVertexType.hash, vertexInput).IsOk() &&
            shaders.FindEntry(LightmapDensityPixelType.hash, vertexInput).IsOk() &&
            OpenPass(shaders, slots, LightmapDensityVertexType, LightmapDensityPixelType,
                     vertexInput, lightmapDensityShaders_[input], vertexInput)
                .IsOk();
    }

    OpenVirtualShadows(shaders, slots);
    hitProxyMissingReported_ = false;
    hitProxyTerrainMissingReported_ = false;
    morphGatherFailureReported_ = false;
    clothDeformFailureReported_ = false;
    shadowAtlasLimitReported_ = false;
    // 늦게 만드는 파이프라인은 다음 프레임이 이 집합으로 다시 만든다(23.10절 RS0b6).
    pipelines_.Clear();
    hzb_ = HzbPipeline{};
    lightGrid_ = LightGridPipelines{};
    instanceCulling_ = InstanceCullingPipelines{};
    post_ = PostChainShaders{};
    return Result<void>::Success();
}

namespace {

// 내장 팩 텍스처에 잇는 시스템 텍스처 하나다. optional은 장치에 능력이 없어 팩에 없을 수 있는가다.
struct SystemTextureSource {
    BuiltinTexture texture;
    const char* name;
    RenderHandle RendererGpu::SystemTextureHandles::* handle;
    bool optional = false;
};

constexpr SystemTextureSource SystemTextureSources[] = {
    {BuiltinTexture::PerlinGradient2D, "PerlinGradient2D",
     &RendererGpu::SystemTextureHandles::perlinNoiseGradient},
    {BuiltinTexture::PerlinGradient3D, "PerlinGradient3D",
     &RendererGpu::SystemTextureHandles::perlinNoise3D},
    {BuiltinTexture::BlueNoise2D, "BlueNoise2D", &RendererGpu::SystemTextureHandles::blueNoise},
    {BuiltinTexture::White2D, "White2D", &RendererGpu::SystemTextureHandles::white2D},
    {BuiltinTexture::WhiteCube, "WhiteCube", &RendererGpu::SystemTextureHandles::whiteCube},
    {BuiltinTexture::Black2DArray, "Black2DArray",
     &RendererGpu::SystemTextureHandles::black2DArray},
    {BuiltinTexture::BlackCubeArray, "BlackCubeArray",
     &RendererGpu::SystemTextureHandles::blackCubeArray, true},
    {BuiltinTexture::Black3D, "Black3D", &RendererGpu::SystemTextureHandles::black3D}};

} // namespace

Result<void> RendererGpu::InstallMaterialContext(RenderHandleTable& handles,
                                                 const RendererGpuMaterialHooks& hooks) noexcept {
    if (shaders_ == nullptr || project_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 시스템 텍스처(21.13절 noise LUT, 21.13.1절 머티리얼 자리의 기본값)를 내장 팩 텍스처에 잇는다.
    // 팩이 없으면 머티리얼을 그리지 않는다(조용한 대체 없음).
    const BuiltinResources* builtin = desc_.builtinResources;
    for (const SystemTextureSource& source : SystemTextureSources) {
        RenderHandle& target = systemTextures_.*source.handle;
        if (!target.IsNull()) {
            continue;
        }

        if (builtin == nullptr || !builtin->IsReady()) {
            Log::Error(LogRenderer,
                       "Renderer material context needs the builtin resource pack for the system "
                       "textures: {Reason}",
                       builtin == nullptr ? "no pack" : "pack not ready");
            return Result<void>::Failure(builtin == nullptr ? ErrorCode::InvalidArgument
                                                            : ErrorCode::NotReady);
        }

        const graphics::TextureHandle texture = builtin->Texture(source.texture);
        if (texture.IsNull() && source.optional) {
            continue;
        }

        auto reserved = handles.Reserve(RenderResourceKind::Texture);
        if (texture.IsNull() || !reserved) {
            Log::Error(LogRenderer, "Renderer could not bind the system texture {Name}",
                       source.name);
            return Result<void>::Failure(!reserved ? reserved.Error() : ErrorCode::NotFound);
        }

        if (auto bound = handles.BindTexture(reserved.Value(), texture, &borrowedResourceSink);
            !bound) {
            return bound;
        }

        target = reserved.Value();
    }

    contextHandles_ = &handles;
    hooks_ = hooks;
    context_ = RendererMaterialContext{};
    context_.format = project_->Library().Facts();
    context_.quality = material::MaterialQualityLevel::None;
    context_.user = this;
    context_.bundleState = [](void* user, uint64 bundleId, shader::VertexInputTypeId vertexInput,
                              const material::MaterialShaderTraitsFixed& traits) noexcept {
        const RendererGpu* self = static_cast<const RendererGpu*>(user);
        return MaterialBundlePasses(*self->project_, bundleId, vertexInput, traits);
    };
    context_.polyteShaders = [](void* user, uint64 bundleId,
                                const material::MaterialShaderTraitsFixed& traits) noexcept {
        const RendererGpu* self = static_cast<const RendererGpu*>(user);
        return MaterialHasPolytePasses(*self->project_, bundleId, traits);
    };
    context_.targetDrawShaders = [](void* user, uint64 bundleId,
                                    const material::MaterialShaderTraitsFixed& traits) noexcept {
        const RendererGpu* self = static_cast<const RendererGpu*>(user);
        return MaterialHasRenderTargetDrawPasses(*self->project_, bundleId, traits);
    };
    // 묶음 공급 상태(MaterialSystem 11.6절 MDS-3 세부): 지금 Project 집합에 있는 묶음은 지금
    // 규칙(Unknown), 없는 묶음만 공급자에 묻는다.
    context_.bundleProvision = [](void* user, uint64 bundleId) noexcept {
        const RendererGpu* self = static_cast<const RendererGpu*>(user);
        if (self->hooks_.provider == nullptr || self->project_ == nullptr ||
            self->project_->ContainsBundle(bundleId)) {
            return MaterialBundleProvision::Unknown;
        }

        return self->hooks_.provider->BundleProvision(self->context_.format.FormatId(), bundleId);
    };
    provisionGeneration_ =
        hooks_.provider != nullptr ? hooks_.provider->BundleProvisionGeneration() : 0;
    context_.textureState = [](void* user, RenderTextureRef texture) noexcept {
        const RendererGpu* self = static_cast<const RendererGpu*>(user);
        auto state = self->contextHandles_->State(RenderHandle{texture.slot});
        return state ? state.Value() : RenderResourceState::Failed;
    };
    renderer_->SetMaterialContext(&context_);
    contextInstalled_ = true;
    return Result<void>::Success();
}

bool RendererGpu::HasDeferredShaders() const noexcept {
    return project_ == nullptr ||
           (project_->Library().Facts().renderPaths & shader::DeferredShaderRenderPaths) != 0;
}

Result<void> RendererGpu::ReplaceProjectShaders(PipelineCache& cache,
                                                ShaderSet* projectShaders) noexcept {
    const uint64 epoch = projectShaders != nullptr ? projectShaders->Epoch() : 0;
    if (projectShaders == project_ && epoch == projectEpoch_) {
        return Result<void>::Success();
    }

    // 옛 머티리얼 GPU 자원(머티리얼 pass·묶기 지도)은 놓을 목록으로 옮긴다(이번 프레임 그래프가
    // 아직 가리키지 않는다 — 프레임 첫머리에서 부른다).
    if (!retiringMaterials_.TryEnsureCapacity(retiringMaterials_.Size() + materials_.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (projectShaders != nullptr && !projectShaders->TryAcquireLease()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (project_ != nullptr) {
        cache.RetireSet(*project_);
        project_->ReleaseLease();
    }

    for (UniquePtr<MaterialGpu>& material : materials_) {
        if (material != nullptr) {
            RetireMaterial(Move(material));
        }
    }

    materials_.Clear();
    project_ = projectShaders;
    projectEpoch_ = epoch;
    // 정적 조명을 못 쓰는 까닭은 새 집합의 형식에 달려 있어 다시 알린다.
    lightmapUnavailableReported_ = false;
    volumeLightmapUnavailableReported_ = false;
    translucentBakedUnavailableReported_ = false;
    terrainBakedUnavailableReported_ = false;
    Log::Info(LogRenderer,
              "Renderer project shader set replaced (epoch {Epoch}, {Entries} entries)", epoch,
              static_cast<uint64>(project_ != nullptr ? project_->EntryCount() : 0));
    // 판정 문맥은 새 집합으로 다시 건다(모든 머티리얼 다시 판정). 집합이 없으면 뗀다(모든 머티리얼
    // Wait).
    if (contextInstalled_ && project_ != nullptr) {
        context_.format = project_->Library().Facts();
        renderer_->SetMaterialContext(&context_);
    } else if (contextInstalled_) {
        renderer_->SetMaterialContext(nullptr);
        contextInstalled_ = false;
    }

    return Result<void>::Success();
}

void RendererGpu::RefreshBundleProvision() noexcept {
    if (!contextInstalled_ || hooks_.provider == nullptr) {
        return;
    }

    // 공급자 묶음 상태 세대(MaterialSystem 11.6절 MDS-3 세부): 바뀌면 모든 머티리얼을 다시
    // 판정한다(revision 없이 Failed로 넘어간 묶음도 본다).
    const uint64 generation = hooks_.provider->BundleProvisionGeneration();
    if (generation != provisionGeneration_) {
        provisionGeneration_ = generation;
        renderer_->SetMaterialContext(&context_);
    }
}

void RendererGpu::RetireConstantBuffers(graphics::Device& device,
                                        Array<graphics::ConstantBufferHandle>& buffers) noexcept {
    for (const graphics::ConstantBufferHandle buffer : buffers) {
        if (!buffer.IsNull()) {
            device.Retire(buffer);
        }
    }

    buffers.Clear();
}

Result<void> RendererGpu::CreateParticleMaterialConstants(graphics::Device& device,
                                                          SceneBuffers& scene) noexcept {
    // 지난 프레임 버퍼는 마지막 사용 fence 뒤 놓인다.
    RetireConstantBuffers(device, scene.particleMaterialConstants);
    const ParticleMaterialOverrides& overrides = renderer_->Particles().MaterialOverrides();
    for (const ParticleMaterialSet& set : overrides.Sets()) {
        if (auto pushed = scene.particleMaterialConstants.TryPushBack({}); !pushed) {
            return pushed;
        }

        const Span<const float> values = overrides.Constants(set);
        if (values.IsEmpty()) {
            continue;
        }

        auto created = device.CreateConstantBuffer(
            graphics::ConstantBufferLifetime::SingleFrame,
            Span<const uint8>(reinterpret_cast<const uint8*>(values.Data()),
                              values.Size() * sizeof(float)));
        if (!created) {
            return Result<void>::Failure(created.Error());
        }

        scene.particleMaterialConstants.Last() = created.Value();
    }

    return Result<void>::Success();
}

void RendererGpu::ReleaseScene(graphics::Device& device, SceneBuffers& scene,
                               Array<RenderHandle>& retired) noexcept {
    // 그림자 캐시 항목(43.5c절 BW3a)이다.
    ReleaseShadowCache(scene, retired);
    scene.volumeLightmap.Release(retired);
    scene.lightmapTexels.Release(retired);
    scene.sceneConstants->Release(device);
    for (const CollectionConstants& collection : scene.collections) {
        if (!collection.buffer.IsNull()) {
            device.Retire(collection.buffer);
        }
    }

    scene.collections.Clear();
    for (UniquePtr<ConstantBlock>& block : scene.viewConstants) {
        block->Release(device);
    }

    for (UniquePtr<ConstantBlock>& block : scene.editorViewConstants) {
        block->Release(device);
    }

    for (UniquePtr<ConstantBlock>& block : scene.customDepthViewConstants) {
        block->Release(device);
    }

    for (UniquePtr<ConstantBlock>& block : scene.terrainGrassViewConstants) {
        block->Release(device);
    }

    for (UniquePtr<ConstantBlock>& block : scene.surfaceTraceViewConstants) {
        block->Release(device);
    }

    for (UniquePtr<ConstantBlock>& block : scene.targetDrawViewConstants) {
        block->Release(device);
    }

    for (UniquePtr<ConstantBlock>& block : scene.translucentVelocityViewConstants) {
        block->Release(device);
    }

    for (UniquePtr<ConstantBlock>& block : scene.shadowConstants) {
        block->Release(device);
    }

    for (UniquePtr<ConstantBlock>& block : scene.shadowViewConstants) {
        block->Release(device);
    }

    for (UniquePtr<ConstantBlock>& block : scene.translucentShadowConstants) {
        block->Release(device);
    }

    for (UniquePtr<ConstantBlock>& block : scene.voxelMaterialConstants) {
        block->Release(device);
    }

    for (UniquePtr<ConstantBlock>& block : scene.radiaViewConstants) {
        block->Release(device);
    }

    for (UniquePtr<ConstantBlock>& block : scene.virtualTextureViewConstants) {
        block->Release(device);
    }

    for (UniquePtr<ConstantBlock>& block : scene.virtualTexturePassConstants) {
        block->Release(device);
    }

    for (UniquePtr<ConstantBlock>& block : scene.postMaterialConstants) {
        block->Release(device);
    }

    RetireConstantBuffers(device, scene.postMaterialOverrides);

    RetireConstantBuffers(device, scene.particleMaterialConstants);

    for (UniquePtr<ConstantBlock>& block : scene.fogConstants) {
        block->Release(device);
    }

    for (UniquePtr<ConstantBlock>& block : scene.skyAtmosphereConstants) {
        block->Release(device);
    }

    for (UniquePtr<ConstantBlock>& block : scene.forwardSsrConstants) {
        block->Release(device);
    }

    for (UniquePtr<ConstantBlock>& block : scene.captureSkyLightConstants) {
        block->Release(device);
    }

    for (UniquePtr<ConstantBlock>& block : scene.dynamicGiSkyLightConstants) {
        block->Release(device);
    }

    for (UniquePtr<ConstantBlock>& block : scene.translucencyVolumeMarkViewConstants) {
        block->Release(device);
    }

    for (UniquePtr<ConstantBlock>& block : scene.translucencyVolumeMarkConstants) {
        block->Release(device);
    }

    // sky light 상수 블록(30.2절 RS7a2)이다.
    ConstantBlock* skyBlocks[] = {scene.skyLightConstants.Get(), scene.skyCaptureView.Get(),
                                  scene.skyCaptureAtmosphere.Get(), scene.skyCaptureFog.Get()};
    for (ConstantBlock* block : skyBlocks) {
        if (block != nullptr) {
            block->Release(device);
        }
    }

    scene.polyteSections.Release(retired, PolyteSectionsLabel);
    scene.instanceGroups.Release(retired, InstanceDataLabel);
    scene.instanceCustom.Release(retired, InstanceDataLabel);
    HandBackResource(scene.nextInstanceData, retired, InstanceDataLabel);
    for (RenderHandle& replaced : scene.replacedInstanceData) {
        HandBackResource(replaced, retired, InstanceDataLabel);
    }

    scene.replacedInstanceData.Clear();
    if (auto pushed = retired.TryPushBack(scene.instanceData); !pushed) {
        Log::Error(LogRenderer,
                   "GPU Scene buffer handle {Index} could not be handed back for retire: {Error}",
                   scene.instanceData.slot.index, ErrorCodeName(pushed.Error()));
    }

    for (const HzbEntry& entry : scene.latestHzb) {
        const RenderHandle pair[] = {entry.handles.furthest, entry.handles.closest};
        for (const RenderHandle handle : pair) {
            if (auto pushed = retired.TryPushBack(handle); !pushed) {
                Log::Error(LogRenderer,
                           "HZB handle {Index} could not be handed back for retire: {Error}",
                           handle.slot.index, ErrorCodeName(pushed.Error()));
            }
        }
    }

    scene.latestHzb.Clear();
    scene.previousHzb.Clear();
    for (const ExposureEntry& entry : scene.latestExposure) {
        if (auto pushed = retired.TryPushBack(entry.handle); !pushed) {
            Log::Error(LogRenderer,
                       "Exposure handle {Index} could not be handed back for retire: {Error}",
                       entry.handle.slot.index, ErrorCodeName(pushed.Error()));
        }
    }

    scene.latestExposure.Clear();
    scene.previousExposure.Clear();
    scene.temporalExposure.Clear();
    for (const ExposureEntry& entry : scene.latestExposureReadback) {
        if (auto pushed = retired.TryPushBack(entry.handle); !pushed) {
            Log::Error(LogRenderer,
                       "Exposure readback handle {Index} could not be handed back for retire: "
                       "{Error}",
                       entry.handle.slot.index, ErrorCodeName(pushed.Error()));
        }
    }

    scene.latestExposureReadback.Clear();
    for (ExposureReadbackState& state : scene.exposureReadbacks) {
        while (state.ring.pending > 0) {
            device.ReleaseReadback(state.ring.Oldest());
            state.ring.PopOldest();
        }
    }

    scene.exposureReadbacks.Clear();
    ReleaseLightGridFeedback(device, scene, retired);
    ReleaseRadiaFeedback(device, scene, retired);
    for (const TemporalHistoryEntry& entry : scene.latestTemporal) {
        if (auto pushed = retired.TryPushBack(entry.handle); !pushed) {
            Log::Error(LogRenderer,
                       "Temporal history handle {Index} could not be handed back for retire: "
                       "{Error}",
                       entry.handle.slot.index, ErrorCodeName(pushed.Error()));
        }
    }

    scene.latestTemporal.Clear();
    scene.previousTemporal.Clear();
    for (const TemporalHistoryEntry& entry : scene.latestSsrInput) {
        if (auto pushed = retired.TryPushBack(entry.handle); !pushed) {
            Log::Error(LogRenderer,
                       "Screen space reflection input handle {Index} could not be handed back for "
                       "retire: {Error}",
                       entry.handle.slot.index, ErrorCodeName(pushed.Error()));
        }
    }

    scene.latestSsrInput.Clear();
    scene.previousSsrInput.Clear();
    // 장면의 모든 view가 사라진다 — 어댑터 history도 놓는다(50.5절 UP1 6).
    scene.temporalUpscalerViews.BeginFrame();
    if (auto ended = scene.temporalUpscalerViews.EndFrame(temporalUpscalerRetired_); !ended) {
        Log::Error(LogRenderer,
                   "Temporal upscaler views of a removed scene could not be listed for release: "
                   "{Error}",
                   ErrorCodeName(ended.Error()));
    }

    for (const TemporalUpscalerViewRetire& gone : temporalUpscalerRetired_) {
        RetireTemporalUpscalerView(scene.scene, gone.view, gone.method);
    }

    temporalUpscalerRetired_.Clear();
    TakeTemporalUpscalerHandles(retired);
    for (const GtaoHistoryEntry& entry : scene.latestGtaoHistory) {
        if (auto pushed = retired.TryPushBack(entry.handle); !pushed) {
            Log::Error(LogRenderer,
                       "GTAO history handle {Index} could not be handed back for retire: {Error}",
                       entry.handle.slot.index, ErrorCodeName(pushed.Error()));
        }
    }

    scene.latestGtaoHistory.Clear();
    scene.previousGtaoHistory.Clear();
    scene.radiaGather.Release(retired);
    scene.rayShadowHistory.Release(retired);
    scene.pathTracingHistory.Release(retired);
    for (const ScreenSpaceReflectionHistoryEntry& entry : scene.latestSsrHistory) {
        if (auto pushed = retired.TryPushBack(entry.handle); !pushed) {
            Log::Error(LogRenderer,
                       "SSR history handle {Index} could not be handed back for retire: {Error}",
                       entry.handle.slot.index, ErrorCodeName(pushed.Error()));
        }
    }

    scene.latestSsrHistory.Clear();
    scene.previousSsrHistory.Clear();
    for (const DepthOfFieldHistoryEntry& entry : scene.latestDepthOfFieldHistory) {
        for (const RenderHandle handle : {entry.color, entry.coc}) {
            if (handle.IsNull()) {
                continue;
            }

            if (auto pushed = retired.TryPushBack(handle); !pushed) {
                Log::Error(LogRenderer,
                           "Depth of field history handle {Index} could not be handed back for "
                           "retire: {Error}",
                           handle.slot.index, ErrorCodeName(pushed.Error()));
            }
        }
    }

    scene.latestDepthOfFieldHistory.Clear();
    scene.previousDepthOfFieldHistory.Clear();
    for (const ReprojectionColorEntry& entry : scene.latestReprojectionColor) {
        if (auto pushed = retired.TryPushBack(entry.handle); !pushed) {
            Log::Error(LogRenderer,
                       "Reprojection color handle {Index} could not be handed back for retire: "
                       "{Error}",
                       entry.handle.slot.index, ErrorCodeName(pushed.Error()));
        }
    }

    scene.latestReprojectionColor.Clear();
    scene.previousReprojectionColor.Clear();
    for (const BloomKernelEntry& entry : scene.bloomKernels) {
        const RenderHandle handles[BloomKernelTextureCount] = {entry.spectrum, entry.centerEnergy,
                                                               entry.scatterEnergy};
        for (const RenderHandle handle : handles) {
            if (auto pushed = retired.TryPushBack(handle); !pushed) {
                Log::Error(LogRenderer,
                           "Bloom kernel handle {Index} could not be handed back for retire: "
                           "{Error}",
                           handle.slot.index, ErrorCodeName(pushed.Error()));
            }
        }
    }

    scene.bloomKernels.Clear();
    if (!scene.smaaArea.IsNull()) {
        if (auto pushed = retired.TryPushBack(scene.smaaArea); !pushed) {
            Log::Error(LogRenderer,
                       "SMAA area table handle {Index} could not be handed back for retire: "
                       "{Error}",
                       scene.smaaArea.slot.index, ErrorCodeName(pushed.Error()));
        }

        scene.smaaArea = RenderHandle{};
        scene.smaaAreaTexture = GraphTexture{};
    }

    for (const SubsurfaceHistoryEntry& entry : scene.latestSubsurfaceHistory) {
        if (auto pushed = retired.TryPushBack(entry.handle); !pushed) {
            Log::Error(LogRenderer,
                       "Subsurface history handle {Index} could not be handed back for retire: "
                       "{Error}",
                       entry.handle.slot.index, ErrorCodeName(pushed.Error()));
        }
    }

    scene.latestSubsurfaceHistory.Clear();
    scene.previousSubsurfaceHistory.Clear();
    for (const VolumetricFogHistoryEntry& entry : scene.latestVolumetricFog) {
        const RenderHandle fogHandles[] = {entry.scattering, entry.conservativeDepth};
        for (const RenderHandle handle : fogHandles) {
            if (handle.IsNull()) {
                continue;
            }

            if (auto pushed = retired.TryPushBack(handle); !pushed) {
                Log::Error(LogRenderer,
                           "Volumetric fog history handle {Index} could not be handed back for "
                           "retire: {Error}",
                           handle.slot.index, ErrorCodeName(pushed.Error()));
            }
        }
    }

    scene.latestVolumetricFog.Clear();
    scene.previousVolumetricFog.Clear();
    for (const TranslucencyLightingVolumeHistoryEntry& entry :
         scene.latestTranslucencyLightingVolume) {
        for (uint32 cascade = 0; cascade < TranslucencyLightingVolumeCascadeCount; ++cascade) {
            const RenderHandle volumeHandles[] = {entry.ambient[cascade],
                                                  entry.directional[cascade], entry.marks[cascade]};
            for (const RenderHandle handle : volumeHandles) {
                if (handle.IsNull()) {
                    continue;
                }

                if (auto pushed = retired.TryPushBack(handle); !pushed) {
                    Log::Error(LogRenderer,
                               "Translucency lighting volume history handle {Index} could not be "
                               "handed back for retire: {Error}",
                               handle.slot.index, ErrorCodeName(pushed.Error()));
                }
            }
        }
    }

    scene.latestTranslucencyLightingVolume.Clear();
    scene.previousTranslucencyLightingVolume.Clear();
    for (const LightShaftHistoryEntry& entry : scene.latestLightShaft) {
        if (auto pushed = retired.TryPushBack(entry.handle); !pushed) {
            Log::Error(LogRenderer,
                       "Light shaft history handle {Index} could not be handed back for retire: "
                       "{Error}",
                       entry.handle.slot.index, ErrorCodeName(pushed.Error()));
        }
    }

    scene.latestLightShaft.Clear();
    scene.previousLightShaft.Clear();
    for (const RoughRefractionHistoryEntry& entry : scene.latestRoughRefraction) {
        if (auto pushed = retired.TryPushBack(entry.handle); !pushed) {
            Log::Error(LogRenderer,
                       "Rough refraction history handle {Index} could not be handed back for "
                       "retire: {Error}",
                       entry.handle.slot.index, ErrorCodeName(pushed.Error()));
        }
    }

    scene.latestRoughRefraction.Clear();
    scene.previousRoughRefraction.Clear();
    for (const VolumetricCloudHistoryEntry& entry : scene.latestVolumetricCloud) {
        // closest 색(44.5g절 VC8c)은 min/max 갈래만 있다.
        const RenderHandle cloudHandles[] = {entry.color, entry.depth, entry.secondary};
        for (const RenderHandle handle : cloudHandles) {
            if (handle.IsNull()) {
                continue;
            }

            if (auto pushed = retired.TryPushBack(handle); !pushed) {
                Log::Error(LogRenderer,
                           "Volumetric cloud history handle {Index} could not be handed back for "
                           "retire: {Error}",
                           handle.slot.index, ErrorCodeName(pushed.Error()));
            }
        }
    }

    scene.latestVolumetricCloud.Clear();
    scene.previousVolumetricCloud.Clear();
    for (const VolumetricCloudShadowEntry& entry : scene.latestVolumetricCloudShadow) {
        // 필터가 없으면 최종 맵이 추적 결과다(handle 하나).
        const RenderHandle shadowHandles[] = {entry.traced, entry.map};
        const usize shadowCount = entry.map == entry.traced ? 1 : 2;
        for (usize index = 0; index < shadowCount; ++index) {
            const RenderHandle handle = shadowHandles[index];
            if (auto pushed = retired.TryPushBack(handle); !pushed) {
                Log::Error(LogRenderer,
                           "Volumetric cloud shadow map handle {Index} could not be handed back "
                           "for retire: {Error}",
                           handle.slot.index, ErrorCodeName(pushed.Error()));
            }
        }
    }

    scene.latestVolumetricCloudShadow.Clear();
    // 실시간 capture 구름 시험 export(44.5f절 VC6d2)다.
    RenderHandle* skyCloudExports[] = {&scene.latestSkyCloudAerialPerspective,
                                       &scene.latestSkyCloudTraceColor,
                                       &scene.latestSkyCloudTraceDepth};
    for (RenderHandle* exported : skyCloudExports) {
        if (exported->IsNull()) {
            continue;
        }

        if (auto pushed = retired.TryPushBack(*exported); !pushed) {
            Log::Error(LogRenderer,
                       "Sky light capture cloud export handle {Index} could not be handed back "
                       "for retire: {Error}",
                       exported->slot.index, ErrorCodeName(pushed.Error()));
        }

        *exported = RenderHandle{};
    }

    // sky light capture 결과(30.2절 RS7a2)와 시간 분할 cube(43.5e절 BW4)다.
    // 반사 capture face 장면 색 export(44.5f절 VC6c2 — 시험 readback)다.
    if (!scene.latestReflectionCaptureFaces.IsNull()) {
        if (auto pushed = retired.TryPushBack(scene.latestReflectionCaptureFaces); !pushed) {
            Log::Error(LogRenderer,
                       "Reflection capture face handle {Index} could not be handed back for "
                       "retire: {Error}",
                       scene.latestReflectionCaptureFaces.slot.index,
                       ErrorCodeName(pushed.Error()));
        }

        scene.latestReflectionCaptureFaces = RenderHandle{};
    }

    if (!scene.latestSkyLightCaptureFaces.IsNull()) {
        if (auto pushed = retired.TryPushBack(scene.latestSkyLightCaptureFaces); !pushed) {
            Log::Error(LogRenderer,
                       "Sky light capture face handle {Index} could not be handed back for "
                       "retire: {Error}",
                       scene.latestSkyLightCaptureFaces.slot.index, ErrorCodeName(pushed.Error()));
        }

        scene.latestSkyLightCaptureFaces = RenderHandle{};
    }

    const RenderHandle skyHandles[] = {scene.skyCube, scene.skyIrradiance, scene.skyCaptureCube,
                                       scene.skyWorkCube};
    for (const RenderHandle handle : skyHandles) {
        if (handle.IsNull()) {
            continue;
        }

        if (auto pushed = retired.TryPushBack(handle); !pushed) {
            Log::Error(LogRenderer,
                       "Sky light handle {Index} could not be handed back for retire: {Error}",
                       handle.slot.index, ErrorCodeName(pushed.Error()));
        }
    }

    scene.skyCube = RenderHandle{};
    scene.skyIrradiance = RenderHandle{};
    scene.skyCubeSize = 0;
    scene.skyCaptureCube = RenderHandle{};
    scene.skyWorkCube = RenderHandle{};
    scene.skyTimeSlice = SkyLightTimeSliceState{};
    // subsurface profile atlas(32.6.10절 RS9b1b2b)다.
    if (!scene.subsurfaceAtlas.IsNull()) {
        if (auto pushed = retired.TryPushBack(scene.subsurfaceAtlas); !pushed) {
            Log::Error(LogRenderer,
                       "Subsurface profile atlas handle {Index} could not be handed back for "
                       "retire: {Error}",
                       scene.subsurfaceAtlas.slot.index, ErrorCodeName(pushed.Error()));
        }
    }

    scene.subsurfaceAtlas = RenderHandle{};
    scene.subsurfaceAtlasHeight = 0;
    scene.subsurfaceAtlasRevision = 0;
    // toon profile atlas(ToonShading 5절)다.
    if (!scene.toonProfileAtlas.IsNull()) {
        if (auto pushed = retired.TryPushBack(scene.toonProfileAtlas); !pushed) {
            Log::Error(LogRenderer,
                       "Toon profile atlas handle {Index} could not be handed back for retire: "
                       "{Error}",
                       scene.toonProfileAtlas.slot.index, ErrorCodeName(pushed.Error()));
        }
    }

    scene.toonProfileAtlas = RenderHandle{};
    scene.toonProfileAtlasLayout.Clear();
    // specular profile atlas(LayeredSurface 12.3절)다.
    if (!scene.specularProfileAtlas.IsNull()) {
        if (auto pushed = retired.TryPushBack(scene.specularProfileAtlas); !pushed) {
            Log::Error(LogRenderer,
                       "Specular profile atlas handle {Index} could not be handed back for "
                       "retire: {Error}",
                       scene.specularProfileAtlas.slot.index, ErrorCodeName(pushed.Error()));
        }
    }

    scene.specularProfileAtlas = RenderHandle{};
    scene.specularProfileAtlasLayout.Clear();
    // rect light source texture atlas(32.14.5절 RS9e2c)다.
    if (!scene.rectLightAtlas.IsNull()) {
        if (auto pushed = retired.TryPushBack(scene.rectLightAtlas); !pushed) {
            Log::Error(LogRenderer,
                       "Rect light atlas handle {Index} could not be handed back for retire: "
                       "{Error}",
                       scene.rectLightAtlas.slot.index, ErrorCodeName(pushed.Error()));
        }
    }

    scene.rectLightAtlas = RenderHandle{};
    scene.rectLightAtlasLayout.slots.Clear();
    // VoxelConeTracing view 상태(36.5절 VC2b)다.
    ReleaseVoxelViews(scene, retired);
    scene.rectLightAtlasLayout.resolution = 0;
    // 광원 profile atlas(32.14.6절 RS9e3)다.
    if (!scene.lightProfileAtlas.IsNull()) {
        if (auto pushed = retired.TryPushBack(scene.lightProfileAtlas); !pushed) {
            Log::Error(LogRenderer,
                       "Light profile atlas handle {Index} could not be handed back for retire: "
                       "{Error}",
                       scene.lightProfileAtlas.slot.index, ErrorCodeName(pushed.Error()));
        }
    }

    scene.lightProfileAtlas = RenderHandle{};
    scene.lightProfileAtlasLayout.sources.Clear();
    scene.lightProfileAtlasLayout.resolution = 0;
    scene.lightProfileAtlasLayout.lightFunctions = 0;
    scene.lightProfileAtlasRenderTarget = false;
    // 반사 capture cube array(30.3절 RS7b2)다.
    if (!scene.reflectionArray.IsNull()) {
        if (auto pushed = retired.TryPushBack(scene.reflectionArray); !pushed) {
            Log::Error(LogRenderer,
                       "Reflection capture handle {Index} could not be handed back for retire: "
                       "{Error}",
                       scene.reflectionArray.slot.index, ErrorCodeName(pushed.Error()));
        }
    }

    if (!scene.reflectionBrightness.IsNull()) {
        if (auto pushed = retired.TryPushBack(scene.reflectionBrightness); !pushed) {
            Log::Error(LogRenderer,
                       "Reflection brightness handle {Index} could not be handed back for retire: "
                       "{Error}",
                       scene.reflectionBrightness.slot.index, ErrorCodeName(pushed.Error()));
        }
    }

    scene.reflectionArray = RenderHandle{};
    scene.reflectionBrightness = RenderHandle{};
    scene.reflectionArrayCubes = 0;
    scene.reflectionArraySize = 0;
}

RendererGpu::ReflectionCaptureHandles
RendererGpu::LatestReflectionCaptures(RenderSceneId scene) const noexcept {
    ReflectionCaptureHandles out;
    if (const SceneBuffers* buffers = FindScene(scene)) {
        out.cubeArray = buffers->reflectionArray;
        out.cubes = buffers->reflectionArrayCubes;
        out.size = buffers->reflectionArraySize;
        out.brightness = buffers->reflectionBrightness;
        out.faces = buffers->latestReflectionCaptureFaces;
        out.facesSlot = buffers->latestReflectionCaptureFacesSlot;
    }

    return out;
}

Result<void> RendererGpu::PrepareReflectionCaptureArray(RenderHandleTable& handles,
                                                        RenderGraph& graph, SceneBuffers& buffers,
                                                        ReflectionArrayFrame& out) noexcept {
    const ReflectionCaptureFrame& frame = renderer_->ReflectionCaptures();
    const uint32 size = frame.resolution;
    const uint32 required = frame.slotCount;
    bool usable = false;
    if (!buffers.reflectionArray.IsNull()) {
        auto state = handles.State(buffers.reflectionArray);
        auto brightnessState = handles.State(buffers.reflectionBrightness);
        usable = state && state.Value() == RenderResourceState::Ready && brightnessState &&
                 brightnessState.Value() == RenderResourceState::Ready &&
                 buffers.reflectionArraySize == size;
        if (!usable) {
            Log::Warning(
                LogRenderer,
                "Reflection capture array handle {Index} is not usable (state {State}, size "
                "{Size} for {Wanted}); a new array is made",
                buffers.reflectionArray.slot.index,
                state ? static_cast<uint32>(state.Value()) : 0xFFu, buffers.reflectionArraySize,
                size);
        }
    }

    if (usable) {
        auto imported = graph.ImportTexture(
            buffers.reflectionArray, "ReflectionCaptureArray",
            ReflectionCaptureArrayImportOptions(size, buffers.reflectionArrayCubes));
        if (!imported) {
            return Result<void>::Failure(imported.Error());
        }

        auto brightness = graph.ImportBuffer(buffers.reflectionBrightness, "ReflectionBrightness");
        if (!brightness) {
            return Result<void>::Failure(brightness.Error());
        }

        if (buffers.reflectionArrayCubes >= required) {
            out.array = imported.Value();
            out.brightness = brightness.Value();
            out.cubes = buffers.reflectionArrayCubes;
            return Result<void>::Success();
        }

        out.previous = imported.Value();
        out.previousBrightness = brightness.Value();
        out.previousCubes = buffers.reflectionArrayCubes;
        out.copyPending = true;
    }

    // capture가 없으면 배열을 만들지 않는다(셰이딩 묶음은 RS7b3).
    if (required == 0) {
        return Result<void>::Success();
    }

    // 키운다(UE 1.5^k 여유 — ReflectionEnvironmentCapture.cpp:1668)다.
    uint32 cubes = usable ? buffers.reflectionArrayCubes : required;
    while (cubes < required) {
        cubes += (cubes + 1) / 2;
    }

    auto created =
        graph.CreateTexture(ReflectionCaptureArrayDesc(size, cubes), "ReflectionCaptureArray");
    if (!created) {
        return Result<void>::Failure(created.Error());
    }

    auto brightness = CreateReflectionBrightnessBuffer(graph, cubes);
    if (!brightness) {
        return Result<void>::Failure(brightness.Error());
    }

    out.array = created.Value();
    out.brightness = brightness.Value();
    out.cubes = cubes;
    out.created = true;
    out.clearPending = true;
    return Result<void>::Success();
}

Result<void> RendererGpu::CopyReflectionCaptureArray(RenderGraph& graph, PipelineCache& cache,
                                                     const SharedConstantBindings& bindings,
                                                     ReflectionArrayFrame& array) noexcept {
    // 복사하지 않는 slot(옛 cube 수부터 — 1.5^k로 키운 여유 포함)을 먼저 지운다. 이번 프레임
    // capture가 뒤에 덮어쓴다(그래프 pass 순서). 지우지 않으면 셰이딩 pass가 만들어지지 않은 층을
    // 읽는다.
    if (array.clearPending) {
        const uint32 first = array.copyPending ? array.previousCubes : 0u;
        for (uint32 slot = first; slot < array.cubes; ++slot) {
            // 이번 프레임 job의 slot도 지운다: capture가 실패하면(머티리얼 pass 없음·cubemap 준비
            // 안 됨) 그 slot을 쓰는 pass가 없어 export·셰이딩이 만들어지지 않은 층을 읽는다(리뷰
            // 제안을 시험이 막음 — light grid 시험).
            if (auto cleared = AddReflectionCaptureClearPasses(
                    graph, cache, *shaders_, skyLight_, bindings,
                    renderer_->ReflectionCaptures().resolution, array.array, slot);
                !cleared) {
                return cleared;
            }
        }

        array.clearPending = false;
        array.written = true;
    }

    if (!array.copyPending) {
        return Result<void>::Success();
    }

    if (auto copied = AddReflectionCaptureArrayCopyPasses(
            graph, cache, *shaders_, skyLight_, bindings, array.previous, array.array,
            array.previousCubes, renderer_->ReflectionCaptures().resolution);
        !copied) {
        return copied;
    }

    if (auto copied = AddReflectionBrightnessCopyPass(graph, array.previousBrightness,
                                                      array.brightness, array.previousCubes);
        !copied) {
        return copied;
    }

    array.copyPending = false;
    array.written = true;
    return Result<void>::Success();
}

Result<void> RendererGpu::AddSpecifiedReflectionCaptures(const graphics::Device& device,
                                                         RenderHandleTable& handles,
                                                         RenderGraph& graph, PipelineCache& cache,
                                                         RenderSceneId scene,
                                                         ReflectionArrayFrame& array) noexcept {
    const ReflectionCaptureFrame& frame = renderer_->ReflectionCaptures();
    if (array.array.IsNull()) {
        return Result<void>::Success();
    }

    // 복사·축소·필터는 공유 상수를 읽지 않는다(빈 묶음).
    const SharedConstantBindings bindings(*slots_);
    for (const ReflectionCaptureFrameJob& job : frame.jobs) {
        if (!job.specified) {
            continue;
        }

        GraphTexture source{};
        if (!(job.cubemap == captureCubemapRejected_)) {
            auto state = handles.State(RenderHandle{job.cubemap.slot});
            if (!state || state.Value() != RenderResourceState::Ready) {
                // 게임 lane은 Ready만 보낸다(계약 밖) — 다음 프레임에 다시 찍는다.
                if (!(captureCubemapReported_ == job.cubemap)) {
                    captureCubemapReported_ = job.cubemap;
                    Log::Warning(LogRenderer,
                                 "A specified reflection capture cubemap is not a ready texture; "
                                 "the capture contributes nothing and is retried next frame");
                }

                renderer_->RetryReflectionCapture(scene, job.row,
                                                  ReflectionCaptureRetry::CubemapNotReady);
            } else if (auto imported = ImportSkyLightSpecifiedCubemap(device, handles, graph,
                                                                      job.cubemap, job.cubemapMips);
                       imported) {
                source = imported.Value();
            } else {
                // 면의 수가 장치 텍스처와 다르다(import가 Error를 남겼다) — 이 cube는 다시 찍지
                // 않는다.
                captureCubemapRejected_ = job.cubemap;
            }
        }

        if (source.IsNull()) {
            // 계획이 이 행을 찍힌 것으로 셌으므로 이번 프레임 셰이딩이 slot을 읽는다 — 검고
            // 투명하게 지워 기여하지 않게 한다(초기화 안 된 값·같은 slot을 쓰던 옛 capture를 읽지
            // 않게).
            if (auto cleared =
                    AddReflectionCaptureClearPasses(graph, cache, *shaders_, skyLight_, bindings,
                                                    frame.resolution, array.array, job.slot);
                !cleared) {
                return cleared;
            }

            if (auto cleared = AddReflectionBrightnessClearPass(graph, array.brightness, job.slot);
                !cleared) {
                return cleared;
            }

            array.written = true;
            continue;
        }

        if (auto added = AddReflectionCaptureCubemapPasses(
                graph, cache, *shaders_, skyLight_, bindings, source,
                static_cast<float>(job.sourceCubemapAngle), frame.resolution, array.array,
                array.brightness, job.slot);
            !added) {
            return added;
        }

        if (captureCubemapReported_ == job.cubemap) {
            captureCubemapReported_ = RenderTextureRef{};
        }

        array.written = true;
    }

    return Result<void>::Success();
}

Result<void> RendererGpu::AddReflectionCaptureFace(RenderGraph& graph, PipelineCache& cache,
                                                   const SharedConstantBindings& bindings,
                                                   const RenderViewResult& view,
                                                   GraphTexture sceneColor, GraphTexture sceneDepth,
                                                   ReflectionArrayFrame& array,
                                                   GraphTexture& scratch, SceneBuffers& buffers,
                                                   Array<RenderHandle>& retired) noexcept {
    const ReflectionCaptureFrame& frame = renderer_->ReflectionCaptures();
    if (sceneColor.IsNull()) {
        if (!captureWithoutMaterialsReported_) {
            captureWithoutMaterialsReported_ = true;
            Log::Error(LogRenderer, "Reflection captures cannot be rendered without the material "
                                    "passes (no project shader set); their cubes stay empty");
        }

        return Result<void>::Success();
    }

    if (auto copied = CopyReflectionCaptureArray(graph, cache, bindings, array); !copied) {
        return copied;
    }

    if (view.captureFace == 0 || scratch.IsNull()) {
        auto created = CreateReflectionCaptureScratch(graph, frame.resolution);
        if (!created) {
            return Result<void>::Failure(created.Error());
        }

        scratch = created.Value();
        array.brightnessScratch = GraphTexture{};
        // 평균 밝기는 하늘을 빼기 전의 색으로 잰다(30.6.8절 RS7e3 — UE는 알파를 곱하기 전에 잰다).
        // 하늘을 빼는 capture는 하늘까지 담은 cube를 따로 만든다.
        if (frame.skyLightPresent) {
            auto brightnessScratch = CreateReflectionCaptureScratch(graph, frame.resolution);
            if (!brightnessScratch) {
                return Result<void>::Failure(brightnessScratch.Error());
            }

            array.brightnessScratch = brightnessScratch.Value();
        }
    }

    ReflectionCaptureFaceInputs inputs;
    inputs.bindings = &bindings;
    inputs.sceneColor = sceneColor;
    inputs.sceneDepth = sceneDepth;
    inputs.scratch = scratch;
    inputs.face = view.captureFace;
    inputs.size = frame.resolution;
    SetReflectionCaptureDepth(view.view.viewToClip, inputs);
    inputs.skyLightPresent = frame.skyLightPresent;
    inputs.skyDistanceThreshold = static_cast<float>(frame.skyDistanceThreshold);
    if (auto added = AddReflectionCaptureFacePass(graph, cache, *shaders_, skyLight_, inputs);
        !added) {
        return added;
    }

    const bool separateBrightness = !array.brightnessScratch.IsNull();
    if (separateBrightness) {
        inputs.scratch = array.brightnessScratch;
        inputs.skyLightPresent = false;
        if (auto added = AddReflectionCaptureFacePass(graph, cache, *shaders_, skyLight_, inputs);
            !added) {
            return added;
        }
    }

    if (view.captureFace + 1 < ReflectionCaptureFaceCount) {
        return Result<void>::Success();
    }

    // 마지막 face다: bilinear 축소(UE CreateCubeMips) 뒤 trilinear 필터(UE FilterCubeMap)를 slot
    // 층에 쓴다.
    if (auto downsampled =
            AddSkyCubeDownsamplePasses(graph, cache, *shaders_, skyLight_, bindings, scratch,
                                       frame.resolution, graphics::Filter::Bilinear);
        !downsampled) {
        return downsampled;
    }

    if (separateBrightness) {
        if (auto downsampled = AddSkyCubeDownsamplePasses(
                graph, cache, *shaders_, skyLight_, bindings, array.brightnessScratch,
                frame.resolution, graphics::Filter::Bilinear);
            !downsampled) {
            return downsampled;
        }
    }

    if (auto measured = AddReflectionCaptureBrightnessPass(
            graph, cache, *shaders_, skyLight_, bindings,
            separateBrightness ? array.brightnessScratch : scratch, frame.resolution,
            array.brightness, frame.jobs[view.captureJob].slot);
        !measured) {
        return measured;
    }

    array.written = true;
    if (auto filtered = AddReflectionCaptureFilterPasses(
            graph, cache, *shaders_, skyLight_, bindings, scratch, frame.resolution, array.array,
            frame.jobs[view.captureJob].slot);
        !filtered) {
        return filtered;
    }

    // face 장면 색 cube(mip 0은 필터 전 face 값 — 축소는 mip 1부터 쓴다)를 시험 readback으로
    // export한다(44.5f절 VC6c2 — 시험 호스트가 exportCaptureFaces를 켤 때만, 개정 453). 같은
    // 프레임 앞 job의 export는 retired로 넘긴다.
    if (!desc_.exportCaptureFaces) {
        return Result<void>::Success();
    }

    if (auto reserved = retired.TryReserve(retired.Size() + 1); !reserved) {
        return reserved;
    }

    auto exported = graph.ExportTexture(scratch);
    if (!exported) {
        return Result<void>::Failure(exported.Error());
    }

    if (!buffers.latestReflectionCaptureFaces.IsNull()) {
        (void)retired.TryPushBack(buffers.latestReflectionCaptureFaces);
    }

    buffers.latestReflectionCaptureFaces = exported.Value();
    buffers.latestReflectionCaptureFacesSlot = frame.jobs[view.captureJob].slot;
    return Result<void>::Success();
}

Result<void> RendererGpu::AddSkyLightCaptureFace(
    RenderGraph& graph, PipelineCache& cache, const SharedConstantBindings& bindings,
    const RenderViewResult& view, GraphTexture sceneColor, GraphTexture sceneDepth,
    SceneBuffers& buffers, Array<RenderHandle>& retired, SkyLightGraphResources& sky) noexcept {
    if (sky.sceneCapture.IsNull()) {
        // 이번 프레임에 찍지 않는다(장면 색이 없는 렌더러 — Error는 그때 남겼다).
        return Result<void>::Success();
    }

    if (sceneColor.IsNull()) {
        if (!skySceneCaptureUnrenderable_) {
            skySceneCaptureUnrenderable_ = true;
            Log::Error(LogRenderer,
                       "The sky light scene capture cannot be rendered without the material "
                       "passes (no project shader set or no cooked Forward+ path); the sky light "
                       "does not light the scene");
        }

        sky.sceneCapture = GraphTexture{};
        return Result<void>::Success();
    }

    const SkyLightFrame& frame = renderer_->SkyLight();
    ReflectionCaptureFaceInputs inputs;
    inputs.bindings = &bindings;
    inputs.sceneColor = sceneColor;
    inputs.sceneDepth = sceneDepth;
    inputs.scratch = sky.sceneCapture;
    inputs.face = view.captureFace;
    inputs.size = frame.resolution;
    SetReflectionCaptureDepth(view.view.viewToClip, inputs);
    // α 1(거리 fade 없음)·아래 반구 덮기다(UE CopySceneColorToCubeFaceColorPS의 sky light 몫).
    inputs.skyLightPresent = false;
    inputs.lowerHemisphere = SkyLowerHemisphere(frame.desc);
    if (auto added = AddReflectionCaptureFacePass(graph, cache, *shaders_, skyLight_, inputs);
        !added) {
        return added;
    }

    if (view.captureFace + 1 < ReflectionCaptureFaceCount) {
        return Result<void>::Success();
    }

    // 시험 호스트(exportCaptureFaces)는 필터 전 face cube를 export한다(개정 453 — mip 0은 face
    // 값 그대로, 축소는 mip 1부터 쓴다).
    if (desc_.exportCaptureFaces) {
        if (auto reserved = retired.TryReserve(retired.Size() + 1); !reserved) {
            return reserved;
        }

        auto exportedFaces = graph.ExportTexture(sky.sceneCapture);
        if (!exportedFaces) {
            return Result<void>::Failure(exportedFaces.Error());
        }

        if (!buffers.latestSkyLightCaptureFaces.IsNull()) {
            (void)retired.TryPushBack(buffers.latestSkyLightCaptureFaces);
        }

        buffers.latestSkyLightCaptureFaces = exportedFaces.Value();
    }

    // 마지막 face다: 30.2절 축소·필터·SH 뒤 export하고 뒤에 기록하는 view가 새 cube를 읽는다.
    auto filtered = AddSkyLightFilterPasses(graph, cache, *shaders_, skyLight_, bindings,
                                            sky.sceneCapture, frame.resolution);
    if (!filtered) {
        return Result<void>::Failure(filtered.Error());
    }

    auto cubeHandle = graph.ExportTexture(filtered.Value().convolved);
    auto irradianceHandle = graph.ExportTexture(filtered.Value().irradiance);
    if (!cubeHandle || !irradianceHandle) {
        return Result<void>::Failure(!cubeHandle ? cubeHandle.Error() : irradianceHandle.Error());
    }

    const RenderHandle previous[] = {buffers.skyCube, buffers.skyIrradiance};
    for (const RenderHandle handle : previous) {
        if (!handle.IsNull()) {
            if (auto pushed = retired.TryPushBack(handle); !pushed) {
                return pushed;
            }
        }
    }

    buffers.skyCube = cubeHandle.Value();
    buffers.skyIrradiance = irradianceHandle.Value();
    buffers.skyCubeSize = frame.resolution;
    buffers.skyCaptured = frame.desc;
    sky.cube = filtered.Value().convolved;
    sky.irradiance = filtered.Value().irradiance;
    sky.sceneCapture = GraphTexture{};
    return Result<void>::Success();
}

void RendererGpu::Close(graphics::Device& device, Array<RenderHandle>& retired) noexcept {
    for (UniquePtr<SceneBuffers>& scene : scenes_) {
        ReleaseScene(device, *scene, retired);
    }

    scenes_.Clear();
    pathTracingDenoiser_.Reset();
    pathTracingDenoiserReported_ = false;
    // 외부 업스케일러는 모든 view history를 놓고 떠난다(50.5절 UP1 6).
    for (UniquePtr<TemporalUpscalerAdapter>& adapter : temporalUpscalers_) {
        if (adapter != nullptr) {
            adapter->ReleaseAll();
            adapter->TakeRetiredHandles(retired);
            adapter.Reset();
        }
    }

    temporalUpscalerAvailability_ = TemporalUpscalerAvailability{};
    temporalUpscalerRetired_.Clear();
    for (UniquePtr<MaterialGpu>& material : materials_) {
        if (material != nullptr) {
            ReleaseMaterial(device, *material);
        }
    }

    materials_.Clear();
    FlushRetiringMaterials(device, true);
    for (UniquePtr<SparseVolumeTextureGpuEntry>& entry : sparseVolumeTextureGpu_) {
        if (entry != nullptr) {
            ReleaseSparseVolumeTextureGpu(*entry, retired);
        }
    }

    sparseVolumeTextureGpu_.Clear();
    // 게시하지 못한 채 닫는 집기 결과다.
    for (const EditorPickExport& result : editorPickResults_) {
        if (auto pushed = retired.TryPushBack(result.handle); !pushed) {
            Log::Error(LogRenderer,
                       "The editor pick result of request {Request} could not be handed back for "
                       "retire",
                       result.request);
        }
    }

    editorPickResults_.Clear();
    DropTerrainGrassResults(retired);
    DropSurfaceTraceResults(retired);
    distanceFields_.Release(retired);
    globalDistanceFields_.Release(retired);
    polyte_.Release(device, retired);
    polyteViews_.Release(device, retired);
    virtualTextures_.Release(device, retired);
    polyteShadowLists_.Release(device, retired);
    virtualShadows_.Release(device, retired);
    polyteViewLists_.Release(device, retired);
    polyteCardLists_.Release(device, retired);
    rayScenes_.Release(device, retired);
    radiaScenes_.Release(retired);
    radiaSurfaces_.Release(retired);
    radiaLighting_.Release(retired);
    radiaWorldProbes_.Release(retired);
    radiaTranslucencyProbes_.Release(retired);
    sparseVolumeTextureBlack_ = GraphTexture{};
    sparseVolumeTextureBlackUint_ = GraphTexture{};
    sparseVolumeTextureZeroUniforms_ = GraphConstantBuffer{};
    if (!defaultStream_.IsNull()) {
        if (auto pushed = retired.TryPushBack(defaultStream_); !pushed) {
            Log::Error(LogRenderer, "Renderer default vertex stream handle could not be handed "
                                    "back for retire");
        }

        defaultStream_ = RenderHandle{};
        defaultStreamVertices_ = 0;
    }

    for (RenderHandle& indices : particleIndices_) {
        if (indices.IsNull()) {
            continue;
        }

        if (auto pushed = retired.TryPushBack(indices); !pushed) {
            Log::Error(LogRenderer, "Renderer particle index buffer handle could not be handed "
                                    "back for retire");
        }

        indices = RenderHandle{};
    }

    terrainGeometry_.Release(retired);
    terrainRayGrids_.Release(retired);

    if (contextInstalled_) {
        renderer_->SetMaterialContext(nullptr);
        contextInstalled_ = false;
    }

    // 시스템 텍스처 handle은 주인이 retire한다(빌린 팩 텍스처 — sink가 장치 자원을 놓지 않는다).
    for (const SystemTextureSource& source : SystemTextureSources) {
        RenderHandle& handle = systemTextures_.*source.handle;
        if (handle.IsNull()) {
            continue;
        }

        if (auto pushed = retired.TryPushBack(handle); !pushed) {
            Log::Error(LogRenderer, "Renderer system texture handle could not be handed back for "
                                    "retire");
        }

        handle = RenderHandle{};
    }

    contextHandles_ = nullptr;
    pipelines_.Clear();
    meshStates_.Clear();
    hzb_ = HzbPipeline{};
    lightGrid_ = LightGridPipelines{};
    instanceCulling_ = InstanceCullingPipelines{};
    deferredLighting_ = DeferredLightingShaders{};
    defaultLitLighting_ = DeferredLightingShaders{};
    toonLighting_ = DeferredLightingShaders{};
    toonReflection_ = DeferredLightingShaders{};
    reflectionEnvironment_ = DeferredLightingShaders{};
    screenSpaceReflections_ = ScreenSpaceReflectionShaders{};
    screenSpaceReflectionsOpen_ = false;
    screenSpaceReflectionsTemporal_ = ScreenSpaceReflectionTemporalShaders{};
    screenSpaceReflectionsTemporalOpen_ = false;
    deferredLightingOpen_ = false;
    waterComposite_ = SingleLayerWaterCompositeShaders{};
    waterCompositeOpen_ = false;
    ambientCubemapComposite_ = AmbientCubemapCompositeShaders{};
    stationaryLightOverlap_ = StationaryLightOverlapShaders{};
    volumeLightmapSamples_ = VolumeLightmapSamplesShaders{};
    staticAmbientOcclusion_ = StaticAmbientOcclusionShaders{};
    layeredGBufferResolve_ = LayeredGBufferResolveShaders{};
    layeredClosureLighting_ = DeferredLightingShaders{};
    layeredClosureReflection_ = DeferredLightingShaders{};
    layeredRoughRefraction_ = LayeredRoughRefractionShaders{};
    layeredRadiaSurface_.Close();
    layeredVisualize_.Close();
    rectAtlas_ = RectLightAtlasShaders{};
    rectAtlasOpen_ = false;
    voxelize_ = VoxelizeShaders{};
    voxelizeTerrain_ = VoxelizeTerrainShaders{};
    voxelizeTerrainOpen_ = false;
    voxelAmbientOcclusion_ = VoxelAmbientOcclusionShaders{};
    voxelGather_ = VoxelGatherShaders{};
    voxelGatherOpen_ = false;
    voxelInject_ = VoxelInjectShaders{};
    voxelInjectOpen_ = false;
    voxelReduce_ = VoxelReduceShaders{};
    voxelReduceOpen_ = false;
    voxelAmbientOcclusionOpen_ = false;
    voxelizeOpen_ = false;
    toonProfileAtlas_ = ToonProfileAtlasShaders{};
    toonProfileAtlasOpen_ = false;
    specularProfileAtlas_ = SpecularProfileAtlasShaders{};
    specularProfileAtlasOpen_ = false;
    lightProfileAtlas_ = LightProfileAtlasShaders{};
    lightProfileAtlasOpen_ = false;
    ambientOcclusion_ = AmbientOcclusionShaders{};
    ambientOcclusionOpen_ = false;
    subsurfaceRecombine_ = SubsurfaceRecombineShaders{};
    subsurfaceRecombineOpen_ = false;
    subsurfaceTiles_ = SubsurfaceTileShaders{};
    subsurfaceTilesOpen_ = false;
    editorPick_ = EditorPickShaders{};
    editorPickOpen_ = false;
    selectionOutline_ = SelectionOutlineShaders{};
    selectionOutlineOpen_ = false;
    subsurfaceSeparable_ = SubsurfaceSeparableShaders{};
    subsurfaceSeparableOpen_ = false;
    subsurfaceBurley_ = SubsurfaceBurleyShaders{};
    subsurfaceBurleyOpen_ = false;
    heightFog_ = HeightFogShaders{};
    volumetricFog_ = VolumetricFogShaders{};
    lightShafts_ = LightShaftShaders{};
    volumetricCloud_ = VolumetricCloudShaders{};
    heterogeneousVolumeCompose_ = FullscreenPixelShader{};
    heterogeneousVolumeVertexEntry_ = NoShaderSetEntry;
    heterogeneousVolumeHoldoutCompose_ = FullscreenPixelShader{};
    heterogeneousVolumeUpsample_ = HeterogeneousVolumeUpsampleShaders{};
    heterogeneousVolumeAvsm_ = HeterogeneousVolumeAvsmShaders{};
    heterogeneousVolumeVoxelGrid_ = HeterogeneousVolumeVoxelGridShaders{};
    heterogeneousVolumePreshaded_ = UniquePtr<HeterogeneousVolumePreshadedShaders>{};
    sparseVolumeTextureShaders_ = SparseVolumeTextureShaders{};
    distanceFields_.SetShaders(DistanceFieldShaders{});
    globalDistanceFields_.SetShaders(GlobalDistanceFieldShaders{});
    distanceFieldVisualize_ = DistanceFieldVisualizeShaders{};
    rayScenes_.SetShaders(RaySceneShaders{});
    raySceneVisualize_ = RaySceneVisualizeShaders{};
    rayHitGather_ = RayHitGatherShaders{};
    rayDecals_ = RayDecalShaders{};
    radiaHitLighting_ = RadiaHitLightingShaders{};
    rayShadow_ = RayShadowShaders{};
    radiaScenes_.SetShaders(RadiaSceneShaders{});
    radiaSurfaces_.SetShaders(RadiaSurfaceShaders{});
    radiaLighting_.SetShaders(RadiaLightingShaders{});
    radiaCardPlacement_ = RadiaCardPlacementShaders{};
    radiaVisualize_ = RadiaVisualizeShaders{};
    radiaProbes_ = RadiaProbeShaders{};
    radiaReflections_ = RadiaReflectionShaders{};
    radiaWorldProbes_.SetShaders(RadiaWorldProbeShaders{});
    radiaTranslucency_ = RadiaTranslucencyShaders{};
    radiaTranslucencyProbes_.SetShaders(RadiaWorldProbeShaders{});
    translucencyLightingVolume_ = TranslucencyLightingVolumeShaders{};
    translucencyLightingVolumeVisualize_ = TranslucencyLightingVolumeVisualizeShaders{};
    translucencyLightingVolumeDebug_ = TranslucencyLightingVolumeDebugShaders{};
    debugPrint_ = DebugPrintShaders{};
    exposureIlluminance_ = ExposureIlluminanceShaders{};
    depthOfField_ = DepthOfFieldShaders{};
    motionBlur_ = MotionBlurShaders{};
    lens_ = PostLensShaders{};
    convolutionBloom_ = ConvolutionBloomShaders{};
    lensDistortion_ = LensDistortionShaders{};
    skyAtmosphere_ = SkyAtmosphereShaders{};
    // PreintegratedGF 형식은 장치 능력으로 골랐으므로 다른 장치로 다시 열면 새로 만든다.
    preintegratedGf_.Clear();
    preintegratedGfFormat_ = graphics::PixelFormat::Unknown;
    // atlas 형식도 장치 능력이다. 값은 형식(인코딩)이 바뀌면 다음 Update가 모두 다시 만든다.
    subsurfaceAtlasFormat_ = graphics::PixelFormat::Unknown;
    post_ = PostChainShaders{};
    distortion_ = DistortionShaders{};
    roughRefraction_ = RoughRefractionShaders{};
    roughRefractionUnsupportedReported_ = false;
    sceneColorCopy_ = SceneColorCopyShaders{};
    motionVectorOffset_ = MotionVectorOffsetShaders{};
    customStencilCopy_ = CustomStencilCopyShaders{};
    shadowCacheCopy_ = FullscreenPixelShader{};
    shadowCacheCopyVertex_ = NoShaderSetEntry;
    illuminanceMeterStampEntries_[0] = NoShaderSetEntry;
    illuminanceMeterStampEntries_[1] = NoShaderSetEntry;
    translucencyCompose_ = TranslucencyComposeShaders{};
    translucentHoldout_ = TranslucentHoldoutShaders{};
    if (shaders_ != nullptr) {
        shaders_->ReleaseLease();
    }

    if (project_ != nullptr) {
        project_->ReleaseLease();
    }

    shaders_ = nullptr;
    project_ = nullptr;
    projectEpoch_ = 0;
    engineEpoch_ = 0;
}

void RendererGpu::RemoveScene(graphics::Device& device, RenderSceneId scene,
                              Array<RenderHandle>& retired) noexcept {
    // 그 장면의 decal 건너뛰기 항목도 지운다(RS7d3 리뷰 반영 — 놓인 장면 항목이 남지 않게).
    usize kept = 0;
    for (usize index = 0; index < decalSkipReports_.Size(); ++index) {
        if (!(decalSkipReports_[index].scene == scene)) {
            decalSkipReports_[kept++] = decalSkipReports_[index];
        }
    }

    // 줄이기만 하므로 실패하지 않는다.
    (void)decalSkipReports_.TryResize(kept);
    targetDrawOrder_.Remove(scene);
    distanceFields_.RemoveScene(scene, retired);
    globalDistanceFields_.RemoveScene(scene, retired);
    rayScenes_.RemoveScene(scene, retired);
    virtualShadows_.RemoveScene(device, scene, retired);
    virtualTextures_.RemoveScene(device, scene, retired);
    radiaScenes_.RemoveScene(scene, retired);
    radiaSurfaces_.RemoveScene(scene, retired);
    radiaLighting_.RemoveScene(scene, retired);
    radiaWorldProbes_.RemoveScene(scene, retired);
    radiaTranslucencyProbes_.RemoveScene(scene, retired);
    for (usize index = 0; index < scenes_.Size(); ++index) {
        if (scenes_[index]->scene == scene) {
            ReleaseScene(device, *scenes_[index], retired);
            (void)scenes_.TryRemoveAt(index);
            return;
        }
    }
}

const RendererGpu::SceneBuffers* RendererGpu::FindScene(RenderSceneId scene) const noexcept {
    for (const UniquePtr<SceneBuffers>& existing : scenes_) {
        if (existing->scene == scene) {
            return existing.Get();
        }
    }

    return nullptr;
}

RendererHzbHandles RendererGpu::PreviousHzb(RenderSceneId scene, ViewId view) const noexcept {
    if (const SceneBuffers* buffers = FindScene(scene)) {
        for (const HzbEntry& entry : buffers->previousHzb) {
            if (entry.view == view) {
                return entry.handles;
            }
        }
    }

    return RendererHzbHandles{};
}

RenderHandle RendererGpu::LatestExposure(RenderSceneId scene, ViewId view) const noexcept {
    if (const SceneBuffers* buffers = FindScene(scene)) {
        for (const ExposureEntry& entry : buffers->latestExposure) {
            if (entry.view == view) {
                return entry.handle;
            }
        }
    }

    return RenderHandle{};
}

RendererGpu::SkyLightHandles RendererGpu::LatestSkyLight(RenderSceneId scene) const noexcept {
    SkyLightHandles out;
    if (const SceneBuffers* buffers = FindScene(scene)) {
        out.cube = buffers->skyCube;
        out.irradiance = buffers->skyIrradiance;
        out.size = buffers->skyCubeSize;
        out.captureFaces = buffers->latestSkyLightCaptureFaces;
        out.cloudAerialPerspective = buffers->latestSkyCloudAerialPerspective;
        out.cloudTraceColor = buffers->latestSkyCloudTraceColor;
        out.cloudTraceDepth = buffers->latestSkyCloudTraceDepth;
        if (out.captureFaces.IsNull() && desc_.exportCaptureFaces) {
            out.captureFaces = buffers->skyCaptureCube;
        }
    }

    return out;
}

RendererHzbHandles RendererGpu::LatestHzb(RenderSceneId scene, ViewId view) const noexcept {
    if (const SceneBuffers* buffers = FindScene(scene)) {
        for (const HzbEntry& entry : buffers->latestHzb) {
            if (entry.view == view) {
                return entry.handles;
            }
        }
    }

    return RendererHzbHandles{};
}

RenderHandle RendererGpu::LatestGtaoHistory(RenderSceneId scene, ViewId view) const noexcept {
    if (const SceneBuffers* buffers = FindScene(scene)) {
        for (const GtaoHistoryEntry& entry : buffers->latestGtaoHistory) {
            if (entry.view == view) {
                return entry.handle;
            }
        }
    }

    return RenderHandle{};
}

RendererGpu::TemporalHistoryInfo RendererGpu::LatestTemporalHistory(RenderSceneId scene,
                                                                    ViewId view) const noexcept {
    if (const SceneBuffers* buffers = FindScene(scene)) {
        for (const TemporalHistoryEntry& entry : buffers->latestTemporal) {
            if (entry.view == view) {
                return TemporalHistoryInfo{entry.handle,  entry.size,     entry.preExposure,
                                           entry.rectMin, entry.rectSize, entry.temporalAA,
                                           entry.method};
            }
        }
    }

    return TemporalHistoryInfo{};
}

RendererGpu::ScreenSpaceReflectionHistoryInfo
RendererGpu::LatestScreenSpaceReflectionHistory(RenderSceneId scene, ViewId view) const noexcept {
    if (const SceneBuffers* buffers = FindScene(scene)) {
        for (const ScreenSpaceReflectionHistoryEntry& entry : buffers->latestSsrHistory) {
            if (entry.view == view) {
                return ScreenSpaceReflectionHistoryInfo{entry.handle, entry.extent, entry.rectMin,
                                                        entry.rectSize, entry.preExposure};
            }
        }
    }

    return ScreenSpaceReflectionHistoryInfo{};
}

RenderHandle RendererGpu::LatestSubsurfaceHistory(RenderSceneId scene, ViewId view) const noexcept {
    if (const SceneBuffers* buffers = FindScene(scene)) {
        for (const SubsurfaceHistoryEntry& entry : buffers->latestSubsurfaceHistory) {
            if (entry.view == view) {
                return entry.handle;
            }
        }
    }

    return RenderHandle{};
}

Result<void> RendererGpu::PrepareSceneDepth(graphics::Device& device) noexcept {
    if (sceneDepthFormat_ != graphics::PixelFormat::Unknown) {
        return Result<void>::Success();
    }

    constexpr graphics::PixelFormatCaps Needed =
        graphics::PixelFormatCaps::DepthStencil | graphics::PixelFormatCaps::Sampled;
    for (const graphics::PixelFormat format : RendererSceneDepthFormats) {
        if (graphics::HasPixelFormatCaps(device.GetPixelFormatCaps(format), Needed)) {
            if (format != RendererSceneDepthFormats[0]) {
                Log::Warning(LogRenderer,
                             "Renderer scene depth uses {Format} (lower reversed-Z precision): the "
                             "device cannot render and sample {Preferred}",
                             graphics::PixelFormatName(format),
                             graphics::PixelFormatName(RendererSceneDepthFormats[0]));
            }

            sceneDepthFormat_ = format;
            sceneVelocityFormat_ = RendererSceneVelocityFormatOf(device.Info().backend);
            return Result<void>::Success();
        }
    }

    if (!sceneDepthMissingReported_) {
        Log::Error(LogRenderer,
                   "Renderer scene depth needs a depth stencil format the device can render and "
                   "sample ({Preferred} or {Fallback}); scenes are not drawn",
                   graphics::PixelFormatName(RendererSceneDepthFormats[0]),
                   graphics::PixelFormatName(RendererSceneDepthFormats[1]));
        sceneDepthMissingReported_ = true;
    }

    return Result<void>::Failure(ErrorCode::Unsupported);
}

Result<void> RendererGpu::PrepareHzb(graphics::Device& device, PipelineCache& cache) noexcept {
    if (hzb_.ready) {
        return Result<void>::Success();
    }

    // R16Float(UE)은 형식 능력에 storage 쓰기가 있고 그 backend가 r16f image를 선언할 수 있을 때다
    // (GLES 3.2 core image 형식에 r16f가 없다 — 22.9.1절 결정 RA6).
    const graphics::PixelFormatCaps halfCaps =
        device.GetPixelFormatCaps(graphics::PixelFormat::R16Float);
    const bool half =
        device.Info().backend != graphics::Backend::OpenGL &&
        graphics::HasPixelFormatCaps(halfCaps, graphics::PixelFormatCaps::Sampled |
                                                   graphics::PixelFormatCaps::StorageWrite);
    const HzbFormat format = half ? HzbFormat::R16f : HzbFormat::R32f;
    const graphics::PixelFormat pixelFormat =
        half ? graphics::PixelFormat::R16Float : graphics::PixelFormat::R32Float;
    if (!half) {
        Log::Info(LogRenderer, "Renderer HZB uses R32Float: R16Float storage writes are not "
                               "available on this device");
    }

    auto entry = shaders_->FindEntry(HzbBuildComputeType.hash, shader::NoVertexInputType,
                                     static_cast<uint32>(format));
    const shader::ShaderBindingLayout* layout =
        entry ? shaders_->BindingLayout(entry.Value()) : nullptr;
    auto furthestSlot = layout != nullptr
                            ? graphics::FindTextureSlot(*layout, HzbFurthestSourceName)
                            : Result<uint32>::Failure(ErrorCode::NotFound);
    auto closestSlot = layout != nullptr ? graphics::FindTextureSlot(*layout, HzbClosestSourceName)
                                         : Result<uint32>::Failure(ErrorCode::NotFound);
    if (!entry || !furthestSlot || !closestSlot) {
        const ErrorCode error = !entry          ? entry.Error()
                                : !furthestSlot ? furthestSlot.Error()
                                                : closestSlot.Error();
        Log::Error(LogRenderer,
                   "Renderer HZB shader is missing from the engine shader set: {Error}",
                   ErrorCodeName(error));
        return Result<void>::Failure(error);
    }

    ComputePipelineRequest request;
    request.set = shaders_;
    request.computeEntry = entry.Value();
    request.state.drawConstantBytes = sizeof(HzbBuildConstants);
    request.state.bindings.writableTextures[0] = HzbFurthestTargetName;
    request.state.bindings.writableTextures[1] = HzbClosestTargetName;
    auto pipeline = cache.FindOrCreate(request);
    if (!pipeline) {
        Log::Error(LogRenderer, "Renderer HZB pipeline could not be created: {Error}",
                   ErrorCodeName(pipeline.Error()));
        return Result<void>::Failure(pipeline.Error());
    }

    hzb_.ready = true;
    hzb_.format = pixelFormat;
    hzb_.pipeline = pipeline.Value();
    hzb_.furthestSourceSlot = furthestSlot.Value();
    hzb_.closestSourceSlot = closestSlot.Value();
    return Result<void>::Success();
}

RendererGpu::SceneBuffers* RendererGpu::FindScene(RenderSceneId scene) noexcept {
    for (UniquePtr<SceneBuffers>& existing : scenes_) {
        if (existing->scene == scene) {
            return existing.Get();
        }
    }

    return nullptr;
}

Result<RenderHandle> RendererGpu::CreateInstanceDataBuffer(graphics::Device& device,
                                                           RenderHandleTable& handles,
                                                           uint32 rows) const noexcept {
    // 빈 행은 0이다(아직 배정된 적 없는 행은 InstanceIndices에 나오지 않는다). 장치에 0 초기화
    // 생성이 없어 초기 자료로 넘긴다. rows 뒤의 한 행은 볼륨 라이트맵 행이다(30.6.10절 RS7e4).
    Array<uint8> zeros(*allocator_);
    if (auto sized = zeros.TryResize((usize{rows} + 1) * GpuSceneEntryBytes); !sized) {
        return Result<RenderHandle>::Failure(sized.Error());
    }

    return CreateOwnedBuffer(device, handles, graphics::BufferUsage::ShaderRead, zeros.View(),
                             InstanceDataLabel);
}

void RendererGpu::GrowInstanceData(graphics::Device& device, RenderHandleTable& handles,
                                   SceneBuffers& buffers, GpuScene& gpuScene) noexcept {
    const uint32 rows = gpuScene.WantedRows();
    if (rows <= gpuScene.Capacity() || !buffers.nextInstanceData.IsNull()) {
        return;
    }

    auto created = CreateInstanceDataBuffer(device, handles, rows);
    if (!created) {
        gpuScene.NoteGrowthFailed();
        if (!buffers.growthFailureReported) {
            buffers.growthFailureReported = true;
            Log::Error(LogRenderer,
                       "The GPU Scene buffer could not grow from {Rows} to {Wanted} rows; new "
                       "instances may stay invisible: {Error}",
                       gpuScene.Capacity(), rows, ErrorCodeName(created.Error()));
        }

        return;
    }

    buffers.growthFailureReported = false;
    buffers.nextInstanceData = created.Value();
    buffers.nextCapacity = rows;
    gpuScene.SetBufferRows(rows);
}

Result<RendererGpu::SceneBuffers*> RendererGpu::CreateScene(graphics::Device& device,
                                                            RenderHandleTable& handles,
                                                            RenderSceneId scene,
                                                            uint32 capacity) noexcept {
    auto created = UniquePtr<SceneBuffers>::TryMake(*allocator_, *allocator_);
    auto constants = UniquePtr<ConstantBlock>::TryMake(
        *allocator_, *allocator_, shader::ShaderParameterLayoutOf<SceneConstants>(),
        ConstantBlockLifetime::PerFrame);
    if (!created || !constants || !constants.Value()->Initialize() ||
        !scenes_.TryEnsureCapacity(scenes_.Size() + 1)) {
        return Result<SceneBuffers*>::Failure(ErrorCode::OutOfMemory);
    }

    auto handle = CreateInstanceDataBuffer(device, handles, capacity);
    if (!handle) {
        return Result<SceneBuffers*>::Failure(handle.Error());
    }

    SceneBuffers* scene_ = created.Value().Get();
    scene_->scene = scene;
    scene_->instanceData = handle.Value();
    scene_->capacity = capacity;
    scene_->sceneConstants = Move(constants.Value());
    (void)scenes_.TryPushBack(Move(created.Value()));
    return Result<SceneBuffers*>::Success(scene_);
}

Result<ConstantBlock*> RendererGpu::ViewConstantBlock(SceneBuffers& scene, usize index) noexcept {
    while (scene.viewConstants.Size() <= index) {
        auto block = UniquePtr<ConstantBlock>::TryMake(
            *allocator_, *allocator_, shader::ShaderParameterLayoutOf<render::ViewConstants>(),
            ConstantBlockLifetime::PerFrame);
        if (!block || !block.Value()->Initialize() ||
            !scene.viewConstants.TryPushBack(Move(block.Value()))) {
            return Result<ConstantBlock*>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<ConstantBlock*>::Success(scene.viewConstants[index].Get());
}

Result<ConstantBlock*> RendererGpu::EditorViewConstantBlock(SceneBuffers& scene,
                                                            usize index) noexcept {
    while (scene.editorViewConstants.Size() <= index) {
        auto block = UniquePtr<ConstantBlock>::TryMake(
            *allocator_, *allocator_, shader::ShaderParameterLayoutOf<render::ViewConstants>(),
            ConstantBlockLifetime::PerFrame);
        if (!block || !block.Value()->Initialize() ||
            !scene.editorViewConstants.TryPushBack(Move(block.Value()))) {
            return Result<ConstantBlock*>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<ConstantBlock*>::Success(scene.editorViewConstants[index].Get());
}

Result<ConstantBlock*> RendererGpu::CustomDepthViewConstantBlock(SceneBuffers& scene,
                                                                 usize index) noexcept {
    while (scene.customDepthViewConstants.Size() <= index) {
        auto block = UniquePtr<ConstantBlock>::TryMake(
            *allocator_, *allocator_, shader::ShaderParameterLayoutOf<render::ViewConstants>(),
            ConstantBlockLifetime::PerFrame);
        if (!block || !block.Value()->Initialize() ||
            !scene.customDepthViewConstants.TryPushBack(Move(block.Value()))) {
            return Result<ConstantBlock*>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<ConstantBlock*>::Success(scene.customDepthViewConstants[index].Get());
}

void RendererGpu::FinishVolumeLightmaps(bool executed, Array<RenderHandle>& retired) noexcept {
    for (UniquePtr<SceneBuffers>& buffers : scenes_) {
        if (RenderVolumeLightmapTable* table = renderer_->FindVolumeLightmaps(buffers->scene)) {
            buffers->volumeLightmap.Finish(executed, *table, retired);
        }
    }
}

const VolumeLightmapGpu* RendererGpu::VolumeLightmapOf(RenderSceneId scene) const noexcept {
    const SceneBuffers* buffers = FindScene(scene);
    return buffers != nullptr ? &buffers->volumeLightmap : nullptr;
}

VolumeLightmapStats RendererGpu::VolumeLightmapStatsOf(RenderSceneId scene) const noexcept {
    const SceneBuffers* buffers = FindScene(scene);
    const RenderScene* rendered = renderer_->FindScene(scene);
    return buffers != nullptr && rendered != nullptr
               ? buffers->volumeLightmap.Stats(rendered->VolumeLightmaps())
               : VolumeLightmapStats{};
}

Result<ConstantBlock*> RendererGpu::TranslucentVelocityViewConstantBlock(SceneBuffers& scene,
                                                                         usize index) noexcept {
    while (scene.translucentVelocityViewConstants.Size() <= index) {
        auto block = UniquePtr<ConstantBlock>::TryMake(
            *allocator_, *allocator_, shader::ShaderParameterLayoutOf<render::ViewConstants>(),
            ConstantBlockLifetime::PerFrame);
        if (!block || !block.Value()->Initialize() ||
            !scene.translucentVelocityViewConstants.TryPushBack(Move(block.Value()))) {
            return Result<ConstantBlock*>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<ConstantBlock*>::Success(scene.translucentVelocityViewConstants[index].Get());
}

void RendererGpu::PostEditorPickReadbacks(RenderLane& lane, bool executed,
                                          Span<const RendererFramePacket> packets,
                                          Array<RenderHandle>& retired) noexcept {
    if (!executed && !editorPickResults_.IsEmpty()) {
        Log::Error(LogRenderer,
                   "The scene frame graph failed; {Count} editor pick requests get a rejected "
                   "result",
                   static_cast<uint64>(editorPickResults_.Size()));
    }

    editorPickAnswered_.Clear();
    for (const EditorPickExport& result : editorPickResults_) {
        if (executed) {
            auto posted = lane.RequestReadback(result.handle, EditorPickReadbackTag);
            if (!posted) {
                Log::Error(LogRenderer,
                           "The editor pick result readback of request {Request} could not be "
                           "posted: {Error}; it gets a rejected result",
                           result.request, ErrorCodeName(posted.Error()));
            } else if (auto noted = editorPickAnswered_.TryPushBack(result.request); !noted) {
                // 게시한 결과를 기억하지 못하면 거부 결과가 하나 더 간다(호스트는 첫 결과를 쓴다).
                Log::Error(LogRenderer,
                           "Editor pick request {Request} could not be noted as answered: {Error}",
                           result.request, ErrorCodeName(noted.Error()));
            }
        }

        (void)retired.TryPushBack(result.handle);
    }

    editorPickResults_.Clear();
    // 결과가 없는 요청은 CPU 거부 결과다(49.4절 — 요청마다 결과 하나, 호스트가 기다리지 않게).
    // 프레임 번호는 GPU 결과와 같은 이번 적용 프레임이다.
    const uint64 frame = renderer_ != nullptr ? renderer_->FrameNumber() : 0;
    for (const RendererFramePacket& packet : packets) {
        for (const EditorPickRequest& request : packet.editorPicks) {
            bool answered = false;
            for (const uint64 done : editorPickAnswered_) {
                answered = answered || done == request.request;
            }

            if (answered) {
                continue;
            }

            if (auto posted = PostRejectedEditorPick(lane, *allocator_, request, frame); !posted) {
                Log::Error(LogRenderer,
                           "Editor pick request {Request} could not get a rejected result: "
                           "{Error}",
                           request.request, ErrorCodeName(posted.Error()));
            }
        }
    }

    editorPickAnswered_.Clear();
}

Result<ConstantBlock*> RendererGpu::SkyLightConstantBlock(SceneBuffers& scene) noexcept {
    if (!scene.skyLightConstants) {
        auto block = UniquePtr<ConstantBlock>::TryMake(
            *allocator_, *allocator_, shader::ShaderParameterLayoutOf<render::SkyLightConstants>(),
            ConstantBlockLifetime::PerFrame);
        if (!block || !block.Value()->Initialize()) {
            return Result<ConstantBlock*>::Failure(ErrorCode::OutOfMemory);
        }

        scene.skyLightConstants = Move(block.Value());
    }

    return Result<ConstantBlock*>::Success(scene.skyLightConstants.Get());
}

Result<ConstantBlock*>
RendererGpu::ViewSkyLightConstantBlock(graphics::Device& device, SceneBuffers& scene,
                                       const RenderViewResult& view,
                                       const SkyLightGraphResources& sky) noexcept {
    if (!view.reflectionCapture || view.skyLightCapture) {
        return Result<ConstantBlock*>::Success(sky.constants);
    }

    const Vec3 scale = renderer_->ReflectionCaptures().jobs[view.captureJob].skyLightScale;
    if (scale == Vec3(1.0f, 1.0f, 1.0f)) {
        return Result<ConstantBlock*>::Success(sky.constants);
    }

    while (scene.captureSkyLightConstants.Size() <= view.captureJob) {
        auto block = UniquePtr<ConstantBlock>::TryMake(
            *allocator_, *allocator_, shader::ShaderParameterLayoutOf<render::SkyLightConstants>(),
            ConstantBlockLifetime::PerFrame);
        if (!block || !block.Value()->Initialize() ||
            !scene.captureSkyLightConstants.TryPushBack(Move(block.Value()))) {
            return Result<ConstantBlock*>::Failure(ErrorCode::OutOfMemory);
        }
    }

    ConstantBlock* block = scene.captureSkyLightConstants[view.captureJob].Get();
    if (view.captureFace != 0) {
        return Result<ConstantBlock*>::Success(block);
    }

    // 색만 곱한다. w(sky light 있음)는 그대로다(UE SceneRendering.cpp:2101 — SkylightScale).
    SkyLightConstants constants = sky.values;
    constants.skyLightColor.x *= scale.x;
    constants.skyLightColor.y *= scale.y;
    constants.skyLightColor.z *= scale.z;
    if (auto set = block->SetStruct(constants); !set) {
        return Result<ConstantBlock*>::Failure(set.Error());
    }

    if (auto committed = block->Commit(device); !committed) {
        return Result<ConstantBlock*>::Failure(committed.Error());
    }

    return Result<ConstantBlock*>::Success(block);
}

Result<void> RendererGpu::UseDynamicDiffuseLighting(graphics::Device& device, SceneBuffers& buffers,
                                                    usize viewIndex, bool deferred,
                                                    const ViewConstants& constants,
                                                    const SkyLightGraphResources& sky,
                                                    ConstantBlock& viewBlock,
                                                    SharedConstantBindings& bindings) noexcept {
    ViewConstants dynamicView = constants;
    TurnOffBakedDiffuse(dynamicView);
    if (auto set = viewBlock.SetStruct(dynamicView); !set) {
        return set;
    }

    if (auto committed = viewBlock.Commit(device); !committed) {
        return committed;
    }

    // 텍스처가 16장인 형식의 Forward+ 라이트맵 화소는 구운 간접광을 유지한다(30.6.5절).
    const bool lightmapKeepsBaked =
        !deferred && project_ != nullptr &&
        project_->Library().Facts().backend == shader::ShaderBackend::OpenGL;
    SkyLightConstants values = sky.values;
    const auto baked =
        static_cast<RenderSkyLightDiffuse>(static_cast<uint32>(values.skyLightParameters.y));
    const RenderSkyLightDiffuse diffuse = SkyLightDiffuseWithDynamicGi(baked, lightmapKeepsBaked);
    if (diffuse == baked) {
        return Result<void>::Success();
    }

    while (buffers.dynamicGiSkyLightConstants.Size() <= viewIndex) {
        auto block = UniquePtr<ConstantBlock>::TryMake(
            *allocator_, *allocator_, shader::ShaderParameterLayoutOf<render::SkyLightConstants>(),
            ConstantBlockLifetime::PerFrame);
        if (!block || !block.Value()->Initialize() ||
            !buffers.dynamicGiSkyLightConstants.TryPushBack(Move(block.Value()))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    ConstantBlock* skyBlock = buffers.dynamicGiSkyLightConstants[viewIndex].Get();
    values.skyLightParameters.y = static_cast<float>(static_cast<uint32>(diffuse));
    if (auto set = skyBlock->SetStruct(values); !set) {
        return set;
    }

    if (auto committed = skyBlock->Commit(device); !committed) {
        return committed;
    }

    return bindings.Bind("SkyLight", skyBlock);
}

Result<ConstantBlock*> RendererGpu::ShadowConstantBlock(SceneBuffers& scene, usize index) noexcept {
    while (scene.shadowConstants.Size() <= index) {
        auto block = UniquePtr<ConstantBlock>::TryMake(
            *allocator_, *allocator_,
            shader::ShaderParameterLayoutOf<render::ShadowDepthConstants>(),
            ConstantBlockLifetime::PerFrame);
        if (!block || !block.Value()->Initialize() ||
            !scene.shadowConstants.TryPushBack(Move(block.Value()))) {
            return Result<ConstantBlock*>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<ConstantBlock*>::Success(scene.shadowConstants[index].Get());
}

Result<ConstantBlock*> RendererGpu::ShadowViewConstantBlock(SceneBuffers& scene,
                                                            usize index) noexcept {
    while (scene.shadowViewConstants.Size() <= index) {
        auto block = UniquePtr<ConstantBlock>::TryMake(
            *allocator_, *allocator_, shader::ShaderParameterLayoutOf<render::ViewConstants>(),
            ConstantBlockLifetime::PerFrame);
        if (!block || !block.Value()->Initialize() ||
            !scene.shadowViewConstants.TryPushBack(Move(block.Value()))) {
            return Result<ConstantBlock*>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<ConstantBlock*>::Success(scene.shadowViewConstants[index].Get());
}

Result<ConstantBlock*> RendererGpu::TranslucentShadowConstantBlock(SceneBuffers& scene,
                                                                   usize index) noexcept {
    while (scene.translucentShadowConstants.Size() <= index) {
        auto block = UniquePtr<ConstantBlock>::TryMake(
            *allocator_, *allocator_,
            shader::ShaderParameterLayoutOf<TranslucentShadowDepthConstants>(),
            ConstantBlockLifetime::PerFrame);
        if (!block || !block.Value()->Initialize() ||
            !scene.translucentShadowConstants.TryPushBack(Move(block.Value()))) {
            return Result<ConstantBlock*>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<ConstantBlock*>::Success(scene.translucentShadowConstants[index].Get());
}

Result<ConstantBlock*> RendererGpu::RadiaViewConstantBlock(SceneBuffers& scene,
                                                           usize index) noexcept {
    while (scene.radiaViewConstants.Size() <= index) {
        auto block = UniquePtr<ConstantBlock>::TryMake(
            *allocator_, *allocator_, shader::ShaderParameterLayoutOf<render::ViewConstants>(),
            ConstantBlockLifetime::PerFrame);
        if (!block || !block.Value()->Initialize() ||
            !scene.radiaViewConstants.TryPushBack(Move(block.Value()))) {
            return Result<ConstantBlock*>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<ConstantBlock*>::Success(scene.radiaViewConstants[index].Get());
}

Result<ConstantBlock*> RendererGpu::VoxelMaterialConstantBlock(SceneBuffers& scene,
                                                               usize index) noexcept {
    while (scene.voxelMaterialConstants.Size() <= index) {
        auto block = UniquePtr<ConstantBlock>::TryMake(
            *allocator_, *allocator_, shader::ShaderParameterLayoutOf<VoxelMaterialConstants>(),
            ConstantBlockLifetime::PerFrame);
        if (!block || !block.Value()->Initialize() ||
            !scene.voxelMaterialConstants.TryPushBack(Move(block.Value()))) {
            return Result<ConstantBlock*>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<ConstantBlock*>::Success(scene.voxelMaterialConstants[index].Get());
}

Result<ConstantBlock*> RendererGpu::FogConstantBlock(SceneBuffers& scene, usize index) noexcept {
    while (scene.fogConstants.Size() <= index) {
        auto block = UniquePtr<ConstantBlock>::TryMake(
            *allocator_, *allocator_, shader::ShaderParameterLayoutOf<render::HeightFogConstants>(),
            ConstantBlockLifetime::PerFrame);
        if (!block || !block.Value()->Initialize() ||
            !scene.fogConstants.TryPushBack(Move(block.Value()))) {
            return Result<ConstantBlock*>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<ConstantBlock*>::Success(scene.fogConstants[index].Get());
}

Result<ConstantBlock*> RendererGpu::VolumetricCloudConstantBlock(SceneBuffers& scene,
                                                                 usize index) noexcept {
    while (scene.volumetricCloudConstants.Size() <= index) {
        auto block = UniquePtr<ConstantBlock>::TryMake(
            *allocator_, *allocator_,
            shader::ShaderParameterLayoutOf<render::VolumetricCloudConstants>(),
            ConstantBlockLifetime::PerFrame);
        if (!block || !block.Value()->Initialize() ||
            !scene.volumetricCloudConstants.TryPushBack(Move(block.Value()))) {
            return Result<ConstantBlock*>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<ConstantBlock*>::Success(scene.volumetricCloudConstants[index].Get());
}

Result<ConstantBlock*> RendererGpu::VolumetricCloudShadowConstantBlock(SceneBuffers& scene,
                                                                       usize index) noexcept {
    while (scene.volumetricCloudShadowConstants.Size() <= index) {
        auto block = UniquePtr<ConstantBlock>::TryMake(
            *allocator_, *allocator_,
            shader::ShaderParameterLayoutOf<render::VolumetricCloudShadowConstants>(),
            ConstantBlockLifetime::PerFrame);
        if (!block || !block.Value()->Initialize() ||
            !scene.volumetricCloudShadowConstants.TryPushBack(Move(block.Value()))) {
            return Result<ConstantBlock*>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<ConstantBlock*>::Success(scene.volumetricCloudShadowConstants[index].Get());
}

Result<ConstantBlock*> RendererGpu::CloudSkyAoSamplingConstantBlock(SceneBuffers& scene,
                                                                    usize index) noexcept {
    while (scene.cloudSkyAoSamplingConstants.Size() <= index) {
        auto block = UniquePtr<ConstantBlock>::TryMake(
            *allocator_, *allocator_,
            shader::ShaderParameterLayoutOf<render::CloudSkyAoSamplingConstants>(),
            ConstantBlockLifetime::PerFrame);
        if (!block || !block.Value()->Initialize() ||
            !scene.cloudSkyAoSamplingConstants.TryPushBack(Move(block.Value()))) {
            return Result<ConstantBlock*>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<ConstantBlock*>::Success(scene.cloudSkyAoSamplingConstants[index].Get());
}

Result<ConstantBlock*> RendererGpu::TranslucencyLightingVolumeConstantBlock(SceneBuffers& scene,
                                                                            usize index) noexcept {
    while (scene.translucencyLightingVolumeConstants.Size() <= index) {
        auto block = UniquePtr<ConstantBlock>::TryMake(
            *allocator_, *allocator_,
            shader::ShaderParameterLayoutOf<render::TranslucencyLightingVolumeConstants>(),
            ConstantBlockLifetime::PerFrame);
        if (!block || !block.Value()->Initialize() ||
            !scene.translucencyLightingVolumeConstants.TryPushBack(Move(block.Value()))) {
            return Result<ConstantBlock*>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<ConstantBlock*>::Success(scene.translucencyLightingVolumeConstants[index].Get());
}

Result<ConstantBlock*> RendererGpu::TranslucencyVolumeMarkConstantBlock(SceneBuffers& scene,
                                                                        usize index,
                                                                        bool view) noexcept {
    Array<UniquePtr<ConstantBlock>>& blocks =
        view ? scene.translucencyVolumeMarkViewConstants : scene.translucencyVolumeMarkConstants;
    while (blocks.Size() <= index) {
        auto block = UniquePtr<ConstantBlock>::TryMake(
            *allocator_, *allocator_,
            view ? shader::ShaderParameterLayoutOf<render::ViewConstants>()
                 : shader::ShaderParameterLayoutOf<render::TranslucencyVolumeMarkConstants>(),
            ConstantBlockLifetime::PerFrame);
        if (!block || !block.Value()->Initialize() || !blocks.TryPushBack(Move(block.Value()))) {
            return Result<ConstantBlock*>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<ConstantBlock*>::Success(blocks[index].Get());
}

TranslucencyLightingVolumeHistory*
RendererGpu::TranslucencyLightingVolumeHistoryOf(SceneBuffers& scene, ViewId view) noexcept {
    for (TranslucencyLightingVolumeViewEntry& entry : scene.translucencyLightingVolumeViews) {
        if (entry.view == view) {
            return &entry.history;
        }
    }

    TranslucencyLightingVolumeViewEntry added;
    added.view = view;
    if (auto pushed = scene.translucencyLightingVolumeViews.TryPushBack(added); !pushed) {
        Log::Error(LogRenderer,
                   "Translucency lighting volume history of view {Index} could not be added: "
                   "{Error}; its bounds are not kept",
                   view.slot.index, ErrorCodeName(pushed.Error()));
        return nullptr;
    }

    return &scene.translucencyLightingVolumeViews[scene.translucencyLightingVolumeViews.Size() - 1]
                .history;
}

Result<ConstantBlock*> RendererGpu::CloudShadowSamplingConstantBlock(SceneBuffers& scene,
                                                                     usize index) noexcept {
    while (scene.cloudShadowSamplingConstants.Size() <= index) {
        auto block = UniquePtr<ConstantBlock>::TryMake(
            *allocator_, *allocator_,
            shader::ShaderParameterLayoutOf<render::CloudShadowSamplingConstants>(),
            ConstantBlockLifetime::PerFrame);
        if (!block || !block.Value()->Initialize() ||
            !scene.cloudShadowSamplingConstants.TryPushBack(Move(block.Value()))) {
            return Result<ConstantBlock*>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<ConstantBlock*>::Success(scene.cloudShadowSamplingConstants[index].Get());
}

Result<ConstantBlock*> RendererGpu::ForwardSsrConstantBlock(SceneBuffers& scene,
                                                            usize index) noexcept {
    while (scene.forwardSsrConstants.Size() <= index) {
        auto block = UniquePtr<ConstantBlock>::TryMake(
            *allocator_, *allocator_,
            shader::ShaderParameterLayoutOf<render::ForwardScreenSpaceReflectionConstants>(),
            ConstantBlockLifetime::PerFrame);
        if (!block || !block.Value()->Initialize() ||
            !scene.forwardSsrConstants.TryPushBack(Move(block.Value()))) {
            return Result<ConstantBlock*>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<ConstantBlock*>::Success(scene.forwardSsrConstants[index].Get());
}

Result<ConstantBlock*> RendererGpu::SkyAtmosphereConstantBlock(SceneBuffers& scene,
                                                               usize index) noexcept {
    while (scene.skyAtmosphereConstants.Size() <= index) {
        auto block = UniquePtr<ConstantBlock>::TryMake(
            *allocator_, *allocator_,
            shader::ShaderParameterLayoutOf<render::SkyAtmosphereConstants>(),
            ConstantBlockLifetime::PerFrame);
        if (!block || !block.Value()->Initialize() ||
            !scene.skyAtmosphereConstants.TryPushBack(Move(block.Value()))) {
            return Result<ConstantBlock*>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<ConstantBlock*>::Success(scene.skyAtmosphereConstants[index].Get());
}

void RendererGpu::ApplyMaxAnisotropy(graphics::Device& device) noexcept {
    const uint32 wanted = renderer_->GetMaxAnisotropy();
    if (wanted == 0) {
        return;
    }

    const uint32 effective =
        graphics::ClampDeviceMaxAnisotropy(wanted, device.Caps().limits.samplerAnisotropy);
    if (device.DefaultMaxAnisotropy() == effective || refusedMaxAnisotropy_ == wanted) {
        return;
    }

    auto applied = device.SetDefaultMaxAnisotropy(wanted);
    if (applied) {
        refusedMaxAnisotropy_ = 0;
        return;
    }

    if (applied.Error() == ErrorCode::Busy) {
        return;
    }

    refusedMaxAnisotropy_ = wanted;
    Log::Warning(LogRenderer,
                 "render.max_anisotropy {Value} was not applied to the device: {Error}; samplers "
                 "keep the default max anisotropy {Current}",
                 wanted, ErrorCodeName(applied.Error()), device.DefaultMaxAnisotropy());
}

bool RendererGpu::RoughRefractionUsable(const graphics::Device& device) noexcept {
    if (SupportsRoughRefraction(device)) {
        return true;
    }

    if (!roughRefractionUnsupportedReported_) {
        roughRefractionUnsupportedReported_ = true;
        Log::Warning(LogRenderer,
                     "Renderer draws refraction without blur (render.refraction.blur is on): the "
                     "device cannot blend RG16Float and R16Float targets with different "
                     "operations");
    }

    return false;
}

void RendererGpu::DecideMsaaSampleCount(const graphics::Device& device) noexcept {
    if (msaaDecided_) {
        return;
    }

    msaaDecided_ = true;
    msaaSamples_ = 1;
    if (desc_.msaaSampleCount <= 1) {
        return;
    }

    // 장치·형식 판정(낮추면 SelectMsaaSampleCount가 이유와 함께 Warning을 남긴다)이다.
    const uint32 selected = SelectMsaaSampleCount(device, sceneDepthFormat_, desc_.msaaSampleCount);
    if (selected <= 1) {
        return;
    }

    // 그 수의 resolve·표본별 PS가 엔진 집합에 있어야 한다(조용히 다른 수로 그리지 않는다). 2·4
    // 퍼뮤테이션은 함께 쿠킹되므로 더 낮은 수는 시도하지 않고 1이다. 볼륨 구름 합성 표본별
    // 판(44.5f절 VC6g)은 구름 셰이더가 열렸을 때만 본다(옛 쿠킹은 구름을 그리지 않는다 — Error 한
    // 번).
    const bool cloudComposeMissing =
        volumetricCloud_.IsOpen() && volumetricCloud_.compose.For(selected) == nullptr;
    const char* missing = !msaaResolveOpen_                           ? "MSAA resolve"
                          : heightFog_.pixel.For(selected) == nullptr ? "height fog sample rate"
                          : skyAtmosphere_.pass.For(selected) == nullptr
                              ? "sky atmosphere sample rate"
                          : distortion_.pixel.For(selected) == nullptr ? "distortion sample rate"
                          : sceneColorCopy_.pixel.For(selected) == nullptr ? "scene color copy MSAA"
                          : translucencyCompose_.pixel.For(selected) == nullptr
                              ? "translucency composition sample rate"
                          : translucentHoldout_.init.For(selected) == nullptr ||
                                  translucentHoldout_.compose.For(selected) == nullptr
                              ? "translucent holdout sample rate"
                          : cloudComposeMissing ? "volumetric cloud compose sample rate"
                                                : nullptr;
    if (missing != nullptr) {
        Log::Warning(LogRenderer,
                     "Renderer MSAA {Samples}x falls back to 1 sample: the {Shader} shaders are "
                     "not open (recook the engine shaders or the device lacks sample rate "
                     "shading)",
                     selected, StringView(missing));
        return;
    }

    msaaSamples_ = selected;
    if (!desc_.depthPrepass) {
        Log::Info(LogRenderer,
                  "Renderer MSAA {Samples}x: Forward+ views draw the depth prepass although "
                  "render.depth_prepass is off",
                  selected);
    }
}

void RendererGpu::SetPositionPassState(graphics::PipelineDesc& state, MeshPass pass,
                                       graphics::CullMode cull, uint32 sampleCount,
                                       const CustomDepthStencil& customStencil) const noexcept {
    const bool shadowDepth = pass == MeshPass::ShadowDepth;
    const bool virtualShadow = IsVirtualShadowPass(pass);
    // depth prepass는 깊이 전용이다(색 attachment 없음 — 기본값 RGBA8 하나를 지운다). velocity는
    // 장면 velocity 하나에 쓰고 깊이를 GreaterEqual로 읽기만 한다(22.9절 RA8).
    if (pass == MeshPass::Velocity) {
        state.colorTargetCount = 1;
        state.colorFormats[0] = sceneVelocityFormat_;
        state.depthStencil = DepthRead();
    } else if (shadowDepth) {
        // 그림자 depth는 보통 Z다(26.6절 — LessEqual·쓰기, atlas 형식).
        state.colorTargetCount = 0;
        state.depthStencil = ShadowDepthState();
    } else if (virtualShadow) {
        // 가상 그림자의 풀: 붙인 대상이 없고 PS가 풀에 직접 쓴다.
        state.colorTargetCount = 0;
        state.depthStencil = graphics::DepthStencilState{};
    } else if (pass == MeshPass::Wireframe || pass == MeshPass::LightmapDensity) {
        // 보기 모드 pass(42.5c절 RN6c, Ignis 14.19.3절): 장면 색 하나, 깊이 시험·쓰기다(UE
        // Wireframe base pass — 따로 지운 깊이에 쓴다).
        state.colorTargetCount = 1;
        state.colorFormats[0] = RendererSceneColorFormat;
        state.depthStencil = DepthReadWrite();
    } else if (IsEditorMeshPass(pass)) {
        // 편집 hit proxy(RGBA8 id·섹션)·선택 깊이(R8 선택 코드)다(49.4·49.5절 SP-RN2).
        SetEditorMeshPassTargets(state, pass);
    } else {
        state.colorTargetCount = 0;
        state.depthStencil = DepthOnlyStateFor(pass, customStencil);
    }

    state.depthFormat = shadowDepth     ? RendererShadowAtlasFormat
                        : virtualShadow ? graphics::PixelFormat::Unknown
                                        : sceneDepthFormat_;
    state.sampleCount = sampleCount;
    state.raster = RasterFor(cull);
    if (pass == MeshPass::Wireframe) {
        state.raster.fillMode = graphics::FillMode::Wireframe;
    }

    state.drawConstantBytes = sizeof(MeshDrawConstants);
    state.bindings = virtualShadow ? ShadowMaterialBindingNames() : MeshPassBindingNames();
}

Result<graphics::PipelineHandle>
RendererGpu::PipelineFor(PipelineCache& cache, MeshPass pass, graphics::CullMode cull,
                         uint32 stride, uint32 sampleCount,
                         const CustomDepthStencil& customStencil) noexcept {
    for (const PipelineKey& key : pipelines_) {
        if (key.pass == pass && key.cull == cull && key.stride == stride &&
            key.sampleCount == sampleCount && key.customStencil == customStencil) {
            return Result<graphics::PipelineHandle>::Success(key.pipeline);
        }
    }

    // 위치 전용 pass의 정점 배치: location 0 Float3 stream 하나(22.5절). 파이프라인 캐시가 배치를
    // 키로 복사한다.
    graphics::VertexAttribute attribute;
    attribute.location = RenderMeshPositionLocation;
    attribute.format = graphics::VertexFormat::Float3;
    graphics::VertexStream stream;
    stream.stride = stride;
    // 편집 pass(49.4·49.5절 SP-RN2)는 Static 입력(0) 엔진 셰이더다.
    const PassShaders& shaders = pass == MeshPass::Velocity      ? velocityShaders_
                                 : pass == MeshPass::ShadowDepth ? shadowShaders_
                                 : pass == MeshPass::VirtualShadowDepth
                                     ? virtualShadowDepthShaders_[0]
                                 : pass == MeshPass::Wireframe ? wireframeShaders_
                                 : IsEditorMeshPass(pass)      ? EditorPassShaders(pass, 0)
                                                               : depthShaders_;
    GraphicsPipelineRequest request;
    request.set = shaders_;
    request.vertexEntry = shaders.vertexEntry;
    request.pixelEntry = shaders.pixelEntry;
    request.state.layout.attributes = Span<const graphics::VertexAttribute>(&attribute, 1);
    request.state.layout.streams = Span<const graphics::VertexStream>(&stream, 1);
    SetPositionPassState(request.state, pass, cull, sampleCount, customStencil);
    auto pipeline = cache.FindOrCreate(request);
    if (!pipeline) {
        Log::Error(LogRenderer, "Renderer {Pass} pipeline could not be created: {Error}",
                   PositionPassLabel(pass), ErrorCodeName(pipeline.Error()));
        return pipeline;
    }

    if (auto pushed = pipelines_.TryPushBack(
            PipelineKey{pass, cull, stride, sampleCount, customStencil, pipeline.Value()});
        !pushed) {
        return Result<graphics::PipelineHandle>::Failure(pushed.Error());
    }

    return pipeline;
}

void RendererGpu::ReportLightmapDensityMissing(MaterialGpu& material) noexcept {
    if (material.lightmapDensityMissingReported) {
        return;
    }

    material.lightmapDensityMissingReported = true;
    Log::Error(LogRenderer,
               "Render material {Index}:{Generation} has no Lightmap Density shaders (recook it "
               "with development shaders); Lightmap Density views draw it without its opacity mask "
               "and world position offset",
               material.id.slot.index, material.id.slot.generation);
}

bool RendererGpu::HasLightmapDensityShaders() const noexcept {
    bool open = true;
    for (const bool input : lightmapDensityOpen_) {
        open = open && input;
    }

    return open;
}

Optional<RendererGpu::DeformedMeshInput>
RendererGpu::DeformedInputOf(const InstanceBatch& batch, const RenderMesh* mesh) noexcept {
    if (batch.splineMesh) {
        return DeformedMeshInput::Spline;
    }

    if (batch.skinRow == NoSkinRow) {
        return NullOpt;
    }

    // 천 섹션은 morph 없이 그린다(38.5e절 RS12e).
    if (mesh != nullptr && FindRenderClothSection(*mesh, batch.section) != nullptr) {
        return DeformedMeshInput::Cloth;
    }

    return mesh != nullptr && mesh->morphTargetCount != 0 ? DeformedMeshInput::Morph
                                                          : DeformedMeshInput::Skinned;
}

Result<graphics::PipelineHandle> RendererGpu::VertexInputPositionPipelineFor(
    PipelineCache& cache, MeshPass pass, graphics::CullMode cull,
    const MaterialVertexLayout& layout, uint32 sampleCount, const PassShaders& shaders,
    StringView input, const CustomDepthStencil& customStencil) noexcept {
    GraphicsPipelineRequest request;
    request.set = shaders_;
    request.vertexEntry = shaders.vertexEntry;
    request.pixelEntry = shaders.pixelEntry;
    request.state.layout.attributes =
        Span<const graphics::VertexAttribute>(layout.attributes, layout.attributeCount);
    request.state.layout.streams =
        Span<const graphics::VertexStream>(layout.streams, layout.streamCount);
    SetPositionPassState(request.state, pass, cull, sampleCount, customStencil);
    auto pipeline = cache.FindOrCreate(request);
    if (!pipeline && !input.IsEmpty()) {
        Log::Error(LogRenderer, "Renderer {Input} {Pass} pipeline could not be created: {Error}",
                   input, PositionPassLabel(pass), ErrorCodeName(pipeline.Error()));
    }

    return pipeline;
}

Result<uint32> RendererGpu::AddMorphGatherPasses(graphics::Device& device,
                                                 RenderHandleTable& handles, RenderGraph& graph,
                                                 PipelineCache& cache, const MorphFrameData& morph,
                                                 GraphBufferView deltas,
                                                 Array<ImportedBuffer>& imported,
                                                 Span<uint32> skinRecords) noexcept {
    (void)device;
    // 그리지 않을 행이다(레코드를 지운다 — 그리기가 건너뛴다).
    const auto dropRow = [&](uint32 row) noexcept {
        if (row < skinRecords.Size()) {
            skinRecords[row] = NoSkinRecord;
        }
    };
    graphics::PipelineHandle pipeline;
    if (shaders_ != nullptr) {
        if (auto entry =
                shaders_->FindEntry(MorphGatherComputeType.hash, shader::NoVertexInputType, 0)) {
            ComputePipelineRequest request;
            request.set = shaders_;
            request.computeEntry = entry.Value();
            request.state.drawConstantBytes = sizeof(MorphGatherConstants);
            request.state.bindings.bufferViews[MorphGatherOffsetsSlot] = MorphOffsetsName;
            request.state.bindings.bufferViews[MorphGatherEntriesSlot] = MorphEntriesName;
            request.state.bindings.bufferViews[MorphGatherWeightsSlot] = MorphWeightsName;
            request.state.bindings.writableBuffers[MorphGatherDeltasSlot] = MorphDeltasOutName;
            if (auto created = cache.FindOrCreate(request)) {
                pipeline = created.Value();
            }
        }
    }

    if (pipeline.IsNull()) {
        if (!morphGatherFailureReported_) {
            morphGatherFailureReported_ = true;
            Log::Error(LogRenderer, "The morph gather shader is missing from the engine shader set "
                                    "or its pipeline could not be created; morph meshes are not "
                                    "drawn (reported once)");
        }

        for (const MorphGatherJob& job : morph.jobs) {
            dropRow(job.row);
        }

        return Result<uint32>::Success(0u);
    }

    graphics::BufferDesc weightsDesc;
    weightsDesc.size = morph.weights.Size() * sizeof(float);
    weightsDesc.usage = graphics::BufferUsage::ShaderRead;
    auto weights = graph.CreateBuffer(weightsDesc, "MorphWeights");
    if (!weights) {
        return Result<uint32>::Failure(weights.Error());
    }

    if (auto uploaded = graph.UploadBuffer(
            weights.Value(), Span<const uint8>(reinterpret_cast<const uint8*>(morph.weights.Data()),
                                               weightsDesc.size));
        !uploaded) {
        return Result<uint32>::Failure(uploaded.Error());
    }

    graphics::BufferViewDesc weightsView;
    weightsView.format = graphics::PixelFormat::R32Float;
    auto weightsRead = graph.CreateBufferView(weights.Value(), weightsView);
    if (!weightsRead) {
        return Result<uint32>::Failure(weightsRead.Error());
    }

    const RenderMeshTable& meshes = renderer_->Meshes();
    uint32 passes = 0;
    for (const MorphGatherJob& job : morph.jobs) {
        const RenderMesh* mesh = meshes.Find(job.mesh);
        if (mesh == nullptr) {
            dropRow(job.row);
            continue;
        }

        const RenderHandle offsetsHandle{mesh->morphOffsets.buffer.slot};
        const RenderHandle entriesHandle{mesh->morphEntries.buffer.slot};
        auto offsetsState = handles.State(offsetsHandle);
        auto entriesState = handles.State(entriesHandle);
        if (!offsetsState || !entriesState || offsetsState.Value() != RenderResourceState::Ready ||
            entriesState.Value() != RenderResourceState::Ready) {
            ReportMeshState(job.mesh, !offsetsState || !entriesState ? RenderResourceState::Failed
                                      : offsetsState.Value() != RenderResourceState::Ready
                                          ? offsetsState.Value()
                                          : entriesState.Value());
            dropRow(job.row);
            continue;
        }

        auto offsets = ImportBufferOnce(graph, imported, offsetsHandle, "MorphOffsets");
        auto entries = ImportBufferOnce(graph, imported, entriesHandle, "MorphEntries");
        if (!offsets || !entries) {
            return Result<uint32>::Failure(!offsets ? offsets.Error() : entries.Error());
        }

        graphics::BufferViewDesc offsetsDesc;
        offsetsDesc.format = graphics::PixelFormat::R32Uint;
        graphics::BufferViewDesc entriesDesc;
        entriesDesc.format = graphics::PixelFormat::RGBA32Uint;
        auto offsetsView = graph.CreateBufferView(offsets.Value(), offsetsDesc);
        auto entriesView = graph.CreateBufferView(entries.Value(), entriesDesc);
        if (!offsetsView || !entriesView) {
            return Result<uint32>::Failure(!offsetsView ? offsetsView.Error()
                                                        : entriesView.Error());
        }

        MorphGatherDispatch dispatch;
        dispatch.pipeline = pipeline;
        dispatch.offsets = offsetsView.Value();
        dispatch.entries = entriesView.Value();
        dispatch.weights = weightsRead.Value();
        dispatch.deltas = deltas;
        dispatch.constants.counts = {job.vertexCount, job.morphCount, job.weightFirst,
                                     job.deltaFirst};
        dispatch.constants.sources = {
            static_cast<uint32>(mesh->morphOffsets.offset / RenderMorphOffsetBytes),
            static_cast<uint32>(mesh->morphEntries.offset / RenderMorphEntryBytes), 0u, 0u};
        dispatch.groups = WrapGroupCount(GroupsFor(job.vertexCount, MorphGatherGroupSize));
        GraphPassAccesses accesses(graph);
        accesses.BufferView(dispatch.offsets, graphics::ResourceAccess::SrvCompute)
            .BufferView(dispatch.entries, graphics::ResourceAccess::SrvCompute)
            .BufferView(dispatch.weights, graphics::ResourceAccess::SrvCompute)
            .BufferView(dispatch.deltas, graphics::ResourceAccess::UavCompute);
        auto added = graph.AddPass(
            MorphGatherPassName, GraphPassKind::Compute, GraphPassFlags::None, accesses,
            [dispatch](GraphPassContext& pass) noexcept { ExecuteMorphGather(pass, dispatch); });
        if (!added) {
            return Result<uint32>::Failure(added.Error());
        }

        ++passes;
    }

    return Result<uint32>::Success(passes);
}

uint32 RendererGpu::SkinRecordOf(uint32 row) const noexcept {
    if (row == NoSkinRow) {
        return 0u;
    }

    return row < frameSkinRecords_.Size() ? frameSkinRecords_[row] : NoSkinRecord;
}

uint32 RendererGpu::SkinRecordOf(uint32 row, const RenderMesh* mesh,
                                 uint32 section) const noexcept {
    if (row == NoSkinRow || mesh == nullptr || FindRenderClothSection(*mesh, section) == nullptr) {
        return SkinRecordOf(row);
    }

    // 천 섹션은 천 묶음만 쓴다: 천 레코드를 못 만든 프레임·묶음이 없는 섹션은 그리지 않는다(행
    // 레코드의 w는 천 헤더가 아니다). morph 자료가 준비되지 않아 지운 행 레코드와는 무관하다(천
    // 섹션은 morph를 쓰지 않는다 — UE도 천 섹션을 그린다). records는 (행, section) 오름차순이다.
    uint32 record = NoSkinRecord;
    if (frameClothReady_) {
        usize low = 0;
        usize high = frameCloth_.records.Size();
        while (low < high) {
            const usize middle = low + (high - low) / 2;
            const ClothSectionRecord& entry = frameCloth_.records[middle];
            if (entry.row < row || (entry.row == row && entry.section < section)) {
                low = middle + 1;
            } else {
                high = middle;
            }
        }

        if (low < frameCloth_.records.Size() && frameCloth_.records[low].row == row &&
            frameCloth_.records[low].section == section) {
            record = frameCloth_.records[low].record;
        }
    }

    return record;
}

Result<uint32> RendererGpu::AddClothDeformPasses(RenderHandleTable& handles, RenderGraph& graph,
                                                 PipelineCache& cache, GraphBufferView simData,
                                                 GraphBufferView vertices,
                                                 Array<ImportedBuffer>& imported) noexcept {
    const RenderMeshTable& meshes = renderer_->Meshes();
    // 그리지 않을 천 섹션이다(레코드를 지운다 — 그리기가 건너뛴다).
    const auto dropSection = [&](const ClothDeformJob& job) noexcept {
        const RenderMesh* mesh = meshes.Find(job.mesh);
        if (mesh == nullptr || job.clothSection >= mesh->clothSections.Size()) {
            return;
        }

        const uint32 section = mesh->clothSections[job.clothSection].section;
        for (ClothSectionRecord& record : frameCloth_.records) {
            if (record.row == job.row && record.section == section) {
                record.record = NoSkinRecord;
            }
        }
    };
    graphics::PipelineHandle pipeline;
    if (shaders_ != nullptr) {
        if (auto entry =
                shaders_->FindEntry(ClothDeformComputeType.hash, shader::NoVertexInputType, 0)) {
            ComputePipelineRequest request;
            request.set = shaders_;
            request.computeEntry = entry.Value();
            request.state.drawConstantBytes = sizeof(ClothDeformConstants);
            request.state.bindings.bufferViews[ClothDeformMappingsSlot] = ClothMappingsName;
            request.state.bindings.bufferViews[ClothDeformSimDataSlot] = ClothSimDataName;
            request.state.bindings.writableBuffers[ClothDeformVerticesSlot] = ClothVerticesOutName;
            if (auto created = cache.FindOrCreate(request)) {
                pipeline = created.Value();
            }
        }
    }

    if (pipeline.IsNull()) {
        if (!clothDeformFailureReported_) {
            clothDeformFailureReported_ = true;
            Log::Error(LogRenderer, "The cloth deform shader is missing from the engine shader set "
                                    "or its pipeline could not be created; cloth sections are not "
                                    "drawn (reported once)");
        }

        for (const ClothDeformJob& job : frameCloth_.jobs) {
            dropSection(job);
        }

        return Result<uint32>::Success(0u);
    }

    uint32 passes = 0;
    for (const ClothDeformJob& job : frameCloth_.jobs) {
        const RenderMesh* mesh = meshes.Find(job.mesh);
        if (mesh == nullptr || job.clothSection >= mesh->clothSections.Size()) {
            dropSection(job);
            continue;
        }

        const RenderMeshClothSection& cloth = mesh->clothSections[job.clothSection];
        const RenderHandle mappingsHandle{cloth.mappingsBuffer.slot};
        auto mappingsState = handles.State(mappingsHandle);
        if (!mappingsState || mappingsState.Value() != RenderResourceState::Ready) {
            ReportMeshState(job.mesh,
                            !mappingsState ? RenderResourceState::Failed : mappingsState.Value());
            dropSection(job);
            continue;
        }

        auto mappings = ImportBufferOnce(graph, imported, mappingsHandle, "ClothMappings");
        if (!mappings) {
            return Result<uint32>::Failure(mappings.Error());
        }

        graphics::BufferViewDesc mappingsDesc;
        mappingsDesc.format = graphics::PixelFormat::R32Uint;
        auto mappingsView = graph.CreateBufferView(mappings.Value(), mappingsDesc);
        if (!mappingsView) {
            if (mappingsView.Error() == ErrorCode::OutOfMemory) {
                return Result<uint32>::Failure(mappingsView.Error());
            }

            // 그 섹션만 그리지 않는다(메시 버퍼가 typed buffer 상한을 넘는 등 — 결정 6, Error 한
            // 번).
            if (!clothMappingViewReported_) {
                clothMappingViewReported_ = true;
                Log::Error(LogRenderer,
                           "Render mesh {Index}:{Generation} cloth mappings could not be viewed "
                           "({Error}); its cloth sections are not drawn (reported once)",
                           job.mesh.slot.index, job.mesh.slot.generation,
                           ErrorCodeName(mappingsView.Error()));
            }

            dropSection(job);
            continue;
        }

        ClothDeformDispatch dispatch;
        dispatch.pipeline = pipeline;
        dispatch.mappings = mappingsView.Value();
        dispatch.simData = simData;
        dispatch.vertices = vertices;
        dispatch.constants.counts = {job.vertexCount, job.influenceCount, job.simFirst,
                                     job.outputFirst};
        dispatch.constants.sources = {static_cast<uint32>(cloth.mappingsOffset / sizeof(uint32)),
                                      job.simVertexCount, job.outputQuads, 0u};
        dispatch.groups = WrapGroupCount(GroupsFor(job.vertexCount, ClothDeformGroupSize));
        GraphPassAccesses accesses(graph);
        accesses.BufferView(dispatch.mappings, graphics::ResourceAccess::SrvCompute)
            .BufferView(dispatch.simData, graphics::ResourceAccess::SrvCompute)
            .BufferView(dispatch.vertices, graphics::ResourceAccess::UavCompute);
        auto added = graph.AddPass(
            ClothDeformPassName, GraphPassKind::Compute, GraphPassFlags::None, accesses,
            [dispatch](GraphPassContext& pass) noexcept { ExecuteClothDeform(pass, dispatch); });
        if (!added) {
            return Result<uint32>::Failure(added.Error());
        }

        ++passes;
    }

    return Result<uint32>::Success(passes);
}

void RendererGpu::ReportMeshState(RenderMeshId mesh, RenderResourceState state) noexcept {
    MeshState* known = nullptr;
    for (MeshState& entry : meshStates_) {
        if (entry.mesh == mesh) {
            known = &entry;
        }
    }

    const RenderResourceState previous =
        known != nullptr ? known->state : RenderResourceState::Ready;
    if (previous == state) {
        return;
    }

    if (known != nullptr) {
        known->state = state;
    } else if (auto pushed = meshStates_.TryPushBack(MeshState{mesh, state}); !pushed) {
        // 기록하지 못하면 다음 프레임에 다시 로그한다(상태 변화를 놓치지 않는다).
        (void)pushed;
    }

    if (state == RenderResourceState::Failed) {
        Log::Error(LogRenderer,
                   "Render mesh {Index}:{Generation} buffers failed; its draws are skipped",
                   mesh.slot.index, mesh.slot.generation);
    } else if (state != RenderResourceState::Ready) {
        // 업로드 중(스트리밍)은 정상 상태라 Info다(23.7절 RS0b4b).
        Log::Info(LogRenderer,
                  "Render mesh {Index}:{Generation} buffers are not ready yet; its draws are "
                  "skipped",
                  mesh.slot.index, mesh.slot.generation);
    }
}

RendererGpu::MeshState* RendererGpu::MeshStateOf(RenderMeshId mesh) noexcept {
    for (MeshState& entry : meshStates_) {
        if (entry.mesh == mesh) {
            return &entry;
        }
    }

    if (!meshStates_.TryPushBack(MeshState{mesh, RenderResourceState::Ready, false})) {
        return nullptr;
    }

    return &meshStates_[meshStates_.Size() - 1];
}

Result<void>
RendererGpu::OpenMaterialPass(ShaderSet& vertexSet, uint32 vertexEntry, ShaderSet& pixelSet,
                              uint32 pixelEntry, uint32 textureCount, MaterialPassShaders& out,
                              const shader::ShaderParameterLayout* passLayout) noexcept {
    const shader::ShaderBindingLayout* stages[] = {vertexSet.BindingLayout(vertexEntry),
                                                   pixelSet.BindingLayout(pixelEntry)};
    if (stages[0] == nullptr || stages[1] == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const bool shadowPool =
        passLayout != nullptr &&
        passLayout->structId ==
            shader::ShaderParameterLayoutOf<VirtualShadowDrawParameters>().structId;
    const graphics::PipelineBindingNames names = passLayout == nullptr ? MeshPassBindingNames()
                                                 : shadowPool ? ShadowMaterialBindingNames()
                                                              : PolyteMeshPassBindingNames();
    const auto external = passLayout == nullptr ? &IsMeshPassExternalResource
                          : shadowPool          ? &IsShadowMaterialExternalResource
                                                : &IsPolyteMeshPassExternalResource;
    const char* reason = nullptr;
    auto slotMap = SharedConstantSlotMap::Build(*slots_, stages, &reason);
    if (!slotMap) {
        Log::Error(LogRenderer, "Renderer material shared constant map failed: {Reason}",
                   reason != nullptr ? reason : "no reason");
        return Result<void>::Failure(slotMap.Error());
    }

    // 장면 자원은 RS0a pass와 같은 MeshPassParameters다. 머티리얼 텍스처·샘플러는 지도 밖이고
    // 이름으로 자리를 찾는다(23.5절).
    auto resourceMap =
        ShaderResourceMap::Build(*allocator_, shader::ShaderParameterLayoutOf<MeshPassParameters>(),
                                 stages, names, &reason, external);
    if (!resourceMap) {
        Log::Error(LogRenderer, "Renderer material resource map failed: {Reason}",
                   reason != nullptr ? reason : "no reason");
        return Result<void>::Failure(resourceMap.Error());
    }

    out.passMap.Reset();
    if (passLayout != nullptr) {
        // 위 지도의 자원은 모두 이 지도의 바깥이다. 풀이 없는 형식의 그림자 셰이더는 그 자원을
        // 선언하지 않으므로 지도가 없다.
        auto passMap = BuildPassResourceMap(*allocator_, *passLayout, stages, names, &reason);
        if (!passMap) {
            Log::Error(LogRenderer, "Renderer material pass resource map failed: {Reason}",
                       reason != nullptr ? reason : "no reason");
            return Result<void>::Failure(passMap.Error());
        }

        out.passMap = Move(passMap.Value());
    }

    auto map = UniquePtr<ShaderResourceMap>::TryMake(*allocator_, Move(resourceMap.Value()));
    if (!map || !out.ResetTextureSlots(textureCount)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (uint32 stage = 0; stage < MaterialStageCount; ++stage) {
        const shader::ShaderBindingLayout& layout = *stages[stage];
        out.constantSlots[stage] =
            SlotOrNone(graphics::FindConstantBufferSlot(layout, material::MaterialConstantsName));
        out.sharedWrapSlots[stage] =
            SlotOrNone(graphics::FindSamplerSlot(layout, material::SharedWrapSamplerName));
        out.sharedClampSlots[stage] =
            SlotOrNone(graphics::FindSamplerSlot(layout, material::SharedClampSamplerName));
        out.FindTextureSlots(layout, stage);
        out.FindCollectionSlots(&layout, stage);
    }

    out.vertexSet = &vertexSet;
    out.vertexEntry = vertexEntry;
    out.pixelSet = &pixelSet;
    out.pixelEntry = pixelEntry;
    out.attributeMask = stages[0]->attributeMask;
    out.pixelRenderTargetMask = stages[1]->renderTargetMask;
    out.slotMap = slotMap.Value();
    out.resourceMap = Move(map.Value());
    out.terrainSlots = FindTerrainBindingSlots(*stages[0], *stages[1]);
    static_assert(NoMaterialBindingSlot == 0xFFFF'FFFFu,
                  "MaterialPassShaders static lighting slots start as the none marker");
    for (uint32 index = 0; index < StaticLightingTextureCount; ++index) {
        out.staticLightingSlots.textures[index] =
            SlotOrNone(graphics::FindTextureSlot(*stages[1], StaticLightingTextureNames[index]));
        out.staticLightingSlots.samplers[index] =
            SlotOrNone(graphics::FindSamplerSlot(*stages[1], StaticLightingSamplerNames[index]));
    }

    out.feedbackConstantsSlot = SlotOrNone(
        graphics::FindConstantBufferSlot(*stages[1], VirtualTextureFeedbackConstantsName));
    out.ready = true;
    return Result<void>::Success();
}

Result<void> RendererGpu::OpenMaterialComputePass(ShaderSet& set, uint32 entry,
                                                  const graphics::PipelineBindingNames& names,
                                                  uint32 textureCount,
                                                  MaterialPassShaders& out) noexcept {
    const shader::ShaderBindingLayout* stages[] = {set.BindingLayout(entry)};
    if (stages[0] == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const char* reason = nullptr;
    auto slotMap = SharedConstantSlotMap::Build(*slots_, stages, &reason);
    if (!slotMap) {
        Log::Error(LogRenderer, "Renderer material compute shared constant map failed: {Reason}",
                   reason != nullptr ? reason : "no reason");
        return Result<void>::Failure(slotMap.Error());
    }

    // 장면 자원은 메시 pass와 같은 MeshPassParameters다(23.5절). 쓰기 텍스처는 멤버가 아니라
    // 지도 밖이고 names의 자리다.
    auto resourceMap =
        ShaderResourceMap::Build(*allocator_, shader::ShaderParameterLayoutOf<MeshPassParameters>(),
                                 stages, names, &reason, &IsMeshPassExternalResource);
    if (!resourceMap) {
        Log::Error(LogRenderer, "Renderer material compute resource map failed: {Reason}",
                   reason != nullptr ? reason : "no reason");
        return Result<void>::Failure(resourceMap.Error());
    }

    auto map = UniquePtr<ShaderResourceMap>::TryMake(*allocator_, Move(resourceMap.Value()));
    if (!map || !out.ResetTextureSlots(textureCount)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    // 자리 0이 compute 단계이고 자리 1은 없음이다(MaterialBindStage).
    const shader::ShaderBindingLayout& layout = *stages[0];
    out.constantSlots[0] =
        SlotOrNone(graphics::FindConstantBufferSlot(layout, material::MaterialConstantsName));
    out.sharedWrapSlots[0] =
        SlotOrNone(graphics::FindSamplerSlot(layout, material::SharedWrapSamplerName));
    out.sharedClampSlots[0] =
        SlotOrNone(graphics::FindSamplerSlot(layout, material::SharedClampSamplerName));
    out.constantSlots[1] = NoMaterialBindingSlot;
    out.sharedWrapSlots[1] = NoMaterialBindingSlot;
    out.sharedClampSlots[1] = NoMaterialBindingSlot;
    out.FindTextureSlots(layout, 0);
    out.FindCollectionSlots(&layout, 0);
    out.FindCollectionSlots(nullptr, 1);
    const shader::ShaderBindingLayout noPixelStage(*allocator_);
    out.terrainSlots = FindTerrainBindingSlots(layout, noPixelStage);
    out.feedbackConstantsSlot = NoMaterialBindingSlot;
    out.compute = true;
    out.computeSet = &set;
    out.computeEntry = entry;
    out.vertexSet = nullptr;
    out.pixelSet = nullptr;
    out.attributeMask = 0;
    out.pixelRenderTargetMask = 0;
    out.slotMap = slotMap.Value();
    out.resourceMap = Move(map.Value());
    out.ready = true;
    return Result<void>::Success();
}

void RendererGpu::ReleaseMaterial(graphics::Device& device, MaterialGpu& material) noexcept {
    if (!material.constants.IsNull()) {
        device.Retire(material.constants);
        material.constants = graphics::ConstantBufferHandle{};
    }

    for (CollectionConstants& collection : material.collections) {
        if (!collection.buffer.IsNull()) {
            device.Retire(collection.buffer);
            collection = CollectionConstants{};
        }
    }

    MaterialPassShaders* passes[] = {&material.base,
                                     &material.baseBaked.lightmap,
                                     &material.baseBaked.volume,
                                     &material.gbufferBaked.lightmap,
                                     &material.gbufferBaked.volume,
                                     &material.layeredGBufferBaked.lightmap,
                                     &material.layeredGBufferBaked.volume,
                                     &material.translucentBaked.lightmap,
                                     &material.translucentBaked.volume,
                                     &material.translucentVolumeBaked.lightmap,
                                     &material.translucentVolumeBaked.volume,
                                     &material.waterBaked.lightmap,
                                     &material.waterBaked.volume,
                                     &material.waterGBufferBaked.lightmap,
                                     &material.waterGBufferBaked.volume,
                                     &material.depth};
    for (MaterialPassShaders* pass : passes) {
        pass->resourceMap = UniquePtr<ShaderResourceMap>{};
        pass->passMap = UniquePtr<ShaderResourceMap>{};
        pass->ClearTextureSlots();
        pass->ready = false;
    }

    material.textures.Clear();
    material.sparseVolumeSlots.Clear();
    material.virtualTextureSlots.Clear();
    material.hasDepth = false;
    material.ready = false;
}

void RendererGpu::RetireMaterial(UniquePtr<MaterialGpu>&& material) noexcept {
    // 호출자가 용량을 먼저 확보한다(retiringMaterials_.TryEnsureCapacity) — 실패하지 않는다.
    (void)retiringMaterials_.TryPushBack(
        RetiringMaterial{Move(material), {}, renderer_->FrameNumber()});
}

void RendererGpu::RetireRemovedMaterials() noexcept {
    for (UniquePtr<MaterialGpu>& material : materials_) {
        if (material == nullptr || renderer_->Materials().Find(material->id) != nullptr) {
            continue;
        }

        // 놓을 목록에 담지 못하면 이번 프레임에는 두고 다음 프레임에 다시 시도한다(이번 그래프가
        // 가리킬 수 있는 자원을 바로 놓지 않는다).
        if (!retiringMaterials_.TryEnsureCapacity(retiringMaterials_.Size() + 1)) {
            return;
        }

        RetireMaterial(Move(material));
        material.Reset();
    }
}

void RendererGpu::FlushRetiringMaterials(graphics::Device& device, bool all) noexcept {
    for (usize index = retiringMaterials_.Size(); index > 0; --index) {
        RetiringMaterial& entry = retiringMaterials_[index - 1];
        if (all || entry.frame < renderer_->FrameNumber()) {
            if (entry.state) {
                ReleaseMaterial(device, *entry.state);
            }

            if (!entry.constants.IsNull()) {
                device.Retire(entry.constants);
            }

            (void)retiringMaterials_.TryRemoveAtSwap(index - 1);
        }
    }
}

bool RendererGpu::HasFailedMaterial(RenderMaterialId id) const noexcept {
    const RenderMaterial* const material = renderer_->Materials().Find(id);
    const usize row = id.slot.index;
    if (material == nullptr || row >= materials_.Size() || materials_[row] == nullptr) {
        return false;
    }

    const MaterialGpu& entry = *materials_[row];
    return entry.id == id && entry.revision == material->revision && !entry.ready;
}

bool RendererGpu::IsMaterialRetryable(RenderMaterialId id) const noexcept {
    const RenderMaterial* const material = renderer_->Materials().Find(id);
    return material != nullptr && material->artifact != nullptr && project_ != nullptr &&
           !HasFailedMaterial(id);
}

RendererGpu::MaterialGpu* RendererGpu::PrepareMaterial(graphics::Device& device,
                                                       RenderMaterialId id) noexcept {
    const RenderMaterial* found = renderer_->Materials().Find(id);
    if (found == nullptr || found->artifact == nullptr || project_ == nullptr) {
        return nullptr;
    }

    const usize row = id.slot.index;
    const auto fail = [&id](const char* reason) noexcept -> MaterialGpu* {
        Log::Error(LogRenderer,
                   "Render material {Index}:{Generation} could not be prepared for drawing "
                   "({Reason}); its sections are not drawn",
                   id.slot.index, id.slot.generation, reason);
        return nullptr;
    };

    MaterialGpu* const current =
        row < materials_.Size() && materials_[row] != nullptr && materials_[row]->id == id
            ? materials_[row].Get()
            : nullptr;
    if (current != nullptr && current->revision == found->revision) {
        return current->ready ? current : nullptr;
    }

    // 자리를 잡지 못한 것은 이 revision의 실패로 적지 않는다(다음 프레임에 다시 한다).
    const auto outOfMemory = [this, &id]() noexcept -> MaterialGpu* {
        if (!materialAllocationReported_) {
            Log::Error(LogRenderer,
                       "Render material {Index}:{Generation} GPU state could not be "
                       "allocated; its sections are not drawn",
                       id.slot.index, id.slot.generation);
            materialAllocationReported_ = true;
        }

        return nullptr;
    };

    // 구조가 같으면 연 셰이더를 그대로 두고 값만 바꾼다(45.2.11절 TNR1c0). 옛 상수 버퍼는 같은
    // 그래프의 앞 장면 그리기가 가리킬 수 있어 놓을 목록에 둔다. 준비하지 못한 머티리얼은 까닭이
    // 값이었을 수 있어 아래에서 처음부터 다시 만든다.
    if (current != nullptr && current->ready &&
        current->structureRevision == found->structureRevision) {
        if (!retiringMaterials_.TryEnsureCapacity(retiringMaterials_.Size() + 1)) {
            return outOfMemory();
        }

        materialAllocationReported_ = false;
        current->revision = found->revision;
        // 새 값(텍스처)의 기록 실패는 앞 값의 실패와 다른 일이므로 다시 알린다.
        current->recordFailureReported = false;
        current->textureMismatchReported = false;
        current->virtualTextureMismatchReported = false;
        ++materialValueUpdates_;
        graphics::ConstantBufferHandle replaced;
        if (const char* reason = FillMaterialValues(device, *found, *current, replaced);
            reason != nullptr) {
            current->ready = false;
            return fail(reason);
        }

        if (!replaced.IsNull()) {
            (void)retiringMaterials_.TryPushBack(
                RetiringMaterial{{}, replaced, renderer_->FrameNumber()});
        }

        return current;
    }

    // 구조가 바뀌었거나(또는 그 칸의 머티리얼이 다른 것이면) 옛 자원은 놓을 목록으로 옮기고(같은
    // 그래프의 앞 장면 그리기가 가리킬 수 있다 — RetiringMaterial) 새 자원을 만든다.
    auto made = UniquePtr<MaterialGpu>::TryMake(*allocator_, *allocator_);
    if (!made || (row >= materials_.Size() && !materials_.TryResize(row + 1)) ||
        !retiringMaterials_.TryEnsureCapacity(retiringMaterials_.Size() + 1)) {
        return outOfMemory();
    }

    materialAllocationReported_ = false;
    if (materials_[row] != nullptr) {
        RetireMaterial(Move(materials_[row]));
    }

    materials_[row] = Move(made.Value());
    ++materialBuilds_;

    MaterialGpu* entry = materials_[row].Get();

    // revision마다 한 번 시도한다(실패하면 다음 revision까지 그리지 않는다 — 로그 한 번).
    entry->id = id;
    entry->revision = found->revision;
    entry->structureRevision = found->structureRevision;

    // view shading model mask(32.6.13절 RS9b2b)가 읽는다.
    entry->shadingModels = found->traits.shadingModels;
    // ClearCoat 아래 법선 설정이 렌더러와 다르면 그리지 않는다(32.4절 RS9a2 — 예: /Engine ClearCoat
    // 머티리얼은 늘 끔으로 쿠킹된다).
    if (ClearCoatBottomNormalMismatch(found->traits, desc_.clearCoatBottomNormal)) {
        return fail(desc_.clearCoatBottomNormal
                        ? "it was compiled without the ClearCoat bottom normal setting the "
                          "renderer uses"
                        : "it was compiled with the ClearCoat bottom normal setting the renderer "
                          "does not use");
    }

    // Eye 홍채 법선 설정이 렌더러와 다르면 그리지 않는다(32.10.4절 RS9b5b).
    if (IrisNormalMismatch(found->traits, desc_.irisNormal)) {
        return fail(desc_.irisNormal
                        ? "it was compiled without the iris normal setting the renderer uses"
                        : "it was compiled with the iris normal setting the renderer does not use");
    }

    // Forward+ screen-space 반사 설정이 렌더러와 다르면 그리지 않는다(34.2절 RS10d).
    if (ForwardScreenSpaceReflectionsMismatch(found->traits, desc_.forwardScreenSpaceReflections)) {
        return fail(desc_.forwardScreenSpaceReflections
                        ? "it was compiled without the forward screen space reflection setting the "
                          "renderer uses"
                        : "it was compiled with the forward screen space reflection setting the "
                          "renderer does not use");
    }

    const material::MaterialArtifact& artifact = *found->artifact;
    const uint32 textureCount = static_cast<uint32>(artifact.textures.Size());
    // 경로별 base pass(25.4절 RS2b): Project 라이브러리의 쿠킹 렌더 경로마다 연다(묶음 판정이 경로
    // 안 타입을 모두 요구한다 — RS2a).
    const uint32 renderPaths = project_->Library().Facts().renderPaths;
    // 메시 pass를 여는 정점 입력과 대상이다(38.5a절 RS12a — StaticMesh는 entry, 다른 입력은
    // entry->deformed·terrain·particles).
    shader::VertexInputTypeId meshInput = StaticMeshVertexInputName.hash;
    MaterialGpu* target = entry;
    const auto openBase = [&](const shader::ShaderTypeName& vertexType,
                              const shader::ShaderTypeName& pixelType, MaterialPassShaders& out,
                              uint32 pixelPermutation = 0,
                              uint32 vertexPermutation = 0) noexcept -> const char* {
        auto vertex = project_->FindMaterialEntry(found->bundleId, vertexType.hash, meshInput,
                                                  vertexPermutation);
        auto pixel = project_->FindMaterialEntry(found->bundleId, pixelType.hash, meshInput,
                                                 pixelPermutation);
        if (!vertex || !pixel) {
            return "base pass shaders are missing from the project shader set";
        }

        if (!OpenMaterialPass(*project_, vertex.Value(), *project_, pixel.Value(), textureCount,
                              out)) {
            return "base pass binding maps could not be built";
        }

        return nullptr;
    };

    // DeferredDecal 머티리얼은 decal PS만 연다(30.5절 RS7d2 — 메시 pass 타입이 없다).
    const bool decal = found->traits.domain == MaterialDomain::DeferredDecal;
    if (decal) {
        if (const char* reason =
                PrepareDecalPasses(device, *found, textureCount, renderPaths, *entry)) {
            return fail(reason);
        }

        if (project_->Library().Facts().rayHitMaterials && RayDecalPassNeeded(found->traits)) {
            if (const char* reason = PrepareRayDecalPass(*found, textureCount, *entry)) {
                return fail(reason);
            }
        }
    }

    // LightFunction 머티리얼은 광원 함수 atlas slot PS만 연다(32.14.7절 RS9e4 — 메시 pass 타입이
    // 없다).
    const bool lightFunction = found->traits.domain == MaterialDomain::LightFunction;
    if (lightFunction) {
        if (const char* reason = PrepareLightFunctionPass(*found, textureCount, *entry)) {
            return fail(reason);
        }
    }

    // Volume 머티리얼은 볼륨 안개 voxel화 PS만 연다(40.5i절 VF5 — 메시 pass 타입이 없다).
    const bool volume = found->traits.domain == MaterialDomain::Volume;
    if (volume) {
        if (const char* reason = PrepareVolumetricFogVoxelizePass(*found, textureCount, *entry)) {
            return fail(reason);
        }

        // 구름 추적 PS도 연다(44.5b절 VC2).
        if (const char* reason = PrepareVolumetricCloudPass(*found, textureCount, *entry)) {
            return fail(reason);
        }

        // 경로가 지나는 구름의 CS도 연다(Docs/Design/RayScene 13.9절).
        if (const char* reason = PreparePathTracingCloudPasses(*found, textureCount, *entry)) {
            return fail(reason);
        }

        // 이종 볼륨 CS도 연다(47.5b절 HV2).
        if (const char* reason = PrepareHeterogeneousVolumePass(*found, textureCount, *entry)) {
            return fail(reason);
        }
    }

    // PostProcess 머티리얼은 전체 화면 PS만 연다(51.9.6절 PP6c — 메시 pass 타입이 없다).
    const bool postProcess = found->traits.domain == MaterialDomain::PostProcess;
    if (postProcess) {
        if (const char* reason = PreparePostMaterialPass(*found, textureCount, *entry)) {
            return fail(reason);
        }
    }

    // 메시 pass가 없는 영역이다.
    const bool meshless = decal || lightFunction || volume || postProcess ||
                          found->traits.domain == MaterialDomain::UserInterface;

    // render target에 그리는 pass(Docs/Design/RenderTargetTexture 7.3절)다.
    if (found->quadReady) {
        // 이 pass를 열지 못해도 메시는 그린다. 그리기 요청은 hasTargetDraw를 보고 실패한다.
        if (const char* reason = PrepareTargetDrawPass(*found, textureCount, *entry)) {
            Log::Error(LogRenderer,
                       "Render material {Index}:{Generation} cannot be drawn to render targets "
                       "({Reason})",
                       id.slot.index, id.slot.generation, reason);
        }
    }

    // 메시 pass(투명·물·base·GBuffer·머티리얼 depth·그림자·voxel)를 meshInput으로 target에 연다.
    // 실패 원인 또는 nullptr이다.
    const auto openMeshPasses = [&]() noexcept -> const char* {
        const material::MaterialShaderTraitsFixed traits =
            MaterialTraitsForVertexInput(found->traits, meshInput);
        // 투명 머티리얼(28.3절)은 투명 pass만 연다(base·depth·그림자 타입이 없다).
        const bool translucent = !meshless && TranslucentPassNeeded(traits);
        // 가상 텍스처의 피드백을 적는 퍼뮤테이션이다(VirtualTexture 7.8절). 정적 조명 정책마다
        // 있다.
        const bool feedback = UsesVirtualTextureFeedback(device, traits, 0);
        const uint32 basePixelPermutation =
            StaticLightingFeedbackPermutation(StaticLightingPolicy::None, feedback);
        target->receivesStaticLighting = !meshless && StaticLightingPassNeeded(traits);
        // pass의 정적 조명 정책 셰이더도 연다(30.6.4절 RS7e1·30.6.10절 RS7e4c·30.7절 RS7e5b).
        const auto openBaked =
            [&](StaticLightingPass pass, const shader::ShaderTypeName& vertexType,
                const shader::ShaderTypeName& pixelType, StaticLightingPassShaders& out,
                bool writesFeedback) noexcept -> const char* {
            const shader::ShaderFormatFacts& facts = project_->Library().Facts();
            out.formatIsFull = target->receivesStaticLighting && facts.staticLighting &&
                               !StaticLightingPassFitsFormat(pass, meshInput, facts);
            const auto open = [&](StaticLightingPolicy policy,
                                  MaterialPassShaders& shaders) noexcept -> const char* {
                return StaticLightingPolicyNeeded(pass, policy, traits, meshInput, facts)
                           ? openBase(vertexType, pixelType, shaders,
                                      StaticLightingFeedbackPermutation(policy, writesFeedback),
                                      static_cast<uint32>(policy))
                           : nullptr;
            };
            const char* const reason = open(StaticLightingPolicy::Lightmap, out.lightmap);
            return reason != nullptr ? reason : open(StaticLightingPolicy::Volume, out.volume);
        };
        if (translucent) {
            if (const char* reason = openBase(TranslucentVertexType, TranslucentPixelType,
                                              target->translucent, basePixelPermutation)) {
                return reason;
            }

            if (const char* reason =
                    openBaked(StaticLightingPass::Translucent, TranslucentVertexType,
                              TranslucentPixelType, target->translucentBaked, feedback)) {
                return reason;
            }

            target->hasTranslucent = true;
            // 볼륨 조명 투명 pass(52.12절 TLV6a — Deferred 경로를 쿠킹한 집합만, 묶음 필수
            // pass)다. 없으면 hasTranslucentVolume 거짓이고 Deferred view가 그리기를 뺀다(Error).
            target->translucentVolumeLighting = TranslucentVolumePassNeeded(traits);
            if (target->translucentVolumeLighting &&
                (renderPaths & shader::DeferredShaderRenderPaths) != 0) {
                auto volumeVertex = project_->FindMaterialEntry(
                    found->bundleId, TranslucentVolumeVertexType.hash, meshInput);
                auto volumePixel =
                    project_->FindMaterialEntry(found->bundleId, TranslucentVolumePixelType.hash,
                                                meshInput, basePixelPermutation);
                if (volumeVertex && volumePixel) {
                    if (!OpenMaterialPass(*project_, volumeVertex.Value(), *project_,
                                          volumePixel.Value(), textureCount,
                                          target->translucentVolume)) {
                        return "material translucent volume binding maps could not be built";
                    }

                    if (const char* reason = openBaked(
                            StaticLightingPass::TranslucentVolume, TranslucentVolumeVertexType,
                            TranslucentVolumePixelType, target->translucentVolumeBaked, feedback)) {
                        return reason;
                    }

                    target->hasTranslucentVolume = true;
                }
            }

            // 굴절 머티리얼(28.4절)은 굴절 누적 pass도 연다.
            if (DistortionPassNeeded(traits)) {
                if (const char* reason =
                        openBase(DistortionVertexType, DistortionPixelType, target->distortion)) {
                    return reason;
                }

                target->hasDistortion = true;
            }

            // 반투명 조명 볼륨 voxel 표지(52.11절 TLV5b2 — VS·PS 모두 Project 집합)다. 묶음 필수
            // pass가 아니라 셰이더가 없거나(옛 쿠킹·pixelStorage 없는 형식) 장치에 pixelStorage가
            // 없으면 hasTranslucencyVolumeMark 거짓이다(표지 pass가 그 머티리얼을 뺀다).
            auto markVertex = project_->FindMaterialEntry(
                found->bundleId, TranslucencyVolumeMarkVertexType.hash, meshInput);
            auto markPixel = project_->FindMaterialEntry(
                found->bundleId, TranslucencyVolumeMarkPixelType.hash, meshInput);
            if (markVertex && markPixel && project_->EntryFeaturesSupported(markVertex.Value()) &&
                project_->EntryFeaturesSupported(markPixel.Value())) {
                if (!OpenMaterialPass(*project_, markVertex.Value(), *project_, markPixel.Value(),
                                      textureCount, target->translucencyVolumeMark)) {
                    return "material translucency volume mark binding maps could not be built";
                }

                target->hasTranslucencyVolumeMark = true;
            }

            // 물체별 반투명 그림자 깊이(52.12절 TLV6c2 — 묶음 필수 pass 아님, 없으면 그 머티리얼은
            // 반투명 그림자를 드리우지 않는다)다. 마스크처럼 그림자를 드리우는 반투명(UE
            // CastDynamicShadowAsMasked — 반투명의 castsShadow)은 불투명 그림자가 맡으므로 Fourier
            // map에 그리지 않는다(UE TranslucentLighting.cpp:604).
            target->translucentShadowAsMasked = traits.castsShadow;
            auto shadowVertex = project_->FindMaterialEntry(
                found->bundleId, TranslucentShadowDepthVertexType.hash, meshInput);
            auto shadowPixel = project_->FindMaterialEntry(
                found->bundleId, TranslucentShadowDepthPixelType.hash, meshInput);
            if (!target->translucentShadowAsMasked && shadowVertex && shadowPixel) {
                if (!OpenMaterialPass(*project_, shadowVertex.Value(), *project_,
                                      shadowPixel.Value(), textureCount,
                                      target->translucentShadowDepth)) {
                    return "material translucent shadow depth binding maps could not be built";
                }

                target->hasTranslucentShadowDepth = true;
            }
        }

        // 물 머티리얼(32.13절 RS9d3a)은 경로마다 물 pass만 연다(base·GBuffer·depth 타입이 없다).
        const bool water = !meshless && !translucent && SingleLayerWaterPassNeeded(traits);
        if (water) {
            if ((renderPaths & shader::ShaderRenderPathForwardPlus) != 0) {
                if (const char* reason =
                        openBase(SingleLayerWaterVertexType, SingleLayerWaterForwardPixelType,
                                 target->water, basePixelPermutation)) {
                    return reason;
                }

                if (const char* reason =
                        openBaked(StaticLightingPass::SingleLayerWater, SingleLayerWaterVertexType,
                                  SingleLayerWaterForwardPixelType, target->waterBaked, feedback)) {
                    return reason;
                }
            }

            if ((renderPaths & shader::DeferredShaderRenderPaths) != 0) {
                if (const char* reason =
                        openBase(SingleLayerWaterVertexType, SingleLayerWaterGBufferPixelType,
                                 target->waterGBuffer, basePixelPermutation)) {
                    return reason;
                }

                if (const char* reason = openBaked(
                        StaticLightingPass::SingleLayerWater, SingleLayerWaterVertexType,
                        SingleLayerWaterGBufferPixelType, target->waterGBufferBaked, feedback)) {
                    return reason;
                }
            }

            target->hasWater = true;
        }

        if (!meshless && !translucent && !water &&
            (renderPaths & shader::ShaderRenderPathForwardPlus) != 0) {
            if (const char* reason = openBase(ForwardOpaqueVertexType, ForwardOpaquePixelType,
                                              target->base, basePixelPermutation)) {
                return reason;
            }

            if (const char* reason =
                    openBaked(StaticLightingPass::ForwardOpaque, ForwardOpaqueVertexType,
                              ForwardOpaquePixelType, target->baseBaked, feedback)) {
                return reason;
            }
        }

        // 다층 저장 base pass(LayeredSurface 8.6절)다. 장치가 PS 저장 이미지를 못 쓰면 그 저장을
        // 고르지 않으므로(SelectDeferredStorage) 열지 않는다.
        if (!meshless && !translucent && !water &&
            (renderPaths & shader::ShaderRenderPathDeferredLayered) != 0 &&
            device.Caps().features.pixelStores) {
            const bool layeredFeedback =
                UsesVirtualTextureFeedback(device, traits, LayeredStorageImages);
            if (const char* reason = openBase(LayeredGBufferVertexType, LayeredGBufferPixelType,
                                              target->layeredGBuffer,
                                              StaticLightingFeedbackPermutation(
                                                  StaticLightingPolicy::None, layeredFeedback))) {
                return reason;
            }

            if (const char* reason = openBaked(StaticLightingPass::GBuffer,
                                               LayeredGBufferVertexType, LayeredGBufferPixelType,
                                               target->layeredGBufferBaked, layeredFeedback)) {
                return reason;
            }

            target->layeredUse = GetLayeredMaterialUse(traits.shadingModels, traits.surface);
            target->layeredDepthCompare = traits.usesPdo && target->layeredUse.writesStorage;
        }

        if (!meshless && !translucent && !water &&
            (renderPaths & shader::ShaderRenderPathDeferred) != 0) {
            // GBuffer D 모델 머티리얼은 MRT 4 형식(GLES)에 GBuffer pass가 없다(32.3절 RS9a1 — 결정
            // RN4: Forward+ view에서만 그리고 Deferred view는 기록 때 Error와 함께 뺀다).
            if (!GBufferPassFitsFormat(traits, project_->Library().Facts())) {
                target->gbufferUnsupported = true;
            } else if (const char* reason = openBase(GBufferVertexType, GBufferPixelType,
                                                     target->gbuffer, basePixelPermutation)) {
                return reason;
            } else if (const char* bakedReason =
                           openBaked(StaticLightingPass::GBuffer, GBufferVertexType,
                                     GBufferPixelType, target->gbufferBaked, feedback)) {
                return bakedReason;
            }
        }

        // 머티리얼 depth(21.4절): WPO·마스크·PDO면 머티리얼 VS, 마스크·PDO면 머티리얼 PS, 아니면
        // 엔진 DepthOnlyPixel(엔진 집합 — 파이프라인 요청의 pixelSet)이다.
        // custom depth만 쓰는 물·반투명도 같은 셰이더다(51.9.5절 PP6b).
        if (!meshless && CustomDepthMaterialNeeded(traits)) {
            auto depthVertex =
                project_->FindMaterialEntry(found->bundleId, DepthPassVertexType.hash, meshInput);
            const bool materialPixel = CustomDepthPixelNeeded(traits);
            ShaderSet& pixelSet = materialPixel ? *project_ : *shaders_;
            auto depthPixel =
                materialPixel
                    ? project_->FindMaterialEntry(found->bundleId, DepthPassPixelType.hash,
                                                  meshInput)
                    : shaders_->FindEntry(DepthOnlyPixelType.hash, shader::NoVertexInputType);
            if (!depthVertex || !depthPixel) {
                return "material depth shaders are missing";
            }

            if (!OpenMaterialPass(*project_, depthVertex.Value(), pixelSet, depthPixel.Value(),
                                  textureCount, target->depth)) {
                return "material depth binding maps could not be built";
            }

            target->hasDepth = true;
        }

        // 머티리얼 velocity(53.5절 FU5·54.6절 TS5a): 마스크·WPO·PDO·temporal 반응성, velocity를 켠
        // 반투명과 엔진 기본 머티리얼이다(VS·PS 모두 Project 집합). 움직이지 않는 지형에는 셰이더가
        // 없다(45.2.6절).
        if (!meshless && meshInput != TerrainVertexInputName.hash &&
            (traits.engineDefaultMaterial || VelocityMaterialNeeded(traits))) {
            auto velocityVertex = project_->FindMaterialEntry(
                found->bundleId, VelocityMaterialVertexType.hash, meshInput);
            auto velocityPixel = project_->FindMaterialEntry(
                found->bundleId, VelocityMaterialPixelType.hash, meshInput);
            if (!velocityVertex || !velocityPixel) {
                return "material velocity shaders are missing";
            }

            if (!OpenMaterialPass(*project_, velocityVertex.Value(), *project_,
                                  velocityPixel.Value(), textureCount, target->velocity)) {
                return "material velocity binding maps could not be built";
            }

            target->hasVelocity = true;
        }

        // 머티리얼 그림자 depth(26.5절): WPO·마스크와 엔진 기본 머티리얼이다(VS·PS 모두 Project
        // 집합).
        if (!meshless && (traits.engineDefaultMaterial || ShadowDepthMaterialNeeded(traits))) {
            auto shadowVertex =
                project_->FindMaterialEntry(found->bundleId, ShadowDepthVertexType.hash, meshInput);
            auto shadowPixel =
                project_->FindMaterialEntry(found->bundleId, ShadowDepthPixelType.hash, meshInput);
            if (!shadowVertex || !shadowPixel) {
                return "material shadow depth shaders are missing";
            }

            if (!OpenMaterialPass(
                    *project_, shadowVertex.Value(), *project_, shadowPixel.Value(), textureCount,
                    target->shadow,
                    &shader::ShaderParameterLayoutOf<VirtualShadowDrawParameters>())) {
                return "material shadow depth binding maps could not be built";
            }

            target->hasShadow = true;
        }

        // WPO 머티리얼의 편집 Wireframe(42.5c절 RN6c — VS·PS 모두 Project 집합, 묶음 필수
        // pass)이다.
        if (!meshless && WireframeMaterialNeeded(traits)) {
            auto wireVertex = project_->FindMaterialEntry(
                found->bundleId, WireframeMaterialVertexType.hash, meshInput);
            auto wirePixel = project_->FindMaterialEntry(
                found->bundleId, WireframeMaterialPixelType.hash, meshInput);
            if (!wireVertex || !wirePixel) {
                return "material wireframe shaders are missing";
            }

            if (!OpenMaterialPass(*project_, wireVertex.Value(), *project_, wirePixel.Value(),
                                  textureCount, target->wireframe)) {
                return "material wireframe binding maps could not be built";
            }

            target->hasWireframe = true;
        }

        // 마스크나 WPO 머티리얼의 Lightmap Density(Ignis 14.19.3절)다. 개발 전용 셰이더라 없어도
        // 묶음은 완전하다(그 view가 Error 한 번과 함께 엔진 셰이더로 그린다).
        if (!meshless && LightmapDensityMaterialNeeded(traits)) {
            auto densityVertex = project_->FindMaterialEntry(
                found->bundleId, LightmapDensityMaterialVertexType.hash, meshInput);
            auto densityPixel = project_->FindMaterialEntry(
                found->bundleId, LightmapDensityMaterialPixelType.hash, meshInput);
            if (densityVertex && densityPixel) {
                if (!OpenMaterialPass(*project_, densityVertex.Value(), *project_,
                                      densityPixel.Value(), textureCount,
                                      target->lightmapDensity)) {
                    return "material lightmap density binding maps could not be built";
                }

                target->hasLightmapDensity = true;
            }
        }

        // 편집 hit proxy·선택 깊이(49.4·49.5절 SP-RN2 — 마스크·양면·WPO·PDO 머티리얼, VS·PS 모두
        // Project 집합, 묶음 필수 pass)다.
        if (!meshless && HitProxyMaterialNeeded(traits)) {
            auto proxyVertex = project_->FindMaterialEntry(
                found->bundleId, HitProxyMaterialVertexType.hash, meshInput);
            auto proxyPixel = project_->FindMaterialEntry(
                found->bundleId, HitProxyMaterialPixelType.hash, meshInput);
            auto selectionPixel = project_->FindMaterialEntry(
                found->bundleId, EditorSelectionMaterialPixelType.hash, meshInput);
            if (!proxyVertex || !proxyPixel || !selectionPixel) {
                return "material hit proxy shaders are missing";
            }

            if (!OpenMaterialPass(*project_, proxyVertex.Value(), *project_, proxyPixel.Value(),
                                  textureCount, target->hitProxy) ||
                !OpenMaterialPass(*project_, proxyVertex.Value(), *project_, selectionPixel.Value(),
                                  textureCount, target->editorSelection)) {
                return "material hit proxy binding maps could not be built";
            }

            target->hasHitProxy = true;
        }

        // VoxelConeTracing 재질 voxel화(36.4b절 VC4a — 불투명·마스크와 엔진 기본 머티리얼, VS·PS
        // 모두 Project 집합)다. 묶음 필수 pass가 아니라 셰이더가 없으면(옛 쿠킹) hasVoxel 거짓 —
        // 그릴 때 Warning 한 번이다.
        if (!meshless && (traits.engineDefaultMaterial || (!TranslucentPassNeeded(traits) &&
                                                           !SingleLayerWaterPassNeeded(traits)))) {
            auto voxelVertex = project_->FindMaterialEntry(found->bundleId,
                                                           VoxelMaterialVertexType.hash, meshInput);
            auto voxelPixel = project_->FindMaterialEntry(found->bundleId,
                                                          VoxelMaterialPixelType.hash, meshInput);
            if (voxelVertex && voxelPixel) {
                if (!OpenMaterialPass(*project_, voxelVertex.Value(), *project_, voxelPixel.Value(),
                                      textureCount, target->voxel)) {
                    return "material voxel binding maps could not be built";
                }

                target->hasVoxel = true;
            }

            // Radia 카드 캡처(37.5g절 3.1)도 같은 머티리얼이다. 정적 메시와 지형 입력에만 있다.
            auto cardVertex = project_->FindMaterialEntry(
                found->bundleId, RadiaCardCaptureVertexType.hash, meshInput);
            auto cardPixel =
                project_->FindMaterialEntry(found->bundleId, RadiaCardCapturePixelType.hash,
                                            meshInput, VirtualTextureFeedbackPermutation(feedback));
            if (cardVertex && cardPixel) {
                if (!OpenMaterialPass(*project_, cardVertex.Value(), *project_, cardPixel.Value(),
                                      textureCount, target->radia)) {
                    return "Radia card capture binding maps could not be built";
                }

                target->hasRadia = true;
            }
        }

        // Radia 앞층(37.5r절)이다. 셰이더가 없으면 그릴 때 알린다.
        if (!meshless && (traits.engineDefaultMaterial || RadiaFrontLayerPassNeeded(traits))) {
            auto layerVertex = project_->FindMaterialEntry(
                found->bundleId, RadiaFrontLayerVertexType.hash, meshInput);
            auto layerPixel = project_->FindMaterialEntry(found->bundleId,
                                                          RadiaFrontLayerPixelType.hash, meshInput);
            if (layerVertex && layerPixel) {
                if (!OpenMaterialPass(*project_, layerVertex.Value(), *project_, layerPixel.Value(),
                                      textureCount, target->frontLayer)) {
                    return "Radia front layer binding maps could not be built";
                }

                target->hasFrontLayer = true;
            }
        }

        // 지형 grass map(55.7절 TNR10)이다. 지형 정점 입력에만 있다.
        if (!meshless && meshInput == TerrainVertexInputName.hash &&
            TerrainGrassMaterialNeeded(traits)) {
            auto grassVertex = project_->FindMaterialEntry(found->bundleId,
                                                           TerrainGrassVertexType.hash, meshInput);
            auto grassPixel =
                project_->FindMaterialEntry(found->bundleId, TerrainGrassPixelType.hash, meshInput);
            if (grassVertex && grassPixel) {
                if (!OpenMaterialPass(*project_, grassVertex.Value(), *project_, grassPixel.Value(),
                                      textureCount, target->terrainGrass)) {
                    return "terrain grass map binding maps could not be built";
                }

                target->hasTerrainGrass = true;
            }
        }

        // 광선이 맞은 표면의 물리 재질(Docs/Design/MaterialSystem 21.6절)이다. 메시 입력에만 있다.
        if (!meshless && meshInput != TerrainVertexInputName.hash &&
            SurfaceMaterialTraceNeeded(traits)) {
            auto traceVertex = project_->FindMaterialEntry(
                found->bundleId, SurfaceMaterialTraceVertexType.hash, meshInput);
            auto tracePixel = project_->FindMaterialEntry(
                found->bundleId, SurfaceMaterialTracePixelType.hash, meshInput);
            if (traceVertex && tracePixel) {
                if (!OpenMaterialPass(*project_, traceVertex.Value(), *project_, tracePixel.Value(),
                                      textureCount, target->surfaceTrace)) {
                    return "surface material trace binding maps could not be built";
                }

                target->hasSurfaceTrace = true;
            }
        }

        // 런타임 가상 텍스처의 페이지(Docs/Design/VirtualTexture 6.3절)다. 장치가 픽셀 단계에서
        // 피드백을 적지 못하면 가상 텍스처를 쓰지 않으므로 열지 않는다(VTD14).
        if (!meshless && device.Caps().features.pixelStores &&
            RuntimeVirtualTexturePassNeeded(traits)) {
            if (const char* reason =
                    PrepareVirtualTexturePasses(*found, meshInput, textureCount, *target)) {
                return reason;
            }
        }

        // 광선 추적 장면의 움직이는 정점(Docs/Design/RayScene 4.7절)이다. 셰이더가 없으면 쓸 때
        // 알린다.
        if (!meshless && (traits.engineDefaultMaterial || RayVertexDeformNeeded(traits))) {
            if (const char* reason =
                    PrepareRayDeformPass(*found, meshInput, textureCount, *target)) {
                return reason;
            }
        }

        // 광선 추적 장면의 마스크(Docs/Design/RayScene 8.2.3절)와 반투명의 투과(10.13.4절)다.
        // 셰이더는 정적 메시와 지형 입력에만 있다.
        const bool rayHitMaterials = project_->Library().Facts().rayHitMaterials;
        if (!meshless &&
            (RayOpacityNeeded(traits) || (rayHitMaterials && RayTransmissionNeeded(traits)))) {
            if (const char* reason =
                    PrepareRayOpacityPass(*found, meshInput, textureCount, *target)) {
                return reason;
            }
        }

        // 광선 추적 장면의 히트에서 구하는 표면(Docs/Design/RayScene 8.3절)이다. 쿠킹하지 않은
        // 프로젝트에는 없다.
        if (!meshless && RayHitSurfaceNeeded(traits) && rayHitMaterials) {
            return PrepareRayHitSurfacePass(*found, meshInput, textureCount, *target);
        }

        return nullptr;
    };

    // 메시가 그리지 않는 머티리얼(지형 조합 — meshReady 거짓)은 정적 메시 pass가 없다.
    if (found->meshReady) {
        if (const char* reason = openMeshPasses(); reason != nullptr) {
            return fail(reason);
        }
    }

    // 정점을 옮기는 정점 입력용 pass(38.5절·56.4절): 묶음이 그 입력의 pass를 모두 가질 때만
    // 연다(머티리얼이 그 메시 사용 대상일 때 — 없으면 그리기가 엔진 기본 머티리얼로 대체한다).
    for (uint32 index = 0; !meshless && index < DeformedMeshInputCount; ++index) {
        const shader::VertexInputTypeId input = DeformedVertexInputOf(index).hash;
        if (MaterialBundlePasses(*project_, found->bundleId, input, found->traits) !=
            MaterialBundleState::Complete) {
            continue;
        }

        auto deformed = UniquePtr<MaterialGpu>::TryMake(*allocator_, *allocator_);
        if (!deformed) {
            return fail("out of memory");
        }

        meshInput = input;
        target = deformed.Value().Get();
        target->id = id;
        target->revision = found->revision;
        target->shadingModels = found->traits.shadingModels;
        if (const char* reason = openMeshPasses(); reason != nullptr) {
            return fail(reason);
        }

        entry->deformed[index] = Move(deformed.Value());
    }

    // 지형용 pass(45.2.10절 TNR1b3b1): 묶음이 Terrain pass를 모두 가질 때만 연다(머티리얼이 지형
    // 사용 대상일 때 — 머티리얼 쿠킹 TNR4a. 없으면 지형 그리기가 엔진 기본 머티리얼로 대체한다).
    if (!meshless && MaterialBundlePasses(*project_, found->bundleId, TerrainVertexInputName.hash,
                                          found->traits) == MaterialBundleState::Complete) {
        auto terrain = UniquePtr<MaterialGpu>::TryMake(*allocator_, *allocator_);
        if (!terrain) {
            return fail("out of memory");
        }

        meshInput = TerrainVertexInputName.hash;
        target = terrain.Value().Get();
        target->id = id;
        target->revision = found->revision;
        target->shadingModels = found->traits.shadingModels;
        if (const char* reason = openMeshPasses(); reason != nullptr) {
            return fail(reason);
        }

        entry->terrain = Move(terrain.Value());
    }

    // 입자용 pass(53.13절 FU13): 묶음이 그 정점 입력의 pass를 모두 가질 때만 연다(없으면 입자
    // 그리기가 엔진 기본 머티리얼로 대체한다).
    for (uint32 shape = 0; !meshless && shape < ParticleShapeCount; ++shape) {
        const uint64 particleInput =
            ParticleVertexInputOf(static_cast<RenderParticleShape>(shape)).hash;
        if (MaterialBundlePasses(*project_, found->bundleId, particleInput, found->traits) !=
            MaterialBundleState::Complete) {
            continue;
        }

        auto particle = UniquePtr<MaterialGpu>::TryMake(*allocator_, *allocator_);
        if (!particle) {
            return fail("out of memory");
        }

        meshInput = particleInput;
        target = particle.Value().Get();
        target->id = id;
        target->revision = found->revision;
        target->shadingModels = found->traits.shadingModels;
        if (const char* reason = openMeshPasses(); reason != nullptr) {
            return fail(reason);
        }

        entry->particles[shape] = Move(particle.Value());
    }

    // Polyte용 pass(Docs/Design/Polyte 6.2.3절): 섹션 표가 Polyte로 그릴 수 있다고 본 머티리얼만
    // 연다.
    if (!meshless && found->polyteShaders) {
        auto polyte = UniquePtr<MaterialGpu>::TryMake(*allocator_, *allocator_);
        if (!polyte) {
            return fail("out of memory");
        }

        polyte.Value()->id = id;
        polyte.Value()->revision = found->revision;
        polyte.Value()->shadingModels = found->traits.shadingModels;
        if (const char* reason =
                PreparePolytePasses(device, *found, textureCount, renderPaths, *polyte.Value())) {
            return fail(reason);
        }

        entry->polyte = Move(polyte.Value());
    }

    graphics::ConstantBufferHandle replaced;
    if (const char* reason = FillMaterialValues(device, *found, *entry, replaced);
        reason != nullptr) {
        return fail(reason);
    }

    entry->ready = true;
    return entry;
}

Result<graphics::ConstantBufferHandle>
RendererGpu::CreateCollectionConstants(graphics::Device& device, Span<const Vec4> values) noexcept {
    return device.CreateConstantBuffer(
        graphics::ConstantBufferLifetime::MultiFrame,
        Span<const uint8>(reinterpret_cast<const uint8*>(values.Data()),
                          values.Size() * sizeof(Vec4)));
}

Result<void> RendererGpu::UploadSceneCollections(graphics::Device& device,
                                                 SceneBuffers& buffers) noexcept {
    const RenderScene* const scene = renderer_->FindScene(buffers.scene);
    if (scene == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const Span<const RenderMaterialCollectionValues> all = scene->ParameterCollections().All();
    for (usize index = 0; index < all.Size(); ++index) {
        // 장면은 컬렉션을 빼지 않으므로 번호가 같다.
        if (index == buffers.collections.Size()) {
            if (auto added = buffers.collections.TryPushBack(CollectionConstants{}); !added) {
                return added;
            }
        }

        const RenderMaterialCollectionValues& values = all[index];
        CollectionConstants& current = buffers.collections[index];
        if (current.revision == values.revision || values.values.IsEmpty()) {
            continue;
        }

        // 이번 그래프가 앞 값을 가리킬 수 있으므로 옛 버퍼는 놓을 목록에 둔다.
        if (auto reserved = retiringMaterials_.TryEnsureCapacity(retiringMaterials_.Size() + 1);
            !reserved) {
            return reserved;
        }

        auto buffer = CreateCollectionConstants(device, values.values.View());
        if (!buffer) {
            return Result<void>::Failure(buffer.Error());
        }

        if (!current.buffer.IsNull()) {
            (void)retiringMaterials_.TryPushBack(
                RetiringMaterial{{}, current.buffer, renderer_->FrameNumber()});
        }

        current =
            CollectionConstants{values.collection, values.layout, values.revision, buffer.Value()};
    }

    return Result<void>::Success();
}

void RendererGpu::BindMaterialShaders(const MaterialPassShaders& shaders,
                                      const MaterialGpu& material,
                                      MaterialDraw& bound) const noexcept {
    bound.compute = shaders.compute;
    bound.slotMap = shaders.slotMap;
    bound.resourceMap = shaders.resourceMap.Get();
    bound.textureSamplerSlots = shaders.textureSamplerSlots.View();
    bound.constants = material.constants;
    for (uint32 stage = 0; stage < MaterialStageCount; ++stage) {
        bound.constantSlots[stage] = shaders.constantSlots[stage];
        bound.sharedWrapSlots[stage] = shaders.sharedWrapSlots[stage];
        bound.sharedClampSlots[stage] = shaders.sharedClampSlots[stage];
    }

    for (uint32 slot = 0; slot < material::MaxMaterialCollections; ++slot) {
        for (uint32 stage = 0; stage < MaterialStageCount; ++stage) {
            bound.collectionSlots[slot][stage] = shaders.collectionSlots[slot][stage];
        }

        const CollectionConstants& defaults = material.collections[slot];
        bound.collections[slot] = defaults.buffer;
        if (defaults.buffer.IsNull()) {
            continue;
        }

        const SceneBuffers* const scene = FindScene(renderer_->LastScene());
        if (scene == nullptr) {
            continue;
        }

        for (const CollectionConstants& current : scene->collections) {
            if (!current.buffer.IsNull() && current.collection == defaults.collection &&
                current.layout == defaults.layout) {
                bound.collections[slot] = current.buffer;
                break;
            }
        }
    }
}

const char* RendererGpu::FillMaterialValues(graphics::Device& device,
                                            const RenderMaterial& material, MaterialGpu& entry,
                                            graphics::ConstantBufferHandle& replaced) noexcept {
    const material::MaterialArtifact& artifact = *material.artifact;
    const uint32 textureCount = static_cast<uint32>(artifact.textures.Size());
    entry.sparseVolumeSlots.Clear();
    entry.virtualTextureSlots.Clear();
    if (!entry.textures.TryResize(textureCount) || !entry.textureKinds.TryResize(textureCount) ||
        !entry.textureParameters.TryResize(textureCount)) {
        return "out of memory";
    }

    for (uint32 slot = 0; slot < textureCount; ++slot) {
        entry.textureKinds[slot] = artifact.textures[slot].kind;
        entry.textureParameters[slot] = artifact.textures[slot].parameter;
        const uint32 reference =
            material::MaterialTextureReference(artifact, material.parameters.View(), slot);
        // SVT slot은 텍스처 handle이 없고 SVT id를 둔다(48.10절 4 — null id는 없음 binding).
        if (artifact.textures[slot].kind == material::MaterialTextureKind::SparseVolumeTexture) {
            if (reference == material::NoMaterialReference ||
                reference >= material.sparseVolumeTextures.Size()) {
                return "a sparse volume texture slot has no reference";
            }

            entry.textures[slot] = RenderHandle{};
            if (!entry.sparseVolumeSlots.TryPushBack(
                    MaterialSparseVolumeSlot{slot, material.sparseVolumeTextures[reference]})) {
                return "out of memory";
            }

            continue;
        }

        // 가상 텍스처는 번호가 없어도 된다. 비어 있는 것을 묶는다.
        if (artifact.textures[slot].kind == material::MaterialTextureKind::RuntimeVirtualTexture) {
            const bool hasReference = reference != material::NoMaterialReference;
            if (hasReference && reference >= material.virtualTextures.Size()) {
                return "a virtual texture slot has no reference";
            }

            entry.textures[slot] = RenderHandle{};
            const MaterialVirtualTextureSlot virtualTexture{
                slot, hasReference ? material.virtualTextures[reference] : RenderVirtualTextureId{},
                artifact.textures[slot].virtualTextureContent, artifact.textures[slot].isAdaptive};
            if (!entry.virtualTextureSlots.TryPushBack(virtualTexture)) {
                return "out of memory";
            }

            continue;
        }

        if (reference == material::NoMaterialReference || reference >= material.textures.Size()) {
            return "a texture slot has no texture";
        }

        // 텍스처가 없는 자리는 셰이더가 읽는 종류의 기본 텍스처다(21.13.1절).
        const RenderHandle texture{material.textures[reference].slot};
        entry.textures[slot] =
            texture.IsNull() ? DefaultMaterialTexture(artifact.textures[slot].kind) : texture;
    }

    if (!material.constants.IsEmpty()) {
        auto buffer = device.CreateConstantBuffer(
            graphics::ConstantBufferLifetime::MultiFrame,
            Span<const uint8>(reinterpret_cast<const uint8*>(material.constants.Data()),
                              material.constants.Size() * sizeof(float)));
        if (!buffer) {
            return "the material constant buffer could not be created";
        }

        replaced = entry.constants;
        entry.constants = buffer.Value();
    }

    for (uint32 slot = 0; slot < artifact.collections.Size(); ++slot) {
        // 기본값은 머티리얼을 통째로 바꿀 때만 바뀐다. 값만 바뀐 머티리얼은 버퍼를 그대로 쓴다.
        CollectionConstants& collection = entry.collections[slot];
        if (!collection.buffer.IsNull()) {
            continue;
        }

        const RenderMaterialCollectionValues* const values = MaterialCollectionAt(material, slot);
        if (values == nullptr || values->values.IsEmpty()) {
            return "a parameter collection has no default values";
        }

        auto buffer = CreateCollectionConstants(device, values->values.View());
        if (!buffer) {
            return "a parameter collection constant buffer could not be created";
        }

        collection = CollectionConstants{values->collection, values->layout, 0, buffer.Value()};
    }

    return nullptr;
}

Result<RenderHandle> RendererGpu::ParticleIndexBuffer(graphics::Device& device,
                                                      RenderHandleTable& handles,
                                                      RenderParticleShape shape) noexcept {
    RenderHandle& indices = particleIndices_[static_cast<uint32>(shape)];
    if (!indices.IsNull()) {
        return Result<RenderHandle>::Success(indices);
    }

    Array<uint16> ribbon(*allocator_);
    Span<const uint16> contents(SpriteIndices);
    if (shape == RenderParticleShape::Ribbon) {
        const uint32 count = MaxRenderRibbonSlicePairs * RibbonIndicesPerPair;
        if (auto resized = ribbon.TryResize(count); !resized) {
            return Result<RenderHandle>::Failure(resized.Error());
        }

        for (uint32 index = 0; index < count; ++index) {
            const uint32 firstVertex = index / RibbonIndicesPerPair * RibbonVerticesPerPair;
            ribbon[index] =
                static_cast<uint16>(firstVertex + RibbonPairIndices[index % RibbonIndicesPerPair]);
        }

        contents = ribbon.View();
    }

    auto handle = CreateOwnedBuffer(
        device, handles, graphics::BufferUsage::Index,
        Span<const uint8>(reinterpret_cast<const uint8*>(contents.Data()),
                          contents.Size() * sizeof(uint16)),
        shape == RenderParticleShape::Ribbon ? "ribbon index buffer" : "sprite index buffer");
    if (handle) {
        indices = handle.Value();
    }

    return handle;
}

Result<RenderHandle> RendererGpu::DefaultStream(graphics::Device& device,
                                                RenderHandleTable& handles, uint32 vertexCount,
                                                Array<RenderHandle>& retired) noexcept {
    if (!defaultStream_.IsNull() && defaultStreamVertices_ >= vertexCount) {
        return Result<RenderHandle>::Success(defaultStream_);
    }

    // 정점 수를 2의 거듭제곱으로 올린다(늘릴 때마다 옛 버퍼는 회수한다 — 21.5절).
    constexpr uint32 MaxDefaultStreamVertices = 1u << 26;
    if (vertexCount > MaxDefaultStreamVertices) {
        return Result<RenderHandle>::Failure(ErrorCode::InvalidArgument);
    }

    uint32 count = defaultStreamVertices_ > MinDefaultStreamVertices ? defaultStreamVertices_
                                                                     : MinDefaultStreamVertices;
    while (count < vertexCount) {
        count <<= 1;
    }

    Array<uint8> contents(*allocator_);
    if (auto sized = contents.TryResize(static_cast<usize>(count) * DefaultStreamStride); !sized) {
        return Result<RenderHandle>::Failure(sized.Error());
    }

    for (uint32 vertex = 0; vertex < count; ++vertex) {
        uint8* bytes = contents.Data() + static_cast<usize>(vertex) * DefaultStreamStride;
        for (uint32 index = 0; index < DefaultStreamStride; ++index) {
            const bool color =
                index >= DefaultStreamColorOffset && index < DefaultStreamColorOffset + 4;
            bytes[index] = color ? DefaultStreamWhite : 0;
        }
    }

    auto handle = CreateOwnedBuffer(device, handles, graphics::BufferUsage::Vertex, contents.View(),
                                    "default vertex stream");
    if (!handle) {
        return handle;
    }

    if (!defaultStream_.IsNull()) {
        if (auto pushed = retired.TryPushBack(defaultStream_); !pushed) {
            Log::Error(LogRenderer, "Renderer default vertex stream handle could not be handed "
                                    "back for retire");
        }
    }

    defaultStream_ = handle.Value();
    defaultStreamVertices_ = count;
    return Result<RenderHandle>::Success(defaultStream_);
}

Result<void> RendererGpu::UploadScene(graphics::Device& device, RenderHandleTable& handles,
                                      RenderSceneId scene) noexcept {
    if (!(renderer_->LastScene() == scene)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    GpuScene* gpuScene = renderer_->FindGpuScene(scene);
    if (gpuScene == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    SceneBuffers* buffers = FindScene(scene);
    if (buffers == nullptr) {
        auto created = CreateScene(device, handles, scene, gpuScene->Capacity());
        if (!created) {
            return Result<void>::Failure(created.Error());
        }

        buffers = created.Value();
        gpuScene->SetBufferRows(gpuScene->Capacity());
    }

    if (gpuScene->Capacity() > buffers->capacity) {
        // 직전 프레임에 만든 버퍼로 바꾼다. 이번 업로드가 살아 있는 모든 행을 담는다(용량은 그
        // 버퍼를 알린 뒤에만 커진다). 옛 버퍼는 AddScenePasses가 지연 해제로 넘긴다.
        if (auto kept = buffers->replacedInstanceData.TryPushBack(buffers->instanceData); !kept) {
            return kept;
        }

        buffers->instanceData = buffers->nextInstanceData;
        buffers->capacity = buffers->nextCapacity;
        buffers->nextInstanceData = RenderHandle{};
    }

    auto deviceBuffer = handles.Buffer(buffers->instanceData);
    if (!deviceBuffer) {
        return Result<void>::Failure(deviceBuffer.Error());
    }

    if (auto uploaded = UploadGpuScene(device, deviceBuffer.Value(), *gpuScene); !uploaded) {
        return uploaded;
    }

    // 버퍼가 늘면 다음 프레임부터 새 버퍼를 쓰므로 지금 버퍼의 마지막 행을 쓴다.
    GrowInstanceData(device, handles, *buffers, *gpuScene);
    RenderVolumeLightmapTable* volumes = renderer_->FindVolumeLightmaps(scene);
    if (volumes == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (auto prepared = buffers->volumeLightmap.Prepare(device, handles, volumeLightmapShaders_,
                                                        *volumes, desc_.volumeLightmapMaxUploadKib);
        !prepared) {
        return prepared;
    }

    SceneConstants sceneConstants = renderer_->LastSceneConstants();
    if (volumes->IsEnabled()) {
        shader::ShaderFloat4 row[GpuSceneInstanceFloat4Count];
        PackGpuSceneVolumeLightmapRow(volumes->Grid(), volumes->Layout(), row);
        const Span<const uint8> bytes(reinterpret_cast<const uint8*>(row), sizeof(row));
        if (auto updated = device.UpdateBuffer(deviceBuffer.Value(),
                                               buffers->capacity * GpuSceneEntryBytes, bytes);
            !updated) {
            return updated;
        }

        sceneConstants.volumeLightmapRow = buffers->capacity + 1;
    }

    if (auto set = buffers->sceneConstants->SetStruct(sceneConstants); !set) {
        return set;
    }

    if (auto committed = buffers->sceneConstants->Commit(device); !committed) {
        return committed;
    }

    if (auto uploaded = UploadSceneCollections(device, *buffers); !uploaded) {
        return uploaded;
    }

    buffers->uploadedFrame = renderer_->FrameNumber();
    return Result<void>::Success();
}

Result<void> RendererGpu::UploadInstanceGroups(const SceneGpuFrame& frame, SceneBuffers& buffers,
                                               RenderSceneId scene,
                                               InstanceGroupViews& out) noexcept {
    GpuScene* gpuScene = renderer_->FindGpuScene(scene);
    if (gpuScene == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 내용이 없으면 0 하나다. view는 0원소일 수 없다.
    const auto upload =
        [&](SceneTableBuffer& table,
            const SceneTableContents& contents) noexcept -> Result<GraphBufferView> {
        if (contents.bytes.IsEmpty()) {
            const shader::ShaderFloat4 zero{0.0f, 0.0f, 0.0f, 0.0f};
            return UploadFloat4Buffer(frame.graph, Span<const shader::ShaderFloat4>(&zero, 1),
                                      contents.name);
        }

        if (auto updated = table.Update(frame, *allocator_, contents); !updated) {
            return Result<GraphBufferView>::Failure(updated.Error());
        }

        return table.Import(frame, contents);
    };
    GpuInstanceGroups& groups = gpuScene->Groups();
    auto values = upload(buffers.instanceGroups, groups.Values());
    if (!values) {
        return Result<void>::Failure(values.Error());
    }

    groups.MarkValuesUploaded();
    auto custom = upload(buffers.instanceCustom, groups.Custom());
    if (!custom) {
        return Result<void>::Failure(custom.Error());
    }

    groups.MarkCustomUploaded();
    out.groups = values.Value();
    out.custom = custom.Value();
    return Result<void>::Success();
}

Result<void> RendererGpu::PrepareSkyLight(graphics::Device& device, RenderHandleTable& handles,
                                          RenderGraph& graph, PipelineCache& cache,
                                          RenderSceneId scene, SceneBuffers& buffers,
                                          Array<RenderHandle>& retired,
                                          SkyAtmosphereSceneLuts& luts, bool& lutsReady,
                                          const SkyCaptureCloudShadowSource& cloudShadow,
                                          SkyLightGraphResources& out) noexcept {
    const auto ensureBlock = [&](UniquePtr<ConstantBlock>& block,
                                 const shader::ShaderParameterLayout& layout) noexcept {
        if (block) {
            return true;
        }

        auto made = UniquePtr<ConstantBlock>::TryMake(*allocator_, *allocator_, layout,
                                                      ConstantBlockLifetime::PerFrame);
        if (!made || !made.Value()->Initialize()) {
            return false;
        }

        block = Move(made.Value());
        return true;
    };
    if (auto block = SkyLightConstantBlock(buffers); !block) {
        return Result<void>::Failure(block.Error());
    }

    // PreintegratedGF(Deferred EnvBRDF — 16 KB 이하, 그래프 pool 텍스처)다. 형식은 장치 능력으로
    // 고르므로(30.2절) 처음 준비할 때 테이블을 만든다.
    if (preintegratedGf_.IsEmpty()) {
        const graphics::PixelFormat format =
            PreintegratedGfFormat(device.GetPixelFormatCaps(graphics::PixelFormat::RG16Unorm));
        const usize bytes = usize{PreintegratedGfWidth} * PreintegratedGfHeight *
                            graphics::GetPixelFormatInfo(format).blockBytes;
        if (auto sized = preintegratedGf_.TryResize(bytes);
            !sized || !BuildPreintegratedGf(format, preintegratedGf_.View())) {
            preintegratedGf_.Clear();
            Log::Error(LogRenderer, "Renderer could not build the PreintegratedGF table");
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        preintegratedGfFormat_ = format;
        if (format != graphics::PixelFormat::RG16Unorm) {
            Log::Info(LogRenderer, "Renderer PreintegratedGF uses RG8Unorm: RG16Unorm is not "
                                   "filterable on this device");
        }
    }

    graphics::TextureDesc gfDesc;
    gfDesc.width = PreintegratedGfWidth;
    gfDesc.height = PreintegratedGfHeight;
    gfDesc.format = preintegratedGfFormat_;
    gfDesc.usage = graphics::TextureUsage::Sampled;
    auto gf = graph.CreateTexture(gfDesc, "PreintegratedGF");
    if (!gf) {
        return Result<void>::Failure(gf.Error());
    }

    if (auto uploaded = graph.UploadTexture(
            gf.Value(), 0, Span<const uint8>(preintegratedGf_.Data(), preintegratedGf_.Size()));
        !uploaded) {
        return uploaded;
    }

    out.preintegratedGf = gf.Value();
    // 광원 profile atlas(32.14.6절 RS9e3 — slice 0 rect light LTC 테이블(32.14절 RS9e2b), 1부터
    // IES)다.
    if (auto prepared = PrepareLightProfileAtlas(handles, graph, cache, buffers, retired,
                                                 out.lightProfileAtlas);
        !prepared) {
        return prepared;
    }

    out.constants = buffers.skyLightConstants.Get();
    const SkyLightFrame& frame = renderer_->SkyLight();
    SkyLightConstants constants;
    const auto ready = [&](RenderHandle handle) noexcept {
        auto state = handles.State(handle);
        return state && state.Value() == RenderResourceState::Ready;
    };
    // 장면 capture sky(30.3절 RS7b5c2)는 Renderer가 찍을 프레임을 정하고 sky face view가 찍는다
    // (capture CS 없음). 그 밖의 sky는 여기서 다시 찍을지 정한다.
    const bool sceneCapture = frame.present && frame.sceneCapture;
    const bool cubeReady = !buffers.skyCube.IsNull() && !buffers.skyIrradiance.IsNull() &&
                           ready(buffers.skyCube) && ready(buffers.skyIrradiance) &&
                           buffers.skyCubeSize == frame.resolution;
    const bool recapture = frame.present && !sceneCapture &&
                           (frame.desc.realTimeCapture || !cubeReady ||
                            !SameSkyLightCapture(buffers.skyCaptured, frame.desc));
    // 지정 cube(30.3절 RS7b5b)는 게임 lane이 Ready만 보낸다 — 아니면 계약 밖이라 그 handle에
    // Warning 한 번 뒤 sky light 없음으로 둔다. 다시 찍을 때만 import한다.
    const bool specified =
        frame.present && frame.desc.source == RenderSkyLightSource::SpecifiedCubemap;
    bool present = frame.present;
    GraphTexture specifiedCube{};
    if (specified && recapture) {
        if (frame.desc.cubemap == skyCubemapRejected_) {
            // import가 거부한 cube다(Error는 그때 남겼다) — 다른 cube가 올 때까지 다시 하지 않는다.
            present = false;
        } else if (!ready(RenderHandle{frame.desc.cubemap.slot})) {
            if (!(skyCubemapReported_ == frame.desc.cubemap)) {
                skyCubemapReported_ = frame.desc.cubemap;
                Log::Warning(LogRenderer, "The specified sky light cubemap is not a ready "
                                          "texture; the sky light does not light the scene");
            }

            present = false;
        } else if (auto imported = ImportSkyLightSpecifiedCubemap(
                       device, handles, graph, frame.desc.cubemap, frame.desc.cubemapMips);
                   !imported) {
            // 면의 수가 장치 텍스처와 다르다(게임 lane 계약 밖 — import가 Error를 남겼다).
            // 이 cube는 거부하고 sky light 없음으로 그린다(프레임은 계속, 매 프레임 다시 하지
            // 않음).
            skyCubemapRejected_ = frame.desc.cubemap;
            present = false;
        } else {
            skyCubemapReported_ = RenderTextureRef{};
            specifiedCube = imported.Value();
        }
    }

    // 실시간 capture sky(지정 cube 아님)만 시간 분할한다(43.5e절 BW4). 아니면 이어 쓰던 cube를 놓고
    // 상태를 처음으로 둔다.
    const bool timeSliced = present && !sceneCapture && frame.desc.realTimeCapture && !specified;
    if (!timeSliced) {
        const RenderHandle sliced[] = {buffers.skyCaptureCube, buffers.skyWorkCube};
        for (const RenderHandle handle : sliced) {
            if (!handle.IsNull()) {
                if (auto pushed = retired.TryPushBack(handle); !pushed) {
                    return pushed;
                }
            }
        }

        buffers.skyCaptureCube = RenderHandle{};
        buffers.skyWorkCube = RenderHandle{};
        buffers.skyTimeSlice = SkyLightTimeSliceState{};
    }

    if (present) {
        if (sceneCapture) {
            if (frame.captureViews && !skySceneCaptureUnrenderable_) {
                // 이번 프레임 sky face view가 채울 cube다. 그 view들은 sky lighting을 끄므로(UE
                // ShowFlags.SkyLighting) 검은 자원을 읽고, 마지막 face가 새 cube로 바꾼다.
                auto cube = CreateSkyLightCaptureCube(graph, frame.resolution);
                if (!cube) {
                    return Result<void>::Failure(cube.Error());
                }

                out.sceneCapture = cube.Value();
                if (auto black = CreateSkyLightBlackResources(graph, out.cube, out.irradiance);
                    !black) {
                    return black;
                }
            } else if (!frame.captureViews && cubeReady) {
                auto cube = graph.ImportTexture(buffers.skyCube, "SkyLightCube",
                                                SkyLightCubeImportOptions(buffers.skyCubeSize));
                auto irradiance = graph.ImportTexture(buffers.skyIrradiance, "SkyLightIrradiance");
                if (!cube || !irradiance) {
                    return Result<void>::Failure(!cube ? cube.Error() : irradiance.Error());
                }

                out.cube = cube.Value();
                out.irradiance = irradiance.Value();
                // 찍게 한 값과 찍힌 cube가 다르면(그 프레임이 기록 전에 실패했다 — 리뷰 반영)
                // 옛 cube로 그리고 다시 찍게 한다(적재 대기 중에는 무해하다).
                // 실시간 하늘 메시 capture(53.2절)는 주기마다 다시 찍으므로 값 변화를 보지 않는다.
                if (!frame.skyMeshes && !SameSkyLightCapture(buffers.skyCaptured, frame.desc) &&
                    !skySceneCaptureUnrenderable_) {
                    renderer_->RetrySkyLightCapture(scene, SkyLightCaptureRetry::CubeMissing);
                }
            } else {
                // 찍은 cube가 아직 없다(장면 적재 대기·GPU가 놓음·크기가 바뀜) — 이번 프레임은 sky
                // 기여 없이 그리고 다음 준비된 프레임에 찍게 한다(장면 색이 없는 렌더러는 청하지
                // 않는다 — Error는 그때 남겼다).
                if (auto black = CreateSkyLightBlackResources(graph, out.cube, out.irradiance);
                    !black) {
                    return black;
                }

                if (!frame.captureViews && !skySceneCaptureUnrenderable_) {
                    renderer_->RetrySkyLightCapture(scene, SkyLightCaptureRetry::CubeMissing);
                }
            }
        } else if (recapture) {
            if (!ensureBlock(buffers.skyCaptureView,
                             shader::ShaderParameterLayoutOf<ViewConstants>()) ||
                !ensureBlock(buffers.skyCaptureAtmosphere,
                             shader::ShaderParameterLayoutOf<SkyAtmosphereConstants>()) ||
                !ensureBlock(buffers.skyCaptureFog,
                             shader::ShaderParameterLayoutOf<HeightFogConstants>())) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            const ViewConstants noView{};
            const HeightFogConstants noFog = NoHeightFogConstants();
            const SkyAtmosphereConstants noAtmosphere{};
            if (auto set = buffers.skyCaptureView->SetStruct(noView); !set) {
                return set;
            }

            if (auto set = buffers.skyCaptureAtmosphere->SetStruct(
                    frame.atmosphere ? frame.atmosphereConstants : noAtmosphere);
                !set) {
                return set;
            }

            if (auto set = buffers.skyCaptureFog->SetStruct(frame.fog ? frame.fogConstants : noFog);
                !set) {
                return set;
            }

            ConstantBlock* blocks[] = {buffers.skyCaptureView.Get(),
                                       buffers.skyCaptureAtmosphere.Get(),
                                       buffers.skyCaptureFog.Get()};
            for (ConstantBlock* block : blocks) {
                if (auto committed = block->Commit(device); !committed) {
                    return committed;
                }
            }

            SharedConstantBindings bindings(*slots_);
            if (!bindings.Bind("View", buffers.skyCaptureView.Get()) ||
                !bindings.Bind("SkyAtmosphere", buffers.skyCaptureAtmosphere.Get()) ||
                !bindings.Bind("Fog", buffers.skyCaptureFog.Get())) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            SkyLightCaptureInputs inputs;
            inputs.bindings = &bindings;
            inputs.size = frame.resolution;
            inputs.exposure = frame.exposure;
            inputs.atmosphere = frame.atmosphere;
            inputs.fog = frame.fog;
            inputs.lowerHemisphere = SkyLowerHemisphere(frame.desc);
            if (specified) {
                inputs.specifiedCubemap = specifiedCube;
                inputs.sourceCubemapAngle = static_cast<float>(frame.desc.sourceCubemapAngle);
            } else {
                // capture CS의 구름 그림자(44.5d절 VC4b5b): 맵 공간 주인 view의 맵(없는 광원은 검정
                // 1×1)과 capture 위치 기준 표본 값(SkyAtmosphere 상수의 translated 원점이 capture
                // 위치다)이다.
                const VolumetricCloudShadowMap* spaces[VolumetricCloudShadowMaxLights] = {};
                for (uint32 light = 0; light < VolumetricCloudShadowMaxLights; ++light) {
                    inputs.cloudShadow.maps[light] = cloudShadow.maps[light];
                    if (!cloudShadow.maps[light].IsNull()) {
                        spaces[light] = &cloudShadow.spaces[light];
                        continue;
                    }

                    if (cloudShadow.black->IsNull()) {
                        auto black = CreateVolumetricCloudShadowBlackTexture(graph);
                        if (!black) {
                            return Result<void>::Failure(black.Error());
                        }

                        *cloudShadow.black = black.Value();
                    }

                    inputs.cloudShadow.maps[light] = *cloudShadow.black;
                }

                // 광원 0 다중 산란의 구름 sky AO(44.5e절 VC5b — UE 실시간 capture 하늘 PS
                // SAMPLE_CLOUD_SKYAO)는 주인 view의 맵이다(없으면 검정 1×1).
                inputs.cloudShadow.skyAo = cloudShadow.skyAo;
                if (inputs.cloudShadow.skyAo.IsNull()) {
                    if (cloudShadow.black->IsNull()) {
                        auto black = CreateVolumetricCloudShadowBlackTexture(graph);
                        if (!black) {
                            return Result<void>::Failure(black.Error());
                        }

                        *cloudShadow.black = black.Value();
                    }

                    inputs.cloudShadow.skyAo = *cloudShadow.black;
                }

                // 주인 view가 없으면 광원·directional 칸은 쓰이지 않는다(맵이 없어 표본 값 있음 0).
                const RenderLightDesc noLights[VolumetricCloudShadowMaxLights] = {};
                const int32 noDirectional[VolumetricCloudShadowMaxLights] = {-1, -1};
                const RenderViewResult* owner = cloudShadow.owner;
                const CloudShadowSamplingConstants sampling = ComputeCloudShadowSamplingConstants(
                    spaces, owner != nullptr ? owner->volumetricCloudShadowLights : noLights,
                    owner != nullptr ? owner->volumetricCloudShadowDirectional : noDirectional,
                    owner != nullptr ? CloudShadowVertexPasses(owner->volumetricCloudSettings) : 0u,
                    frame.desc.capturePosition);
                const CloudSkyAoSamplingConstants skyAoSampling =
                    ComputeCloudSkyAoSamplingConstants(
                        cloudShadow.skyAo.IsNull() ? nullptr : cloudShadow.skyAoSpace,
                        frame.desc.capturePosition);
                shader::ShaderFloat4 rows[CloudShadowSamplingBufferFloat4Count];
                PackCloudShadowSamplingBuffer(sampling, skyAoSampling, rows);
                auto uploaded = UploadFloat4Buffer(graph, Span<const shader::ShaderFloat4>(rows),
                                                   "SkyCaptureCloudShadowSampling");
                if (!uploaded) {
                    return Result<void>::Failure(uploaded.Error());
                }

                inputs.cloudShadow.sampling = uploaded.Value();
            }

            if (frame.atmosphere) {
                // 장면 대기 LUT를 여기서 만들고 view 쪽은 다시 쓴다(LUT는 카메라와 무관하다).
                if (!lutsReady) {
                    auto made = AddSkyAtmosphereSceneLutPasses(graph, cache, *shaders_,
                                                               skyAtmosphere_, bindings);
                    if (!made) {
                        return Result<void>::Failure(made.Error());
                    }

                    luts = made.Value();
                    lutsReady = true;
                }

                inputs.transmittanceLut = luts.transmittance;
                inputs.multiScatteringLut = luts.multiScattering;
                inputs.distantSkyLightLut = luts.distantSkyLight;
            }

            // 시간 분할이면 이번 프레임의 일을 정한다. 이어 쓸 cube가 없으면(장치 자원이 끊김)
            // 처음부터 한 프레임에 모두 찍는다.
            SkyLightTimeSliceWork work;
            if (timeSliced) {
                const uint32 mipCount = SkyLightCubeMipCount(frame.resolution);
                work = AdvanceSkyLightTimeSlice(buffers.skyTimeSlice, desc_.skyLightTimeSlice,
                                                frame.resolution, mipCount);
                const bool lost =
                    work.task != SkyLightTimeSliceTask::Full &&
                    (!cubeReady || buffers.skyCaptureCube.IsNull() ||
                     !ready(buffers.skyCaptureCube) ||
                     ((work.swapped || work.task == SkyLightTimeSliceTask::Irradiance) &&
                      buffers.skyWorkCube.IsNull()) ||
                     (!buffers.skyWorkCube.IsNull() && !ready(buffers.skyWorkCube)));
                if (lost) {
                    Log::Warning(LogRenderer, "Renderer sky light time slicing lost its cubes; the "
                                              "whole sky is captured again this frame");
                    buffers.skyTimeSlice = SkyLightTimeSliceState{};
                    work = AdvanceSkyLightTimeSlice(buffers.skyTimeSlice, desc_.skyLightTimeSlice,
                                                    frame.resolution, mipCount);
                }
            }

            if (work.task == SkyLightTimeSliceTask::Full) {
                // 실시간 capture(지정 cube 아님)는 capture CS(하늘·안개) 뒤 face마다 구름을
                // 추적·합성하고(44.5f절 VC6d1 — 아래 반구도 합성 PS) 필터한다.
                Result<SkyLightCaptureOutputs> captured =
                    Result<SkyLightCaptureOutputs>::Failure(ErrorCode::InvalidArgument);
                if (specified) {
                    captured = AddSkyLightCapturePasses(graph, cache, *shaders_, skyLight_, inputs);
                } else {
                    auto sky = AddSkyCapturePass(graph, cache, *shaders_, skyLight_, inputs);
                    if (!sky) {
                        return Result<void>::Failure(sky.Error());
                    }

                    if (auto clouds = AddSkyCloudCapturePasses(device, handles, graph, cache,
                                                               buffers, cloudShadow, inputs,
                                                               sky.Value(), 0, CubeFaceCount);
                        !clouds) {
                        return clouds;
                    }

                    captured = AddSkyLightFilterPasses(graph, cache, *shaders_, skyLight_, bindings,
                                                       sky.Value(), frame.resolution);
                }

                if (!captured) {
                    return Result<void>::Failure(captured.Error());
                }

                auto cubeHandle = graph.ExportTexture(captured.Value().convolved);
                auto irradianceHandle = graph.ExportTexture(captured.Value().irradiance);
                if (!cubeHandle || !irradianceHandle) {
                    return Result<void>::Failure(!cubeHandle ? cubeHandle.Error()
                                                             : irradianceHandle.Error());
                }

                // 시간 분할이면 capture cube를 다음 상태들이 이어 쓴다(work cube는 첫 필터 상태가
                // 새로 만든다).
                RenderHandle captureHandle;
                if (timeSliced) {
                    auto exported = graph.ExportTexture(captured.Value().capture);
                    if (!exported) {
                        return Result<void>::Failure(exported.Error());
                    }

                    captureHandle = exported.Value();
                } else if (desc_.exportCaptureFaces && !specified) {
                    // 시험 호스트는 실시간 capture의 필터 전 cube(mip 0 — 하늘·구름·아래 반구 합성
                    // 뒤)를 받는다(44.5f절 VC6d1). 시간 분할이면 이어 쓰는 capture cube다.
                    if (auto reserved = retired.TryReserve(retired.Size() + 1); !reserved) {
                        return reserved;
                    }

                    auto exportedFaces = graph.ExportTexture(captured.Value().capture);
                    if (!exportedFaces) {
                        return Result<void>::Failure(exportedFaces.Error());
                    }

                    if (!buffers.latestSkyLightCaptureFaces.IsNull()) {
                        (void)retired.TryPushBack(buffers.latestSkyLightCaptureFaces);
                    }

                    buffers.latestSkyLightCaptureFaces = exportedFaces.Value();
                }

                const RenderHandle previous[] = {buffers.skyCube, buffers.skyIrradiance,
                                                 buffers.skyCaptureCube, buffers.skyWorkCube};
                for (const RenderHandle handle : previous) {
                    if (!handle.IsNull()) {
                        if (auto pushed = retired.TryPushBack(handle); !pushed) {
                            return pushed;
                        }
                    }
                }

                buffers.skyCube = cubeHandle.Value();
                buffers.skyIrradiance = irradianceHandle.Value();
                buffers.skyCaptureCube = captureHandle;
                buffers.skyWorkCube = RenderHandle{};
                buffers.skyCubeSize = frame.resolution;
                buffers.skyCaptured = frame.desc;
                buffers.skyCaptureSerial += frame.desc.realTimeCapture ? 0u : 1u;
                out.cube = captured.Value().convolved;
                out.irradiance = captured.Value().irradiance;
            } else {
                if (auto sliced = AddSkyLightTimeSlicePasses(
                        device, handles, graph, cache, buffers, work, inputs, cloudShadow, bindings,
                        frame.resolution, retired, out.cube, out.irradiance);
                    !sliced) {
                    return sliced;
                }

                buffers.skyCaptured = frame.desc;
            }
        } else {
            auto cube = graph.ImportTexture(buffers.skyCube, "SkyLightCube",
                                            SkyLightCubeImportOptions(buffers.skyCubeSize));
            auto irradiance = graph.ImportTexture(buffers.skyIrradiance, "SkyLightIrradiance");
            if (!cube || !irradiance) {
                return Result<void>::Failure(!cube ? cube.Error() : irradiance.Error());
            }

            out.cube = cube.Value();
            out.irradiance = irradiance.Value();
        }

        constants.skyLightColor = {static_cast<float>(frame.desc.color.x * frame.colorScale),
                                   static_cast<float>(frame.desc.color.y * frame.colorScale),
                                   static_cast<float>(frame.desc.color.z * frame.colorScale), 1.0f};
        constants.skyLightParameters = {
            static_cast<float>(SkyLightCubeMipCount(frame.resolution) - 1),
            static_cast<float>(static_cast<uint32>(frame.desc.diffuse)),
            frame.desc.castShadows ? 1.0f : 0.0f, 0.0f};
    } else {
        // sky light가 없으면 capture를 놓고 검은 cube·0 버퍼를 묶는다(셰이딩 없음 상수).
        const RenderHandle previous[] = {buffers.skyCube, buffers.skyIrradiance};
        for (const RenderHandle handle : previous) {
            if (!handle.IsNull()) {
                if (auto pushed = retired.TryPushBack(handle); !pushed) {
                    return pushed;
                }
            }
        }

        buffers.skyCube = RenderHandle{};
        buffers.skyIrradiance = RenderHandle{};
        buffers.skyCubeSize = 0;
        buffers.skyCaptured = RenderSkyLightDesc{};
        if (auto black = CreateSkyLightBlackResources(graph, out.cube, out.irradiance); !black) {
            return black;
        }
    }

    out.values = constants;
    if (auto set = buffers.skyLightConstants->SetStruct(constants); !set) {
        return set;
    }

    return buffers.skyLightConstants->Commit(device);
}

Result<void> RendererGpu::ResolveAmbientCubemapDraws(
    graphics::Device& device, const RenderHandleTable& handles, RenderGraph& graph,
    Array<ImportedTexture>& importedTextures, const RenderViewResult& view, AmbientCubemapDraw* out,
    uint32& count) noexcept {
    count = 0;
    const PostSettings& post = view.view.post;
    const uint32 entries = post.ambientCubemapCount < PostSettings::MaxAmbientCubemaps
                               ? post.ambientCubemapCount
                               : PostSettings::MaxAmbientCubemaps;
    for (uint32 index = 0; index < entries; ++index) {
        const PostAmbientCubemap& entry = post.ambientCubemaps[index];
        if (entry.cubemap.IsNull()) {
            continue;
        }

        const char* reason = nullptr;
        auto state = handles.State(RenderHandle{entry.cubemap.slot});
        auto texture = handles.Texture(RenderHandle{entry.cubemap.slot});
        if (!state || state.Value() != RenderResourceState::Ready || !texture) {
            reason = "is not a ready texture";
        } else if (auto shape = device.GetTextureSubresources(texture.Value());
                   shape && shape.Value().slices != CubeFaceCount) {
            reason = "is not a cube texture";
        }

        if (reason != nullptr) {
            if (ambientCubemapReported_[index].Report(entry.cubemap)) {
                Log::Warning(LogRenderer,
                             "The ambient cubemap {Entry} of view {Index} {Reason}; the entry is "
                             "skipped",
                             index, view.view.id.slot.index, reason);
            }

            continue;
        }

        ambientCubemapReported_[index].Forget(entry.cubemap);
        auto imported = ImportTextureOnce(device, handles, graph, importedTextures,
                                          RenderHandle{entry.cubemap.slot});
        if (!imported) {
            return Result<void>::Failure(imported.Error());
        }

        AmbientCubemapDraw& draw = out[count++];
        draw.cubemap = imported.Value();
        for (uint32 channel = 0; channel < 3; ++channel) {
            draw.tintMulScale[channel] = entry.tintMulScale[channel];
        }
    }

    return Result<void>::Success();
}

Result<void> RendererGpu::AddScenePasses(graphics::Device& device, RenderHandleTable& handles,
                                         RenderGraph& graph, PipelineCache& cache,
                                         RenderSceneId scene, Array<RendererSceneOutput>& outputs,
                                         Array<RenderHandle>& retired,
                                         RendererDisplayTarget* display) noexcept {
    if (shaders_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    lastFrameEditorComposites_ = 0;
    lastFrameDebugComposites_ = 0;
    lastFrameElementGroupDepths_ = 0;
    lastFrameSelectionOutlines_ = 0;
    lastFramePostMaterials_ = 0;
    lastFrameVolumetricFogHistoryViews_ = 0;
    lastFrameLightShaftHistories_ = 0;
    lastFrameRoughRefractionViews_ = 0;
    lastFrameRoughRefractionHistories_ = 0;
    lastFrameShadowCacheModes_.Clear();
    // 앞 프레임 picking 결과를 게시하지 않았다(처리기가 RendererLaneScenes::FinishFrame을 부르지
    // 않았다 — 49.4절 SP-RN2a): 그 요청은 결과를 받지 못한다.
    if (!editorPickResults_.IsEmpty() && editorPickResultsFrame_ != renderer_->FrameNumber()) {
        Log::Error(LogRenderer,
                   "{Count} editor pick results were not posted for readback "
                   "(FinishFrame was not called after the graph); they are dropped",
                   static_cast<uint64>(editorPickResults_.Size()));
        for (const EditorPickExport& result : editorPickResults_) {
            (void)retired.TryPushBack(result.handle);
        }

        editorPickResults_.Clear();
    }

    editorPickResultsFrame_ = renderer_->FrameNumber();
    if (terrainGrassResultsFrame_ != renderer_->FrameNumber()) {
        DropTerrainGrassResults(retired);
        terrainGrassResultsFrame_ = renderer_->FrameNumber();
    }

    if (surfaceTraceResultsFrame_ != renderer_->FrameNumber()) {
        DropSurfaceTraceResults(retired);
        surfaceTraceResultsFrame_ = renderer_->FrameNumber();
    }

    if (targetDrawResultsFrame_ != renderer_->FrameNumber()) {
        if (!targetDrawResults_.IsEmpty()) {
            Log::Error(LogRenderer,
                       "{Count} render target draw results were not posted (FinishFrame was not "
                       "called after the graph); they are dropped",
                       static_cast<uint64>(targetDrawResults_.Size()));
            targetDrawResults_.Clear();
        }

        targetDrawResultsFrame_ = renderer_->FrameNumber();
    }

    // view·묶음은 마지막 ApplyFrame 것이다(다른 장면의 버퍼에 쓰지 않게 장면을 맞춘다).
    SceneBuffers* found = FindScene(scene);
    if (!(renderer_->LastScene() == scene) || found == nullptr ||
        found->uploadedFrame != renderer_->FrameNumber()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 전역 이방성은 그래프 기록 전에 장치에 준다(33.2절 — 바뀐 값은 이 프레임 기록부터).
    ApplyMaxAnisotropy(device);
    if (auto prepared = PrepareSceneDepth(device); !prepared) {
        return prepared;
    }

    DecideMsaaSampleCount(device);
    if (auto prepared = PrepareHzb(device, cache); !prepared) {
        return prepared;
    }

    if (auto prepared = PrepareLightGridPipelines(*shaders_, cache, lightGrid_); !prepared) {
        return prepared;
    }

    if (auto prepared = PrepareInstanceCullingPipelines(*shaders_, cache, instanceCulling_);
        !prepared) {
        return prepared;
    }

    virtualTextureBindings_.BeginGraph(renderer_->FrameNumber());
    virtualTextureFeedback_.BeginGraph(renderer_->FrameNumber());
    // sparse volume texture 갱신이 view pass보다 먼저다(48.8절 9 — UE BeginAsyncUpdate 자리).
    if (auto prepared = PrepareSparseVolumeTextures(device, handles, graph, cache, retired);
        !prepared) {
        return prepared;
    }

    // 장면 거리장도 view pass보다 먼저다(37.5b절 — UE UpdateGpuScene 뒤의 distance field 갱신
    // 자리).
    const SceneGpuFrame sceneFrame{
        device, handles, graph, cache, *shaders_, retired, renderer_->FrameNumber()};
    // 장치가 담지 못하는 표는 그 기능만 끈다(표가 까닭을 한 번 알린다 — 읽는 곳은 binding을 찾지
    // 못한다). 다른 오류는 장면을 멈춘다.
    const auto stopsScene = [](const Result<void>& prepared) noexcept {
        return !prepared && prepared.Error() != ErrorCode::CapacityExceeded;
    };
    if (auto prepared = distanceFields_.Prepare(sceneFrame, renderer_->DistanceFields(), scene);
        stopsScene(prepared)) {
        return prepared;
    }

    if (auto prepared = globalDistanceFields_.Prepare(sceneFrame, renderer_->DistanceFields(),
                                                      distanceFields_, scene);
        stopsScene(prepared)) {
        return prepared;
    }

    // Polyte page와 표다(Docs/Design/Polyte 4.1절 — UE FStreamingManager::BeginAsyncUpdate 자리).
    // 어떤 오류든 장면을 멈추지 않고 다음 프레임부터 대체 메시로 그린다(PYD24).
    if (polyteViews_.TakeOpened()) {
        renderer_->Polyte().MarkAvailable();
    }

    if (virtualShadowsReopened_) {
        virtualShadowsReopened_ = false;
        renderer_->VirtualShadows().MarkAvailable();
    }

    if (auto prepared = polyte_.Prepare(sceneFrame, renderer_->Polyte()); !prepared) {
        renderer_->Polyte().MarkUnavailable(ErrorCodeName(prepared.Error()));
    }

    // Radia 표다(37.5f절 4.1 — UE UpdateLumenScene의 업로드 자리).
    if (const GpuScene* gpuRows = renderer_->FindGpuScene(scene); gpuRows != nullptr) {
        if (auto prepared = radiaScenes_.Prepare(sceneFrame, renderer_->Radia(), *gpuRows, scene);
            stopsScene(prepared)) {
            return prepared;
        }
    }

    // surface cache atlas다(37.5g절 4.2). 카드는 그림자 뒤에 찍는다.
    if (auto prepared = radiaSurfaces_.Prepare(sceneFrame, renderer_->Radia(), scene);
        stopsScene(prepared)) {
        return prepared;
    }

    if (auto prepared = PrepareRadiaLighting(sceneFrame, scene); stopsScene(prepared)) {
        return prepared;
    }

    SceneBuffers& buffers = *found;
    // 볼륨 라이트맵 올리기도 읽는 pass보다 먼저다(30.6.10절 RS7e4).
    if (auto recorded =
            buffers.volumeLightmap.Record(graph, cache, *shaders_, volumeLightmapShaders_, retired);
        !recorded) {
        return recorded;
    }

    // 보기 모드 Lightmap Density·Lightmap Texels의 view가 읽는 texel 상태(42.5g절)다.
    const RenderScene* const texelScene = renderer_->FindScene(scene);
    if (texelScene == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    bool hasDensityView = false;
    bool hasTexelView = false;
    for (const RenderViewResult& view : renderer_->Views()) {
        hasDensityView = hasDensityView || view.view.lightmapDensity;
        hasTexelView = hasTexelView || view.view.viewMode == RenderViewMode::LightmapTexels;
    }

    GraphBufferView lightmapTexelMarks;
    if (hasDensityView) {
        auto marks = buffers.lightmapTexels.Record(graph, handles, texelScene->LightmapTexels(),
                                                   hasTexelView, retired);
        if (!marks) {
            return Result<void>::Failure(marks.Error());
        }

        lightmapTexelMarks = marks.Value();
    } else if (texelScene->LightmapTexels().Words().IsEmpty()) {
        buffers.lightmapTexels.Release(retired);
    }

    // 켜진 볼륨 라이트맵이 있으면 라이트맵 없는 물체를 볼륨 정책으로 그린다(30.6.10절 RS7e4c).
    const RenderVolumeLightmapTable* const volumeLightmaps = renderer_->FindVolumeLightmaps(scene);
    const bool hasVolumeLightmap = volumeLightmaps != nullptr && volumeLightmaps->IsEnabled() &&
                                   !buffers.volumeLightmap.GraphStack().IsNull();

    const Span<const RenderViewResult> frameViews = renderer_->Views();
    // 직전 HZB: 이번 프레임에도 있고 이어지며(historyReset 아님) 크기가 같고 handle이 Ready인(직전
    // 그래프가 성공한) view만 PreviousHzb로 둔다. 담겨 있던 handle은 모두 retired로 넘긴다(주인은
    // 이 그래프를 실행한 뒤 회수한다).
    buffers.previousHzb.Clear();
    for (const HzbEntry& entry : buffers.latestHzb) {
        auto furthestState = handles.State(entry.handles.furthest);
        auto closestState = handles.State(entry.handles.closest);
        const bool ready = furthestState && closestState &&
                           furthestState.Value() == RenderResourceState::Ready &&
                           closestState.Value() == RenderResourceState::Ready;
        for (const RenderViewResult& view : frameViews) {
            if (ready && view.view.id == entry.view && !view.historyReset &&
                HzbSizeFor(view.view.renderSize) == entry.handles.size) {
                (void)buffers.previousHzb.TryPushBack(entry);
            }
        }

        const RenderHandle pair[] = {entry.handles.furthest, entry.handles.closest};
        for (const RenderHandle handle : pair) {
            if (auto pushed = retired.TryPushBack(handle); !pushed) {
                return pushed;
            }
        }
    }

    buffers.latestHzb.Clear();
    // 직전 노출(29.3절): 이번 프레임에도 있고 이어지며 handle이 Ready인 view만. 담겨 있던 handle은
    // 모두 retired로 넘긴다(HZB와 같다).
    buffers.previousExposure.Clear();
    buffers.temporalExposure.Clear();
    // 외부 업스케일러가 놓은 handle(지난 프레임까지 놓은 view·크기가 바뀌어 다시 만든 자원)은 이
    // 그래프 뒤에 회수한다(50.6절 UP2c). 아래 예약보다 먼저 붙인다(이번 프레임에 놓는 view는 다음
    // 프레임에 붙는다 — 어댑터는 놓은 자원을 다시 쓰지 않는다).
    TakeTemporalUpscalerHandles(retired);
    // retired 자리를 먼저 확보한다 — 넘기는 도중 실패하면 넘긴 handle이 latest에 남아 다음 프레임에
    // 다시 retire되거나 import된다.
    if (auto reserved = retired.TryReserve(
            retired.Size() + buffers.latestExposure.Size() + buffers.latestExposureReadback.Size() +
            buffers.latestTemporal.Size() + buffers.latestSsrInput.Size() +
            buffers.latestGtaoHistory.Size() + buffers.latestSsrHistory.Size() +
            buffers.latestSubsurfaceHistory.Size() + 2 * buffers.latestDepthOfFieldHistory.Size() +
            buffers.latestReprojectionColor.Size() +
            BloomKernelTextureCount * buffers.bloomKernels.Size() +
            2 * buffers.latestVolumetricFog.Size() + buffers.latestLightShaft.Size() +
            buffers.latestRoughRefraction.Size() + 3 * buffers.latestVolumetricCloud.Size() +
            2 * buffers.latestVolumetricCloudShadow.Size() +
            3 * TranslucencyLightingVolumeCascadeCount *
                buffers.latestTranslucencyLightingVolume.Size() +
            buffers.replacedInstanceData.Size() + 7);
        !reserved) {
        return reserved;
    }

    // 더 큰 버퍼로 바꾼 GPU Scene의 옛 버퍼다(55.4절).
    (void)retired.TryAppend(buffers.replacedInstanceData.View());
    buffers.replacedInstanceData.Clear();

    for (const ExposureEntry& entry : buffers.latestExposure) {
        auto state = handles.State(entry.handle);
        const bool ready = state && state.Value() == RenderResourceState::Ready;
        for (const RenderViewResult& view : frameViews) {
            if (ready && view.view.id == entry.view && !view.historyReset) {
                if (auto pushed = buffers.previousExposure.TryPushBack(entry); !pushed) {
                    Log::Error(LogRenderer,
                               "Exposure history of view {Index} dropped (the list could not "
                               "grow): {Error}",
                               entry.view.slot.index, ErrorCodeName(pushed.Error()));
                }
            }

            // TAA·SSR 시간 필터 노출 lookup은 cut에도 직전 노출이다(29.9절 — UE 노출 버퍼는 cut에
            // 남는다). SSR 시간 필터(34.2절 RS10c)는 시간 AA가 아닌 view에서도 읽으므로 이번
            // 프레임의 모든 view에 둔다(쓰는 쪽이 view로 고른다).
            if (ready && view.view.id == entry.view) {
                if (auto pushed = buffers.temporalExposure.TryPushBack(entry); !pushed) {
                    Log::Error(LogRenderer,
                               "Temporal exposure lookup of view {Index} dropped (the list could "
                               "not grow): {Error}",
                               entry.view.slot.index, ErrorCodeName(pushed.Error()));
                }
            }
        }

        (void)retired.TryPushBack(entry.handle);
    }

    buffers.latestExposure.Clear();
    // 노출 readback 회수·요청은 그래프 기록 전이다(51.4.1절 PP1a — 장치 BeginFrame은 그래프 실행
    // 안이라 지금은 기록 중이 아니다).
    UpdateExposureReadbacks(device, handles, buffers, frameViews, retired);
    RequestLightGridFeedback(device, handles, buffers, retired);
    RequestRadiaFeedback(device, handles, buffers, retired);
    polyteViews_.BeginFrame(sceneFrame, renderer_->Polyte().Settings());
    polyteShadowLists_.BeginFrame(sceneFrame, PolyteShadowSettingsOf(renderer_->Polyte().Settings(),
                                                                     renderer_->ShadowConfig()));
    // 가상 그림자의 풀이다(Docs/Design/VirtualShadows 8.1절). 지난 표를 읽는 앞쪽 pass보다 먼저
    // 연다.
    VirtualShadowFrameInputs virtualShadowInputs;
    virtualShadowInputs.scene = scene;
    virtualShadowInputs.shadows = &renderer_->VirtualShadows();
    virtualShadowInputs.polyte =
        PolyteShadowSettingsOf(renderer_->Polyte().Settings(), renderer_->ShadowConfig());
    virtualShadowInputs.polyteRevision =
        static_cast<uint32>(renderer_->Polyte().Streaming().Revision());
    virtualShadowInputs.scans = &lightGrid_;
    if (auto begun = virtualShadows_.BeginFrame(sceneFrame, virtualShadowInputs); !begun) {
        renderer_->VirtualShadows().MarkUnavailable("page pool", ErrorCodeName(begun.Error()));
    }

    renderer_->VirtualShadows().ReportPages(scene, virtualShadows_.StatsOf(scene));

    polyteViewLists_.BeginFrame(sceneFrame, renderer_->Polyte().Settings());
    polyteCardLists_.BeginFrame(sceneFrame, PolyteCardSettingsOf(renderer_->Polyte().Settings()));
    // 반투명 조명 볼륨 history(52.5절 TLV1)는 이번 프레임에 없는 view의 것을 놓는다(다른 view
    // 이력과 같은 규칙).
    for (usize index = buffers.translucencyLightingVolumeViews.Size(); index > 0; --index) {
        bool present = false;
        for (const RenderViewResult& view : frameViews) {
            present =
                present || view.view.id == buffers.translucencyLightingVolumeViews[index - 1].view;
        }

        if (!present) {
            (void)buffers.translucencyLightingVolumeViews.TryRemoveAt(index - 1);
        }
    }

    // 직전 반투명 조명 볼륨 history(52.10절 TLV5a): 이번 프레임에도 있고 이어지며(historyReset
    // 아님) handle 넷이 모두 Ready인 view만. Dim은 쓸 때 본다. 표지 handle(52.11절 TLV5b3)이
    // Ready가 아니면 그 표지만 비운다(볼륨 history는 쓴다 — 표지 history 없음).
    buffers.previousTranslucencyLightingVolume.Clear();
    for (const TranslucencyLightingVolumeHistoryEntry& entry :
         buffers.latestTranslucencyLightingVolume) {
        bool usable = true;
        TranslucencyLightingVolumeHistoryEntry previous = entry;
        for (uint32 cascade = 0; cascade < TranslucencyLightingVolumeCascadeCount; ++cascade) {
            const RenderHandle volumeHandles[] = {entry.ambient[cascade],
                                                  entry.directional[cascade]};
            for (const RenderHandle handle : volumeHandles) {
                auto state = handles.State(handle);
                usable = usable && state && state.Value() == RenderResourceState::Ready;
            }

            if (!entry.marks[cascade].IsNull()) {
                auto state = handles.State(entry.marks[cascade]);
                if (!state || state.Value() != RenderResourceState::Ready) {
                    previous.marks[cascade] = RenderHandle{};
                }
            }
        }

        for (const RenderViewResult& view : frameViews) {
            if (usable && view.view.id == entry.view && !view.historyReset) {
                if (auto pushed = buffers.previousTranslucencyLightingVolume.TryPushBack(previous);
                    !pushed) {
                    Log::Error(LogRenderer,
                               "Translucency lighting volume history of view {Index} dropped (the "
                               "list could not grow): {Error}",
                               entry.view.slot.index, ErrorCodeName(pushed.Error()));
                }
            }
        }

        // 위에서 자리를 확보했다.
        for (uint32 cascade = 0; cascade < TranslucencyLightingVolumeCascadeCount; ++cascade) {
            (void)retired.TryPushBack(entry.ambient[cascade]);
            (void)retired.TryPushBack(entry.directional[cascade]);
            if (!entry.marks[cascade].IsNull()) {
                (void)retired.TryPushBack(entry.marks[cascade]);
            }
        }
    }

    buffers.latestTranslucencyLightingVolume.Clear();
    // 이번 프레임 TemporalAA 자리 방식(50.5절 UP1)을 history 잇기 전에 정한다.
    UpdateTemporalUpscalerViews(buffers, frameViews);
    // 직전 TAA history(29.9절): 이번 프레임에도 TAA이고 이어지며(historyReset 아님) handle이
    // Ready이고 같은 방식(50.5절 UP1 5)인 view만. 크기가 바뀌어도 이어 쓴다.
    buffers.previousTemporal.Clear();
    for (const TemporalHistoryEntry& entry : buffers.latestTemporal) {
        auto state = handles.State(entry.handle);
        const bool ready = state && state.Value() == RenderResourceState::Ready;
        for (const RenderViewResult& view : frameViews) {
            // 장면 색 추출(RS10d3)은 이번 프레임에도 시간 AA가 아닌 view만 이어 쓴다.
            if (ready && view.view.id == entry.view && !view.historyReset &&
                view.view.temporalAA == entry.temporalAA &&
                buffers.temporalUpscalerViews.MethodOf(view.view.id) == entry.method) {
                if (auto pushed = buffers.previousTemporal.TryPushBack(entry); !pushed) {
                    Log::Error(LogRenderer,
                               "Temporal history of view {Index} dropped (the list could not "
                               "grow): {Error}",
                               entry.view.slot.index, ErrorCodeName(pushed.Error()));
                }
            }
        }

        // 위에서 자리를 확보했다.
        (void)retired.TryPushBack(entry.handle);
    }

    buffers.latestTemporal.Clear();
    // 직전 SSR 입력(51.9.6절 PP6c)이다. 이어지는 view만 쓴다.
    buffers.previousSsrInput.Clear();
    for (const TemporalHistoryEntry& entry : buffers.latestSsrInput) {
        auto state = handles.State(entry.handle);
        const bool ready = state && state.Value() == RenderResourceState::Ready;
        for (const RenderViewResult& view : frameViews) {
            if (ready && view.view.id == entry.view && !view.historyReset) {
                if (auto pushed = buffers.previousSsrInput.TryPushBack(entry); !pushed) {
                    Log::Error(LogRenderer,
                               "Screen space reflection input of view {Index} dropped (the list "
                               "could not grow): {Error}",
                               entry.view.slot.index, ErrorCodeName(pushed.Error()));
                }
            }
        }

        // 위에서 자리를 확보했다.
        (void)retired.TryPushBack(entry.handle);
    }

    buffers.latestSsrInput.Clear();
    // 직전 GTAO 이력(30.4절 RS7c3b): 이번 프레임에도 있고 이어지며(historyReset 아님) handle이
    // Ready인 view만. 크기가 바뀌어도 이어 쓴다(자기 extent·사각형으로 읽는다).
    buffers.previousGtaoHistory.Clear();
    for (const GtaoHistoryEntry& entry : buffers.latestGtaoHistory) {
        auto state = handles.State(entry.handle);
        const bool ready = state && state.Value() == RenderResourceState::Ready;
        for (const RenderViewResult& view : frameViews) {
            if (ready && view.view.id == entry.view && !view.historyReset) {
                if (auto pushed = buffers.previousGtaoHistory.TryPushBack(entry); !pushed) {
                    Log::Error(LogRenderer,
                               "GTAO history of view {Index} dropped (the list could not grow): "
                               "{Error}",
                               entry.view.slot.index, ErrorCodeName(pushed.Error()));
                }
            }
        }

        // 위에서 자리를 확보했다.
        (void)retired.TryPushBack(entry.handle);
    }

    buffers.latestGtaoHistory.Clear();
    if (auto begun = buffers.radiaGather.BeginFrame(handles, frameViews, retired); !begun) {
        return begun;
    }

    if (auto begun = buffers.rayShadowHistory.BeginFrame(handles, frameViews, retired); !begun) {
        return begun;
    }

    if (auto begun = buffers.pathTracingHistory.BeginFrame(handles, frameViews, retired); !begun) {
        return begun;
    }

    // 직전 SSR 시간 필터 출력(34.2절 RS10c): 이번 프레임에도 있고 이어지며(historyReset 아님)
    // handle이 Ready인 view만. 이번 프레임에 그 pass를 돌리지 않으면 import하지 않는다(UE
    // PrevFrameViewInfo — 한 프레임이라도 건너뛰면 사라진다).
    buffers.previousSsrHistory.Clear();
    for (const ScreenSpaceReflectionHistoryEntry& entry : buffers.latestSsrHistory) {
        auto state = handles.State(entry.handle);
        const bool ready = state && state.Value() == RenderResourceState::Ready;
        for (const RenderViewResult& view : frameViews) {
            if (ready && view.view.id == entry.view && !view.historyReset) {
                if (auto pushed = buffers.previousSsrHistory.TryPushBack(entry); !pushed) {
                    Log::Error(LogRenderer,
                               "SSR history of view {Index} dropped (the list could not grow): "
                               "{Error}",
                               entry.view.slot.index, ErrorCodeName(pushed.Error()));
                }
            }
        }

        // 위에서 자리를 확보했다.
        (void)retired.TryPushBack(entry.handle);
    }

    buffers.latestSsrHistory.Clear();
    // 직전 DOF 입력 TAA 결과(51.5.9절 PP2d)도 같은 규칙이다.
    buffers.previousDepthOfFieldHistory.Clear();
    for (const DepthOfFieldHistoryEntry& entry : buffers.latestDepthOfFieldHistory) {
        const auto ready = [&](RenderHandle handle) noexcept {
            auto state = handles.State(handle);
            return state && state.Value() == RenderResourceState::Ready;
        };
        const bool usable = ready(entry.color) && (entry.coc.IsNull() || ready(entry.coc));
        for (const RenderViewResult& view : frameViews) {
            if (usable && view.view.id == entry.view && !view.historyReset) {
                if (auto pushed = buffers.previousDepthOfFieldHistory.TryPushBack(entry); !pushed) {
                    Log::Error(LogRenderer,
                               "Depth of field history of view {Index} dropped (the list could "
                               "not grow): {Error}",
                               entry.view.slot.index, ErrorCodeName(pushed.Error()));
                }
            }
        }

        // 위에서 자리를 확보했다.
        (void)retired.TryPushBack(entry.color);
        if (!entry.coc.IsNull()) {
            (void)retired.TryPushBack(entry.coc);
        }
    }

    buffers.latestDepthOfFieldHistory.Clear();
    // 직전 재투영 가시화 색(51.6.8절 PP3e)도 같은 규칙이다.
    buffers.previousReprojectionColor.Clear();
    for (const ReprojectionColorEntry& entry : buffers.latestReprojectionColor) {
        auto state = handles.State(entry.handle);
        const bool ready = state && state.Value() == RenderResourceState::Ready;
        for (const RenderViewResult& view : frameViews) {
            if (ready && view.view.id == entry.view && !view.historyReset) {
                if (auto pushed = buffers.previousReprojectionColor.TryPushBack(entry); !pushed) {
                    Log::Error(LogRenderer,
                               "Reprojection color of view {Index} dropped (the list could not "
                               "grow): {Error}",
                               entry.view.slot.index, ErrorCodeName(pushed.Error()));
                }
            }
        }

        // 위에서 자리를 확보했다.
        (void)retired.TryPushBack(entry.handle);
    }

    buffers.latestReprojectionColor.Clear();
    BeginBloomKernelFrame(handles, buffers, retired);
    BeginSmaaFrame(handles, buffers, retired);
    // 직전 Burley 품질 history(32.9.5절 RS9b4b2): 이번 프레임에도 있고 handle이 Ready인 view만.
    // UE처럼 historyReset에도 남긴다(OffScreen 판정이 막는다). extent는 import 때 본다.
    buffers.previousSubsurfaceHistory.Clear();
    for (const SubsurfaceHistoryEntry& entry : buffers.latestSubsurfaceHistory) {
        auto state = handles.State(entry.handle);
        const bool ready = state && state.Value() == RenderResourceState::Ready;
        for (const RenderViewResult& view : frameViews) {
            if (ready && view.view.id == entry.view) {
                if (auto pushed = buffers.previousSubsurfaceHistory.TryPushBack(entry); !pushed) {
                    Log::Error(LogRenderer,
                               "Subsurface history of view {Index} dropped (the list could not "
                               "grow): {Error}",
                               entry.view.slot.index, ErrorCodeName(pushed.Error()));
                }
            }
        }

        // 위에서 자리를 확보했다.
        (void)retired.TryPushBack(entry.handle);
    }

    buffers.latestSubsurfaceHistory.Clear();
    // 직전 볼륨 안개 history(40.5c절 VF3 — UE bTemporalHistoryIsValid): 이번 프레임에도 있고
    // 이어지며(historyReset 아님) handle이 Ready인 view만. 격자·Z 분포는 쓸 때 본다.
    buffers.previousVolumetricFog.Clear();
    for (const VolumetricFogHistoryEntry& entry : buffers.latestVolumetricFog) {
        const auto ready = [&](RenderHandle handle) noexcept {
            auto state = handles.State(handle);
            return state && state.Value() == RenderResourceState::Ready;
        };
        const bool usable = ready(entry.scattering) &&
                            (entry.conservativeDepth.IsNull() || ready(entry.conservativeDepth));
        for (const RenderViewResult& view : frameViews) {
            if (usable && view.view.id == entry.view && !view.historyReset) {
                if (auto pushed = buffers.previousVolumetricFog.TryPushBack(entry); !pushed) {
                    Log::Error(LogRenderer,
                               "Volumetric fog history of view {Index} dropped (the list could not "
                               "grow): {Error}",
                               entry.view.slot.index, ErrorCodeName(pushed.Error()));
                }
            }
        }

        // 위에서 자리를 확보했다.
        (void)retired.TryPushBack(entry.scattering);
        if (!entry.conservativeDepth.IsNull()) {
            (void)retired.TryPushBack(entry.conservativeDepth);
        }
    }

    buffers.latestVolumetricFog.Clear();
    // 직전 광선 축 TAA 결과(40.5h절 LS1c): 이번 프레임에도 있고 이어지는 view의 Ready handle만.
    // 크기는 쓸 때 본다. 장면에서 빠진 광원·그리지 않은 view의 것은 여기서 놓는다(UE
    // TrimHistoryRenderTargets).
    buffers.previousLightShaft.Clear();
    for (const LightShaftHistoryEntry& entry : buffers.latestLightShaft) {
        auto state = handles.State(entry.handle);
        const bool usable = state && state.Value() == RenderResourceState::Ready;
        for (const RenderViewResult& view : frameViews) {
            if (usable && view.view.id == entry.view && !view.historyReset) {
                if (auto pushed = buffers.previousLightShaft.TryPushBack(entry); !pushed) {
                    Log::Error(LogRenderer,
                               "Light shaft history of view {Index} dropped (the list could not "
                               "grow): {Error}",
                               entry.view.slot.index, ErrorCodeName(pushed.Error()));
                }
            }
        }

        // 위에서 자리를 확보했다.
        (void)retired.TryPushBack(entry.handle);
    }

    buffers.latestLightShaft.Clear();
    // 직전 거친 굴절 배경 TAA 결과(53.10절 FU10)다. 규칙은 광선 축과 같다.
    buffers.previousRoughRefraction.Clear();
    for (const RoughRefractionHistoryEntry& entry : buffers.latestRoughRefraction) {
        auto state = handles.State(entry.handle);
        const bool usable = state && state.Value() == RenderResourceState::Ready;
        for (const RenderViewResult& view : frameViews) {
            if (usable && view.view.id == entry.view && !view.historyReset) {
                if (auto pushed = buffers.previousRoughRefraction.TryPushBack(entry); !pushed) {
                    Log::Error(LogRenderer,
                               "Rough refraction history of view {Index} dropped (the list could "
                               "not grow): {Error}",
                               entry.view.slot.index, ErrorCodeName(pushed.Error()));
                }
            }
        }

        // 위에서 자리를 확보했다.
        (void)retired.TryPushBack(entry.handle);
    }

    buffers.latestRoughRefraction.Clear();
    // 직전 볼륨 구름 재구성 결과(44.5c절 VC3 — UE bHistoryValid = !camera cut && 직전 RT 있음):
    // 이번 프레임에도 있고 이어지는 view의 Ready handle만. 크기는 쓸 때 본다.
    buffers.previousVolumetricCloud.Clear();
    for (const VolumetricCloudHistoryEntry& entry : buffers.latestVolumetricCloud) {
        const auto ready = [&](RenderHandle handle) noexcept {
            auto state = handles.State(handle);
            return state && state.Value() == RenderResourceState::Ready;
        };
        const bool usable =
            ready(entry.color) && ready(entry.depth) && (!entry.minMax || ready(entry.secondary));
        for (const RenderViewResult& view : frameViews) {
            if (usable && view.view.id == entry.view && !view.historyReset) {
                if (auto pushed = buffers.previousVolumetricCloud.TryPushBack(entry); !pushed) {
                    Log::Error(LogRenderer,
                               "Volumetric cloud history of view {Index} dropped (the list could "
                               "not grow): {Error}",
                               entry.view.slot.index, ErrorCodeName(pushed.Error()));
                }
            }
        }

        // 위에서 자리를 확보했다.
        (void)retired.TryPushBack(entry.color);
        (void)retired.TryPushBack(entry.depth);
        if (!entry.secondary.IsNull()) {
            (void)retired.TryPushBack(entry.secondary);
        }
    }

    buffers.latestVolumetricCloud.Clear();
    // 직전 구름 그림자 맵 export(44.5d절 VC4 — 시험 readback용, history 아님)를 놓는다.
    for (const VolumetricCloudShadowEntry& entry : buffers.latestVolumetricCloudShadow) {
        // 위에서 자리를 확보했다. 필터가 없으면 최종 맵이 추적 결과다(handle 하나).
        (void)retired.TryPushBack(entry.traced);
        if (entry.map != entry.traced) {
            (void)retired.TryPushBack(entry.map);
        }
    }

    buffers.latestVolumetricCloudShadow.Clear();
    // 직전 반사 capture face 장면 색 export(44.5f절 VC6c2 — 시험 readback)를 놓는다(위에서 자리를
    // 확보했다).
    if (!buffers.latestSkyLightCaptureFaces.IsNull()) {
        (void)retired.TryPushBack(buffers.latestSkyLightCaptureFaces);
        buffers.latestSkyLightCaptureFaces = RenderHandle{};
    }

    // 실시간 capture 구름 시험 export(44.5f절 VC6d2)를 놓는다.
    RenderHandle* skyCloudExports[] = {&buffers.latestSkyCloudAerialPerspective,
                                       &buffers.latestSkyCloudTraceColor,
                                       &buffers.latestSkyCloudTraceDepth};
    for (RenderHandle* exported : skyCloudExports) {
        if (!exported->IsNull()) {
            (void)retired.TryPushBack(*exported);
            *exported = RenderHandle{};
        }
    }

    if (!buffers.latestReflectionCaptureFaces.IsNull()) {
        (void)retired.TryPushBack(buffers.latestReflectionCaptureFaces);
        buffers.latestReflectionCaptureFaces = RenderHandle{};
    }

    // 장면 자원: GPU Scene(import, RGBA32Float typed SRV)과 InstanceIndices(그래프 버퍼, R32Uint
    // typed SRV). 모든 pass가 같은 값을 읽는다.
    auto instanceData = graph.ImportBuffer(buffers.instanceData, "GpuSceneInstanceData");
    if (!instanceData) {
        return Result<void>::Failure(instanceData.Error());
    }

    // 묶음 값과 custom data 테이블이다(55.4절).
    InstanceGroupViews groupViews;
    if (auto uploaded = UploadInstanceGroups(sceneFrame, buffers, scene, groupViews); !uploaded) {
        return uploaded;
    }

    // 올리지 못하면 Polyte 후보를 그리는 view가 아래에서 실패로 알린다.
    GraphBufferView polyteSections;
    if (PolyteSectionTable* sections = renderer_->Polyte().FindSections(scene);
        sections != nullptr && renderer_->Polyte().IsActive()) {
        auto uploaded =
            UploadPolyteSections(sceneFrame, *allocator_, buffers.polyteSections, *sections);
        polyteSections = uploaded ? uploaded.Value() : GraphBufferView{};
    }

    graphics::BufferViewDesc dataView;
    dataView.format = graphics::PixelFormat::RGBA32Float;
    auto instanceDataView = graph.CreateBufferView(instanceData.Value(), dataView);
    // 가시 인스턴스가 없으면 0 하나를 올린다(view는 0원소일 수 없다 — pass는 clear만 한다).
    const Span<const uint32> indices = renderer_->InstanceIndices();
    const uint32 zeroIndex = 0;
    const Span<const uint32> uploadIndices =
        indices.IsEmpty() ? Span<const uint32>(&zeroIndex, 1) : indices;
    graphics::BufferDesc indexDesc;
    indexDesc.size = uploadIndices.Size() * sizeof(uint32);
    indexDesc.usage = graphics::BufferUsage::ShaderRead;
    auto instanceIndices = graph.CreateBuffer(indexDesc, "InstanceIndices");
    if (!instanceDataView || !instanceIndices) {
        return Result<void>::Failure(!instanceDataView ? instanceDataView.Error()
                                                       : instanceIndices.Error());
    }

    if (auto uploaded = graph.UploadBuffer(
            instanceIndices.Value(),
            Span<const uint8>(reinterpret_cast<const uint8*>(uploadIndices.Data()),
                              indexDesc.size));
        !uploaded) {
        return uploaded;
    }

    graphics::BufferViewDesc indexView;
    indexView.format = graphics::PixelFormat::R32Uint;
    auto instanceIndicesView = graph.CreateBufferView(instanceIndices.Value(), indexView);
    MeshPassParameters* parameters = graph.AllocateParameters<MeshPassParameters>();
    auto depthFailures = graph.Arena().TryNew<PassFailures>();
    auto velocityFailures = graph.Arena().TryNew<PassFailures>();
    auto baseFailures = graph.Arena().TryNew<PassFailures>();
    if (!instanceIndicesView || parameters == nullptr || !depthFailures || !velocityFailures ||
        !baseFailures) {
        return Result<void>::Failure(!instanceIndicesView ? instanceIndicesView.Error()
                                                          : ErrorCode::OutOfMemory);
    }

    parameters->sceneResources.instanceData.view = instanceDataView.Value();
    parameters->sceneResources.instanceGroups.view = groupViews.groups;
    parameters->sceneResources.instanceCustomData.view = groupViews.custom;
    parameters->sceneResources.instanceIndices.view = instanceIndicesView.Value();
    // InstanceIndices와 나란한 후보 목록(27.4절 — 간추리기 입력)이다.
    auto entryCandidates =
        UploadUintBuffer(graph, renderer_->InstanceCandidates(), "InstanceCandidates");
    if (!entryCandidates) {
        return Result<void>::Failure(entryCandidates.Error());
    }

    const RenderScene* renderScene = renderer_->FindScene(scene);
    const GpuScene* gpuScene = renderer_->FindGpuScene(scene);
    if (renderScene == nullptr || gpuScene == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // skin 레코드(38.5a절 RS12a — 헤더들 + skinned 행마다 현재·이전 본, RGBA32Float typed)다.
    // 원소가 장치 typed buffer 상한을 넘으면 skinned를 그리지 않는다(Error 한 번 — 조용히 빼지
    // 않는다, RenderBase 결정 R18). 비면 0 하나를 올린다(view는 0원소일 수 없다).
    Array<float> skinValues(*allocator_);
    Array<uint32> skinRows(*allocator_);
    MorphFrameData morphFrame(*allocator_);
    frameSkinRecords_ = Span<const uint32>();
    if (auto built = BuildSkinRecords(*renderScene, renderer_->Meshes(), renderScene->LastFrame(),
                                      device.Caps().limits.texelBufferElements,
                                      device.Caps().limits.texelBufferElements, skinValues,
                                      skinRows, morphFrame);
        !built) {
        if (built.Error() != ErrorCode::Unsupported) {
            return built;
        }

        if (!skinCapacityReported_) {
            skinCapacityReported_ = true;
            Log::Error(LogRenderer,
                       "Skinned mesh bone matrices or morph deltas exceed the device typed buffer "
                       "limit ({Limit} elements); skinned meshes are not drawn, and those that use "
                       "Polyte keep their bind pose (reported once)",
                       device.Caps().limits.texelBufferElements);
        }

        const uint64 slots = math::Min(uint64{renderScene->SkinSlotCount()},
                                       uint64{device.Caps().limits.texelBufferElements});
        if (auto emptied = BuildEmptySkinRecords(static_cast<uint32>(slots), skinValues);
            !emptied) {
            return emptied;
        }
    }

    // 천 섹션 레코드·작업·시뮬레이션 자료(38.5e절 RS12e)다. skin 자료 끝에 붙이므로 올리기 전에
    // 만든다. 넘치면(Unsupported) 그 프레임 천 섹션을 그리지 않는다(Error 한 번 — 결정 R18).
    frameClothReady_ = false;
    if (auto built = BuildClothRecords(*renderScene, renderer_->Meshes(), renderScene->LastFrame(),
                                       device.Caps().limits.texelBufferElements, skinRows.View(),
                                       skinValues, frameCloth_);
        built) {
        frameClothReady_ = true;
    } else if (built.Error() != ErrorCode::Unsupported) {
        return built;
    } else if (!clothCapacityReported_) {
        clothCapacityReported_ = true;
        Log::Error(LogRenderer,
                   "Cloth section records, simulation data or deformed vertices exceed the device "
                   "typed buffer limit ({Limit} elements); cloth sections are not drawn (reported "
                   "once)",
                   device.Caps().limits.texelBufferElements);
    }

    auto skinRecords = graph.Arena().TryNewArray<uint32>(skinRows.Size());
    if (!skinRecords) {
        return Result<void>::Failure(skinRecords.Error());
    }

    for (usize row = 0; row < skinRows.Size(); ++row) {
        skinRecords.Value()[row] = skinRows[row];
    }

    frameSkinRecords_ = Span<const uint32>(skinRecords.Value().Data(), skinRows.Size());
    const float zeroSkin[SkinRecordElementFloats] = {};
    const Span<const float> uploadSkin = skinValues.IsEmpty()
                                             ? Span<const float>(zeroSkin, SkinRecordElementFloats)
                                             : skinValues.View();
    graphics::BufferDesc skinDesc;
    skinDesc.size = uploadSkin.Size() * sizeof(float);
    skinDesc.usage = graphics::BufferUsage::ShaderRead;
    auto skinData = graph.CreateBuffer(skinDesc, "SkinData");
    if (!skinData) {
        return Result<void>::Failure(skinData.Error());
    }

    if (auto uploaded = graph.UploadBuffer(
            skinData.Value(),
            Span<const uint8>(reinterpret_cast<const uint8*>(uploadSkin.Data()), skinDesc.size));
        !uploaded) {
        return uploaded;
    }

    auto skinDataView = graph.CreateBufferView(skinData.Value(), dataView);
    if (!skinDataView) {
        return Result<void>::Failure(skinDataView.Error());
    }

    parameters->sceneResources.skinData.view = skinDataView.Value();
    const PolyteSceneBuffers polyteScene{instanceDataView.Value(), skinDataView.Value(),
                                         groupViews.groups, groupViews.custom, polyteSections};
    // 지형 자료(45.2.9·45.2.10절 TNR1b3b1 — LOD 블록 + 레코드, RGBA32Float typed)다. 비었거나
    // 상한을 넘은 프레임(overLimit — 렌더러가 이미 알렸다)은 0 float4 하나다(skin 자료와 같다 —
    // 그래프는 만든 pass 없는 버퍼 읽기를 거부한다).
    const TerrainFrame& terrainFrame = renderer_->Terrain();
    const shader::ShaderFloat4 zeroTerrain{};
    const Span<const shader::ShaderFloat4> uploadTerrain =
        terrainFrame.data.IsEmpty() ? Span<const shader::ShaderFloat4>(&zeroTerrain, 1)
                                    : terrainFrame.data.View();
    graphics::BufferDesc terrainDesc;
    terrainDesc.size = uploadTerrain.Size() * sizeof(shader::ShaderFloat4);
    terrainDesc.usage = graphics::BufferUsage::ShaderRead;
    auto terrainData = graph.CreateBuffer(terrainDesc, "TerrainData");
    if (!terrainData) {
        return Result<void>::Failure(terrainData.Error());
    }

    if (auto uploaded = graph.UploadBuffer(
            terrainData.Value(),
            Span<const uint8>(reinterpret_cast<const uint8*>(uploadTerrain.Data()),
                              terrainDesc.size));
        !uploaded) {
        return uploaded;
    }

    auto terrainDataView = graph.CreateBufferView(terrainData.Value(), dataView);
    if (!terrainDataView) {
        return Result<void>::Failure(terrainDataView.Error());
    }

    parameters->sceneResources.terrainData.view = terrainDataView.Value();
    // 입자 자료(53.13절 FU13 — 레코드 + 값 + view마다의 색인, RGBA32Uint typed)다. 입자가 없으면 0
    // 원소 하나다.
    const uint32 zeroParticle[4] = {};
    const Span<const uint32> particleWords = renderer_->Particles().Words();
    const Span<const uint32> uploadParticles =
        particleWords.IsEmpty() ? Span<const uint32>(zeroParticle, 4) : particleWords;
    graphics::BufferDesc particleDesc;
    particleDesc.size = uploadParticles.Size() * sizeof(uint32);
    particleDesc.usage = graphics::BufferUsage::ShaderRead;
    auto particleData = graph.CreateBuffer(particleDesc, "ParticleData");
    if (!particleData) {
        return Result<void>::Failure(particleData.Error());
    }

    if (auto uploaded = graph.UploadBuffer(
            particleData.Value(),
            Span<const uint8>(reinterpret_cast<const uint8*>(uploadParticles.Data()),
                              particleDesc.size));
        !uploaded) {
        return uploaded;
    }

    graphics::BufferViewDesc particleView;
    particleView.format = graphics::PixelFormat::RGBA32Uint;
    auto particleDataView = graph.CreateBufferView(particleData.Value(), particleView);
    if (!particleDataView) {
        return Result<void>::Failure(particleDataView.Error());
    }

    parameters->sceneResources.particleData.view = particleDataView.Value();
    if (auto created = CreateParticleMaterialConstants(device, buffers); !created) {
        return created;
    }

    const Span<const RenderViewResult> views = frameViews;
    Array<ImportedBuffer> imported(*allocator_);
    Array<ImportedTexture> importedTextures(*allocator_);
    // 지형 그리기 기록 문맥과 진단 목록이다(45.2.10절 TNR1b3b2).
    TerrainDrawFrame terrainDraw;
    terrainDraw.device = &device;
    terrainDraw.handles = &handles;
    terrainDraw.graph = &graph;
    terrainDraw.cache = &cache;
    terrainDraw.buffers = &buffers;
    terrainDraw.table = &renderScene->Terrains();
    terrainDraw.imported = &imported;
    terrainDraw.importedTextures = &importedTextures;
    terrainDraw.retired = &retired;
    terrainDraw.volumeLightmap = hasVolumeLightmap;
    lastFrameTerrainDraws_.Clear();
    ++buffers.terrainRecordFrame;
    const uint32 terrainLodCells = terrainFrame.lodCellCount;
    // morph 변화량(38.5c절 RS12c): gather 작업마다 CS dispatch 하나(정점마다 고정 순서 가중 합 —
    // atomic 없음)가 MorphDeltas에 쓴다. 메시 morph 자료가 아직 준비되지 않았거나 파이프라인이
    // 없으면 그 행을 이번 프레임 그리지 않는다(조용히 morph 없이 그리지 않는다).
    // gather pass가 하나도 없으면(작업 없음·모두 준비 안 됨) 0 하나를 올린 읽기 버퍼를
    // 묶는다(그래프는 만든 pass 없는 버퍼 읽기를 거부한다 — skinData와 같다).
    GraphBufferView morphDeltasView;
    uint32 gatherPasses = 0;
    if (!morphFrame.jobs.IsEmpty()) {
        auto morphDeltas =
            CreateUintBuffer(graph, static_cast<uint32>(morphFrame.deltaElements), "MorphDeltas");
        if (!morphDeltas) {
            return Result<void>::Failure(morphDeltas.Error());
        }

        auto gathered =
            AddMorphGatherPasses(device, handles, graph, cache, morphFrame,
                                 morphDeltas.Value().write, imported, skinRecords.Value());
        if (!gathered) {
            return Result<void>::Failure(gathered.Error());
        }

        gatherPasses = gathered.Value();
        morphDeltasView = morphDeltas.Value().read;
    }

    if (gatherPasses == 0) {
        const uint32 zeroDelta = 0;
        graphics::BufferDesc zeroDesc;
        zeroDesc.size = sizeof(zeroDelta);
        zeroDesc.usage = graphics::BufferUsage::ShaderRead;
        auto zeroDeltas = graph.CreateBuffer(zeroDesc, "MorphDeltas");
        if (!zeroDeltas) {
            return Result<void>::Failure(zeroDeltas.Error());
        }

        if (auto uploaded = graph.UploadBuffer(
                zeroDeltas.Value(),
                Span<const uint8>(reinterpret_cast<const uint8*>(&zeroDelta), sizeof(zeroDelta)));
            !uploaded) {
            return uploaded;
        }

        graphics::BufferViewDesc zeroView;
        zeroView.format = graphics::PixelFormat::R32Uint;
        auto zeroRead = graph.CreateBufferView(zeroDeltas.Value(), zeroView);
        if (!zeroRead) {
            return Result<void>::Failure(zeroRead.Error());
        }

        morphDeltasView = zeroRead.Value();
    }

    parameters->sceneResources.morphDeltas.view = morphDeltasView;
    // 천 결과(38.5e절 RS12e): 천 변형 작업마다 CS dispatch 하나가 ClothVertices에 쓴다. 매핑 자료가
    // 준비되지 않았거나 파이프라인이 없으면 그 천 섹션을 이번 프레임 그리지 않는다. pass가 하나도
    // 없으면 0 하나를 올린 읽기 buffer를 묶는다(morphDeltas와 같다).
    GraphBufferView clothVerticesView;
    uint32 clothPasses = 0;
    if (frameClothReady_ && !frameCloth_.jobs.IsEmpty()) {
        graphics::BufferDesc simDesc;
        simDesc.size = frameCloth_.simData.Size() * sizeof(float);
        simDesc.usage = graphics::BufferUsage::ShaderRead;
        auto simBuffer = graph.CreateBuffer(simDesc, "ClothSimData");
        if (!simBuffer) {
            return Result<void>::Failure(simBuffer.Error());
        }

        if (auto uploaded = graph.UploadBuffer(
                simBuffer.Value(),
                Span<const uint8>(reinterpret_cast<const uint8*>(frameCloth_.simData.Data()),
                                  simDesc.size));
            !uploaded) {
            return uploaded;
        }

        auto simView = graph.CreateBufferView(simBuffer.Value(), dataView);
        auto clothVertices = CreateUintBuffer(
            graph, static_cast<uint32>(frameCloth_.vertexElements), "ClothVertices");
        if (!simView || !clothVertices) {
            return Result<void>::Failure(!simView ? simView.Error() : clothVertices.Error());
        }

        auto deformed = AddClothDeformPasses(handles, graph, cache, simView.Value(),
                                             clothVertices.Value().write, imported);
        if (!deformed) {
            return Result<void>::Failure(deformed.Error());
        }

        clothPasses = deformed.Value();
        clothVerticesView = clothVertices.Value().read;
    }

    if (clothPasses == 0) {
        auto zeroCloth = UploadZeroClothVertices(graph);
        if (!zeroCloth) {
            return Result<void>::Failure(zeroCloth.Error());
        }

        clothVerticesView = zeroCloth.Value();
    }

    parameters->sceneResources.clothVertices.view = clothVerticesView;
    // 머티리얼 noise LUT 시스템 텍스처(21.13절)다. 모든 메시 pass 파라미터(decal 포함)가 이
    // 구조체를 복사한다. 문맥 전이면 머티리얼을 그리지 않으므로 비워 둔다.
    if (!systemTextures_.perlinNoiseGradient.IsNull()) {
        auto gradient = ImportTextureOnce(device, handles, graph, importedTextures,
                                          systemTextures_.perlinNoiseGradient);
        auto volume = ImportTextureOnce(device, handles, graph, importedTextures,
                                        systemTextures_.perlinNoise3D);
        if (!gradient || !volume) {
            return Result<void>::Failure(!gradient ? gradient.Error() : volume.Error());
        }

        parameters->systemTextures.perlinNoiseGradient.texture = gradient.Value();
        parameters->systemTextures.perlinNoise3D.texture = volume.Value();
    }

    // render target 그리기(Docs/Design/RenderTargetTexture 7.4절)다. 이 장면의 머티리얼이 결과를
    // 같은 프레임에 읽도록 머티리얼을 그리는 첫 pass보다 앞에 둔다. view가 없어도 그린다.
    if (!renderer_->TargetDraws().requests.IsEmpty()) {
        TargetDrawFrame targetDraw{&device, &handles, &graph, &cache, &buffers, &importedTextures};
        const GraphBufferView targetReads[] = {
            instanceDataView.Value(), groupViews.groups,       groupViews.custom,
            skinDataView.Value(),     terrainDataView.Value(), particleDataView.Value(),
            morphDeltasView,          clothVerticesView,       instanceIndicesView.Value()};
        if (auto added = AddTargetDrawPasses(targetDraw, *parameters, targetReads); !added) {
            return added;
        }
    }

    // 메시 pass(그림자·capture 포함)가 인스턴스 묶음 버퍼 둘(55.4절)과 그 텍스처 둘을 읽는다고
    // 선언한다(21.13절 — 선언하지 않은 그래프 자원은 SetParameters가 거부한다). 같은 접근의 중복
    // 선언은 그래프가 받는다. 텍스처 두 칸은 위에서 함께 채운다(gradient만 보면 된다).
    const auto declareMeshInputs = [&](GraphPassAccesses& accesses) noexcept {
        accesses.BufferView(groupViews.groups, graphics::ResourceAccess::SrvGraphics)
            .BufferView(groupViews.custom, graphics::ResourceAccess::SrvGraphics);
        if (!parameters->systemTextures.perlinNoiseGradient.texture.IsNull()) {
            accesses
                .Texture(parameters->systemTextures.perlinNoiseGradient.texture,
                         graphics::ResourceAccess::SrvGraphics)
                .Texture(parameters->systemTextures.perlinNoise3D.texture,
                         graphics::ResourceAccess::SrvGraphics);
        }
    };
    // 지형 grass map(55.7절 TNR10)이다. view가 없어도 그린다.
    if (!renderer_->TerrainGrassMaps().IsEmpty()) {
        const GraphBufferView grassReads[] = {
            instanceDataView.Value(), groupViews.groups,       groupViews.custom,
            skinDataView.Value(),     terrainDataView.Value(), particleDataView.Value(),
            morphDeltasView,          clothVerticesView,       instanceIndicesView.Value()};
        if (auto added = AddTerrainGrassPasses(terrainDraw, *parameters, grassReads); !added) {
            return added;
        }
    }

    // 광선이 맞은 표면의 물리 재질(Docs/Design/MaterialSystem 21.6절)이다. view가 없어도 그린다.
    if (!renderer_->SurfaceMaterialTraces().IsEmpty()) {
        const GraphBufferView traceReads[] = {
            instanceDataView.Value(), groupViews.groups,       groupViews.custom,
            skinDataView.Value(),     terrainDataView.Value(), particleDataView.Value(),
            morphDeltasView,          clothVerticesView,       instanceIndicesView.Value()};
        SurfaceTraceFrame trace;
        trace.device = &device;
        trace.handles = &handles;
        trace.graph = &graph;
        trace.cache = &cache;
        trace.buffers = &buffers;
        trace.scene = renderScene;
        trace.gpuScene = gpuScene;
        trace.imported = &imported;
        trace.importedTextures = &importedTextures;
        trace.retired = &retired;
        if (auto added = AddSurfaceTracePasses(trace, *parameters, traceReads); !added) {
            return added;
        }
    }

    // 머티리얼 pass는 Project 집합이 있을 때만이다. 없으면 depth prepass가 깊이의 유일한 생산자라
    // 늘 그린다(23.5절).
    const bool materials = project_ != nullptr;
    // view마다 정한다(아래 — 머티리얼 pass를 그리지 않는 view는 prepass가 깊이를 만든다).
    bool prepass = desc_.depthPrepass || !materials;
    // view MSAA 표본 수다(view마다 정한다 — 31.9절 RS8b2, 그림자 pass는 늘 1).
    uint32 viewSamples = 1;
    // 지금 기록하는 view가 다층 저장 Deferred view인가다(LayeredSurface 8.6절 — view마다 정한다).
    bool layeredView = false;
    // 지금 묶인 View 블록의 msaaSampleCount다(31.10절 RS8c1 — coverage를 내는 머티리얼 pass의 대상
    // 표본 수와 같아야 한다, 14장 계약).
    uint32 viewConstantSamples = 1;
    // 지금 기록하는 custom depth pass가 스텐실도 쓰는가다(51.9.5절 PP6b — view마다 정한다).
    bool customDepthWritesStencil = false;
    // view의 렌더 경로를 쿠킹했는가와 Deferred 조명 블렌드가 되는가다(25.4절 RS2b — 둘 다 참이고
    // 머티리얼 집합이 있으면 머티리얼 pass를 그린다).
    struct ViewMaterialSupport {
        bool pathCooked = false;
        bool deferredSupported = true;
        // Deferred view의 표면 저장 방식이다(LayeredSurface 8.6절).
        DeferredStorage storage = DeferredStorage::None;
    };

    const auto viewMaterialSupport = [&](const RenderViewResult& view) noexcept {
        ViewMaterialSupport support;
        const bool deferred = view.view.renderPath == RenderPath::Deferred;
        const uint32 renderPaths = materials ? project_->Library().Facts().renderPaths : 0u;
        if (deferred) {
            const uint32 usablePaths =
                layeredGBufferResolve_.IsOpen()
                    ? renderPaths
                    : renderPaths & ~static_cast<uint32>(shader::ShaderRenderPathDeferredLayered);
            support.storage = SelectDeferredStorage(usablePaths, device.Caps().features.pixelStores,
                                                    desc_.layeredSurfaceStorage);
            support.pathCooked = support.storage != DeferredStorage::None && deferredLightingOpen_;
        } else {
            support.pathCooked = (renderPaths & shader::ShaderRenderPathForwardPlus) != 0;
        }

        support.deferredSupported =
            !deferred ||
            graphics::HasPixelFormatCaps(device.GetPixelFormatCaps(RendererSceneColorFormat),
                                         graphics::PixelFormatCaps::Blendable);
        return support;
    };

    // view MSAA 표본 수다(31.9절 RS8b2 — Forward+ 주 view만 렌더러 수). View 상수 msaaSampleCount도
    // 이 값이다(31.10절 RS8c1).
    const auto viewSampleCount = [&](const RenderViewResult& view) noexcept -> uint32 {
        // 겹침 pass는 1표본 깊이를 읽는다(Ignis 14.19.4절).
        if (view.view.stationaryLightOverlap) {
            return 1;
        }

        const ViewMaterialSupport support = viewMaterialSupport(view);
        return RendererViewMsaaSampleCount(
            msaaSamples_, view.view.renderPath == RenderPath::Deferred,
            view.skyLightCapture || view.reflectionCapture,
            materials && support.pathCooked && support.deferredSupported);
    };
    // 앞 프레임에 놓기로 한 머티리얼 자원을 놓고(그 그래프는 실행됐다), 테이블에서 빠진 머티리얼을
    // 놓을 목록으로 옮긴다.
    FlushRetiringMaterials(device, false);
    RetireRemovedMaterials();

    // 위치 전용 pass(depth·velocity)의 묶음마다 메시 버퍼를 import하고(Pending·Failed면 건너뛴다)
    // 파이프라인을 고른다. 메시 값은 그래프 arena에 복사한다.
    // 반사 capture face view를 기록하는 중인가와 그 job이 아직 올라오지 않은(Pending) 메시를
    // 건너뛰었는가다 (30.3절 RS7b4 — 건너뛰었으면 그 capture를 다시 찍게 렌더러에 되돌린다).
    bool recordingCaptureView = false;
    bool captureDrawsPending = false;
    // 다음 프레임에 다시 하면 그려질 수 있는 메시 그리기를 뺐는가다(버퍼 Pending, 자리 잡기·기록
    // 실패). 그림자 캐시가 읽는다: 그리기를 뺀 채 구운 항목을 완전하다고 두면, 버퍼가 준비돼도
    // caster 서명이 그대로라 그 메시 그림자가 빠진 채 남는다. 셰이더 없음·Failed처럼 되풀이해도
    // 같은 것은 넣지 않는다(매 프레임 다시 굽지 않게).
    bool drawsRetryable = false;
    // 가상 그림자의 그리기를 기록하는 동안, 위와 같은 까닭으로 뺀 묶음의 번호(기록하는 배열의 것)를
    // 받는다(Docs/Design/VirtualShadows 9.6절). recordingDraw는 지금 기록하는 묶음이다.
    Array<uint32>* undrawnDraws = nullptr;
    bool undrawnDrawsLost = false;
    uint32 recordingDraw = 0;
    const auto noteUndrawn = [&]() noexcept {
        drawsRetryable = true;
        if (undrawnDraws != nullptr && !undrawnDraws->TryPushBack(recordingDraw)) {
            undrawnDrawsLost = true;
        }
    };
    // 가상 텍스처의 페이지를 기록하는 동안 그 페이지에서 빠진 것이다(Docs/Design/VirtualTexture
    // 6.6절).
    Array<RuntimeVirtualTextureWait>* pageMissing = nullptr;
    bool pageMissingLost = false;
    const auto notePageMissing = [&](const RuntimeVirtualTextureWait& wait) noexcept {
        if (pageMissing != nullptr && !AddRuntimeVirtualTextureWait(*pageMissing, 0, wait)) {
            pageMissingLost = true;
        }
    };
    const auto noteRetryable = [&]() noexcept {
        noteUndrawn();
        notePageMissing(RuntimeVirtualTextureWait{});
    };
    // Radia 카드를 기록하는 중인가와 그때 건너뛴 것이 있는가다(37.5g절 RDD45 — 그 카드를 다시
    // 찍는다).
    bool recordingRadiaCards = false;
    bool radiaDrawsPending = false;
    // 가상 텍스처의 페이지를 기록하는 동안 그 target이다(Docs/Design/VirtualTexture 6.3절).
    const RuntimeVirtualTexturePageTargets* pageTargets = nullptr;
    // mesh는 버퍼를 기다리는 메시다. 다른 것이면 null이다.
    const auto notePending = [&](RenderResourceState state, RenderMeshId mesh = {}) noexcept {
        if (state == RenderResourceState::Pending) {
            noteUndrawn();
            notePageMissing(mesh.IsNull() ? RuntimeVirtualTextureWait{}
                                          : RuntimeVirtualTextureWait::ForMesh(mesh));
            captureDrawsPending = captureDrawsPending || recordingCaptureView;
            radiaDrawsPending = radiaDrawsPending || recordingRadiaCards;
        }
    };
    // 지형 그리기(45.2.10절 TNR1b3b2)다. capture view에서 heightmap Pending·상한 초과로 덜 그리면
    // 그 capture를 다시 찍는다. 덜 그렸는가(그림자 캐시 완전성)는 incomplete에 더한다.
    const auto recordTerrain = [&](const TerrainDrawRequest& request, GraphPassAccesses& accesses,
                                   bool* incomplete =
                                       nullptr) noexcept -> Result<Span<const DrawBatch>> {
        TerrainDrawOutcome outcome;
        auto made = RecordTerrainDraws(terrainDraw, request, accesses, outcome);
        if (recordingCaptureView && outcome.pending) {
            captureDrawsPending = true;
        }

        if (incomplete != nullptr && outcome.incomplete) {
            *incomplete = true;
        }

        // 이 pass에 메시 기록이 없어도 지형 머티리얼이 system texture를 읽을 수 있다.
        if (made && !made.Value().IsEmpty()) {
            declareMeshInputs(accesses);
        }

        return made;
    };
    // Deferred view에서 GBuffer base pass가 거부하는 머티리얼(형식에 GBuffer pass 없음·타깃별 mask
    // 없음 — 32.3.1절)은 그 view의 깊이·velocity에서도 뺀다(깊이만 남아 검은 실루엣이 뒤를 가리지
    // 않게 — 원인 Error는 base pass가 한 번 낸다). 그림자는 view와 무관하므로 그대로 그린다.
    const auto rejectedInDeferredView = [&](RenderMaterialId id) noexcept {
        if (!materials) {
            return false;
        }

        const MaterialGpu* material = PrepareMaterial(device, id);
        return material != nullptr && !layeredView &&
               GBufferDrawFailure(*material, true, device.Caps().features) != 0;
    };
    // 메시 묶음의 배열에 섞인 지형 하나(45.2.12절 TNR1d2)를 기록한다. 같은 배열에 넣어 메시와의
    // 순서를 지킨다. request는 pass의 상태만 채워 온다. 그렸으면 참이다.
    const auto recordTerrainBatch = [&](MeshPass pass, const InstanceBatch& batch,
                                        TerrainDrawRequest& request, GraphPassAccesses& accesses,
                                        Array<GraphTexture>& declared, DrawBatch& draw,
                                        TerrainDrawOutcome& outcome) noexcept -> Result<bool> {
        auto section = graph.Arena().TryNew<RenderMeshSection>();
        if (!section) {
            return Result<bool>::Failure(section.Error());
        }

        TerrainDrawItem item;
        item.row = batch.terrainRow;
        item.lod = batch.terrainLod;
        item.material = batch.material;
        item.pass = pass;
        item.cull = batch.cull;
        item.wireframe = batch.terrainWireframe;
        const bool drawsPage = pass == MeshPass::RuntimeVirtualTexture;
        request.blockStart = drawsPage ? PackTerrainFixedLod(batch.terrainLod, batch.terrainHeight)
                                       : batch.terrainLodBlock * terrainLodCells;
        request.skipUnready = drawsPage;
        request.viewConstantSamples = viewConstantSamples;
        request.customStencil =
            CustomDepthStencil{customDepthWritesStencil, batch.customStencilMask};
        request.customStencilValue = batch.customStencilValue;
        auto recorded = RecordTerrainDraw(terrainDraw, request, item, accesses, declared, draw,
                                          *section.Value(), outcome);
        // 간접으로 그리는 pass가 읽는 목록 자리다. instanceOffset은 LOD 블록 시작이다.
        draw.listEntry = batch.offset;
        return recorded;
    };
    const auto recordDraws =
        [&](MeshPass pass, Span<const InstanceBatch> batches, GraphPassAccesses& accesses,
            bool deferredView = false) noexcept -> Result<Span<const DrawBatch>> {
        auto draws = graph.Arena().TryNewArray<DrawBatch>(batches.Size());
        if (!draws) {
            return Result<Span<const DrawBatch>>::Failure(draws.Error());
        }

        declareMeshInputs(accesses);
        // 그림자 depth와 편집 pass(49.4·49.5절 SP-RN2 — 출력 크기 1표본 대상), custom
        // depth(51.9.5절 PP6b)는 1표본이다.
        const uint32 passSamples = pass == MeshPass::ShadowDepth || IsVirtualShadowPass(pass) ||
                                           IsEditorMeshPass(pass) || pass == MeshPass::CustomDepth
                                       ? 1u
                                       : viewSamples;

        const RenderMeshTable& meshes = renderer_->Meshes();
        Array<GraphTexture> terrainHeightmaps(*allocator_);
        usize drawCount = 0;
        for (const InstanceBatch& batch : batches) {
            if (deferredView && rejectedInDeferredView(batch.material)) {
                continue;
            }

            const uint32 source = static_cast<uint32>(&batch - batches.Data());
            recordingDraw = source;
            // 가상 그림자의 지형이다. 다른 pass의 지형은 이 길로 오지 않는다.
            if (batch.terrainRow != NoTerrainRow) {
                TerrainDrawRequest request;
                request.sampleCount = passSamples;
                TerrainDrawOutcome outcome;
                auto recorded =
                    recordTerrainBatch(pass, batch, request, accesses, terrainHeightmaps,
                                       draws.Value()[drawCount], outcome);
                if (!recorded) {
                    return Result<Span<const DrawBatch>>::Failure(recorded.Error());
                }

                // heightmap을 기다리는 지형은 평평하게 그려지므로 그렸어도 적는다.
                if (outcome.retryable) {
                    noteUndrawn();
                }

                draws.Value()[drawCount].source = source;
                drawCount += recorded.Value() ? 1u : 0u;
                continue;
            }

            const RenderMesh* mesh = meshes.Find(batch.mesh);
            // 정점을 옮기는 묶음(38.5절·56.4절)은 그 정점 입력의 위치 전용 셰이더와 VS
            // attributeMask의 메시 배치로 그린다(skinned는 위치·영향 — 영향 4개면 둘째 벌은 공용
            // 기본 stream).
            // skin 레코드를 쓰지 못한 skinned 행(넘침 — 위에서 알렸다)은 그리지 않는다.
            if (batch.skinRow != NoSkinRow &&
                SkinRecordOf(batch.skinRow, mesh, batch.section) == NoSkinRecord) {
                continue;
            }

            const Optional<DeformedMeshInput> deformedInput = DeformedInputOf(batch, mesh);
            // Lightmap Density는 정적 메시도 라이트맵 UV를 읽으므로 이 갈래의 정점 배치를
            // 쓴다(Ignis 14.19.3절).
            const bool densityPass = pass == MeshPass::LightmapDensity;
            if (deformedInput.HasValue() || densityPass) {
                // 편집 pass(49.4·49.5절 SP-RN2)와 Lightmap Density의 정점 입력 순번이다(정적 메시는
                // 0).
                const uint32 editorInput =
                    deformedInput.HasValue() ? static_cast<uint32>(deformedInput.Value()) + 1 : 0u;
                const StringView inputName = editorInput == 0
                                                 ? StaticMeshVertexInputName.name
                                                 : DeformedVertexInputOf(editorInput - 1).name;
                // 정적 메시(Lightmap Density만 온다)는 null이다.
                DeformedPositionPasses* const passes =
                    editorInput == 0 ? nullptr : &deformedPositions_[editorInput - 1];
                const bool editorPass = IsEditorMeshPass(pass);
                const bool virtualShadow = pass == MeshPass::VirtualShadowDepth;
                const bool positionOpen = densityPass     ? lightmapDensityOpen_[editorInput]
                                          : editorPass    ? EditorPassOpen(pass, editorInput)
                                          : virtualShadow ? virtualShadowsOpen_
                                          : pass == MeshPass::Wireframe ? passes->isWireframeOpen
                                                                        : passes->isOpen;
                // 하나라도 없는 집합이면 렌더러가 Lightmap Density view를 Lit으로 바꾸고 알렸다.
                if (!positionOpen && densityPass) {
                    continue;
                }

                if (!positionOpen && editorPass) {
                    if (!hitProxyMissingReported_) {
                        hitProxyMissingReported_ = true;
                        Log::Error(LogRenderer,
                                   "The engine shader set has no {Input} hit proxy shaders (an "
                                   "old cook); those meshes are not drawn in editor hit proxy "
                                   "and selection passes",
                                   inputName);
                    }

                    continue;
                }

                if (!positionOpen) {
                    if (!passes->isMissingReported) {
                        passes->isMissingReported = true;
                        Log::Error(LogRenderer,
                                   "The engine shader set has no {Input} position-only shaders "
                                   "(an old cook); those meshes are not drawn in depth, velocity "
                                   "and shadow passes",
                                   inputName);
                    }

                    continue;
                }

                const PassShaders& deformedShaders =
                    pass == MeshPass::Velocity      ? passes->velocity
                    : pass == MeshPass::ShadowDepth ? passes->shadow
                    : virtualShadow                 ? virtualShadowDepthShaders_[editorInput]
                    : pass == MeshPass::Wireframe   ? passes->wireframe
                    : editorPass                    ? EditorPassShaders(pass, editorInput)
                    : densityPass                   ? lightmapDensityShaders_[editorInput]
                                                    : passes->depth;
                MaterialVertexLayout layout;
                const MaterialLayoutResult laid = BuildMaterialVertexLayout(
                    *mesh, deformedShaders.attributeMask, layout, batch.lightmapTexCoordPair);
                if (laid != MaterialLayoutResult::Ready) {
                    MeshState* meshState = MeshStateOf(batch.mesh);
                    if (meshState == nullptr || !meshState->materialLayoutReported) {
                        Log::Warning(LogRenderer,
                                     "Render mesh {Index}:{Generation} is not drawn by the "
                                     "{Input} {Pass}: {Reason}",
                                     batch.mesh.slot.index, batch.mesh.slot.generation, inputName,
                                     PositionPassLabel(pass), MaterialLayoutResultName(laid));
                        if (meshState != nullptr) {
                            meshState->materialLayoutReported = true;
                        }
                    }

                    continue;
                }

                RenderHandle streamHandles[graphics::MaxVertexStreams];
                bool streamsReady = true;
                for (uint32 index = 0; streamsReady && index < layout.streamCount; ++index) {
                    if (layout.sources[index] == DefaultStreamSource) {
                        auto stream = DefaultStream(device, handles, mesh->vertexCount, retired);
                        streamsReady = stream.IsOk();
                        streamHandles[index] = stream ? stream.Value() : RenderHandle{};
                    } else {
                        streamHandles[index] =
                            RenderHandle{mesh->streams[layout.sources[index]].buffer.slot};
                    }
                }

                const RenderHandle deformedIndexHandle{mesh->indices.buffer.slot};
                RenderResourceState deformedState = RenderResourceState::Ready;
                for (uint32 index = 0; streamsReady && index < layout.streamCount; ++index) {
                    auto streamState = handles.State(streamHandles[index]);
                    if (!streamState || streamState.Value() != RenderResourceState::Ready) {
                        deformedState =
                            !streamState ? RenderResourceState::Failed : streamState.Value();
                    }
                }

                auto deformedIndexState = handles.State(deformedIndexHandle);
                if (deformedState == RenderResourceState::Ready &&
                    (!deformedIndexState ||
                     deformedIndexState.Value() != RenderResourceState::Ready)) {
                    deformedState = !deformedIndexState ? RenderResourceState::Failed
                                                        : deformedIndexState.Value();
                }

                ReportMeshState(batch.mesh, deformedState);
                if (!streamsReady || deformedState != RenderResourceState::Ready) {
                    notePending(streamsReady ? deformedState : RenderResourceState::Failed);
                    if (!streamsReady) {
                        noteRetryable();
                    }

                    continue;
                }

                auto deformedIndices =
                    ImportBufferOnce(graph, imported, deformedIndexHandle, "MeshIndices");
                auto deformedPipeline = VertexInputPositionPipelineFor(
                    cache, pass, batch.cull, layout, passSamples, deformedShaders, inputName,
                    CustomDepthStencil{customDepthWritesStencil, batch.customStencilMask});
                auto deformedSections = graph.Arena().TryNewArray<RenderMeshSection>(1);
                if (!deformedIndices || !deformedPipeline || !deformedSections) {
                    Log::Error(LogRenderer,
                               "Render mesh {Index}:{Generation} {Input} draw could not be "
                               "recorded; skipped",
                               batch.mesh.slot.index, batch.mesh.slot.generation, inputName);
                    noteRetryable();
                    continue;
                }

                DrawBatch& deformedDraw = draws.Value()[drawCount];
                bool imports = true;
                for (uint32 index = 0; imports && index < layout.streamCount; ++index) {
                    auto buffer =
                        ImportBufferOnce(graph, imported, streamHandles[index], "MeshVertices");
                    imports = buffer.IsOk();
                    if (imports) {
                        accesses.Buffer(buffer.Value(), graphics::ResourceAccess::VertexOrIndex);
                        deformedDraw.streams[index] = buffer.Value();
                        deformedDraw.streamOffsets[index] =
                            layout.sources[index] == DefaultStreamSource
                                ? 0
                                : mesh->streams[layout.sources[index]].offset;
                    }
                }

                if (!imports) {
                    Log::Error(LogRenderer,
                               "Render mesh {Index}:{Generation} {Input} vertex streams could not "
                               "be imported; skipped",
                               batch.mesh.slot.index, batch.mesh.slot.generation, inputName);
                    noteRetryable();
                    continue;
                }

                deformedSections.Value()[0] = mesh->sections[batch.section];
                accesses.Buffer(deformedIndices.Value(), graphics::ResourceAccess::VertexOrIndex);
                deformedDraw.pipeline = deformedPipeline.Value();
                deformedDraw.streamCount = layout.streamCount;
                deformedDraw.indexBuffer = deformedIndices.Value();
                deformedDraw.indexOffset = mesh->indices.offset;
                deformedDraw.indexFormat = mesh->indices.format;
                deformedDraw.texCoordCount = mesh->texCoordCount;
                deformedDraw.sections = deformedSections.Value().Data();
                deformedDraw.sectionCount = 1;
                deformedDraw.instanceOffset = batch.offset;
                deformedDraw.instanceCount = batch.count;
                deformedDraw.stencilReference = batch.customStencilValue;
                SetHitProxyValues(pass, batch, deformedDraw);
                deformedDraw.pixelAnimation = IsPixelAnimationVelocity(batch);
                deformedDraw.vertexInputRecord = SkinRecordOf(batch.skinRow, mesh, batch.section);
                deformedDraw.slotMap = &deformedShaders.slotMap;
                deformedDraw.resourceMap = deformedShaders.resourceMap.Get();
                deformedDraw.passMap = deformedShaders.passMap.Get();
                deformedDraw.source = source;
                ++drawCount;
                continue;
            }

            const RenderVertexStreamDesc* position = nullptr;
            for (const RenderVertexStreamDesc& stream : mesh->streams) {
                if (stream.location == RenderMeshPositionLocation) {
                    position = &stream;
                }
            }

            const RenderHandle vertexHandle{position->buffer.slot};
            const RenderHandle indexHandle{mesh->indices.buffer.slot};
            auto vertexState = handles.State(vertexHandle);
            auto indexState = handles.State(indexHandle);
            const RenderResourceState state =
                !vertexState || !indexState                         ? RenderResourceState::Failed
                : vertexState.Value() != RenderResourceState::Ready ? vertexState.Value()
                                                                    : indexState.Value();
            ReportMeshState(batch.mesh, state);
            if (state != RenderResourceState::Ready) {
                notePending(state);
                continue;
            }

            auto vertices = ImportBufferOnce(graph, imported, vertexHandle, "MeshVertices");
            auto indexBuffer = ImportBufferOnce(graph, imported, indexHandle, "MeshIndices");
            auto pipeline =
                PipelineFor(cache, pass, batch.cull, position->stride, passSamples,
                            CustomDepthStencil{customDepthWritesStencil, batch.customStencilMask});
            // 묶음은 메시 section 하나다(23.4절 개정 32 — section 단위 항목).
            auto sections = graph.Arena().TryNewArray<RenderMeshSection>(1);
            if (!vertices || !indexBuffer || !pipeline || !sections) {
                Log::Error(LogRenderer,
                           "Render mesh {Index}:{Generation} draw could not be recorded; skipped",
                           batch.mesh.slot.index, batch.mesh.slot.generation);
                noteRetryable();
                continue;
            }

            sections.Value()[0] = mesh->sections[batch.section];
            accesses.Buffer(vertices.Value(), graphics::ResourceAccess::VertexOrIndex)
                .Buffer(indexBuffer.Value(), graphics::ResourceAccess::VertexOrIndex);
            DrawBatch& draw = draws.Value()[drawCount++];
            draw.pipeline = pipeline.Value();
            draw.streams[0] = vertices.Value();
            draw.streamOffsets[0] = position->offset;
            draw.streamCount = 1;
            draw.indexBuffer = indexBuffer.Value();
            draw.indexOffset = mesh->indices.offset;
            draw.indexFormat = mesh->indices.format;
            draw.texCoordCount = mesh->texCoordCount;
            draw.sections = sections.Value().Data();
            draw.sectionCount = 1;
            draw.instanceOffset = batch.offset;
            draw.instanceCount = batch.count;
            draw.stencilReference = batch.customStencilValue;
            SetHitProxyValues(pass, batch, draw);
            draw.pixelAnimation = IsPixelAnimationVelocity(batch);
            draw.passMap = pass == MeshPass::VirtualShadowDepth
                               ? virtualShadowDepthShaders_[0].passMap.Get()
                               : nullptr;
            draw.source = source;
        }

        return Result<Span<const DrawBatch>>::Success(
            Span<const DrawBatch>(draws.Value().Data(), drawCount));
    };

    // 머티리얼 pass(base·머티리얼 depth)의 묶음이다(23.5절): 머티리얼 GPU 자원을 갖추고, VS가 읽는
    // location으로 정점 배치를 만들고(없는 색·UV는 공용 기본 stream), 머티리얼 텍스처를 import해
    // 자리마다 묶는다. 그리지 못하는 묶음은 건너뛴다(머티리얼 실패는 PrepareMaterial이, 배치
    // 실패는 메시마다 한 번 로그한다).
    // gbuffer면 base pass를 GBuffer 셰이더·색 타깃 넷으로 그린다(25.4절 RS2b). gbufferD면 다섯째
    // 타깃 GBuffer D가 붙는다(32.3절 RS9a1 — D를 쓰는 PS만 그 타깃 쓰기 mask가 켜진다). 머티리얼
    // depth에서 gbuffer는 Deferred view라는 뜻이다(거부된 머티리얼을 뺀다). withoutDepth면 투명
    // pass를 depth target 없이 깊이 시험을 끄고 그린다(28.4.2절 RS5c3 AfterMotionBlur — UE).
    // translucentBlend는 투명 pass의 블렌드 자리다(32.12절 RS9d2 — ThinTranslucent dual 블렌드가
    // pass마다 다르다).
    // 프로젝트 셰이더 집합이 없으면 머티리얼 그리기가 없다(형식 사실도 없다).
    const bool formatDualSource =
        project_ != nullptr && project_->Library().Facts().dualSourceBlending;
    // 반투명 조명 볼륨 표지 pass가 표지 셰이더 없는 반투명 머티리얼을 만났는가(52.11절 TLV5b3 —
    // 그 view는 표지를 소비하지 않는다, 표지 끔과 같은 결과)다. 표지 pass 기록 직전에 지운다.
    bool translucencyVolumeMarkIncomplete = false;
    // 투명 pass가 볼륨 조명 셰이더를 고르는 view(52.12절 TLV6a — Deferred view)인가다. 투명 pass
    // 기록 직전에 정한다.
    bool translucentVolumeView = false;
    // 그 투명 pass 기록이 볼륨 조명 셰이더를 고른 그리기를 냈는가다(볼륨·파란 잡음을 그때만
    // 묶는다).
    bool translucentVolumeDrawn = false;
    // 투명 pass가 responsive AA 스텐실을 쓰는가(53.8절 FU8)다. 투명 pass 기록 직전에 정한다.
    bool translucentResponsivePass = false;
    // 굴절 누적 pass가 거친 굴절의 대상 둘도 쓰는가(53.10절 FU10)다. 그 pass 기록 직전에 정한다.
    bool distortionRoughPass = false;
    const auto usesResponsiveAA = [&](RenderMaterialId ref) noexcept {
        const RenderMaterial* table = renderer_->Materials().Find(ref);
        return table != nullptr && table->traits.responsiveAntialiasing;
    };
    const auto hasPixelAnimation = [&](RenderMaterialId ref) noexcept {
        const RenderMaterial* table = renderer_->Materials().Find(ref);
        return table != nullptr && table->traits.hasPixelAnimation;
    };
    const auto velocityFromDepth = [&](RenderMaterialId ref) noexcept {
        const RenderMaterial* table = renderer_->Materials().Find(ref);
        return table != nullptr && table->traits.velocityFromDepth;
    };
    // 가상 그림자의 풀에도 그리는 셰이더로 atlas에 그릴 때 묶는 빈 풀이다. 처음 쓸 때 만든다.
    const VirtualShadowDrawParameters* emptyShadowPool = nullptr;
    const auto shadowPoolOf =
        [&](Span<const DrawBatch> draws,
            GraphPassAccesses& accesses) noexcept -> Result<const VirtualShadowDrawParameters*> {
        bool needed = false;
        for (const DrawBatch& draw : draws) {
            needed = needed || (draw.material != nullptr && draw.material->passMap != nullptr);
        }

        if (!needed) {
            return Result<const VirtualShadowDrawParameters*>::Success(nullptr);
        }

        if (emptyShadowPool == nullptr) {
            auto made = CreateEmptyShadowPool(graph);
            if (!made) {
                return made;
            }

            emptyShadowPool = made.Value();
        }

        DeclareShadowPool(*emptyShadowPool, accesses);
        return Result<const VirtualShadowDrawParameters*>::Success(emptyShadowPool);
    };
    const auto recordMaterialDraws =
        [&](MeshPass pass, Span<const InstanceBatch> batches, GraphPassAccesses& accesses,
            bool gbuffer = false, GBufferOptionalTargets gbufferTargets = {},
            bool withoutDepth = false,
            TranslucentBlendPass translucentBlend =
                TranslucentBlendPass::Standard) noexcept -> Result<Span<const DrawBatch>> {
        auto draws = graph.Arena().TryNewArray<DrawBatch>(batches.Size());
        if (!draws) {
            return Result<Span<const DrawBatch>>::Failure(draws.Error());
        }

        declareMeshInputs(accesses);

        // 하늘 메시(53.2절 FU2)는 base pass 셰이더·대상을 쓰고 깊이 상태만 다르다.
        const bool basePass = pass == MeshPass::BasePass || pass == MeshPass::Sky;
        Array<GraphTexture> declared(*allocator_);
        const RenderMeshTable& meshes = renderer_->Meshes();
        usize drawCount = 0;
        for (const InstanceBatch& batch : batches) {
            const uint32 source = static_cast<uint32>(&batch - batches.Data());
            recordingDraw = source;
            if (batch.terrainRow != NoTerrainRow) {
                TerrainDrawRequest terrainRequest;
                terrainRequest.pageTargets = pageTargets;
                terrainRequest.sampleCount =
                    pass == MeshPass::RuntimeVirtualTexture || IsVirtualShadowPass(pass)
                        ? 1u
                        : viewSamples;
                terrainRequest.gbuffer = gbuffer;
                terrainRequest.attached = gbufferTargets;
                terrainRequest.prepass = prepass;
                terrainRequest.withoutDepth = withoutDepth;
                terrainRequest.translucentBlend = translucentBlend;
                terrainRequest.translucentVolumeView = translucentVolumeView;
                terrainRequest.layered = gbuffer && layeredView;
                terrainRequest.responsiveStencil = pass == MeshPass::Translucent &&
                                                   translucentResponsivePass &&
                                                   usesResponsiveAA(batch.material);
                terrainRequest.roughDistortion = distortionRoughPass;
                TerrainDrawOutcome outcome;
                auto recorded = recordTerrainBatch(pass, batch, terrainRequest, accesses, declared,
                                                   draws.Value()[drawCount], outcome);
                if (!recorded) {
                    return Result<Span<const DrawBatch>>::Failure(recorded.Error());
                }

                if (outcome.retryable) {
                    noteUndrawn();
                }

                // 페이지만 Retry로 적는다. 그림자 캐시의 지형은 이 길로 오지 않는다.
                if (outcome.incomplete) {
                    notePageMissing(RuntimeVirtualTextureWait{});
                }

                captureDrawsPending =
                    captureDrawsPending || (recordingCaptureView && outcome.pending);
                radiaDrawsPending = radiaDrawsPending || (recordingRadiaCards && outcome.pending);
                translucentVolumeDrawn = translucentVolumeDrawn || outcome.translucentVolume;
                translucencyVolumeMarkIncomplete =
                    translucencyVolumeMarkIncomplete || outcome.translucencyVolumeMarkMissing;
                draws.Value()[drawCount].source = source;
                drawCount += recorded.Value() ? 1u : 0u;
                continue;
            }

            // 입자 묶음(53.13절 FU13)이다. sprite·ribbon은 메시가 없다: 정점은 셰이더가 만들고
            // index 버퍼만 묶는다. mesh 입자는 고른 LOD 메시의 섹션을 그린다(53.13c절 FU13c).
            const ParticleDraw* const particle =
                batch.particleDraw == NoParticleDraw
                    ? nullptr
                    : &renderer_->Particles().Draws()[batch.particleDraw];
            const bool meshDraw =
                particle == nullptr || particle->shape == RenderParticleShape::Mesh;
            const RenderMeshId meshId = particle == nullptr ? batch.mesh : particle->mesh;
            const uint32 meshSection = particle == nullptr ? batch.section : particle->meshSection;
            const RenderMesh* mesh = meshDraw ? meshes.Find(meshId) : nullptr;
            const bool hasGeometry = !meshDraw || mesh != nullptr;
            MaterialGpu* material = PrepareMaterial(device, batch.material);
            // 정점을 옮기는 묶음(38.5절·56.4절)은 머티리얼의 그 정점 입력 pass로 그린다. 없으면
            // 엔진 기본 머티리얼(Warning 한 번 — 23.6절 대체와 같은 규칙)이고 그것도 없으면 그리지
            // 않는다. VoxelConeTracing 재질 voxel화와 Radia 카드에는 넣지 않는다(정적 메시만).
            // 가상 텍스처의 페이지에는 스플라인 메시만 넣는다.
            MaterialGpu* passes = material;
            // skin 레코드를 쓰지 못한 skinned 행(넘침 — 위에서 알렸다)은 그리지 않는다.
            if (batch.skinRow != NoSkinRow &&
                SkinRecordOf(batch.skinRow, mesh, batch.section) == NoSkinRecord) {
                continue;
            }

            const Optional<DeformedMeshInput> deformedInput = DeformedInputOf(batch, mesh);
            if (deformedInput.HasValue()) {
                if (pass == MeshPass::VoxelMaterial || pass == MeshPass::RadiaCardCapture ||
                    (pass == MeshPass::RuntimeVirtualTexture &&
                     deformedInput.Value() != DeformedMeshInput::Spline)) {
                    continue;
                }

                const uint32 inputIndex = static_cast<uint32>(deformedInput.Value());
                if (material != nullptr && !material->deformed[inputIndex]) {
                    if (!material->deformedFallbackReported[inputIndex]) {
                        material->deformedFallbackReported[inputIndex] = true;
                        Log::Warning(LogRenderer,
                                     "Render material {Index}:{Generation} has no {Input} "
                                     "shaders; meshes using it are drawn with the engine "
                                     "default material",
                                     batch.material.slot.index, batch.material.slot.generation,
                                     DeformedVertexInputOf(inputIndex).name);
                    }

                    material = PrepareMaterial(device, renderer_->Materials().EngineDefault());
                }

                passes = material == nullptr ? nullptr : material->deformed[inputIndex].Get();
            }

            if (particle != nullptr) {
                const uint32 shape = static_cast<uint32>(particle->shape);
                if (material != nullptr && material->particles[shape] == nullptr) {
                    if (!material->particleFallbackReported[shape]) {
                        material->particleFallbackReported[shape] = true;
                        const StringView input = ParticleVertexInputOf(particle->shape).name;
                        Log::Warning(LogRenderer,
                                     "Render material {Index}:{Generation} has no {Input} "
                                     "shaders (its usage does not list {Usage}); opaque "
                                     "particles using it are drawn with the engine default "
                                     "material and translucent ones are not drawn",
                                     batch.material.slot.index, batch.material.slot.generation,
                                     input, input);
                    }

                    material = PrepareMaterial(device, renderer_->Materials().EngineDefault());
                }

                passes = material == nullptr ? nullptr : material->particles[shape].Get();
            }

            // 묶음이 덮어쓴 머티리얼 값이다. 엔진 기본 머티리얼로 바꿔 그리면 쓰지 않는다.
            const ParticleMaterialOverrides& particleOverrides =
                renderer_->Particles().MaterialOverrides();
            const ParticleMaterialSet* const particleSet =
                particle != nullptr && particle->materialSet != NoParticleMaterialSet &&
                        material != nullptr && material->id == batch.material
                    ? &particleOverrides.Sets()[particle->materialSet]
                    : nullptr;
            const Span<const RenderMaterialTextureOverride> textureOverrides =
                particleSet != nullptr ? particleOverrides.Textures(*particleSet)
                                       : Span<const RenderMaterialTextureOverride>();

            // 머티리얼 자원 자리를 잡지 못했다(그 밖의 준비 실패는 다음 revision까지 같다).
            if (material == nullptr && IsMaterialRetryable(batch.material)) {
                noteRetryable();
            }

            if (!hasGeometry || material == nullptr || passes == nullptr) {
                continue;
            }

            // 묶음 키에 atlas가 있으면 라이트맵 정책이다. 볼륨 정책(30.6.10절 RS7e4c)은 묶음 키에
            // 넣지 않으므로 볼륨이 켜지거나 꺼져도 그리기 항목을 다시 만들지 않는다.
            const RenderLightmapAtlasDesc* const lightmapAtlas =
                batch.lightmapAtlas.IsNull()
                    ? nullptr
                    : renderer_->LightmapAtlases().Find(batch.lightmapAtlas);
            MaterialPassSelection selection;
            selection.pass = pass;
            selection.gbuffer = gbuffer;
            selection.attached = gbufferTargets;
            selection.translucentVolumeView = translucentVolumeView;
            selection.translucentBlend = translucentBlend;
            selection.layered = gbuffer && layeredView;
            selection.lightmap = lightmapAtlas != nullptr;
            selection.volumeLightmap = hasVolumeLightmap && batch.lightmapAtlas.IsNull();
            if (pass == MeshPass::RuntimeVirtualTexture) {
                ROCKS_ASSERT(pageTargets != nullptr);
                selection.virtualTextureOutput = pageTargets->output;
            }

            const MaterialPassShaderChoice choice =
                ChooseMaterialPassShaders(device.Caps().features, *material, *passes, selection);
            translucentVolumeDrawn = translucentVolumeDrawn || choice.translucentVolume;
            translucencyVolumeMarkIncomplete =
                translucencyVolumeMarkIncomplete || choice.translucencyVolumeMarkMissing;
            if (choice.shaders == nullptr) {
                continue;
            }

            const MaterialPassShaders& shaders = *choice.shaders;
            MaterialVertexLayout layout;
            const MaterialLayoutResult laid =
                meshDraw ? BuildMaterialVertexLayout(*mesh, shaders.attributeMask, layout,
                                                     batch.lightmapTexCoordPair)
                         : MaterialLayoutResult::Ready;
            if (laid != MaterialLayoutResult::Ready) {
                MeshState* state = MeshStateOf(meshId);
                if (state == nullptr || !state->materialLayoutReported) {
                    Log::Warning(LogRenderer,
                                 "Render mesh {Index}:{Generation} is not drawn by material "
                                 "passes: {Reason}",
                                 meshId.slot.index, meshId.slot.generation,
                                 MaterialLayoutResultName(laid));
                    if (state != nullptr) {
                        state->materialLayoutReported = true;
                    }
                }

                continue;
            }

            // 정점 stream·index 버퍼의 상태다(하나라도 Pending·Failed면 그 묶음을 건너뛴다).
            RenderHandle streamHandles[graphics::MaxVertexStreams];
            bool streamsReady = true;
            for (uint32 index = 0; index < layout.streamCount; ++index) {
                if (layout.sources[index] == DefaultStreamSource) {
                    auto stream = DefaultStream(device, handles, mesh->vertexCount, retired);
                    if (!stream) {
                        if (!defaultStreamFailureReported_) {
                            Log::Error(LogRenderer,
                                       "Renderer default vertex stream could not be created: "
                                       "{Error}; material draws that need it are skipped",
                                       ErrorCodeName(stream.Error()));
                            defaultStreamFailureReported_ = true;
                        }

                        streamsReady = false;
                        break;
                    }

                    defaultStreamFailureReported_ = false;
                    streamHandles[index] = stream.Value();
                } else {
                    streamHandles[index] =
                        RenderHandle{mesh->streams[layout.sources[index]].buffer.slot};
                }
            }

            RenderHandle indexHandle;
            if (!meshDraw) {
                auto indices = ParticleIndexBuffer(device, handles, particle->shape);
                if (!indices) {
                    if (!particleIndicesFailureReported_) {
                        particleIndicesFailureReported_ = true;
                        Log::Error(LogRenderer,
                                   "Renderer particle index buffer could not be created: {Error}; "
                                   "particles are not drawn",
                                   ErrorCodeName(indices.Error()));
                    }

                    continue;
                }

                particleIndicesFailureReported_ = false;
                indexHandle = indices.Value();
            } else {
                indexHandle = RenderHandle{mesh->indices.buffer.slot};
            }

            RenderResourceState state = RenderResourceState::Ready;
            // 기다리는 것이 이 메시의 버퍼인가다. 기본 정점 stream이나 덮어쓴 텍스처는 메시를 봐도
            // 언제 끝나는지 알 수 없다.
            bool isMeshPending = false;
            for (uint32 index = 0; streamsReady && index < layout.streamCount; ++index) {
                auto streamState = handles.State(streamHandles[index]);
                if (!streamState || streamState.Value() != RenderResourceState::Ready) {
                    state = !streamState ? RenderResourceState::Failed : streamState.Value();
                    isMeshPending = isMeshPending || (state == RenderResourceState::Pending &&
                                                      layout.sources[index] != DefaultStreamSource);
                }
            }

            auto indexState = handles.State(indexHandle);
            if (state == RenderResourceState::Ready &&
                (!indexState || indexState.Value() != RenderResourceState::Ready)) {
                state = !indexState ? RenderResourceState::Failed : indexState.Value();
                isMeshPending = state == RenderResourceState::Pending;
            }

            if (meshDraw) {
                ReportMeshState(meshId, state);
            }

            // 덮어쓴 텍스처가 준비될 때까지 그 묶음을 그리지 않는다(머티리얼 자신의 텍스처와 같다).
            for (const RenderMaterialTextureOverride& entry : textureOverrides) {
                auto textureState = handles.State(RenderHandle{entry.texture.slot});
                if (state == RenderResourceState::Ready &&
                    (!textureState || textureState.Value() != RenderResourceState::Ready)) {
                    state = !textureState ? RenderResourceState::Failed : textureState.Value();
                }
            }

            // 라이트맵 atlas도 머티리얼 텍스처와 같다(장면은 준비된 atlas만 쓰므로 보통 Ready다).
            StaticLightingTextures staticLighting;
            if (choice.lightmap) {
                LightmapAtlasHandles(*lightmapAtlas, staticLighting.lightmap);
            } else if (choice.volumeLightmap) {
                staticLighting.volume = {buffers.volumeLightmap.GraphStack(),
                                         buffers.volumeLightmap.GraphAmbient()};
            }

            for (const RenderHandle& handle : staticLighting.lightmap) {
                if (choice.lightmap && state == RenderResourceState::Ready) {
                    auto lightmapState = handles.State(handle);
                    state = !lightmapState ? RenderResourceState::Failed : lightmapState.Value();
                }
            }

            if (!streamsReady || state != RenderResourceState::Ready) {
                notePending(state, meshDraw && isMeshPending ? meshId : RenderMeshId{});
                if (!streamsReady) {
                    noteRetryable();
                }

                continue;
            }

            const bool responsiveStencil = pass == MeshPass::Translucent &&
                                           translucentResponsivePass &&
                                           usesResponsiveAA(batch.material);
            GraphicsPipelineRequest request;
            request.set = shaders.vertexSet;
            request.vertexEntry = shaders.vertexEntry;
            request.pixelSet = shaders.pixelSet;
            request.pixelEntry = shaders.pixelEntry;
            request.state.layout.attributes =
                Span<const graphics::VertexAttribute>(layout.attributes, layout.attributeCount);
            request.state.layout.streams =
                Span<const graphics::VertexStream>(layout.streams, layout.streamCount);
            MaterialPassStateDesc passState;
            passState.pass = pass;
            passState.cull = batch.cull;
            // 페이지는 실제로 그리는 머티리얼이 내는 채널만 연다. 기본 머티리얼로 바꿨으면 그것의
            // 출력이다.
            passState.material = renderer_->Materials().Find(
                pass == MeshPass::RuntimeVirtualTexture ? material->id : batch.material);
            passState.pageTargets = pageTargets;
            passState.hasDepth = passes->hasDepth;
            passState.gbuffer = gbuffer;
            passState.attached = gbufferTargets;
            passState.written = choice.written;
            passState.prepass = prepass;
            passState.withoutDepth = withoutDepth;
            passState.layered = gbuffer && layeredView;
            passState.responsiveStencil = responsiveStencil;
            passState.roughDistortion = distortionRoughPass;
            passState.translucentBlend = translucentBlend;
            passState.dualSourceBlending = formatDualSource;
            passState.viewSamples = viewSamples;
            passState.sceneDepthFormat = sceneDepthFormat_;
            passState.sceneVelocityFormat = sceneVelocityFormat_;
            passState.customDepthStencil =
                CustomDepthStencil{customDepthWritesStencil, batch.customStencilMask};
            SetMaterialPassState(request.state, passState);
            auto pipeline = cache.FindOrCreate(request);
            auto indexBuffer = ImportBufferOnce(graph, imported, indexHandle, "MeshIndices");
            auto sections = graph.Arena().TryNewArray<RenderMeshSection>(1);
            bool recorded = pipeline && indexBuffer && sections;
            // 실패 원인(첫 실패)이다 — Log Error에 남긴다.
            const char* failedStep = !pipeline      ? "pipeline"
                                     : !indexBuffer ? "index buffer import"
                                                    : "frame arena";
            ErrorCode failedError = !pipeline      ? pipeline.Error()
                                    : !indexBuffer ? indexBuffer.Error()
                                                   : ErrorCode::OutOfMemory;
            // View 상수 표본 수가 대상 표본 수와 다르면 masked coverage가 틀린다(31.10절 RS8c1 —
            // 14장 계약 위반, 그림자 depth는 clip만 쓰고 view 0 View 블록을 함께 쓴다).
            if (recorded && MaterialPassReadsViewSamples(pass) &&
                viewConstantSamples != request.state.sampleCount) {
                recorded = false;
                failedStep = "View msaaSampleCount differs from the target sample count";
                failedError = ErrorCode::InvalidArgument;
            }

            DrawBatch& draw = draws.Value()[drawCount];
            for (uint32 index = 0; recorded && index < layout.streamCount; ++index) {
                auto buffer =
                    ImportBufferOnce(graph, imported, streamHandles[index], "MeshVertices");
                recorded = buffer.IsOk();
                if (!recorded) {
                    failedStep = "vertex buffer import";
                    failedError = buffer.Error();
                }

                if (recorded) {
                    accesses.Buffer(buffer.Value(), graphics::ResourceAccess::VertexOrIndex);
                    draw.streams[index] = buffer.Value();
                    draw.streamOffsets[index] = layout.sources[index] == DefaultStreamSource
                                                    ? 0
                                                    : mesh->streams[layout.sources[index]].offset;
                }
            }

            MaterialDraw* bound = nullptr;
            if (recorded) {
                const char* step = "frame arena";
                MaterialDrawOverrides overrides;
                overrides.textures = textureOverrides;
                overrides.staticLighting = staticLighting;
                if (particleSet != nullptr) {
                    overrides.constants = buffers.particleMaterialConstants[particle->materialSet];
                }

                auto made = BuildMaterialDraw(device, handles, graph, importedTextures, declared,
                                              accesses, *material, shaders, step, overrides);
                recorded = made.IsOk();
                if (recorded) {
                    bound = made.Value();
                } else {
                    failedStep = step;
                    failedError = made.Error();
                }
            }

            if (!recorded) {
                if (!material->recordFailureReported) {
                    // 장치가 셰이더·파이프라인을 거부하면(DependencyFailed) 그 이유(GLSL
                    // 컴파일·링크 로그 등)는 장치 LastError에만 있다.
                    const StringView deviceReason =
                        !pipeline && pipeline.Error() == ErrorCode::DependencyFailed
                            ? device.LastError()
                            : StringView();
                    Log::Error(LogRenderer,
                               "Render material {Index}:{Generation} draw could not be recorded "
                               "(mesh {Mesh}, {Step}: {Error}{Link}; device: {Device}); its draws "
                               "are skipped",
                               batch.material.slot.index, batch.material.slot.generation,
                               meshId.slot.index, failedStep, ErrorCodeName(failedError),
                               cache.LastLinkFailure(), deviceReason);
                    material->recordFailureReported = true;
                }

                noteRetryable();
                continue;
            }

            sections.Value()[0] =
                meshDraw ? mesh->sections[meshSection] : ParticleSection(*particle);
            accesses.Buffer(indexBuffer.Value(), graphics::ResourceAccess::VertexOrIndex);
            draw.pipeline = pipeline.Value();
            draw.streamCount = layout.streamCount;
            draw.indexBuffer = indexBuffer.Value();
            draw.sections = sections.Value().Data();
            draw.sectionCount = 1;
            draw.instanceOffset = batch.offset;
            draw.instanceCount = batch.count;
            draw.material = bound;
            draw.source = source;
            if (meshDraw) {
                draw.indexOffset = mesh->indices.offset;
                draw.indexFormat = mesh->indices.format;
                draw.texCoordCount = mesh->texCoordCount;
            } else {
                draw.indexFormat = graphics::IndexFormat::UInt16;
                draw.texCoordCount = particle->shape == RenderParticleShape::Ribbon
                                         ? RibbonTexCoordCount
                                         : SpriteTexCoordCount;
            }

            if (particle != nullptr) {
                draw.listEntry = batch.listEntry;
                draw.particleIdentity = batch.offset == ParticleIdentityIndices;
                draw.instanceOffset = draw.particleIdentity ? 0u : batch.offset;
            }

            draw.stencilReference = pass == MeshPass::BasePass && batch.receivesDecals
                                        ? RendererStencilReceiveDecal
                                    : pass == MeshPass::CustomDepth ? batch.customStencilValue
                                    : responsiveStencil             ? RendererStencilResponsiveAA
                                                                    : 0u;
            draw.castContactShadow = pass == MeshPass::BasePass && batch.castContactShadow;
            draw.selfShadowOnly = pass == MeshPass::BasePass && batch.selfShadowOnly;
            draw.pixelAnimation =
                (pass == MeshPass::MaterialVelocity || pass == MeshPass::MotionVectorOffset) &&
                hasPixelAnimation(material->id);
            draw.velocityFromDepth =
                pass == MeshPass::TranslucentVelocity && velocityFromDepth(material->id);
            draw.alphaHoldout =
                (basePass || pass == MeshPass::Translucent || pass == MeshPass::SingleLayerWater) &&
                batch.alphaHoldout;
            draw.translucentHoldoutPass =
                pass == MeshPass::Translucent && translucentBlend == TranslucentBlendPass::Holdout;
            SetHitProxyValues(pass, batch, draw);
            draw.vertexInputRecord = particle != nullptr
                                         ? particle->recordElement
                                         : SkinRecordOf(batch.skinRow, mesh, batch.section);
            ++drawCount;
        }

        return Result<Span<const DrawBatch>>::Success(
            Span<const DrawBatch>(draws.Value().Data(), drawCount));
    };

    // 런타임 가상 텍스처의 페이지(Docs/Design/VirtualTexture 6.7절)다. render target 그리기와 지형
    // 풀 지도의 뒤, 그림자의 앞이다. 페이지마다 물체를 다시 고르고, 격자 하나에 여럿을 그린 뒤 풀로
    // 옮긴다.
    usize virtualTexturePageIndex = 0;
    RuntimeVirtualTextureDraws surfaceDraws(*allocator_);
    Array<VirtualTexturePage> surfacePages(*allocator_);
    Array<DrawBatch> surfaceBatches(*allocator_);
    Array<RuntimeVirtualTextureWait> surfaceMissing(*allocator_);
    const auto addSurfacePages =
        [&](const RuntimeVirtualTexturePaint& paint, const RuntimeVirtualTexturePageGrid& grid,
            Span<const VirtualTexturePageTarget> pages) noexcept -> Result<void> {
        const RuntimeVirtualTextureShape& shape = paint.surface->shape;
        auto textures = RuntimeVirtualTexturePageGpu::CreateTextures(
            graph, grid,
            ChooseRuntimeVirtualTexturePageTargets(device, shape.values.content, shape.layout));
        if (!textures) {
            return Result<void>::Failure(textures.Error());
        }

        GraphPassAccesses accesses(graph);
        textures.Value().Declare(accesses, shape.values.clearTextures);
        surfacePages.Clear();
        for (const VirtualTexturePageTarget& page : pages) {
            if (auto added = surfacePages.TryPushBack(page.page); !added) {
                return added;
            }
        }

        surfaceDraws.Clear();
        if (auto built = AppendRuntimeVirtualTextureDraws(
                {*renderScene, *gpuScene, renderer_->Meshes(), renderer_->Materials(), handles},
                *paint.surface, surfacePages.View(), device.Caps().limits.texelBufferElements,
                *allocator_, surfaceDraws);
            !built) {
            return built;
        }

        if (surfaceDraws.undrawn != 0 && !virtualTextureLimitReported_) {
            virtualTextureLimitReported_ = true;
            Log::Error(LogRenderer,
                       "Runtime virtual texture pages left out {Count} instances over the device's "
                       "buffer limit (reported once)",
                       surfaceDraws.undrawn);
        }

        // 인스턴스 목록만 다르다. 지형만 그리면 목록이 비어 화면의 것을 그대로 둔다. 그릴 것이
        // 없으면 지우기만 한다.
        MeshPassParameters* pageParameters = parameters;
        if (!surfaceDraws.indices.IsEmpty()) {
            auto indexRead =
                UploadUintBuffer(graph, surfaceDraws.indices.View(), "VirtualTextureInstances");
            pageParameters = graph.AllocateParameters<MeshPassParameters>();
            if (!indexRead || pageParameters == nullptr) {
                return Result<void>::Failure(!indexRead ? indexRead.Error()
                                                        : ErrorCode::OutOfMemory);
            }

            *pageParameters = *parameters;
            pageParameters->sceneResources.instanceIndices.view = indexRead.Value();
        }

        if (!surfaceDraws.batches.IsEmpty()) {
            accesses.BufferView(instanceDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(skinDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(terrainDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(particleDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(morphDeltasView, graphics::ResourceAccess::SrvGraphics)
                .BufferView(clothVerticesView, graphics::ResourceAccess::SrvGraphics)
                .BufferView(pageParameters->sceneResources.instanceIndices.view,
                            graphics::ResourceAccess::SrvGraphics);
        }

        const uint32 sceneConstantSamples = viewConstantSamples;
        pageTargets = &textures.Value().targets;
        pageMissing = &surfaceMissing;
        viewConstantSamples = 1;
        ROCKS_ON_SCOPE_EXIT {
            pageTargets = nullptr;
            pageMissing = nullptr;
            viewConstantSamples = sceneConstantSamples;
        };
        surfaceBatches.Clear();
        for (uint32 cell = 0; cell < static_cast<uint32>(pages.Size()); ++cell) {
            const RuntimeVirtualTexturePageDraws& range = surfaceDraws.pages[cell];
            surfaceMissing.Clear();
            pageMissingLost = !surfaceMissing.TryAppend(
                surfaceDraws.waits.View().Slice(range.firstWait, range.waitCount));
            auto recorded = recordMaterialDraws(
                MeshPass::RuntimeVirtualTexture,
                surfaceDraws.batches.View().Slice(range.firstBatch, range.batchCount), accesses);
            if (!recorded) {
                return Result<void>::Failure(recorded.Error());
            }

            // 덜 그린 것을 기억하지 못하면 이 프레임의 페이지를 버린다.
            if (pageMissingLost) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            if (auto kept = virtualTextures_.SetMissing(paint, pages[cell], surfaceMissing.View());
                !kept) {
                return kept;
            }

            if (recorded.Value().IsEmpty()) {
                continue;
            }

            const auto place =
                OpenVirtualTexturePage(sceneFrame, buffers, shape, pages[cell].page, grid, cell,
                                       views[0].constants, virtualTexturePageIndex++);
            if (!place) {
                return Result<void>::Failure(place.Error());
            }

            for (DrawBatch draw : recorded.Value()) {
                draw.viewport = place.Value().viewport;
                draw.scissor = place.Value().scissor;
                draw.bindings = place.Value().bindings;
                if (auto pushed = surfaceBatches.TryPushBack(draw); !pushed) {
                    return pushed;
                }
            }
        }

        auto draws = graph.Arena().TryNewArray<DrawBatch>(surfaceBatches.Size());
        auto failures = graph.Arena().TryNew<PassFailures>();
        if (!draws || !failures) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (usize index = 0; index < surfaceBatches.Size(); ++index) {
            draws.Value()[index] = surfaceBatches[index];
        }

        // 그리기마다 자기 상수와 viewport를 묶는다.
        SharedConstantBindings passBindings(*slots_);
        const IntVec2 gridSize = grid.Size();
        const MeshPassRecord record{
            Span<const DrawBatch>(draws.Value().Data(), surfaceBatches.Size()),
            passBindings,
            shadowShaders_.slotMap,
            shadowShaders_.resourceMap.Get(),
            pageParameters,
            graphics::Viewport{0.0f, 0.0f, static_cast<float>(gridSize.x),
                               static_cast<float>(gridSize.y), 0.0f, 1.0f},
            graphics::ScissorRect{0, 0, static_cast<uint32>(gridSize.x),
                                  static_cast<uint32>(gridSize.y)},
            failures.Value(),
            "runtime virtual texture pass"};
        if (auto added = graph.AddPass(
                VirtualTexturePagePassName, GraphPassKind::Raster, GraphPassFlags::None, accesses,
                [record,
                 failures = virtualTextures_.DrawFailures()](GraphPassContext& pass) noexcept {
                    ExecuteMeshPass(pass, record);
                    platform::AtomicFetchAdd(failures, record.failures->bindFailures);
                });
            !added) {
            return Result<void>::Failure(added.Error());
        }

        return virtualTextures_.AddStorePasses(sceneFrame, paint, textures.Value(), pages);
    };
    const auto addVirtualTexturePages = [&]() noexcept -> Result<void> {
        if (auto updated = virtualTextures_.Update(sceneFrame, *renderer_->FindScene(scene),
                                                   renderer_->Materials(), renderer_->Meshes(),
                                                   materials && !views.IsEmpty());
            !updated) {
            return updated;
        }

        for (const RuntimeVirtualTexturePaint& paint : virtualTextures_.Paints()) {
            const uint32 tileSize = paint.surface->shape.layout.pool.PaddedTileSize();
            const usize capacity =
                RuntimeVirtualTexturePageGrid::Capacity(device.Caps().limits, tileSize);
            if (capacity == 0) {
                // 이런 타일의 풀은 만들어지지 않는다.
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            for (usize first = 0; first < paint.pages.Size(); first += capacity) {
                const Span<const VirtualTexturePageTarget> pages =
                    paint.pages.Slice(first, math::Min(capacity, paint.pages.Size() - first));
                const auto grid = RuntimeVirtualTexturePageGrid::Make(
                    device.Caps().limits, tileSize, static_cast<uint32>(pages.Size()));
                if (auto added = addSurfacePages(paint, grid, pages); !added) {
                    return added;
                }
            }
        }

        return Result<void>::Success();
    };
    // 가상 텍스처만의 실패로 화면을 잃지 않는다. 이 프레임에는 묶지 않을 뿐이다.
    if (auto added = addVirtualTexturePages(); !added) {
        virtualTextures_.FailPages(scene, added.Error());
    }

    // 여기부터 머티리얼이 이 장면의 가상 텍스처를 읽는다. 앞의 pass는 결과를 여러 프레임에 걸쳐
    // 쓰거나 페이지 자체를 그리므로 비어 있는 것을 읽었다(VirtualTexture 7.8절).
    virtualTextures_.OpenBindings(sceneFrame, scene, virtualTextureBindings_);
    ROCKS_ON_SCOPE_EXIT {
        virtualTextureBindings_.CloseScene();
    };

    // 화면을 그리는 view마다, 그리고 Radia 카드의 캡처 atlas에 피드백의 자리를 준다. capture는 찍는
    // 순간이 한 번이라 적지 않는다.
    const usize radiaCardFeedbackView = views.Size();
    auto feedbackSizes = graph.Arena().TryNewArray<IntVec2>(views.Size() + 1);
    if (!feedbackSizes) {
        return Result<void>::Failure(feedbackSizes.Error());
    }

    for (usize index = 0; index < views.Size(); ++index) {
        const RenderViewResult& view = views[index];
        feedbackSizes.Value()[index] =
            view.reflectionCapture || view.skyLightCapture ? IntVec2(0, 0) : view.view.renderSize;
    }

    const RadiaScene* const capturedCards = renderer_->Radia().FindScene(scene);
    const int32 cardAtlasSize =
        capturedCards != nullptr && !capturedCards->SurfaceCache().Captures().IsEmpty()
            ? static_cast<int32>(capturedCards->SurfaceCache().CapturePages() *
                                 RadiaPhysicalPageSize)
            : 0;
    feedbackSizes.Value()[radiaCardFeedbackView] = IntVec2(cardAtlasSize, cardAtlasSize);
    virtualTextures_.OpenFeedback(sceneFrame, scene, feedbackSizes.Value(),
                                  virtualTextureFeedback_);
    ROCKS_ON_SCOPE_EXIT {
        virtualTextureFeedback_.CloseScene();
    };

    // VoxelConeTracing voxel화(36.5절 VC2b — 화면 pass와 독립, 메시 버퍼 import를 같이 쓴다)다.
    if (auto added = AddVoxelConeTracingPasses(device, handles, graph, cache, buffers, *renderScene,
                                               *gpuScene, imported, importedTextures, retired);
        !added) {
        return added;
    }

    // 광선 추적 장면이다(Docs/Design/RayScene 4.4절 — morph와 천 뒤, 이것을 읽는 첫 pass 앞).
    if (auto prepared = PrepareRayScene(sceneFrame, scene, *renderScene, buffers, *parameters,
                                        imported, importedTextures);
        stopsScene(prepared)) {
        return prepared;
    }

    // 물체별 반투명 그림자 atlas(52.12절 TLV6c2 — Fourier 계수 두 면을 한 2D 배열에, 층 = 2 × atlas
    // 번호 + 면, 없으면 null)다. 읽는 pass는 useTranslucentShadowAtlas로 묶는다(없으면 빈 atlas).
    GraphTexture translucentShadowAtlas;
    const auto translucentShadowAtlasOrEmpty = [&]() noexcept -> Result<GraphTexture> {
        if (translucentShadowAtlas.IsNull()) {
            auto empty = CreateTranslucentShadowAtlasEmpty(graph);
            if (!empty) {
                return empty;
            }

            translucentShadowAtlas = empty.Value();
        }

        return Result<GraphTexture>::Success(translucentShadowAtlas);
    };
    const auto useTranslucentShadowAtlas =
        [&](GraphPassAccesses& accesses,
            TranslucentShadowResources& resources) noexcept -> Result<void> {
        if (auto atlas = translucentShadowAtlasOrEmpty(); !atlas) {
            return Result<void>::Failure(atlas.Error());
        }

        accesses.Texture(translucentShadowAtlas, graphics::ResourceAccess::SrvGraphics);
        resources.atlas.texture = translucentShadowAtlas;
        resources.atlas.sampler = SamplerOverride::Of(TranslucentShadowAtlasSampler());
        return Result<void>::Success();
    };
    const auto addTranslucentShadowDepth = [&](ConstantBlock* viewBlock,
                                               const Vec3d& camera) noexcept -> Result<void> {
        const TranslucentShadowFrame& frame = renderer_->TranslucentShadows();
        const Span<const InstanceBatch> shadowBatches = frame.batches.View();
        graphics::TextureDesc atlasDesc;
        atlasDesc.dimension = graphics::TextureDimension::Texture2DArray;
        atlasDesc.width = frame.atlasSize;
        atlasDesc.height = frame.atlasSize;
        atlasDesc.arraySize = frame.atlasCount * TranslucentShadowSurfaceCount;
        atlasDesc.format = TranslucentShadowAtlasFormat;
        atlasDesc.usage = graphics::TextureUsage::RenderTarget;
        auto atlasTexture = graph.CreateTexture(atlasDesc, "TranslucentShadowAtlas");
        if (!atlasTexture) {
            return Result<void>::Failure(atlasTexture.Error());
        }

        translucentShadowAtlas = atlasTexture.Value();
        // 거리는 그림자를 보는 화면 view 모두에서 잰다.
        const ShadowViewGroup& shadowGroup = renderer_->Shadows().groups[0];
        const Span<const RenderViewResult> cullCameras = ShadowInstanceDistanceViews(
            renderer_->Views().Slice(shadowGroup.firstView, shadowGroup.viewCount));
        for (uint32 atlasIndex = 0; atlasIndex < frame.atlasCount; ++atlasIndex) {
            GraphPassAccesses accesses(graph);
            Array<DrawBatch> atlasDraws(*allocator_);
            for (usize index = 0; index < frame.shadows.Size(); ++index) {
                const TranslucentShadowSetup& setup = frame.shadows[index];
                const TranslucentShadowBatches& range = frame.ranges[index];
                if (!setup.placed || setup.atlas != atlasIndex || range.count == 0) {
                    continue;
                }

                auto block = TranslucentShadowConstantBlock(buffers, index);
                auto tileBindings = graph.Arena().TryNew<SharedConstantBindings>(*slots_);
                auto tileViewport = graph.Arena().TryNew<graphics::Viewport>(graphics::Viewport{
                    static_cast<float>(setup.atlasX), static_cast<float>(setup.atlasY),
                    static_cast<float>(setup.tileResolution),
                    static_cast<float>(setup.tileResolution), 0.0f, 1.0f});
                auto tileScissor =
                    graph.Arena().TryNew<graphics::ScissorRect>(graphics::ScissorRect{
                        setup.atlasX, setup.atlasY, setup.tileResolution, setup.tileResolution});
                if (!block || !tileBindings || !tileViewport || !tileScissor) {
                    return Result<void>::Failure(!block ? block.Error() : ErrorCode::OutOfMemory);
                }

                // 행 0–3만 쓴다(광원 칸은 깊이 pass가 읽지 않는다).
                shader::ShaderFloat4 rows[TranslucentShadowFloat4Count];
                PackTranslucentShadowData(setup, RenderLightDesc{}, camera, frame.atlasSize, rows);
                TranslucentShadowDepthConstants constants;
                constants.translucentShadowClipX = rows[0];
                constants.translucentShadowClipY = rows[1];
                constants.translucentShadowClipW = rows[2];
                constants.translucentShadowDepth = rows[3];
                constants.translucentShadowParameters = {
                    static_cast<float>(TranslucentShadowStartOffsetScale(setup)), 0.0f, 0.0f, 0.0f};
                WriteShadowCullCameras(cullCameras, camera, constants.translucentShadowCullCameras,
                                       constants.translucentShadowParameters.y);
                if (auto set = block.Value()->SetStruct(constants); !set) {
                    return set;
                }

                if (auto committed = block.Value()->Commit(device); !committed) {
                    return committed;
                }

                SharedConstantBindings& tile = *tileBindings.Value();
                if (!tile.Bind("View", viewBlock) ||
                    !tile.Bind("Scene", buffers.sceneConstants.Get()) ||
                    !tile.Bind("TranslucentShadowDepth", block.Value())) {
                    return Result<void>::Failure(ErrorCode::InvalidArgument);
                }

                auto made =
                    recordMaterialDraws(MeshPass::TranslucentShadowDepth,
                                        shadowBatches.Slice(range.offset, range.count), accesses);
                if (!made) {
                    return Result<void>::Failure(made.Error());
                }

                for (DrawBatch draw : made.Value()) {
                    draw.viewport = tileViewport.Value();
                    draw.scissor = tileScissor.Value();
                    draw.bindings = tileBindings.Value();
                    if (auto pushed = atlasDraws.TryPushBack(draw); !pushed) {
                        return pushed;
                    }
                }
            }

            auto combined = graph.Arena().TryNewArray<DrawBatch>(atlasDraws.Size());
            auto failures = graph.Arena().TryNew<PassFailures>();
            if (!combined || !failures) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            for (usize index = 0; index < atlasDraws.Size(); ++index) {
                combined.Value()[index] = atlasDraws[index];
            }

            for (uint32 surface = 0; surface < TranslucentShadowSurfaceCount; ++surface) {
                GraphColorTarget target;
                target.texture = translucentShadowAtlas;
                target.slice = atlasIndex * TranslucentShadowSurfaceCount + surface;
                target.clear = graphics::ClearColor{0.0f, 0.0f, 0.0f, 0.0f};
                accesses.ColorTarget(target);
            }

            accesses.BufferView(instanceDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(skinDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(terrainDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(particleDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(morphDeltasView, graphics::ResourceAccess::SrvGraphics)
                .BufferView(clothVerticesView, graphics::ResourceAccess::SrvGraphics)
                .BufferView(instanceIndicesView.Value(), graphics::ResourceAccess::SrvGraphics);
            SharedConstantBindings passBindings(*slots_);
            const MeshPassRecord record{
                Span<const DrawBatch>(combined.Value().Data(), atlasDraws.Size()),
                passBindings,
                shadowShaders_.slotMap,
                shadowShaders_.resourceMap.Get(),
                parameters,
                graphics::Viewport{0.0f, 0.0f, static_cast<float>(frame.atlasSize),
                                   static_cast<float>(frame.atlasSize), 0.0f, 1.0f},
                graphics::ScissorRect{0, 0, frame.atlasSize, frame.atlasSize},
                failures.Value(),
                "translucent shadow depth pass"};
            if (auto added = graph.AddPass(
                    TranslucentShadowDepthPassName, GraphPassKind::Raster, GraphPassFlags::None,
                    accesses,
                    [record](GraphPassContext& pass) noexcept { ExecuteMeshPass(pass, record); });
                !added) {
                return Result<void>::Failure(added.Error());
            }
        }

        return Result<void>::Success();
    };
    // 그림자 depth(26.6절 RS3b·53.3절): 그림자 묶음마다 atlas를 한 번 지우고(1.0) 그림자 view마다
    // 타일 viewport에 caster를 그린다(view pass 앞 — base pass·Deferred 조명이 읽는다). 그림자
    // view마다 자기 View 상수를 받고, 행렬은 그 문맥 view(ShadowViewSetup::contextView)의 카메라
    // 기준 translated world다. 묶음 0(화면 view)은 여기서, capture view의 묶음은 그 view 앞에서
    // 그린다. shadowAtlas는 마지막에 그린 묶음의 atlas(그림자가 없으면 null)다.
    GraphTexture shadowAtlas;
    // 표본할 atlas다(26.7절): 그림자가 없으면 1×1 clear-1 대체 atlas(모든 표본이 빛)다.
    GraphTexture sampledAtlas;
    GraphTexture emptyShadowAtlas;
    // 그림자 pass가 view 0 View 블록을 이미 채웠는가(PerFrame 블록을 한 프레임에 두 번 Commit하지
    // 않는다)다.
    bool viewZeroCommitted = false;
    // 그때 채운 view 0 View 블록의 msaaSampleCount다.
    uint32 viewZeroSamples = 1;
    const ShadowFrame& shadowFrame = renderer_->Shadows();
    // 가상 그림자의 열린 화면에 보통 메시, 지형, 입자를 그린다(Docs/Design/VirtualShadows 5.5절).
    const auto addVirtualShadowMeshes = [&](uint32 number, const VirtualShadowViewFrame& view,
                                            const VirtualShadowPoolTarget& target,
                                            bool drawMaterials) noexcept -> Result<void> {
        const Span<const InstanceBatch> batches = view.draws.Draws();
        if (view.draws.Candidates().IsEmpty()) {
            return Result<void>::Success();
        }

        GraphPassAccesses accesses(graph);
        Array<DrawBatch> recorded(*allocator_);
        Array<uint32> undrawn(*allocator_);
        undrawnDraws = &undrawn;
        undrawnDrawsLost = false;
        ROCKS_ON_SCOPE_EXIT {
            undrawnDraws = nullptr;
        };
        for (usize first = 0; first < batches.Size();) {
            const usize count = SamePassCount(batches, first);
            const bool isMaterial = batches[first].pass == MeshPass::ShadowMaterial;
            const Span<const InstanceBatch> run = batches.Slice(first, count);
            // 머티리얼 셰이더를 읽지 못한 프로젝트에서는 뺀다. 프로젝트가 바뀌면 셰이더를 다시 열며
            // 페이지를 모두 버린다.
            if (!isMaterial || drawMaterials) {
                const usize firstUndrawn = undrawn.Size();
                auto draws =
                    isMaterial ? recordMaterialDraws(MeshPass::VirtualShadowMaterial, run, accesses)
                               : recordDraws(MeshPass::VirtualShadowDepth, run, accesses);
                if (!draws) {
                    return Result<void>::Failure(draws.Error());
                }

                for (DrawBatch draw : draws.Value()) {
                    draw.source += static_cast<uint32>(first);
                    if (auto pushed = recorded.TryPushBack(draw); !pushed) {
                        return pushed;
                    }
                }

                // 묶음의 번호를 화면 전체의 것으로 바꾼다.
                for (usize index = firstUndrawn; index < undrawn.Size(); ++index) {
                    undrawn[index] += static_cast<uint32>(first);
                }
            }

            first += count;
        }

        if (undrawnDrawsLost) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        if (auto reported = renderer_->VirtualShadows().ReportUndrawnMeshes(number, undrawn.View());
            !reported) {
            return reported;
        }

        // 그리지 못한 묶음도 자리를 갖는다(인덱스 수가 0).
        auto templates = graph.Arena().TryNewArray<VirtualShadowMeshTemplate>(batches.Size());
        if (!templates) {
            return Result<void>::Failure(templates.Error());
        }

        MakeVirtualShadowTemplates(recorded.View(), batches, templates.Value());
        auto list = virtualShadows_.AddMeshes(sceneFrame, templates.Value(),
                                              instanceDataView.Value(), groupViews.groups);
        if (!list) {
            return Result<void>::Failure(list.Error());
        }

        if (recorded.IsEmpty()) {
            return Result<void>::Success();
        }

        auto draws = ExpandVirtualShadowDraws(graph.Arena(), recorded.View(), list.Value());
        auto* const listParameters = graph.AllocateParameters<MeshPassParameters>();
        auto failures = graph.Arena().TryNew<PassFailures>();
        if (!draws || listParameters == nullptr || !failures) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        *listParameters = *parameters;
        listParameters->sceneResources.instanceIndices.view = list.Value().instances;
        constexpr uint32 Extent = VirtualShadowWindowTexels(VirtualShadowWindowSizeCount - 1);
        accesses.EmptyTarget({Extent, Extent})
            .Buffer(list.Value().arguments, graphics::ResourceAccess::IndirectArgs)
            .BufferView(list.Value().instances, graphics::ResourceAccess::SrvGraphics)
            .BufferView(instanceDataView.Value(), graphics::ResourceAccess::SrvGraphics)
            .BufferView(skinDataView.Value(), graphics::ResourceAccess::SrvGraphics)
            .BufferView(terrainDataView.Value(), graphics::ResourceAccess::SrvGraphics)
            .BufferView(particleDataView.Value(), graphics::ResourceAccess::SrvGraphics)
            .BufferView(morphDeltasView, graphics::ResourceAccess::SrvGraphics)
            .BufferView(clothVerticesView, graphics::ResourceAccess::SrvGraphics);
        DeclareShadowPool(*target.pool, accesses);
        MeshPassRecord record{draws.Value(),
                              *target.bindings,
                              virtualShadowDepthShaders_[0].slotMap,
                              virtualShadowDepthShaders_[0].resourceMap.Get(),
                              listParameters,
                              *draws.Value()[0].viewport,
                              *draws.Value()[0].scissor,
                              failures.Value(),
                              "virtual shadow pass"};
        record.shadowPool = target.pool;
        if (auto added = graph.AddPass(
                VirtualShadowMeshPassName, GraphPassKind::Raster, GraphPassFlags::None, accesses,
                [record, failures = target.failures](GraphPassContext& pass) noexcept {
                    ExecuteMeshPass(pass, record);
                    platform::AtomicFetchAdd(failures, record.failures->bindFailures);
                });
            !added) {
            return Result<void>::Failure(added.Error());
        }

        return Result<void>::Success();
    };
    // 지금 화면의 뒤쪽 pass가 묶는 가상 그림자의 표와 풀이다. 쓰지 않거나 그리지 못한 화면은 빈
    // 것이다.
    VirtualShadowReads emptyVirtualShadows;
    VirtualShadowReads viewVirtualShadows;
    // 이 화면의 가상 그림자를 그린 뒤의 페이지 기록이다. 그리지 않은 화면은 null이다. 빈 풀도 실제
    // 텍스처라서 viewVirtualShadows로는 그렸는지 알 수 없다.
    GraphBuffer viewVirtualShadowRecords;
    if (auto empty = CreateEmptyVirtualShadowReads(graph); empty) {
        emptyVirtualShadows = empty.Value();
    } else {
        return Result<void>::Failure(empty.Error());
    }

    // 화면 하나의 가상 그림자다: 페이지를 요청하고, 새 페이지에 그리고, 화면을 닫는다. 실패하면 이
    // 프레임의 남은 화면도 그리지 않고 다음 프레임부터 그림자 atlas를 쓴다(8.6절).
    const auto addVirtualShadows = [&](uint32 number, const VirtualShadowViewInputs& inputs,
                                       bool drawMaterials) noexcept {
        const VirtualShadowViewFrame& view = renderer_->VirtualShadows().View(number);
        auto target = virtualShadows_.BeginView(sceneFrame, inputs);
        const char* stage = "page requests";
        Result<void> drawn =
            target ? Result<void>::Success() : Result<void>::Failure(target.Error());
        if (drawn) {
            stage = "Polyte draws";
            Array<uint32> undrawnBins(*allocator_);
            drawn = AddVirtualShadowPolyte(sceneFrame, view, polyteScene, drawMaterials,
                                           *parameters, importedTextures, undrawnBins);
            const PolyteRowSource polyteRows(*renderScene, *gpuScene, renderer_->Meshes(),
                                             renderer_->Polyte());
            renderer_->VirtualShadows().ReportUndrawnBins(polyteRows, undrawnBins.View());
        }

        if (drawn) {
            stage = "mesh draws";
            drawn = addVirtualShadowMeshes(number, view, target.Value(), drawMaterials);
        }

        if (drawn) {
            stage = "page merge";
            drawn = virtualShadows_.EndView(sceneFrame);
        }

        if (!drawn) {
            virtualShadows_.Fail();
            renderer_->VirtualShadows().MarkUnavailable(stage, ErrorCodeName(drawn.Error()));
            return;
        }

        viewVirtualShadows.pages = target.Value().pool->virtualShadowTable.view;
        viewVirtualShadows.pool = target.Value().pages.depths;
        viewVirtualShadowRecords = target.Value().pages.records;
    };
    // 화면의 직접광이 읽을 가상 그림자의 화면 마스크다(Docs/Design/VirtualShadows 10.6절). 만들지
    // 못하면 이번 프레임은 그림자 맵을 한 번 읽고, 다음 프레임부터 그림자 atlas를 쓴다.
    const auto addVirtualShadowMasks = [&](const RenderViewResult& view,
                                           const SharedConstantBindings& bindings,
                                           const DeferredLightingInputs& lighting) noexcept {
        VirtualShadowMaskTargets none;
        if (viewVirtualShadowRecords.IsNull()) {
            return none;
        }

        VirtualShadowMaskInputs inputs;
        inputs.reads = viewVirtualShadows;
        inputs.bindings = &bindings;
        inputs.lightData = lighting.lightData;
        inputs.lightGrid = lighting.lightGrid;
        inputs.depth = lighting.depth;
        inputs.gbufferA = lighting.gbufferA;
        inputs.gbufferB = lighting.gbufferB;
        inputs.gbufferD = lighting.gbufferD;
        // 파란 잡음 시스템 텍스처(RenderBase 11.6절)다. 머티리얼 문맥이 있으면 늘 있다.
        auto blueNoise = systemTextures_.blueNoise.IsNull()
                             ? Result<GraphTexture>::Failure(ErrorCode::NotReady)
                             : ImportTextureOnce(device, handles, graph, importedTextures,
                                                 systemTextures_.blueNoise);
        auto masks = Result<VirtualShadowMaskTargets>::Failure(ErrorCode::NotReady);
        if (blueNoise) {
            inputs.blueNoise = blueNoise.Value();
            masks = virtualShadows_.AddMasks(sceneFrame, view, renderScene->Lights(),
                                             renderer_->VirtualShadows().Settings(), inputs);
        }

        if (!masks) {
            renderer_->VirtualShadows().MarkUnavailable(
                "screen masks", ErrorCodeName(blueNoise ? masks.Error() : blueNoise.Error()));
            return none;
        }

        return masks.Value();
    };
    const auto addShadowGroup = [&](uint32 groupIndex) noexcept -> Result<void> {
        shadowAtlas = GraphTexture{};
        const ShadowViewGroup group = groupIndex < shadowFrame.groups.Size()
                                          ? shadowFrame.groups[groupIndex]
                                          : ShadowViewGroup{};
        bool anyShadow = false;
        for (const ShadowViewSetup& setup : shadowFrame.GroupViews(groupIndex)) {
            anyShadow = anyShadow || setup.placed;
        }

        if (anyShadow && !views.IsEmpty() &&
            group.atlas.size > device.Caps().limits.textureSize2D) {
            if (!shadowAtlasLimitReported_) {
                Log::Error(
                    LogRenderer,
                    "Shadow atlas of {Size} texels exceeds the device 2D texture limit {Limit}; "
                    "lights are drawn without shadows (lower render.shadow.atlas_max_size)",
                    group.atlas.size, device.Caps().limits.textureSize2D);
                shadowAtlasLimitReported_ = true;
            }

            anyShadow = false;
        }

        if (anyShadow && !views.IsEmpty()) {
            graphics::TextureDesc atlasDesc;
            atlasDesc.width = group.atlas.size;
            atlasDesc.height = group.atlas.size;
            atlasDesc.format = RendererShadowAtlasFormat;
            atlasDesc.usage = graphics::TextureUsage::DepthStencil;
            atlasDesc.sampler = RendererShadowAtlasSampler();
            auto atlas = graph.CreateTexture(atlasDesc, "ShadowAtlas");
            auto shadowFailures = graph.Arena().TryNew<PassFailures>();
            if (!atlas || !shadowFailures) {
                return Result<void>::Failure(!atlas ? atlas.Error() : ErrorCode::OutOfMemory);
            }

            shadowAtlas = atlas.Value();
            // whole-scene 그림자 캐시(43.5c절 BW3a·43.5d절 BW3b)다: 그림자 view마다 방식을 정한다.
            // Refresh view는 정적 몫을 캐시 텍스처에 새로 그리고, Refresh·Reuse view는 atlas 타일에
            // 캐시를 복사한 뒤(UE CopyCachedShadowMap) 움직임 몫만 그린다.
            // capture 묶음은 캐시를 쓰지 않는다(53.3절).
            ShadowCachePlan cachePlan(*allocator_);
            if (groupIndex == 0) {
                if (auto planned = PrepareShadowCache(handles, graph, buffers, shadowFrame,
                                                      static_cast<double>(views[0].view.realTime),
                                                      cachePlan, retired);
                    !planned) {
                    return planned;
                }

                RenderScene& shadowed = *renderer_->FindScene(scene);
                if (auto counted = shadowed.IdleMovables().Count(shadowed, shadowFrame,
                                                                 cachePlan.modes.View());
                    !counted) {
                    return counted;
                }
            }

            // Polyte로 그리는 물체다(Docs/Design/Polyte 5.8.2절). 보통 메시를 그린 대상에 잇는다.
            // 그리지 못하면 이 프레임에는 빠지고 다음 프레임부터 대체 메시로 그린다(PYD24).
            PolyteShadowPlan polytePlan(*allocator_);
            if (auto planned =
                    PreparePolyteShadows(sceneFrame, shadowFrame, groupIndex,
                                         cachePlan.modes.View(), polyteScene, polytePlan);
                !planned) {
                renderer_->Polyte().MarkUnavailable(ErrorCodeName(planned.Error()));
            }

            const auto addPolyteShadows = [&](GraphTexture target,
                                              Span<const PolyteListTile> tiles) noexcept {
                GraphPassAccesses accesses(graph);
                declareMeshInputs(accesses);
                accesses.BufferView(instanceDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                    .BufferView(skinDataView.Value(), graphics::ResourceAccess::SrvGraphics);
                PolyteListPassInputs inputs;
                inputs.pass = PolyteListPass::Shadow;
                inputs.plan = &polytePlan.clusters;
                inputs.tiles = tiles;
                inputs.depth = target;
                inputs.parameters = parameters;
                inputs.sections = polyteSections;
                inputs.undrawnBins = &polytePlan.clusters.undrawnBins;
                if (auto added = AddPolyteListPass(sceneFrame, inputs, accesses, importedTextures);
                    !added) {
                    renderer_->Polyte().MarkUnavailable(ErrorCodeName(added.Error()));
                }
            };
            const auto polyteShadowTile = [&](const ShadowViewBatches& range, uint32 listView,
                                              const SharedConstantBindings* bindings,
                                              const graphics::Viewport& viewport,
                                              const graphics::ScissorRect& scissor) noexcept {
                PolyteListTile tile;
                tile.listView = listView;
                tile.bins = shadowFrame.polyteBins.View().Slice(range.polyteBinOffset,
                                                                range.polyteBinCount);
                tile.bindings = bindings;
                tile.viewport = viewport;
                tile.scissor = scissor;
                return tile;
            };
            Array<PolyteListTile> polyteTiles(*allocator_);
            Array<ShadowCacheCopyDraw> cacheCopies(*allocator_);
            // 장면 그림자를 render pass 하나로 그린다(UE atlas 렌더 — 한 번 열고 그림자마다
            // viewport만 바꾼다). 그리기마다 타일 viewport·scissor와 그 그림자 view의 상수 묶음을
            // 붙인다.
            GraphPassAccesses shadowAccesses(graph);
            Array<DrawBatch> shadowDraws(*allocator_);
            const Span<const InstanceBatch> batches = shadowFrame.batches.View();
            for (usize index = group.firstShadow; index < group.firstShadow + group.shadowCount;
                 ++index) {
                const ShadowViewSetup& setup = shadowFrame.views[index];
                if (!setup.placed) {
                    continue;
                }

                const ShadowViewBatches& range = shadowFrame.ranges[index];
                const RenderViewResult& context = views[setup.contextView];
                auto block = ShadowConstantBlock(buffers, index);
                auto shadowViewBlock = ShadowViewConstantBlock(buffers, index);
                auto tileBindings = graph.Arena().TryNew<SharedConstantBindings>(*slots_);
                auto tileViewport = graph.Arena().TryNew<graphics::Viewport>(graphics::Viewport{
                    static_cast<float>(setup.atlasX), static_cast<float>(setup.atlasY),
                    static_cast<float>(setup.tileResolution),
                    static_cast<float>(setup.tileResolution), 0.0f, 1.0f});
                auto tileScissor =
                    graph.Arena().TryNew<graphics::ScissorRect>(graphics::ScissorRect{
                        setup.atlasX, setup.atlasY, setup.tileResolution, setup.tileResolution});
                if (!block || !shadowViewBlock || !tileBindings || !tileViewport || !tileScissor) {
                    return Result<void>::Failure(!block ? block.Error() : ErrorCode::OutOfMemory);
                }

                ViewConstants shadowView;
                MakeShadowViewConstants(setup, context.view, context.constants, shadowView);
                if (auto set = shadowViewBlock.Value()->SetStruct(shadowView); !set) {
                    return set;
                }

                if (auto committed = shadowViewBlock.Value()->Commit(device); !committed) {
                    return committed;
                }

                ShadowDepthConstants constants;
                constants.shadowTranslatedWorldToClip =
                    ToShaderMatrix(TranslatedWorldToShadowClip(setup, context.view.cameraLocation));
                constants.shadowLightAxis = {static_cast<float>(setup.axisZ.x),
                                             static_cast<float>(setup.axisZ.y),
                                             static_cast<float>(setup.axisZ.z),
                                             IsOrthographicShadow(setup.kind) ? 1.0f : 0.0f};
                // point 면은 저장 깊이에 bias를 넣지 않는다(UE — 투영 때 수신 쪽, 32.7.6절).
                const bool pointFace = setup.kind == ShadowViewKind::PointFace;
                constants.shadowDepthBias = {pointFace ? 0.0f : setup.depthBias,
                                             pointFace ? 0.0f : setup.slopeBias, setup.maxSlopeBias,
                                             0.0f};
                constants.shadowLinearDepth = {
                    static_cast<float>(setup.nearZ),
                    static_cast<float>(1.0 / math::Max(setup.farZ - setup.nearZ, 1.0e-3)), 0.0f,
                    0.0f};
                WriteShadowCullCameras(ShadowInstanceDistanceViews(ShadowDistanceViews(
                                           views, shadowFrame.groups[setup.group], setup)),
                                       context.view.cameraLocation, constants.shadowCullCameras,
                                       constants.shadowLinearDepth.z);
                if (auto set = block.Value()->SetStruct(constants); !set) {
                    return set;
                }

                if (auto committed = block.Value()->Commit(device); !committed) {
                    return committed;
                }

                SharedConstantBindings& tile = *tileBindings.Value();
                if (!tile.Bind("View", shadowViewBlock.Value()) ||
                    !tile.Bind("Scene", buffers.sceneConstants.Get()) ||
                    !tile.Bind("ShadowDepth", block.Value())) {
                    return Result<void>::Failure(ErrorCode::InvalidArgument);
                }

                // 캐시를 쓰는 view는 정적 몫을 atlas에 그리지 않는다(복사가 채운다).
                const ShadowCacheMode cacheMode =
                    groupIndex == 0 ? cachePlan.modes[index] : ShadowCacheMode::Uncached;
                const bool cached = cacheMode != ShadowCacheMode::Uncached;
                const uint32 depthSkip = cached ? range.depthStaticCount : 0u;
                const uint32 materialSkip = cached ? range.materialStaticCount : 0u;
                if (cacheMode == ShadowCacheMode::Refresh) {
                    // 정적 몫을 캐시 텍스처(타일 크기, 지우기 1)에 그린다.
                    GraphPassAccesses staticAccesses(graph);
                    drawsRetryable = false;
                    auto staticDepth = recordDraws(
                        MeshPass::ShadowDepth,
                        batches.Slice(range.depthOffset, range.depthStaticCount), staticAccesses);
                    if (!staticDepth) {
                        return Result<void>::Failure(staticDepth.Error());
                    }

                    Span<const DrawBatch> staticMaterial;
                    if (materials) {
                        auto made = recordMaterialDraws(
                            MeshPass::ShadowMaterial,
                            batches.Slice(range.materialOffset, range.materialStaticCount),
                            staticAccesses);
                        if (!made) {
                            return Result<void>::Failure(made.Error());
                        }

                        staticMaterial = made.Value();
                    }

                    const bool meshesIncomplete = drawsRetryable;
                    // 지형은 정적 caster라 Refresh 정적 pass에 그린다(45.2.10절 TNR1b3b2 — Reuse면
                    // 캐시가 갖고 있다). 덜 그리면 항목을 불완전으로 두어 다음 프레임에 다시
                    // 그린다.
                    TerrainDrawRequest staticTerrainRequest;
                    staticTerrainRequest.group = TerrainPassGroup::Shadow;
                    staticTerrainRequest.items = shadowFrame.terrainDraws.View().Slice(
                        range.terrainOffset, range.terrainCount);
                    staticTerrainRequest.blockStart = range.terrainLodBlock * terrainLodCells;
                    staticTerrainRequest.shadowCache = true;
                    bool terrainIncomplete = false;
                    auto staticTerrain =
                        recordTerrain(staticTerrainRequest, staticAccesses, &terrainIncomplete);
                    if (!staticTerrain) {
                        return Result<void>::Failure(staticTerrain.Error());
                    }

                    const usize staticCount = staticDepth.Value().Size() + staticMaterial.Size() +
                                              staticTerrain.Value().Size();
                    auto staticDraws = graph.Arena().TryNewArray<DrawBatch>(staticCount);
                    auto cacheViewport = graph.Arena().TryNew<graphics::Viewport>(
                        graphics::Viewport{0.0f, 0.0f, static_cast<float>(setup.tileResolution),
                                           static_cast<float>(setup.tileResolution), 0.0f, 1.0f});
                    auto cacheScissor = graph.Arena().TryNew<graphics::ScissorRect>(
                        graphics::ScissorRect{0, 0, setup.tileResolution, setup.tileResolution});
                    auto staticFailures = graph.Arena().TryNew<PassFailures>();
                    if (!staticDraws || !cacheViewport || !cacheScissor || !staticFailures) {
                        return Result<void>::Failure(ErrorCode::OutOfMemory);
                    }

                    usize written = 0;
                    for (const Span<const DrawBatch> part :
                         {staticDepth.Value(), staticMaterial, staticTerrain.Value()}) {
                        for (DrawBatch draw : part) {
                            draw.viewport = cacheViewport.Value();
                            draw.scissor = cacheScissor.Value();
                            draw.bindings = tileBindings.Value();
                            staticDraws.Value()[written++] = draw;
                        }
                    }

                    GraphDepthTarget cacheTarget;
                    cacheTarget.texture = cachePlan.textures[index];
                    cacheTarget.clearDepth = 1.0f;
                    staticAccesses.DepthTarget(cacheTarget)
                        .BufferView(instanceDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                        .BufferView(skinDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                        .BufferView(terrainDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                        .BufferView(particleDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                        .BufferView(morphDeltasView, graphics::ResourceAccess::SrvGraphics)
                        .BufferView(clothVerticesView, graphics::ResourceAccess::SrvGraphics)
                        .BufferView(instanceIndicesView.Value(),
                                    graphics::ResourceAccess::SrvGraphics);
                    const auto staticPool =
                        shadowPoolOf(Span<const DrawBatch>(staticDraws.Value().Data(), staticCount),
                                     staticAccesses);
                    if (!staticPool) {
                        return Result<void>::Failure(staticPool.Error());
                    }

                    SharedConstantBindings staticPassBindings(*slots_);
                    MeshPassRecord staticRecord{
                        Span<const DrawBatch>(staticDraws.Value().Data(), staticCount),
                        staticPassBindings,
                        shadowShaders_.slotMap,
                        shadowShaders_.resourceMap.Get(),
                        parameters,
                        *cacheViewport.Value(),
                        *cacheScissor.Value(),
                        staticFailures.Value(),
                        "shadow cache static pass"};
                    staticRecord.shadowPool = staticPool.Value();
                    if (auto added = graph.AddPass(ShadowCacheStaticPassName, GraphPassKind::Raster,
                                                   GraphPassFlags::None, staticAccesses,
                                                   [staticRecord](GraphPassContext& pass) noexcept {
                                                       ExecuteMeshPass(pass, staticRecord);
                                                   });
                        !added) {
                        return Result<void>::Failure(added.Error());
                    }

                    const uint32 staticList =
                        polytePlan.clusters.IsEmpty()
                            ? NoPolyteListView
                            : polytePlan.cacheViews[index - group.firstShadow];
                    if (staticList != NoPolyteListView) {
                        const PolyteListTile tile =
                            polyteShadowTile(range, staticList, tileBindings.Value(),
                                             *cacheViewport.Value(), *cacheScissor.Value());
                        addPolyteShadows(cachePlan.textures[index],
                                         Span<const PolyteListTile>(&tile, 1));
                    }

                    // 어느 타일의 bin인지는 가리지 않는다. 드물고, 한 번 더 그릴 뿐이다.
                    const bool polyteIncomplete = !polytePlan.clusters.undrawnBins.IsEmpty();
                    if (auto exported = ExportShadowCacheEntry(
                            graph, buffers, shadowFrame, cachePlan, index,
                            !terrainIncomplete && !meshesIncomplete && !polyteIncomplete &&
                                range.staticUndrawn == 0);
                        !exported) {
                        return exported;
                    }
                }

                if (cached) {
                    if (auto pushed = cacheCopies.TryPushBack(
                            ShadowCacheCopyDraw{setup.atlasX, setup.atlasY, setup.tileResolution,
                                                cachePlan.textures[index]});
                        !pushed) {
                        return pushed;
                    }
                }

                const uint32 polyteList = polytePlan.clusters.IsEmpty()
                                              ? NoPolyteListView
                                              : polytePlan.atlasViews[index - group.firstShadow];
                if (polyteList != NoPolyteListView) {
                    if (auto pushed = polyteTiles.TryPushBack(
                            polyteShadowTile(range, polyteList, tileBindings.Value(),
                                             *tileViewport.Value(), *tileScissor.Value()));
                        !pushed) {
                        return pushed;
                    }
                }

                auto depthDraws = recordDraws(
                    MeshPass::ShadowDepth,
                    batches.Slice(range.depthOffset + depthSkip, range.depthCount - depthSkip),
                    shadowAccesses);
                if (!depthDraws) {
                    return Result<void>::Failure(depthDraws.Error());
                }

                Span<const DrawBatch> materialDraws;
                if (materials) {
                    auto made =
                        recordMaterialDraws(MeshPass::ShadowMaterial,
                                            batches.Slice(range.materialOffset + materialSkip,
                                                          range.materialCount - materialSkip),
                                            shadowAccesses);
                    if (!made) {
                        return Result<void>::Failure(made.Error());
                    }

                    materialDraws = made.Value();
                }

                // 캐시를 쓰지 않는 view(나누지 않는 view, 나누는 view라도 예산 초과·투영 비호환 첫
                // 프레임·종류 꺼짐, capture 묶음)는 지형을 atlas에 매 프레임 그린다(45.2.10절
                // TNR1b3b2).
                Span<const DrawBatch> shadowTerrain;
                // voxel 태양 그림자는 지형이 voxel에 들어갈 때만 그린다(45.2.12절 TNR1d3c).
                const bool voxelSun = setup.kind == ShadowViewKind::VoxelSun;
                if (!cached && (!voxelSun || voxelizeTerrainOpen_)) {
                    TerrainDrawRequest terrainRequest;
                    terrainRequest.group = TerrainPassGroup::Shadow;
                    terrainRequest.items = shadowFrame.terrainDraws.View().Slice(
                        range.terrainOffset, range.terrainCount);
                    terrainRequest.blockStart = range.terrainLodBlock * terrainLodCells;
                    terrainRequest.skipUnready = voxelSun;
                    auto made = recordTerrain(terrainRequest, shadowAccesses);
                    if (!made) {
                        return Result<void>::Failure(made.Error());
                    }

                    shadowTerrain = made.Value();
                }

                for (const Span<const DrawBatch> part :
                     {depthDraws.Value(), materialDraws, shadowTerrain}) {
                    for (DrawBatch draw : part) {
                        draw.viewport = tileViewport.Value();
                        draw.scissor = tileScissor.Value();
                        draw.bindings = tileBindings.Value();
                        if (auto pushed = shadowDraws.TryPushBack(draw); !pushed) {
                            return pushed;
                        }
                    }
                }
            }

            auto combined = graph.Arena().TryNewArray<DrawBatch>(shadowDraws.Size());
            if (!combined) {
                return Result<void>::Failure(combined.Error());
            }

            for (usize index = 0; index < shadowDraws.Size(); ++index) {
                combined.Value()[index] = shadowDraws[index];
            }

            // 캐시 복사가 있으면 복사 pass가 atlas를 지우고 채운 뒤 이 pass가 이어 그린다(Load).
            if (!cacheCopies.IsEmpty()) {
                if (auto copied =
                        AddShadowCacheCopyPass(graph, cache, shadowAtlas, cacheCopies.View());
                    !copied) {
                    return copied;
                }
            }

            GraphDepthTarget atlasTarget;
            atlasTarget.texture = shadowAtlas;
            atlasTarget.clearDepth = 1.0f;
            atlasTarget.depthLoad =
                cacheCopies.IsEmpty() ? GraphLoadAction::Clear : GraphLoadAction::Load;
            shadowAccesses.DepthTarget(atlasTarget)
                .BufferView(instanceDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(skinDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(terrainDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(particleDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(morphDeltasView, graphics::ResourceAccess::SrvGraphics)
                .BufferView(clothVerticesView, graphics::ResourceAccess::SrvGraphics)
                .BufferView(instanceIndicesView.Value(), graphics::ResourceAccess::SrvGraphics);
            const auto shadowPool = shadowPoolOf(shadowDraws.View(), shadowAccesses);
            if (!shadowPool) {
                return Result<void>::Failure(shadowPool.Error());
            }

            SharedConstantBindings passBindings(*slots_);
            MeshPassRecord shadowRecord{
                Span<const DrawBatch>(combined.Value().Data(), shadowDraws.Size()),
                passBindings,
                shadowShaders_.slotMap,
                shadowShaders_.resourceMap.Get(),
                parameters,
                graphics::Viewport{0.0f, 0.0f, static_cast<float>(group.atlas.size),
                                   static_cast<float>(group.atlas.size), 0.0f, 1.0f},
                graphics::ScissorRect{0, 0, group.atlas.size, group.atlas.size},
                shadowFailures.Value(),
                "shadow depth pass"};
            shadowRecord.shadowPool = shadowPool.Value();
            if (auto added = graph.AddPass(ShadowDepthPassName, GraphPassKind::Raster,
                                           GraphPassFlags::None, shadowAccesses,
                                           [shadowRecord](GraphPassContext& pass) noexcept {
                                               ExecuteMeshPass(pass, shadowRecord);
                                           });
                !added) {
                return Result<void>::Failure(added.Error());
            }

            addPolyteShadows(shadowAtlas, polyteTiles.View());
        }

        // 물체별 반투명 그림자 깊이(52.12절 TLV6c2 — UE RenderTranslucencyShadowDepths):
        // atlas마다 RGBA16F 두 장을 0으로 지우고 그림자마다 그 인스턴스의 반투명 section을 타일
        // viewport에 덧셈으로 그린다. View 블록과 행렬은 view 0 카메라 기준이다. 광원이 모두 가상
        // 그림자를 써서 atlas에 그릴 것이 없어도 돈다(Docs/Design/VirtualShadows 8.2절).
        const TranslucentShadowFrame& translucentFrame = renderer_->TranslucentShadows();
        if (groupIndex == 0 && materials && !views.IsEmpty() && translucentFrame.atlasCount > 0) {
            auto viewZeroBlock = ViewConstantBlock(buffers, 0);
            if (!viewZeroBlock) {
                return Result<void>::Failure(viewZeroBlock.Error());
            }

            viewZeroCommitted = true;
            // view 0 pass도 이 블록을 쓰므로 표본 수는 view 0 값이다(그림자 depth는 읽지
            // 않는다).
            ViewConstants viewZero = views[0].constants;
            viewZero.msaaSampleCount = viewSampleCount(views[0]);
            viewZeroSamples = viewZero.msaaSampleCount;
            viewConstantSamples = viewZeroSamples;
            if (auto set = viewZeroBlock.Value()->SetStruct(viewZero); !set) {
                return set;
            }

            if (auto committed = viewZeroBlock.Value()->Commit(device); !committed) {
                return committed;
            }

            if (auto drawn =
                    addTranslucentShadowDepth(viewZeroBlock.Value(), views[0].view.cameraLocation);
                !drawn) {
                return drawn;
            }
        }

        sampledAtlas = shadowAtlas.IsNull() ? emptyShadowAtlas : shadowAtlas;
        if (sampledAtlas.IsNull()) {
            graphics::TextureDesc fallbackDesc;
            fallbackDesc.width = 1;
            fallbackDesc.height = 1;
            fallbackDesc.format = RendererShadowAtlasFormat;
            fallbackDesc.usage = graphics::TextureUsage::DepthStencil;
            fallbackDesc.sampler = RendererShadowAtlasSampler();
            auto fallback = graph.CreateTexture(fallbackDesc, "ShadowAtlasEmpty");
            if (!fallback) {
                return Result<void>::Failure(fallback.Error());
            }

            GraphDepthTarget clearTarget;
            clearTarget.texture = fallback.Value();
            clearTarget.clearDepth = 1.0f;
            GraphPassAccesses clearAccesses(graph);
            clearAccesses.DepthTarget(clearTarget);
            if (auto added =
                    graph.AddPass(ShadowDepthPassName, GraphPassKind::Raster, GraphPassFlags::None,
                                  clearAccesses, [](GraphPassContext&) noexcept {});
                !added) {
                return Result<void>::Failure(added.Error());
            }

            emptyShadowAtlas = fallback.Value();
            sampledAtlas = emptyShadowAtlas;
        }

        return Result<void>::Success();
    };
    if (auto drawn = addShadowGroup(0); !drawn) {
        return drawn;
    }

    // 구름 그림자 맵이 없는 광원의 표본 자리(1×1 검정 — 44.5d절 VC4b, 처음 쓰는 곳 — sky light
    // capture 또는 view — 이 만든다)다.
    GraphTexture cloudShadowBlack{};
    // 구름 그림자 맵 공간(44.5d절 VC4 — UE :1830·1797: family 첫 view의 카메라·frame 번호)을
    // 프레임에 한 번 정한다. 모든 view가 같은 맵 공간을 쓰고 맵은 view마다 만든다.
    VolumetricCloudShadowMap cloudShadowSpaces[VolumetricCloudShadowMaxLights];
    bool cloudShadowPresent[VolumetricCloudShadowMaxLights] = {};
    // 구름 sky AO 맵 공간(44.5e절 VC5b — 같은 주인 view 카메라)이다.
    VolumetricCloudShadowMap cloudSkyAoSpace;
    bool cloudSkyAoPresent = false;
    // 구름 그림자 맵을 그리는 view인가다(44.5d절 VC4 — 머티리얼 pass를 그리는 view). capture가 아닌
    // view는 프레임 맵 공간을 함께 쓰고, 반사·sky capture view(44.5f절 VC6c2)는 capture job마다 첫
    // face view 카메라로 맵을 만들어 여섯 face가 함께 쓴다.
    const auto cloudMapsDrawn = [&](const RenderViewResult& view) noexcept {
        const ViewMaterialSupport support = viewMaterialSupport(view);
        return materials && support.pathCooked && support.deferredSupported &&
               !view.view.IsViewModePass() &&
               (view.volumetricCloudShadow || view.volumetricCloudSkyAo) &&
               volumetricCloud_.IsOpen();
    };
    const auto cloudShadowMapsDrawn = [&](const RenderViewResult& view) noexcept {
        return cloudMapsDrawn(view) && !view.skyLightCapture && !view.reflectionCapture;
    };
    const auto cloudCaptureMapsDrawn = [&](const RenderViewResult& view) noexcept {
        return cloudMapsDrawn(view) && view.reflectionCapture;
    };
    // 맵 공간 주인 view 번호다(그림자 맵이나 sky AO 맵을 그리는 첫 view — 없으면 views.Size()).
    // 그리지 못하는 view(보기 모드 pass·경로 미쿠킹)는 주인이 되지 않는다: 주인이면 sky light
    // capture와 다른 view가 맵 없이(1×1 검정) 진행되기 때문이다.
    usize cloudShadowOwner = views.Size();
    for (usize candidateIndex = 0; candidateIndex < views.Size(); ++candidateIndex) {
        const RenderViewResult& candidate = views[candidateIndex];
        if (cloudShadowMapsDrawn(candidate)) {
            cloudShadowOwner = candidateIndex;
            cloudSkyAoPresent = candidate.volumetricCloudSkyAo;
            if (cloudSkyAoPresent) {
                cloudSkyAoSpace = VolumetricCloudSkyAoMapOf(
                    candidate.volumetricCloudLayer, candidate.volumetricCloudSkyAoLight,
                    candidate.volumetricCloudSettings, candidate.view.cameraLocation);
            }

            for (uint32 light = 0; light < VolumetricCloudShadowMaxLights; ++light) {
                cloudShadowPresent[light] = candidate.volumetricCloudShadowWanted[light];
                if (cloudShadowPresent[light]) {
                    cloudShadowSpaces[light] = VolumetricCloudShadowMapOf(
                        candidate.volumetricCloudLayer,
                        candidate.volumetricCloudShadowLights[light],
                        candidate.volumetricCloudSettings, candidate.view.cameraLocation,
                        candidate.constants.frameIndexMod8);
                }
            }

            break;
        }
    }

    // 맵 공간 주인 view의 맵(44.5d절 VC4b5b — UE InitVolumetricCloudsForViews가 실시간 sky light
    // capture 앞이다)은 sky light 준비 앞에 만들고 view 루프는 그 결과를 쓴다. 그 view의 View
    // 블록도 여기서 채운다(view 0이면 그림자 pass가 이미 채웠을 수 있다).
    VolumetricCloudShadowOutputs ownerCloudShadows;
    bool ownerViewCommitted = false;
    if (cloudShadowOwner < views.Size()) {
        const RenderViewResult& owner = views[cloudShadowOwner];
        auto skyLightBlock = SkyLightConstantBlock(buffers);
        auto ownerBlock = ViewConstantBlock(buffers, cloudShadowOwner);
        if (!skyLightBlock || !ownerBlock) {
            return Result<void>::Failure(!skyLightBlock ? skyLightBlock.Error()
                                                        : ownerBlock.Error());
        }

        const bool committed = cloudShadowOwner == 0 && viewZeroCommitted;
        if (!committed) {
            ViewConstants constants = owner.constants;
            constants.msaaSampleCount = viewSampleCount(owner);
            if (auto set = ownerBlock.Value()->SetStruct(constants); !set) {
                return set;
            }

            if (auto done = ownerBlock.Value()->Commit(device); !done) {
                return done;
            }

            if (cloudShadowOwner == 0) {
                viewZeroCommitted = true;
                viewZeroSamples = constants.msaaSampleCount;
            } else {
                ownerViewCommitted = true;
            }
        }

        // view 루프와 같은 묶음(View·Scene·SkyLight — SkyLight 블록 값은 아래 sky light 준비가
        // 채우고 pass는 그래프 실행 때 묶는다)이다.
        SharedConstantBindings ownerBindings(*slots_);
        if (!ownerBindings.Bind("View", ownerBlock.Value()) ||
            !ownerBindings.Bind("Scene", buffers.sceneConstants.Get()) ||
            !ownerBindings.Bind("SkyLight", skyLightBlock.Value())) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto made = AddVolumetricCloudShadowPasses(
            device, handles, graph, cache, importedTextures, *parameters, ownerBindings, buffers,
            retired, owner, cloudShadowOwner, cloudShadowSpaces, cloudShadowPresent,
            cloudSkyAoPresent ? &cloudSkyAoSpace : nullptr);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        ownerCloudShadows = made.Value();
    }

    // capture job 맵(44.5f절 VC6c2)이다: 지금 맵을 가진 job(sky light capture는
    // SkyLightCaptureCloudJob, 없으면 NoCloudCaptureJob), 그 맵 공간과 결과다. 시간 누적은
    // 없다(capture view는 view state가 없다 — UE).
    constexpr uint64 NoCloudCaptureJob = NumericLimits<uint64>::Max();
    constexpr uint64 SkyLightCaptureCloudJob = NoCloudCaptureJob - 1;
    uint64 cloudCaptureJob = NoCloudCaptureJob;
    VolumetricCloudShadowMap cloudCaptureSpaces[VolumetricCloudShadowMaxLights];
    bool cloudCapturePresent[VolumetricCloudShadowMaxLights] = {};
    VolumetricCloudShadowMap cloudCaptureSkyAoSpace;
    bool cloudCaptureSkyAoPresent = false;
    VolumetricCloudShadowOutputs cloudCaptureShadows;

    // 장면 sky atmosphere LUT(28.5절 RS5d2 — 대기가 있는 첫 머티리얼 view가 만든다, 장면 view들이
    // 같은 텍스처를 읽는다)다.
    bool skySceneLutsReady = false;
    SkyAtmosphereSceneLuts skySceneLuts;
    // 대기가 없는 view가 읽는 1×1 검정 LUT와 빈 AP 볼륨이다(그래프마다 처음 쓸 때 만든다). 볼륨
    // 라이트맵이 없는 볼륨 안개도 빈 볼륨을 읽는다.
    GraphTexture skyBlackLut{};
    GraphTexture skyEmptyVolume{};
    const auto useSkyEmptyVolume = [&]() noexcept -> Result<void> {
        if (skyEmptyVolume.IsNull()) {
            auto empty = AddSkyAtmosphereEmptyVolume(graph);
            if (!empty) {
                return Result<void>::Failure(empty.Error());
            }

            skyEmptyVolume = empty.Value();
        }

        return Result<void>::Success();
    };

    // GPU Scene 상수를 묶지 않는 CS(볼륨 안개, 반투명 조명 볼륨 주입)가 읽는 볼륨 라이트맵 행과
    // 텍스처 둘이다(30.7.3절 — 그래프마다 처음 쓸 때 만든다). 켜진 볼륨이 없으면 0인 행과 빈
    // 볼륨이다.
    GraphBufferView volumeLightmapConstants;
    GraphTexture volumeLightmapStack{};
    GraphTexture volumeLightmapAmbient{};
    const auto useVolumeLightmap = [&]() noexcept -> Result<void> {
        if (!volumeLightmapConstants.IsNull()) {
            return Result<void>::Success();
        }

        shader::ShaderFloat4 row[GpuSceneInstanceFloat4Count] = {};
        if (hasVolumeLightmap) {
            PackGpuSceneVolumeLightmapRow(volumeLightmaps->Grid(), volumeLightmaps->Layout(), row);
            volumeLightmapStack = buffers.volumeLightmap.GraphStack();
            volumeLightmapAmbient = buffers.volumeLightmap.GraphAmbient();
        } else {
            if (auto empty = useSkyEmptyVolume(); !empty) {
                return empty;
            }

            volumeLightmapStack = skyEmptyVolume;
            volumeLightmapAmbient = skyEmptyVolume;
        }

        auto constants = UploadFloat4Buffer(graph, row, "VolumeLightmapRow");
        if (!constants) {
            return Result<void>::Failure(constants.Error());
        }

        volumeLightmapConstants = constants.Value();
        return Result<void>::Success();
    };
    // sky light(30.2절 RS7a2): 장면 capture(다시 찍을 때만 — 대기 LUT를 먼저 만든다)와 셰이딩 자원·
    // 상수다.
    SkyLightGraphResources sky;
    SkyCaptureCloudShadowSource skyCloudShadow;
    skyCloudShadow.owner = cloudShadowOwner < views.Size() ? &views[cloudShadowOwner] : nullptr;
    skyCloudShadow.spaces = cloudShadowSpaces;
    skyCloudShadow.black = &cloudShadowBlack;
    for (uint32 light = 0; light < VolumetricCloudShadowMaxLights; ++light) {
        skyCloudShadow.maps[light] = ownerCloudShadows.maps[light];
    }

    skyCloudShadow.skyAo = ownerCloudShadows.skyAo;
    skyCloudShadow.skyAoSpace = &cloudSkyAoSpace;
    skyCloudShadow.importedTextures = &importedTextures;
    skyCloudShadow.sceneParameters = parameters;
    skyCloudShadow.shadowAtlas = sampledAtlas;
    // 화면의 표를 만들기 전에 도는 pass는 지난 프레임의 표를 읽는다(Docs/Design/VirtualShadows
    // 8.4절). 읽을 것이 없으면 빈 것이라 그림자가 없다.
    const auto previousVirtualShadows = [&]() noexcept {
        const VirtualShadowReads previous = virtualShadows_.PreviousReads();
        return previous.pages.IsNull() ? emptyVirtualShadows : previous;
    };
    skyCloudShadow.virtualShadows =
        renderer_->SkyLight().cloudVirtualShadow ? previousVirtualShadows() : emptyVirtualShadows;

    if (auto prepared = PrepareSkyLight(device, handles, graph, cache, scene, buffers, retired,
                                        skySceneLuts, skySceneLutsReady, skyCloudShadow, sky);
        !prepared) {
        return prepared;
    }

    // Radia 카드 캡처(37.5g절 — UE RenderLumenCardCapture 자리): 찍을 페이지마다 카드 카메라로 주인
    // 인스턴스를 임시 캡처 atlas에 그리고, surface cache atlas로 옮긴다.
    RadiaScene* const radiaScene = renderer_->Radia().FindScene(scene);
    RadiaSurfaceBinding radiaSurface;
    if (radiaScene != nullptr && !radiaScene->SurfaceCache().Captures().IsEmpty() &&
        radiaSurfaces_.FindBinding(scene, renderer_->FrameNumber(), radiaSurface)) {
        const Span<const RadiaCapture> radiaCaptures = radiaScene->SurfaceCache().Captures();
        RadiaCaptureDraws captureDraws(*allocator_);
        // Polyte를 그리는 화면이 있으면 카드도 Polyte로 찍는다(Docs/Design/Polyte 5.8.4절).
        const PolyteRowSource polyteRows(*renderScene, *gpuScene, renderer_->Meshes(),
                                         renderer_->Polyte());
        if (auto built = BuildRadiaCaptureDraws(
                *radiaScene, *renderScene, *gpuScene,
                AnyViewDrawsPolyte(views) ? &polyteRows : nullptr, *allocator_, captureDraws,
                RadiaMaxPolytePages,
                RadiaCaptureTerrain{&renderer_->Materials(), renderer_->TerrainCardLodBlock()});
            !built) {
            return built;
        }

        if (captureDraws.skipped != 0 && !radiaBatchLimitReported_) {
            radiaBatchLimitReported_ = true;
            Log::Warning(
                LogRenderer,
                "Radia card captures skipped {Count} instances over the instance index limit; "
                "those surfaces are missing from the surface cache (reported once)",
                captureDraws.skipped);
        }

        const uint32 captureSize =
            radiaScene->SurfaceCache().CapturePages() * RadiaPhysicalPageSize;
        RadiaCaptureTargets captureTargets;
        GraphPassAccesses captureAccesses(graph);
        static constexpr const char* CaptureNames[RadiaCaptureColorCount] = {
            "RadiaCaptureAlbedo", "RadiaCaptureNormal", "RadiaCaptureEmissive"};
        graphics::TextureDesc captureDesc;
        captureDesc.width = captureSize;
        captureDesc.height = captureSize;
        captureDesc.usage = graphics::TextureUsage::RenderTarget;
        for (uint32 index = 0; index < RadiaCaptureColorCount; ++index) {
            captureDesc.format = RadiaCaptureColorFormats[index];
            auto target = graph.CreateTexture(captureDesc, CaptureNames[index]);
            if (!target) {
                return Result<void>::Failure(target.Error());
            }

            captureTargets.colors[index] = target.Value();
            captureAccesses.RenderTarget(target.Value(), GraphLoadAction::Clear,
                                         graphics::ClearColor{0.0f, 0.0f, 0.0f, 0.0f});
        }

        captureDesc.format = sceneDepthFormat_;
        captureDesc.usage = graphics::TextureUsage::DepthStencil;
        auto captureDepth = graph.CreateTexture(captureDesc, "RadiaCaptureDepth");
        if (!captureDepth) {
            return Result<void>::Failure(captureDepth.Error());
        }

        captureTargets.depth = captureDepth.Value();
        GraphDepthTarget captureDepthTarget;
        captureDepthTarget.texture = captureTargets.depth;
        captureAccesses.DepthTarget(captureDepthTarget);

        MeshPassParameters* captureParameters = parameters;
        Array<DrawBatch> pageDraws(*allocator_);
        if (!captureDraws.indices.IsEmpty() && !views.IsEmpty()) {
            auto captureIndexRead =
                UploadUintBuffer(graph, captureDraws.indices.View(), "RadiaCaptureInstanceIndices");
            captureParameters = graph.AllocateParameters<MeshPassParameters>();
            if (!captureIndexRead || captureParameters == nullptr) {
                return Result<void>::Failure(!captureIndexRead ? captureIndexRead.Error()
                                                               : ErrorCode::OutOfMemory);
            }

            *captureParameters = *parameters;
            captureParameters->sceneResources.instanceIndices.view = captureIndexRead.Value();
            captureAccesses
                .BufferView(instanceDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(skinDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(terrainDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(particleDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(morphDeltasView, graphics::ResourceAccess::SrvGraphics)
                .BufferView(clothVerticesView, graphics::ResourceAccess::SrvGraphics)
                .BufferView(captureIndexRead.Value(), graphics::ResourceAccess::SrvGraphics);
        }

        const float cachedPreExposure = RadiaCachedPreExposureOf(renderer_->Radia().Settings());
        const uint32 sceneConstantSamples = viewConstantSamples;
        // 카드 View의 표본 수는 1이다.
        viewConstantSamples = 1;
        recordingRadiaCards = true;
        virtualTextureFeedback_.SelectView(radiaCardFeedbackView);
        usize pageBlockIndex = 0;
        // 페이지 하나의 View 상수를 만들고 그릴 자리를 정한다. views가 비었으면 부르지 않는다.
        struct CardPageTarget {
            ViewConstants constants;
            const SharedConstantBindings* bindings = nullptr;
            graphics::Viewport viewport;
            graphics::ScissorRect scissor;
        };
        const auto openCardPage = [&](const RadiaCapture& capture,
                                      CardPageTarget& out) noexcept -> Result<void> {
            auto pageBlock = RadiaViewConstantBlock(buffers, pageBlockIndex++);
            auto pageBindings = graph.Arena().TryNew<SharedConstantBindings>(*slots_);
            if (!pageBlock || !pageBindings) {
                return Result<void>::Failure(!pageBlock ? pageBlock.Error()
                                                        : ErrorCode::OutOfMemory);
            }

            MakeRadiaCardViewConstants(MakeRadiaCardView(radiaScene->Card(capture.card), capture),
                                       captureSize, cachedPreExposure, views[0].constants,
                                       out.constants);
            if (auto set = pageBlock.Value()->SetStruct(out.constants); !set) {
                return set;
            }

            if (auto committed = pageBlock.Value()->Commit(device); !committed) {
                return committed;
            }

            if (!pageBindings.Value()->Bind("View", pageBlock.Value()) ||
                !pageBindings.Value()->Bind("Scene", buffers.sceneConstants.Get())) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            out.bindings = pageBindings.Value();
            out.viewport = graphics::Viewport{static_cast<float>(capture.source.x),
                                              static_cast<float>(capture.source.y),
                                              static_cast<float>(capture.source.width),
                                              static_cast<float>(capture.source.height),
                                              0.0f,
                                              1.0f};
            out.scissor = graphics::ScissorRect{capture.source.x, capture.source.y,
                                                capture.source.width, capture.source.height};
            return Result<void>::Success();
        };
        Array<PolyteCardPage> polytePages(*allocator_);
        Array<uint32> polyteCards(*allocator_);
        for (const RadiaCaptureRow& row : captureDraws.rows) {
            const Span<const uint32> rowCaptures =
                captureDraws.captures.View().Slice(row.firstCapture, row.captureCount);
            if (row.polyte) {
                for (const uint32 index : rowCaptures) {
                    const RadiaCapture& capture = radiaCaptures[index];
                    CardPageTarget target;
                    if (auto opened = openCardPage(capture, target); !opened) {
                        return opened;
                    }

                    PolyteCardPage page;
                    page.gpuRow = row.gpuRow;
                    page.view = MakeRadiaCardCullView(radiaScene->Card(capture.card), capture,
                                                      target.constants);
                    page.tile.bins = captureDraws.bins.View().Slice(row.firstBin, row.binCount);
                    page.tile.bindings = target.bindings;
                    page.tile.viewport = target.viewport;
                    page.tile.scissor = target.scissor;
                    if (!polytePages.TryPushBack(page) || !polyteCards.TryPushBack(capture.card)) {
                        return Result<void>::Failure(ErrorCode::OutOfMemory);
                    }
                }

                continue;
            }

            radiaDrawsPending = row.pending || views.IsEmpty();
            Span<const DrawBatch> rowDraws;
            if (row.batchCount != 0 && !views.IsEmpty()) {
                auto recorded = recordMaterialDraws(
                    MeshPass::RadiaCardCapture,
                    captureDraws.batches.View().Slice(row.firstBatch, row.batchCount),
                    captureAccesses);
                if (!recorded) {
                    return Result<void>::Failure(recorded.Error());
                }

                rowDraws = recorded.Value();
            }

            for (const uint32 index : rowCaptures) {
                const RadiaCapture& capture = radiaCaptures[index];
                if (radiaDrawsPending) {
                    // 준비되면 그리도록 다음 프레임에 다시 찍는다(RDD45).
                    radiaScene->SurfaceCache().Invalidate(capture.card);
                }

                if (rowDraws.IsEmpty()) {
                    continue;
                }

                CardPageTarget target;
                if (auto opened = openCardPage(capture, target); !opened) {
                    return opened;
                }

                auto pageViewport = graph.Arena().TryNew<graphics::Viewport>(target.viewport);
                auto pageScissor = graph.Arena().TryNew<graphics::ScissorRect>(target.scissor);
                if (!pageViewport || !pageScissor) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }

                for (DrawBatch draw : rowDraws) {
                    draw.viewport = pageViewport.Value();
                    draw.scissor = pageScissor.Value();
                    draw.bindings = target.bindings;
                    if (auto pushed = pageDraws.TryPushBack(draw); !pushed) {
                        return pushed;
                    }
                }
            }
        }

        recordingRadiaCards = false;
        radiaDrawsPending = false;
        viewConstantSamples = sceneConstantSamples;
        auto allPageDraws = graph.Arena().TryNewArray<DrawBatch>(pageDraws.Size());
        auto captureFailures = graph.Arena().TryNew<PassFailures>();
        if (!allPageDraws || !captureFailures) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (usize index = 0; index < pageDraws.Size(); ++index) {
            allPageDraws.Value()[index] = pageDraws[index];
        }

        // 그리기마다 자기 상수를 묶는다.
        SharedConstantBindings captureBindings(*slots_);
        const MeshPassRecord captureRecord{
            Span<const DrawBatch>(allPageDraws.Value().Data(), pageDraws.Size()),
            captureBindings,
            shadowShaders_.slotMap,
            shadowShaders_.resourceMap.Get(),
            captureParameters,
            graphics::Viewport{0.0f, 0.0f, static_cast<float>(captureSize),
                               static_cast<float>(captureSize), 0.0f, 1.0f},
            graphics::ScissorRect{0, 0, captureSize, captureSize},
            captureFailures.Value(),
            "Radia card capture pass"};
        if (auto added = graph.AddPass(RadiaCardCapturePassName, GraphPassKind::Raster,
                                       GraphPassFlags::None, captureAccesses,
                                       [captureRecord](GraphPassContext& pass) noexcept {
                                           ExecuteMeshPass(pass, captureRecord);
                                       });
            !added) {
            return Result<void>::Failure(added.Error());
        }

        if (!polytePages.IsEmpty()) {
            GraphPassAccesses polyteAccesses(graph);
            declareMeshInputs(polyteAccesses);
            polyteAccesses
                .BufferView(instanceDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(skinDataView.Value(), graphics::ResourceAccess::SrvGraphics);
            PolyteListPassInputs polyteTargets;
            polyteTargets.colors =
                Span<const GraphTexture>(captureTargets.colors, RadiaCaptureColorCount);
            polyteTargets.depth = captureTargets.depth;
            polyteTargets.parameters = parameters;
            if (auto added = AddPolyteCards(sceneFrame, polytePages.View(), polyteTargets,
                                            polyteScene, polyteAccesses, importedTextures);
                !added) {
                renderer_->Polyte().MarkUnavailable(ErrorCodeName(added.Error()));
                // 다음 프레임에 대체 메시로 다시 찍는다(RDD45).
                for (const uint32 card : polyteCards) {
                    radiaScene->SurfaceCache().Invalidate(card);
                }
            }
        }

        virtualTextureFeedback_.SelectNone();
        // 옛 조명은 페이지를 옮기기 전에 읽고, 새 색으로 다시 합쳐 쓴다(37.5h절 4.1).
        if (auto moved = radiaLighting_.RecordMove(sceneFrame, radiaScene->SurfaceCache(), scene);
            !moved) {
            return moved;
        }

        if (auto updated = radiaSurfaces_.RecordUpdate(sceneFrame, *radiaScene,
                                                       renderer_->Radia().Settings().dilation,
                                                       captureTargets, scene);
            !updated) {
            return updated;
        }

        if (auto placed = radiaLighting_.RecordPlace(sceneFrame, radiaSurface, scene); !placed) {
            return placed;
        }
    }

    // VoxelConeTracing 재질 voxel화(36.4b절 VC4a): view마다 이번 프레임 갱신 brick을 세 축 × 16
    // slice로 그리고(view 0 View 블록 — 그림자 pass와 같다, slice마다 VoxelMaterial 블록과 타일
    // viewport) 모으기 CS가 재질 atlas에 쓴다. 재질 atlas가 있으면 그리기가 없어도 모으기는 돈다(새
    // atlas를 채운다 — 회색 albedo).
    usize voxelBlockIndex = 0;
    // 이 장면의 모든 view에서 쓴 후처리 머티리얼 상수 블록 수다(51.9.6절 PP6c).
    usize postMaterialBlockIndex = 0;
    for (UniquePtr<VoxelConeTracingViewState>& voxelEntry : buffers.voxelViews) {
        VoxelConeTracingViewState& voxelState = *voxelEntry;
        if (voxelState.updates.IsEmpty() || voxelState.frameAtlas.IsNull() ||
            voxelState.frameMaterial[0].IsNull() || views.IsEmpty()) {
            continue;
        }

        auto voxelViewBlock = ViewConstantBlock(buffers, 0);
        auto voxelFailures = graph.Arena().TryNew<PassFailures>();
        if (!voxelViewBlock || !voxelFailures) {
            return Result<void>::Failure(!voxelViewBlock ? voxelViewBlock.Error()
                                                         : voxelFailures.Error());
        }

        if (!viewZeroCommitted) {
            ViewConstants viewZero = views[0].constants;
            viewZero.msaaSampleCount = viewSampleCount(views[0]);
            viewZeroSamples = viewZero.msaaSampleCount;
            viewConstantSamples = viewZeroSamples;
            if (auto set = voxelViewBlock.Value()->SetStruct(viewZero); !set) {
                return set;
            }

            if (auto committed = voxelViewBlock.Value()->Commit(device); !committed) {
                return committed;
            }

            viewZeroCommitted = true;
        }

        Array<uint32> voxelIndices(*allocator_);
        Array<VoxelBatchInstance> voxelInstances(*allocator_);
        Array<InstanceBatch> voxelBatches(*allocator_);
        Array<uint32> voxelRanges(*allocator_);
        if (auto built =
                BuildVoxelMaterialBatches(*renderScene, *gpuScene, voxelState, voxelIndices,
                                          voxelInstances, voxelBatches, voxelRanges);
            !built) {
            return built;
        }

        const uint32 updateCount = static_cast<uint32>(voxelState.updates.Size());
        // 갱신 수는 프레임마다 다르다. 대상 높이를 2의 거듭제곱 개로 올려 텍스처를 다시 쓴다.
        const uint32 sliceWidth = VoxelSliceTileSize * VoxelBrickSize;
        const uint32 sliceHeight = VoxelSliceTileSize * VoxelSliceRowsPerUpdate *
                                   math::Min(RoundUpToPowerOfTwo(updateCount),
                                             device.Caps().limits.textureSize2D /
                                                 (VoxelSliceTileSize * VoxelSliceRowsPerUpdate));
        GraphTexture slices[VoxelMaterialAtlasCount];
        static constexpr const char* SliceNames[VoxelMaterialAtlasCount] = {
            "VoxelSliceBaseColor", "VoxelSliceNormal", "VoxelSliceEmissive"};
        GraphPassAccesses sliceAccesses(graph);
        for (uint32 index = 0; index < VoxelMaterialAtlasCount; ++index) {
            graphics::TextureDesc sliceDesc;
            sliceDesc.width = sliceWidth;
            sliceDesc.height = sliceHeight;
            sliceDesc.format = VoxelSliceFormat;
            sliceDesc.usage = graphics::TextureUsage::RenderTarget;
            auto slice = graph.CreateTexture(sliceDesc, SliceNames[index]);
            if (!slice) {
                return Result<void>::Failure(slice.Error());
            }

            slices[index] = slice.Value();
            sliceAccesses.RenderTarget(slices[index], GraphLoadAction::Clear,
                                       graphics::ClearColor{0.0f, 0.0f, 0.0f, 0.0f});
        }

        MeshPassParameters* voxelParameters = parameters;
        Array<DrawBatch> sliceDraws(*allocator_);
        VoxelSlicePlan slicePlan(*allocator_);
        Array<const DrawBatch*> batchDraws(*allocator_);
        if (!voxelBatches.IsEmpty()) {
            // 지형 묶음만 있으면 instance 목록이 비지만 모든 메시 pass 셰이더가 이 view를 묶는다.
            // 빈 버퍼는 만들 수 없어 읽지 않는 원소 하나를 둔다.
            if (voxelIndices.IsEmpty()) {
                if (auto pushed = voxelIndices.TryPushBack(0u); !pushed) {
                    return pushed;
                }
            }

            // R32Uint 읽기 view(InstanceIndices와 같은 형식)다.
            auto voxelIndexRead =
                UploadUintBuffer(graph, voxelIndices.View(), "VoxelInstanceIndices");
            voxelParameters = graph.AllocateParameters<MeshPassParameters>();
            if (!voxelIndexRead || voxelParameters == nullptr) {
                return Result<void>::Failure(!voxelIndexRead ? voxelIndexRead.Error()
                                                             : ErrorCode::OutOfMemory);
            }

            *voxelParameters = *parameters;
            voxelParameters->sceneResources.instanceIndices.view = voxelIndexRead.Value();
            sliceAccesses
                .BufferView(instanceDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(skinDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(terrainDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(particleDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(morphDeltasView, graphics::ResourceAccess::SrvGraphics)
                .BufferView(clothVerticesView, graphics::ResourceAccess::SrvGraphics)
                .BufferView(voxelIndexRead.Value(), graphics::ResourceAccess::SrvGraphics);
            for (uint32 update = 0; update < updateCount; ++update) {
                const uint32 begin = voxelRanges[update * 3];
                const uint32 terrainBegin = voxelRanges[update * 3 + 1];
                const uint32 end = voxelRanges[update * 3 + 2];
                if (begin == end) {
                    continue;
                }

                auto updateDraws = recordMaterialDraws(
                    MeshPass::VoxelMaterial, voxelBatches.View().Slice(begin, terrainBegin - begin),
                    sliceAccesses);
                // 지형 묶음은 인스턴스 자리가 없어 따로 기록한다(slice마다 그대로 그린다).
                auto terrainDraws = recordMaterialDraws(
                    MeshPass::VoxelMaterial,
                    voxelBatches.View().Slice(terrainBegin, end - terrainBegin), sliceAccesses);
                if (!updateDraws || !terrainDraws) {
                    return Result<void>::Failure(!updateDraws ? updateDraws.Error()
                                                              : terrainDraws.Error());
                }

                // 겹치는 삼각형 묶음만 slice마다 고른다(36.7.2절 VC8b).
                const VoxelPageUpdate& page = voxelState.updates[update];
                const Span<const InstanceBatch> updateBatches =
                    voxelBatches.View().Slice(begin, terrainBegin - begin);
                if (auto planned =
                        BuildVoxelSlicePlan(*renderScene, renderer_->Meshes(), voxelState.settings,
                                            page, updateBatches, voxelInstances.View(), slicePlan);
                    !planned) {
                    return planned;
                }

                auto sliceRanges =
                    graph.Arena().TryNewArray<RenderMeshSection>(slicePlan.ranges.Size());
                if (!sliceRanges) {
                    return Result<void>::Failure(sliceRanges.Error());
                }

                for (usize range = 0; range < slicePlan.ranges.Size(); ++range) {
                    sliceRanges.Value()[range] = slicePlan.ranges[range];
                }

                // 그릴 수 없는 묶음은 updateDraws에 없다. 둘은 같은 순서이고 인스턴스 자리로 짝을
                // 찾는다.
                batchDraws.Clear();
                usize nextDraw = 0;
                for (const InstanceBatch& batch : updateBatches) {
                    const bool drawn = nextDraw < updateDraws.Value().Size() &&
                                       updateDraws.Value()[nextDraw].instanceOffset == batch.offset;
                    if (auto pushed = batchDraws.TryPushBack(drawn ? &updateDraws.Value()[nextDraw]
                                                                   : nullptr);
                        !pushed) {
                        return pushed;
                    }

                    nextDraw += drawn ? 1u : 0u;
                }

                for (uint32 axis = 0; axis < VoxelMaterialAxisCount; ++axis) {
                    for (uint32 slice = 0; slice < VoxelBrickSize; ++slice) {
                        bool drawsTile = terrainDraws.Value().Size() != 0;
                        for (const VoxelSliceDraw& draw : slicePlan.Tile(axis, slice)) {
                            drawsTile = drawsTile || batchDraws[draw.batch] != nullptr;
                        }

                        if (!drawsTile) {
                            continue;
                        }

                        auto block = VoxelMaterialConstantBlock(buffers, voxelBlockIndex++);
                        auto tileBindings = graph.Arena().TryNew<SharedConstantBindings>(*slots_);
                        const int32 tileX = static_cast<int32>(slice * VoxelSliceTileSize);
                        const int32 tileY = static_cast<int32>(
                            (update * VoxelSliceRowsPerUpdate + axis) * VoxelSliceTileSize);
                        auto tileViewport = graph.Arena().TryNew<graphics::Viewport>(
                            graphics::Viewport{static_cast<float>(tileX), static_cast<float>(tileY),
                                               static_cast<float>(VoxelSliceTileSize),
                                               static_cast<float>(VoxelSliceTileSize), 0.0f, 1.0f});
                        auto tileScissor =
                            graph.Arena().TryNew<graphics::ScissorRect>(graphics::ScissorRect{
                                static_cast<uint32>(tileX), static_cast<uint32>(tileY),
                                VoxelSliceTileSize, VoxelSliceTileSize});
                        if (!block || !tileBindings || !tileViewport || !tileScissor) {
                            return Result<void>::Failure(!block ? block.Error()
                                                                : ErrorCode::OutOfMemory);
                        }

                        VoxelMaterialConstants sliceConstants;
                        sliceConstants.voxelTranslatedWorldToClip =
                            ToShaderMatrix(VoxelSliceTranslatedWorldToClip(
                                voxelState.settings, page.level, page.page, axis, slice,
                                views[0].view.cameraLocation));
                        if (auto set = block.Value()->SetStruct(sliceConstants); !set) {
                            return set;
                        }

                        if (auto committed = block.Value()->Commit(device); !committed) {
                            return committed;
                        }

                        SharedConstantBindings& tile = *tileBindings.Value();
                        if (!tile.Bind("View", voxelViewBlock.Value()) ||
                            !tile.Bind("Scene", buffers.sceneConstants.Get()) ||
                            !tile.Bind("VoxelMaterial", block.Value())) {
                            return Result<void>::Failure(ErrorCode::InvalidArgument);
                        }

                        const auto addTileDraw = [&](DrawBatch draw) noexcept {
                            draw.viewport = tileViewport.Value();
                            draw.scissor = tileScissor.Value();
                            draw.bindings = tileBindings.Value();
                            return sliceDraws.TryPushBack(draw);
                        };
                        for (const VoxelSliceDraw& planned : slicePlan.Tile(axis, slice)) {
                            if (batchDraws[planned.batch] == nullptr) {
                                continue;
                            }

                            DrawBatch draw = *batchDraws[planned.batch];
                            draw.instanceOffset += planned.instance;
                            draw.instanceCount = planned.instanceCount;
                            draw.sections = sliceRanges.Value().Data() + planned.firstRange;
                            draw.sectionCount = planned.rangeCount;
                            if (auto pushed = addTileDraw(draw); !pushed) {
                                return pushed;
                            }
                        }

                        for (const DrawBatch& draw : terrainDraws.Value()) {
                            if (auto pushed = addTileDraw(draw); !pushed) {
                                return pushed;
                            }
                        }
                    }
                }
            }
        }

        auto combinedSlices = graph.Arena().TryNewArray<DrawBatch>(sliceDraws.Size());
        if (!combinedSlices) {
            return Result<void>::Failure(combinedSlices.Error());
        }

        for (usize index = 0; index < sliceDraws.Size(); ++index) {
            combinedSlices.Value()[index] = sliceDraws[index];
        }

        SharedConstantBindings slicePassBindings(*slots_);
        const MeshPassRecord sliceRecord{
            Span<const DrawBatch>(combinedSlices.Value().Data(), sliceDraws.Size()),
            slicePassBindings,
            shadowShaders_.slotMap,
            shadowShaders_.resourceMap.Get(),
            voxelParameters,
            graphics::Viewport{0.0f, 0.0f, static_cast<float>(sliceWidth),
                               static_cast<float>(sliceHeight), 0.0f, 1.0f},
            graphics::ScissorRect{0, 0, sliceWidth, sliceHeight},
            voxelFailures.Value(),
            "voxel material pass"};
        if (auto added = graph.AddPass(VoxelMaterialPassName, GraphPassKind::Raster,
                                       GraphPassFlags::None, sliceAccesses,
                                       [sliceRecord](GraphPassContext& pass) noexcept {
                                           ExecuteMeshPass(pass, sliceRecord);
                                       });
            !added) {
            return Result<void>::Failure(added.Error());
        }

        Array<IntVec3> voxelOrigins(*allocator_);
        for (const VoxelPageUpdate& page : voxelState.updates) {
            if (auto pushed =
                    voxelOrigins.TryPushBack(VoxelBrickOrigin(voxelState.settings, page.brick));
                !pushed) {
                return pushed;
            }
        }

        if (auto gathered = AddVoxelGatherMaterialPass(
                graph, cache, *shaders_, voxelGather_, slices, voxelState.frameAtlas,
                voxelState.frameMaterial, voxelOrigins.View(), &voxelGatherBindFailures_);
            !gathered) {
            return gathered;
        }
    }

    // 재질 모으기 뒤에 복셀 직접광을 주입한다. 단일 반사는 변경된 단계만 갱신한다.
    if (voxelInjectOpen_) {
        for (UniquePtr<VoxelConeTracingViewState>& voxelEntry : buffers.voxelViews) {
            VoxelConeTracingViewState& voxelState = *voxelEntry;
            if (voxelState.frameAtlas.IsNull() || voxelState.framePageTable.IsNull() ||
                voxelState.frameMaterial[0].IsNull()) {
                continue;
            }

            if (auto injected = AddVoxelInjection(graph, cache, *renderScene, voxelState,
                                                  sampledAtlas, retired);
                !injected) {
                return injected;
            }
        }
    }

    // 6방향 축소(36.6d절 BW5d): 주입이 돌았거나 창이 움직였으면 다시 축소하고, 아니면 이어 쓴다.
    for (UniquePtr<VoxelConeTracingViewState>& voxelEntry : buffers.voxelViews) {
        if (auto reduced = AddVoxelDirectional(graph, cache, *voxelEntry, retired); !reduced) {
            return reduced;
        }
    }

    // 광원 함수 atlas slot(32.14.7절 RS9e4 — 광원 profile atlas slice, 셰이딩 전)이다. UE처럼 첫
    // view(view 0) 상수로 그린다(그림자 pass가 이미 채웠으면 그 블록을 쓴다).
    if (!renderer_->LightFunctionSlots().IsEmpty() && !views.IsEmpty()) {
        auto lightFunctionViewBlock = ViewConstantBlock(buffers, 0);
        if (!lightFunctionViewBlock) {
            return Result<void>::Failure(lightFunctionViewBlock.Error());
        }

        if (!viewZeroCommitted) {
            ViewConstants viewZero = views[0].constants;
            viewZero.msaaSampleCount = viewSampleCount(views[0]);
            viewZeroSamples = viewZero.msaaSampleCount;
            viewConstantSamples = viewZeroSamples;
            if (auto set = lightFunctionViewBlock.Value()->SetStruct(viewZero); !set) {
                return set;
            }

            if (auto committed = lightFunctionViewBlock.Value()->Commit(device); !committed) {
                return committed;
            }

            viewZeroCommitted = true;
        }

        SharedConstantBindings lightFunctionBindings(*slots_);
        if (!lightFunctionBindings.Bind("View", lightFunctionViewBlock.Value()) ||
            !lightFunctionBindings.Bind("Scene", buffers.sceneConstants.Get())) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto added = AddLightFunctionAtlasPasses(
                device, handles, graph, cache, importedTextures, parameters, lightFunctionBindings,
                buffers.lightProfileAtlasRenderTarget, sky.lightProfileAtlas);
            !added) {
            return added;
        }
    }

    // subsurface profile atlas(32.6.10절 RS9b1b2b — 직접광 pass가 읽는다, 32.6.13절 RS9b2a)다.
    GraphTexture subsurfaceAtlas{};
    if (auto prepared = PrepareSubsurfaceProfileAtlas(device, handles, graph, buffers, retired,
                                                      subsurfaceAtlas);
        !prepared) {
        return prepared;
    }

    // toon profile atlas(ToonShading 5절)다.
    GraphTexture toonProfileAtlas{};
    if (auto prepared =
            PrepareToonProfileAtlas(handles, graph, cache, buffers, retired, toonProfileAtlas);
        !prepared) {
        return prepared;
    }

    // specular profile atlas(LayeredSurface 12.3절)다.
    GraphTexture specularProfileAtlas{};
    if (auto prepared = PrepareSpecularProfileAtlas(handles, graph, cache, buffers, retired,
                                                    specularProfileAtlas);
        !prepared) {
        return prepared;
    }

    // rect light source texture atlas(32.14.5절 RS9e2c — 직접광 pass가 읽는다)다.
    GraphTexture rectLightAtlas{};
    if (auto prepared =
            PrepareRectLightAtlas(device, handles, graph, cache, buffers, retired, rectLightAtlas);
        !prepared) {
        return prepared;
    }

    // 반사 capture cube array(30.3절 RS7b2)다.
    ReflectionArrayFrame captureArray;
    if (auto prepared = PrepareReflectionCaptureArray(handles, graph, buffers, captureArray);
        !prepared) {
        return prepared;
    }

    // 배열을 키웠으면 이번 프레임에 쓰는 job이 있든 없든 옛 층을 먼저 옮긴다(셰이딩이 새 배열을
    // 읽는다 — 30.3절 RS7b5c 리뷰 반영, 복사는 공유 상수를 읽지 않는다).
    if (auto copied =
            CopyReflectionCaptureArray(graph, cache, SharedConstantBindings(*slots_), captureArray);
        !copied) {
        return copied;
    }

    // 지정 cube capture(30.3절 RS7b5c)는 face view 없이 원본을 slot에 쓴다(같은 프레임 셰이딩 전).
    if (auto specified =
            AddSpecifiedReflectionCaptures(device, handles, graph, cache, scene, captureArray);
        !specified) {
        return specified;
    }

    // 반사 capture face view(views 끝)를 먼저 그린다 — 이번 프레임에 찍은 capture를 같은 프레임
    // packet view가 읽는다(30.3절 찍는 시점). 상수 블록 번호는 views 번호 그대로다.
    usize captureViews = 0;
    for (const RenderViewResult& entry : views) {
        captureViews += entry.reflectionCapture ? 1u : 0u;
    }

    const usize packetViews = views.Size() - captureViews;
    GraphTexture captureScratch{};
    GraphTexture blackCaptureArray{};
    // 화면 AO 공용 텍스처(30.4절 RS7c1 — 처음 쓰는 view가 그래프에 만든다): 1×1 흰(꺼진 view의 화면
    // AO·쓰지 않는 자원 자리)과 무작위 기저다.
    GraphTexture aoWhite{};
    // 화면 확산 irradiance 자리의 1×1 검은 텍스처(36.4b절 VC4c — 그래프마다 한 번)다.
    GraphTexture irradianceBlack{};
    // 간접광 볼륨(37.5p절)이 없는 view의 반투명과 볼륨 안개가 묶는 빈 배치(그래프마다 한 번)다.
    RadiaTranslucencyBinding radiaTranslucencyEmpty{};
    GraphTexture aoRandom{};
    // DBuffer decal이 없는 Forward+ view의 DBuffer 기본 셋(30.5절 RS7d3 — 처음 쓰는 view가
    // 만든다)이다.
    GraphTexture dbufferDefaults[3] = {};
    // GBuffer D가 없는 Deferred view의 조명 pass 입력(1×1 0 — 32.3절 RS9a1, 처음 쓰는 view가
    // 만든다)이다.
    GraphTexture gbufferDEmpty{};
    // SSR이 없는 Deferred view의 반사 합성 입력(1×1 0 — 34.2절 RS10b, 처음 쓰는 view가 만든다)이다.
    GraphTexture ssrEmpty{};
    // scene 공급의 1×1 검정 색 복사 자리(28.7절 RS5f — 정점 Scene만 읽는 투명 pass와 굴절 누적
    // pass, 처음 쓰는 view가 만든다)다.
    GraphTexture sceneColorCopyBlack{};
    const auto sceneColorCopyBlackOf = [&graph, &sceneColorCopyBlack]() noexcept -> Result<void> {
        if (!sceneColorCopyBlack.IsNull()) {
            return Result<void>::Success();
        }

        auto black = CreateSceneColorCopyBlackTexture(graph);
        if (!black) {
            return Result<void>::Failure(black.Error());
        }

        sceneColorCopyBlack = black.Value();
        return Result<void>::Success();
    };
    // custom depth가 없는 자리의 스텐실(1×1, 0 — 51.9.5절 PP6b, 처음 쓰는 view가 만든다)이다.
    GraphTextureView emptyCustomStencil{};
    // 반투명 위 구름(44.5f절 VC6h2)의 구름 없는 버퍼 둘(처음 쓰는 view가 만든다)이다.
    VolumetricCloudTraceTargets cloudOnTranslucentDummy{};
    const auto cloudOnTranslucentDummyOf = [&graph,
                                            &cloudOnTranslucentDummy]() noexcept -> Result<void> {
        if (!cloudOnTranslucentDummy.color.IsNull()) {
            return Result<void>::Success();
        }

        auto dummy = CreateVolumetricCloudOnTranslucentDummy(graph);
        if (!dummy) {
            return Result<void>::Failure(dummy.Error());
        }

        cloudOnTranslucentDummy = dummy.Value();
        return Result<void>::Success();
    };
    // 이번 장면의 picking 요청(49.4절 SP-RN2a)마다 결과를 만들었는가다(못 만든 요청은 view 루프
    // 뒤 헤더만 있는 결과다 — 요청마다 결과 하나). GPU Scene 행 → 인스턴스 id 버퍼는 처음 쓰는
    // view가 올린다.
    const Span<const EditorPickPlan> editorPicks = renderer_->EditorPicks();
    Array<uint8> editorPickDone(*allocator_);
    if (auto sized = editorPickDone.TryResize(editorPicks.Size()); !sized) {
        return sized;
    }

    GraphBufferView editorPickIds{};
    const auto addEditorPickResult =
        [&](const EditorPickPassInputs& inputs) noexcept -> Result<void> {
        // 결과 텍스처 높이가 장치 2D 상한을 넘는 요청(GPU Scene 행이 아주 많은 장면의 넓은
        // 사각형)은 헤더만 쓴 거부 결과다(49.4절 — 장면 실패가 아니라 요청 하나의 거부).
        EditorPickPlan rejected;
        EditorPickPassInputs effective = inputs;
        const uint32 maxHeight = device.Caps().limits.textureSize2D;
        if (inputs.plan != nullptr && maxHeight != 0 &&
            EditorPickResultHeight(
                EditorPickCapacity(*inputs.plan, inputs.gpuRows, inputs.elementIds)) > maxHeight) {
            if (!editorPickCapacityReported_) {
                editorPickCapacityReported_ = true;
                Log::Warning(LogRenderer,
                             "Editor pick request {Request} needs a result texture taller than "
                             "the device limit {Limit}; it gets a rejected result",
                             inputs.plan->request.request, static_cast<uint64>(maxHeight));
            }

            rejected = *inputs.plan;
            rejected.status = EditorPickStatus::Rejected;
            effective = EditorPickPassInputs{};
            effective.plan = &rejected;
            effective.frame = inputs.frame;
        }

        auto result = AddEditorPickPasses(graph, cache, *shaders_, editorPick_, effective);
        if (!result) {
            return Result<void>::Failure(result.Error());
        }

        auto exported = graph.ExportTexture(result.Value());
        if (!exported) {
            return Result<void>::Failure(exported.Error());
        }

        if (auto pushed = editorPickResults_.TryPushBack(
                EditorPickExport{exported.Value(), inputs.plan->request.request});
            !pushed) {
            (void)retired.TryPushBack(exported.Value());
            return pushed;
        }

        return Result<void>::Success();
    };
    const auto reportEditorPickMissing = [this]() noexcept {
        if (!editorPickMissingReported_) {
            editorPickMissingReported_ = true;
            Log::Error(LogRenderer, "The engine shader set has no EditorPick compute shaders (an "
                                    "old cook); editor pick requests get no result");
        }
    };
    // voxel 격자 GPU 자원(47.5f절 HV7b1)은 장면 렌더마다 하나다(격자 맵을 처음 그리는 view가
    // 만든다).
    HeterogeneousVolumeVoxelGridResources heterogeneousVolumeGrid;
    // 반투명 조명 볼륨 설정(52.5절 TLV1 — RendererDesc 값, 렌더 lane은 CVar를 읽지 않는다)이다.
    const TranslucencyLightingVolumeSettings& translucencyVolumeSettings =
        renderer_->GetTranslucencyLightingVolumeSettings();
    const usize lightGridFeedbackView =
        SelectLightGridFeedbackView(views, buffers.lightGridFeedback.turn++);
    const GraphTexture screenShadowAtlas = shadowAtlas;
    const GraphTexture screenSampledAtlas = sampledAtlas;
    for (usize order = 0; order < views.Size(); ++order) {
        const usize viewIndex = order < captureViews ? packetViews + order : order - captureViews;
        const RenderViewResult& view = views[viewIndex];
        virtualTextureFeedback_.SelectView(viewIndex);
        // capture view는 자기 그림자 묶음의 atlas를 바로 앞에서 그린다(53.3절 RS-T19). 화면 view는
        // capture view 뒤에 오므로 묶음 0의 atlas로 되돌린다.
        if (view.shadowGroup != 0) {
            recordingCaptureView = false;
            if (auto drawn = addShadowGroup(view.shadowGroup); !drawn) {
                return drawn;
            }
        } else {
            shadowAtlas = screenShadowAtlas;
            sampledAtlas = screenSampledAtlas;
        }

        viewVirtualShadows = emptyVirtualShadows;
        viewVirtualShadowRecords = GraphBuffer{};
        recordingCaptureView = view.reflectionCapture;
        if (view.reflectionCapture && view.captureFace == 0) {
            captureDrawsPending = false;
        }

        // 머티리얼 Wait로 뺀 지형이 있으면 capture를 다시 찍는다(45.2.10절 TNR1b3b2).
        if (recordingCaptureView && view.terrainWaiting > 0) {
            captureDrawsPending = true;
        }

        // 셰이딩이 읽는 반사 capture 배열(30.3절 RS7b3)이다: capture face view·capture 없는 장면은
        // 1층 검은 배열(셰이더는 capture 수 0이면 읽지 않는다 — 이번 프레임에 쓰는 배열과 묶이지
        // 않게).
        GraphTexture reflectionArray = captureArray.array;
        if (view.reflectionCapture || reflectionArray.IsNull()) {
            if (blackCaptureArray.IsNull()) {
                auto black = CreateReflectionCaptureBlackArray(graph);
                if (!black) {
                    return Result<void>::Failure(black.Error());
                }

                blackCaptureArray = black.Value();
            }

            reflectionArray = blackCaptureArray;
        }

        auto viewBlock = ViewConstantBlock(buffers, viewIndex);
        if (!viewBlock) {
            return Result<void>::Failure(viewBlock.Error());
        }

        if (viewIndex == 0 && viewZeroCommitted) {
            viewConstantSamples = viewZeroSamples;
        } else if (viewIndex == cloudShadowOwner && ownerViewCommitted) {
            // 구름 그림자 맵 주인 view(44.5d절 VC4b5b)의 블록은 sky light 준비 앞에서 채웠다.
            viewConstantSamples = viewSampleCount(view);
        } else {
            ViewConstants constants = view.constants;
            constants.msaaSampleCount = viewSampleCount(view);
            viewConstantSamples = constants.msaaSampleCount;
            if (auto set = viewBlock.Value()->SetStruct(constants); !set) {
                return set;
            }

            if (auto committed = viewBlock.Value()->Commit(device); !committed) {
                return committed;
            }
        }

        auto skyLightBlock = ViewSkyLightConstantBlock(device, buffers, view, sky);
        if (!skyLightBlock) {
            return Result<void>::Failure(skyLightBlock.Error());
        }

        SharedConstantBindings bindings(*slots_);
        if (!bindings.Bind("View", viewBlock.Value()) ||
            !bindings.Bind("Scene", buffers.sceneConstants.Get()) ||
            !bindings.Bind("SkyLight", skyLightBlock.Value())) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // SkyAtmosphere 상수(28.5절 RS5d2)는 모든 view에 묶는다. 대기가 없으면 0이다.
        // 하늘·안개·구름 pass와 하늘 값을 읽는 머티리얼 pass(53.6절)가 쓴다.
        auto skyBlock = SkyAtmosphereConstantBlock(buffers, viewIndex);
        if (!skyBlock) {
            return Result<void>::Failure(skyBlock.Error());
        }

        if (auto set = skyBlock.Value()->SetStruct(view.skyAtmosphereConstants); !set) {
            return set;
        }

        if (auto committed = skyBlock.Value()->Commit(device); !committed) {
            return committed;
        }

        if (!bindings.Bind("SkyAtmosphere", skyBlock.Value())) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // 이 view의 이전 TAA history(34.2절 RS10b — SSR이 먼저 import하면 후처리 TAA가 같은 그래프
        // 텍스처를 쓴다)다.
        GraphTexture importedTemporalHistory{};
        // SSR 시간 필터가 import한 직전 노출과 그 handle이다(34.2절 RS10c — 후처리가 같은 handle을
        // 다시 import하지 않고 이 그래프 텍스처를 쓴다).
        GraphTexture importedExposure{};
        RenderHandle importedExposureHandle{};

        // view 렌더 경로(25.4절 RS2b): Project 라이브러리가 그 경로를 쿠킹했고(Deferred는 엔진
        // 집합의 조명 pass도) 있어야 머티리얼 pass를 그린다. 아니면 그 view는 머티리얼 pass
        // 없이(sceneColor 없음) 렌더러마다 경로별 Error 한 번이다(조용히 다른 경로로 바꾸지
        // 않는다).
        // 보기 모드 view(Wireframe — 42.5c절 RN6c, Lightmap Density — Ignis 14.19.3절,
        // Stationary Light Overlap — 14.19.4절)는 렌더 경로와 무관하게 pass 하나로 장면 색을
        // 만든다(GBuffer·조명·decal 없음 — UE도 따로 지운 대상에 그 pass만 그린다). prepass는
        // Stationary Light Overlap만 그린다.
        const bool viewModePassView = view.view.IsViewModePass();
        const bool deferred = !viewModePassView && view.view.renderPath == RenderPath::Deferred;
        const ViewMaterialSupport support = viewMaterialSupport(view);
        const bool pathCooked = support.pathCooked;
        if (deferred && materials && !layeredGBufferResolve_.IsOpen() &&
            !layeredGBufferResolveMissingReported_ && device.Caps().features.pixelStores &&
            (project_->Library().Facts().renderPaths & shader::ShaderRenderPathDeferredLayered) !=
                0) {
            Log::Error(LogRenderer,
                       "The project shaders have the DeferredLayered render path, but the engine "
                       "shader set has no {Type} shader (recook the engine shaders with that "
                       "path); Deferred views cannot use the layered surface storage",
                       LayeredGBufferResolvePixelType.name);
            layeredGBufferResolveMissingReported_ = true;
        }

        if (materials && !pathCooked && !renderPathMissingReported_[deferred ? 1 : 0]) {
            Log::Error(LogRenderer,
                       "A view uses the {Path} render path, but the cooked shaders do not include "
                       "it (cook settings renderPaths); its material passes are not drawn",
                       deferred ? StringView("Deferred") : StringView("ForwardPlus"));
            if (deferred && support.storage == DeferredStorage::None &&
                (project_->Library().Facts().renderPaths &
                 shader::ShaderRenderPathDeferredLayered) != 0) {
                Log::Error(LogRenderer,
                           "The cooked shaders have only the DeferredLayered render path, which "
                           "needs storage image writes in pixel shaders; this device does not "
                           "have them (cook the Deferred render path for it)");
            }

            renderPathMissingReported_[deferred ? 1 : 0] = true;
        }

        // Deferred 조명은 SceneColor 가산 블렌드가 필요하다(25.4절 — 형식 능력 Blendable, GLES는 ES
        // 3.2 core가 RGBA16F 블렌드를 준다). 없으면 그 장치에서 Deferred view는 머티리얼 pass 없이
        // 렌더러마다 Error 한 번이다(Unsupported — 장면 전체를 실패시키지 않는다).
        const bool deferredSupported = support.deferredSupported;
        if (pathCooked && !deferredSupported && !deferredBlendMissingReported_) {
            Log::Error(LogRenderer,
                       "A view uses the Deferred render path, but this device cannot blend the "
                       "scene color format; its material passes are not drawn (Unsupported)");
            deferredBlendMissingReported_ = true;
        }

        const bool drawMaterials = materials && pathCooked && deferredSupported;
        const DeferredStorage deferredStorage =
            deferred && drawMaterials ? support.storage : DeferredStorage::None;
        layeredView = deferredStorage == DeferredStorage::LayeredSurface;
        const DecalPath decalPath = DecalPathOf(view.view.renderPath, layeredView);
        const bool dbufferView = decalPath == DecalPath::DBuffer;
        // 구름 그림자 맵(44.5d절 VC4 — UE InitVolumetricCloudsForViews: 불투명 조명·볼륨 안개·하늘
        // LUT 앞)이다. 결과는 VC4b가 쓴다. 맵 공간 주인 view는 sky light 준비 앞에서 만들었다
        // (VC4b5b). 반사·sky capture view(44.5f절 VC6c2)는 그 job의 첫 face view가 만든 맵을
        // 읽는다.
        VolumetricCloudShadowOutputs cloudShadows;
        // 이 view가 읽는 맵 공간이다.
        const VolumetricCloudShadowMap* viewCloudShadowSpaces = cloudShadowSpaces;
        const VolumetricCloudShadowMap* viewCloudSkyAoSpace = &cloudSkyAoSpace;
        if (viewIndex == cloudShadowOwner) {
            cloudShadows = ownerCloudShadows;
        } else if (cloudShadowMapsDrawn(view)) {
            auto made = AddVolumetricCloudShadowPasses(
                device, handles, graph, cache, importedTextures, *parameters, bindings, buffers,
                retired, view, viewIndex, cloudShadowSpaces, cloudShadowPresent,
                cloudSkyAoPresent ? &cloudSkyAoSpace : nullptr);
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            cloudShadows = made.Value();
        } else if (cloudCaptureMapsDrawn(view)) {
            const uint64 captureJob =
                view.skyLightCapture ? SkyLightCaptureCloudJob : uint64{view.captureJob};
            if (captureJob != cloudCaptureJob) {
                // job의 첫 face view 카메라가 맵 공간 기준이다(UE는 face마다 렌더러가 돌지만 맵
                // 공간은 카메라 위치·광원으로 정해져 face마다 같다).
                cloudCaptureJob = captureJob;
                cloudCaptureSkyAoPresent = view.volumetricCloudSkyAo;
                if (cloudCaptureSkyAoPresent) {
                    cloudCaptureSkyAoSpace = VolumetricCloudSkyAoMapOf(
                        view.volumetricCloudLayer, view.volumetricCloudSkyAoLight,
                        view.volumetricCloudSettings, view.view.cameraLocation);
                }

                // capture view는 ViewState가 없어 1/2 추적 오프셋이 늘 0이다(UE :1794–1800
                // Status 0 — 44.5f절 VC6c2 리뷰 반영, 개정 453).
                for (uint32 light = 0; light < VolumetricCloudShadowMaxLights; ++light) {
                    cloudCapturePresent[light] = view.volumetricCloudShadowWanted[light];
                    if (cloudCapturePresent[light]) {
                        cloudCaptureSpaces[light] = VolumetricCloudShadowMapOf(
                            view.volumetricCloudLayer, view.volumetricCloudShadowLights[light],
                            view.volumetricCloudSettings, view.view.cameraLocation,
                            VolumetricCloudCaptureShadowFrameIndex);
                    }
                }

                auto made = AddVolumetricCloudShadowPasses(
                    device, handles, graph, cache, importedTextures, *parameters, bindings, buffers,
                    retired, view, viewIndex, cloudCaptureSpaces, cloudCapturePresent,
                    cloudCaptureSkyAoPresent ? &cloudCaptureSkyAoSpace : nullptr);
                if (!made) {
                    return Result<void>::Failure(made.Error());
                }

                cloudCaptureShadows = made.Value();
            }

            cloudShadows = cloudCaptureShadows;
            viewCloudShadowSpaces = cloudCaptureSpaces;
            viewCloudSkyAoSpace = &cloudCaptureSkyAoSpace;
        }

        // 맵을 읽는 쪽 상수(공유 slot CloudShadowSampling — 44.5d절 VC4b)를 모든 view에 묶는다.
        // 맵이 없는 광원은 단위 행렬·(1, 0, 0, 0)이다.
        const VolumetricCloudShadowMap* cloudShadowMapSpaces[VolumetricCloudShadowMaxLights] = {};
        for (uint32 light = 0; light < VolumetricCloudShadowMaxLights; ++light) {
            if (!cloudShadows.maps[light].IsNull()) {
                cloudShadowMapSpaces[light] = &viewCloudShadowSpaces[light];
            }
        }

        // 맵을 읽는 pass(구름 추적·Deferred 조명·볼륨 안개·대기·반투명·물 — 44.5d절 VC4b)가 묶는 이
        // view의 맵이다. 맵이 없는 광원은 그래프마다 처음 쓸 때 한 번 만드는 검정 1×1이다.
        const auto sampledCloudShadowMaps =
            [&](GraphTexture(&out)[VolumetricCloudShadowMaxLights]) noexcept -> Result<void> {
            for (uint32 light = 0; light < VolumetricCloudShadowMaxLights; ++light) {
                out[light] = cloudShadows.maps[light];
                if (!out[light].IsNull()) {
                    continue;
                }

                if (cloudShadowBlack.IsNull()) {
                    auto black = CreateVolumetricCloudShadowBlackTexture(graph);
                    if (!black) {
                        return Result<void>::Failure(black.Error());
                    }

                    cloudShadowBlack = black.Value();
                }

                out[light] = cloudShadowBlack;
            }

            return Result<void>::Success();
        };

        auto cloudShadowSamplingBlock = CloudShadowSamplingConstantBlock(buffers, viewIndex);
        if (!cloudShadowSamplingBlock) {
            return Result<void>::Failure(cloudShadowSamplingBlock.Error());
        }

        // 볼륨 안개 LightScattering은 같은 값을 buffer로 읽는다(44.5d절 VC4b4).
        CloudShadowSamplingConstants cloudShadowSampling = ComputeCloudShadowSamplingConstants(
            cloudShadowMapSpaces, view.volumetricCloudShadowLights,
            view.volumetricCloudShadowDirectional,
            CloudShadowVertexPasses(view.volumetricCloudSettings), view.view.cameraLocation);
        // 대기 광원의 불투명 그림자(53.6절)는 view 그림자를 만들 때 고른 cascade다.
        cloudShadowSampling.skyOpaqueShadow0 = view.skyOpaqueShadow[0];
        cloudShadowSampling.skyOpaqueShadow1 = view.skyOpaqueShadow[1];
        if (auto set = cloudShadowSamplingBlock.Value()->SetStruct(cloudShadowSampling); !set) {
            return set;
        }

        if (auto committed = cloudShadowSamplingBlock.Value()->Commit(device); !committed) {
            return committed;
        }

        if (!bindings.Bind("CloudShadowSampling", cloudShadowSamplingBlock.Value())) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // 구름 sky AO 맵을 읽는 쪽 상수(공유 slot CloudSkyAoSampling — 44.5e절 VC5b, 하늘 PS가
        // 읽는다)다. 맵이 없으면 단위 행렬·(1, 0, 0, 0)이다.
        auto cloudSkyAoSamplingBlock = CloudSkyAoSamplingConstantBlock(buffers, viewIndex);
        if (!cloudSkyAoSamplingBlock) {
            return Result<void>::Failure(cloudSkyAoSamplingBlock.Error());
        }

        const CloudSkyAoSamplingConstants cloudSkyAoSampling = ComputeCloudSkyAoSamplingConstants(
            cloudShadows.skyAo.IsNull() ? nullptr : viewCloudSkyAoSpace, view.view.cameraLocation);
        if (auto set = cloudSkyAoSamplingBlock.Value()->SetStruct(cloudSkyAoSampling); !set) {
            return set;
        }

        if (auto committed = cloudSkyAoSamplingBlock.Value()->Commit(device); !committed) {
            return committed;
        }

        if (!bindings.Bind("CloudSkyAoSampling", cloudSkyAoSamplingBlock.Value())) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // 반투명 조명 볼륨 상수(공유 slot TranslucencyLightingVolume — 52.5절 TLV1)를 모든 view에
        // 묶는다(UE도 볼륨이 꺼진 view의 경계를 계산한다). 반사·sky capture view는 view state가
        // 없다(UE capture 렌더러 — history 없음).
        TranslucencyLightingVolumeHistory* translucencyVolumeHistory =
            view.reflectionCapture || view.skyLightCapture
                ? nullptr
                : TranslucencyLightingVolumeHistoryOf(buffers, view.view.id);
        TranslucencyLightingVolumeBounds translucencyVolumeBounds;
        ComputeTranslucencyLightingVolumeBounds(view.view, translucencyVolumeSettings,
                                                translucencyVolumeHistory,
                                                translucencyVolumeBounds);
        TranslucencyLightingVolumeConstants translucencyVolumeConstants{};
        FillTranslucencyLightingVolumeConstants(view.view, translucencyVolumeBounds,
                                                translucencyVolumeSettings,
                                                translucencyVolumeConstants);
        auto translucencyVolumeBlock = TranslucencyLightingVolumeConstantBlock(buffers, viewIndex);
        if (!translucencyVolumeBlock) {
            return Result<void>::Failure(translucencyVolumeBlock.Error());
        }

        if (auto set = translucencyVolumeBlock.Value()->SetStruct(translucencyVolumeConstants);
            !set) {
            return set;
        }

        if (auto committed = translucencyVolumeBlock.Value()->Commit(device); !committed) {
            return committed;
        }

        if (!bindings.Bind("TranslucencyLightingVolume", translucencyVolumeBlock.Value())) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // Radia surface cache 직접광(37.5h절 — UE RenderDirectLightingForLumenScene)이다. 비추는
        // 첫 view에서 한 번만 돈다.
        if (const Span<const uint32> litViews = renderer_->RadiaLighting().views.View();
            !litViews.IsEmpty() && litViews[0] == viewIndex) {
            RadiaLightingInputs radiaInputs;
            radiaInputs.bindings = &bindings;
            radiaInputs.lightProfileAtlas = sky.lightProfileAtlas;
            radiaInputs.rectLightAtlas = rectLightAtlas;
            radiaInputs.skyCube = sky.cube;
            if (auto sampled = sampledCloudShadowMaps(radiaInputs.cloudShadowMaps); !sampled) {
                return sampled;
            }

            if (auto lit = AddRadiaLighting(sceneFrame, scene, viewIndex, radiaInputs); !lit) {
                return lit;
            }
        }

        // 하늘 셰이더(대기 view LUT·하늘 pass)가 묶는 이 view의 sky AO 맵이다(없으면 검정 1×1).
        const auto sampledCloudSkyAoMap = [&](GraphTexture& out) noexcept -> Result<void> {
            out = cloudShadows.skyAo;
            if (out.IsNull()) {
                if (cloudShadowBlack.IsNull()) {
                    auto black = CreateVolumetricCloudShadowBlackTexture(graph);
                    if (!black) {
                        return Result<void>::Failure(black.Error());
                    }

                    cloudShadowBlack = black.Value();
                }

                out = cloudShadowBlack;
            }

            return Result<void>::Success();
        };

        // 같은 값(과 sky AO 값 — 44.5e절 VC5b)을 올린 float4 buffer(44.5d절 VC4b4·VC4b5 — GLES
        // compute uniform 상한 때문에 상수 slot 대신 이것을 읽는 대기 view LUT·볼륨 안개
        // LightScattering이 함께 쓴다)를 처음 쓸 때 한 번 올린다.
        GraphBufferView cloudShadowSamplingView;
        const auto cloudShadowSamplingBuffer = [&]() noexcept -> Result<GraphBufferView> {
            if (cloudShadowSamplingView.IsNull()) {
                shader::ShaderFloat4 rows[CloudShadowSamplingBufferFloat4Count];
                PackCloudShadowSamplingBuffer(cloudShadowSampling, cloudSkyAoSampling, rows);
                auto uploaded = UploadFloat4Buffer(graph, Span<const shader::ShaderFloat4>(rows),
                                                   "CloudShadowSampling");
                if (!uploaded) {
                    return Result<GraphBufferView>::Failure(uploaded.Error());
                }

                cloudShadowSamplingView = uploaded.Value();
            }

            return Result<GraphBufferView>::Success(cloudShadowSamplingView);
        };

        // 대기 view LUT이 지난 프레임의 가상 그림자를 읽는 화면의 값이다. 뒤쪽 pass와 맵 번호가
        // 달라 따로 올린다(Docs/Design/VirtualShadows 8.4절).
        const auto previousSkyShadowSamplingBuffer = [&]() noexcept -> Result<GraphBufferView> {
            CloudShadowSamplingConstants previous = cloudShadowSampling;
            previous.skyOpaqueShadow0 = view.skyLutOpaqueShadow[0];
            previous.skyOpaqueShadow1 = view.skyLutOpaqueShadow[1];
            previous.skyOpaqueShadowMapOffset = view.skyLutOpaqueShadowMapOffset;
            shader::ShaderFloat4 rows[CloudShadowSamplingBufferFloat4Count];
            PackCloudShadowSamplingBuffer(previous, cloudSkyAoSampling, rows);
            return UploadFloat4Buffer(graph, Span<const shader::ShaderFloat4>(rows),
                                      "PreviousSkyShadowSampling");
        };

        // view decal 목록(30.5절 RS7d2·RS7d3 — 렌더 lane, 그리지 않는 원인은 decal마다 바뀔 때
        // 로그)이다. capture face view(반사·sky)도 그린다(RS7d5 — UE CaptureSceneToScratchCubemap은
        // decal을 끄지 않는다). 감김 반전은 UE bReverseCulling 식이다(cube face는 반전 아님).
        Array<ViewDecal> viewDecals(*allocator_);
        const bool decalView = drawMaterials && !viewModePassView && !view.view.pathTraced;
        if (decalView) {
            Array<DecalSkip> skipped(*allocator_);
            if (auto built =
                    BuildViewDecals(renderScene->Decals(), renderer_->Materials(), view.view,
                                    decalPath, ViewReverseCulling(view.view), viewDecals, skipped);
                !built) {
                return built;
            }

            ReportDecalSkips(scene, renderScene->Decals(), skipped.View(), viewDecals.View());
        }

        // Forward+와 다층 저장 view의 DBuffer(30.5절 RS7d3·개정 148, LayeredSurface 8.10절)는
        // render.dbuffer가 켜졌고 이 view에 그릴 BeforeBasePass decal이 있을 때만 만든다(없으면
        // base pass가 clear 값 1×1 셋을 읽는다). 끔이면 그런 decal을 그리지 않는다(UE r.DBuffer 0 —
        // Warning 한 번).
        const bool viewDBufferDecals =
            decalView && dbufferView &&
            ViewHasDecalStage(viewDecals.View(), DecalRenderStage::BeforeBasePass);
        const bool dbufferDecals = viewDBufferDecals && desc_.dbufferDecals;
        if (viewDBufferDecals && !desc_.dbufferDecals && !dbufferDecalsOffReported_) {
            Log::Warning(LogRenderer,
                         "DBuffer decals are off (render.dbuffer 0): decals that write base "
                         "color, normal or roughness are not drawn in Forward+ and layered "
                         "Deferred views");
            dbufferDecalsOffReported_ = true;
        }

        // DBuffer를 허용하면 Forward+ view는 늘 depth prepass를 그린다(UE ShouldForceFullDepthPass
        // — 설정의 정적 결정이라 decal이 생기고 사라져도 prepass와 그것에 매인 Forward+ 화면
        // AO·occlusion culling이 바뀌지 않는다, 알림은 Open에서 한 번).
        const bool dbufferForcesPrepass = drawMaterials && !deferred && desc_.dbufferDecals;

        // view MSAA 표본 수(31.9절 RS8b2): Forward+ 주 view만 렌더러 수, MSAA view는 늘 prepass다.
        viewSamples = viewSampleCount(view);
        if (deferred && drawMaterials && msaaSamples_ > 1 && !msaaDeferredReported_) {
            Log::Info(LogRenderer, "Renderer MSAA applies to Forward+ views only; Deferred views "
                                   "are drawn with 1 sample");
            msaaDeferredReported_ = true;
        }

        // Radia와 광선 추적 GI는 base pass 앞에서 깊이로 확산 간접광을 구하므로 Forward+ view에도
        // depth prepass가 있어야 한다(37.5m절 6).
        const bool radiaView = view.view.indirectLighting.gi == DynamicGiMethod::Radia;
        const bool gathersIndirect = GathersIndirectDiffuse(view.view.indirectLighting.gi);
        const bool gatherForcesPrepass = drawMaterials && !deferred && gathersIndirect;
        // 간접광이 Radia가 아니고 반사를 광선으로 추적하는 view다(RayScene 9.2절).
        const bool rayTracedReflections =
            !radiaView && deferred &&
            view.view.indirectLighting.reflection == ReflectionMethod::RayTraced;
        // Radia의 자원 없이 광선만 쏘는 view다(RayScene 9장).
        const bool rayTracedIndirect =
            rayTracedReflections || view.view.indirectLighting.gi == DynamicGiMethod::RayTraced;
        const bool overlapView = view.view.stationaryLightOverlap;
        const bool steadyPrepass =
            overlapView ||
            (!viewModePassView && (desc_.depthPrepass || !drawMaterials || dbufferForcesPrepass ||
                                   gatherForcesPrepass || viewSamples > 1 || layeredView));
        // 자르는 머티리얼이 가상 텍스처의 피드백을 적으면 깊이 pass가 있어야 한다(VirtualTexture
        // 7.8절). 이 까닭은 물체가 드나들 때마다 바뀌므로, 화면 AO와 occlusion culling과 voxel
        // 확산은 steadyPrepass로 정한다.
        prepass = steadyPrepass ||
                  (!viewModePassView && drawMaterials && FeedbackNeedsDepthPass(device, view));

        // 확산 간접광을 모으거나 voxel 확산 GI를 그리는 view는 라이트맵을 끄고 하늘빛을 동적으로
        // 더한다(30.6.5절). 앞에서 이 view의 상수를 올렸어도 pass는 그래프 실행 때 블록의 지금 값을
        // 묶는다.
        const bool replacesBakedDiffuse =
            drawMaterials && (DynamicGiReplacesBakedDiffuse(view.view.indirectLighting) ||
                              DrawsVoxelDiffuse(buffers, view, deferred, steadyPrepass));
        if (replacesBakedDiffuse) {
            ViewConstants constants = view.constants;
            constants.msaaSampleCount = viewConstantSamples;
            if (auto changed =
                    UseDynamicDiffuseLighting(device, buffers, viewIndex, deferred, constants, sky,
                                              *viewBlock.Value(), bindings);
                !changed) {
                return changed;
            }
        }

        // view 사각형만 그린다(텍스처는 bufferSize, 투영은 renderSize — 22.4절).
        MeshPassRecord record{{},
                              bindings,
                              depthShaders_.slotMap,
                              depthShaders_.resourceMap.Get(),
                              parameters,
                              graphics::Viewport{static_cast<float>(view.view.viewRectMin.x),
                                                 static_cast<float>(view.view.viewRectMin.y),
                                                 static_cast<float>(view.view.renderSize.x),
                                                 static_cast<float>(view.view.renderSize.y), 0.0f,
                                                 1.0f},
                              graphics::ScissorRect{static_cast<uint32>(view.view.viewRectMin.x),
                                                    static_cast<uint32>(view.view.viewRectMin.y),
                                                    static_cast<uint32>(view.view.renderSize.x),
                                                    static_cast<uint32>(view.view.renderSize.y)},
                              depthFailures.Value(),
                              "depth prepass"};

        graphics::TextureDesc depthDesc;
        depthDesc.width = static_cast<uint32>(view.view.bufferSize.x);
        depthDesc.height = static_cast<uint32>(view.view.bufferSize.y);
        depthDesc.format = sceneDepthFormat_;
        depthDesc.usage = graphics::TextureUsage::DepthStencil;
        auto depth = graph.CreateTexture(depthDesc, "SceneDepth");
        if (!depth) {
            return Result<void>::Failure(depth.Error());
        }

        // 깊이 attachment다(31.9절 RS8b2): MSAA view는 MSAA 깊이이고 SceneDepth는 resolve
        // 결과(SRV·HZB·출력)다. 1표본 view는 SceneDepth가 둘을 겸한다.
        GraphTexture depthAttachment = depth.Value();
        if (viewSamples > 1) {
            graphics::TextureDesc msaaDepthDesc = depthDesc;
            msaaDepthDesc.sampleCount = viewSamples;
            auto msaaDepth = graph.CreateTexture(msaaDepthDesc, "SceneDepthMsaa");
            if (!msaaDepth) {
                return Result<void>::Failure(msaaDepth.Error());
            }

            depthAttachment = msaaDepth.Value();
        }

        // MSAA 깊이(·velocity)를 SceneDepth(·1표본 velocity)로 resolve한다(31.3절 resolve A·B).
        const auto resolveDepth = [&](GraphTexture velocitySource,
                                      GraphTexture velocityTarget) noexcept -> Result<void> {
            MsaaResolveInputs resolve;
            resolve.sampleCount = viewSamples;
            resolve.viewRectMin = view.view.viewRectMin;
            resolve.renderSize = view.view.renderSize;
            resolve.depthSource = depthAttachment;
            resolve.depthTarget = depth.Value();
            resolve.depthFormat = sceneDepthFormat_;
            resolve.velocitySource = velocitySource;
            resolve.velocityTarget = velocityTarget;
            resolve.velocityFormat = sceneVelocityFormat_;
            return AddMsaaResolvePasses(graph, cache, *shaders_, msaaResolve_, resolve);
        };

        // HZB 생성(22.9.1절): 장면 깊이(view 사각형)에서 두 피라미드의 mip을 차례로 만든다. RS4는
        // 1차 깊이로 한 번(V3 — 2차 판정)과 최종 깊이로 한 번(다음 프레임 직전 HZB) 부른다(27.4절).
        struct HzbPyramid {
            GraphTexture furthest;
            GraphTexture closest;
            IntVec2 size;
            uint32 mips = 0;
        };

        const auto buildHzb = [&](const char* furthestName,
                                  const char* closestName) noexcept -> Result<HzbPyramid> {
            const IntVec2 hzbSize = HzbSizeFor(view.view.renderSize);
            graphics::TextureDesc hzbDesc;
            hzbDesc.width = static_cast<uint32>(hzbSize.x);
            hzbDesc.height = static_cast<uint32>(hzbSize.y);
            hzbDesc.mipLevels = HzbMipCountFor(hzbSize);
            hzbDesc.format = hzb_.format;
            hzbDesc.usage = graphics::TextureUsage::Storage;
            auto furthest = graph.CreateTexture(hzbDesc, furthestName);
            auto closest = graph.CreateTexture(hzbDesc, closestName);
            auto depthRead = graph.CreateTextureView(depth.Value(), graphics::TextureViewDesc{});
            if (!furthest || !closest || !depthRead) {
                return Result<HzbPyramid>::Failure(!furthest  ? furthest.Error()
                                                   : !closest ? closest.Error()
                                                              : depthRead.Error());
            }

            for (uint32 mip = 0; mip < hzbDesc.mipLevels; ++mip) {
                HzbDispatch dispatch;
                dispatch.pipeline = hzb_.pipeline;
                dispatch.furthestSourceSlot = hzb_.furthestSourceSlot;
                dispatch.closestSourceSlot = hzb_.closestSourceSlot;
                dispatch.furthestSource = depthRead.Value();
                dispatch.closestSource = depthRead.Value();
                graphics::TextureViewDesc sourceDesc;
                if (mip > 0) {
                    sourceDesc.firstMip = mip - 1;
                    sourceDesc.mipCount = 1;
                    auto furthestSource = graph.CreateTextureView(furthest.Value(), sourceDesc);
                    auto closestSource = graph.CreateTextureView(closest.Value(), sourceDesc);
                    if (!furthestSource || !closestSource) {
                        return Result<HzbPyramid>::Failure(!furthestSource ? furthestSource.Error()
                                                                           : closestSource.Error());
                    }

                    dispatch.furthestSource = furthestSource.Value();
                    dispatch.closestSource = closestSource.Value();
                }

                graphics::TextureViewDesc targetDesc;
                targetDesc.firstMip = mip;
                targetDesc.mipCount = 1;
                targetDesc.access = graphics::ViewAccess::ReadWrite;
                auto furthestTarget = graph.CreateTextureView(furthest.Value(), targetDesc);
                auto closestTarget = graph.CreateTextureView(closest.Value(), targetDesc);
                if (!furthestTarget || !closestTarget) {
                    return Result<HzbPyramid>::Failure(!furthestTarget ? furthestTarget.Error()
                                                                       : closestTarget.Error());
                }

                dispatch.furthestTarget = furthestTarget.Value();
                dispatch.closestTarget = closestTarget.Value();
                // 원본 사각형: mip 0은 view 사각형, mip k는 앞 mip 전체(끝은 제외).
                if (mip == 0) {
                    dispatch.constants.sourceRect = {
                        view.view.viewRectMin.x, view.view.viewRectMin.y,
                        view.view.viewRectMin.x + view.view.renderSize.x,
                        view.view.viewRectMin.y + view.view.renderSize.y};
                } else {
                    dispatch.constants.sourceRect = {
                        0, 0, static_cast<int32>(graphics::MipExtent(hzbDesc.width, mip - 1)),
                        static_cast<int32>(graphics::MipExtent(hzbDesc.height, mip - 1))};
                }

                const uint32 width = graphics::MipExtent(hzbDesc.width, mip);
                const uint32 height = graphics::MipExtent(hzbDesc.height, mip);
                dispatch.constants.destination = {
                    width, height, graphics::TextureViewBaseMip(device.Caps().features, sourceDesc),
                    mip == 0 ? 1u : 0u};
                dispatch.groups =
                    GroupCountFor(width, height, HzbBuildGroupSide, HzbBuildGroupSide);
                GraphPassAccesses hzbAccesses(graph);
                hzbAccesses.TextureView(dispatch.furthestSource,
                                        graphics::ResourceAccess::SrvCompute);
                if (mip > 0) {
                    hzbAccesses.TextureView(dispatch.closestSource,
                                            graphics::ResourceAccess::SrvCompute);
                }

                hzbAccesses
                    .TextureView(dispatch.furthestTarget, graphics::ResourceAccess::UavCompute)
                    .TextureView(dispatch.closestTarget, graphics::ResourceAccess::UavCompute);
                if (auto added = graph.AddPass(HzbPassName, GraphPassKind::Compute,
                                               GraphPassFlags::None, hzbAccesses,
                                               [dispatch](GraphPassContext& pass) noexcept {
                                                   ExecuteHzb(pass, dispatch);
                                               });
                    !added) {
                    return Result<HzbPyramid>::Failure(added.Error());
                }
            }

            return Result<HzbPyramid>::Success(
                HzbPyramid{furthest.Value(), closest.Value(), hzbSize, hzbDesc.mipLevels});
        };

        // GPU 인스턴스 culling 입력(27.4절 RS4b): view 항목 범위·항목마다 묶음 시작, 판정 후보(GPU
        // Scene 행 | 늘 보임 — WPO 인스턴스와 GPU 행이 없는 행), 후보 마커. Polyte로 그리는 행은
        // 자기 culling이 있다.
        const DrawRows meshRows = view.MeshRows();
        const uint32 meshCandidates = CountCandidates(*renderScene, meshRows);
        InstanceCullingInputs culling;
        culling.sceneData = instanceDataView.Value();
        culling.instanceGroups = groupViews.groups;
        culling.indices = instanceIndicesView.Value();
        culling.entryCandidates = entryCandidates.Value();
        culling.totalIndices = static_cast<uint32>(renderer_->InstanceIndices().Size());
        {
            const Span<const InstanceBatch> lists[] = {view.batches.View(),
                                                       view.materialDepthBatches.View(),
                                                       view.velocityBatches.View(),
                                                       view.materialVelocityBatches.View(),
                                                       view.motionVectorOffsetBatches.View(),
                                                       view.baseBatches.View(),
                                                       view.skyBatches.View(),
                                                       view.translucentBatches.View(),
                                                       view.distortionBatches.View(),
                                                       view.translucentVelocityBatches.View(),
                                                       view.radiaFrontLayerBatches.View(),
                                                       view.waterBatches.View()};
            // 지형 항목은 불투명 목록들과 반투명 목록들 사이에 있다(45.2.12절 TNR1d1 — 묶음마다
            // 항목 하나).
            const Span<const TerrainDrawItem> terrainItems = view.terrainDraws.View();
            const InstanceCullRange range = FindInstanceCullRange(lists, terrainItems);
            const usize candidateCount = usize{meshCandidates} + view.terrainCullRows.Size();
            culling.entryBegin = range.begin;
            culling.entryCount = range.count;
            // view 묶음은 InstanceIndices에 이어 붙는다(Renderer::BuildViews — view마다 이 목록들과
            // 지형 항목을 차례로, 그림자는 모든 view 뒤). 범위 안 항목이 모두 이 view 묶음이어야
            // 간추리기가 다른 view 후보 번호를 읽지 않는다 — 계약 위반은 크게 알린다.
            if (!range.IsContiguous()) {
                Log::Error(LogRenderer,
                           "Renderer view {View} instance batches are not contiguous ({Covered} of "
                           "{Count} entries); the view is not drawn",
                           view.view.id.slot.index, range.covered, range.count);
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            auto starts =
                graph.Arena().TryNewArray<uint32>(culling.entryCount > 0 ? culling.entryCount : 1u);
            auto rows = graph.Arena().TryNewArray<uint32>(candidateCount > 0 ? candidateCount : 1u);
            if (!starts || !rows) {
                return Result<void>::Failure(!starts ? starts.Error() : rows.Error());
            }

            FillInstanceCullStarts(range, lists, terrainItems,
                                   Span<uint32>(starts.Value().Data(), culling.entryCount));
            FillInstanceCullCandidates(*renderScene, *gpuScene, meshRows,
                                       Span<uint32>(rows.Value().Data(), meshCandidates));
            for (usize index = 0; index < view.terrainCullRows.Size(); ++index) {
                rows.Value()[meshCandidates + index] = view.terrainCullRows[index];
            }

            auto startsView = UploadUintBuffer(
                graph, Span<const uint32>(starts.Value().Data(), culling.entryCount),
                "InstanceBatchStarts");
            auto rowsView =
                UploadUintBuffer(graph, Span<const uint32>(rows.Value().Data(), candidateCount),
                                 "InstanceCullCandidates");
            culling.candidateCount = static_cast<uint32>(candidateCount);
            auto flags = CreateUintBuffer(graph, culling.candidateCount, "InstanceCullFlags");
            if (!startsView || !rowsView || !flags) {
                return Result<void>::Failure(!startsView ? startsView.Error()
                                             : !rowsView ? rowsView.Error()
                                                         : flags.Error());
            }

            culling.batchStarts = startsView.Value();
            culling.cullCandidates = rowsView.Value();
            culling.flags = flags.Value();
        }

        // occlusion 허용(27.5절): 정한 prepass 켬 ∧ CPU 몫(설정·이어짐·크기) ∧ 직전 HZB 있음.
        RendererHzbHandles previousHzb;
        for (const HzbEntry& entry : buffers.previousHzb) {
            if (entry.view == view.view.id) {
                previousHzb = entry.handles;
            }
        }

        const bool occlusion = steadyPrepass && view.occlusionFromHistory && !previousHzb.IsNull();
        // 단계 view 값(translated world → clip 네 행, 카메라 위치 상위·하위, 지금 카메라 위치
        // 상위·하위)과 투영 상수다.
        const auto cullView = [&](const shader::ShaderFloat4x4& toClip,
                                  const shader::ShaderFloat3& high,
                                  const shader::ShaderFloat3& low) noexcept
            -> Result<Span<const shader::ShaderFloat4>> {
            constexpr usize ViewRowCount = 8;
            auto values = graph.Arena().TryNewArray<shader::ShaderFloat4>(ViewRowCount);
            if (!values) {
                return Result<Span<const shader::ShaderFloat4>>::Failure(values.Error());
            }

            for (usize row = 0; row < 4; ++row) {
                values.Value()[row] = shader::ShaderFloat4{toClip[row][0], toClip[row][1],
                                                           toClip[row][2], toClip[row][3]};
            }

            values.Value()[4] = shader::ShaderFloat4{high.x, high.y, high.z, 0.0f};
            values.Value()[5] = shader::ShaderFloat4{low.x, low.y, low.z, 0.0f};
            const shader::ShaderFloat3& nowHigh = view.constants.cameraPositionHigh;
            const shader::ShaderFloat3& nowLow = view.constants.cameraPositionLow;
            values.Value()[6] = shader::ShaderFloat4{nowHigh.x, nowHigh.y, nowHigh.z, 0.0f};
            values.Value()[7] = shader::ShaderFloat4{nowLow.x, nowLow.y, nowLow.z, 0.0f};
            return Result<Span<const shader::ShaderFloat4>>::Success(
                Span<const shader::ShaderFloat4>(values.Value().Data(), ViewRowCount));
        };
        const auto cullConstants = [&](const shader::ShaderFloat4x4& viewToClip, IntVec2 hzbExtent,
                                       uint32 mips) noexcept {
            InstanceCullConstants constants;
            constants.counts = {0u, 0u, 1u, mips};
            // 판정 사각형은 그 단계 HZB의 view 크기다 — 1차는 직전 renderSize지만 허용 조건이 크기
            // 같음을 요구한다(27.5절 — Renderer occlusionFromHistory).
            constants.sizes = {view.view.renderSize.x, view.view.renderSize.y, hzbExtent.x,
                               hzbExtent.y};
            constants.projection = {viewToClip[2][2], viewToClip[3][2],
                                    viewToClip[3][3] >= 1.0f ? 1.0f : 0.0f, 0.0f};
            return constants;
        };

        GraphTextureView occlusionPreviousHzb;
        if (occlusion) {
            // 1차(V2): 직전 HZB, 이전 변환·직전 카메라·직전 행렬(jitter 포함 — 27.3절).
            GraphImportOptions importOptions;
            importOptions.mipLevels = HzbMipCountFor(previousHzb.size);
            auto previous = graph.ImportTexture(previousHzb.furthest, "HzbPrevious", importOptions);
            auto previousView =
                previous ? graph.CreateTextureView(previous.Value(), graphics::TextureViewDesc{})
                         : Result<GraphTextureView>::Failure(previous.Error());
            auto rows = cullView(view.constants.prevTranslatedWorldToClip,
                                 view.constants.prevCameraPositionHigh,
                                 view.constants.prevCameraPositionLow);
            if (!previousView || !rows) {
                return Result<void>::Failure(!previousView ? previousView.Error() : rows.Error());
            }

            occlusionPreviousHzb = previousView.Value();
            if (auto added = AddInstanceCullPass(
                    graph, instanceCulling_, culling, 1u, rows.Value(), previousView.Value(),
                    cullConstants(view.constants.prevViewToClip, previousHzb.size,
                                  HzbMipCountFor(previousHzb.size)));
                !added) {
                return added;
            }
        }

        if (!occlusion || culling.candidateCount == 0) {
            // 허용되지 않으면 모두 1차 보임이다(판정 dispatch 없이 마커를 1로 올린다). 후보 없이 늘
            // 뽑는 항목만 있는 view도 마커 버퍼를 읽으므로 하나는 올린다(27.10절).
            const uint32 markerCount = math::Max(culling.candidateCount, 1u);
            auto ones = graph.Arena().TryNewArray<uint32>(markerCount);
            if (!ones) {
                return Result<void>::Failure(ones.Error());
            }

            for (uint32 index = 0; index < markerCount; ++index) {
                ones.Value()[index] = 1u;
            }

            if (auto uploaded = graph.UploadBuffer(
                    culling.flags.buffer,
                    Span<const uint8>(reinterpret_cast<const uint8*>(ones.Value().Data()),
                                      markerCount * sizeof(uint32)));
                !uploaded) {
                return uploaded;
            }
        }

        // Polyte(Docs/Design/Polyte 5.1절)는 보통 메시의 깊이보다 먼저 그린다. 그리지 못하면 이
        // 프레임에는 빠지고 다음 프레임부터 대체 메시로 그린다(PYD24).
        PolyteViewInputs polyteInputs;
        PolyteViewOutput polyteDrawn;
        // AddPost까지 살아 있어야 한다.
        Array<PolyteDisplacedColumn> polyteDisplaced(*allocator_);
        PolyteMaterialRasterInputs polyteMaterialRaster;
        // AddMain과 AddPost가 고정 기능 래스터 뒤에 부른다.
        auto addPolyteMaterialRaster =
            [&](const PolyteViewOutput& drawn,
                const PolyteMaterialClusterOutput& clusters) noexcept -> Result<void> {
            GraphPassAccesses accesses(graph);
            declareMeshInputs(accesses);
            accesses.BufferView(instanceDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(skinDataView.Value(), graphics::ResourceAccess::SrvGraphics);
            return AddPolyteMaterialRaster(sceneFrame, polyteMaterialRaster, drawn, clusters,
                                           accesses, importedTextures);
        };
        if (!view.polyte.candidates.IsEmpty()) {
            const Vec3d forward = ViewForwardOf(view.view);
            polyteInputs.meshes = polyte_.Binding();
            polyteInputs.view = &view.constants;
            polyteInputs.forward =
                shader::ShaderFloat3{static_cast<float>(forward.x), static_cast<float>(forward.y),
                                     static_cast<float>(forward.z)};
            polyteInputs.renderSize = view.view.renderSize;
            polyteInputs.candidates = view.polyte.candidates.View();
            polyteInputs.scene = polyteScene.instances;
            polyteInputs.skin = polyteScene.skin;
            polyteInputs.instanceGroups = polyteScene.instanceGroups;
            polyteInputs.instanceCustomData = polyteScene.instanceCustomData;
            polyteInputs.sections = polyteScene.sections;
            polyteInputs.depth =
                PolyteExportDepth{depthAttachment, sceneDepthFormat_, view.view.viewRectMin};
            polyteInputs.previousHzb = occlusionPreviousHzb;
            polyteMaterialRaster.view = &polyteInputs;
            polyteMaterialRaster.bins = view.polyte.bins.View();
            polyteMaterialRaster.bindings = &record.bindings;
            polyteMaterialRaster.parameters = parameters;
            polyteMaterialRaster.viewport = record.viewport;
            polyteMaterialRaster.scissor = record.scissor;
            if (NeedsPolyteMaterialRaster(device, view.polyte.bins.View())) {
                polyteInputs.materialRaster = PolyteMaterialRasterHook::Of(addPolyteMaterialRaster);
                polyteInputs.binLimit = PolyteBinLimitOf(view.polyte.bins.View());
                for (const PolyteShadingBin& bin : view.polyte.bins) {
                    if (auto pushed = AppendPolyteDisplacedColumn(bin.key.material, bin.number,
                                                                  polyteDisplaced);
                        !pushed) {
                        return pushed;
                    }
                }

                polyteInputs.displaced = polyteDisplaced.View();
            }

            auto drawn =
                polyteViews_.AddMain(sceneFrame, renderer_->Polyte().Settings(), polyteInputs);
            if (drawn) {
                polyteDrawn = drawn.Value();
            } else {
                renderer_->Polyte().MarkUnavailable(ErrorCodeName(drawn.Error()));
            }
        }

        // 참이면 깊이에 이미 그린 것이 있어 지우지 않고 잇는다.
        const bool depthStarted = !polyteDrawn.IsEmpty();
        // Polyte 셰이딩 타일은 view마다 한 번, 처음 쓰는 pass(prepass가 있으면 velocity, 없으면
        // base pass) 앞에서 만든다. 그때 장면 깊이는 불투명 메시까지 끝나 있어야 한다. 못 만들면
        // nullptr이고 다음 프레임부터 대체 메시로 그린다(PYD24).
        PolyteShadingOutput polyteTiles;
        bool polyteTilesMade = false;
        polyte_bins::TilePassInputs polyteTilePass;
        polyteTilePass.view = &polyteInputs;
        polyteTilePass.drawn = &polyteDrawn;
        polyteTilePass.tiles = &polyteTiles;
        polyteTilePass.bins =
            depthStarted ? view.polyte.bins.View() : Span<const PolyteShadingBin>();
        polyteTilePass.bindings = &record.bindings;
        polyteTilePass.parameters = parameters;
        polyteTilePass.viewport = record.viewport;
        polyteTilePass.scissor = record.scissor;
        const auto preparePolyteTiles = [&]() noexcept -> const polyte_bins::TilePassInputs* {
            if (!polyteTilesMade) {
                polyteTilesMade = true;
                const auto make = [&]() noexcept -> Result<void> {
                    // 머티리얼 문맥이 있으면 늘 있다.
                    if (systemTextures_.blueNoise.IsNull()) {
                        return Result<void>::Failure(ErrorCode::NotReady);
                    }

                    const auto blueNoise = ImportTextureOnce(
                        device, handles, graph, importedTextures, systemTextures_.blueNoise);
                    if (!blueNoise) {
                        return Result<void>::Failure(blueNoise.Error());
                    }

                    const auto made =
                        polyteViews_.AddShadingTiles(sceneFrame, polyteInputs, polyteDrawn,
                                                     polyteTilePass.bins, view.view.bufferSize);
                    if (!made) {
                        return Result<void>::Failure(made.Error());
                    }

                    polyteTilePass.blueNoise = blueNoise.Value();
                    polyteTiles = made.Value();
                    return Result<void>::Success();
                };
                if (const auto made = make(); !made) {
                    renderer_->Polyte().MarkUnavailable(ErrorCodeName(made.Error()));
                }
            }

            return polyteTiles.IsEmpty() ? nullptr : &polyteTilePass;
        };
        // 머티리얼이 바꾸는 velocity(Docs/Design/Polyte 6.1.2절)다. 대상은 모두 이어 쓴다.
        const auto addPolyteMaterialVelocity = [&](Span<const GraphColorTarget> targets,
                                                   bool motionVectorOffset) noexcept {
            const polyte_bins::TilePassInputs* const tiles = preparePolyteTiles();
            if (tiles == nullptr) {
                return;
            }

            GraphPassAccesses accesses(graph);
            declareMeshInputs(accesses);
            accesses.BufferView(instanceDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(skinDataView.Value(), graphics::ResourceAccess::SrvGraphics);
            if (auto added = AddPolyteMaterialVelocity(
                    sceneFrame, *tiles, targets, motionVectorOffset, accesses, importedTextures);
                !added) {
                renderer_->Polyte().MarkUnavailable(ErrorCodeName(added.Error()));
            }
        };

        // 그리기마다 간접 인자(27.7절): section마다 template(indexCount, firstIndex, 묶음 시작,
        // 항목 수, 항목마다 인스턴스 수)을 만들고 인자 pass를 더한 뒤 그리기를 간접으로 바꾼다.
        const auto makeIndirect = [&](DrawBatch* draws, usize count,
                                      const InstanceList& list) noexcept -> Result<GraphBuffer> {
            usize sections = 0;
            for (usize index = 0; index < count; ++index) {
                sections += draws[index].sectionCount;
            }

            auto templates = graph.Arena().TryNewArray<uint32>(
                sections > 0 ? sections * IndirectArgsTemplateUints : 1u);
            if (!templates) {
                return Result<GraphBuffer>::Failure(templates.Error());
            }

            FillIndirectArgsTemplates(
                Span<const DrawBatch>(draws, count),
                Span<uint32>(templates.Value().Data(), sections * IndirectArgsTemplateUints));

            auto args = AddIndirectArgsPass(
                graph, instanceCulling_, culling, list,
                Span<const uint32>(templates.Value().Data(), sections * IndirectArgsTemplateUints));
            if (!args) {
                return args;
            }

            // 그릴 section이 있는데 인자가 없으면(항목이 없는 목록) 계약 위반이다(묶음은 늘 항목
            // 범위 안 — 조용히 넘기지 않는다).
            if (args.Value().IsNull() && sections > 0) {
                Log::Error(LogRenderer,
                           "Renderer instance culling produced no indirect arguments for {Count} "
                           "draw sections; the view draws are not recorded",
                           sections);
                return Result<GraphBuffer>::Failure(ErrorCode::InvalidArgument);
            }

            uint32 firstArg = 0;
            for (usize index = 0; index < count; ++index) {
                draws[index].indirect = true;
                draws[index].indirectArgs = args.Value();
                draws[index].firstArg = firstArg;
                firstArg += draws[index].sectionCount;
            }

            return args;
        };
        // 위치 전용 묶음 뒤에 머티리얼 묶음을 이어 한 목록으로 만든다(depth prepass·velocity).
        // last는 그 뒤에 이을 묶음이다(depth prepass의 지형, base pass의 하늘).
        const auto joinDraws = [&](Span<const DrawBatch> position, Span<const DrawBatch> material,
                                   Span<const DrawBatch> last = {}) noexcept -> Result<DrawBatch*> {
            const usize count = position.Size() + material.Size() + last.Size();
            auto joined = graph.Arena().TryNewArray<DrawBatch>(count > 0 ? count : 1u);
            if (!joined) {
                return Result<DrawBatch*>::Failure(joined.Error());
            }

            usize at = 0;
            for (const DrawBatch& draw : position) {
                joined.Value()[at++] = draw;
            }

            for (const DrawBatch& draw : material) {
                joined.Value()[at++] = draw;
            }

            for (const DrawBatch& draw : last) {
                joined.Value()[at++] = draw;
            }

            return Result<DrawBatch*>::Success(joined.Value().Data());
        };

        // depth prepass(23.5절): 위치 전용 묶음, 그다음 머티리얼 depth 묶음(마스크·WPO·PDO)이다.
        // list는 그 단계 간추린 목록이고 2차는 앞 단계 깊이에 이어 그린다(27.4절 P2). 그 단계의
        // 간접 인자를 args에 준다(진단).
        const auto addDepthPrepass = [&](const InstanceList& list, bool secondPhase,
                                         GraphBuffer& argsOut) noexcept -> Result<void> {
            GraphPassAccesses depthAccesses(graph);
            auto positionDraws =
                recordDraws(MeshPass::PositionDepth, view.batches.View(), depthAccesses, deferred);
            if (!positionDraws) {
                return Result<void>::Failure(positionDraws.Error());
            }

            Span<const DrawBatch> materialDepthDraws;
            if (materials) {
                auto made =
                    recordMaterialDraws(MeshPass::MaterialDepth, view.materialDepthBatches.View(),
                                        depthAccesses, deferred);
                if (!made) {
                    return Result<void>::Failure(made.Error());
                }

                materialDepthDraws = made.Value();
            }

            // 지형도 P1과 P2에 간접으로 그린다(45.2.12절 TNR1d1 — 1차에서 보인 지형은 HZB
            // occluder가 되고, 가려졌다가 2차에서 보인 지형은 P2가 그린다).
            TerrainDrawRequest terrainRequest;
            terrainRequest.group = TerrainPassGroup::Depth;
            terrainRequest.items = view.terrainDraws.View();
            terrainRequest.blockStart = static_cast<uint32>(viewIndex) * terrainLodCells;
            terrainRequest.sampleCount = viewSamples;
            terrainRequest.viewConstantSamples = viewConstantSamples;
            terrainRequest.gbuffer = deferred;
            terrainRequest.layered = layeredView;
            terrainRequest.phase =
                secondPhase ? TerrainDrawPhase::DepthSecond : TerrainDrawPhase::DepthFirst;
            auto terrainMade = recordTerrain(terrainRequest, depthAccesses);
            if (!terrainMade) {
                return Result<void>::Failure(terrainMade.Error());
            }

            const Span<const DrawBatch> terrainDepthDraws = terrainMade.Value();
            const usize total =
                positionDraws.Value().Size() + materialDepthDraws.Size() + terrainDepthDraws.Size();
            auto combined = joinDraws(positionDraws.Value(), materialDepthDraws, terrainDepthDraws);
            if (!combined) {
                return Result<void>::Failure(combined.Error());
            }

            auto args = makeIndirect(combined.Value(), total, list);
            MeshPassParameters* depthParameters = graph.AllocateParameters<MeshPassParameters>();
            if (!args || depthParameters == nullptr) {
                return Result<void>::Failure(!args ? args.Error() : ErrorCode::OutOfMemory);
            }

            NoteTerrainIndirect(Span<const DrawBatch>(
                combined.Value() + total - terrainDepthDraws.Size(), terrainDepthDraws.Size()));
            argsOut = args.Value();

            *depthParameters = *parameters;
            depthParameters->sceneResources.instanceIndices.view = list.listRead;
            GraphDepthTarget depthTarget;
            depthTarget.texture = depthAttachment;
            if (secondPhase || depthStarted) {
                depthTarget.depthLoad = GraphLoadAction::Load;
                depthTarget.stencilLoad = GraphLoadAction::Load;
            } else {
                depthTarget.clearDepth = 0.0f;
            }

            depthAccesses.DepthTarget(depthTarget)
                .BufferView(instanceDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(skinDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(terrainDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(particleDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(morphDeltasView, graphics::ResourceAccess::SrvGraphics)
                .BufferView(clothVerticesView, graphics::ResourceAccess::SrvGraphics)
                .BufferView(list.listRead, graphics::ResourceAccess::SrvGraphics);
            if (!args.Value().IsNull()) {
                depthAccesses.Buffer(args.Value(), graphics::ResourceAccess::IndirectArgs);
            }

            MeshPassRecord depthRecord = record;
            depthRecord.parameters = depthParameters;
            depthRecord.draws = Span<const DrawBatch>(combined.Value(), total);
            if (auto added = graph.AddPass(DepthPrepassName, GraphPassKind::Raster,
                                           GraphPassFlags::None, depthAccesses,
                                           [depthRecord](GraphPassContext& pass) noexcept {
                                               ExecuteMeshPass(pass, depthRecord);
                                           });
                !added) {
                return Result<void>::Failure(added.Error());
            }

            return Result<void>::Success();
        };

        GraphBuffer depthIndirectArgs[2] = {};
        if (prepass) {
            // P1: 1차 보임(occlusion이 없으면 모두)이다. 깊이를 0(reversed-Z 먼 평면)으로 지운다
            // (Polyte가 먼저 그렸으면 그 깊이에 잇는다).
            auto p1 = AddInstanceListPasses(graph, instanceCulling_, lightGrid_, culling, 1u,
                                            InstanceCandidateDepthGroup, "InstanceListP1");
            if (!p1) {
                return Result<void>::Failure(p1.Error());
            }

            if (auto added = addDepthPrepass(p1.Value(), false, depthIndirectArgs[0]); !added) {
                return added;
            }
        }

        GraphTexture occlusionHzb;
        if (occlusion) {
            // MSAA view는 1차 깊이를 먼저 resolve한다(resolve A — HZB CS는 1표본 깊이를 읽는다).
            if (viewSamples > 1) {
                if (auto resolved = resolveDepth(GraphTexture{}, GraphTexture{}); !resolved) {
                    return resolved;
                }
            }

            // V3: 1차 깊이의 현재 HZB, 2차(V4): 1차에서 가린 후보를 현재 HZB·현재 변환으로 다시
            // 본다.
            auto current = buildHzb("HzbOcclusionFurthest", "HzbOcclusionClosest");
            if (!current) {
                return Result<void>::Failure(current.Error());
            }

            occlusionHzb = current.Value().furthest;
            auto currentView =
                graph.CreateTextureView(current.Value().furthest, graphics::TextureViewDesc{});
            auto rows =
                cullView(view.constants.translatedWorldToClip, view.constants.cameraPositionHigh,
                         view.constants.cameraPositionLow);
            if (!currentView || !rows) {
                return Result<void>::Failure(!currentView ? currentView.Error() : rows.Error());
            }

            if (auto added = AddInstanceCullPass(
                    graph, instanceCulling_, culling, 2u, rows.Value(), currentView.Value(),
                    cullConstants(view.constants.viewToClip, current.Value().size,
                                  current.Value().mips));
                !added) {
                return added;
            }

            // 실패해도 앞 단계에서 그린 것은 남는다.
            if (auto added = polyteViews_.AddPost(sceneFrame, renderer_->Polyte().Settings(),
                                                  polyteInputs, polyteDrawn, currentView.Value());
                !added) {
                renderer_->Polyte().MarkUnavailable(ErrorCodeName(added.Error()));
            }

            auto p2 = AddInstanceListPasses(graph, instanceCulling_, lightGrid_, culling, 2u,
                                            InstanceCandidateDepthGroup, "InstanceListP2");
            if (!p2) {
                return Result<void>::Failure(p2.Error());
            }

            if (auto added = addDepthPrepass(p2.Value(), true, depthIndirectArgs[1]); !added) {
                return added;
            }
        }

        // F: 1차 ∨ 2차 보임 — velocity·base pass가 읽는다(27.4절).
        auto finalList = AddInstanceListPasses(graph, instanceCulling_, lightGrid_, culling, 3u,
                                               InstanceCandidateFinalGroup, "InstanceListF");
        if (!finalList) {
            return Result<void>::Failure(finalList.Error());
        }

        // 반투명 쪽 pass의 그리기를 최종 목록의 간접 그리기로 바꾼다(27.10절). passParameters의
        // 인스턴스 목록과 pass 접근도 함께 바꾼다. 그래서 parameters를 passParameters에 복사한
        // 뒤에 부르고, 그 pass는 CPU 목록 접근을 따로 선언하지 않는다. 돌려준 배열은 그래프
        // arena에 있다.
        const auto drawFromFinalList =
            [&](Span<const DrawBatch> recorded, MeshPassParameters& passParameters,
                GraphPassAccesses& accesses) noexcept -> Result<Span<const DrawBatch>> {
            auto draws = joinDraws(recorded, {});
            if (!draws) {
                return Result<Span<const DrawBatch>>::Failure(draws.Error());
            }

            auto args = makeIndirect(draws.Value(), recorded.Size(), finalList.Value());
            if (!args) {
                return Result<Span<const DrawBatch>>::Failure(args.Error());
            }

            passParameters.sceneResources.instanceIndices.view = finalList.Value().listRead;
            accesses.BufferView(finalList.Value().listRead, graphics::ResourceAccess::SrvGraphics);
            if (!args.Value().IsNull()) {
                accesses.Buffer(args.Value(), graphics::ResourceAccess::IndirectArgs);
            }

            return Result<Span<const DrawBatch>>::Success(
                Span<const DrawBatch>(draws.Value(), recorded.Size()));
        };

        RendererSceneOutput output{view.view.id,   depth.Value(),  GraphTexture{},
                                   GraphTexture{}, GraphTexture{}, GraphTexture{}};
        output.deferredStorage = deferredStorage;
        output.shadowAtlas = shadowAtlas;
        output.sampleCount = viewSamples;
        if (viewSamples > 1) {
            output.depthMsaa = depthAttachment;
        }

        output.cullingFlags = culling.flags.buffer;
        output.depthIndirectArgs[0] = depthIndirectArgs[0];
        output.depthIndirectArgs[1] = depthIndirectArgs[1];
        output.occlusion = occlusion;
        output.occlusionHzb = occlusionHzb;
        // light grid(24.4절 RS1c2): 광원 데이터 업로드와 셀 목록 CS다(base pass가 읽는다 — RS1d).
        LightGridGraphOutput lightGridOutput;
        if (auto added =
                AddLightGridPasses(graph, lightGrid_, view.view, view.lightGrid, lightGridOutput);
            !added) {
            return added;
        }

        // 구운 조명이 있는 view는 capture slot의 평균 밝기를 광원 데이터 끝에서 읽는다(30.6.8절
        // RS7e3). capture가 있으면 배열과 버퍼가 늘 있다.
        if (!captureArray.brightness.IsNull()) {
            if (auto added = AddReflectionBrightnessUploadPass(
                    graph, captureArray.brightness, view.lightGrid, lightGridOutput.lightData);
                !added) {
                return added;
            }
        }

        // 구운 조명 정책이 있는 Forward+ pass는 sky 조도를 광원 데이터에서 읽는다(30.6.12절). sky
        // capture를 찍는 프레임에는 조도 텍스처가 view 사이에 바뀌므로 바뀔 때마다 다시 옮긴다.
        if ((view.constants.viewFlags & ViewFlagBakedLighting) != 0 &&
            sky.values.skyLightColor.w > 0.0f) {
            if (sky.irradianceRowsSource != sky.irradiance) {
                auto rows = AddSkyIrradianceRowsPass(graph, cache, *shaders_, skyLight_, bindings,
                                                     sky.irradiance);
                if (!rows) {
                    return Result<void>::Failure(rows.Error());
                }

                sky.irradianceRows = rows.Value();
                sky.irradianceRowsSource = sky.irradiance;
            }

            if (auto added = AddSkyIrradianceUploadPass(graph, sky.irradianceRows, view.lightGrid,
                                                        lightGridOutput.lightData);
                !added) {
                return added;
            }
        }

        output.lightData = lightGridOutput.lightData;
        output.lightGrid = lightGridOutput.grid;
        // 넘침 진단 판은 다음 AddScenePasses 시작에 요청한다(53.4절 FU4).
        if (viewIndex == lightGridFeedbackView) {
            auto board = AddLightGridFeedbackPass(graph, lightGrid_, view.lightGrid,
                                                  lightGridOutput.gridView);
            if (!board) {
                return Result<void>::Failure(board.Error());
            }

            auto handle = graph.ExportTexture(board.Value());
            if (!handle) {
                return Result<void>::Failure(handle.Error());
            }

            buffers.latestLightGridFeedback = handle.Value();
        }

        // 최종 HZB와 화면 AO 입력이다(아래 addFinalHzb·addScreenAo — 30.4절 RS7c1·RS7c2).
        const bool captureFaceView = view.skyLightCapture || view.reflectionCapture;
        HzbPyramid finalHzb{};
        if (drawMaterials && aoWhite.IsNull()) {
            auto white = CreateAmbientOcclusionWhiteTexture(graph);
            if (!white) {
                return Result<void>::Failure(white.Error());
            }

            aoWhite = white.Value();
            auto black = CreateVoxelIrradianceBlack(graph);
            if (!black) {
                return Result<void>::Failure(black.Error());
            }

            irradianceBlack = black.Value();
            auto noVolume = MakeEmptyRadiaTranslucency(graph);
            if (!noVolume) {
                return Result<void>::Failure(noVolume.Error());
            }

            radiaTranslucencyEmpty = noVolume.Value();
        }

        // Forward+ base pass가 읽는 화면 AO다(AO가 없으면 흰 1×1 — UE SystemTextures.White).
        GraphTexture forwardIndirectOcclusion = aoWhite;
        // 화면 확산 irradiance(36.4b절 VC4c — VoxelConeTracing 모드 ≥ 1 view만, 아니면 검은 1×1)다.
        GraphTexture viewIrradiance = irradianceBlack;
        // 추적한 Radia 반사 층(37.5o절)이다. 구하지 않으면 null이다.
        GraphTexture viewRadiaReflection{};
        // 여러 겹 화소의 closure마다의 간접광과 반사다(LayeredSurface 14.2절). 구하지 않은 view는
        // count가 0이다.
        LayeredRadiaLighting layeredRadia;
        // voxel 반사(36.4d절 VC6 — 모드 2 Deferred view만, 아니면 검은(α 0) 1×1)다.
        GraphTexture viewSpecular = irradianceBlack;
        // 반투명 GI 볼륨(36.4e절 VC7a — 모드 ≥ 1·볼륨 켬 view만, 아니면 검은 1×1 — 반투명 pass가
        // indirectIrradiance 칸으로 읽는다)이다.
        GraphTexture viewTranslucencyVolume = irradianceBlack;
        // Radia view의 간접광 볼륨(37.5p절)이다. 볼륨이 있으면 위의 것 대신 이것을 읽는다.
        RadiaTranslucencyBinding viewRadiaTranslucency = radiaTranslucencyEmpty;
        // 화면 AO pass 사슬이다(30.4절 RS7c1·RS7c2). 꺼졌거나(capture face view 포함) 그리지 못하면
        // screen을 건드리지 않는다(호출자가 흰 1×1로 둔다). gbufferA는 Deferred만(Forward+는 깊이
        // 재구성 법선)이다.
        // Forward+와 다층 저장 base pass가 읽는 DBuffer A·B·C다(30.5절 RS7d3). DBuffer decal이
        // 없으면 clear 값의 1×1 기본 셋(그래프마다 한 번 — UE GetDBufferTextures의 시스템 기본
        // 텍스처)이고, 있으면 DBuffer pass가 만든 view 크기 셋이다.
        GraphTexture dbuffer[3] = {};
        if (drawMaterials && dbufferView) {
            if (dbufferDefaults[0].IsNull()) {
                const graphics::PixelFormat formats[] = {
                    RendererDBufferAFormat, RendererDBufferBFormat, RendererDBufferCFormat};
                const uint8 normalZero = 128;
                const uint8 texels[3][4] = {
                    {0, 0, 0, 255}, {normalZero, normalZero, normalZero, 255}, {0, 0, 0, 255}};
                for (usize index = 0; index < 3; ++index) {
                    graphics::TextureDesc defaultDesc;
                    defaultDesc.width = 1;
                    defaultDesc.height = 1;
                    defaultDesc.format = formats[index];
                    defaultDesc.usage = graphics::TextureUsage::Sampled;
                    auto texture = graph.CreateTexture(defaultDesc, "DBufferDefault");
                    if (!texture) {
                        return Result<void>::Failure(texture.Error());
                    }

                    if (auto uploaded = graph.UploadTexture(texture.Value(), 0,
                                                            Span<const uint8>(texels[index], 4));
                        !uploaded) {
                        return uploaded;
                    }

                    dbufferDefaults[index] = texture.Value();
                }
            }

            for (usize index = 0; index < 3; ++index) {
                dbuffer[index] = dbufferDefaults[index];
            }
        }

        const auto addScreenAo = [&](GraphTexture gbufferA,
                                     GraphTexture& screen) noexcept -> Result<void> {
            AmbientOcclusionPlan aoPlan;
            // 확산 간접광을 모으는 view에는 화면 AO가 없다(37.5m절 RDD82 — 간접광이 가림을 이미
            // 담는다).
            if (captureFaceView || gathersIndirect ||
                !PlanAmbientOcclusion(view.view.post, view.view.bufferSize, view.view.viewRectMin,
                                      view.view.renderSize, view.view.renderPath, aoPlan)) {
                return Result<void>::Success();
            }

            if (!deferred && !steadyPrepass) {
                // UE forward는 base pass 앞 HZB가 없으면 화면 AO가 없다(CL:539·649).
                if (!ambientOcclusionForwardPrepassReported_) {
                    Log::Info(LogRenderer,
                              "A Forward+ view enables ambient occlusion, but the depth prepass is "
                              "off; Forward+ screen AO needs the prepass HZB, so the view is drawn "
                              "without it");
                    ambientOcclusionForwardPrepassReported_ = true;
                }

                return Result<void>::Success();
            }

            if (!ambientOcclusionOpen_) {
                if (!ambientOcclusionMissingReported_) {
                    Log::Error(LogRenderer,
                               "A view enables ambient occlusion, but the engine shader set has no "
                               "ambient occlusion shaders (recook the engine shaders); the view is "
                               "drawn without screen AO");
                    ambientOcclusionMissingReported_ = true;
                }

                return Result<void>::Success();
            }

            if (platform::AtomicLoad(&ambientOcclusionBindFailures_) != 0) {
                // 앞 프레임 pass가 묶지 못했다(Error는 그때) — 같은 셰이더로는 다시 실패하므로 흰
                // AO다.
                if (!ambientOcclusionDisabledReported_) {
                    Log::Warning(LogRenderer,
                                 "Renderer ambient occlusion is off after a pass failed to bind; "
                                 "views are drawn without screen AO");
                    ambientOcclusionDisabledReported_ = true;
                }

                return Result<void>::Success();
            }

            if (aoRandom.IsNull()) {
                auto random = CreateAmbientOcclusionRandomTexture(graph, aoRandom_.View());
                if (!random) {
                    return Result<void>::Failure(random.Error());
                }

                aoRandom = random.Value();
            }

            AmbientOcclusionInputs ao;
            ao.depth = depth.Value();
            ao.gbufferA = gbufferA;
            ao.hzbFurthest = finalHzb.furthest;
            ao.randomNormals = aoRandom;
            ao.white = aoWhite;
            ao.plan = aoPlan;
            ao.view.viewRectMin = view.view.viewRectMin;
            ao.view.renderSize = view.view.renderSize;
            ao.view.unscaledSize = view.view.outputSize;
            ao.view.invTanHalfFov = view.view.invTanHalfFov[0];
            ao.view.temporalSampleIndex = view.view.temporalAA ? view.view.temporalSampleIndex : 0u;
            ao.view.viewToClip = view.view.viewToClip;
            ao.view.hzbSize = finalHzb.size;
            ao.post = &view.view.post;
            ao.frameIndex = view.view.frameIndex;
            // GTAO 시간 필터 입력(30.4절 RS7c3b — velocity는 historyReset view에 없다).
            ao.velocity = output.velocity;
            ao.clipToPrevClip = view.clipToPrevClip;
            if (aoPlan.gtao) {
                for (const GtaoHistoryEntry& entry : buffers.previousGtaoHistory) {
                    if (entry.view == view.view.id) {
                        auto history = graph.ImportTexture(entry.handle, "GtaoHistory");
                        if (!history) {
                            return Result<void>::Failure(history.Error());
                        }

                        ao.gtaoHistory = history.Value();
                        ao.gtaoHistoryExtent = entry.extent;
                        ao.gtaoHistoryRectMin = entry.rectMin;
                        ao.gtaoHistoryRectSize = entry.rectSize;
                    }
                }
            }

            ao.bindings = &bindings;
            ao.bindFailures = &ambientOcclusionBindFailures_;
            auto passes = AddAmbientOcclusionPasses(graph, cache, *shaders_, ambientOcclusion_, ao);
            if (!passes) {
                return Result<void>::Failure(passes.Error());
            }

            screen = passes.Value().screen;
            output.ambientOcclusionSetup[0] = passes.Value().setup[0];
            output.ambientOcclusionSetup[1] = passes.Value().setup[1];
            output.ambientOcclusionStep[0] = passes.Value().step[0];
            output.ambientOcclusionStep[1] = passes.Value().step[1];
            output.ambientOcclusionGtaoCombined = passes.Value().gtaoCombined;
            output.ambientOcclusionGtaoFiltered = passes.Value().gtaoFiltered;
            output.ambientOcclusionGtaoTemporal = passes.Value().gtaoTemporal;
            if (!passes.Value().gtaoTemporal.IsNull()) {
                // 목록이 자라지 못하면 export한 handle을 retire로 넘길 자리를 먼저 확보한다.
                if (auto reserved = retired.TryReserve(retired.Size() + 1); !reserved) {
                    return reserved;
                }

                auto historyHandle = graph.ExportTexture(passes.Value().gtaoTemporal);
                if (!historyHandle) {
                    return Result<void>::Failure(historyHandle.Error());
                }

                if (auto pushed = buffers.latestGtaoHistory.TryPushBack(
                        GtaoHistoryEntry{view.view.id, historyHandle.Value(), aoPlan.scene.extent,
                                         view.view.viewRectMin, view.view.renderSize});
                    !pushed) {
                    // 위에서 자리를 확보했다.
                    (void)retired.TryPushBack(historyHandle.Value());
                    return pushed;
                }
            }

            return Result<void>::Success();
        };
        // Forward+ screen-space 반사(34.2절 RS10d — UE MobileSSR forward 갈래): 설정이 켜진
        // Forward+ base pass가 view 상수 블록과 HZB·추적 색을 묶는다. HZB는 prepass 켬이면 이번
        // 프레임(base pass 앞), 끔이면 이전 프레임이다. 추적 색은 그 view의 이전 TAA history다. 그
        // 둘이 없거나 세기가 0이면 세기 0과 1×1 자리다(UE dummy).
        GraphTexture forwardSsrHzb{};
        GraphTexture forwardSsrColor{};
        ConstantBlock* forwardSsrBlock = nullptr;
        const auto prepareForwardSsr = [&]() noexcept -> Result<void> {
            const ScreenSpaceReflectionQuality quality = SelectScreenSpaceReflectionQuality(
                view.view.post, desc_.screenSpaceReflectionQuality);
            const float intensity =
                view.reflectionCapture
                    ? 0.0f
                    : ForwardScreenSpaceReflectionIntensityOf(
                          quality, view.view.post, desc_.forwardScreenSpaceReflectionIntensity,
                          view.view.temporalAA);
            ForwardScreenSpaceReflectionSetupInputs setupInputs;
            setupInputs.intensity = intensity;
            setupInputs.post = &view.view.post;
            setupInputs.temporalAA = view.view.temporalAA;
            setupInputs.frameIndex = view.view.frameIndex;
            setupInputs.clipToPrevClip = view.clipToPrevClip;
            if (intensity > 0.0f && !view.historyReset) {
                // 이전 TAA history(후처리 TAA가 같은 그래프 텍스처를 쓴다).
                for (const TemporalHistoryEntry& entry : buffers.previousTemporal) {
                    if (!(entry.view == view.view.id)) {
                        continue;
                    }

                    auto straight =
                        TraceTemporalHistory(graph, cache, entry, importedTemporalHistory);
                    if (!straight) {
                        return Result<void>::Failure(straight.Error());
                    }

                    if (straight.Value().color.IsNull()) {
                        continue;
                    }

                    forwardSsrColor = straight.Value().color;
                    setupInputs.historyExtent = straight.Value().extent;
                    setupInputs.historyRectMin = straight.Value().rectMin;
                    setupInputs.historyRectSize = straight.Value().rectSize;
                    setupInputs.historyPreExposure = entry.preExposure;
                }

                // SSR 입력 자리의 머티리얼이 만든 색(51.9.6절 PP6c)이 있으면 그것이 먼저다.
                for (const TemporalHistoryEntry& entry : buffers.previousSsrInput) {
                    if (!(entry.view == view.view.id)) {
                        continue;
                    }

                    auto custom = graph.ImportTexture(entry.handle, "ScreenSpaceReflectionInput");
                    if (!custom) {
                        return Result<void>::Failure(custom.Error());
                    }

                    auto straight = StraightenHistory(graph, cache, entry, custom.Value());
                    if (!straight) {
                        return Result<void>::Failure(straight.Error());
                    }

                    if (straight.Value().color.IsNull()) {
                        continue;
                    }

                    forwardSsrColor = straight.Value().color;
                    setupInputs.historyExtent = straight.Value().extent;
                    setupInputs.historyRectMin = straight.Value().rectMin;
                    setupInputs.historyRectSize = straight.Value().rectSize;
                    setupInputs.historyPreExposure = entry.preExposure;
                }

                if (prepass && !finalHzb.furthest.IsNull()) {
                    forwardSsrHzb = finalHzb.furthest;
                    setupInputs.hzbSize = finalHzb.size;
                    setupInputs.hzbViewSize = view.view.renderSize;
                } else if (!prepass && !previousHzb.IsNull()) {
                    // 이전 HZB는 크기가 같은 view에만 남는다(22.9.1절) — 이전 view 크기는 지금과
                    // 같다.
                    GraphImportOptions importOptions;
                    importOptions.mipLevels = HzbMipCountFor(previousHzb.size);
                    auto previous =
                        graph.ImportTexture(previousHzb.furthest, "HzbPrevious", importOptions);
                    if (!previous) {
                        return Result<void>::Failure(previous.Error());
                    }

                    forwardSsrHzb = previous.Value();
                    setupInputs.hzbSize = previousHzb.size;
                    setupInputs.hzbViewSize = view.view.renderSize;
                }
            }

            ForwardScreenSpaceReflectionSetup setup;
            if (!forwardSsrColor.IsNull() && !forwardSsrHzb.IsNull()) {
                setup = ComputeForwardScreenSpaceReflectionSetup(setupInputs);
            } else {
                forwardSsrColor = GraphTexture{};
                forwardSsrHzb = GraphTexture{};
            }

            if (forwardSsrColor.IsNull()) {
                auto empty = CreateScreenSpaceReflectionsEmptyTexture(graph);
                if (!empty) {
                    return Result<void>::Failure(empty.Error());
                }

                forwardSsrColor = empty.Value();
            }

            if (forwardSsrHzb.IsNull()) {
                graphics::TextureDesc desc;
                desc.width = 1;
                desc.height = 1;
                desc.format = graphics::PixelFormat::R32Float;
                desc.usage = graphics::TextureUsage::Sampled;
                auto empty = graph.CreateTexture(desc, "ForwardSsrHzbEmpty");
                if (!empty) {
                    return Result<void>::Failure(empty.Error());
                }

                const uint8 zero[4] = {};
                if (auto uploaded =
                        graph.UploadTexture(empty.Value(), 0, Span<const uint8>(zero, 4));
                    !uploaded) {
                    return uploaded;
                }

                forwardSsrHzb = empty.Value();
            }

            auto block = ForwardSsrConstantBlock(buffers, viewIndex);
            if (!block) {
                return Result<void>::Failure(block.Error());
            }

            if (auto set = block.Value()->SetStruct(ToShader(setup)); !set) {
                return set;
            }

            if (auto committed = block.Value()->Commit(device); !committed) {
                return committed;
            }

            forwardSsrBlock = block.Value();
            return Result<void>::Success();
        };
        // sky atmosphere(28.5절 RS5d2·53.6절 — base pass 앞, 두 경로): 장면 LUT 둘(장면에 한 번),
        // view LUT 둘이다. 머티리얼의 하늘 노드가 base pass부터 읽으므로 base pass 앞에서 만들고,
        // 하늘 pass는 물 뒤에 더한다. 대기가 없는 view는 1×1 검정과 빈 볼륨을 읽는다(상수의 꼭대기
        // 반경이 0이라 값을 쓰지 않는다).
        GraphTexture skyTransmittance{};
        GraphTexture skyViewLut{};
        GraphTexture skyDistantLight{};
        GraphTexture skyAerialPerspective{};
        // Mie·Rayleigh 분리 AP 볼륨(44.5f절 VC6a2 — 구름 추적만 읽는다)이다.
        GraphTexture skyAerialPerspectiveSeparated{};
        // 하늘 대기 pass 입력이다(44.5f절 VC6j — pass는 물 뒤에 더한다).
        SkyAtmospherePassInputs skyPass;
        bool skyPassWanted = false;
        if (drawMaterials && view.skyAtmosphere) {
            auto skyCopy = graph.Arena().TryNew<SharedConstantBindings>(bindings);
            if (!skyCopy) {
                return Result<void>::Failure(skyCopy.Error());
            }

            if (!skySceneLutsReady) {
                auto sceneLuts = AddSkyAtmosphereSceneLutPasses(graph, cache, *shaders_,
                                                                skyAtmosphere_, *skyCopy.Value());
                if (!sceneLuts) {
                    return Result<void>::Failure(sceneLuts.Error());
                }

                skySceneLuts = sceneLuts.Value();
                skySceneLutsReady = true;
            }

            // view LUT 둘과 하늘 pass는 대기 광원의 구름 그림자(44.5d절 VC4b5)와 광원 0 다중 산란의
            // 구름 sky AO(44.5e절 VC5b)를 곱한다.
            SkyAtmosphereCloudShadow skyCloudShadow;
            if (auto sampled = sampledCloudShadowMaps(skyCloudShadow.maps); !sampled) {
                return sampled;
            }

            if (auto sampled = sampledCloudSkyAoMap(skyCloudShadow.skyAo); !sampled) {
                return sampled;
            }

            auto skySampling = view.skyLutReadsPreviousShadow ? previousSkyShadowSamplingBuffer()
                                                              : cloudShadowSamplingBuffer();
            if (!skySampling) {
                return Result<void>::Failure(skySampling.Error());
            }

            skyCloudShadow.sampling = skySampling.Value();
            skyCloudShadow.opaqueLightData = lightGridOutput.lightDataView;
            skyCloudShadow.opaqueShadowAtlas = sampledAtlas;
            skyCloudShadow.opaqueVirtualShadows =
                view.skyLutReadsPreviousShadow ? previousVirtualShadows() : emptyVirtualShadows;
            // 구름 렌더 값의 공중 원근 Mie·Rayleigh 시작 거리 > 0이면 AP CS가 분리 볼륨도
            // 쓴다(44.5f절 VC6a2 — Renderer가 SkyAtmosphere 상수 마커를 같이 켠다).
            const bool separateMieRayleigh = (view.skyAtmosphereConstants.atmosphereFlags.x &
                                              SkyAtmosphereFlagSeparatedAerialPerspective) != 0u;
            auto viewLuts = AddSkyAtmosphereViewLutPasses(graph, cache, *shaders_, skyAtmosphere_,
                                                          skySceneLuts, *skyCopy.Value(),
                                                          skyCloudShadow, separateMieRayleigh);
            if (!viewLuts) {
                return Result<void>::Failure(viewLuts.Error());
            }

            output.skyTransmittanceLut = skySceneLuts.transmittance;
            output.skyMultiScatteringLut = skySceneLuts.multiScattering;
            output.skyDistantLightLut = skySceneLuts.distantSkyLight;
            skyTransmittance = skySceneLuts.transmittance;
            skyViewLut = viewLuts.Value().skyView;
            skyDistantLight = skySceneLuts.distantSkyLight;
            output.skyViewLut = viewLuts.Value().skyView;
            output.skyAerialPerspectiveVolume = viewLuts.Value().aerialPerspective;
            output.skyAerialPerspectiveSeparated = viewLuts.Value().aerialPerspectiveSeparated;
            skyAerialPerspective = viewLuts.Value().aerialPerspective;
            skyAerialPerspectiveSeparated = viewLuts.Value().aerialPerspectiveSeparated;
            if (view.skyAtmosphereMainPass) {
                SkyAtmospherePassInputs& skyInputs = skyPass;
                skyPassWanted = true;
                skyInputs.depth = depthAttachment;
                skyInputs.sampleCount = viewSamples;
                skyInputs.sceneLuts = skySceneLuts;
                skyInputs.viewLuts = viewLuts.Value();
                skyInputs.cloudShadowMaps[0] = skyCloudShadow.maps[0];
                skyInputs.cloudShadowMaps[1] = skyCloudShadow.maps[1];
                skyInputs.cloudSkyAoMap = skyCloudShadow.skyAo;
                skyInputs.opaqueLightData = skyCloudShadow.opaqueLightData;
                skyInputs.opaqueShadowAtlas = skyCloudShadow.opaqueShadowAtlas;
                skyInputs.viewRectMin = view.view.viewRectMin;
                skyInputs.renderSize = view.view.renderSize;
                skyInputs.bindings = skyCopy.Value();
                skyInputs.alphaBlend = SkyAtmosphereAlphaBlendFor(view.constants.viewFlags);
            }
        }

        if (drawMaterials && skyAerialPerspective.IsNull()) {
            if (skyBlackLut.IsNull()) {
                auto black = CreateSkyAtmosphereBlackLut(graph, "SkyBlackLut");
                if (!black) {
                    return Result<void>::Failure(black.Error());
                }

                skyBlackLut = black.Value();
            }

            if (auto empty = useSkyEmptyVolume(); !empty) {
                return empty;
            }

            skyTransmittance = skyBlackLut;
            skyViewLut = skyBlackLut;
            skyDistantLight = skyBlackLut;
            skyAerialPerspective = skyEmptyVolume;
        }

        // 머티리얼의 하늘 값(53.6절)과 specular profile(LayeredSurface 12.3절)을 읽는 메시 pass가
        // 묶는 LUT 셋, AP 볼륨, profile atlas다.
        const auto bindSkyValues = [&](MeshPassParameters& target,
                                       GraphPassAccesses& accesses) noexcept {
            target.skyTransmittanceLut.texture = skyTransmittance;
            target.skyViewLut.texture = skyViewLut;
            target.skyDistantLightLut.texture = skyDistantLight;
            target.aerialPerspectiveVolume.texture = skyAerialPerspective;
            target.forwardLight.specularProfileAtlas.texture = specularProfileAtlas;
            accesses.Texture(specularProfileAtlas, graphics::ResourceAccess::SrvGraphics)
                .Texture(skyAerialPerspective, graphics::ResourceAccess::SrvGraphics)
                .Texture(skyTransmittance, graphics::ResourceAccess::SrvGraphics);
            if (skyViewLut != skyTransmittance) {
                accesses.Texture(skyViewLut, graphics::ResourceAccess::SrvGraphics)
                    .Texture(skyDistantLight, graphics::ResourceAccess::SrvGraphics);
            }
        };

        // base pass(23.5절): 장면 색을 지우고 Draw section 전부를 머티리얼 셰이더로 그린다. prepass
        // 켬이면 깊이를 읽기만 하고(Load), 끔이면 깊이를 지우고 쓴다.
        // Deferred면 GBuffer base pass다(25.4절 — 색 타깃 SceneColor·A·B·C를 모두 0으로 지운다).
        // 다층 저장 view는 화소 데이터 단어 셋과 최상층 데이터를 색 타깃으로, 나머지를 저장
        // 이미지로 쓴다(LayeredSurface 8.6절). 저장 이미지 쓰기는 앞당긴 깊이 시험으로 거르므로
        // 그 view는 늘 prepass다. GBuffer A–D는 바로 뒤 해독 pass가 채운다(8.7절).
        // 하늘 메시(53.2절 FU2)는 같은 pass의 마지막 그리기다.
        const auto addBasePass = [&]() noexcept -> Result<void> {
            GraphPassAccesses baseAccesses(graph);
            // 대상·저장 크기를 정할 때는 하늘 묶음과 Polyte의 셰이딩 bin도 base 묶음으로 센다.
            const usize meshBatchCount = view.baseBatches.Size() + view.skyBatches.Size();
            const Span<const PolyteShadingBin> polyteBins = polyteTilePass.bins;
            const usize surfaceBatchCount = meshBatchCount + polyteBins.Size();
            auto surfaceBatchArray = graph.Arena().TryNewArray<InstanceBatch>(
                surfaceBatchCount > 0 ? surfaceBatchCount : 1u);
            if (!surfaceBatchArray) {
                return Result<void>::Failure(surfaceBatchArray.Error());
            }

            for (usize index = 0; index < polyteBins.Size(); ++index) {
                // GBuffer E를 붙일지는 라이트맵도 본다(ViewNeedsGBufferE).
                InstanceBatch& batch = surfaceBatchArray.Value()[meshBatchCount + index];
                batch.material = polyteBins[index].key.material;
                batch.lightmapAtlas = polyteBins[index].key.lightmapAtlas;
            }

            for (usize index = 0; index < meshBatchCount; ++index) {
                surfaceBatchArray.Value()[index] =
                    index < view.baseBatches.Size()
                        ? view.baseBatches[index]
                        : view.skyBatches[index - view.baseBatches.Size()];
            }

            const Span<const InstanceBatch> surfaceBatches(surfaceBatchArray.Value().Data(),
                                                           surfaceBatchCount);
            // GBuffer D는 이 view의 GBuffer PS 가운데 D를 쓰는 것이 있을 때만 붙인다(32.3절 RS9a1).
            // 다층 저장 view는 D 모델이 있을 때 해독 pass가 D를 쓴다. 지형 base 그리기도 센다.
            // view shading model mask(32.6.13절 RS9b2b — 재합성 pass 요구)다.
            output.shadingModelMask =
                deferred ? ViewShadingModelMask(device, surfaceBatches, view.terrainDraws.View(),
                                                layeredView)
                         : 0u;
            // E는 라이트맵이나 볼륨 정책으로 그릴 것이 있을 때 붙이고, 그때는 D 층도
            // 있다(30.6.7절 RS7e2b). 다층 저장 view는 화소 데이터 배열의 끝 장에 쓰고 해독 pass가
            // E로 푼다(30.7.6절).
            GBufferOptionalTargets gbufferTargets;
            gbufferTargets.staticShadow =
                deferred && ViewNeedsGBufferE(device, surfaceBatches, view.terrainDraws.View(),
                                              hasVolumeLightmap, layeredView);
            output.gbufferStaticShadow = gbufferTargets.staticShadow;
            output.gbufferCustomData =
                layeredView ? (output.shadingModelMask & GBufferCustomDataShadingModels) != 0
                            : deferred && ViewNeedsGBufferD(device, surfaceBatches,
                                                            view.terrainDraws.View());
            const bool gbufferD = gbufferTargets.staticShadow || output.gbufferCustomData;
            gbufferTargets.customData = gbufferD;
            // GBuffer 저장 view에는 DBuffer가 없어(Deferred decal은 GBuffer에 쓴다 — 30.5절)
            // 머티리얼 DBuffer 조회가 (0, 0, 0, 1)이다(28.7.2절 RS5f2b — UE r.DBuffer 0과 같다).
            // 조용히 그 값이 되지 않게 처음 하나를 알린다.
            if (!dbufferView && !deferredDBufferLookupReported_) {
                for (const InstanceBatch& batch : surfaceBatches) {
                    const RenderMaterial* table = renderer_->Materials().Find(batch.material);
                    if (table == nullptr || !table->traits.usesDBufferLookup) {
                        continue;
                    }

                    deferredDBufferLookupReported_ = true;
                    Log::Warning(
                        LogRenderer,
                        "DBuffer lookups are unavailable in Deferred GBuffer views; render "
                        "material {Index}:{Generation} reads (0, 0, 0, 1) (reported once)",
                        batch.material.slot.index, batch.material.slot.generation);
                    break;
                }
            }

            auto baseDraws = recordMaterialDraws(MeshPass::BasePass, view.baseBatches.View(),
                                                 baseAccesses, deferred, gbufferTargets);
            if (!baseDraws) {
                return Result<void>::Failure(baseDraws.Error());
            }

            // 지형 base 그리기(45.2.10절 TNR1b3b2, 간접은 45.2.12절 TNR1d1)다.
            TerrainDrawRequest terrainRequest;
            terrainRequest.group = TerrainPassGroup::Base;
            terrainRequest.items = view.terrainDraws.View();
            terrainRequest.blockStart = static_cast<uint32>(viewIndex) * terrainLodCells;
            terrainRequest.sampleCount = viewSamples;
            terrainRequest.viewConstantSamples = viewConstantSamples;
            terrainRequest.gbuffer = deferred;
            terrainRequest.attached = gbufferTargets;
            terrainRequest.layered = layeredView;
            terrainRequest.prepass = prepass;
            terrainRequest.phase = TerrainDrawPhase::Final;
            auto terrainBase = recordTerrain(terrainRequest, baseAccesses);
            if (!terrainBase) {
                return Result<void>::Failure(terrainBase.Error());
            }

            auto skyDraws = recordMaterialDraws(MeshPass::Sky, view.skyBatches.View(), baseAccesses,
                                                deferred, gbufferTargets);
            if (!skyDraws) {
                return Result<void>::Failure(skyDraws.Error());
            }

            // 지형은 하늘 앞에 그린다(하늘은 이 pass의 마지막 그리기다).
            const usize baseCount = baseDraws.Value().Size();
            const usize terrainCount = terrainBase.Value().Size();
            const usize baseDrawCount = baseCount + terrainCount + skyDraws.Value().Size();
            auto combinedDraws =
                joinDraws(baseDraws.Value(), terrainBase.Value(), skyDraws.Value());
            if (!combinedDraws) {
                return Result<void>::Failure(combinedDraws.Error());
            }

            DrawBatch* const surfaceDraws = combinedDraws.Value();
            auto baseArgs = makeIndirect(surfaceDraws, baseDrawCount, finalList.Value());
            if (!baseArgs) {
                return Result<void>::Failure(baseArgs.Error());
            }

            NoteTerrainIndirect(Span<const DrawBatch>(surfaceDraws + baseCount, terrainCount));
            output.baseIndirectArgs = baseArgs.Value();

            graphics::TextureDesc colorDesc;
            colorDesc.width = depthDesc.width;
            colorDesc.height = depthDesc.height;
            colorDesc.format = RendererSceneColorFormat;
            colorDesc.usage = SceneColorUsageFor(device, view, viewSamples);
            colorDesc.sampleCount = viewSamples;
            auto sceneColor =
                graph.CreateTexture(colorDesc, viewSamples > 1 ? "SceneColorMsaa" : "SceneColor");
            if (!sceneColor) {
                return Result<void>::Failure(sceneColor.Error());
            }

            // 이어서 그리는 Polyte base pass도 같은 대상을 쓴다.
            GraphColorTarget baseTargets[graphics::MaxColorTargets];
            uint32 baseTargetCount = 0;
            const auto addBaseTarget = [&](const GraphColorTarget& target) noexcept {
                baseAccesses.ColorTarget(target);
                baseTargets[baseTargetCount] = target;
                baseTargets[baseTargetCount].load = GraphLoadAction::Load;
                ++baseTargetCount;
            };

            GraphColorTarget colorTarget;
            colorTarget.texture = sceneColor.Value();
            colorTarget.clear = RendererSceneColorClear;
            addBaseTarget(colorTarget);
            LayeredSurfaceTargets layeredTargets;
            GraphTexture layeredDepthCopy{};
            if (layeredView) {
                const LayeredMaterialUse use =
                    ViewLayeredUse(device, surfaceBatches, view.terrainDraws.View());
                output.layeredClosures = use.closures;
                output.layeredWords = use.words;
                output.layeredClosureCount = use.closureCount;
                auto created =
                    CreateLayeredSurfaceTargets(graph,
                                                IntVec2(static_cast<int32>(depthDesc.width),
                                                        static_cast<int32>(depthDesc.height)),
                                                use.words, gbufferTargets.staticShadow);
                if (!created) {
                    return Result<void>::Failure(created.Error());
                }

                layeredTargets = created.Value();
                output.layeredSurface = layeredTargets.surface;
                output.layeredTopLayer = layeredTargets.topLayer;
                // 머리 단어와 최상층 데이터만 지운다. 나머지 단어는 머리가 있다고 할 때만 읽는다.
                for (uint32 word = 0; word < LayeredTargetWords; ++word) {
                    GraphColorTarget target;
                    target.texture = layeredTargets.surface;
                    target.slice = word;
                    target.load = word == 0 ? GraphLoadAction::Clear : GraphLoadAction::DontCare;
                    target.clear = graphics::ClearColor{0.0f, 0.0f, 0.0f, 0.0f};
                    addBaseTarget(target);
                }

                GraphColorTarget topTarget;
                topTarget.texture = layeredTargets.topLayer;
                topTarget.clear = graphics::ClearColor{0.0f, 0.0f, 0.0f, 0.0f};
                addBaseTarget(topTarget);
                // 정적 그림자 채널은 머리의 표지가 있는 화소에서만 읽으므로 지우지 않는다.
                if (gbufferTargets.staticShadow) {
                    GraphColorTarget shadowTarget;
                    shadowTarget.texture = layeredTargets.surface;
                    shadowTarget.slice = layeredTargets.staticShadowSlice;
                    shadowTarget.load = GraphLoadAction::DontCare;
                    addBaseTarget(shadowTarget);
                }

                baseAccesses.TextureView(layeredTargets.storage,
                                         graphics::ResourceAccess::UavGraphics);
                // PDO 머티리얼은 깊이 시험을 앞당길 수 없어 prepass 깊이 사본과 직접 비교한다.
                if (LayeredStorageNeedsDepthCopy(device, surfaceBatches,
                                                 view.terrainDraws.View())) {
                    auto copied = AddDepthToColorCopyPass(
                        graph, cache, *shaders_, msaaResolve_, depthAttachment,
                        IntVec2(static_cast<int32>(depthDesc.width),
                                static_cast<int32>(depthDesc.height)),
                        "LayeredPrepassDepth");
                    if (!copied) {
                        return Result<void>::Failure(copied.Error());
                    }

                    layeredDepthCopy = copied.Value();
                }
            }

            if (deferred) {
                const graphics::PixelFormat formats[] = {
                    RendererGBufferAFormat, RendererGBufferBFormat, RendererGBufferCFormat,
                    RendererGBufferDFormat};
                const char* names[] = {"GBufferA", "GBufferB", "GBufferC", "GBufferD"};
                GraphTexture* outputsOf[] = {&output.gbufferA, &output.gbufferB, &output.gbufferC,
                                             &output.gbufferD};
                const usize gbufferCount = gbufferD ? 4 : 3;
                for (usize index = 0; index < gbufferCount; ++index) {
                    graphics::TextureDesc gbufferDesc = colorDesc;
                    gbufferDesc.format = formats[index];
                    const bool isLayers = index == RendererGBufferDTarget - 1;
                    if (isLayers) {
                        gbufferDesc.dimension = graphics::TextureDimension::Texture2DArray;
                        gbufferDesc.arraySize = gbufferTargets.staticShadow ? 2 : 1;
                    }

                    auto texture = graph.CreateTexture(gbufferDesc, names[index]);
                    if (!texture) {
                        return Result<void>::Failure(texture.Error());
                    }

                    *outputsOf[index] = texture.Value();
                    if (layeredView) {
                        continue;
                    }

                    GraphColorTarget target;
                    target.texture = texture.Value();
                    target.clear = graphics::ClearColor{0.0f, 0.0f, 0.0f, 0.0f};
                    addBaseTarget(target);
                    if (isLayers && gbufferTargets.staticShadow) {
                        target.slice = GBufferStaticShadowLayer;
                        target.clear = graphics::ClearColor{1.0f, 1.0f, 1.0f, 1.0f};
                        addBaseTarget(target);
                    }
                }
            }

            GraphDepthTarget depthTarget;
            depthTarget.texture = depthAttachment;
            if (prepass || depthStarted) {
                // prepass가 있으면 깊이는 읽기만 하지만 decal 수신 스텐실을 쓰므로 attachment는
                // 쓰기 가능이다(UE DepthRead_StencilWrite — 장치에 깊이만 읽기 전용인 attachment가
                // 없다, 파이프라인이 깊이 쓰기를 끈다, 30.5절 RS7d0).
                depthTarget.depthLoad = GraphLoadAction::Load;
                depthTarget.stencilLoad = GraphLoadAction::Load;
            } else {
                depthTarget.clearDepth = 0.0f;
            }

            // view마다 광원 자원이 달라 파라미터 사본에 넣는다(24.5절 RS1d).
            MeshPassParameters* baseParameters = graph.AllocateParameters<MeshPassParameters>();
            if (baseParameters == nullptr) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            *baseParameters = *parameters;
            if (!layeredDepthCopy.IsNull()) {
                baseParameters->sceneDepth.texture = layeredDepthCopy;
            }

            baseParameters->sceneResources.instanceIndices.view = finalList.Value().listRead;
            baseParameters->forwardLight.lightData.view = lightGridOutput.lightDataView;
            baseParameters->forwardLight.lightGrid.view = lightGridOutput.gridView;
            baseParameters->forwardLight.shadowAtlas.texture = sampledAtlas;
            baseParameters->forwardLight.skyLightCube.texture = sky.cube;
            baseParameters->forwardLight.skyLightCube.sampler =
                SamplerOverride::Of(SkyLightCubeSampler());
            baseParameters->forwardLight.skyIrradiance.texture = sky.irradiance;
            baseParameters->forwardLight.reflectionCubeArray.texture = reflectionArray;
            baseParameters->forwardLight.reflectionCubeArray.sampler =
                SamplerOverride::Of(SkyLightCubeSampler());
            baseParameters->forwardLight.indirectOcclusion.texture = forwardIndirectOcclusion;
            baseParameters->forwardLight.indirectIrradiance.texture = viewIrradiance;
            baseParameters->forwardLight.subsurfaceProfileAtlas.texture = subsurfaceAtlas;
            baseParameters->forwardLight.toonProfileAtlas.texture = toonProfileAtlas;
            baseParameters->forwardLight.lightProfileAtlas.texture = sky.lightProfileAtlas;
            baseParameters->forwardLight.lightProfileAtlas.sampler =
                SamplerOverride::Of(LightProfileAtlasSampler());
            baseParameters->forwardLight.rectLightAtlas.texture = rectLightAtlas;
            baseParameters->forwardLight.rectLightAtlas.sampler =
                SamplerOverride::Of(RectLightAtlasSampler());
            if (dbufferView) {
                // DBuffer(30.5절 RS7d3 — decal에 응답하거나 조회하는 머티리얼만 읽는다)다.
                baseParameters->dbufferA.texture = dbuffer[0];
                baseParameters->dbufferB.texture = dbuffer[1];
                baseParameters->dbufferC.texture = dbuffer[2];
            }

            // baseParameters가 가리키는 자원을 읽는다고 선언한다(Polyte base pass도 같은 것을
            // 읽는다).
            const auto declareBaseReads = [&](GraphPassAccesses& accesses) noexcept {
                bindSkyValues(*baseParameters, accesses);
                accesses.Texture(viewIrradiance, graphics::ResourceAccess::SrvGraphics)
                    .Texture(sky.lightProfileAtlas, graphics::ResourceAccess::SrvGraphics)
                    .Texture(rectLightAtlas, graphics::ResourceAccess::SrvGraphics)
                    .Texture(sky.cube, graphics::ResourceAccess::SrvGraphics)
                    .Texture(sky.irradiance, graphics::ResourceAccess::SrvGraphics)
                    .Texture(reflectionArray, graphics::ResourceAccess::SrvGraphics)
                    .Texture(forwardIndirectOcclusion, graphics::ResourceAccess::SrvGraphics)
                    .Texture(subsurfaceAtlas, graphics::ResourceAccess::SrvGraphics)
                    .Texture(toonProfileAtlas, graphics::ResourceAccess::SrvGraphics)
                    .Texture(sampledAtlas, graphics::ResourceAccess::SrvGraphics)
                    .BufferView(instanceDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                    .BufferView(skinDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                    .BufferView(terrainDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                    .BufferView(particleDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                    .BufferView(morphDeltasView, graphics::ResourceAccess::SrvGraphics)
                    .BufferView(clothVerticesView, graphics::ResourceAccess::SrvGraphics)
                    .BufferView(finalList.Value().listRead, graphics::ResourceAccess::SrvGraphics)
                    .BufferView(lightGridOutput.lightDataView,
                                graphics::ResourceAccess::SrvGraphics)
                    .BufferView(lightGridOutput.gridView, graphics::ResourceAccess::SrvGraphics);
                if (dbufferView) {
                    for (const GraphTexture& texture : dbuffer) {
                        accesses.Texture(texture, graphics::ResourceAccess::SrvGraphics);
                    }
                }

                if (!layeredDepthCopy.IsNull()) {
                    accesses.Texture(layeredDepthCopy, graphics::ResourceAccess::SrvGraphics);
                }
            };
            declareBaseReads(baseAccesses);

            if (!deferred) {
                // 물체별 반투명 그림자 받기(52.12절 TLV6c4 — OpenGL ES 형식의 셰이더는
                // 읽지 않는다)다.
                if (auto used =
                        useTranslucentShadowAtlas(baseAccesses, baseParameters->translucentShadow);
                    !used) {
                    return used;
                }

                // Forward+ screen-space 반사(34.2절 RS10d — 설정을 켜고 컴파일한 머티리얼만
                // 읽는다).
                if (desc_.forwardScreenSpaceReflections) {
                    if (auto prepared = prepareForwardSsr(); !prepared) {
                        return prepared;
                    }

                    baseParameters->forwardSsrHzb.texture = forwardSsrHzb;
                    baseParameters->forwardSsrColor.texture = forwardSsrColor;
                    baseAccesses.Texture(forwardSsrHzb, graphics::ResourceAccess::SrvGraphics)
                        .Texture(forwardSsrColor, graphics::ResourceAccess::SrvGraphics);
                }
            }

            baseAccesses.DepthTarget(depthTarget);
            if (!baseArgs.Value().IsNull()) {
                baseAccesses.Buffer(baseArgs.Value(), graphics::ResourceAccess::IndirectArgs);
            }

            MeshPassRecord baseRecord = record;
            baseRecord.parameters = baseParameters;
            baseRecord.draws = Span<const DrawBatch>(surfaceDraws, baseDrawCount);
            baseRecord.failures = baseFailures.Value();
            baseRecord.passLabel = "base pass";
            if (layeredView) {
                baseRecord.writableTextures[0] = layeredTargets.storage;
                baseRecord.writableTextureCount = 1;
            }

            if (forwardSsrBlock != nullptr &&
                !baseRecord.bindings.Bind("ForwardScreenSpaceReflections", forwardSsrBlock)) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            if (auto added = graph.AddPass(BasePassName, GraphPassKind::Raster,
                                           GraphPassFlags::None, baseAccesses,
                                           [baseRecord](GraphPassContext& pass) noexcept {
                                               ExecuteMeshPass(pass, baseRecord);
                                           });
                !added) {
                return Result<void>::Failure(added.Error());
            }

            if (const polyte_bins::TilePassInputs* const tiles =
                    polyteBins.IsEmpty() ? nullptr : preparePolyteTiles()) {
                polyte_bins::TilePassInputs polyteTile = *tiles;
                polyteTile.parameters = baseParameters;
                PolyteBasePassInputs polyteBase;
                polyteBase.targets = Span<const GraphColorTarget>(baseTargets, baseTargetCount);
                polyteBase.layeredStorage = layeredTargets.storage;
                polyteBase.attached = gbufferTargets;
                if (hasVolumeLightmap) {
                    polyteBase.volumeLightmap = {buffers.volumeLightmap.GraphStack(),
                                                 buffers.volumeLightmap.GraphAmbient()};
                }

                GraphPassAccesses polyteAccesses(graph);
                declareMeshInputs(polyteAccesses);
                declareBaseReads(polyteAccesses);
                // 칠하지 못한 픽셀은 이 프레임에 검고, 다음 프레임부터 대체 메시로 그린다(PYD24).
                if (auto shaded = AddPolyteBasePass(sceneFrame, polyteTile, polyteBase,
                                                    polyteAccesses, importedTextures);
                    !shaded) {
                    renderer_->Polyte().MarkUnavailable(ErrorCodeName(shaded.Error()));
                }
            }

            if (layeredView) {
                const LayeredGBufferResolveInputs resolveInputs{
                    output.layeredSurface, output.layeredTopLayer, output.gbufferA,
                    output.gbufferB,       output.gbufferC,        output.gbufferD,
                    view.view.viewRectMin, view.view.renderSize,   gbufferTargets.staticShadow};
                if (auto resolved = AddLayeredGBufferResolvePass(
                        graph, cache, *shaders_, layeredGBufferResolve_, resolveInputs);
                    !resolved) {
                    return resolved;
                }
            }

            output.sceneColor = sceneColor.Value();
            // illuminance 계 stamp(51.4.5절 PP1e4 — UE StampDeferredDebugProbeMaterialPS, base pass
            // 바로 뒤·decal·조명 앞): 계 사각형을 흰 확산 표면으로 바꾸고 장면 색을 지운다. 법선은
            // dummy 대상(UE DummyGBufferNormalTexture)에 써 장면 법선을 둔다. 깊이는 읽기만 한다
            // (SV_Depth 0.999999 ≥ 장면 깊이인 픽셀 — UE CF_DepthNearOrEqual).
            if (!deferred || !ViewUsesIlluminanceMeter(view.view, captureFaceView)) {
                return Result<void>::Success();
            }

            const uint32 stampEntry = illuminanceMeterStampEntries_[gbufferD ? 1 : 0];
            if (stampEntry == NoShaderSetEntry) {
                if (!illuminanceMeterStampMissingReported_[gbufferD ? 1 : 0]) {
                    illuminanceMeterStampMissingReported_[gbufferD ? 1 : 0] = true;
                    Log::Error(LogRenderer,
                               "The engine shader set has no {Type} shader (an old cook); the "
                               "illuminance meter reads the scene without its white patch",
                               gbufferD ? IlluminanceMeterStampGBufferDPixelType.name
                                        : IlluminanceMeterStampPixelType.name);
                }

                return Result<void>::Success();
            }

            auto stampRequest =
                FullscreenPipelineRequest(*shaders_, stampEntry, RendererSceneColorFormat);
            if (!stampRequest) {
                return Result<void>::Failure(stampRequest.Error());
            }

            const graphics::PixelFormat stampFormats[] = {
                RendererGBufferAFormat, RendererGBufferBFormat, RendererGBufferCFormat,
                RendererGBufferDFormat};
            GraphicsPipelineRequest stampPipeline = stampRequest.Value();
            stampPipeline.state.colorTargetCount = gbufferD ? 5u : 4u;
            for (uint32 index = 1; index < stampPipeline.state.colorTargetCount; ++index) {
                stampPipeline.state.colorFormats[index] = stampFormats[index - 1];
            }

            stampPipeline.state.depthFormat = depthDesc.format;
            stampPipeline.state.depthStencil.depthTest = true;
            stampPipeline.state.depthStencil.depthWrite = false;
            stampPipeline.state.depthStencil.depthCompare = graphics::CompareFunction::GreaterEqual;
            stampPipeline.state.drawConstantBytes = sizeof(IlluminanceMeterStampConstants);
            graphics::TextureDesc dummyDesc = colorDesc;
            dummyDesc.format = RendererGBufferAFormat;
            auto dummyNormal = graph.CreateTexture(dummyDesc, "IlluminanceMeterDummyGBufferA");
            if (!dummyNormal) {
                return Result<void>::Failure(dummyNormal.Error());
            }

            const GraphTexture stampTargets[] = {sceneColor.Value(), dummyNormal.Value(),
                                                 output.gbufferB, output.gbufferC, output.gbufferD};
            GraphPassAccesses stampAccesses(graph);
            for (uint32 index = 0; index < stampPipeline.state.colorTargetCount; ++index) {
                GraphColorTarget target;
                target.texture = stampTargets[index];
                target.load = index == 1 ? GraphLoadAction::DontCare : GraphLoadAction::Load;
                stampAccesses.ColorTarget(target);
            }

            GraphDepthTarget stampDepth;
            stampDepth.texture = depthAttachment;
            stampDepth.depthLoad = GraphLoadAction::Load;
            stampDepth.stencilLoad = GraphLoadAction::Load;
            stampDepth.readOnly = true;
            stampAccesses.DepthTarget(stampDepth);
            // HDR 가시화가 시간 upsampling 뒤 출력 해상도에서 돌면 계 자리에 해상도 비를 곱한다
            // (UE ResolutionFractionAndInv — post 사슬의 upsampling 조건과 같다: 외부 어댑터 또는
            // MainUpsampling).
            const bool temporalOutput =
                TemporalOutputAtOutputSize(view.view.temporalAA, view.view.temporalUpsampling,
                                           buffers.temporalUpscalerViews.MethodOf(view.view.id) !=
                                               TemporalUpscalerMethod::Builtin);
            const IlluminanceMeterStamp stamp = ComputeIlluminanceMeterStamp(
                view.view.viewRectMin, view.view.renderSize,
                IlluminanceMeterResolutionFraction(temporalOutput, view.view.renderSize,
                                                   view.view.outputSize));
            IlluminanceMeterStampConstants stampConstants;
            stampConstants.meter = {stamp.centerX, stamp.centerY, stamp.halfSize,
                                    IlluminanceMeterStampDeviceZ};
            const graphics::Viewport stampViewport{static_cast<float>(view.view.viewRectMin.x),
                                                   static_cast<float>(view.view.viewRectMin.y),
                                                   static_cast<float>(view.view.renderSize.x),
                                                   static_cast<float>(view.view.renderSize.y),
                                                   0.0f,
                                                   1.0f};
            const graphics::ScissorRect stampScissor{static_cast<uint32>(view.view.viewRectMin.x),
                                                     static_cast<uint32>(view.view.viewRectMin.y),
                                                     static_cast<uint32>(view.view.renderSize.x),
                                                     static_cast<uint32>(view.view.renderSize.y)};
            auto stamped = graph.AddFullscreenPass(
                IlluminanceMeterStampPassName, GraphPassFlags::None, stampAccesses, cache,
                stampPipeline, [=](GraphPassContext& pass) noexcept {
                    graphics::CommandContext& commands = pass.Commands();
                    commands.SetViewport(stampViewport);
                    commands.SetScissor(stampScissor);
                    if (!commands.SetDrawConstants(graphics::DrawConstantBytes(stampConstants))) {
                        Log::Error(LogRenderer,
                                   "Renderer illuminance meter stamp constants could not be set");
                    }
                });
            return stamped ? Result<void>::Success() : Result<void>::Failure(stamped.Error());
        };

        // 마스크나 WPO 머티리얼의 셰이더로 그릴 Lightmap Density 묶음인가다(Ignis 14.19.3절). 그런
        // 머티리얼에 셰이더가 없으면(개발 전용 셰이더 없이 쿠킹) Error 한 번과 함께 엔진 셰이더로
        // 그린다(색은 맞고 구멍과 정점 이동이 빠진다). 준비하지 못한 머티리얼은 다른 pass처럼
        // 그리지 않는다(원인은 PrepareMaterial이 알린다).
        const auto drawsDensityWithMaterial = [&](const InstanceBatch& batch) noexcept {
            const RenderMaterial* table = renderer_->Materials().Find(batch.material);
            if (!materials || table == nullptr || !LightmapDensityMaterialNeeded(table->traits)) {
                return false;
            }

            MaterialGpu* const material = PrepareMaterial(device, batch.material);
            if (material == nullptr) {
                return true;
            }

            const Optional<DeformedMeshInput> deformedInput =
                DeformedInputOf(batch, renderer_->Meshes().Find(batch.mesh));
            const MaterialGpu* const passes =
                deformedInput.HasValue()
                    ? material->deformed[static_cast<uint32>(deformedInput.Value())].Get()
                    : material;

            if (passes != nullptr && passes->hasLightmapDensity) {
                return true;
            }

            ReportLightmapDensityMissing(*material);

            return false;
        };

        // 보기 모드 pass(42.5c절 RN6c — UE Wireframe base pass, Ignis 14.19.3절 — UE Lightmap
        // Density): 장면 색과 깊이를 지우고 그 모드의 묶음을 깊이 시험·쓰기와 함께 그린다.
        // Wireframe은 WPO section, Lightmap Density는 마스크나 WPO section이 머티리얼 셰이더이고
        // 나머지는 엔진 셰이더다(간추리지 않은 인스턴스 목록 — 투명과 같다).
        const auto addViewModePass = [&]() noexcept -> Result<void> {
            const bool densityView = view.view.lightmapDensity;
            const MeshPass modePass = densityView ? MeshPass::LightmapDensity : MeshPass::Wireframe;
            // Lightmap Density 셰이더가 없는 집합이면 렌더러가 view를 Lit으로 바꿨다.
            const bool engineOpen = densityView ? HasLightmapDensityShaders() : wireframeOpen_;
            const PassShaders& engineShaders =
                densityView ? lightmapDensityShaders_[0] : wireframeShaders_;
            if (!densityView && !wireframeOpen_ && !wireframeMissingReported_) {
                wireframeMissingReported_ = true;
                Log::Error(LogRenderer, "The engine shader set has no Wireframe shaders (an old "
                                        "cook); Wireframe views are drawn without meshes");
            }

            GraphPassAccesses modeAccesses(graph);
            Array<InstanceBatch> engineBatches(*allocator_);
            Array<InstanceBatch> materialBatches(*allocator_);
            const Span<const InstanceBatch> modeBatches =
                densityView ? view.lightmapDensityBatches.View() : view.wireframeBatches.View();
            for (const InstanceBatch& batch : modeBatches) {
                const bool withMaterial =
                    densityView ? drawsDensityWithMaterial(batch) : !batch.material.IsNull();
                Array<InstanceBatch>& target = withMaterial ? materialBatches : engineBatches;
                if (auto pushed = target.TryPushBack(batch); !pushed) {
                    return Result<void>::Failure(pushed.Error());
                }
            }

            Span<const DrawBatch> engineDraws;
            if (engineOpen) {
                auto recorded = recordDraws(modePass, engineBatches.View(), modeAccesses);
                if (!recorded) {
                    return Result<void>::Failure(recorded.Error());
                }

                engineDraws = recorded.Value();
            }

            Span<const DrawBatch> materialDraws;
            if (materials && !materialBatches.IsEmpty()) {
                auto recorded = recordMaterialDraws(modePass, materialBatches.View(), modeAccesses);
                if (!recorded) {
                    return Result<void>::Failure(recorded.Error());
                }

                materialDraws = recorded.Value();
            }

            // 지형 Wireframe(45.2.10절 TNR1b3b2 — 위치 전용은 엔진 지형 셋, WPO는 머티리얼)이나
            // Lightmap Density(Ignis 14.19.3절 — 라이트맵을 받지 않는 색)다.
            TerrainDrawRequest terrainRequest;
            terrainRequest.group =
                densityView ? TerrainPassGroup::LightmapDensity : TerrainPassGroup::Wireframe;
            terrainRequest.items = view.terrainDraws.View();
            terrainRequest.blockStart = static_cast<uint32>(viewIndex) * terrainLodCells;
            terrainRequest.sampleCount = viewSamples;
            terrainRequest.viewConstantSamples = viewConstantSamples;
            auto terrainDraws = recordTerrain(terrainRequest, modeAccesses);
            if (!terrainDraws) {
                return Result<void>::Failure(terrainDraws.Error());
            }

            const usize drawCount =
                engineDraws.Size() + materialDraws.Size() + terrainDraws.Value().Size();
            auto draws = graph.Arena().TryNewArray<DrawBatch>(drawCount + 1);
            MeshPassParameters* modeParameters = graph.AllocateParameters<MeshPassParameters>();
            auto modeFailures = graph.Arena().TryNew<PassFailures>();
            if (!draws || modeParameters == nullptr || !modeFailures) {
                return Result<void>::Failure(!draws ? draws.Error() : ErrorCode::OutOfMemory);
            }

            for (usize index = 0; index < engineDraws.Size(); ++index) {
                draws.Value()[index] = engineDraws[index];
            }

            for (usize index = 0; index < materialDraws.Size(); ++index) {
                draws.Value()[engineDraws.Size() + index] = materialDraws[index];
            }

            for (usize index = 0; index < terrainDraws.Value().Size(); ++index) {
                draws.Value()[engineDraws.Size() + materialDraws.Size() + index] =
                    terrainDraws.Value()[index];
            }

            graphics::TextureDesc colorDesc;
            colorDesc.width = depthDesc.width;
            colorDesc.height = depthDesc.height;
            colorDesc.format = RendererSceneColorFormat;
            colorDesc.usage = SceneColorUsageFor(device, view, viewSamples);
            colorDesc.sampleCount = viewSamples;
            auto sceneColor =
                graph.CreateTexture(colorDesc, viewSamples > 1 ? "SceneColorMsaa" : "SceneColor");
            if (!sceneColor) {
                return Result<void>::Failure(sceneColor.Error());
            }

            // Lightmap Density의 빈 배경은 검정이다(UE).
            const LinearColor background =
                densityView ? LinearColor{0.0f, 0.0f, 0.0f, 1.0f} : view.view.wireframeBackground;
            GraphColorTarget colorTarget;
            colorTarget.texture = sceneColor.Value();
            colorTarget.clear = graphics::ClearColor{background.r, background.g, background.b,
                                                     RendererSceneColorClear.a};
            GraphDepthTarget depthTarget;
            depthTarget.texture = depthAttachment;
            depthTarget.clearDepth = 0.0f;
            *modeParameters = *parameters;
            if (densityView) {
                modeParameters->lightmapTexelMarks.view = lightmapTexelMarks;
                modeAccesses.BufferView(lightmapTexelMarks, graphics::ResourceAccess::SrvGraphics);
            }

            modeAccesses.ColorTarget(colorTarget)
                .DepthTarget(depthTarget)
                .BufferView(instanceDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(skinDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(terrainDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(particleDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(morphDeltasView, graphics::ResourceAccess::SrvGraphics)
                .BufferView(clothVerticesView, graphics::ResourceAccess::SrvGraphics)
                .BufferView(parameters->sceneResources.instanceIndices.view,
                            graphics::ResourceAccess::SrvGraphics);
            MeshPassRecord modeRecord = record;
            modeRecord.slotMap = engineShaders.slotMap;
            modeRecord.resourceMap = engineShaders.resourceMap.Get();
            modeRecord.parameters = modeParameters;
            modeRecord.draws = Span<const DrawBatch>(draws.Value().Data(), drawCount);
            modeRecord.failures = modeFailures.Value();
            modeRecord.passLabel = PositionPassLabel(modePass);
            if (auto added =
                    graph.AddPass(densityView ? LightmapDensityPassName : WireframePassName,
                                  GraphPassKind::Raster, GraphPassFlags::None, modeAccesses,
                                  [modeRecord](GraphPassContext& pass) noexcept {
                                      ExecuteMeshPass(pass, modeRecord);
                                  });
                !added) {
                return Result<void>::Failure(added.Error());
            }

            output.sceneColor = sceneColor.Value();
            return Result<void>::Success();
        };

        // Stationary Light Overlap(Ignis 14.19.4절): depth prepass의 깊이에서 광원을 센다.
        const auto addStationaryLightOverlap = [&]() noexcept -> Result<void> {
            const RenderLightTable& lights = renderScene->Lights();
            const bool isListMissing = !lights.HasStationaryLightOverlap();
            if (isListMissing && !buffers.stationaryLightOverlapMissingReported) {
                Log::Warning(LogRenderer,
                             "The scene has no stationary light overlap list (only the editor "
                             "provides it); Stationary Light Overlap views stay black (scene "
                             "{Session}:{Index})",
                             buffers.scene.session, buffers.scene.index);
            }

            buffers.stationaryLightOverlapMissingReported = isListMissing;

            graphics::TextureDesc colorDesc;
            colorDesc.width = depthDesc.width;
            colorDesc.height = depthDesc.height;
            colorDesc.format = RendererSceneColorFormat;
            colorDesc.usage = SceneColorUsageFor(device, view, viewSamples);
            auto sceneColor = graph.CreateTexture(colorDesc, "SceneColor");
            if (!sceneColor) {
                return Result<void>::Failure(sceneColor.Error());
            }

            StationaryLightOverlapInputs inputs;
            inputs.sceneColor = sceneColor.Value();
            inputs.depth = depth.Value();
            inputs.bindings = &bindings;
            inputs.viewRectMin = view.view.viewRectMin;
            inputs.renderSize = view.view.renderSize;
            inputs.cameraLocation = view.view.cameraLocation;
            inputs.hasLights = lights.HasStationaryLightOverlap();
            inputs.lights = lights.StationaryLightOverlap();
            output.sceneColor = sceneColor.Value();
            return AddStationaryLightOverlapPass(graph, cache, *shaders_, stationaryLightOverlap_,
                                                 inputs);
        };

        // custom depth, 집기, 선택을 Polyte로 그리는 물체다(Docs/Design/Polyte 5.8.3절). 목록은
        // 처음 쓰는 pass가 만들고, 보통 메시의 pass 뒤에 같은 대상에 잇는다. 그리지 못하면 이
        // 프레임에는 빠지고 다음 프레임부터 대체 메시로 그린다(PYD24).
        PolyteListPlan polyteViewPlan(*allocator_);
        bool polyteViewPlanMade = false;
        const auto addPolyteViewList = [&](PolyteViewListInputs inputs) noexcept {
            if (!view.polyteLists.Has(inputs.use)) {
                return;
            }

            if (!polyteViewPlanMade) {
                polyteViewPlanMade = true;
                if (auto planned =
                        PreparePolyteViewLists(sceneFrame, view, polyteScene, polyteViewPlan);
                    !planned) {
                    renderer_->Polyte().MarkUnavailable(ErrorCodeName(planned.Error()));
                }
            }

            if (polyteViewPlan.IsEmpty()) {
                return;
            }

            inputs.parameters = parameters;
            inputs.sections = polyteSections;
            GraphPassAccesses accesses(graph);
            declareMeshInputs(accesses);
            accesses.BufferView(instanceDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(skinDataView.Value(), graphics::ResourceAccess::SrvGraphics);
            if (auto added = AddPolyteViewList(sceneFrame, view.polyteLists, polyteViewPlan, inputs,
                                               accesses, importedTextures);
                !added) {
                renderer_->Polyte().MarkUnavailable(ErrorCodeName(added.Error()));
            }
        };

        // custom depth 묶음을 장면과 따로 된 1표본 깊이에 그리고 그 깊이를 준다. 그릴 것이 없으면
        // clearsWhenEmpty일 때만 빈 깊이를 만들고, 아니면 null이다.
        const auto addSeparateDepthPass =
            [&](TraceScopeName& name, const char* textureName, const char* label,
                const Array<InstanceBatch>& engineBatches,
                const Array<InstanceBatch>& materialBatches,
                const SharedConstantBindings& passBindings,
                bool clearsWhenEmpty) noexcept -> Result<GraphTexture> {
            GraphPassAccesses accesses(graph);
            // 이 pass의 View 블록과 대상은 1표본이다(머티리얼 pass 표본 수 검사 — 31.10절 RS8c1).
            const uint32 sceneConstantSamples = viewConstantSamples;
            viewConstantSamples = 1;
            auto engineDraws = recordDraws(MeshPass::CustomDepth, engineBatches.View(), accesses);
            auto materialDraws = Result<Span<const DrawBatch>>::Success({});
            if (engineDraws && materials && !materialBatches.IsEmpty()) {
                materialDraws =
                    recordMaterialDraws(MeshPass::CustomDepth, materialBatches.View(), accesses);
            }

            viewConstantSamples = sceneConstantSamples;
            if (!engineDraws || !materialDraws) {
                return Result<GraphTexture>::Failure(!engineDraws ? engineDraws.Error()
                                                                  : materialDraws.Error());
            }

            const usize engineCount = engineDraws.Value().Size();
            const usize drawCount = engineCount + materialDraws.Value().Size();
            if (drawCount == 0 && !clearsWhenEmpty) {
                return Result<GraphTexture>::Success(GraphTexture{});
            }

            auto draws = graph.Arena().TryNewArray<DrawBatch>(drawCount + 1);
            auto failures = graph.Arena().TryNew<PassFailures>();
            if (!draws || !failures) {
                return Result<GraphTexture>::Failure(!draws ? draws.Error()
                                                            : ErrorCode::OutOfMemory);
            }

            for (usize index = 0; index < engineCount; ++index) {
                draws.Value()[index] = engineDraws.Value()[index];
            }

            for (usize index = engineCount; index < drawCount; ++index) {
                draws.Value()[index] = materialDraws.Value()[index - engineCount];
            }

            auto separateDepth = graph.CreateTexture(depthDesc, textureName);
            if (!separateDepth) {
                return separateDepth;
            }

            GraphDepthTarget depthTarget;
            depthTarget.texture = separateDepth.Value();
            depthTarget.clearDepth = 0.0f;
            accesses.DepthTarget(depthTarget)
                .BufferView(instanceDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(skinDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(terrainDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(particleDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(morphDeltasView, graphics::ResourceAccess::SrvGraphics)
                .BufferView(clothVerticesView, graphics::ResourceAccess::SrvGraphics)
                .BufferView(parameters->sceneResources.instanceIndices.view,
                            graphics::ResourceAccess::SrvGraphics);
            MeshPassRecord depthRecord = record;
            depthRecord.bindings = passBindings;
            depthRecord.draws = Span<const DrawBatch>(draws.Value().Data(), drawCount);
            depthRecord.failures = failures.Value();
            depthRecord.passLabel = label;
            if (auto added =
                    graph.AddPass(name, GraphPassKind::Raster, GraphPassFlags::None, accesses,
                                  [depthRecord](GraphPassContext& pass) noexcept {
                                      ExecuteMeshPass(pass, depthRecord);
                                  });
                !added) {
                return Result<GraphTexture>::Failure(added.Error());
            }

            return separateDepth;
        };

        // custom depth(51.9.5절 PP6b — UE FCustomDepthPassMeshProcessor): 켠 물체를 장면과 따로 된
        // 1표본 깊이·스텐실에 그린다. 장면 깊이와 비교하지 않고 간추리지 않으므로 가려진 물체도
        // 남는다. 켠 물체가 이 view에 없으면 pass가 없다(읽는 쪽은 빈 1×1).
        const auto addCustomDepthPass = [&]() noexcept -> Result<void> {
            if (view.customDepthBatches.IsEmpty() &&
                !view.polyteLists.Has(PolyteListUse::CustomDepth)) {
                return Result<void>::Success();
            }

            auto customBlock = CustomDepthViewConstantBlock(buffers, viewIndex);
            if (!customBlock) {
                return Result<void>::Failure(customBlock.Error());
            }

            ViewConstants customConstants;
            MakeCustomDepthViewConstants(view.view, view.constants, customConstants);
            if (auto set = customBlock.Value()->SetStruct(customConstants); !set) {
                return set;
            }

            if (auto committed = customBlock.Value()->Commit(device); !committed) {
                return committed;
            }

            SharedConstantBindings customBindings(*slots_);
            if (!customBindings.Bind("View", customBlock.Value()) ||
                !customBindings.Bind("Scene", buffers.sceneConstants.Get()) ||
                !customBindings.Bind("SkyLight", sky.constants)) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            Array<InstanceBatch> engineBatches(*allocator_);
            Array<InstanceBatch> materialBatches(*allocator_);
            for (const InstanceBatch& batch : view.customDepthBatches.View()) {
                // 지형 묶음은 엔진 셰이더로 그려도 지형 기록이 만든다(37.5s절 6).
                Array<InstanceBatch>& target =
                    batch.material.IsNull() && batch.terrainRow == NoTerrainRow ? engineBatches
                                                                                : materialBatches;
                if (auto pushed = target.TryPushBack(batch); !pushed) {
                    return Result<void>::Failure(pushed.Error());
                }
            }

            customDepthWritesStencil = CustomDepthWritesStencil(view.view.customDepthSettings);
            auto customDepth = addSeparateDepthPass(
                CustomDepthPassName, "CustomDepth", PositionPassLabel(MeshPass::CustomDepth),
                engineBatches, materialBatches, customBindings, true);
            customDepthWritesStencil = false;
            if (!customDepth) {
                return Result<void>::Failure(customDepth.Error());
            }

            PolyteViewListInputs polyteCustomDepth;
            polyteCustomDepth.use = PolyteListUse::CustomDepth;
            polyteCustomDepth.bindings = &customBindings;
            polyteCustomDepth.viewport = record.viewport;
            polyteCustomDepth.scissor = record.scissor;
            polyteCustomDepth.depth = customDepth.Value();
            polyteCustomDepth.writesStencil =
                CustomDepthWritesStencil(view.view.customDepthSettings);
            addPolyteViewList(polyteCustomDepth);
            output.customDepth = customDepth.Value();
            return Result<void>::Success();
        };
        const bool customDepthBeforeBase =
            CustomDepthBeforeBasePass(view.view.customDepthSettings, dbufferDecals);
        // scene 공급 pass(물·투명·굴절 누적)에 custom depth·stencil을 묶는다(51.9.5절 PP6b).
        // usedSceneTextures는 그 pass 머티리얼들의 id 집합이다 — 읽지 않으면 빈 1×1이다. texture
        // view가 없는 장치는 처음 읽는 pass 앞에서 스텐실을 한 번 옮긴다.
        GraphTextureView customStencilView{};
        // 깊이 텍스처의 스텐실을 셰이더가 읽는 view다(값은 G 채널). texture view가 없는 장치에 복사
        // 셰이더가 없으면 null이다.
        const auto stencilReadView = [&](GraphTexture source) noexcept -> Result<GraphTextureView> {
            const bool copies = !device.Caps().features.textureViewRanges;
            if (copies && !customStencilCopy_.pixel.IsOpen()) {
                if (!customStencilCopyMissingReported_) {
                    customStencilCopyMissingReported_ = true;
                    Log::Error(LogRenderer,
                               "CustomStencilCopyPixel is missing from the engine shader set "
                               "(recook the engine shaders); materials read custom stencil 0 and "
                               "responsive anti-aliasing is off on this device (reported once)");
                }

                return Result<GraphTextureView>::Success(GraphTextureView{});
            }

            auto stencil = CreateCustomStencilView(graph, source);
            if (stencil && copies) {
                stencil = AddCustomStencilCopyPass(graph, cache, *shaders_, customStencilCopy_,
                                                   stencil.Value(),
                                                   IntVec2(static_cast<int32>(depthDesc.width),
                                                           static_cast<int32>(depthDesc.height)));
            }

            return stencil;
        };
        const auto bindCustomDepth = [&](MeshPassParameters& target, GraphPassAccesses& accesses,
                                         uint32 usedSceneTextures) noexcept -> Result<void> {
            const bool available = !output.customDepth.IsNull();
            GraphTexture depthTexture = output.customDepth;
            if (!available || !SceneTexturesReadCustomDepth(usedSceneTextures)) {
                if (auto black = sceneColorCopyBlackOf(); !black) {
                    return black;
                }

                depthTexture = sceneColorCopyBlack;
            }

            bool readsStencil = available && SceneTexturesReadCustomStencil(usedSceneTextures);
            if (readsStencil && customStencilView.IsNull()) {
                auto stencil = stencilReadView(output.customDepth);
                if (!stencil) {
                    return Result<void>::Failure(stencil.Error());
                }

                customStencilView = stencil.Value();
                readsStencil = !customStencilView.IsNull();
            }

            if (!readsStencil && emptyCustomStencil.IsNull()) {
                auto empty = CreateEmptyCustomStencil(graph);
                if (!empty) {
                    return Result<void>::Failure(empty.Error());
                }

                emptyCustomStencil = empty.Value();
            }

            target.sceneCustomDepth.texture = depthTexture;
            target.sceneCustomStencil.view = readsStencil ? customStencilView : emptyCustomStencil;
            accesses.Texture(depthTexture, graphics::ResourceAccess::SrvGraphics)
                .TextureView(target.sceneCustomStencil.view, graphics::ResourceAccess::SrvGraphics);
            return Result<void>::Success();
        };
        // scene texture GBuffer A–D·화면 AO(28.7.1절 RS5f2a)를 scene 공급 pass(투명·굴절 누적)에
        // 묶는다. Deferred view는 그 view의 GBuffer(D가 없으면 1×1 검정)이고 Forward+ view는 1×1
        // 검정이다 — 셰이더가 늘 해독해 UE SystemTextures.Black 대체 값이 된다. AO는 그 view의 화면
        // AO(Deferred는 AO decal 뒤 최종 값), 없으면 흰 1×1이다. 모두 정수 Load다. pass의 어떤
        // 머티리얼도 GBuffer id(AO id)를 읽지 않으면 대체 자원을 묶는다(값은 쓰이지 않는다).
        const auto bindSceneTextures = [&](MeshPassParameters& target, GraphPassAccesses& accesses,
                                           bool gbufferReads, bool aoReads,
                                           uint32 usedSceneTextures) noexcept -> Result<void> {
            if (auto black = sceneColorCopyBlackOf(); !black) {
                return black;
            }

            // D는 배열 텍스처라 대체 값도 배열이다.
            if (gbufferDEmpty.IsNull()) {
                auto empty = CreateGBufferDEmptyTexture(graph);
                if (!empty) {
                    return Result<void>::Failure(empty.Error());
                }

                gbufferDEmpty = empty.Value();
            }

            const bool gbuffer4 = deferred && gbufferReads;
            const GraphTexture gbuffer[] = {gbuffer4 ? output.gbufferA : sceneColorCopyBlack,
                                            gbuffer4 ? output.gbufferB : sceneColorCopyBlack,
                                            gbuffer4 ? output.gbufferC : sceneColorCopyBlack,
                                            gbuffer4 && !output.gbufferD.IsNull() ? output.gbufferD
                                                                                  : gbufferDEmpty};
            target.sceneGBufferA.texture = gbuffer[0];
            target.sceneGBufferB.texture = gbuffer[1];
            target.sceneGBufferC.texture = gbuffer[2];
            target.sceneGBufferD.texture = gbuffer[3];
            target.sceneAmbientOcclusion.texture =
                !aoReads || output.screenAmbientOcclusion.IsNull() ? aoWhite
                                                                   : output.screenAmbientOcclusion;
            for (const GraphTexture& texture : gbuffer) {
                accesses.Texture(texture, graphics::ResourceAccess::SrvGraphics);
            }

            accesses.Texture(target.sceneAmbientOcclusion.texture,
                             graphics::ResourceAccess::SrvGraphics);
            return bindCustomDepth(target, accesses, usedSceneTextures);
        };

        // 깊이를 attachment로 묶은 pass가 읽을 장면 깊이다(53.7절 FU7). OpenGL 계열에서 두 텍스처가
        // 같으면 R32Float 사본이다. 스텐실을 쓰느라 쓰기로 묶은 pass(attachedWritable)는 어디서나
        // 사본이다. 깊이를 쓰는 pass 뒤에는 depthReadCopy를 비워 다시 만들게 한다.
        GraphTexture depthReadCopy{};
        const auto readableDepth = [&](GraphTexture attached, GraphTexture& read,
                                       bool attachedWritable = false) noexcept -> Result<void> {
            read = depth.Value();
            const bool same = attached == read;
            if (!(same && attachedWritable) &&
                !SceneDepthReadNeedsCopy(device.Info().backend, same)) {
                return Result<void>::Success();
            }

            if (depthReadCopy.IsNull()) {
                auto copied = AddDepthToColorCopyPass(graph, cache, *shaders_, msaaResolve_, read,
                                                      IntVec2(static_cast<int32>(depthDesc.width),
                                                              static_cast<int32>(depthDesc.height)),
                                                      "SceneDepthReadCopy");
                if (!copied) {
                    return Result<void>::Failure(copied.Error());
                }

                depthReadCopy = copied.Value();
            }

            read = depthReadCopy;
            return Result<void>::Success();
        };
        // 이 view의 투명 pass가 responsive AA bit를 썼는가(53.8절 FU8)다.
        bool responsiveStencilWritten = false;
        // screenAmbientOcclusion은 AmbientOcclusion stage만 쓴다.
        const auto addDecals =
            [&](DecalRenderStage stage,
                GraphTexture screenAmbientOcclusion = {}) noexcept -> Result<void> {
            DecalStageInputs decalInputs;
            decalInputs.stage = stage;
            decalInputs.decals = viewDecals.View();
            decalInputs.view = &view.view;
            decalInputs.bindings = &bindings;
            decalInputs.sceneParameters = parameters;
            decalInputs.sceneColor = output.sceneColor;
            decalInputs.gbufferA = output.gbufferA;
            decalInputs.gbufferB = output.gbufferB;
            decalInputs.gbufferC = output.gbufferC;
            decalInputs.dbufferA = dbuffer[0];
            decalInputs.dbufferB = dbuffer[1];
            decalInputs.dbufferC = dbuffer[2];
            decalInputs.screenAmbientOcclusion = screenAmbientOcclusion;
            // DBuffer는 1표본 대상이라 resolve된 깊이를 attachment로도 쓴다(UE도 resolve 깊이).
            const bool singleSample = stage == DecalRenderStage::BeforeBasePass;
            decalInputs.depthTarget = singleSample ? depth.Value() : depthAttachment;
            decalInputs.sampleCount = singleSample ? 1u : viewSamples;
            bool drawsStage = false;
            uint32 usedSceneTextures = 0;
            for (const ViewDecal& decal : viewDecals.View()) {
                if (!DecalStageCompatible(decal.desc, stage)) {
                    continue;
                }

                drawsStage = true;
                if (const RenderMaterial* table = renderer_->Materials().Find(decal.material)) {
                    usedSceneTextures |= table->traits.usedSceneTextures;
                    decalInputs.readsScene =
                        decalInputs.readsScene ||
                        material::HasFeature(table->traits.pixelFeatures,
                                             material::MaterialContextFeature::Scene);
                }
            }

            if (!drawsStage) {
                return Result<void>::Success();
            }

            if (auto readable = readableDepth(decalInputs.depthTarget, decalInputs.depthRead);
                !readable) {
                return readable;
            }

            if (decalInputs.readsScene) {
                MeshPassParameters* decalParameters =
                    graph.AllocateParameters<MeshPassParameters>();
                if (decalParameters == nullptr) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }

                *decalParameters = *parameters;
                // 접근 선언은 AddDecalStage가 구간마다 한다. 여기서는 자원만 고른다.
                GraphPassAccesses chosen(graph);
                if (auto bound = bindCustomDepth(*decalParameters, chosen, usedSceneTextures);
                    !bound) {
                    return bound;
                }

                if (auto black = sceneColorCopyBlackOf(); !black) {
                    return black;
                }

                decalParameters->sceneGBufferA.texture = sceneColorCopyBlack;
                decalInputs.sceneParameters = decalParameters;
                decalInputs.readsWorldNormal = SceneTexturesReadGBuffer(usedSceneTextures);
                const bool readsCustomDepth = SceneTexturesReadCustomDepth(usedSceneTextures) ||
                                              SceneTexturesReadCustomStencil(usedSceneTextures);
                if (stage == DecalRenderStage::BeforeBasePass && readsCustomDepth &&
                    !customDepthBeforeBase && view.view.customDepthSettings.mode != 0 &&
                    !decalCustomDepthReported_) {
                    decalCustomDepthReported_ = true;
                    Log::Warning(
                        LogRenderer,
                        "A DBuffer decal reads custom depth, but render.custom_depth.order "
                        "1 draws it after the base pass; the decal reads the far depth "
                        "and stencil 0 (reported once)");
                }
            }

            return AddDecalStage(device, handles, graph, cache, importedTextures, decalInputs);
        };

        // prepass가 없는 view의 앞 자리다. prepass가 있으면 DBuffer decal 앞에서 그린다.
        if (customDepthBeforeBase && !prepass) {
            if (auto added = addCustomDepthPass(); !added) {
                return added;
            }
        }

        // prepass 끔: base pass가 깊이를 만든다(velocity·HZB가 그 깊이를 읽는다). 보기 모드
        // view는 base pass 대신 그 pass다(42.5c절 RN6c, Ignis 14.19.3·14.19.4절).
        if (overlapView) {
            if (auto added = addStationaryLightOverlap(); !added) {
                return added;
            }
        } else if (viewModePassView) {
            if (auto added = addViewModePass(); !added) {
                return added;
            }
        } else if (drawMaterials && !prepass) {
            if (auto added = addBasePass(); !added) {
                return added;
            }
        }

        // velocity: 이전 프레임이 이어지는 view만이다(historyReset이면 pass도 출력도 없다 — 22.9절
        // RA8). 마커로 지우고 움직였거나 켜진 WPO가 있는 인스턴스만 장면 깊이와 같은 표본에 쓴다.
        // 위치 전용 묶음 뒤에 머티리얼 묶음(마스크·WPO·PDO — 53.5절 FU5)을 그린다.
        GraphTexture motionOffset;
        GraphTexture motionOffsetMsaa;
        graphics::TextureDesc mergedVelocityDesc;
        if (!view.historyReset) {
            GraphPassAccesses velocityAccesses(graph);
            auto velocityDraws = recordDraws(MeshPass::Velocity, view.velocityBatches.View(),
                                             velocityAccesses, deferred);
            if (!velocityDraws) {
                return Result<void>::Failure(velocityDraws.Error());
            }

            Span<const DrawBatch> materialVelocityDraws;
            if (materials) {
                auto made = recordMaterialDraws(MeshPass::MaterialVelocity,
                                                view.materialVelocityBatches.View(),
                                                velocityAccesses, deferred);
                if (!made) {
                    return Result<void>::Failure(made.Error());
                }

                materialVelocityDraws = made.Value();
            }

            const usize velocityCount = velocityDraws.Value().Size() + materialVelocityDraws.Size();
            auto velocityCopy = joinDraws(velocityDraws.Value(), materialVelocityDraws);
            MeshPassParameters* velocityParameters = graph.AllocateParameters<MeshPassParameters>();
            if (!velocityCopy || velocityParameters == nullptr) {
                return Result<void>::Failure(!velocityCopy ? velocityCopy.Error()
                                                           : ErrorCode::OutOfMemory);
            }

            auto velocityArgs =
                makeIndirect(velocityCopy.Value(), velocityCount, finalList.Value());
            if (!velocityArgs) {
                return Result<void>::Failure(velocityArgs.Error());
            }

            *velocityParameters = *parameters;
            velocityParameters->sceneResources.instanceIndices.view = finalList.Value().listRead;

            graphics::TextureDesc velocityDesc;
            velocityDesc.width = depthDesc.width;
            velocityDesc.height = depthDesc.height;
            velocityDesc.format = sceneVelocityFormat_;
            velocityDesc.usage = graphics::TextureUsage::RenderTarget;
            // 이종 볼륨이 velocity를 쓰는 view(47.5d절 HV5)는 storage로도 만든다.
            if (HeterogeneousVolumeVelocityStorage(device, view)) {
                velocityDesc.usage = velocityDesc.usage | graphics::TextureUsage::Storage;
            }

            auto velocity = graph.CreateTexture(velocityDesc, "SceneVelocity");
            if (!velocity) {
                return Result<void>::Failure(velocity.Error());
            }

            // MSAA view는 MSAA velocity에 그리고 resolve B가 SceneVelocity를 쓴다.
            GraphTexture velocityTarget = velocity.Value();
            if (viewSamples > 1) {
                graphics::TextureDesc msaaVelocityDesc = velocityDesc;
                msaaVelocityDesc.sampleCount = viewSamples;
                auto msaaVelocity = graph.CreateTexture(msaaVelocityDesc, "SceneVelocityMsaa");
                if (!msaaVelocity) {
                    return Result<void>::Failure(msaaVelocity.Error());
                }

                velocityTarget = msaaVelocity.Value();
                output.velocityMsaa = velocityTarget;
            }

            GraphColorTarget colorTarget;
            colorTarget.texture = velocityTarget;
            colorTarget.clear =
                graphics::ClearColor{RendererVelocityNotWrittenMarker, 0.0f, 0.0f, 0.0f};
            GraphDepthTarget readDepth;
            readDepth.texture = depthAttachment;
            readDepth.depthLoad = GraphLoadAction::Load;
            readDepth.stencilLoad = GraphLoadAction::Load;
            readDepth.readOnly = true;
            velocityAccesses.ColorTarget(colorTarget)
                .DepthTarget(readDepth)
                .BufferView(instanceDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(skinDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(terrainDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(particleDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(morphDeltasView, graphics::ResourceAccess::SrvGraphics)
                .BufferView(clothVerticesView, graphics::ResourceAccess::SrvGraphics)
                .BufferView(finalList.Value().listRead, graphics::ResourceAccess::SrvGraphics);
            if (!velocityArgs.Value().IsNull()) {
                velocityAccesses.Buffer(velocityArgs.Value(),
                                        graphics::ResourceAccess::IndirectArgs);
            }

            MeshPassRecord velocityRecord = record;
            velocityRecord.parameters = velocityParameters;
            velocityRecord.draws = Span<const DrawBatch>(velocityCopy.Value(), velocityCount);
            velocityRecord.slotMap = velocityShaders_.slotMap;
            velocityRecord.resourceMap = velocityShaders_.resourceMap.Get();
            velocityRecord.failures = velocityFailures.Value();
            velocityRecord.passLabel = "velocity pass";
            if (auto added = graph.AddPass(VelocityPassName, GraphPassKind::Raster,
                                           GraphPassFlags::None, velocityAccesses,
                                           [velocityRecord](GraphPassContext& pass) noexcept {
                                               ExecuteMeshPass(pass, velocityRecord);
                                           });
                !added) {
                return Result<void>::Failure(added.Error());
            }

            const bool polyteVelocity = depthStarted && view.polyte.writesVelocity;
            if (polyteVelocity) {
                if (auto added = polyteViews_.AddVelocity(sceneFrame, polyteInputs, polyteDrawn,
                                                          velocityTarget, sceneVelocityFormat_);
                    !added) {
                    renderer_->Polyte().MarkUnavailable(ErrorCodeName(added.Error()));
                }

                if (NeedsPolyteMaterialVelocity(device, polyteTilePass.bins, false)) {
                    GraphColorTarget loaded;
                    loaded.texture = velocityTarget;
                    loaded.load = GraphLoadAction::Load;
                    addPolyteMaterialVelocity(Span<const GraphColorTarget>(&loaded, 1), false);
                }
            }

            output.velocity = velocity.Value();
            mergedVelocityDesc = velocityDesc;

            // motion vector offset을 내는 section(54.7절 TS5b)은 velocity에 이어 그리며 offset도
            // 쓴다. MSAA view는 offset도 MSAA다. 아래(깊이 resolve 뒤)에서 합친다.
            const bool polyteOffset =
                polyteVelocity && NeedsPolyteMaterialVelocity(device, polyteTilePass.bins, true);
            if (materials && (!view.motionVectorOffsetBatches.IsEmpty() || polyteOffset)) {
                GraphPassAccesses offsetAccesses(graph);
                auto offsetDraws = recordMaterialDraws(MeshPass::MotionVectorOffset,
                                                       view.motionVectorOffsetBatches.View(),
                                                       offsetAccesses, deferred);
                if (!offsetDraws) {
                    return Result<void>::Failure(offsetDraws.Error());
                }

                const usize offsetCount = offsetDraws.Value().Size();
                auto offsetCopy = joinDraws(offsetDraws.Value(), Span<const DrawBatch>());
                if (!offsetCopy) {
                    return Result<void>::Failure(offsetCopy.Error());
                }

                auto offsetArgs = makeIndirect(offsetCopy.Value(), offsetCount, finalList.Value());
                if (!offsetArgs) {
                    return Result<void>::Failure(offsetArgs.Error());
                }

                graphics::TextureDesc offsetDesc;
                offsetDesc.width = depthDesc.width;
                offsetDesc.height = depthDesc.height;
                offsetDesc.format = MotionVectorOffsetFormat;
                offsetDesc.usage = graphics::TextureUsage::RenderTarget;
                auto offset = graph.CreateTexture(offsetDesc, "MotionVectorOffset");
                if (!offset) {
                    return Result<void>::Failure(offset.Error());
                }

                GraphTexture offsetTarget = offset.Value();
                if (viewSamples > 1) {
                    offsetDesc.sampleCount = viewSamples;
                    auto msaaOffset = graph.CreateTexture(offsetDesc, "MotionVectorOffsetMsaa");
                    if (!msaaOffset) {
                        return Result<void>::Failure(msaaOffset.Error());
                    }

                    offsetTarget = msaaOffset.Value();
                    motionOffsetMsaa = offsetTarget;
                }

                GraphColorTarget velocityLoad;
                velocityLoad.texture = velocityTarget;
                velocityLoad.load = GraphLoadAction::Load;
                GraphColorTarget offsetClear;
                offsetClear.texture = offsetTarget;
                offsetClear.clear =
                    graphics::ClearColor{RendererVelocityNotWrittenMarker, 0.0f, 0.0f, 0.0f};
                offsetAccesses.ColorTarget(velocityLoad)
                    .ColorTarget(offsetClear)
                    .DepthTarget(readDepth)
                    .BufferView(instanceDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                    .BufferView(skinDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                    .BufferView(terrainDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                    .BufferView(particleDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                    .BufferView(morphDeltasView, graphics::ResourceAccess::SrvGraphics)
                    .BufferView(clothVerticesView, graphics::ResourceAccess::SrvGraphics)
                    .BufferView(finalList.Value().listRead, graphics::ResourceAccess::SrvGraphics);
                if (!offsetArgs.Value().IsNull()) {
                    offsetAccesses.Buffer(offsetArgs.Value(),
                                          graphics::ResourceAccess::IndirectArgs);
                }

                MeshPassRecord offsetRecord = velocityRecord;
                offsetRecord.draws = Span<const DrawBatch>(offsetCopy.Value(), offsetCount);
                offsetRecord.passLabel = "motion vector offset pass";
                if (auto added = graph.AddPass(MotionVectorOffsetPassName, GraphPassKind::Raster,
                                               GraphPassFlags::None, offsetAccesses,
                                               [offsetRecord](GraphPassContext& pass) noexcept {
                                                   ExecuteMeshPass(pass, offsetRecord);
                                               });
                    !added) {
                    return Result<void>::Failure(added.Error());
                }

                if (polyteOffset) {
                    GraphColorTarget loaded[] = {velocityLoad, offsetClear};
                    loaded[1].load = GraphLoadAction::Load;
                    addPolyteMaterialVelocity(Span<const GraphColorTarget>(loaded, 2), true);
                }

                motionOffset = offset.Value();
            }
        }

        // 최종 깊이 HZB(22.9.1절 — 다음 프레임 직전 HZB)다. 불투명 깊이가 끝난 자리에서 만든다:
        // prepass 켬이면 velocity 뒤·base pass 앞(base pass는 깊이 값을 쓰지 않는다 — 스텐실만,
        // Forward+ 화면 AO가 base pass 앞에서 읽는다, 30.4절 RS7c2 UE ProcessBeforeBasePass),
        // 끔이면 base pass 뒤다. Deferred 화면 AO(RS7c1 — 조명 앞)도 이 HZB를 읽는다. capture face
        // view(sky·반사)는 HZB를 쓰지 않는다(아래에서 먼저 끝난다).
        const auto addFinalHzb = [&]() noexcept -> Result<void> {
            if (captureFaceView) {
                return Result<void>::Success();
            }

            auto built = buildHzb("HzbFurthest", "HzbClosest");
            if (!built) {
                return Result<void>::Failure(built.Error());
            }

            finalHzb = built.Value();
            return Result<void>::Success();
        };
        // MSAA view: 깊이·velocity resolve B(31.3절 — velocity가 없으면 깊이만)다. 최종 HZB·화면
        // AO·DBuffer decal·후처리가 resolve 결과를 읽는다. MSAA view는 늘 prepass다.
        if (viewSamples > 1) {
            if (auto resolved =
                    resolveDepth(output.velocityMsaa,
                                 output.velocityMsaa.IsNull() ? GraphTexture{} : output.velocity);
                !resolved) {
                return resolved;
            }

            // offset도 같은 규칙(가장 가까운 표본)으로 resolve한다. 같이 나오는 깊이는 버린다.
            if (!motionOffset.IsNull()) {
                graphics::TextureDesc unusedDepthDesc = depthDesc;
                unusedDepthDesc.sampleCount = 1;
                auto unusedDepth = graph.CreateTexture(unusedDepthDesc, "MotionVectorOffsetDepth");
                if (!unusedDepth) {
                    return Result<void>::Failure(unusedDepth.Error());
                }

                MsaaResolveInputs resolve;
                resolve.sampleCount = viewSamples;
                resolve.viewRectMin = view.view.viewRectMin;
                resolve.renderSize = view.view.renderSize;
                resolve.depthSource = depthAttachment;
                resolve.depthTarget = unusedDepth.Value();
                resolve.depthFormat = sceneDepthFormat_;
                resolve.velocitySource = motionOffsetMsaa;
                resolve.velocityTarget = motionOffset;
                resolve.velocityFormat = MotionVectorOffsetFormat;
                if (auto resolved =
                        AddMsaaResolvePasses(graph, cache, *shaders_, msaaResolve_, resolve);
                    !resolved) {
                    return resolved;
                }
            }
        }

        // 뒤 pass는 모두 합친 velocity를 읽는다(54.7절).
        if (!motionOffset.IsNull()) {
            MotionVectorOffsetInputs offsetInputs;
            offsetInputs.depth = depth.Value();
            offsetInputs.velocity = output.velocity;
            offsetInputs.offset = motionOffset;
            offsetInputs.bufferSize = IntVec2(static_cast<int32>(mergedVelocityDesc.width),
                                              static_cast<int32>(mergedVelocityDesc.height));
            offsetInputs.viewRectMin = view.view.viewRectMin;
            offsetInputs.renderSize = view.view.renderSize;
            offsetInputs.format = mergedVelocityDesc.format;
            offsetInputs.usage = mergedVelocityDesc.usage;
            offsetInputs.clipToPrevClip = view.clipToPrevClip;
            auto merged =
                AddMotionVectorOffsetPass(graph, cache, motionVectorOffset_, offsetInputs);
            if (!merged) {
                return Result<void>::Failure(merged.Error());
            }

            output.velocity = merged.Value();
        }

        if (prepass) {
            if (auto added = addFinalHzb(); !added) {
                return added;
            }
        }

        if (customDepthBeforeBase && prepass) {
            if (auto added = addCustomDepthPass(); !added) {
                return added;
            }
        }

        // DBuffer decal(30.5절 RS7d3 — UE ProcessBeforeBasePass: prepass·HZB 뒤, 화면 AO
        // 앞)이다. DBuffer decal이 있으면 prepass가 켜져 있다(위 강제).
        if (dbufferDecals) {
            const graphics::PixelFormat formats[] = {RendererDBufferAFormat, RendererDBufferBFormat,
                                                     RendererDBufferCFormat};
            const char* names[] = {"DBufferA", "DBufferB", "DBufferC"};
            for (usize index = 0; index < 3; ++index) {
                graphics::TextureDesc dbufferDesc;
                dbufferDesc.width = depthDesc.width;
                dbufferDesc.height = depthDesc.height;
                dbufferDesc.format = formats[index];
                dbufferDesc.usage = graphics::TextureUsage::RenderTarget;
                auto texture = graph.CreateTexture(dbufferDesc, names[index]);
                if (!texture) {
                    return Result<void>::Failure(texture.Error());
                }

                dbuffer[index] = texture.Value();
            }

            if (auto added = addDecals(DecalRenderStage::BeforeBasePass); !added) {
                return added;
            }

            output.dbufferA = dbuffer[0];
            output.dbufferB = dbuffer[1];
            output.dbufferC = dbuffer[2];
        }

        // 광선이 맞은 자리를 비추는 것의, 이 view의 광원과 텍스처를 채운다(Docs/Design/RayScene
        // 8.4절). 표면을 구하는 것과 셰이더는 부르는 쪽이 넣는다.
        const auto fillHitLighting = [&](RadiaHitLighting& lighting) noexcept -> Result<void> {
            lighting.preintegratedGf = sky.preintegratedGf;
            lighting.skyIrradiance = sky.irradiance;
            lighting.lightProfileAtlas = sky.lightProfileAtlas;
            lighting.rectLightAtlas = rectLightAtlas;
            lighting.subsurfaceProfileAtlas = subsurfaceAtlas;
            lighting.specularProfileAtlas = specularProfileAtlas;
            if (auto sampled = sampledCloudShadowMaps(lighting.cloudShadowMaps); !sampled) {
                return sampled;
            }

            return UploadRadiaHitLights(graph, view.rayHitLights, lighting);
        };

        // Radia 확산 간접광(37.5m절 6 — HZB 뒤, 두 경로 모두 화면 AO의 자리)이다. 광선이 읽는
        // surface cache 조명은 이 그래프의 첫 Radia view에서 이미 비췄다.
        const auto addRadiaGather =
            [&](GraphTexture gbufferA, GraphTexture gbufferB, GraphTexture gbufferD,
                const RadiaReflectionSurface& frontLayer,
                const LayeredRadiaSurfaces& surfaces) noexcept -> Result<void> {
            if (captureFaceView || (!radiaView && !rayTracedIndirect)) {
                return Result<void>::Success();
            }

            // 파란 잡음 시스템 텍스처(RenderBase 11.6절)다. 머티리얼 문맥이 있으면 늘 있다.
            if (systemTextures_.blueNoise.IsNull()) {
                return Result<void>::Failure(ErrorCode::NotReady);
            }

            auto blueNoise = ImportTextureOnce(device, handles, graph, importedTextures,
                                               systemTextures_.blueNoise);
            if (!blueNoise) {
                return Result<void>::Failure(blueNoise.Error());
            }

            RadiaProbeInputs gatherInputs;
            gatherInputs.bindings = &bindings;
            gatherInputs.skyCube = sky.cube;
            gatherInputs.blueNoise = blueNoise.Value();
            gatherInputs.sceneDepth = depth.Value();
            gatherInputs.closestHzb = finalHzb.closest;
            gatherInputs.furthestHzb = finalHzb.furthest;
            gatherInputs.gbufferA = gbufferA;
            gatherInputs.gbufferB = gbufferB;
            gatherInputs.gbufferD = gbufferD;
            gatherInputs.clearCoatBottomNormal = desc_.clearCoatBottomNormal;
            gatherInputs.velocity = output.velocity;
            gatherInputs.rayScene.gpuSceneInstances = instanceDataView.Value();
            // 광선이 맞은 자리를 머티리얼로 비추는 view다(Docs/Design/RayScene 8.4절).
            const RaySceneBinding* const rays =
                view.shadesRayHits ? rayScenes_.FindBinding(scene, view.view.id) : nullptr;
            const RayHitContext hitContext{*renderScene, buffers,          *parameters,
                                           imported,     importedTextures, viewIndex};
            RadiaHitSurfaces hitSurfaces(*this, scene, view.view.id, rays, hitContext);
            RadiaHitLighting hitLighting;
            if (rays != nullptr) {
                hitLighting.surfaces = &hitSurfaces;
                hitLighting.shaders = &radiaHitLighting_;
                // 광선 추적 GI의 경로는 이 값을 보지 않는다(9.3.2절). 반사의 히트만 읽는다.
                hitLighting.skyLit = rayTracedIndirect;
                if (auto filled = fillHitLighting(hitLighting); !filled) {
                    return filled;
                }

                gatherInputs.hitLighting = &hitLighting;
            }

            if (rayTracedIndirect) {
                return AddRayTracedIndirect(sceneFrame, buffers, view, gatherInputs, surfaces,
                                            importedTemporalHistory, viewIrradiance,
                                            viewRadiaReflection, layeredRadia);
            }

            return AddRadiaGather(sceneFrame, buffers, view, gatherInputs, frontLayer, surfaces,
                                  importedTemporalHistory, viewIrradiance, viewRadiaReflection,
                                  layeredRadia, viewRadiaTranslucency);
        };

        // Forward+ 화면 AO(30.4절 RS7c2 — HZB 뒤·base pass 앞, prepass 끔이면 없음)다.
        if (drawMaterials && !deferred) {
            if (auto added = addScreenAo(GraphTexture{}, forwardIndirectOcclusion); !added) {
                return added;
            }

            // VoxelConeTracing voxel AO(36.4a절 VC3b — base pass가 읽는 화면 AO 자리)다.
            if (!captureFaceView) {
                if (auto added = AddVoxelAmbientOcclusion(
                        graph, cache, buffers, view, false, steadyPrepass, bindings, depth.Value(),
                        GraphTexture{}, GraphTexture{}, output.velocity, aoWhite,
                        forwardIndirectOcclusion, viewIrradiance, viewSpecular,
                        viewTranslucencyVolume, retired);
                    !added) {
                    return added;
                }
            }

            if (auto added = addRadiaGather(GraphTexture{}, GraphTexture{}, GraphTexture{},
                                            RadiaReflectionSurface{}, LayeredRadiaSurfaces{});
                !added) {
                return added;
            }

            output.screenAmbientOcclusion = forwardIndirectOcclusion;
            output.screenIndirectIrradiance = viewIrradiance;
            output.screenVoxelSpecular = viewSpecular;
            if (viewTranslucencyVolume != irradianceBlack) {
                output.voxelTranslucencyVolume = viewTranslucencyVolume;
            }
        }

        // prepass 켬: base pass는 velocity·HZB·Forward+ 화면 AO 뒤다(23.5절 순서 — prepass →
        // velocity → HZB → base).
        if (drawMaterials && prepass && !viewModePassView) {
            if (auto added = addBasePass(); !added) {
                return added;
            }
        }

        if (!prepass) {
            if (auto added = addFinalHzb(); !added) {
                return added;
            }
        }

        if (!customDepthBeforeBase) {
            if (auto added = addCustomDepthPass(); !added) {
                return added;
            }
        }

        // illuminance 노출(51.4.6절 PP1f4 — UE r.AutoExposure.IgnoreMaterials)이다. 텍스처를 미리
        // 만들지 않거나 만들 셰이더가 없는 view는 histogram이 전체 해상도 장면 색을 센다(UE
        // UsePrecalculated 0). 머티리얼 pass가 없는 view(보기 모드 pass 포함)도 그렇다.
        const ExposureIlluminanceOptions& illuminanceOptions = view.view.eyeAdaptation.illuminance;
        const bool illuminanceRequested =
            drawMaterials && !viewModePassView && !view.view.pathTraced &&
            illuminanceOptions.usePrecalculatedIlluminance &&
            UsesExposureIlluminance(
                illuminanceOptions,
                ResolveAutoExposureMethod(view.view.post.exposureMethod, view.view.eyeAdaptation));
        const bool illuminanceExposure = illuminanceRequested && exposureIlluminance_.IsOpen() &&
                                         (!deferred || exposureIlluminance_.HasCalculate());
        if (illuminanceRequested && !illuminanceExposure && !exposureIlluminanceMissingReported_) {
            exposureIlluminanceMissingReported_ = true;
            Log::Error(LogRenderer, "Renderer has no exposure illuminance shaders in the engine "
                                    "shader set (recook the engine shaders); auto exposure meters "
                                    "the scene color instead of the illuminance");
        }

        const EyeAdaptationParameters illuminanceParameters =
            illuminanceExposure
                ? ComputeEyeAdaptationParameters(view.view.post, view.view.eyeAdaptation)
                : EyeAdaptationParameters{};
        const auto illuminanceInputs = [&](GraphTexture color) noexcept {
            ExposureIlluminanceInputs inputs;
            inputs.sceneColor = color;
            inputs.sceneExtent =
                IntVec2(static_cast<int32>(depthDesc.width), static_cast<int32>(depthDesc.height));
            inputs.viewRectMin = view.view.viewRectMin;
            inputs.renderSize = view.view.renderSize;
            inputs.preExposure = view.view.preExposure;
            inputs.options = illuminanceOptions;
            inputs.exposure = &illuminanceParameters;
            return inputs;
        };
        // base pass·illuminance 계 stamp 뒤, decal·조명 앞의 장면 색(= emissive)이다(UE
        // AddSetupExposureIlluminancePass).
        if (illuminanceExposure && deferred) {
            auto emissive =
                AddExposureIlluminanceEmissivePass(graph, cache, *shaders_, exposureIlluminance_,
                                                   illuminanceInputs(output.sceneColor));
            if (!emissive) {
                return Result<void>::Failure(emissive.Error());
            }

            output.exposureIlluminanceEmissive = emissive.Value();
        }

        // base pass가 깊이를 썼을 수 있다.
        depthReadCopy = GraphTexture{};
        // DBuffer 경로의 Emissive decal(30.5절 RS7d3 — UE ProcessAfterBasePass: base pass 뒤 장면
        // 색, 수신 스텐실)이다.
        if (decalView && dbufferView) {
            if (auto added = addDecals(DecalRenderStage::Emissive); !added) {
                return added;
            }
        }

        // GBuffer decal(30.5절 RS7d2 — UE BeforeLighting: base pass·HZB 뒤, 화면 AO 앞 — AO가 decal
        // 법선을 읽는다)이다.
        if (decalView && !dbufferView) {
            if (auto added = addDecals(DecalRenderStage::BeforeLighting); !added) {
                return added;
            }
        }

        // Radia 앞층(37.5r절 — UE RenderLumenFrontLayerTranslucencyGBuffer): 앞층 반사를 켠
        // 반투명의 맨 앞 표면을 따로 둔 깊이와 법선, GBuffer B에 그린다. 그릴 것이 없으면 layer는
        // null로 남는다.
        const auto addRadiaFrontLayer =
            [&](RadiaReflectionSurface& layer) noexcept -> Result<void> {
            if (captureFaceView || !radiaView || view.radiaFrontLayerBatches.IsEmpty() ||
                !radiaReflections_.IsOpen() || msaaResolve_.copyDepthPixel == NoShaderSetEntry) {
                return Result<void>::Success();
            }

            GraphPassAccesses accesses(graph);
            auto drawsOf = recordMaterialDraws(MeshPass::RadiaFrontLayer,
                                               view.radiaFrontLayerBatches.View(), accesses);
            MeshPassParameters* passParameters = graph.AllocateParameters<MeshPassParameters>();
            auto failures = graph.Arena().TryNew<PassFailures>();
            if (!drawsOf || passParameters == nullptr || !failures) {
                return Result<void>::Failure(!drawsOf ? drawsOf.Error() : ErrorCode::OutOfMemory);
            }

            if (drawsOf.Value().IsEmpty()) {
                return Result<void>::Success();
            }

            if (auto black = sceneColorCopyBlackOf(); !black) {
                return black;
            }

            graphics::TextureDesc layerDesc;
            layerDesc.width = depthDesc.width;
            layerDesc.height = depthDesc.height;
            layerDesc.format = depthDesc.format;
            layerDesc.usage = graphics::TextureUsage::DepthStencil;
            auto layerDepth = AddDepthCopyPass(graph, cache, *shaders_, msaaResolve_, depth.Value(),
                                               layerDesc, "RadiaFrontLayerDeviceDepth");
            layerDesc.usage = graphics::TextureUsage::RenderTarget;
            layerDesc.format = RadiaFrontLayerNormalFormat;
            auto normals = graph.CreateTexture(layerDesc, "RadiaFrontLayerNormal");
            layerDesc.format = RendererGBufferBFormat;
            auto surfaces = graph.CreateTexture(layerDesc, "RadiaFrontLayerSurface");
            if (!layerDepth || !normals || !surfaces) {
                return Result<void>::Failure(!layerDepth ? layerDepth.Error()
                                             : !normals  ? normals.Error()
                                                         : surfaces.Error());
            }

            uint32 usedSceneTextures = 0;
            for (const InstanceBatch& batch : view.radiaFrontLayerBatches.View()) {
                if (const RenderMaterial* table = renderer_->Materials().Find(batch.material)) {
                    usedSceneTextures |= table->traits.usedSceneTextures;
                }
            }

            // 머티리얼이 읽는 장면 깊이는 불투명한 장면의 것이다. SceneColor는 0이다.
            *passParameters = *parameters;
            auto culledDraws = drawFromFinalList(drawsOf.Value(), *passParameters, accesses);
            if (!culledDraws) {
                return Result<void>::Failure(culledDraws.Error());
            }

            passParameters->sceneDepth.texture = depth.Value();
            passParameters->sceneColorCopy.texture = sceneColorCopyBlack;
            passParameters->sceneColorCopy.sampler = SamplerOverride::Of(SceneColorCopySampler());
            if (auto bound = bindSceneTextures(
                    *passParameters, accesses, SceneTexturesReadGBuffer(usedSceneTextures),
                    SceneTexturesReadAmbientOcclusion(usedSceneTextures), usedSceneTextures);
                !bound) {
                return bound;
            }

            GraphColorTarget normalTarget;
            normalTarget.texture = normals.Value();
            normalTarget.load = GraphLoadAction::Clear;
            GraphColorTarget surfaceTarget;
            surfaceTarget.texture = surfaces.Value();
            surfaceTarget.load = GraphLoadAction::Clear;
            GraphDepthTarget depthTarget;
            depthTarget.texture = layerDepth.Value();
            depthTarget.depthLoad = GraphLoadAction::Load;
            depthTarget.stencilLoad = GraphLoadAction::Load;
            accesses.ColorTarget(normalTarget)
                .ColorTarget(surfaceTarget)
                .DepthTarget(depthTarget)
                .Texture(depth.Value(), graphics::ResourceAccess::SrvGraphics)
                .Texture(sceneColorCopyBlack, graphics::ResourceAccess::SrvGraphics)
                .BufferView(instanceDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(skinDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(terrainDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(particleDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(morphDeltasView, graphics::ResourceAccess::SrvGraphics)
                .BufferView(clothVerticesView, graphics::ResourceAccess::SrvGraphics);

            MeshPassRecord passRecord = record;
            passRecord.parameters = passParameters;
            passRecord.draws = culledDraws.Value();
            passRecord.failures = failures.Value();
            passRecord.passLabel = "Radia front layer pass";
            if (auto added = graph.AddPass(RadiaFrontLayerPassName, GraphPassKind::Raster,
                                           GraphPassFlags::None, accesses,
                                           [passRecord](GraphPassContext& pass) noexcept {
                                               ExecuteMeshPass(pass, passRecord);
                                           });
                !added) {
                return Result<void>::Failure(added.Error());
            }

            layer.depth = layerDepth.Value();
            layer.gbufferA = normals.Value();
            layer.gbufferB = surfaces.Value();
            return Result<void>::Success();
        };

        // Deferred 화면 AO(30.4절 RS7c1 — UE ProcessAfterBasePass: base pass·HZB 뒤, 조명 앞)다.
        // 꺼졌거나 AO 셰이더가 없으면 1×1 흰 텍스처다(UE GetScreenSpaceAOFallback).
        GraphTexture screenAo{};
        if (drawMaterials && deferred) {
            screenAo = aoWhite;
            if (auto added = addScreenAo(output.gbufferA, screenAo); !added) {
                return added;
            }

            // VoxelConeTracing voxel AO(36.4a절 VC3b — 화면 AO 자리를 바꾼다)다.
            if (!captureFaceView) {
                if (auto added = AddVoxelAmbientOcclusion(
                        graph, cache, buffers, view, true, steadyPrepass, bindings, depth.Value(),
                        output.gbufferA, output.gbufferB, output.velocity, aoWhite, screenAo,
                        viewIrradiance, viewSpecular, viewTranslucencyVolume, retired);
                    !added) {
                    return added;
                }
            }

            output.screenAmbientOcclusion = screenAo;
            RadiaReflectionSurface frontLayer;
            if (auto added = addRadiaFrontLayer(frontLayer); !added) {
                return added;
            }

            // closure가 둘 이상 보이는 다층 저장 view는 closure마다 구한다(LayeredSurface 14.1절).
            LayeredRadiaSurfaces layeredSurfaces;
            const uint32 layeredRadiaClosures =
                (radiaView || rayTracedIndirect) && !captureFaceView && output.layeredClosures
                    ? LayeredRadiaClosureCount(output.layeredClosureCount,
                                               renderer_->Radia().Settings().layeredClosures)
                    : 1u;
            if (layeredRadiaClosures > 1) {
                LayeredRadiaSurfaceInputs surfaceInputs;
                surfaceInputs.layeredSurface = output.layeredSurface;
                surfaceInputs.gbuffer = {output.gbufferA, output.gbufferB, output.gbufferD};
                surfaceInputs.bufferSize = IntVec2(static_cast<int32>(depthDesc.width),
                                                   static_cast<int32>(depthDesc.height));
                surfaceInputs.viewRectMin = view.view.viewRectMin;
                surfaceInputs.viewRectSize = view.view.renderSize;
                if (auto added = layeredRadiaSurface_.AddPasses(
                        sceneFrame, surfaceInputs, layeredRadiaClosures, layeredSurfaces);
                    !added) {
                    return added;
                }
            }

            if (auto added = addRadiaGather(output.gbufferA, output.gbufferB, output.gbufferD,
                                            frontLayer, layeredSurfaces);
                !added) {
                return added;
            }

            output.screenIndirectIrradiance = viewIrradiance;
            output.screenVoxelSpecular = viewSpecular;
            if (viewTranslucencyVolume != irradianceBlack) {
                output.voxelTranslucencyVolume = viewTranslucencyVolume;
            }
        }

        // Deferred AO decal(30.5절 RS7d4 — UE ProcessAfterBasePass의 Levels > 0 갈래: 화면 AO가
        // 만들어졌을 때만 그 최종 출력에 곱한다. 흰 대체·GTAO 이력에는 쓰지 않는다).
        if (decalView && deferred && screenAo != aoWhite) {
            if (auto added = addDecals(DecalRenderStage::AmbientOcclusion, screenAo); !added) {
                return added;
            }
        }

        // 구운 조명에 화면 AO를 곱한다(30.6.8절 RS7e3 — AO decal 뒤, 직접광을 더하기 전).
        if (drawMaterials && deferred &&
            StaticAmbientOcclusionNeeded(view.view,
                                         (view.constants.viewFlags & ViewFlagBakedLighting) != 0,
                                         screenAo != aoWhite, view.view.indirectLighting)) {
            if (!staticAmbientOcclusion_.IsOpen()) {
                if (!staticAmbientOcclusionMissingReported_) {
                    staticAmbientOcclusionMissingReported_ = true;
                    Log::Error(LogRenderer,
                               "StaticAmbientOcclusionPixel is missing from the engine shader set "
                               "(recook the engine shaders); Deferred views draw baked lighting "
                               "without ambient occlusion");
                }
            } else if (auto added = AddStaticAmbientOcclusionPass(
                           graph, cache, *shaders_, staticAmbientOcclusion_,
                           StaticAmbientOcclusionInputs{
                               output.sceneColor, output.gbufferB, screenAo, view.view.viewRectMin,
                               view.view.renderSize,
                               view.view.post.ambientOcclusionStaticFraction});
                       !added) {
                return added;
            }
        }

        // 가상 그림자(Docs/Design/VirtualShadows 8.2절)다. 화면의 깊이와 GBuffer로 페이지를
        // 요청하고, 뒤의 조명과 안개가 읽는다.
        if (const uint32 number = renderer_->VirtualShadows().NumberOf(viewIndex);
            number != NoVirtualShadow && virtualShadows_.IsDrawing()) {
            VirtualShadowViewInputs shadowInputs;
            shadowInputs.view = &view;
            shadowInputs.bindings = &bindings;
            shadowInputs.sceneConstants = buffers.sceneConstants.Get();
            shadowInputs.lightData = lightGridOutput.lightDataView;
            shadowInputs.lightGrid = lightGridOutput.gridView;
            if (drawMaterials && deferred) {
                shadowInputs.depth = depth.Value();
                shadowInputs.gbufferA = output.gbufferA;
                shadowInputs.gbufferB = output.gbufferB;
                // 물 pass는 MSAA 화면을 그리지 않는다.
                if (!view.waterBatches.IsEmpty() && viewSamples == 1) {
                    Array<InstanceBatch> engineBatches(*allocator_);
                    Array<InstanceBatch> materialBatches(*allocator_);
                    if (auto made = AppendWaterDepthBatches(renderer_->Materials(),
                                                            view.waterBatches.View(), engineBatches,
                                                            materialBatches);
                        !made) {
                        return made;
                    }

                    auto waterDepth = addSeparateDepthPass(
                        VirtualShadowWaterDepthPassName, "VirtualShadowWaterDepth",
                        "virtual shadow water depth pass", engineBatches, materialBatches, bindings,
                        false);
                    if (!waterDepth) {
                        return Result<void>::Failure(waterDepth.Error());
                    }

                    shadowInputs.waterDepth = waterDepth.Value();
                }
            }

            shadowInputs.includeCoarseOnly = RayShadowSceneOf(scene, view) == nullptr;
            addVirtualShadows(number, shadowInputs, drawMaterials);
        }

        // 이종 볼륨 그림자 맵(47.5e절 HV6a·HV6b — UE 그림자 depth 렌더링 끝, 조명 앞)이다. Deferred
        // 직접광·반투명 pass·이종 볼륨 자기 그림자가 읽는다(맵이 없는 view는 빈 자원 — 광원
        // 칸 10.y가 모두 −1).
        HeterogeneousVolumeShadowResources heterogeneousVolumeShadows{};
        if (drawMaterials) {
            auto volumeShadows = AddHeterogeneousVolumeShadowPasses(
                device, handles, graph, cache, importedTextures, view, *parameters, bindings,
                lightGridOutput.lightDataView, depth.Value(), heterogeneousVolumeGrid);
            if (!volumeShadows) {
                return Result<void>::Failure(volumeShadows.Error());
            }

            heterogeneousVolumeShadows = volumeShadows.Value();
        }

        // 반투명 조명 볼륨 voxel 표지(52.11절 TLV5b2 — UE
        // LumenTranslucencyReflectionsMarkUsedProbes의 볼륨 갈래, 볼륨 clear 뒤·조명 앞)다. 표지
        // 텍스처 둘을 0으로 지우고, 반투명 묶음이 있으면 ¼ 축소 viewport에 깊이 시험 없이
        // 그린다(PS가 furthest HZB 시험 뒤 trilinear 모서리 여덟 voxel에 255를 쓴다). 장치가 PS
        // storage 쓰기를 못 하거나 Project 형식에 pixelStorage가 없으면(표지 셰이더 타입이 빠진
        // 쿠킹) Warning 한 번과 함께 표지가 없다.
        const auto addTranslucencyVolumeMark = [&]() noexcept -> Result<void> {
            const bool formatMarks =
                project_ != nullptr &&
                (project_->Library().Facts().features & shader::ShaderFeaturePixelStorage) != 0;
            if (!formatMarks || !TranslucencyVolumeMarkSupported(device)) {
                if (!translucencyVolumeMarkUnsupportedReported_) {
                    translucencyVolumeMarkUnsupportedReported_ = true;
                    Log::Warning(LogRenderer,
                                 "Translucency lighting volume voxel marking needs pixel shader "
                                 "storage writes; marking is off for this device");
                }

                return Result<void>::Success();
            }

            auto marks = AddTranslucencyVolumeMarkClearPass(graph, cache, *shaders_,
                                                            translucencyVolumeSettings.dim);
            if (!marks) {
                return Result<void>::Failure(marks.Error());
            }

            for (uint32 cascade = 0; cascade < TranslucencyLightingVolumeCascadeCount; ++cascade) {
                output.translucencyVolumeMark[cascade] = marks.Value().marks[cascade];
            }

            const TranslucencyVolumeMarkRect rect =
                TranslucencyVolumeMarkScaledRect(view.view.viewRectMin, view.view.renderSize,
                                                 TranslucencyVolumeMarkDownsampleFactor);
            if (view.translucentBatches.IsEmpty() || rect.size.x <= 0 || rect.size.y <= 0) {
                return Result<void>::Success();
            }

            // 표지 View 블록(UE SetupViewRectUniformBufferParameters(축소 rect))과 표지 상수다.
            auto markViewBlock = TranslucencyVolumeMarkConstantBlock(buffers, viewIndex, true);
            auto markBlock = TranslucencyVolumeMarkConstantBlock(buffers, viewIndex, false);
            if (!markViewBlock || !markBlock) {
                return Result<void>::Failure(!markViewBlock ? markViewBlock.Error()
                                                            : markBlock.Error());
            }

            ViewConstants markView;
            MakeTranslucencyVolumeMarkViewConstants(view.constants, rect, markView);
            TranslucencyVolumeMarkConstants markConstants;
            FillTranslucencyVolumeMarkConstants(view.view.renderSize, finalHzb.size,
                                                finalHzb.furthest.IsNull() ? 0u : finalHzb.mips,
                                                translucencyVolumeSettings.dim, markConstants);
            if (auto set = markViewBlock.Value()->SetStruct(markView); !set) {
                return set;
            }

            if (auto set = markBlock.Value()->SetStruct(markConstants); !set) {
                return set;
            }

            if (auto committed = markViewBlock.Value()->Commit(device); !committed) {
                return committed;
            }

            if (auto committed = markBlock.Value()->Commit(device); !committed) {
                return committed;
            }

            SharedConstantBindings markBindings = bindings;
            if (!markBindings.Bind("View", markViewBlock.Value()) ||
                !markBindings.Bind("TranslucencyVolumeMark", markBlock.Value())) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            // 표지 pass의 View 블록은 1표본이다(머티리얼 pass 표본 수 검사 — 31.10절 RS8c1).
            GraphPassAccesses markAccesses(graph);
            const uint32 sceneConstantSamples = viewConstantSamples;
            viewConstantSamples = 1;
            translucencyVolumeMarkIncomplete = false;
            auto drawsOf = recordMaterialDraws(MeshPass::TranslucencyVolumeMark,
                                               view.translucentBatches.View(), markAccesses);
            viewConstantSamples = sceneConstantSamples;
            MeshPassParameters* markParameters = graph.AllocateParameters<MeshPassParameters>();
            auto markFailures = graph.Arena().TryNew<PassFailures>();
            if (!drawsOf || markParameters == nullptr || !markFailures) {
                return Result<void>::Failure(!drawsOf ? drawsOf.Error() : ErrorCode::OutOfMemory);
            }

            if (drawsOf.Value().IsEmpty()) {
                return Result<void>::Success();
            }

            // HZB가 없는 view(capture face)는 시험 끔과 1 × 1 흰 자리다(셰이더는 값을 쓰지 않는다).
            const GraphTexture markHzb = finalHzb.furthest.IsNull() ? aoWhite : finalHzb.furthest;
            *markParameters = *parameters;
            markParameters->translucencyVolumeMarkHzb.texture = markHzb;
            graphics::TextureDesc targetDesc;
            targetDesc.width = static_cast<uint32>(rect.min.x + rect.size.x);
            targetDesc.height = static_cast<uint32>(rect.min.y + rect.size.y);
            targetDesc.format = TranslucencyVolumeMarkTargetFormat;
            targetDesc.usage = graphics::TextureUsage::RenderTarget;
            auto target = graph.CreateTexture(targetDesc, "TranslucencyVolumeMarkTarget");
            if (!target) {
                return Result<void>::Failure(target.Error());
            }

            GraphColorTarget markTarget;
            markTarget.texture = target.Value();
            markTarget.clear = graphics::ClearColor{0.0f, 0.0f, 0.0f, 0.0f};
            markAccesses.ColorTarget(markTarget)
                .Texture(markHzb, graphics::ResourceAccess::SrvGraphics)
                .BufferView(instanceDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(skinDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(terrainDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(particleDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(morphDeltasView, graphics::ResourceAccess::SrvGraphics)
                .BufferView(clothVerticesView, graphics::ResourceAccess::SrvGraphics)
                .BufferView(parameters->sceneResources.instanceIndices.view,
                            graphics::ResourceAccess::SrvGraphics);
            MeshPassRecord markRecord = record;
            for (uint32 cascade = 0; cascade < TranslucencyLightingVolumeCascadeCount; ++cascade) {
                markAccesses.TextureView(marks.Value().writes[cascade],
                                         graphics::ResourceAccess::UavGraphics);
                markRecord.writableTextures[cascade] = marks.Value().writes[cascade];
            }

            markRecord.writableTextureCount = TranslucencyLightingVolumeCascadeCount;
            markRecord.bindings = markBindings;
            markRecord.parameters = markParameters;
            markRecord.draws = drawsOf.Value();
            markRecord.viewport = graphics::Viewport{static_cast<float>(rect.min.x),
                                                     static_cast<float>(rect.min.y),
                                                     static_cast<float>(rect.size.x),
                                                     static_cast<float>(rect.size.y),
                                                     0.0f,
                                                     1.0f};
            markRecord.scissor = graphics::ScissorRect{
                static_cast<uint32>(rect.min.x), static_cast<uint32>(rect.min.y),
                static_cast<uint32>(rect.size.x), static_cast<uint32>(rect.size.y)};
            markRecord.failures = markFailures.Value();
            markRecord.passLabel = "translucency volume mark pass";
            if (auto added = graph.AddPass(TranslucencyVolumeMarkPassName, GraphPassKind::Raster,
                                           GraphPassFlags::None, markAccesses,
                                           [markRecord](GraphPassContext& pass) noexcept {
                                               ExecuteMeshPass(pass, markRecord);
                                           });
                !added) {
                return Result<void>::Failure(added.Error());
            }

            return Result<void>::Success();
        };

        // 반투명 조명 볼륨(52.5절 TLV1 — UE FTranslucencyLightingVolumeTextures::Init, 불투명 조명
        // 앞)이다. Deferred 조명을 그리는 view(UE bRenderDeferredLighting)만 만들고 clear한다.
        // 볼륨이 없는 view의 출력은 null이다(소비 pass는 검정 1³ — TLV6).
        output.translucencyLightingVolumeConstants = translucencyVolumeConstants;
        // temporal 재투영은 이번 갱신 전의 history 경계를 쓴다(52.10절 TLV5a — UE
        // SetReprojectionParameters는 갱신 전 view state를 읽는다).
        TranslucencyLightingVolumeHistory translucencyVolumePreviousHistory;
        if (translucencyVolumeHistory != nullptr) {
            translucencyVolumePreviousHistory = *translucencyVolumeHistory;
        }

        // 셰이더 print(52.12절 TLV7b1 — UE ShaderPrint::BeginView): 이 view에서 print를 쓰는
        // 셰이더들의 요청을 모아 쓰는 pass보다 먼저 항목 버퍼를 만든다. sky·반사 capture face는
        // 표시 대상이 없어 쓰지 않는다.
        const bool translucencyVolumeDebugged =
            drawMaterials && deferred && view.view.lighting && view.view.directLighting &&
            translucencyVolumeSettings.enabled && translucencyVolumeSettings.debug &&
            !view.reflectionCapture;
        DebugPrintRequest debugPrintRequest;
        if (translucencyVolumeDebugged) {
            RequestTranslucencyLightingVolumeDebugPrint(translucencyVolumeSettings.dim,
                                                        debugPrintRequest);
        }

        if (debugPrintRequest.enabled) {
            if (!debugPrint_.IsOpen()) {
                if (!debugPrintMissingReported_) {
                    debugPrintMissingReported_ = true;
                    Log::Error(LogRenderer,
                               "Renderer has no debug print shaders in the engine shader set "
                               "(recook the engine shaders); shader print output is not drawn");
                }
            } else {
                auto print = AddDebugPrintClearPass(
                    graph, cache, *shaders_, debugPrint_, renderer_->GetDebugPrintSettings(),
                    debugPrintRequest, EditorPickOutputSize(view.view),
                    device.Caps().limits.texelBufferElements);
                if (!print) {
                    return Result<void>::Failure(print.Error());
                }

                output.debugPrint = print.Value();
            }
        }

        // 표지 소비 입력(52.11절 TLV5b3 — 표지 목록을 만든 view만)이다.
        TranslucencyVolumeMarkVoxelLists translucencyVolumeMarkLists;
        bool translucencyVolumeMarked = false;

        if (drawMaterials && deferred && view.view.lighting && translucencyVolumeSettings.enabled) {
            if (!translucencyLightingVolume_.IsOpen()) {
                if (!translucencyLightingVolumeMissingReported_) {
                    translucencyLightingVolumeMissingReported_ = true;
                    Log::Error(LogRenderer,
                               "Renderer has no translucency lighting volume compute shaders in "
                               "the engine shader set (recook the engine shaders with the "
                               "Deferred render path); Deferred views get no volume");
                }
            } else if (!TranslucencyLightingVolumeSupported(device)) {
                if (!translucencyLightingVolumeUnsupportedReported_) {
                    translucencyLightingVolumeUnsupportedReported_ = true;
                    Log::Error(LogRenderer,
                               "Renderer translucency lighting volume needs RGBA16Float storage "
                               "writes; Deferred views get no volume (reported once)");
                }
            } else {
                auto volume = AddTranslucencyLightingVolumeClearPass(
                    graph, cache, *shaders_, translucencyLightingVolume_,
                    translucencyVolumeSettings.dim);
                if (!volume) {
                    return Result<void>::Failure(volume.Error());
                }

                output.translucencyLightingVolume = volume.Value();
                // history는 볼륨을 갱신하는 view만 바꾼다(UE RenderTranslucencyLightingVolume —
                // DirectLighting show flag가 꺼지면 갱신하지 않는다, Blur·Temporal이 둘 다 꺼져도
                // 갱신하지 않는다 — 52.9절 TLV4a).
                if (translucencyVolumeHistory != nullptr && view.view.directLighting &&
                    TranslucencyLightingVolumeUpdatesHistory(translucencyVolumeSettings)) {
                    UpdateTranslucencyLightingVolumeHistory(translucencyVolumeBounds,
                                                            translucencyVolumeSettings.dim,
                                                            *translucencyVolumeHistory);
                }

                if (translucencyVolumeSettings.markVoxels) {
                    if (auto marked = addTranslucencyVolumeMark(); !marked) {
                        return marked;
                    }
                }

                // 표지 소비 준비(52.11절 TLV5b3 — UE GatherMarkedVoxels, 표지 뒤·조명 앞,
                // DirectLighting view만 — UE :2896): blur 켬이면 dilate 표지가 소비 표지다.
                // 표지 셰이더 없는 반투명 머티리얼이 있으면(위 Warning) 소비하지 않는다.
                if (!output.translucencyVolumeMark[0].IsNull() && view.view.directLighting &&
                    !translucencyVolumeMarkIncomplete) {
                    TranslucencyVolumeMarkTextures marks;
                    for (uint32 cascade = 0; cascade < TranslucencyLightingVolumeCascadeCount;
                         ++cascade) {
                        marks.marks[cascade] = output.translucencyVolumeMark[cascade];
                    }

                    auto lists = AddTranslucencyVolumeMarkGatherPasses(
                        graph, cache, *shaders_, *shaders_, translucencyLightingVolume_, marks,
                        translucencyVolumeSettings.dim, translucencyVolumeSettings.blur);
                    if (!lists) {
                        return Result<void>::Failure(lists.Error());
                    }

                    translucencyVolumeMarkLists = lists.Value();
                    translucencyVolumeMarked = true;
                    for (uint32 cascade = 0; cascade < TranslucencyLightingVolumeCascadeCount;
                         ++cascade) {
                        output.translucencyVolumeMarkUsed[cascade] =
                            translucencyVolumeMarkLists.marks[cascade];
                    }
                }
            }
        }

        // Deferred 조명(25.4절 — 두 prepass 순서 모두 velocity 뒤, HZB·화면 AO 뒤)이다. Unlit·
        // Wireframe 보기 모드는 조명·반사·subsurface를 그리지 않는다(42.5a절 RN6a — GBuffer pass가
        // 장면 색에 unlit 색을 썼다).
        if (drawMaterials && deferred && view.view.lighting) {
            // ambient cubemap 항목(52.9절 TLV4b — UE IsAmbientCubemapPassRequired)이다: 반투명
            // 조명 볼륨 주입과 반사 합성 뒤 합성 pass가 같은 목록을 쓴다.
            AmbientCubemapDraw ambientCubemaps[PostSettings::MaxAmbientCubemaps];
            uint32 ambientCubemapCount = 0;
            if (auto resolved =
                    ResolveAmbientCubemapDraws(device, handles, graph, importedTextures, view,
                                               ambientCubemaps, ambientCubemapCount);
                !resolved) {
                return resolved;
            }

            const Span<const AmbientCubemapDraw> ambientCubemapDraws(ambientCubemaps,
                                                                     ambientCubemapCount);
            DeferredLightingInputs lighting;
            lighting.screenAmbientOcclusion = screenAo;
            lighting.screenIndirectIrradiance = viewIrradiance;
            lighting.screenVoxelSpecular = viewSpecular;
            lighting.sceneColor = output.sceneColor;
            lighting.depth = depth.Value();
            lighting.gbufferA = output.gbufferA;
            lighting.gbufferB = output.gbufferB;
            lighting.gbufferC = output.gbufferC;
            // D가 없는 view는 1×1 0 텍스처다(셰이더는 D 모델 픽셀만 읽는다 — 32.3절 RS9a1).
            if (output.gbufferD.IsNull() && gbufferDEmpty.IsNull()) {
                auto empty = CreateGBufferDEmptyTexture(graph);
                if (!empty) {
                    return Result<void>::Failure(empty.Error());
                }

                gbufferDEmpty = empty.Value();
            }

            lighting.gbufferD = output.gbufferD.IsNull() ? gbufferDEmpty : output.gbufferD;
            lighting.lightData = lightGridOutput.lightDataView;
            lighting.lightGrid = lightGridOutput.gridView;
            lighting.shadowAtlas = sampledAtlas;
            lighting.virtualShadows = viewVirtualShadows;
            lighting.skyLightCube = sky.cube;
            lighting.skyIrradiance = sky.irradiance;
            lighting.preintegratedGf = sky.preintegratedGf;
            lighting.lightProfileAtlas = sky.lightProfileAtlas;
            lighting.rectLightAtlas = rectLightAtlas;
            lighting.reflectionCubeArray = reflectionArray;
            lighting.subsurfaceProfileAtlas = subsurfaceAtlas;
            // 대기 광원의 구름 그림자 맵(44.5d절 VC4b3 — 직접광 PS만 읽는다)이다.
            if (auto sampled = sampledCloudShadowMaps(lighting.cloudShadowMaps); !sampled) {
                return sampled;
            }

            lighting.heterogeneousVolumeShadowMaps = heterogeneousVolumeShadows.maps;
            lighting.heterogeneousVolumeShadowAvsm = heterogeneousVolumeShadows.avsm;
            // 물체별 반투명 그림자 atlas(52.12절 TLV6c4 — 직접광 PS만 읽는다)다.
            auto lightingTranslucentShadow = translucentShadowAtlasOrEmpty();
            if (!lightingTranslucentShadow) {
                return Result<void>::Failure(lightingTranslucentShadow.Error());
            }

            lighting.translucentShadowAtlas = lightingTranslucentShadow.Value();
            lighting.viewRectMin = view.view.viewRectMin;
            lighting.renderSize = view.view.renderSize;
            lighting.bindings = &bindings;
            // DefaultLit·Unlit만 그린 view는 전용 PS다(43.5b절 BW2).
            output.deferredLightingDefaultLit = DeferredLightingUsesDefaultLitPixel(
                output.shadingModelMask, output.gbufferCustomData);
            const DeferredLightingShaders& directLighting =
                output.deferredLightingDefaultLit ? defaultLitLighting_ : deferredLighting_;
            // Toon 픽셀은 전용 PS가 조명한다(ToonShading 6.5절 — 위 PS는 그 픽셀을 거른다).
            output.deferredToonLighting =
                (output.shadingModelMask & ShadingModelBit(ShadingModel::Toon)) != 0;
            // 여러 겹 화소는 단어에서 closure마다 조명한다(LayeredSurface 8.7절). 거친 굴절을 켜면
            // 최상층의 빛을 다른 텍스처에 모은다(11.2절).
            const bool roughRefraction =
                output.layeredClosures && view.layeredRoughRefraction.enabled;
            if (roughRefraction) {
                graphics::TextureDesc topDesc;
                topDesc.width = depthDesc.width;
                topDesc.height = depthDesc.height;
                topDesc.format = RendererSceneColorFormat;
                topDesc.usage = graphics::TextureUsage::RenderTarget;
                auto topLight = graph.CreateTexture(topDesc, "LayeredTopLight");
                if (!topLight) {
                    return Result<void>::Failure(topLight.Error());
                }

                output.layeredTopLight = topLight.Value();
            }

            bool topLightWritten = false;
            // source의 closure 구간과 간접광으로 그린다(14.3절). 나머지 자리는 여기서 채운다.
            const auto addLayeredLighting = [&](const DeferredLightingShaders& opened,
                                                const DeferredLightingInputs& source,
                                                bool reflection) noexcept -> Result<void> {
                DeferredLightingInputs closures = source;
                closures.layeredSurface = output.layeredSurface;
                closures.specularProfileAtlas = specularProfileAtlas;
                closures.layeredLight = roughRefraction ? LayeredLightWithoutTop : LayeredLightAll;
                auto added =
                    AddDeferredLightingPass(graph, cache, *shaders_, opened, closures, reflection);
                if (added && roughRefraction) {
                    closures.layeredLight = LayeredLightTopOnly;
                    closures.sceneColor = output.layeredTopLight;
                    closures.clearSceneColor = !topLightWritten;
                    topLightWritten = true;
                    added = AddDeferredLightingPass(graph, cache, *shaders_, opened, closures,
                                                    reflection);
                }

                return added;
            };

            // Reflections 보기 모드는 직접광 pass를 그리지 않는다(42.5b절 RN6b).
            if (view.view.directLighting) {
                RayShadowInputs rayShadow;
                rayShadow.bindings = &bindings;
                rayShadow.depth = lighting.depth;
                rayShadow.gbufferA = lighting.gbufferA;
                rayShadow.gbufferB = lighting.gbufferB;
                rayShadow.gbufferD = lighting.gbufferD;
                rayShadow.subsurfaceProfileAtlas = lighting.subsurfaceProfileAtlas;
                rayShadow.lightData = lighting.lightData;
                rayShadow.velocity = output.velocity;
                rayShadow.polyte = &polyteInputs;
                rayShadow.polyteDrawn = &polyteDrawn;
                auto rayShadowMask = AddRayShadows(sceneFrame, buffers, scene, view, rayShadow);
                if (!rayShadowMask) {
                    return Result<void>::Failure(rayShadowMask.Error());
                }

                lighting.rayShadowMask = rayShadowMask.Value();
                VirtualShadowMaskTargets shadowMasks =
                    addVirtualShadowMasks(view, bindings, lighting);
                if (auto filled = FillEmptyVirtualShadowMasks(graph, shadowMasks); !filled) {
                    return filled;
                }

                lighting.virtualShadowDirectionalMask = shadowMasks.directional;
                lighting.virtualShadowLocalMask = shadowMasks.local;
                if (auto added =
                        AddDeferredLightingPass(graph, cache, *shaders_, directLighting, lighting);
                    !added) {
                    return added;
                }

                if (output.layeredClosures) {
                    if (auto added = addLayeredLighting(layeredClosureLighting_, lighting, false);
                        !added) {
                        return added;
                    }
                }

                if (output.deferredToonLighting) {
                    DeferredLightingInputs toon = lighting;
                    toon.toonProfileAtlas = toonProfileAtlas;
                    if (auto added =
                            AddDeferredLightingPass(graph, cache, *shaders_, toonLighting_, toon);
                        !added) {
                        return added;
                    }
                }

                // 반투명 조명 볼륨 광원 주입(52.6절 TLV2 — UE InjectTranslucencyLightingVolume,
                // 직접광 뒤)이다. 항목이 없는 cascade는 dispatch가 없다.
                if (!output.translucencyLightingVolume.ambient[0].IsNull()) {
                    TranslucencyLightingVolumeInjection injection(*allocator_);
                    if (auto built = BuildTranslucencyLightingVolumeInjection(
                            translucencyVolumeBounds, translucencyVolumeSettings,
                            view.translucencyLights.View(), view.lightGrid.forwardLightData.View(),
                            injection);
                        !built) {
                        return built;
                    }

                    TranslucencyLightingVolumeInjectInputs inject;
                    inject.lightData = lighting.lightData;
                    inject.shadowAtlas = lighting.shadowAtlas;
                    inject.virtualShadows = lighting.virtualShadows;
                    inject.lightProfileAtlas = lighting.lightProfileAtlas;
                    inject.cloudShadowMaps[0] = lighting.cloudShadowMaps[0];
                    inject.cloudShadowMaps[1] = lighting.cloudShadowMaps[1];
                    inject.heterogeneousVolumeShadowMaps = lighting.heterogeneousVolumeShadowMaps;
                    inject.heterogeneousVolumeShadowAvsm = lighting.heterogeneousVolumeShadowAvsm;
                    if (auto used = useVolumeLightmap(); !used) {
                        return used;
                    }

                    inject.volumeLightmapConstants = volumeLightmapConstants;
                    inject.volumeLightmapStack = volumeLightmapStack;
                    inject.bindings = &bindings;
                    inject.injection = &injection;
                    inject.accurateRectLights = translucencyVolumeSettings.accurateRectLights;
                    inject.injectDirectionalLightCsm =
                        translucencyVolumeSettings.injectDirectionalLightCsm;
                    inject.markedVoxels =
                        translucencyVolumeMarked ? &translucencyVolumeMarkLists : nullptr;
                    auto injected = AddTranslucencyLightingVolumeInjectPasses(
                        graph, cache, *shaders_, translucencyLightingVolume_,
                        output.translucencyLightingVolume, translucencyVolumeSettings.dim, inject);
                    if (!injected) {
                        return Result<void>::Failure(injected.Error());
                    }

                    output.translucencyLightingVolume = injected.Value();
                    // ambient cubemap 주입(52.9절 TLV4b — UE
                    // InjectAmbientCubemapTranslucentVolumeLighting, 광원 주입 뒤·필터 앞)이다.
                    if (!ambientCubemapDraws.IsEmpty()) {
                        auto ambient = AddTranslucencyLightingVolumeAmbientCubemapPasses(
                            graph, cache, *shaders_, translucencyLightingVolume_,
                            output.translucencyLightingVolume, translucencyVolumeSettings.dim,
                            ambientCubemapDraws);
                        if (!ambient) {
                            return Result<void>::Failure(ambient.Error());
                        }

                        output.translucencyLightingVolume = ambient.Value();
                    }

                    // temporal 누적(52.10절 TLV5a — UE FilterTranslucencyLightingVolume temporal
                    // pass, 공간 blur 앞)이다. view state가 있고 이어지는 view의 같은 Dim history만
                    // 쓴다(Dim이 다르면 건너뛴다 — 이름 있는 차이).
                    const TranslucencyLightingVolumeHistoryEntry* translucencyVolumeHistoryEntry =
                        nullptr;
                    if (translucencyVolumeSettings.temporal &&
                        translucencyVolumeHistory != nullptr && !view.historyReset) {
                        for (const TranslucencyLightingVolumeHistoryEntry& entry :
                             buffers.previousTranslucencyLightingVolume) {
                            if (entry.view == view.view.id &&
                                entry.dim == translucencyVolumeSettings.dim) {
                                translucencyVolumeHistoryEntry = &entry;
                            }
                        }
                    }

                    // temporal·blur 표지 갈래 입력이다(52.11절 TLV5b3 — 직전 표지는 history
                    // 항목에 있을 때만).
                    TranslucencyLightingVolumeMarkInputs translucencyVolumeMarkInputs;
                    if (translucencyVolumeMarked) {
                        for (uint32 cascade = 0; cascade < TranslucencyLightingVolumeCascadeCount;
                             ++cascade) {
                            translucencyVolumeMarkInputs.marks[cascade] =
                                translucencyVolumeMarkLists.marks[cascade];
                        }
                    }

                    const TranslucencyLightingVolumeMarkInputs* markInputs =
                        translucencyVolumeMarked ? &translucencyVolumeMarkInputs : nullptr;
                    if (translucencyVolumeHistoryEntry != nullptr) {
                        TranslucencyLightingVolumeTextures history;
                        for (uint32 cascade = 0; cascade < TranslucencyLightingVolumeCascadeCount;
                             ++cascade) {
                            if (translucencyVolumeMarked &&
                                !translucencyVolumeHistoryEntry->marks[cascade].IsNull()) {
                                auto historyMarks = graph.ImportTexture(
                                    translucencyVolumeHistoryEntry->marks[cascade],
                                    "TranslucentVolumeHistoryMark");
                                if (!historyMarks) {
                                    return Result<void>::Failure(historyMarks.Error());
                                }

                                translucencyVolumeMarkInputs.historyMarks[cascade] =
                                    historyMarks.Value();
                            }

                            auto ambient = graph.ImportTexture(
                                translucencyVolumeHistoryEntry->ambient[cascade],
                                "TranslucentVolumeHistoryAmbient");
                            auto directional = graph.ImportTexture(
                                translucencyVolumeHistoryEntry->directional[cascade],
                                "TranslucentVolumeHistoryDirectional");
                            if (!ambient || !directional) {
                                return Result<void>::Failure(!ambient ? ambient.Error()
                                                                      : directional.Error());
                            }

                            history.ambient[cascade] = ambient.Value();
                            history.directional[cascade] = directional.Value();
                        }

                        TranslucencyLightingVolumeTemporalSpace space;
                        FillTranslucencyLightingVolumeTemporalSpace(
                            view.view, translucencyVolumeBounds, translucencyVolumePreviousHistory,
                            translucencyVolumeSettings.dim,
                            translucencyVolumeSettings.historyWeight, space);
                        auto blended = AddTranslucencyLightingVolumeTemporalPasses(
                            graph, cache, *shaders_, translucencyLightingVolume_,
                            output.translucencyLightingVolume, history, space,
                            translucencyVolumeSettings.dim, markInputs);
                        if (!blended) {
                            return Result<void>::Failure(blended.Error());
                        }

                        output.translucencyLightingVolume = blended.Value();
                    }

                    // temporal이 켜진 view state view는 blur 앞 볼륨을 다음 프레임 history로
                    // 넘긴다(UE TranslucentLighting.cpp:2671–2677). 자라지 못하면 export한 handle을
                    // retire로 넘길 자리를 먼저 확보한다.
                    if (translucencyVolumeSettings.temporal &&
                        translucencyVolumeHistory != nullptr) {
                        if (auto reserved = retired.TryReserve(
                                retired.Size() + 3 * TranslucencyLightingVolumeCascadeCount);
                            !reserved) {
                            return reserved;
                        }

                        TranslucencyLightingVolumeHistoryEntry exported;
                        exported.view = view.view.id;
                        exported.dim = translucencyVolumeSettings.dim;
                        const auto retireExported = [&]() noexcept {
                            for (uint32 cascade = 0;
                                 cascade < TranslucencyLightingVolumeCascadeCount; ++cascade) {
                                const RenderHandle handles[] = {exported.ambient[cascade],
                                                                exported.directional[cascade],
                                                                exported.marks[cascade]};
                                for (const RenderHandle handle : handles) {
                                    if (!handle.IsNull()) {
                                        (void)retired.TryPushBack(handle);
                                    }
                                }
                            }
                        };
                        for (uint32 cascade = 0; cascade < TranslucencyLightingVolumeCascadeCount;
                             ++cascade) {
                            auto ambient = graph.ExportTexture(
                                output.translucencyLightingVolume.ambient[cascade]);
                            if (!ambient) {
                                retireExported();
                                return Result<void>::Failure(ambient.Error());
                            }

                            exported.ambient[cascade] = ambient.Value();
                            auto directional = graph.ExportTexture(
                                output.translucencyLightingVolume.directional[cascade]);
                            if (!directional) {
                                retireExported();
                                return Result<void>::Failure(directional.Error());
                            }

                            exported.directional[cascade] = directional.Value();
                            // 소비 표지도 넘긴다(52.11절 TLV5b3 — UE HistoryMark, 표지가 있을
                            // 때만).
                            if (translucencyVolumeMarked) {
                                auto marks =
                                    graph.ExportTexture(translucencyVolumeMarkLists.marks[cascade]);
                                if (!marks) {
                                    retireExported();
                                    return Result<void>::Failure(marks.Error());
                                }

                                exported.marks[cascade] = marks.Value();
                            }
                        }

                        if (auto pushed =
                                buffers.latestTranslucencyLightingVolume.TryPushBack(exported);
                            !pushed) {
                            // 위에서 자리를 확보했다.
                            retireExported();
                            return pushed;
                        }
                    }

                    // 공간 blur(52.9절 TLV4a — UE FilterTranslucencyLightingVolume, 주입 뒤)다.
                    if (translucencyVolumeSettings.blur) {
                        auto filtered = AddTranslucencyLightingVolumeFilterPasses(
                            graph, cache, *shaders_, translucencyLightingVolume_,
                            output.translucencyLightingVolume, translucencyVolumeSettings.dim,
                            markInputs);
                        if (!filtered) {
                            return Result<void>::Failure(filtered.Error());
                        }

                        output.translucencyLightingVolume = filtered.Value();
                    }

                    // debug 출력(52.12절 TLV7b2 — UE RenderTranslucencyLightingVolume 끝)이다.
                    if (translucencyVolumeDebugged && !output.debugPrint.IsNull()) {
                        if (!translucencyLightingVolumeDebug_.IsOpen()) {
                            if (!translucencyLightingVolumeDebugMissingReported_) {
                                translucencyLightingVolumeDebugMissingReported_ = true;
                                Log::Error(LogRenderer,
                                           "Renderer has no translucency lighting volume debug "
                                           "shaders in the engine shader set (recook the engine "
                                           "shaders with the Deferred render path); the volume "
                                           "debug output is not drawn");
                            }
                        } else {
                            TranslucencyLightingVolumeDebugInputs debugInputs;
                            debugInputs.view = &view.view;
                            debugInputs.space = translucencyVolumeConstants;
                            debugInputs.settings = translucencyVolumeSettings;
                            debugInputs.marks =
                                translucencyVolumeMarked ? &translucencyVolumeMarkLists : nullptr;
                            debugInputs.print = &output.debugPrint;
                            auto visible = AddTranslucencyLightingVolumeDebugPasses(
                                graph, cache, *shaders_, translucencyLightingVolumeDebug_,
                                debugInputs);
                            if (!visible) {
                                return Result<void>::Failure(visible.Error());
                            }

                            output.translucencyVolumeVisibleVoxels = visible.Value();
                        }
                    }
                }
            }

            // screen-space 반사(34.2절 RS10b — UE RenderScreenSpaceReflections, 조명 뒤·반사 합성
            // 앞): 추적 색은 이전 TAA history(historyReset·없음이면 현재 장면 색 — UE와 같다),
            // HZB는 이번 프레임 furthest다.
            // 추적한 Radia 반사가 있으면 그 자리에 넣고 SSR을 그리지 않는다(37.5o절 6.4). 아직
            // 구하지 못한 프레임은 거친 반사만 쓴다.
            const bool radiaReflection = TracesReflections(view.view.indirectLighting.reflection);
            lighting.screenSpaceReflections = viewRadiaReflection;
            output.radiaReflections = viewRadiaReflection;
            // 시간 AA가 아닌 view는 SSR 시간 필터를 거친다(34.2절 RS10c — 셰이더가 없으면 열 때
            // Error를 남겼고 SSR을 그리지 않는다).
            const bool ssrTemporal = ScreenSpaceReflectionTemporalRequired(
                view.view.temporalAA, desc_.screenSpaceReflectionTemporal);
            const ScreenSpaceReflectionQuality ssrQuality =
                !radiaReflection && screenSpaceReflectionsOpen_ && !finalHzb.furthest.IsNull() &&
                        (!ssrTemporal || screenSpaceReflectionsTemporalOpen_)
                    ? SelectScreenSpaceReflectionQuality(view.view.post,
                                                         desc_.screenSpaceReflectionQuality)
                    : ScreenSpaceReflectionQuality::Off;
            if (ssrQuality != ScreenSpaceReflectionQuality::Off) {
                IntVec2 historySize = view.view.bufferSize;
                IntVec2 historyRectMin = view.view.viewRectMin;
                IntVec2 historyRectSize = view.view.renderSize;
                float correction = 1.0f;
                GraphTexture traced = output.sceneColor;
                // SSR 입력 자리의 머티리얼이 만든 색(51.9.6절 PP6c)이 있으면 TAA history 대신
                // 그것을 추적한다(UE CustomSSRInput).
                bool customInput = false;
                for (const TemporalHistoryEntry& entry : buffers.previousSsrInput) {
                    if (!(entry.view == view.view.id) || view.historyReset) {
                        continue;
                    }

                    auto custom = graph.ImportTexture(entry.handle, "ScreenSpaceReflectionInput");
                    if (!custom) {
                        return Result<void>::Failure(custom.Error());
                    }

                    auto straight = StraightenHistory(graph, cache, entry, custom.Value());
                    if (!straight) {
                        return Result<void>::Failure(straight.Error());
                    }

                    if (straight.Value().color.IsNull()) {
                        continue;
                    }

                    customInput = true;
                    traced = straight.Value().color;
                    historySize = straight.Value().extent;
                    historyRectMin = straight.Value().rectMin;
                    historyRectSize = straight.Value().rectSize;
                    correction =
                        entry.preExposure > 0.0f ? view.view.preExposure / entry.preExposure : 1.0f;
                }

                if (!view.historyReset && !customInput) {
                    for (const TemporalHistoryEntry& entry : buffers.previousTemporal) {
                        // 장면 색 추출(RS10d3 — Forward+ SSR 전용)은 읽지 않는다(UE 데스크톱 SSR은
                        // TAA history만, 없으면 현재 장면 색).
                        if (!(entry.view == view.view.id) || !entry.temporalAA) {
                            continue;
                        }

                        auto straight =
                            TraceTemporalHistory(graph, cache, entry, importedTemporalHistory);
                        if (!straight) {
                            return Result<void>::Failure(straight.Error());
                        }

                        if (straight.Value().color.IsNull()) {
                            continue;
                        }

                        traced = straight.Value().color;
                        historySize = straight.Value().extent;
                        historyRectMin = straight.Value().rectMin;
                        historyRectSize = straight.Value().rectSize;
                        correction = entry.preExposure > 0.0f
                                         ? view.view.preExposure / entry.preExposure
                                         : 1.0f;
                    }
                }

                ScreenSpaceReflectionInputs ssrInputs;
                const bool velocityMissing = output.velocity.IsNull();
                ssrInputs.setup = ComputeScreenSpaceReflectionSetup(
                    ssrQuality, view.view.post, view.clipToPrevClip, view.view.viewRectMin,
                    view.view.renderSize, HzbSizeFor(view.view.renderSize), historySize,
                    historyRectMin, historyRectSize, correction, velocityMissing);
                ssrInputs.depth = lighting.depth;
                ssrInputs.gbufferA = lighting.gbufferA;
                ssrInputs.gbufferB = lighting.gbufferB;
                ssrInputs.gbufferC = lighting.gbufferC;
                ssrInputs.gbufferD = lighting.gbufferD;
                ssrInputs.hzb = finalHzb.furthest;
                // velocity가 없으면 셰이더가 읽지 않는다(마커) — 같은 크기 자원 자리를 채운다.
                ssrInputs.velocity = velocityMissing ? lighting.gbufferA : output.velocity;
                ssrInputs.sceneColor = traced;
                ssrInputs.bufferSize = view.view.bufferSize;
                ssrInputs.bindings = &bindings;
                auto traced2 = AddScreenSpaceReflectionsPass(graph, cache, *shaders_,
                                                             screenSpaceReflections_, ssrInputs);
                if (!traced2) {
                    return Result<void>::Failure(traced2.Error());
                }

                lighting.screenSpaceReflections = traced2.Value();
                output.screenSpaceReflections = traced2.Value();
                output.screenSpaceReflectionTraced = traced;
                if (ssrTemporal) {
                    // SSR 시간 필터(34.2절 RS10c — UE ETAAPassConfig::ScreenSpaceReflections): 직전
                    // 출력이 history, 노출은 직전 노출(cut에도 남는다)이다.
                    ScreenSpaceReflectionTemporalSetupInputs setupInputs;
                    setupInputs.clipToPrevClip = view.clipToPrevClip;
                    setupInputs.rectMin = view.view.viewRectMin;
                    setupInputs.rectSize = view.view.renderSize;
                    setupInputs.jitter =
                        view.view.temporalAA ? view.view.temporalJitter : Vec2(0.0f, 0.0f);
                    setupInputs.frameIndex = view.view.frameIndex;
                    setupInputs.preExposure = view.view.preExposure;
                    setupInputs.velocityMissing = velocityMissing;
                    ScreenSpaceReflectionTemporalInputs temporalInputs;
                    temporalInputs.reflections = traced2.Value();
                    temporalInputs.history = traced2.Value();
                    temporalInputs.exposure = traced2.Value();
                    for (const ScreenSpaceReflectionHistoryEntry& entry :
                         buffers.previousSsrHistory) {
                        if (!(entry.view == view.view.id) || view.historyReset) {
                            continue;
                        }

                        auto history = graph.ImportTexture(entry.handle, "SsrHistory");
                        if (!history) {
                            return Result<void>::Failure(history.Error());
                        }

                        temporalInputs.history = history.Value();
                        setupInputs.historyPresent = true;
                        setupInputs.historyExtent = entry.extent;
                        setupInputs.historyRectMin = entry.rectMin;
                        setupInputs.historyRectSize = entry.rectSize;
                        setupInputs.historyPreExposure = entry.preExposure;
                    }

                    for (const ExposureEntry& entry : buffers.temporalExposure) {
                        if (!(entry.view == view.view.id)) {
                            continue;
                        }

                        auto exposure = graph.ImportTexture(entry.handle, "SsrExposure");
                        if (!exposure) {
                            return Result<void>::Failure(exposure.Error());
                        }

                        importedExposure = exposure.Value();
                        importedExposureHandle = entry.handle;
                        temporalInputs.exposure = exposure.Value();
                        setupInputs.exposurePresent = true;
                    }

                    temporalInputs.setup = ComputeScreenSpaceReflectionTemporalSetup(setupInputs);
                    temporalInputs.depth = lighting.depth;
                    temporalInputs.velocity = velocityMissing ? traced2.Value() : output.velocity;
                    temporalInputs.bufferSize = view.view.bufferSize;
                    temporalInputs.bindings = &bindings;
                    auto filtered = AddScreenSpaceReflectionsTemporalPass(
                        graph, cache, *shaders_, screenSpaceReflectionsTemporal_, temporalInputs);
                    if (!filtered) {
                        return Result<void>::Failure(filtered.Error());
                    }

                    lighting.screenSpaceReflections = filtered.Value();
                    output.screenSpaceReflectionsTemporal = filtered.Value();
                    output.screenSpaceReflectionTemporalSetup = temporalInputs.setup;
                    // 목록이 자라지 못하면 export한 handle을 retire로 넘길 자리를 먼저 확보한다.
                    if (auto reserved = retired.TryReserve(retired.Size() + 1); !reserved) {
                        return reserved;
                    }

                    auto historyHandle = graph.ExportTexture(filtered.Value());
                    if (!historyHandle) {
                        return Result<void>::Failure(historyHandle.Error());
                    }

                    if (auto pushed =
                            buffers.latestSsrHistory.TryPushBack(ScreenSpaceReflectionHistoryEntry{
                                view.view.id, historyHandle.Value(), view.view.bufferSize,
                                view.view.viewRectMin, view.view.renderSize,
                                view.view.preExposure});
                        !pushed) {
                        // 위에서 자리를 확보했다.
                        (void)retired.TryPushBack(historyHandle.Value());
                        return pushed;
                    }
                }
            }

            if (lighting.screenSpaceReflections.IsNull()) {
                if (ssrEmpty.IsNull()) {
                    auto empty = CreateScreenSpaceReflectionsEmptyTexture(graph);
                    if (!empty) {
                        return Result<void>::Failure(empty.Error());
                    }

                    ssrEmpty = empty.Value();
                }

                lighting.screenSpaceReflections = ssrEmpty;
            }

            // sky light·반사 capture 합성(34.2절 RS10a — UE ReflectionEnvironmentAndSky, 조명 뒤
            // 가산)이다.
            if (auto added = AddDeferredLightingPass(graph, cache, *shaders_,
                                                     reflectionEnvironment_, lighting, true);
                !added) {
                return added;
            }

            if (output.layeredClosures) {
                // closure마다 구한 빛이 있으면 번호마다 한 번 그린다. 그 뒤의 closure와, 구하지
                // 않은 view는 화면 전체의 빛으로 한 번에 그린다(LayeredSurface 14.3절).
                for (uint32 index = 0; index < layeredRadia.count; ++index) {
                    DeferredLightingInputs closure = lighting;
                    closure.layeredClosureFirst = index;
                    closure.layeredClosureEnd = index + 1;
                    if (!layeredRadia.irradiance[index].IsNull()) {
                        closure.screenIndirectIrradiance = layeredRadia.irradiance[index];
                        closure.layeredIndirect = LayeredIndirectOwnGather;
                    }

                    if (!layeredRadia.reflection[index].IsNull()) {
                        closure.screenSpaceReflections = layeredRadia.reflection[index];
                        closure.layeredIndirect |= LayeredIndirectOwnReflection;
                    }

                    if (auto added = addLayeredLighting(layeredClosureReflection_, closure, true);
                        !added) {
                        return added;
                    }
                }

                if (layeredRadia.count < output.layeredClosureCount) {
                    DeferredLightingInputs rest = lighting;
                    rest.layeredClosureFirst = layeredRadia.count;
                    if (auto added = addLayeredLighting(layeredClosureReflection_, rest, true);
                        !added) {
                        return added;
                    }
                }
            }

            if (output.deferredToonLighting) {
                DeferredLightingInputs toon = lighting;
                toon.toonProfileAtlas = toonProfileAtlas;
                if (auto added = AddDeferredLightingPass(graph, cache, *shaders_, toonReflection_,
                                                         toon, true);
                    !added) {
                    return added;
                }
            }

            // ambient cubemap 합성(52.9절 TLV4b — UE AddPostProcessingAmbientCubemap, 간접광 합성
            // 단계·장면 색 가산)이다. 셰이더가 없으면(옛 쿠킹) 항목이 빠지므로 Error 한 번이다.
            if (!ambientCubemapDraws.IsEmpty()) {
                if (!ambientCubemapComposite_.IsOpen()) {
                    if (!ambientCubemapCompositeMissingReported_) {
                        ambientCubemapCompositeMissingReported_ = true;
                        Log::Error(LogRenderer,
                                   "AmbientCubemapCompositePixel is missing from the engine shader "
                                   "set (recook the engine shaders); Deferred views draw without "
                                   "their ambient cubemaps");
                    }
                } else if (auto added = AddAmbientCubemapCompositePass(
                               graph, cache, *shaders_, ambientCubemapComposite_, lighting,
                               ambientCubemapDraws);
                           !added) {
                    return added;
                }
            }

            // SubsurfaceProfile 재합성(32.6.13절 RS9b2b — UE AddSubsurfacePass의 Bypass): 산란 켬
            // view의 mask에 profile 모델이 있으면 조명 pass 바로 뒤(sky atmosphere·height fog
            // 앞)다. 셰이더가 없으면 base color 1 조명이 그대로 남으므로 Error 한 번이다.
            // profile 모델은 SubsurfaceProfile·Eye다(UE SHADINGMODEL_SUBSURFACE_PROFILE_MASK
            // — 32.10절 RS9b5a).
            const uint32 profileModel =
                (1u << static_cast<uint32>(ShadingModel::SubsurfaceProfile)) |
                (1u << static_cast<uint32>(ShadingModel::Eye));
            if (view.view.subsurfaceScattering && (output.shadingModelMask & profileModel) != 0) {
                // 재합성이 읽는 산란 결과(32.8.5절 RS9b3c)다. 분리형이 돌지 않으면 비어 있고
                // 재합성은 Bypass다.
                GraphTexture scatterResult{};
                SubsurfaceViewport scatterViewport;
                double scatterScaleX = 0.0;
                // 타일 분류(32.8.3절 RS9b3a — UE ClassifySSSTiles: 산란 모드 FullRes·HalfRes만).
                if (view.view.subsurfaceMode != SubsurfaceMode::Bypass) {
                    if (!subsurfaceTilesOpen_) {
                        if (!subsurfaceTilesMissingReported_) {
                            subsurfaceTilesMissingReported_ = true;
                            Log::Error(LogRenderer,
                                       "Renderer subsurface scattering needs "
                                       "SubsurfaceTileMarkCompute in the engine shader set; "
                                       "subsurface tiles are not classified");
                        }
                    } else {
                        SubsurfaceTileInputs tiles;
                        tiles.depth = depth.Value();
                        tiles.gbufferB = output.gbufferB;
                        tiles.gbufferD = lighting.gbufferD;
                        tiles.subsurfaceProfileAtlas = subsurfaceAtlas;
                        tiles.sceneExtent = IntVec2(static_cast<int32>(depthDesc.width),
                                                    static_cast<int32>(depthDesc.height));
                        tiles.viewRectMin = view.view.viewRectMin;
                        tiles.renderSize = view.view.renderSize;
                        tiles.halfRes = view.view.subsurfaceMode == SubsurfaceMode::HalfRes;
                        tiles.subpixelThreshold = view.view.subsurfaceSubpixelThreshold;
                        tiles.sssScaleX = SubsurfaceScaleX(view.view.viewToClip.At(0, 0),
                                                           view.view.subsurfaceScale);
                        tiles.bindings = &bindings;
                        tiles.bindFailures = &subsurfaceTileBindFailures_;
                        auto classified = AddSubsurfaceTilePasses(graph, cache, *shaders_,
                                                                  subsurfaceTiles_, tiles);
                        if (!classified) {
                            return Result<void>::Failure(classified.Error());
                        }

                        output.subsurfaceTileDimension = classified.Value().tileDimension;
                        output.subsurfaceTileFlags = classified.Value().flags;
                        output.subsurfaceTileLists = classified.Value().lists;
                        output.subsurfaceTileCounts = classified.Value().counts;
                        output.subsurfaceTileDispatch = classified.Value().dispatch;
                        // setup·분리형(32.8.4절 RS9b3b — UE 강제 분리형 갈래).
                        if (!subsurfaceSeparableOpen_) {
                            if (!subsurfaceSeparableMissingReported_) {
                                subsurfaceSeparableMissingReported_ = true;
                                Log::Error(LogRenderer,
                                           "Renderer subsurface scattering needs "
                                           "SubsurfaceSetupCompute in the engine shader set; "
                                           "subsurface pixels are not scattered");
                            }
                        } else {
                            SubsurfaceSeparableInputs separable;
                            separable.sceneColor = output.sceneColor;
                            separable.depth = depth.Value();
                            separable.gbufferB = output.gbufferB;
                            separable.gbufferD = lighting.gbufferD;
                            separable.subsurfaceProfileAtlas = subsurfaceAtlas;
                            separable.tiles = classified.Value();
                            separable.sceneExtent = tiles.sceneExtent;
                            separable.viewRectMin = view.view.viewRectMin;
                            separable.renderSize = view.view.renderSize;
                            separable.halfRes = tiles.halfRes;
                            separable.sampleSet = view.view.subsurfaceSampleSet;
                            separable.bilinearFilter = view.view.subsurfaceBilinearFilter;
                            separable.sssScaleX = tiles.sssScaleX;
                            separable.sssScaleZ = SubsurfaceScaleZ(view.view.viewToClip.At(0, 0),
                                                                   view.view.subsurfaceScale);
                            separable.bindings = &bindings;
                            separable.bindFailures = &subsurfaceSeparableBindFailures_;
                            // 강제 분리형이 아니면 Burley AFIS 갈래다(32.9절 RS9b4 — UE
                            // bForceRunningInSeparable). Burley 셰이더가 없으면 Error 한 번
                            // 뒤 강제 분리형으로 돈다.
                            const bool burleyPath =
                                !view.view.subsurfaceForceSeparable && subsurfaceBurleyOpen_;
                            if (!view.view.subsurfaceForceSeparable && !subsurfaceBurleyOpen_ &&
                                !subsurfaceBurleyMissingReported_) {
                                subsurfaceBurleyMissingReported_ = true;
                                Log::Error(LogRenderer,
                                           "Renderer subsurface Burley scattering needs "
                                           "SubsurfaceBurleyProfileIdClearCompute in the engine "
                                           "shader set; Burley profiles use the separable filter");
                            }

                            Result<SubsurfaceSeparableOutputs> scattered =
                                Result<SubsurfaceSeparableOutputs>::Failure(
                                    ErrorCode::InvalidArgument);
                            if (burleyPath) {
                                SubsurfaceBurleyPassInputs burley;
                                burley.separable = separable;
                                burley.separable.bindFailures = &subsurfaceBurleyBindFailures_;
                                burley.gbufferA = output.gbufferA;
                                burley.numSamplesOverride =
                                    view.view.subsurfaceBurleyNumSamplesOverride;
                                burley.minMipsTileCount =
                                    view.view.subsurfaceBurleyMinMipsTileCount;
                                burley.profileIdCache = view.view.subsurfaceBurleyProfileIdCache;
                                burley.bilateralNormal = view.view.subsurfaceBurleyBilateralNormal;
                                // 재투영 입력(32.9.5절 — velocity는 historyReset view에 없다)이다.
                                burley.velocity = output.velocity;
                                burley.clipToPrevClip = view.clipToPrevClip;
                                // 직전 품질 history는 산란 extent가 같을 때만 쓴다(UE
                                // RegisterExternalRenderTarget — 다르면 1×1 검정).
                                for (const SubsurfaceHistoryEntry& entry :
                                     buffers.previousSubsurfaceHistory) {
                                    if (entry.view == view.view.id &&
                                        entry.extent == classified.Value().viewport.extent) {
                                        auto history = graph.ImportTexture(
                                            entry.handle, "SubsurfaceBurleyHistory");
                                        if (!history) {
                                            return Result<void>::Failure(history.Error());
                                        }

                                        burley.history = history.Value();
                                    }
                                }

                                // UE BufferUVJitter = jitter(render 픽셀) ÷ render 크기 × 산란 UV
                                // viewport 크기다(TAA가 아니면 0).
                                const SubsurfaceViewport& scatter = classified.Value().viewport;
                                if (view.view.temporalAA) {
                                    burley.jitterUv =
                                        Vec2(view.view.temporalJitter.x /
                                                 static_cast<float>(view.view.renderSize.x) *
                                                 (static_cast<float>(scatter.rectSize.x) /
                                                  static_cast<float>(scatter.extent.x)),
                                             view.view.temporalJitter.y /
                                                 static_cast<float>(view.view.renderSize.y) *
                                                 (static_cast<float>(scatter.rectSize.y) /
                                                  static_cast<float>(scatter.extent.y)));
                                }

                                auto burleyResult = AddSubsurfaceBurleyPasses(
                                    graph, cache, *shaders_, subsurfaceTiles_, subsurfaceSeparable_,
                                    subsurfaceBurley_, burley);
                                if (!burleyResult) {
                                    return Result<void>::Failure(burleyResult.Error());
                                }

                                output.subsurfaceSetupMipCount = burleyResult.Value().setupMipCount;
                                output.subsurfaceTileTypeFlags =
                                    burleyResult.Value().scattered.tileTypeFlags;
                                output.subsurfaceProfileIds = burleyResult.Value().profileIds;
                                output.subsurfaceQualityHistory = burleyResult.Value().history;
                                // 새 history를 다음 프레임 입력으로 export한다(32.9.5절). 목록이
                                // 자라지 못하면 export한 handle을 retire로 넘길 자리를 먼저
                                // 확보한다.
                                if (auto reserved = retired.TryReserve(retired.Size() + 1);
                                    !reserved) {
                                    return reserved;
                                }

                                auto historyHandle =
                                    graph.ExportTexture(burleyResult.Value().history);
                                if (!historyHandle) {
                                    return Result<void>::Failure(historyHandle.Error());
                                }

                                if (auto pushed = buffers.latestSubsurfaceHistory.TryPushBack(
                                        SubsurfaceHistoryEntry{view.view.id, historyHandle.Value(),
                                                               classified.Value().viewport.extent});
                                    !pushed) {
                                    // 위에서 자리를 확보했다.
                                    (void)retired.TryPushBack(historyHandle.Value());
                                    return pushed;
                                }

                                scattered = Result<SubsurfaceSeparableOutputs>::Success(
                                    burleyResult.Value().scattered);
                            } else {
                                scattered = AddSubsurfaceSeparablePasses(
                                    graph, cache, *shaders_, subsurfaceSeparable_, separable);
                            }

                            if (!scattered) {
                                return Result<void>::Failure(scattered.Error());
                            }

                            output.subsurfaceSetup = scattered.Value().setup;
                            output.subsurfaceSubpassOne = scattered.Value().subpassOne;
                            output.subsurfaceSubpassTwo = scattered.Value().subpassTwo;
                            scatterResult = scattered.Value().subpassTwo;
                            scatterViewport = classified.Value().viewport;
                            scatterScaleX = tiles.sssScaleX;
                        }
                    }
                }

                if (!subsurfaceRecombineOpen_) {
                    if (!subsurfaceRecombineMissingReported_) {
                        subsurfaceRecombineMissingReported_ = true;
                        Log::Error(LogRenderer,
                                   "Renderer subsurface scattering needs "
                                   "SubsurfaceRecombinePixel in the engine shader set; "
                                   "SubsurfaceProfile pixels stay lit with base color 1");
                    }
                } else {
                    SubsurfaceRecombineInputs recombine;
                    recombine.sceneColor = output.sceneColor;
                    recombine.gbufferB = output.gbufferB;
                    recombine.gbufferC = output.gbufferC;
                    recombine.gbufferD = lighting.gbufferD;
                    recombine.depth = depth.Value();
                    recombine.subsurfaceProfileAtlas = subsurfaceAtlas;
                    // 산란 결과가 있으면 view 모드(32.8.5절 RS9b3c), 없으면 Bypass다(모드 Bypass,
                    // 또는 분리형·타일 셰이더가 없음 — 위에서 Error 한 번).
                    SubsurfaceMode recombineMode = SubsurfaceMode::Bypass;
                    if (!scatterResult.IsNull()) {
                        recombineMode = view.view.subsurfaceMode == SubsurfaceMode::HalfRes
                                            ? SubsurfaceMode::HalfRes
                                            : SubsurfaceMode::FullRes;
                        recombine.mode = recombineMode == SubsurfaceMode::HalfRes
                                             ? SubsurfaceRecombineModeHalfRes
                                             : SubsurfaceRecombineModeFullRes;
                        recombine.scatter = scatterResult;
                        recombine.scatterViewport = scatterViewport;
                        recombine.sssScaleX = scatterScaleX;
                    } else {
                        recombine.mode = SubsurfaceRecombineModeBypass;
                    }

                    recombine.extent = IntVec2(static_cast<int32>(depthDesc.width),
                                               static_cast<int32>(depthDesc.height));
                    recombine.viewRectMin = view.view.viewRectMin;
                    recombine.renderSize = view.view.renderSize;
                    recombine.bindings = &bindings;
                    recombine.bindFailures = &subsurfaceRecombineBindFailures_;
                    auto recombined = AddSubsurfaceRecombinePass(graph, cache, *shaders_,
                                                                 subsurfaceRecombine_, recombine);
                    if (!recombined) {
                        return Result<void>::Failure(recombined.Error());
                    }

                    output.sceneColorBeforeSubsurface = output.sceneColor;
                    output.sceneColor = recombined.Value();
                    output.subsurfaceRecombineMode = recombineMode;
                }
            }

            // 겉층의 거친 굴절(LayeredSurface 11.2절): 산란까지 끝난 색을 흐리고 최상층 빛을
            // 더한다.
            if (roughRefraction) {
                LayeredRoughRefractionInputs blur;
                blur.sceneColor = output.sceneColor;
                blur.topLight = output.layeredTopLight;
                blur.depth = depth.Value();
                blur.layeredSurface = output.layeredSurface;
                blur.blurScale = view.layeredRoughRefraction.blurScale;
                blur.extent = IntVec2(static_cast<int32>(depthDesc.width),
                                      static_cast<int32>(depthDesc.height));
                blur.viewRectMin = view.view.viewRectMin;
                blur.renderSize = view.view.renderSize;
                blur.bindings = &bindings;
                auto blurred = AddLayeredRoughRefractionPasses(graph, cache, *shaders_,
                                                               layeredRoughRefraction_, blur);
                if (!blurred) {
                    return Result<void>::Failure(blurred.Error());
                }

                output.sceneColorBeforeRoughRefraction = output.sceneColor;
                output.sceneColor = blurred.Value();
            }
        }

        const bool translucentDraws = drawMaterials && !view.translucentBatches.IsEmpty();
        // 이종 볼륨(47.5d절 HV5)도 안개 평가에 먼 하늘빛 LUT·Fog 묶음·볼륨 안개 적분 볼륨을 읽는다.
        const bool heterogeneousVolumesDrawn = !view.heterogeneousVolumes.volumes.IsEmpty();
        // 볼륨 라이트맵 표본 구(Ignis 14.19.5절)다. 불투명 장면·하늘 뒤, 안개 앞이라 구에도 안개가
        // 낀다.
        if (view.view.showVolumeLightmapSamples && hasVolumeLightmap && drawMaterials &&
            !view.reflectionCapture) {
            if (!volumeLightmapSamples_.IsOpen()) {
                if (!volumeLightmapSamplesMissingReported_) {
                    volumeLightmapSamplesMissingReported_ = true;
                    Log::Error(LogRenderer,
                               "The engine shader set has no VolumeLightmapSamples shaders (they "
                               "are cooked for development only); volume lightmap samples are not "
                               "drawn");
                }
            } else {
                auto bricks = renderer_->FindVolumeLightmaps(scene)->SampleBricks();
                if (!bricks) {
                    return Result<void>::Failure(bricks.Error());
                }

                if (auto used = useVolumeLightmap(); !used) {
                    return used;
                }

                VolumeLightmapSamplesInputs samples;
                samples.sceneColor = output.sceneColor;
                samples.sceneDepth = depthAttachment;
                samples.depthFormat = sceneDepthFormat_;
                samples.sampleCount = viewSamples;
                samples.bindings = &bindings;
                samples.viewRectMin = view.view.viewRectMin;
                samples.renderSize = view.view.renderSize;
                samples.volumeConstants = volumeLightmapConstants;
                samples.stack = volumeLightmapStack;
                samples.ambient = volumeLightmapAmbient;
                samples.bricks = bricks.Value();
                samples.brickSize = volumeLightmaps->Layout().brickSize;
                samples.texelBufferElements = device.Caps().limits.texelBufferElements;
                samples.settings = desc_.volumeLightmapSamples;
                if (auto added = AddVolumeLightmapSamplesPass(graph, cache, *shaders_,
                                                              volumeLightmapSamples_, samples);
                    !added) {
                    return added;
                }
            }
        }

        // 단순 요소 일반 경로(39.5a절 RS13a — 불투명 장면·하늘 뒤, 안개 앞: UE base pass 단순
        // 요소처럼 안개를 받는다)다. 셰이더가 없으면(옛 쿠킹) 그리지 않고 Error 한 번이다.
        if (!view.simpleElements.IsEmpty()) {
            SimpleElementPassInputs simpleInputs;
            simpleInputs.vertices = &view.simpleElements;
            simpleInputs.sceneColor = output.sceneColor;
            simpleInputs.depth = depthAttachment;
            simpleInputs.depthFormat = sceneDepthFormat_;
            simpleInputs.sampleCount = viewSamples;
            simpleInputs.viewRectMin = view.view.viewRectMin;
            simpleInputs.renderSize = view.view.renderSize;
            simpleInputs.textures = SimpleElementTextureSource{&device, &handles, &importedTextures,
                                                               &simpleSpriteFailedReports_};
            simpleInputs.collectionMask =
                SimpleElementCollectionBit(RenderSimpleElementCollection::Normal) |
                (ROCKS_DEBUG_DRAWING
                     ? 0u
                     : SimpleElementCollectionBit(RenderSimpleElementCollection::Debug));
            if (auto added = AddSimpleElementPass(graph, cache, *shaders_, simpleInputs); !added) {
                if (added.Error() != ErrorCode::NotFound) {
                    return added;
                }

                if (!simpleElementShadersMissingReported_) {
                    simpleElementShadersMissingReported_ = true;
                    Log::Error(LogRenderer, "The engine shader set has no SimpleElement shaders "
                                            "(an old cook); simple elements are not drawn");
                }
            }
        }

        // Fog 상수 묶음(28.2절 — 안개 pass와 투명 pass가 쓴다, 안개 없는 view는
        // NoHeightFogConstants)이다. 투명 pass용으로 SkyAtmosphere도 묶는다. 볼륨 구름(44.5f절
        // VC6b — 추적 안·합성 안개)도 같은 블록을 묶는다.
        SharedConstantBindings* fogBindings = nullptr;
        ConstantBlock* fogBlockForClouds = nullptr;
        // 구름 pass를 그리는 view다(셰이더 없음은 아래에서 그리지 않는다 — 반사·sky capture
        // view(44.5f절 VC6c2)와 직교 view(VC6e)는 직접 배치로, MSAA view(VC6g)는 표본별 합성으로
        // 그린다).
        const bool cloudsTraced =
            drawMaterials && view.volumetricCloud && volumetricCloud_.IsOpen();
        const bool cloudFogResources = cloudsTraced;
        // 구름을 볼륨 렌더 타깃으로 그리는 view다(반투명 위 구름 — 44.5f절 VC6h2, 직접 배치는
        // 버퍼가 없다).
        const bool cloudsInRenderTarget = cloudsTraced && !view.reflectionCapture &&
                                          view.view.projection != ViewProjection::Orthographic;
        // 반투명 pass가 덮는 구름 버퍼(44.5f절 VC6h2 — Mode 1 추적, Mode 0 재구성 결과)다. 구름을
        // 그리지 못하면 비어 있고 반투명 pass가 dummy를 묶는다.
        VolumetricCloudTraceTargets cloudOnTranslucent{};
        // 볼륨 안개(40.5b절 VF2)는 셰이더가 열렸을 때만 적용한다(아니면 적용 마커를 끈 상수 — Error
        // 한 번).
        const bool volumetricFogDrawn =
            drawMaterials && view.fog && view.volumetricFog.enabled && volumetricFog_.IsOpen();
        if (drawMaterials && view.fog && view.volumetricFog.enabled && !volumetricFog_.IsOpen() &&
            !volumetricFogMissingReported_) {
            volumetricFogMissingReported_ = true;
            Log::Error(LogRenderer, "The engine shader set has no volumetric fog shaders (an old "
                                    "cook); volumetric fog is not drawn");
        }

        // 직전 볼륨 안개 history(40.5c절 VF3)와 이어 쓰는가다.
        const VolumetricFogSettings& volumetricFogSettings = renderer_->GetVolumetricFogSettings();
        const VolumetricFogHistoryEntry* volumetricFogHistoryEntry = nullptr;
        for (const VolumetricFogHistoryEntry& entry : buffers.previousVolumetricFog) {
            if (entry.view == view.view.id) {
                volumetricFogHistoryEntry = &entry;
            }
        }

        VolumetricFogHistoryState volumetricFogHistory;
        if (volumetricFogHistoryEntry != nullptr) {
            volumetricFogHistory.present = true;
            volumetricFogHistory.grid = volumetricFogHistoryEntry->grid;
            volumetricFogHistory.zParams = volumetricFogHistoryEntry->zParams;
            volumetricFogHistory.preExposure = volumetricFogHistoryEntry->preExposure;
        }

        const bool volumetricFogHistoryUsable =
            volumetricFogDrawn &&
            VolumetricFogHistoryUsable(volumetricFogSettings, view.volumetricFog, view.historyReset,
                                       volumetricFogHistory);

        // 굴절 pass도 Fog 상수의 이종 볼륨 칸을 읽는다(47.5e절 HV6c1).
        if (drawMaterials && (view.fog || translucentDraws || cloudFogResources ||
                              heterogeneousVolumesDrawn || !view.distortionBatches.IsEmpty())) {
            auto fogBlock = FogConstantBlock(buffers, viewIndex);
            if (!fogBlock) {
                return Result<void>::Failure(fogBlock.Error());
            }

            HeightFogConstants fogConstants = view.fogConstants;
            // 구름 버퍼 크기는 배치의 합성 원본 크기다(44.5g절 VC8e1 — 프레임 번호와 무관하다).
            const IntVec2 cloudBufferSize =
                VolumetricCloudRenderTargetOf(view.view.viewRectMin, view.view.renderSize,
                                              view.volumetricCloudMode, 0u,
                                              view.volumetricCloudSettings.renderTargetScale)
                    .reconstructSize;
            ApplyVolumetricCloudOnTranslucent(fogConstants, view.volumetricCloudSettings,
                                              cloudBufferSize, cloudsInRenderTarget);
            // 반투명 위 이종 볼륨(47.5e절 HV6c1 — 카메라 기록이 없으면 0)이다.
            fogConstants.heterogeneousVolumeOnTranslucent =
                HeterogeneousVolumeOnTranslucentConstants(
                    renderer_->GetHeterogeneousVolumeSettings(), view.view,
                    view.heterogeneousVolumeShadows);
            if (!volumetricFogDrawn) {
                fogConstants.volumetricFogControls.x = 0.0f;
            } else {
                // 시간 재투영 칸(40.5c절 VF3)이다.
                ApplyVolumetricFogTemporalConstants(
                    volumetricFogSettings, view.volumetricFog, view.view,
                    volumetricFogHistoryUsable, volumetricFogHistory.preExposure,
                    volumetricFogHistoryEntry != nullptr &&
                        !volumetricFogHistoryEntry->conservativeDepth.IsNull(),
                    fogConstants);
                // 반사·sky capture는 삼선형이다(43.5g절 BW6a — UE RenderingReflectionCaptureMask).
                if (view.reflectionCapture || view.skyLightCapture) {
                    fogConstants.volumetricFogTemporal.w = 0;
                }

                // 구운 산란광과 하늘 가림(30.7.3절 RS7e5a)이다. 동적 확산 GI를 그리는 view는
                // 구운 간접광 대신 동적 하늘빛을 쓴다(30.6.5절).
                const shader::ShaderFloat4& skyParameters = sky.values.skyLightParameters;
                ApplyVolumetricFogVolumeLightmap(
                    hasVolumeLightmap && !replacesBakedDiffuse,
                    static_cast<RenderSkyLightDiffuse>(static_cast<uint32>(skyParameters.y)),
                    skyParameters.z > 0.0f, fogConstants);
            }

            if (auto set = fogBlock.Value()->SetStruct(fogConstants); !set) {
                return set;
            }

            if (auto committed = fogBlock.Value()->Commit(device); !committed) {
                return committed;
            }

            auto fogCopy = graph.Arena().TryNew<SharedConstantBindings>(bindings);
            if (!fogCopy) {
                return Result<void>::Failure(fogCopy.Error());
            }

            if (!fogCopy.Value()->Bind("Fog", fogBlock.Value())) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            fogBindings = fogCopy.Value();
            fogBlockForClouds = fogBlock.Value();
        }

        // 지역 안개 볼륨(40.5e절 LFV1·40.5f절 LFV2): 헤더·볼륨 값과 tile 목록을 올린다(없으면
        // 헤더만). 볼륨 안개 MaterialSetup과 안개 pass가 같은 buffer를 읽는다.
        GraphBufferView localFogVolumeData;
        GraphBufferView localFogVolumeTiles;
        if (drawMaterials && (view.fog || cloudFogResources)) {
            Array<shader::ShaderFloat4> fogVolumeData(*allocator_);
            if (auto packed =
                    PackLocalFogVolumeData(view.localFogVolumes, view.localFogVolumeLighting,
                                           view.localFogVolumeSkyColor, fogVolumeData);
                !packed) {
                return packed;
            }

            auto fogVolumeView =
                UploadFloat4Buffer(graph, fogVolumeData.View(), "LocalFogVolumeData");
            auto fogVolumeTiles = UploadUintBuffer(graph, view.localFogVolumes.tileData.View(),
                                                   "LocalFogVolumeTiles");
            if (!fogVolumeView || !fogVolumeTiles) {
                return Result<void>::Failure(!fogVolumeView ? fogVolumeView.Error()
                                                            : fogVolumeTiles.Error());
            }

            localFogVolumeData = fogVolumeView.Value();
            localFogVolumeTiles = fogVolumeTiles.Value();
        }

        // 볼륨 안개(40.5b절 VF2 — UE ComputeVolumetricFog: 조명·그림자 뒤, 안개 pass 앞)다. 안개
        // pass· 투명 pass가 적분 볼륨을 읽는다(끄면 1×1×1 — 적용 마커 0이라 읽지 않는다).
        GraphTexture volumetricFogIntegrated;
        if (volumetricFogDrawn) {
            DeferredLightingInputs fogLighting;
            fogLighting.screenAmbientOcclusion = aoWhite;
            fogLighting.screenIndirectIrradiance = viewRadiaTranslucency.volume.IsNull()
                                                       ? viewTranslucencyVolume
                                                       : viewRadiaTranslucency.volume;
            fogLighting.radiaTranslucency = viewRadiaTranslucency.grid;
            fogLighting.radiaWorldProbeTable = viewRadiaTranslucency.probeTable;
            fogLighting.radiaWorldProbeCells = viewRadiaTranslucency.probeCells;
            fogLighting.lightData = lightGridOutput.lightDataView;
            fogLighting.lightGrid = lightGridOutput.gridView;
            fogLighting.shadowAtlas = sampledAtlas;
            fogLighting.virtualShadows = viewVirtualShadows;
            fogLighting.skyLightCube = sky.cube;
            fogLighting.skyIrradiance = sky.irradiance;
            fogLighting.preintegratedGf = sky.preintegratedGf;
            fogLighting.lightProfileAtlas = sky.lightProfileAtlas;
            fogLighting.rectLightAtlas = rectLightAtlas;
            fogLighting.reflectionCubeArray = reflectionArray;
            fogLighting.subsurfaceProfileAtlas = subsurfaceAtlas;
            // 대기 광원의 구름 그림자 맵(44.5d절 VC4b4 — LightScattering이 읽는다)이다.
            if (auto sampled = sampledCloudShadowMaps(fogLighting.cloudShadowMaps); !sampled) {
                return sampled;
            }

            fogLighting.viewRectMin = view.view.viewRectMin;
            fogLighting.renderSize = view.view.renderSize;
            VolumetricFogInputs volumeInputs;
            volumeInputs.grid = view.volumetricFog.grid;
            volumeInputs.lighting = &fogLighting;
            volumeInputs.bindings = fogBindings;
            volumeInputs.sceneDepth = depth.Value();
            volumeInputs.conservativeDepth = volumetricFogSettings.conservativeDepth;
            volumeInputs.distantSkyLightLut = skyDistantLight;
            // 구름 그림자 표본 값(44.5d절 VC4b4 — GLES uniform 상한 때문에 상수 slot 대신
            // buffer)이다.
            auto fogSampling = cloudShadowSamplingBuffer();
            if (!fogSampling) {
                return Result<void>::Failure(fogSampling.Error());
            }

            volumeInputs.cloudShadowSampling = fogSampling.Value();
            // 볼륨 머티리얼 voxel화(40.5i절 VF5 — MaterialSetup 앞)다.
            auto voxels = AddVolumetricFogVoxelizePasses(
                device, handles, graph, cache, importedTextures, imported, buffers, *renderScene,
                *gpuScene, parameters, *fogBindings, view);
            if (!voxels) {
                return Result<void>::Failure(voxels.Error());
            }

            volumeInputs.voxels = voxels.Value();
            volumeInputs.localFogVolumeData = localFogVolumeData;
            volumeInputs.localFogVolumeTiles = localFogVolumeTiles;
            // 볼륨 라이트맵(30.7.3절 RS7e5a)이다.
            if (auto used = useVolumeLightmap(); !used) {
                return used;
            }

            volumeInputs.volumeLightmapConstants = volumeLightmapConstants;
            volumeInputs.volumeLightmapStack = volumeLightmapStack;
            volumeInputs.volumeLightmapAmbient = volumeLightmapAmbient;
            if (volumetricFogHistoryUsable) {
                auto history = graph.ImportTexture(volumetricFogHistoryEntry->scattering,
                                                   "VolumetricFogScatteringHistory");
                if (!history) {
                    return Result<void>::Failure(history.Error());
                }

                volumeInputs.lightScatteringHistory = history.Value();
                ++lastFrameVolumetricFogHistoryViews_;
                if (volumetricFogSettings.conservativeDepth &&
                    !volumetricFogHistoryEntry->conservativeDepth.IsNull()) {
                    auto previousDepth =
                        graph.ImportTexture(volumetricFogHistoryEntry->conservativeDepth,
                                            "VolumetricFogConservativeDepthHistory");
                    if (!previousDepth) {
                        return Result<void>::Failure(previousDepth.Error());
                    }

                    volumeInputs.prevConservativeDepth = previousDepth.Value();
                }
            }

            auto volume =
                AddVolumetricFogPasses(graph, cache, *shaders_, volumetricFog_, volumeInputs);
            if (!volume) {
                return Result<void>::Failure(volume.Error());
            }

            volumetricFogIntegrated = volume.Value().integrated;
            // 다음 프레임 history(UE QueueTextureExtraction — 시간 재투영 켬일 때만)다. 목록이
            // 자라지 못하면 export한 handle을 retire로 넘길 자리를 먼저 확보한다.
            if (volumetricFogSettings.temporalReprojection) {
                if (auto reserved = retired.TryReserve(retired.Size() + 2); !reserved) {
                    return reserved;
                }

                auto scatteringHandle = graph.ExportTexture(volume.Value().lightScattering);
                if (!scatteringHandle) {
                    return Result<void>::Failure(scatteringHandle.Error());
                }

                VolumetricFogHistoryEntry exported;
                exported.view = view.view.id;
                exported.scattering = scatteringHandle.Value();
                exported.grid = view.volumetricFog.grid;
                exported.zParams = view.volumetricFog.zParams;
                exported.preExposure = view.view.preExposure;
                if (!volume.Value().conservativeDepth.IsNull()) {
                    auto depthHandle = graph.ExportTexture(volume.Value().conservativeDepth);
                    if (!depthHandle) {
                        (void)retired.TryPushBack(exported.scattering);
                        return Result<void>::Failure(depthHandle.Error());
                    }

                    exported.conservativeDepth = depthHandle.Value();
                }

                if (auto pushed = buffers.latestVolumetricFog.TryPushBack(exported); !pushed) {
                    // 위에서 자리를 확보했다.
                    (void)retired.TryPushBack(exported.scattering);
                    if (!exported.conservativeDepth.IsNull()) {
                        (void)retired.TryPushBack(exported.conservativeDepth);
                    }

                    return pushed;
                }
            }
        } else if (drawMaterials && (view.fog || translucentDraws || cloudFogResources ||
                                     heterogeneousVolumesDrawn)) {
            auto empty = AddSkyAtmosphereEmptyVolume(graph);
            if (!empty) {
                return Result<void>::Failure(empty.Error());
            }

            volumetricFogIntegrated = empty.Value();
        }

        // 물 pass(32.13절 RS9d3a — UE RenderSingleLayerWater, 두 경로)다. 카메라가 물 위인 UE
        // 순서다 (44.5f절 VC6j — DeferredShadingRenderer.cpp:3881·:3911–3914): 볼륨 안개·구름 1/2
        // 깊이 원본 뒤, 하늘 대기 pass·광선 축·height fog·구름 합성 앞이라 그것들이 물 깊이를 본다.
        // 물 없는 장면 색·깊이를 복사해 물 셰이더가 scene 공급 칸으로 읽고, 물 pass가 장면
        // 색(Deferred는 GBuffer A·B·C도)과 깊이를 쓴다. MSAA view는 아직 그리지 않는다(후속 — Error
        // 한 번). 물 없는 깊이는 구름 1/2 깊이도 읽는다(UE는 물 앞에서 구름을 추적한다).
        GraphTexture sceneDepthWithoutWater;
        if (drawMaterials && !view.waterBatches.IsEmpty() && viewSamples > 1) {
            if (!waterMsaaReported_) {
                waterMsaaReported_ = true;
                Log::Error(LogRenderer,
                           "SingleLayerWater materials are not drawn in MSAA views yet "
                           "(Renderer 32.13 RS9d3 follow-up, reported once)");
            }
        } else if (drawMaterials && !view.waterBatches.IsEmpty()) {
            graphics::TextureDesc colorCopyDesc;
            colorCopyDesc.width = depthDesc.width;
            colorCopyDesc.height = depthDesc.height;
            colorCopyDesc.format = RendererSceneColorFormat;
            colorCopyDesc.usage = graphics::TextureUsage::RenderTarget;
            auto colorCopy = graph.CreateTexture(colorCopyDesc, "SceneColorWithoutWater");
            if (!colorCopy) {
                return Result<void>::Failure(colorCopy.Error());
            }

            // 깊이는 2-plane 형식이라 CopyTexture가 받지 않는다 — 엔진 CopyDepthToColorPixel로
            // R32Float에 옮긴다(장면 깊이 SRV와 같은 값).
            auto depthCopy = AddDepthToColorCopyPass(
                graph, cache, *shaders_, msaaResolve_, depthAttachment,
                IntVec2(static_cast<int32>(depthDesc.width), static_cast<int32>(depthDesc.height)),
                "SceneDepthWithoutWater");
            if (!depthCopy) {
                return Result<void>::Failure(depthCopy.Error());
            }

            const GraphTexture colorSource = output.sceneColor;
            const GraphTexture colorTarget = colorCopy.Value();
            const GraphTexture depthTarget = depthCopy.Value();
            sceneDepthWithoutWater = depthTarget;
            GraphPassAccesses copyAccesses(graph);
            copyAccesses.Texture(colorSource, graphics::ResourceAccess::CopySource)
                .Texture(colorTarget, graphics::ResourceAccess::CopyDestination);
            if (auto added = graph.AddPass(
                    SingleLayerWaterCopyPassName, GraphPassKind::Copy, GraphPassFlags::None,
                    copyAccesses,
                    [colorSource, colorTarget](GraphPassContext& pass) noexcept {
                        auto color = pass.Commands().CopyTexture(pass.Texture(colorTarget),
                                                                 pass.Texture(colorSource));
                        if (!color) {
                            Log::Error(LogRenderer,
                                       "Renderer could not copy the scene color without water: "
                                       "{Error}",
                                       ErrorCodeName(color.Error()));
                        }
                    });
                !added) {
                return Result<void>::Failure(added.Error());
            }

            GraphPassAccesses waterAccesses(graph);
            auto waterDraws = recordMaterialDraws(
                MeshPass::SingleLayerWater, view.waterBatches.View(), waterAccesses, deferred);
            MeshPassParameters* waterParameters = graph.AllocateParameters<MeshPassParameters>();
            auto waterFailures = graph.Arena().TryNew<PassFailures>();
            if (!waterDraws || waterParameters == nullptr || !waterFailures) {
                return Result<void>::Failure(!waterDraws ? waterDraws.Error()
                                                         : ErrorCode::OutOfMemory);
            }

            *waterParameters = *parameters;
            auto culledDraws =
                drawFromFinalList(waterDraws.Value(), *waterParameters, waterAccesses);
            if (!culledDraws) {
                return Result<void>::Failure(culledDraws.Error());
            }

            GraphTexture waterCloudShadowMaps[VolumetricCloudShadowMaxLights];
            waterParameters->forwardLight.lightData.view = lightGridOutput.lightDataView;
            waterParameters->forwardLight.lightGrid.view = lightGridOutput.gridView;
            waterParameters->forwardLight.shadowAtlas.texture = sampledAtlas;
            waterParameters->forwardLight.virtualShadowPages.view = viewVirtualShadows.pages;
            waterParameters->forwardLight.virtualShadowPool.texture = viewVirtualShadows.pool;
            DeclareVirtualShadowReads(viewVirtualShadows, graphics::ResourceAccess::SrvGraphics,
                                      waterAccesses);
            waterParameters->forwardLight.skyLightCube.texture = sky.cube;
            waterParameters->forwardLight.skyLightCube.sampler =
                SamplerOverride::Of(SkyLightCubeSampler());
            waterParameters->forwardLight.skyIrradiance.texture = sky.irradiance;
            waterParameters->forwardLight.reflectionCubeArray.texture = reflectionArray;
            waterParameters->forwardLight.reflectionCubeArray.sampler =
                SamplerOverride::Of(SkyLightCubeSampler());
            bindSkyValues(*waterParameters, waterAccesses);
            // 물은 화면 AO를 곱하지 않는다(흰 자리 — 반투명과 같다).
            waterParameters->forwardLight.indirectOcclusion.texture = aoWhite;
            // 물·투명은 voxel 확산 GI가 없다(VC7 — 검은 자리).
            waterParameters->forwardLight.indirectIrradiance.texture = irradianceBlack;
            waterAccesses.Texture(irradianceBlack, graphics::ResourceAccess::SrvGraphics);
            waterParameters->forwardLight.subsurfaceProfileAtlas.texture = subsurfaceAtlas;
            waterParameters->forwardLight.lightProfileAtlas.texture = sky.lightProfileAtlas;
            waterParameters->forwardLight.lightProfileAtlas.sampler =
                SamplerOverride::Of(LightProfileAtlasSampler());
            waterParameters->forwardLight.rectLightAtlas.texture = rectLightAtlas;
            waterParameters->forwardLight.rectLightAtlas.sampler =
                SamplerOverride::Of(RectLightAtlasSampler());
            // 물 EnvBRDF 테이블(UE BasePassPixelShader.usf:46)다.
            waterParameters->forwardLight.preintegratedGf.texture = sky.preintegratedGf;
            // 대표 directional 광원의 정점 구름 그림자(44.5d절 VC4b3b — 마커가 꺼져 있으면 VS가
            // 읽지 않는다)다.
            if (auto sampled = sampledCloudShadowMaps(waterCloudShadowMaps); !sampled) {
                return sampled;
            }

            waterParameters->cloudShadowMaps.map0.texture = waterCloudShadowMaps[0];
            waterParameters->cloudShadowMaps.map0.sampler =
                SamplerOverride::Of(VolumetricCloudSampler());
            waterParameters->cloudShadowMaps.map1.texture = waterCloudShadowMaps[1];
            waterParameters->cloudShadowMaps.map1.sampler =
                SamplerOverride::Of(VolumetricCloudSampler());
            waterAccesses.Texture(waterCloudShadowMaps[0], graphics::ResourceAccess::SrvGraphics);
            if (waterCloudShadowMaps[1] != waterCloudShadowMaps[0]) {
                waterAccesses.Texture(waterCloudShadowMaps[1],
                                      graphics::ResourceAccess::SrvGraphics);
            }

            // 물 없는 장면(정수 Load — 색은 RGBA16Float 그대로, 부호화 복사본이 아니다)이다.
            waterParameters->sceneDepth.texture = depthTarget;
            waterParameters->sceneColorCopy.texture = colorTarget;
            waterParameters->sceneColorCopy.sampler = SamplerOverride::Of(SceneColorCopySampler());
            uint32 waterSceneTextures = 0;
            for (const InstanceBatch& batch : view.waterBatches.View()) {
                if (const RenderMaterial* table = renderer_->Materials().Find(batch.material)) {
                    waterSceneTextures |= table->traits.usedSceneTextures;
                }
            }

            if (auto bound = bindCustomDepth(*waterParameters, waterAccesses, waterSceneTextures);
                !bound) {
                return bound;
            }

            GraphColorTarget waterColor;
            waterColor.texture = output.sceneColor;
            waterColor.load = GraphLoadAction::Load;
            waterAccesses.ColorTarget(waterColor);
            if (deferred) {
                for (GraphTexture gbufferTarget :
                     {output.gbufferA, output.gbufferB, output.gbufferC}) {
                    GraphColorTarget target;
                    target.texture = gbufferTarget;
                    target.load = GraphLoadAction::Load;
                    waterAccesses.ColorTarget(target);
                }
            }

            GraphDepthTarget waterDepth;
            waterDepth.texture = depthAttachment;
            waterDepth.depthLoad = GraphLoadAction::Load;
            waterDepth.stencilLoad = GraphLoadAction::Load;
            waterAccesses.DepthTarget(waterDepth)
                .BufferView(instanceDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(skinDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(terrainDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(particleDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(morphDeltasView, graphics::ResourceAccess::SrvGraphics)
                .BufferView(clothVerticesView, graphics::ResourceAccess::SrvGraphics)
                .BufferView(lightGridOutput.lightDataView, graphics::ResourceAccess::SrvGraphics)
                .BufferView(lightGridOutput.gridView, graphics::ResourceAccess::SrvGraphics)
                .Texture(sampledAtlas, graphics::ResourceAccess::SrvGraphics)
                .Texture(sky.cube, graphics::ResourceAccess::SrvGraphics)
                .Texture(sky.irradiance, graphics::ResourceAccess::SrvGraphics)
                .Texture(reflectionArray, graphics::ResourceAccess::SrvGraphics)
                .Texture(aoWhite, graphics::ResourceAccess::SrvGraphics)
                .Texture(subsurfaceAtlas, graphics::ResourceAccess::SrvGraphics)
                .Texture(sky.preintegratedGf, graphics::ResourceAccess::SrvGraphics)
                .Texture(sky.lightProfileAtlas, graphics::ResourceAccess::SrvGraphics)
                .Texture(rectLightAtlas, graphics::ResourceAccess::SrvGraphics)
                .Texture(colorTarget, graphics::ResourceAccess::SrvGraphics)
                .Texture(depthTarget, graphics::ResourceAccess::SrvGraphics);
            MeshPassRecord waterRecord = record;
            waterRecord.parameters = waterParameters;
            waterRecord.draws = culledDraws.Value();
            waterRecord.failures = waterFailures.Value();
            waterRecord.passLabel = "single layer water pass";
            if (auto added = graph.AddPass(SingleLayerWaterPassName, GraphPassKind::Raster,
                                           GraphPassFlags::None, waterAccesses,
                                           [waterRecord](GraphPassContext& pass) noexcept {
                                               ExecuteMeshPass(pass, waterRecord);
                                           });
                !added) {
                return Result<void>::Failure(added.Error());
            }

            // 물이 깊이를 썼다.
            depthReadCopy = GraphTexture{};

            // Deferred 반사 합성(32.13절 RS9d3c — UE RenderSingleLayerWaterReflections, Forward+는
            // 물 pass가 반사를 더했다)이다.
            if (deferred && !waterCompositeOpen_) {
                if (!waterCompositeMissingReported_) {
                    waterCompositeMissingReported_ = true;
                    Log::Error(
                        LogRenderer,
                        "SingleLayerWaterCompositePixel is missing from the engine shader set "
                        "(recook the engine shaders); Deferred water has no reflection "
                        "(reported once)");
                }
            } else if (deferred) {
                DeferredLightingInputs lighting;
                lighting.sceneColor = output.sceneColor;
                lighting.depth = depth.Value();
                lighting.gbufferA = output.gbufferA;
                lighting.gbufferB = output.gbufferB;
                lighting.gbufferC = output.gbufferC;
                lighting.screenAmbientOcclusion = screenAo;
                // 모은 간접광은 물 밑 표면의 것이라 수면에 쓰지 않는다(37.5m절 6).
                lighting.screenIndirectIrradiance =
                    gathersIndirect ? irradianceBlack : viewIrradiance;
                lighting.screenVoxelSpecular = viewSpecular;
                lighting.lightData = lightGridOutput.lightDataView;
                lighting.lightGrid = lightGridOutput.gridView;
                lighting.shadowAtlas = sampledAtlas;
                lighting.virtualShadows = viewVirtualShadows;
                lighting.skyLightCube = sky.cube;
                lighting.skyIrradiance = sky.irradiance;
                lighting.preintegratedGf = sky.preintegratedGf;
                lighting.lightProfileAtlas = sky.lightProfileAtlas;
                lighting.rectLightAtlas = rectLightAtlas;
                lighting.reflectionCubeArray = reflectionArray;
                lighting.subsurfaceProfileAtlas = subsurfaceAtlas;
                lighting.viewRectMin = view.view.viewRectMin;
                lighting.renderSize = view.view.renderSize;
                lighting.bindings = &bindings;
                if (auto added = AddSingleLayerWaterCompositePass(
                        graph, cache, *shaders_, waterComposite_, lighting, depthTarget);
                    !added) {
                    return added;
                }
            }
        }

        // 하늘 대기 pass(28.5절 RS5d2)는 물 뒤다(44.5f절 VC6j — UE RenderLightShaftSkyFogAndCloud가
        // 물 뒤에 하늘을 그린다). 물 픽셀은 깊이가 있어 하늘을 받지 않는다.
        if (skyPassWanted) {
            skyPass.sceneColor = output.sceneColor;
            skyPass.opaqueVirtualShadows = viewVirtualShadows;
            if (auto added = AddSkyAtmospherePass(graph, cache, *shaders_, skyAtmosphere_, skyPass);
                !added) {
                return added;
            }
        }

        // 경로 추적한 그림을 하늘 위에 합치고 깊이를 쓴다(Docs/Design/RayScene 10.8절). 안개와
        // 구름은 그 깊이 앞에 그린다.
        if (view.view.pathTraced && !output.sceneColor.IsNull()) {
            RayDecalPasses hitDecals(*this, scene, view.view);
            const RayHitContext hitContext{*renderScene,     buffers,   *parameters, imported,
                                           importedTextures, viewIndex, &hitDecals};
            RadiaHitSurfaces hitSurfaces(*this, scene, view.view.id,
                                         rayScenes_.FindBinding(scene, view.view.id), hitContext);
            RadiaHitLighting hitLighting;
            hitLighting.surfaces = &hitSurfaces;
            if (auto filled = fillHitLighting(hitLighting); !filled) {
                return filled;
            }

            PathTracingInputs traced;
            traced.bindings = &bindings;
            traced.lighting = &hitLighting;
            traced.skyCube = sky.cube;
            PathTracingCompositeInputs composite;
            composite.aerialPerspective = skyAerialPerspective;
            composite.sceneColor = output.sceneColor;
            composite.sceneDepth = depth.Value();
            composite.depthFormat = depthDesc.format;
            if (auto added =
                    AddPathTracing(sceneFrame, buffers, scene, view, hitContext, traced, composite);
                !added) {
                return added;
            }

            depthReadCopy = GraphTexture{};
        }

        // 광선 축 가림(40.5g절 LS1b — UE RenderLightShaftOcclusion: 조명 뒤, 안개 pass 앞)이다.
        // capture view는 그리지 않는다. 가림이 없으면 안개 pass가 1×1 흰색을 읽는다.
        const bool captureView = view.skyLightCapture || view.reflectionCapture;
        // 광선 축 TAA(40.5h절 LS1c): 직전 결과를 import하고(크기가 같을 때만) 이번 결과를 export해
        // 다음 프레임 history로 둔다.
        const auto addLightShaft = [&](LightShaftInputs& shaft,
                                       bool bloom) noexcept -> Result<GraphTexture> {
            GraphTexture temporalResult;
            // TAA CS는 후처리 사슬 셰이더다. 사슬은 첫 후처리에서 늦게 열리므로 여기서 먼저 연다(첫
            // 프레임도 TAA를 거쳐 다음 프레임 history를 남긴다).
            const bool temporal = view.lightShaftTemporal;
            if (temporal && !post_.ready) {
                if (auto opened = OpenPostChain(*allocator_, *shaders_, cache, post_); !opened) {
                    return Result<GraphTexture>::Failure(opened.Error());
                }
            }

            if (temporal) {
                shaft.temporal = &post_.temporalLightShaft;
                shaft.temporalResult = &temporalResult;
                shaft.clipToPrevClip = view.clipToPrevClip;
                shaft.jitter = Vec2d(static_cast<double>(view.view.temporalJitter.x) *
                                         shaft.parameters.extent.x / view.view.renderSize.x,
                                     static_cast<double>(view.view.temporalJitter.y) *
                                         shaft.parameters.extent.y / view.view.renderSize.y);
                for (const LightShaftHistoryEntry& entry : buffers.previousLightShaft) {
                    if (entry.view == view.view.id && entry.light == shaft.parameters.light &&
                        entry.bloom == bloom && entry.size == shaft.parameters.extent) {
                        auto imported = graph.ImportTexture(entry.handle, "LightShaftHistory");
                        if (!imported) {
                            return Result<GraphTexture>::Failure(imported.Error());
                        }

                        shaft.history = imported.Value();
                        shaft.historySize = entry.size;
                        ++lastFrameLightShaftHistories_;
                        break;
                    }
                }
            }

            auto result = Result<GraphTexture>::Success(GraphTexture{});
            if (bloom) {
                if (auto added =
                        AddLightShaftBloomPasses(graph, cache, *shaders_, lightShafts_, shaft);
                    !added) {
                    return Result<GraphTexture>::Failure(added.Error());
                }
            } else {
                result = AddLightShaftOcclusionPasses(graph, cache, *shaders_, lightShafts_, shaft);
                if (!result) {
                    return result;
                }
            }

            if (temporal && !temporalResult.IsNull()) {
                if (auto reserved = retired.TryReserve(retired.Size() + 1); !reserved) {
                    return Result<GraphTexture>::Failure(reserved.Error());
                }

                auto handle = graph.ExportTexture(temporalResult);
                if (!handle) {
                    return Result<GraphTexture>::Failure(handle.Error());
                }

                const LightShaftHistoryEntry exported{view.view.id, shaft.parameters.light, bloom,
                                                      handle.Value(), shaft.parameters.extent};
                if (auto pushed = buffers.latestLightShaft.TryPushBack(exported); !pushed) {
                    // 위에서 자리를 확보했다.
                    (void)retired.TryPushBack(exported.handle);
                    return Result<GraphTexture>::Failure(pushed.Error());
                }
            }

            return result;
        };
        // 이종 볼륨(47.5b절 HV2 — UE DeferredShadingRenderer.cpp:3667, 조명 뒤·광선 축·안개·구름
        // 앞)이다. 휘도 타깃은 구름 합성 뒤에 섞는다.
        HeterogeneousVolumeOutputs heterogeneousVolumes;
        if (drawMaterials && heterogeneousVolumesDrawn) {
            // Fog 묶음·먼 하늘빛 LUT·적분 볼륨은 위에서 이종 볼륨 view에도 만들었다.
            if (fogBindings == nullptr || skyDistantLight.IsNull() ||
                volumetricFogIntegrated.IsNull()) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            HeterogeneousVolumeInputs volumeInputs;
            volumeInputs.sceneDepth = depth.Value();
            volumeInputs.lightData = lightGridOutput.lightDataView;
            volumeInputs.shadowAtlas = sampledAtlas;
            volumeInputs.virtualShadows = viewVirtualShadows;
            volumeInputs.distantSkyLightLut = skyDistantLight;
            volumeInputs.volumetricFogIntegrated = volumetricFogIntegrated;
            volumeInputs.shadows = heterogeneousVolumeShadows;
            volumeInputs.voxelGrid = &heterogeneousVolumeGrid;
            volumeInputs.indirectPresent = !viewRadiaTranslucency.volume.IsNull();
            volumeInputs.indirectVolume = volumeInputs.indirectPresent
                                              ? viewRadiaTranslucency.volume
                                              : viewTranslucencyVolume;
            volumeInputs.indirectGrid = viewRadiaTranslucency.grid;
            if (HeterogeneousVolumeVelocityStorage(device, view)) {
                volumeInputs.velocity = output.velocity;
            }

            auto drawn =
                AddHeterogeneousVolumePasses(device, handles, graph, cache, importedTextures, view,
                                             *parameters, *fogBindings, volumeInputs);
            if (!drawn) {
                return Result<void>::Failure(drawn.Error());
            }

            heterogeneousVolumes = drawn.Value();
        }

        GraphTexture lightShaftOcclusion;
        if (drawMaterials && view.fogPass) {
            auto occlusion = Result<GraphTexture>::Failure(ErrorCode::NotReady);
            if (view.lightShaftOcclusion.visible && !captureView) {
                LightShaftInputs shaft;
                shaft.parameters = view.lightShaftOcclusion;
                shaft.blurPasses = view.lightShaftBlurPasses;
                shaft.firstPassDistance = view.lightShaftFirstPassDistance;
                shaft.sceneDepth = depth.Value();
                shaft.viewRectMin = view.view.viewRectMin;
                shaft.renderSize = view.view.renderSize;
                shaft.bindings = &bindings;
                occlusion = addLightShaft(shaft, false);
            } else {
                occlusion = CreateLightShaftWhite(graph);
            }

            if (!occlusion) {
                return Result<void>::Failure(occlusion.Error());
            }

            lightShaftOcclusion = occlusion.Value();
        }

        // height fog(28.2절 RS5a — 불투명 조명 뒤, 두 경로)다. 반사 capture view는 안개의 반사
        // capture 표시를 본다(44.5f절 개정 451 — view.fogPass).
        if (drawMaterials && view.fogPass) {
            HeightFogInputs fogInputs;
            fogInputs.sceneColor = output.sceneColor;
            fogInputs.depth = depthAttachment;
            fogInputs.sampleCount = viewSamples;
            fogInputs.viewRectMin = view.view.viewRectMin;
            fogInputs.renderSize = view.view.renderSize;
            fogInputs.bindings = fogBindings;
            fogInputs.distantSkyLightLut = skyDistantLight;
            fogInputs.volumetricFogIntegrated = volumetricFogIntegrated;
            // 지역 안개 볼륨(40.5e절 LFV1 — 볼륨 안개 앞에서 올린 buffer)이다.
            fogInputs.localFogVolumeData = localFogVolumeData;
            fogInputs.localFogVolumeTiles = localFogVolumeTiles;
            fogInputs.localFogVolumeSkyIrradiance = sky.irradiance;
            fogInputs.lightShaftOcclusion = lightShaftOcclusion;
            fogInputs.alphaBlend = HeightFogAlphaBlendFor(view.constants.viewFlags);
            if (auto added = AddHeightFogPass(graph, cache, *shaders_, heightFog_, fogInputs);
                !added) {
                return added;
            }
        }

        // 볼륨 구름(44.5b절 VC2 — UE처럼 물·height fog 뒤, 두 경로 — 44.5f절 VC6j): 1/2 깊이 →
        // 머티리얼 추적 → 합성이다. 반사·sky capture view(44.5f절 VC6c2)와 직교 view(VC6e — UE는
        // 직교에 볼륨 렌더 타깃을 쓰지 않는다)는 직접 배치로 장면 색에 바로 추적한다(1/2
        // 깊이·재구성·합성 없음). MSAA view(VC6g)는 1/2 깊이·추적이 resolve 깊이를 읽고 합성이
        // 표본마다 MSAA 깊이를 읽는다(직접 배치는 MSAA 장면 색에 픽셀 빈도로 그린다). 고품질 공중
        // 원근 view(VC6h1)는 추적이 AP·추적 안 안개를 빼고, 추적 결과 위에 AP pass·(height fog를
        // 그리면) 안개 pass를 그린다 — 그 결과가 재구성·합성의 추적 색이고, 직접 배치는 마지막
        // pass가 장면 색에 섞는다. 옛 쿠킹은 그리지 않고 한 번 알린다.
        if (drawMaterials && view.volumetricCloud) {
            if (!volumetricCloud_.IsOpen()) {
                if (!volumetricCloudMissingReported_) {
                    volumetricCloudMissingReported_ = true;
                    Log::Error(LogRenderer, "The engine shader set has no volumetric cloud "
                                            "shaders (an old cook); volumetric clouds are not "
                                            "drawn");
                }
            } else {
                // 볼륨 렌더 타깃 배치(44.5c절 VC3·44.5g절 VC8e1): 재구성하는 방식(Mode 0·2)은
                // 직전 재구성 결과(같은 방식·크기)의 프레임 번호를 잇고 그것을 history로 읽는다.
                const bool cloudDirect =
                    view.reflectionCapture || view.view.projection == ViewProjection::Orthographic;
                const uint32 cloudMode = VolumetricCloudRenderTargetMode(view.volumetricCloudMode);
                const IntVec2 cloudReconstructSize =
                    VolumetricCloudRenderTargetOf(view.view.viewRectMin, view.view.renderSize,
                                                  cloudMode, 0u,
                                                  view.volumetricCloudSettings.renderTargetScale)
                        .reconstructSize;
                // min/max 깊이 갈래(44.5g절 VC8c — UE ShouldVolumetricCloudTraceWithMinMaxDepth)는
                // 깊이 축소 전에 정한다(추적 pass와 같은 CS 판정). history는 같은 갈래만 잇는다.
                const bool cloudMinMax = VolumetricCloudTraceMinMax(
                    device, view.volumetricCloudMaterial, view.volumetricCloudMode, cloudDirect,
                    view.volumetricCloudSettings.disableCompute);
                const VolumetricCloudHistoryEntry* cloudHistory = nullptr;
                if (VolumetricCloudRenderTargetReconstructs(cloudMode) && !cloudDirect) {
                    for (const VolumetricCloudHistoryEntry& entry :
                         buffers.previousVolumetricCloud) {
                        if (entry.view == view.view.id && entry.mode == cloudMode &&
                            entry.size == cloudReconstructSize && entry.minMax == cloudMinMax) {
                            cloudHistory = &entry;
                            break;
                        }
                    }
                }

                const VolumetricCloudRenderTarget cloudTarget =
                    cloudDirect
                        ? VolumetricCloudDirectTargetOf(view.view.viewRectMin, view.view.renderSize)
                        : VolumetricCloudRenderTargetOf(
                              view.view.viewRectMin, view.view.renderSize, cloudMode,
                              cloudHistory != nullptr ? cloudHistory->frameId : 0u,
                              view.volumetricCloudSettings.renderTargetScale);
                VolumetricCloudReconstructInputs reconstructInputs;
                reconstructInputs.historyValid = cloudHistory != nullptr;
                reconstructInputs.preExposureCorrection =
                    cloudHistory != nullptr && cloudHistory->preExposure > 0.0f
                        ? view.view.preExposure / cloudHistory->preExposure
                        : 1.0f;
                // 반사·capture view는 jitter 없이 첫 표본 0.5 × step이다(UE
                // VolumetricCloud.usf:797–805). 직교 view는 직접 배치라도 파란 잡음이다(44.5f절
                // VC6e).
                reconstructInputs.jitter = !view.reflectionCapture;
                // GBuffer B가 없는 view는 합성이 모든 픽셀을 물 픽셀로 본다(44.5f절 VC6j 개정 515 —
                // UE ForwardShadingEnable).
                reconstructInputs.forwardShading = !deferred || output.gbufferB.IsNull();
                const double cloudHistorySeconds =
                    cloudHistory != nullptr
                        ? static_cast<double>(view.view.time) - cloudHistory->time
                        : 0.0;
                reconstructInputs.clipToPrevClip = VolumetricCloudClipToPrevClip(
                    view.clipToPrevClip, view.view.clipToTranslatedWorldNoJitter,
                    view.view.translatedWorldToClipNoJitter,
                    view.volumetricCloudWindVelocity * cloudHistorySeconds);
                reconstructInputs.clipToTranslatedWorld = view.view.clipToTranslatedWorldNoJitter;
                VolumetricCloudConstants cloudConstants = view.volumetricCloudConstants;
                ApplyVolumetricCloudRenderTarget(cloudConstants, cloudTarget,
                                                 view.volumetricCloudSettings, reconstructInputs);
                // 구름 안개(44.5f절 VC6b): 늦게 적용이면 합성, 아니면 추적 안이다.
                ApplyVolumetricCloudFog(cloudConstants, view.volumetricCloudSettings,
                                        view.heightFog, view.fog, volumetricFogDrawn,
                                        cloudTarget.mode);
                // 고품질 공중 원근(44.5f절 VC6h1 — UE :2765–2770)은 대기를 그리는 주 view만이다.
                const bool cloudHighQuality = VolumetricCloudUsesHighQualityAerialPerspective(
                    view.volumetricCloudSettings, view.skyAtmosphere, view.reflectionCapture);
                if (cloudHighQuality) {
                    ApplyVolumetricCloudHighQualityAerialPerspective(cloudConstants,
                                                                     view.skyAtmosphereMainPass);
                }

                auto cloudBlock = VolumetricCloudConstantBlock(buffers, viewIndex);
                if (!cloudBlock) {
                    return Result<void>::Failure(cloudBlock.Error());
                }

                // 추적이 장면 색에 바로 섞는가(44.5g절 VC8b — CS 섞기 마커)와 추적 CS가 지역 안개
                // 볼륨을 덮는가(VC8d — 주 렌더링 view는 실시간 capture가 아니다)와 Mode 3 holdout
                // 덮개를 누적하는가(VC8e2 — 직접 배치는 덮개가 없다)다.
                const bool cloudAccumulateHoldout =
                    !cloudDirect &&
                    VolumetricCloudAccumulatesHoldout(cloudTarget.mode, view.constants.viewFlags);
                ApplyVolumetricCloudTraceOutput(cloudConstants, cloudDirect && !cloudHighQuality,
                                                VolumetricCloudTraceAppliesLocalFogVolumes(
                                                    !view.localFogVolumes.instances.IsEmpty(),
                                                    view.volumetricCloudSettings.applyFogLate,
                                                    cloudTarget.mode, false),
                                                cloudAccumulateHoldout);
                if (auto set = cloudBlock.Value()->SetStruct(cloudConstants); !set) {
                    return set;
                }

                if (auto committed = cloudBlock.Value()->Commit(device); !committed) {
                    return committed;
                }

                auto cloudBindings = graph.Arena().TryNew<SharedConstantBindings>(bindings);
                if (!cloudBindings) {
                    return Result<void>::Failure(cloudBindings.Error());
                }

                if (fogBlockForClouds == nullptr ||
                    !cloudBindings.Value()->Bind("VolumetricCloud", cloudBlock.Value()) ||
                    !cloudBindings.Value()->Bind("Fog", fogBlockForClouds)) {
                    return Result<void>::Failure(ErrorCode::InvalidArgument);
                }

                GraphTexture cloudDistantLight = skyDistantLight;
                if (cloudDistantLight.IsNull()) {
                    auto black = CreateSkyAtmosphereBlackLut(graph, "SkyDistantLightBlackLut");
                    if (!black) {
                        return Result<void>::Failure(black.Error());
                    }

                    cloudDistantLight = black.Value();
                }

                VolumetricCloudPassInputs cloudInputs;
                cloudInputs.sceneDepth = depth.Value();
                cloudInputs.sceneColor = output.sceneColor;
                cloudInputs.sampleCount = viewSamples;
                if (viewSamples > 1) {
                    cloudInputs.sceneDepthMsaa = depthAttachment;
                }

                cloudInputs.viewRectMin = view.view.viewRectMin;
                cloudInputs.renderSize = view.view.renderSize;
                cloudInputs.halfSize = cloudTarget.reconstructSize;
                cloudInputs.traceSize = cloudTarget.traceSize;
                cloudInputs.renderTargetMode = cloudTarget.mode;
                cloudInputs.bindings = cloudBindings.Value();
                cloudInputs.viewFlags = view.constants.viewFlags;
                // 합성의 물 픽셀 판정(44.5f절 VC6j 개정 515)이 읽는 GBuffer B다.
                if (deferred) {
                    cloudInputs.gbufferB = output.gbufferB;
                }

                // 추적이 읽는 깊이다: Mode 0·1은 1/2 깊이, Mode 2·3과 직접 배치는 장면 깊이(UE
                // SceneDepthZ — 전체 해상도, 44.5g절 VC8e1). 물 view의 Mode 2·3은 물 없는
                // 깊이다(44.5f절 VC6j).
                GraphTexture traceDepth = depth.Value();
                GraphTexture cloudSceneDepthMinMax;
                if (!cloudDirect && cloudTarget.fullResolutionDepth &&
                    !sceneDepthWithoutWater.IsNull()) {
                    traceDepth = sceneDepthWithoutWater;
                } else if (!cloudDirect && !cloudTarget.fullResolutionDepth) {
                    // 물 view는 물 없는 깊이로 1/2 깊이를 만든다(44.5f절 VC6j — UE는 물
                    // 앞에서 추적하고 물 깊이로 합성한다).
                    VolumetricCloudPassInputs halfDepthInputs = cloudInputs;
                    if (!sceneDepthWithoutWater.IsNull()) {
                        halfDepthInputs.sceneDepth = sceneDepthWithoutWater;
                    }

                    if (cloudMinMax) {
                        // min/max 갈래(44.5g절 VC8c)는 1/4 min/max를 읽고 추적 깊이 칸은 장면
                        // 깊이다(UE SceneDepthZ — min/max 진입점은 읽지 않는다).
                        auto minMaxDepth = AddVolumetricCloudDepthMinMaxPasses(
                            graph, cache, *shaders_, volumetricCloud_, halfDepthInputs);
                        if (!minMaxDepth) {
                            return Result<void>::Failure(minMaxDepth.Error());
                        }

                        cloudSceneDepthMinMax = minMaxDepth.Value();
                    } else {
                        auto halfDepth = AddVolumetricCloudDepthDownsamplePass(
                            graph, cache, *shaders_, volumetricCloud_, halfDepthInputs);
                        if (!halfDepth) {
                            return Result<void>::Failure(halfDepth.Error());
                        }

                        traceDepth = halfDepth.Value();
                    }
                }

                // 파란 잡음 시스템 텍스처(RenderBase 11.6절)다. 머티리얼 문맥이 있으면 늘 있다.
                if (systemTextures_.blueNoise.IsNull()) {
                    return Result<void>::Failure(ErrorCode::NotReady);
                }

                auto blueNoise = ImportTextureOnce(device, handles, graph, importedTextures,
                                                   systemTextures_.blueNoise);
                if (!blueNoise) {
                    return Result<void>::Failure(blueNoise.Error());
                }

                VolumetricCloudTraceInputs traceInputs;
                traceInputs.traceSize = cloudTarget.traceSize;
                traceInputs.disableCompute = view.volumetricCloudSettings.disableCompute;
                traceInputs.halfDepth = traceDepth;
                traceInputs.sceneDepthMinMax = cloudSceneDepthMinMax;
                traceInputs.accumulateHoldout = cloudAccumulateHoldout;
                // 빈 공간 건너뛰기(44.5h절 VC7a — UE는 반사 렌더링이 아닌 view만)다.
                traceInputs.emptySpaceSkipping =
                    view.volumetricCloudSettings.emptySpaceSkipping && !view.reflectionCapture;
                // 고품질 공중 원근의 직접 배치 view는 추적 크기(= view 크기) 대상에 추적하고 마지막
                // 구름 위 pass가 장면 색에 섞는다(UE bDisableCloudBlending).
                if (cloudDirect && !cloudHighQuality) {
                    traceInputs.directSceneColor = output.sceneColor;
                    traceInputs.sampleCount = viewSamples;
                    // 장면 색을 Storage로 만들었으면 CS가 섞는다(44.5g절 VC8b).
                    traceInputs.directSceneColorStorage =
                        SceneColorUsageFor(device, view, viewSamples) !=
                        graphics::TextureUsage::RenderTarget;
                }

                traceInputs.distantSkyLightLut = cloudDistantLight;
                traceInputs.skyIrradiance = sky.irradiance;
                traceInputs.blueNoise = blueNoise.Value();
                traceInputs.lightData = lightGridOutput.lightDataView;
                // local 광원 표본(44.5h절 VC7b — UE는 실시간 sky capture만 뺀다, 이 경로가
                // 아니다)이다.
                traceInputs.lightGrid = lightGridOutput.gridView;
                traceInputs.localLights = view.volumetricCloudSettings.localLightsSampling;
                traceInputs.shadowAtlas = sampledAtlas;
                traceInputs.virtualShadows = viewVirtualShadows;
                traceInputs.aerialPerspective = skyAerialPerspective;
                // 대기가 없으면 분리 볼륨 자리도 빈 볼륨이다(셰이더가 읽지 않는다).
                traceInputs.aerialPerspectiveSeparated = skyAerialPerspectiveSeparated.IsNull()
                                                             ? skyAerialPerspective
                                                             : skyAerialPerspectiveSeparated;
                traceInputs.volumetricFogIntegrated = volumetricFogIntegrated;
                // 추적 안 지역 안개 볼륨(44.5g절 VC8d)은 늦은 안개와 같은 view 버퍼다.
                traceInputs.localFogVolumeData = localFogVolumeData;
                traceInputs.localFogVolumeTiles = localFogVolumeTiles;
                // 표본마다 대기 투과율(44.5f절 VC6f)의 장면 투과율 LUT, 대기가 없으면 검정이다.
                traceInputs.transmittanceLut = output.skyTransmittanceLut;
                if (traceInputs.transmittanceLut.IsNull()) {
                    auto black = CreateSkyAtmosphereBlackLut(graph, "SkyTransmittanceBlackLut");
                    if (!black) {
                        return Result<void>::Failure(black.Error());
                    }

                    traceInputs.transmittanceLut = black.Value();
                }

                if (auto sampled = sampledCloudShadowMaps(traceInputs.cloudShadowMaps); !sampled) {
                    return sampled;
                }

                auto traced = AddVolumetricCloudTracePass(
                    device, handles, graph, cache, importedTextures, *parameters,
                    *cloudBindings.Value(), view.volumetricCloudMaterial, traceInputs);
                if (!traced) {
                    return Result<void>::Failure(traced.Error());
                }

                // 추적 결과(고품질 공중 원근 view는 구름 위 pass를 덮은 결과)다.
                VolumetricCloudTraceTargets cloudTraced = traced.Value();
                bool cloudComposed = false;
                if (!cloudTraced.color.IsNull() && cloudHighQuality) {
                    VolumetricCloudHighQualityInputs highQualityInputs;
                    highQualityInputs.cloudColor = cloudTraced.color;
                    highQualityInputs.cloudDepth = cloudTraced.depth;
                    highQualityInputs.traceSize = cloudTarget.traceSize;
                    highQualityInputs.bindings = cloudBindings.Value();
                    // 구름 위 안개(UE RenderFogOnClouds)는 view가 장면 height fog를 그릴 때다.
                    const bool cloudFogOver = view.heightFog && view.fogPass;
                    if (cloudDirect && !cloudFogOver) {
                        highQualityInputs.sceneColor = output.sceneColor;
                        highQualityInputs.sampleCount = viewSamples;
                    }

                    VolumetricCloudAerialPerspectiveResources aerialResources;
                    aerialResources.transmittanceLut = output.skyTransmittanceLut;
                    aerialResources.multiScatteringLut = output.skyMultiScatteringLut;
                    if (auto sampled = sampledCloudShadowMaps(aerialResources.cloudShadowMaps);
                        !sampled) {
                        return sampled;
                    }

                    if (auto sampled = sampledCloudSkyAoMap(aerialResources.cloudSkyAoMap);
                        !sampled) {
                        return sampled;
                    }

                    aerialResources.opaqueLightData = lightGridOutput.lightDataView;
                    aerialResources.opaqueShadowAtlas = sampledAtlas;
                    aerialResources.opaqueVirtualShadows = viewVirtualShadows;
                    auto aerial = AddVolumetricCloudAerialPerspectivePass(
                        graph, cache, *shaders_, volumetricCloud_, highQualityInputs,
                        aerialResources);
                    if (!aerial) {
                        return Result<void>::Failure(aerial.Error());
                    }

                    GraphTexture highQualityColor = aerial.Value();
                    if (cloudFogOver) {
                        highQualityInputs.cloudColor = aerial.Value();
                        if (cloudDirect) {
                            highQualityInputs.sceneColor = output.sceneColor;
                            highQualityInputs.sampleCount = viewSamples;
                        }

                        VolumetricCloudFogResources fogResources;
                        fogResources.distantSkyLightLut = cloudDistantLight;
                        fogResources.volumetricFogIntegrated = volumetricFogIntegrated;
                        auto fogged =
                            AddVolumetricCloudFogPass(graph, cache, *shaders_, volumetricCloud_,
                                                      highQualityInputs, fogResources);
                        if (!fogged) {
                            return Result<void>::Failure(fogged.Error());
                        }

                        highQualityColor = fogged.Value();
                    }

                    // min/max 갈래(44.5g절 VC8c — UE :3069–3112)는 closest 결과에도 같은 추적
                    // 깊이로 AP pass와 (height fog를 그리면) 안개 pass를 한 번 더 그린다(직접 배치
                    // 아님).
                    if (!cloudTraced.secondary.IsNull()) {
                        VolumetricCloudHighQualityInputs secondaryInputs = highQualityInputs;
                        secondaryInputs.cloudColor = cloudTraced.secondary;
                        secondaryInputs.sceneColor = GraphTexture{};
                        secondaryInputs.sampleCount = 1;
                        auto secondaryAerial = AddVolumetricCloudAerialPerspectivePass(
                            graph, cache, *shaders_, volumetricCloud_, secondaryInputs,
                            aerialResources);
                        if (!secondaryAerial) {
                            return Result<void>::Failure(secondaryAerial.Error());
                        }

                        cloudTraced.secondary = secondaryAerial.Value();
                        if (cloudFogOver) {
                            secondaryInputs.cloudColor = secondaryAerial.Value();
                            VolumetricCloudFogResources fogResources;
                            fogResources.distantSkyLightLut = cloudDistantLight;
                            fogResources.volumetricFogIntegrated = volumetricFogIntegrated;
                            auto secondaryFogged =
                                AddVolumetricCloudFogPass(graph, cache, *shaders_, volumetricCloud_,
                                                          secondaryInputs, fogResources);
                            if (!secondaryFogged) {
                                return Result<void>::Failure(secondaryFogged.Error());
                            }

                            cloudTraced.secondary = secondaryFogged.Value();
                        }
                    }

                    // 직접 배치는 장면 색에 섞었다(재구성·합성 없음 — 결과 readback도 없다).
                    cloudComposed = cloudDirect;
                    cloudTraced.color = cloudDirect ? GraphTexture{} : highQualityColor;
                }

                if (!cloudComposed && !cloudTraced.color.IsNull()) {
                    // 늦은 안개(44.5f절 VC6b) 자원은 height fog pass와 같다. 재구성 안개
                    // 판(VC6h3)도 같은 것을 읽는다.
                    VolumetricCloudComposeFogInputs composeFog;
                    composeFog.distantSkyLightLut = cloudDistantLight;
                    composeFog.volumetricFogIntegrated = volumetricFogIntegrated;
                    composeFog.localFogVolumeData = localFogVolumeData;
                    composeFog.localFogVolumeTiles = localFogVolumeTiles;
                    composeFog.localFogVolumeSkyIrradiance = sky.irradiance;
                    VolumetricCloudTraceTargets composeSource = cloudTraced;
                    if (VolumetricCloudRenderTargetReconstructs(cloudTarget.mode)) {
                        // 재구성(44.5c절 VC3 — Mode 0, 44.5g절 VC8e1 — Mode 2): 직전 결과를
                        // import해 이번 추적과 합치고, 결과를 다음 프레임 history로 export한다.
                        VolumetricCloudReconstructSources sources;
                        sources.traceColor = cloudTraced.color;
                        sources.traceDepth = cloudTraced.depth;
                        // min/max 재구성(44.5g절 VC8c)은 closest를 더 읽고 1/2 깊이는 없다.
                        sources.traceSecondary = cloudTraced.secondary;
                        if (cloudTraced.secondary.IsNull() && !cloudTarget.fullResolutionDepth) {
                            sources.halfDepth = traceDepth;
                        }

                        if (cloudHistory != nullptr) {
                            auto historyColor =
                                graph.ImportTexture(cloudHistory->color, "VolumetricCloudHistory");
                            auto historyDepth = graph.ImportTexture(cloudHistory->depth,
                                                                    "VolumetricCloudHistoryDepth");
                            if (!historyColor || !historyDepth) {
                                return Result<void>::Failure(!historyColor ? historyColor.Error()
                                                                           : historyDepth.Error());
                            }

                            sources.historyColor = historyColor.Value();
                            sources.historyDepth = historyDepth.Value();
                            if (cloudHistory->minMax) {
                                auto historySecondary = graph.ImportTexture(
                                    cloudHistory->secondary, "VolumetricCloudHistorySecondary");
                                if (!historySecondary) {
                                    return Result<void>::Failure(historySecondary.Error());
                                }

                                sources.historySecondary = historySecondary.Value();
                            }
                        }

                        // 늦은 안개 ∧ CVar면 반투명용 안개 든 결과도 낸다(44.5f절 VC6h3).
                        const bool fogForTranslucent = VolumetricCloudFogsCloudOnTranslucent(
                            view.volumetricCloudSettings, cloudConstants);
                        auto reconstructed = AddVolumetricCloudReconstructPass(
                            graph, cache, *shaders_, volumetricCloud_, cloudInputs, sources,
                            fogForTranslucent ? &composeFog : nullptr);
                        if (!reconstructed) {
                            return Result<void>::Failure(reconstructed.Error());
                        }

                        composeSource = reconstructed.Value();
                        if (auto reserved = retired.TryReserve(retired.Size() + 3); !reserved) {
                            return reserved;
                        }

                        // min/max 갈래(44.5g절 VC8c)는 closest 색도 history다.
                        const bool exportSecondary = !composeSource.secondary.IsNull();
                        auto exportedColor = graph.ExportTexture(composeSource.color);
                        auto exportedDepth = graph.ExportTexture(composeSource.depth);
                        Result<RenderHandle> exportedSecondary =
                            exportSecondary ? graph.ExportTexture(composeSource.secondary)
                                            : Result<RenderHandle>::Success(RenderHandle());
                        if (!exportedColor || !exportedDepth || !exportedSecondary) {
                            if (exportedColor) {
                                (void)retired.TryPushBack(exportedColor.Value());
                            }

                            if (exportedDepth) {
                                (void)retired.TryPushBack(exportedDepth.Value());
                            }

                            if (exportedSecondary && !exportedSecondary.Value().IsNull()) {
                                (void)retired.TryPushBack(exportedSecondary.Value());
                            }

                            return Result<void>::Failure(!exportedColor ? exportedColor.Error()
                                                         : !exportedDepth
                                                             ? exportedDepth.Error()
                                                             : exportedSecondary.Error());
                        }

                        const VolumetricCloudHistoryEntry exported{view.view.id,
                                                                   exportedColor.Value(),
                                                                   exportedDepth.Value(),
                                                                   cloudTarget.reconstructSize,
                                                                   cloudTarget.frameId,
                                                                   view.view.preExposure,
                                                                   exportedSecondary.Value(),
                                                                   exportSecondary,
                                                                   cloudTarget.mode,
                                                                   view.view.time};
                        if (auto pushed = buffers.latestVolumetricCloud.TryPushBack(exported);
                            !pushed) {
                            // 위에서 자리를 확보했다.
                            (void)retired.TryPushBack(exported.color);
                            (void)retired.TryPushBack(exported.depth);
                            if (exportSecondary) {
                                (void)retired.TryPushBack(exported.secondary);
                            }

                            return Result<void>::Failure(pushed.Error());
                        }
                    }

                    // 반투명 위 구름(44.5f절 VC6h2)은 합성 원본을, 안개 판이면(VC6h3) 안개 든 색을
                    // 읽는다. 합성은 안개 없는 결과에 늦은 안개를 덮는다.
                    cloudOnTranslucent = composeSource;
                    if (!composeSource.fogged.IsNull()) {
                        cloudOnTranslucent.color = composeSource.fogged;
                    }

                    output.volumetricCloudOnTranslucentColor = cloudOnTranslucent.color;
                    if (auto composed = AddVolumetricCloudComposePass(
                            graph, cache, *shaders_, volumetricCloud_, cloudInputs,
                            composeSource.color, composeSource.depth, composeFog,
                            composeSource.secondary);
                        !composed) {
                        return composed;
                    }

                    // holdout 덮개 합성(44.5g절 VC8e2 — Mode 3 누적, 합성 원본이 추적 결과다)이다.
                    // PS 갈래는 덮개를 쓰지 않으므로 알파는 Mode 0·1과 같다(Warning 한 번).
                    if (!cloudTraced.holdout.IsNull()) {
                        if (auto composed = AddVolumetricCloudComposeHoldoutPass(
                                graph, cache, *shaders_, volumetricCloud_, cloudInputs,
                                cloudTraced.holdout, composeSource.depth, composeFog);
                            !composed) {
                            return composed;
                        }
                    } else if (cloudAccumulateHoldout && !volumetricCloudHoldoutReported_) {
                        volumetricCloudHoldoutReported_ = true;
                        Log::Warning(LogRenderer,
                                     "Renderer volumetric cloud Mode 3 alpha holdout coverage "
                                     "needs compute tracing; the clouds hold out only by their "
                                     "transmittance");
                    }

                    output.volumetricCloudColor = cloudTraced.color;
                    output.volumetricCloudDepth = cloudTraced.depth;
                }
            }
        }

        // MSAA 장면 색의 1표본 사본이다. 장면 색은 그대로 두므로 뒤 pass가 이어 그릴 수 있다.
        const auto resolvedSceneColorCopy = [&](const char* name) noexcept -> Result<GraphTexture> {
            graphics::TextureDesc resolvedDesc;
            resolvedDesc.width = depthDesc.width;
            resolvedDesc.height = depthDesc.height;
            resolvedDesc.format = RendererSceneColorFormat;
            resolvedDesc.usage = graphics::TextureUsage::RenderTarget;
            auto resolvedColor = graph.CreateTexture(resolvedDesc, name);
            if (!resolvedColor) {
                return resolvedColor;
            }

            MsaaResolveInputs resolve;
            resolve.sampleCount = viewSamples;
            resolve.viewRectMin = view.view.viewRectMin;
            resolve.renderSize = view.view.renderSize;
            resolve.colorSource = output.sceneColor;
            resolve.colorTarget = resolvedColor.Value();
            resolve.colorFormat = RendererSceneColorFormat;
            resolve.colorClear = RendererSceneColorClear;
            if (auto resolved =
                    AddMsaaResolvePasses(graph, cache, *shaders_, msaaResolve_, resolve);
                !resolved) {
                return Result<GraphTexture>::Failure(resolved.Error());
            }

            return resolvedColor;
        };
        // illuminance 노출의 휘도(51.4.6절 PP1f4 — UE AddCalculateExposureIlluminancePass:
        // 안개·구름 합성 뒤, 이종 볼륨·반투명 앞)다. post 사슬의 histogram이 센다.
        if (illuminanceExposure) {
            Result<GraphTexture> illuminance = Result<GraphTexture>::Failure(ErrorCode::NotReady);
            if (deferred) {
                if (output.gbufferD.IsNull() && gbufferDEmpty.IsNull()) {
                    auto empty = CreateGBufferDEmptyTexture(graph);
                    if (!empty) {
                        return Result<void>::Failure(empty.Error());
                    }

                    gbufferDEmpty = empty.Value();
                }

                ExposureIlluminanceSurface surface;
                surface.emissive = output.exposureIlluminanceEmissive;
                surface.depth = depth.Value();
                surface.gbufferA = output.gbufferA;
                surface.gbufferB = output.gbufferB;
                surface.gbufferC = output.gbufferC;
                surface.gbufferD = output.gbufferD.IsNull() ? gbufferDEmpty : output.gbufferD;
                surface.preintegratedGf = sky.preintegratedGf;
                surface.volume = output.translucencyLightingVolume;
                surface.bindings = &bindings;
                if (surface.volume.ambient[0].IsNull()) {
                    auto black = CreateTranslucencyLightingVolumeBlack(graph);
                    if (!black) {
                        return Result<void>::Failure(black.Error());
                    }

                    surface.volume = black.Value();
                }

                illuminance =
                    AddExposureIlluminancePass(graph, cache, *shaders_, exposureIlluminance_,
                                               illuminanceInputs(output.sceneColor), surface);
            } else {
                // MSAA view는 1표본 장면 색이 아직 없어(반투명 뒤에 resolve한다) 여기 값을 따로
                // resolve한다.
                GraphTexture color = output.sceneColor;
                if (viewSamples > 1) {
                    auto resolvedColor = resolvedSceneColorCopy("ExposureIlluminanceSceneColor");
                    if (!resolvedColor) {
                        return Result<void>::Failure(resolvedColor.Error());
                    }

                    color = resolvedColor.Value();
                }

                illuminance = AddExposureIlluminanceForwardPass(
                    graph, cache, *shaders_, exposureIlluminance_, illuminanceInputs(color));
            }

            if (!illuminance) {
                return Result<void>::Failure(illuminance.Error());
            }

            output.exposureIlluminance = illuminance.Value();
        }

        // 이종 볼륨 합성(47.5b절 HV2 — UE DeferredShadingRenderer.cpp:3956, 안개·구름 합성
        // 뒤·반투명 앞)이다. 반투명 합성이 꺼져 있거나 composition 1이면 반투명·굴절 뒤에
        // 합성한다(47.5e절 HV6c1 — UE GetHeterogeneousVolumesComposition).
        const bool heterogeneousVolumesAfterTranslucency =
            HeterogeneousVolumeCompositeAfterTranslucency(
                renderer_->GetHeterogeneousVolumeSettings());
        if (!heterogeneousVolumes.radiance.IsNull() && !heterogeneousVolumesAfterTranslucency) {
            if (auto composed = AddHeterogeneousVolumeComposePass(
                    graph, cache, output.sceneColor, heterogeneousVolumes, view.view, bindings);
                !composed) {
                return composed;
            }
        }

        // 반투명 scene 공급(28.7절 RS5f — UE AddCopySceneColorPass·SceneTextures): scene을 읽는
        // 투명 머티리얼(정점·픽셀 문맥 Scene)이 있으면 투명 pass가 장면 깊이를 SRV로도 읽고(1표본
        // view는 읽기 전용 attachment와 같은 텍스처 — DepthRead|Srv, MSAA view는 resolve된 깊이),
        // 픽셀 Scene이 있으면 안개·하늘 뒤 장면 색을 한 번 부호화 복사한다(일반·Modulate·분리
        // 반투명이 공유한다). 조건은 Scene 비트라 SceneDepth만 읽는 머티리얼도 복사를 부른다(UE
        // RequiresSceneColorCopy보다 넓다 — 결과는 같다).
        bool translucentSceneReads = false;
        bool translucentSceneColorReads = false;
        // 어떤 투명 머티리얼이 GBuffer id·AO id를 읽는가다(traits usedSceneTextures — 읽지 않으면
        // 대체 자원을 묶어 GBuffer·AO 수명을 늘리지 않는다).
        bool translucentGBufferReads = false;
        bool translucentAoReads = false;
        uint32 translucentSceneTextures = 0;
        if (translucentDraws) {
            for (const InstanceBatch& batch : view.translucentBatches.View()) {
                const RenderMaterial* table = renderer_->Materials().Find(batch.material);
                if (table == nullptr) {
                    continue;
                }

                const bool pixelScene = material::HasFeature(
                    table->traits.pixelFeatures, material::MaterialContextFeature::Scene);
                translucentSceneColorReads = translucentSceneColorReads || pixelScene;
                translucentSceneReads =
                    translucentSceneReads || pixelScene ||
                    material::HasFeature(table->traits.vertexFeatures,
                                         material::MaterialContextFeature::Scene);
                // contact shadow를 켠 반투명(34.2절 RS10f — MATERIAL_CONTACT_SHADOWS)은 장면 깊이와
                // GBuffer A·B(caster 비트)를 추적한다(Forward+ view는 셰이더가 추적하지 않는다).
                translucentSceneReads = translucentSceneReads || table->traits.contactShadows;
                translucentGBufferReads = translucentGBufferReads || table->traits.contactShadows ||
                                          SceneTexturesReadGBuffer(table->traits.usedSceneTextures);
                translucentSceneTextures |= table->traits.usedSceneTextures;
                translucentAoReads = translucentAoReads || SceneTexturesReadAmbientOcclusion(
                                                               table->traits.usedSceneTextures);
                // Forward+ view에는 GBuffer가 없어 GBuffer id가 검정 해독 값이다(28.7.1절 RS5f2a
                // — UE는 forward 플랫폼에서 컴파일 오류). 조용히 그 값이 되지 않게 처음 하나를
                // 알린다.
                if (!deferred && !forwardGBufferReadsReported_ &&
                    SceneTexturesReadGBuffer(table->traits.usedSceneTextures)) {
                    forwardGBufferReadsReported_ = true;
                    Log::Warning(LogRenderer,
                                 "GBuffer scene textures are unavailable in Forward+ views; render "
                                 "material {Index}:{Generation} reads the black GBuffer fallback "
                                 "(reported once)",
                                 batch.material.slot.index, batch.material.slot.generation);
                }
            }
        }

        // 외부 업스케일러가 반투명 앞 장면 색을 읽는가다(50.6절 UP2d — UE FSR plugin PostOpaque
        // 사본 자리, 반투명을 그리는 view만). scene 공급 복사본과 같은 복사 pass를 함께 쓴다. 엔진
        // super resolution은 깜박임 판정이나 가는 물체 판정을 할 때만 읽는다(54.2절 5항·54.6절).
        bool upscalerPreTranslucency = false;
        if (translucentDraws && view.view.temporalAA) {
            const TemporalUpscalerMethod method =
                buffers.temporalUpscalerViews.MethodOf(view.view.id);
            upscalerPreTranslucency =
                method != TemporalUpscalerMethod::Builtin &&
                temporalUpscalerAvailability_.methods[static_cast<uint32>(method)]
                    .needsPreTranslucencyColor &&
                (method != TemporalUpscalerMethod::SuperResolution ||
                 view.view.post.superResolution.flickering ||
                 view.view.post.superResolution.thinGeometry);
        }

        GraphTexture translucentSceneColorCopy{};
        if (translucentSceneColorReads || upscalerPreTranslucency) {
            SceneColorCopyInputs copyInputs;
            copyInputs.sceneColor = output.sceneColor;
            copyInputs.sampleCount = viewSamples;
            copyInputs.bufferSize =
                IntVec2(static_cast<int32>(depthDesc.width), static_cast<int32>(depthDesc.height));
            copyInputs.viewRectMin = view.view.viewRectMin;
            copyInputs.renderSize = view.view.renderSize;
            auto copied =
                AddSceneColorCopyPass(graph, cache, *shaders_, sceneColorCopy_, copyInputs);
            if (!copied) {
                return Result<void>::Failure(copied.Error());
            }

            translucentSceneColorCopy = copied.Value();
            if (translucentSceneColorReads) {
                output.sceneColorCopy = translucentSceneColorCopy;
            }

            if (upscalerPreTranslucency) {
                output.preTranslucencyColor = translucentSceneColorCopy;
            }
        } else if (translucentSceneReads) {
            // SceneDepth만 읽는 정점 Scene 머티리얼 — 색 복사 자리는 검정(읽는 셰이더가 없다).
            if (auto black = sceneColorCopyBlackOf(); !black) {
                return black;
            }

            translucentSceneColorCopy = sceneColorCopyBlack;
        }

        // 분리 반투명 묶음(28.4.2절 RS5c3 — UE r.SeparateTranslucency): 허용이면 투명 batch(뒤 →
        // 앞)를 머티리얼 translucencyPass로 순서를 지키며 Standard·AfterDOF·AfterMotionBlur로
        // 나눈다. capture face view는 허용하지 않는다(UE ShowFlags.PostProcessing). 테이블에 없는
        // 머티리얼은 Standard에 둔다(그리기 기록이 건너뛴다).
        // 엔진 super resolution을 쓰는 view는 설정이 꺼져 있어도 나눈다(54.3절 TS3).
        const TemporalUpscalerMethod viewUpscaler =
            view.view.temporalAA ? buffers.temporalUpscalerViews.MethodOf(view.view.id)
                                 : TemporalUpscalerMethod::Builtin;
        const bool separateAllowed =
            AllowsSeparateTranslucency(view.view.translucencySeparate, viewUpscaler,
                                       view.view.post.superResolution) &&
            !view.skyLightCapture && !view.reflectionCapture;
        Array<InstanceBatch> standardBatches(*allocator_);
        Array<InstanceBatch> afterDofBatches(*allocator_);
        Array<InstanceBatch> afterDofModulateBatches(*allocator_);
        Array<InstanceBatch> afterMotionBlurBatches(*allocator_);
        // 초점 뒤로 충분히 먼 AfterDOF 반투명은 DOF 앞에 그려 함께 흐린다(51.5.9절 PP2d — UE
        // r.Translucency.AutoBeforeDOF).
        const bool drawsDepthOfField = drawMaterials && DrawsDepthOfField(view);
        const float depthOfFieldBoundary = TranslucencyDepthOfFieldBoundary(
            drawsDepthOfField, view.view.post.depthOfField.focalDistance,
            view.view.translucencyAutoBeforeDepthOfField);
        const Vec3d viewForward = ViewForwardOf(view.view);
        if (translucentDraws) {
            for (const InstanceBatch& batch : view.translucentBatches.View()) {
                const RenderMaterial* table = renderer_->Materials().Find(batch.material);
                const TranslucencyBucket bucket =
                    table == nullptr
                        ? TranslucencyBucket::Standard
                        : TranslucencyBucketOf(
                              table->traits.translucencyPass, separateAllowed,
                              static_cast<float>(Dot(batch.cameraToBounds, viewForward)),
                              depthOfFieldBoundary);
                Array<InstanceBatch>& target =
                    bucket == TranslucencyBucket::AfterDepthOfField ? afterDofBatches
                    : bucket == TranslucencyBucket::AfterMotionBlur ? afterMotionBlurBatches
                                                                    : standardBatches;
                if (auto pushed = target.TryPushBack(batch); !pushed) {
                    return Result<void>::Failure(pushed.Error());
                }

                if (bucket == TranslucencyBucket::AfterDepthOfField &&
                    DrawsInTranslucentModulatePass(
                        table->traits.blendMode,
                        MaterialTransmittanceBlend(table->traits, formatDualSource))) {
                    if (auto pushed = afterDofModulateBatches.TryPushBack(batch); !pushed) {
                        return Result<void>::Failure(pushed.Error());
                    }
                }
            }
        }

        // 굴절이 있는 1표본 view는 Standard 반투명을 분리 버퍼에 그린다(28.4.1절 RS5c2 — UE
        // r.Translucency.StandardSeparated): 분리 색(clear (0, 0, 0, 1) — α는 배경 가시도)과,
        // Modulate batch가 있으면 Modulate 투과(clear 흰색 — 둘째 pass, 없으면 흰 1×1). 굴절 적용
        // 합성판이 휜 장면색 위에 합성하므로 반투명 표면은 휘지 않는다.
        const bool distortionDraws = drawMaterials && !view.distortionBatches.IsEmpty();
        const bool separatedTranslucency =
            !standardBatches.IsEmpty() &&
            StandardTranslucencySeparated(view.view.translucencyStandardSeparated, separateAllowed,
                                          distortionDraws, viewSamples);
        // 분리 버퍼 desc다(장면 크기, view 표본 수 — RGBA16Float).
        graphics::TextureDesc separatedDesc;
        separatedDesc.width = depthDesc.width;
        separatedDesc.height = depthDesc.height;
        separatedDesc.format = RendererSceneColorFormat;
        separatedDesc.usage = graphics::TextureUsage::RenderTarget;
        separatedDesc.sampleCount = viewSamples;
        GraphTexture separatedColor{};
        GraphTexture separatedTransmittance{};
        Array<InstanceBatch> modulateBatches(*allocator_);
        if (separatedTranslucency) {
            auto color = graph.CreateTexture(separatedDesc, "TranslucencySeparateColor");
            if (!color) {
                return Result<void>::Failure(color.Error());
            }

            separatedColor = color.Value();
            for (const InstanceBatch& batch : standardBatches.View()) {
                const RenderMaterial* table = renderer_->Materials().Find(batch.material);
                if (table != nullptr &&
                    DrawsInTranslucentModulatePass(
                        table->traits.blendMode,
                        MaterialTransmittanceBlend(table->traits, formatDualSource))) {
                    if (auto pushed = modulateBatches.TryPushBack(batch); !pushed) {
                        return Result<void>::Failure(pushed.Error());
                    }
                }
            }

            if (modulateBatches.IsEmpty()) {
                separatedTransmittance = aoWhite;
            } else {
                // UE는 PF_FloatR11G11B10이지만 투명 파이프라인 형식 하나를 쓰려 장면 색 형식이다.
                auto modulate = graph.CreateTexture(separatedDesc, "TranslucencySeparateModulate");
                if (!modulate) {
                    return Result<void>::Failure(modulate.Error());
                }

                separatedTransmittance = modulate.Value();
            }
        }

        // 투명(28.3절 RS5b — 안개 뒤, 두 경로, 뒤 → 앞 직접 draw)이다. 분리면 대상이 분리 색이고,
        // Modulate batch는 같은 블렌드로 투과에 한 번 더 그린다(UE
        // TPT_TranslucencyStandardModulate).
        // 투명 pass가 읽는 반투명 조명 볼륨(52.12절 TLV6a — 처음 투명 pass에서 정한다)이다.
        TranslucencyLightingVolumeTextures translucentVolumeLighting;
        // responsive AA(53.8절 FU8)는 내장 TAA를 쓰는 1표본 view의 Standard·AfterDOF pass만 쓴다.
        const bool responsiveView =
            view.view.temporalAA && viewSamples == 1 &&
            buffers.temporalUpscalerViews.MethodOf(view.view.id) == TemporalUpscalerMethod::Builtin;
        const auto writesResponsive = [&](Span<const InstanceBatch> batches) noexcept {
            for (const InstanceBatch& batch : batches) {
                if (responsiveView && usesResponsiveAA(batch.material)) {
                    return true;
                }
            }

            return false;
        };
        const auto addTranslucentPass =
            [&](TraceScopeName& passName, Span<const InstanceBatch> batches,
                const GraphColorTarget& translucentColor, const char* passLabel,
                TranslucentBlendPass blendPass, bool depthTest = true,
                bool responsive = false) noexcept -> Result<void> {
            GraphPassAccesses translucentAccesses(graph);
            translucentResponsivePass = responsive;
            translucentVolumeView = deferred;
            translucentVolumeDrawn = false;
            auto drawsOf = recordMaterialDraws(MeshPass::Translucent, batches, translucentAccesses,
                                               false, {}, !depthTest, blendPass);
            translucentVolumeView = false;
            translucentResponsivePass = false;
            MeshPassParameters* translucentParameters =
                graph.AllocateParameters<MeshPassParameters>();
            auto translucentFailures = graph.Arena().TryNew<PassFailures>();
            if (!drawsOf || translucentParameters == nullptr || !translucentFailures) {
                return Result<void>::Failure(!drawsOf ? drawsOf.Error() : ErrorCode::OutOfMemory);
            }

            *translucentParameters = *parameters;
            auto culledDraws =
                drawFromFinalList(drawsOf.Value(), *translucentParameters, translucentAccesses);
            if (!culledDraws) {
                return Result<void>::Failure(culledDraws.Error());
            }

            translucentParameters->forwardLight.lightData.view = lightGridOutput.lightDataView;
            translucentParameters->forwardLight.lightGrid.view = lightGridOutput.gridView;
            translucentParameters->forwardLight.shadowAtlas.texture = sampledAtlas;
            translucentParameters->forwardLight.virtualShadowPages.view = viewVirtualShadows.pages;
            translucentParameters->forwardLight.virtualShadowPool.texture = viewVirtualShadows.pool;
            DeclareVirtualShadowReads(viewVirtualShadows, graphics::ResourceAccess::SrvGraphics,
                                      translucentAccesses);
            translucentParameters->forwardLight.skyLightCube.texture = sky.cube;
            translucentParameters->forwardLight.skyLightCube.sampler =
                SamplerOverride::Of(SkyLightCubeSampler());
            translucentParameters->forwardLight.skyIrradiance.texture = sky.irradiance;
            translucentParameters->forwardLight.reflectionCubeArray.texture = reflectionArray;
            translucentParameters->forwardLight.reflectionCubeArray.sampler =
                SamplerOverride::Of(SkyLightCubeSampler());
            // 투명은 화면 AO를 곱하지 않는다(30.4절 RS7c2 — 흰 자리).
            translucentParameters->forwardLight.indirectOcclusion.texture = aoWhite;
            // 반투명 GI 볼륨(36.4e절 VC7a — 없으면 검은 1×1)을 irradiance 칸으로 읽는다.
            // Radia의 간접광 볼륨(37.5p절)이 있으면 그것과 그 배치다.
            const GraphTexture translucentIndirect = viewRadiaTranslucency.lighting.IsNull()
                                                         ? viewTranslucencyVolume
                                                         : viewRadiaTranslucency.lighting;
            translucentParameters->forwardLight.indirectIrradiance.texture = translucentIndirect;
            translucentParameters->forwardLight.indirectIrradiance.sampler =
                post_pass::BilinearSampler(graphics::AddressMode::Clamp);
            translucentParameters->forwardLight.radiaTranslucency.view = viewRadiaTranslucency.grid;
            translucentParameters->forwardLight.radiaWorldProbeTable.view =
                viewRadiaTranslucency.probeTable;
            translucentParameters->forwardLight.radiaWorldProbeCells.view =
                viewRadiaTranslucency.probeCells;
            translucentAccesses.Texture(translucentIndirect, graphics::ResourceAccess::SrvGraphics)
                .BufferView(viewRadiaTranslucency.grid, graphics::ResourceAccess::SrvGraphics)
                .BufferView(viewRadiaTranslucency.probeTable, graphics::ResourceAccess::SrvGraphics)
                .BufferView(viewRadiaTranslucency.probeCells,
                            graphics::ResourceAccess::SrvGraphics);
            translucentParameters->forwardLight.subsurfaceProfileAtlas.texture = subsurfaceAtlas;
            translucentParameters->forwardLight.toonProfileAtlas.texture = toonProfileAtlas;
            translucentParameters->forwardLight.lightProfileAtlas.texture = sky.lightProfileAtlas;
            translucentParameters->forwardLight.lightProfileAtlas.sampler =
                SamplerOverride::Of(LightProfileAtlasSampler());
            translucentParameters->forwardLight.rectLightAtlas.texture = rectLightAtlas;
            translucentParameters->forwardLight.rectLightAtlas.sampler =
                SamplerOverride::Of(RectLightAtlasSampler());
            bindSkyValues(*translucentParameters, translucentAccesses);
            translucentParameters->volumetricFogIntegrated.texture = volumetricFogIntegrated;
            translucentAccesses.Texture(volumetricFogIntegrated,
                                        graphics::ResourceAccess::SrvGraphics);
            // 반투명 조명 볼륨(52.12절 TLV6a — Deferred view의 최종 볼륨, 없으면 검정 1³)과 위치
            // offset 파란 잡음(RenderBase 11.6절)이다. 볼륨 조명 셰이더를 고른 그리기가 있는 pass만
            // 묶는다(Forward+ view는 묶지 않는다).
            if (deferred && translucentVolumeDrawn) {
                if (systemTextures_.blueNoise.IsNull()) {
                    return Result<void>::Failure(ErrorCode::NotReady);
                }

                auto blueNoise = ImportTextureOnce(device, handles, graph, importedTextures,
                                                   systemTextures_.blueNoise);
                if (!blueNoise) {
                    return Result<void>::Failure(blueNoise.Error());
                }

                translucentParameters->systemTextures.blueNoise.texture = blueNoise.Value();
                translucentAccesses.Texture(blueNoise.Value(),
                                            graphics::ResourceAccess::SrvGraphics);
                if (translucentVolumeLighting.ambient[0].IsNull()) {
                    if (!output.translucencyLightingVolume.ambient[0].IsNull()) {
                        translucentVolumeLighting = output.translucencyLightingVolume;
                    } else {
                        auto black = CreateTranslucencyLightingVolumeBlack(graph);
                        if (!black) {
                            return Result<void>::Failure(black.Error());
                        }

                        translucentVolumeLighting = black.Value();
                    }
                }

                // 물체별 반투명 그림자 atlas(52.12절 TLV6c3 — self-shadow)다.
                if (auto used = useTranslucentShadowAtlas(translucentAccesses,
                                                          translucentParameters->translucentShadow);
                    !used) {
                    return used;
                }

                FillTranslucencyLightingVolumeResources(
                    translucentVolumeLighting, translucentParameters->translucencyLightingVolume);
                for (uint32 cascade = 0; cascade < TranslucencyLightingVolumeCascadeCount;
                     ++cascade) {
                    translucentAccesses
                        .Texture(translucentVolumeLighting.ambient[cascade],
                                 graphics::ResourceAccess::SrvGraphics)
                        .Texture(translucentVolumeLighting.directional[cascade],
                                 graphics::ResourceAccess::SrvGraphics);
                }
            }

            // 대표 directional 광원의 정점 구름 그림자(44.5d절 VC4b3b — 마커가 꺼져 있으면 VS가
            // 읽지 않는다)다.
            GraphTexture translucentCloudShadowMaps[VolumetricCloudShadowMaxLights];
            if (auto sampled = sampledCloudShadowMaps(translucentCloudShadowMaps); !sampled) {
                return sampled;
            }

            translucentParameters->cloudShadowMaps.map0.texture = translucentCloudShadowMaps[0];
            translucentParameters->cloudShadowMaps.map0.sampler =
                SamplerOverride::Of(VolumetricCloudSampler());
            translucentParameters->cloudShadowMaps.map1.texture = translucentCloudShadowMaps[1];
            translucentParameters->cloudShadowMaps.map1.sampler =
                SamplerOverride::Of(VolumetricCloudSampler());
            // 이종 볼륨 그림자 맵(47.5e절 HV6a·HV6b — 그림자 pass를 거치지 않은 view는 빈
            // 자원)이다.
            if (heterogeneousVolumeShadows.maps.IsNull()) {
                auto empty = CreateHeterogeneousVolumeShadowMapEmpty(graph);
                if (!empty) {
                    return Result<void>::Failure(empty.Error());
                }

                heterogeneousVolumeShadows.maps = empty.Value();
            }

            if (heterogeneousVolumeShadows.avsm.IsNull()) {
                auto empty = CreateHeterogeneousVolumeShadowAvsmEmpty(graph);
                if (!empty) {
                    return Result<void>::Failure(empty.Error());
                }

                heterogeneousVolumeShadows.avsm = empty.Value();
            }

            translucentParameters->heterogeneousVolumeShadowMaps.texture =
                heterogeneousVolumeShadows.maps;
            translucentParameters->heterogeneousVolumeShadowMaps.sampler =
                SamplerOverride::Of(HeterogeneousVolumeShadowMapSampler());
            translucentParameters->heterogeneousVolumeShadowAvsm.view =
                heterogeneousVolumeShadows.avsm;
            translucentAccesses
                .Texture(heterogeneousVolumeShadows.maps, graphics::ResourceAccess::SrvGraphics)
                .BufferView(heterogeneousVolumeShadows.avsm, graphics::ResourceAccess::SrvGraphics);
            // 반투명 위 이종 볼륨 휘도(47.5e절 HV6c1 — 그리지 않은 view는 1×1 검정, Fog 칸이 0이라
            // 읽지 않는다)다.
            GraphTexture heterogeneousVolumeRadiance = heterogeneousVolumes.radiance;
            if (heterogeneousVolumeRadiance.IsNull()) {
                if (auto black = sceneColorCopyBlackOf(); !black) {
                    return black;
                }

                heterogeneousVolumeRadiance = sceneColorCopyBlack;
            }

            translucentParameters->heterogeneousVolumeOnTranslucentRadiance.texture =
                heterogeneousVolumeRadiance;
            translucentParameters->heterogeneousVolumeOnTranslucentRadiance.sampler =
                SamplerOverride::Of(HeterogeneousVolumeShadowMapSampler());
            translucentAccesses.Texture(heterogeneousVolumeRadiance,
                                        graphics::ResourceAccess::SrvGraphics);
            translucentAccesses.Texture(translucentCloudShadowMaps[0],
                                        graphics::ResourceAccess::SrvGraphics);
            if (translucentCloudShadowMaps[1] != translucentCloudShadowMaps[0]) {
                translucentAccesses.Texture(translucentCloudShadowMaps[1],
                                            graphics::ResourceAccess::SrvGraphics);
            }

            // 반투명 위 구름(44.5f절 VC6h2)의 구름 버퍼다. 그리지 못한 view는 구름 없는 dummy다.
            if (cloudOnTranslucent.color.IsNull() || cloudOnTranslucent.depth.IsNull()) {
                if (auto dummy = cloudOnTranslucentDummyOf(); !dummy) {
                    return dummy;
                }

                cloudOnTranslucent = cloudOnTranslucentDummy;
            }

            translucentParameters->cloudOnTranslucentColor.texture = cloudOnTranslucent.color;
            translucentParameters->cloudOnTranslucentColor.sampler =
                SamplerOverride::Of(VolumetricCloudSampler());
            translucentParameters->cloudOnTranslucentDepth.texture = cloudOnTranslucent.depth;
            translucentParameters->cloudOnTranslucentDepth.sampler =
                SamplerOverride::Of(VolumetricCloudSampler());
            translucentAccesses
                .Texture(cloudOnTranslucent.color, graphics::ResourceAccess::SrvGraphics)
                .Texture(cloudOnTranslucent.depth, graphics::ResourceAccess::SrvGraphics);
            // AfterMotionBlur는 depth target을 묶지 않는다(28.4.2절 — 깊이 시험 없음).
            if (depthTest) {
                GraphDepthTarget translucentDepth;
                translucentDepth.texture = depthAttachment;
                translucentDepth.depthLoad = GraphLoadAction::Load;
                translucentDepth.stencilLoad = GraphLoadAction::Load;
                // 스텐실을 쓰는 pass는 쓰기로 묶는다. 깊이 쓰기는 파이프라인이 끈다(FUD15).
                translucentDepth.readOnly = !responsive;
                translucentAccesses.DepthTarget(translucentDepth);
                responsiveStencilWritten = responsiveStencilWritten || responsive;
            }

            translucentAccesses.ColorTarget(translucentColor)
                .BufferView(instanceDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(skinDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(terrainDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(particleDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(morphDeltasView, graphics::ResourceAccess::SrvGraphics)
                .BufferView(clothVerticesView, graphics::ResourceAccess::SrvGraphics)
                .BufferView(lightGridOutput.lightDataView, graphics::ResourceAccess::SrvGraphics)
                .BufferView(lightGridOutput.gridView, graphics::ResourceAccess::SrvGraphics)
                .Texture(sampledAtlas, graphics::ResourceAccess::SrvGraphics)
                .Texture(sky.lightProfileAtlas, graphics::ResourceAccess::SrvGraphics)
                .Texture(rectLightAtlas, graphics::ResourceAccess::SrvGraphics)
                .Texture(sky.cube, graphics::ResourceAccess::SrvGraphics)
                .Texture(sky.irradiance, graphics::ResourceAccess::SrvGraphics)
                .Texture(reflectionArray, graphics::ResourceAccess::SrvGraphics)
                .Texture(aoWhite, graphics::ResourceAccess::SrvGraphics)
                .Texture(subsurfaceAtlas, graphics::ResourceAccess::SrvGraphics)
                .Texture(toonProfileAtlas, graphics::ResourceAccess::SrvGraphics);
            // scene 공급(28.7절 RS5f)이다: 장면 깊이(1표본)와 부호화 색 복사본(bilinear clamp).
            if (translucentSceneReads) {
                GraphTexture readDepth{};
                if (auto readable = readableDepth(depthTest ? depthAttachment : GraphTexture{},
                                                  readDepth, responsive);
                    !readable) {
                    return readable;
                }

                translucentParameters->sceneDepth.texture = readDepth;
                translucentParameters->sceneColorCopy.texture = translucentSceneColorCopy;
                translucentParameters->sceneColorCopy.sampler =
                    SamplerOverride::Of(SceneColorCopySampler());
                translucentAccesses.Texture(readDepth, graphics::ResourceAccess::SrvGraphics)
                    .Texture(translucentSceneColorCopy, graphics::ResourceAccess::SrvGraphics);
                if (auto bound = bindSceneTextures(*translucentParameters, translucentAccesses,
                                                   translucentGBufferReads, translucentAoReads,
                                                   translucentSceneTextures);
                    !bound) {
                    return bound;
                }
            }

            MeshPassRecord translucentRecord = record;
            translucentRecord.bindings = *fogBindings;
            translucentRecord.parameters = translucentParameters;
            translucentRecord.draws = culledDraws.Value();
            translucentRecord.failures = translucentFailures.Value();
            translucentRecord.passLabel = passLabel;
            if (auto added = graph.AddPass(passName, GraphPassKind::Raster, GraphPassFlags::None,
                                           translucentAccesses,
                                           [translucentRecord](GraphPassContext& pass) noexcept {
                                               ExecuteMeshPass(pass, translucentRecord);
                                           });
                !added) {
                return Result<void>::Failure(added.Error());
            }

            return Result<void>::Success();
        };
        // 반투명 holdout 누적(46.7절 HO4 — UE TPT_TranslucencyHoldout, BeforeDOF 합성)이다.
        // primitive alpha holdout view는 첫 반투명 pass 앞에서 장면 색 a(배경 가시도)를 누적 대상에
        // 옮긴다.
        GraphTexture translucentHoldout{};
        if (translucentDraws && (view.constants.viewFlags & ViewFlagPrimitiveAlphaHoldout) != 0) {
            auto created = graph.CreateTexture(separatedDesc, "TranslucencyHoldout");
            if (!created) {
                return Result<void>::Failure(created.Error());
            }

            translucentHoldout = created.Value();
            const TranslucentHoldoutPassInputs init{output.sceneColor, translucentHoldout,
                                                    viewSamples, view.view.viewRectMin,
                                                    view.view.renderSize};
            if (auto added = AddTranslucentHoldoutInitPass(graph, cache, *shaders_,
                                                           translucentHoldout_, init);
                !added) {
                return added;
            }
        }

        if (!standardBatches.IsEmpty()) {
            GraphColorTarget translucentColor;
            if (separatedTranslucency) {
                translucentColor.texture = separatedColor;
                translucentColor.load = GraphLoadAction::Clear;
                translucentColor.clear = SeparatedTranslucencyColorClear;
            } else {
                translucentColor.texture = output.sceneColor;
                translucentColor.load = GraphLoadAction::Load;
            }

            if (auto added = addTranslucentPass(TranslucentPassName, standardBatches.View(),
                                                translucentColor, "translucent pass",
                                                TranslucentBlendPass::Standard, true,
                                                writesResponsive(standardBatches.View()));
                !added) {
                return added;
            }

            if (separatedTranslucency && !modulateBatches.IsEmpty()) {
                GraphColorTarget transmittanceTarget;
                transmittanceTarget.texture = separatedTransmittance;
                transmittanceTarget.load = GraphLoadAction::Clear;
                transmittanceTarget.clear = SeparatedTranslucencyTransmittanceClear;
                if (auto added = addTranslucentPass(
                        TranslucentModulatePassName, modulateBatches.View(), transmittanceTarget,
                        "translucent modulate pass", TranslucentBlendPass::Modulate);
                    !added) {
                    return added;
                }
            }
        }

        // AfterDOF 분리 반투명(28.4.2절 RS5c3 — UE TPT_TranslucencyAfterDOF·AfterDOFModulate):
        // 분리 색(clear (0, 0, 0, 1))과 Modulate batch가 있으면 투과(clear 흰색)에 그린다.
        GraphTexture afterDofColor{};
        GraphTexture afterDofTransmittance{};
        if (!afterDofBatches.IsEmpty()) {
            auto color = graph.CreateTexture(separatedDesc, "TranslucencyAfterDOFColor");
            if (!color) {
                return Result<void>::Failure(color.Error());
            }

            afterDofColor = color.Value();
            GraphColorTarget colorTarget;
            colorTarget.texture = afterDofColor;
            colorTarget.load = GraphLoadAction::Clear;
            colorTarget.clear = SeparatedTranslucencyColorClear;
            if (auto added = addTranslucentPass(TranslucentAfterDofPassName, afterDofBatches.View(),
                                                colorTarget, "translucent after DOF pass",
                                                TranslucentBlendPass::Separated, true,
                                                writesResponsive(afterDofBatches.View()));
                !added) {
                return added;
            }

            if (!afterDofModulateBatches.IsEmpty()) {
                auto modulate = graph.CreateTexture(separatedDesc, "TranslucencyAfterDOFModulate");
                if (!modulate) {
                    return Result<void>::Failure(modulate.Error());
                }

                afterDofTransmittance = modulate.Value();
                GraphColorTarget transmittanceTarget;
                transmittanceTarget.texture = afterDofTransmittance;
                transmittanceTarget.load = GraphLoadAction::Clear;
                transmittanceTarget.clear = SeparatedTranslucencyTransmittanceClear;
                if (auto added = addTranslucentPass(
                        TranslucentAfterDofModulatePassName, afterDofModulateBatches.View(),
                        transmittanceTarget, "translucent after DOF modulate pass",
                        TranslucentBlendPass::Modulate);
                    !added) {
                    return added;
                }
            }

            output.translucencyAfterDofColor = afterDofColor;
            output.translucencyAfterDofModulate = afterDofTransmittance;
        }

        // AfterMotionBlur 분리 반투명(UE TPT_TranslucencyAfterMotionBlur): depth target 없이 깊이
        // 시험을 끄고 그린다(UE "No depth test on post-motionblur translucency"). modulate pass는
        // 없다(UE와 같다).
        GraphTexture afterMotionBlurColor{};
        if (!afterMotionBlurBatches.IsEmpty()) {
            auto color = graph.CreateTexture(separatedDesc, "TranslucencyAfterMotionBlurColor");
            if (!color) {
                return Result<void>::Failure(color.Error());
            }

            afterMotionBlurColor = color.Value();
            GraphColorTarget colorTarget;
            colorTarget.texture = afterMotionBlurColor;
            colorTarget.load = GraphLoadAction::Clear;
            colorTarget.clear = SeparatedTranslucencyColorClear;
            if (auto added = addTranslucentPass(
                    TranslucentAfterMotionBlurPassName, afterMotionBlurBatches.View(), colorTarget,
                    "translucent after motion blur pass", TranslucentBlendPass::Separated, false);
                !added) {
                return added;
            }

            output.translucencyAfterMotionBlurColor = afterMotionBlurColor;
        }

        // 반투명 holdout 누적 pass와 합성(46.7절 HO4)이다: view 반투명 batch 전부(뒤 → 앞, 분리
        // 묶음 전 순서)를 깊이 시험과 누적 블렌드로 그리고, 장면 색 alpha만 saturate(누적 r)로
        // 덮는다.
        if (!translucentHoldout.IsNull()) {
            GraphColorTarget holdoutTarget;
            holdoutTarget.texture = translucentHoldout;
            holdoutTarget.load = GraphLoadAction::Load;
            if (auto added = addTranslucentPass(
                    TranslucentHoldoutPassName, view.translucentBatches.View(), holdoutTarget,
                    "translucent holdout pass", TranslucentBlendPass::Holdout);
                !added) {
                return added;
            }

            const TranslucentHoldoutPassInputs compose{translucentHoldout, output.sceneColor,
                                                       viewSamples, view.view.viewRectMin,
                                                       view.view.renderSize};
            if (auto added = AddTranslucentHoldoutComposePass(graph, cache, *shaders_,
                                                              translucentHoldout_, compose);
                !added) {
                return added;
            }
        }

        // 거친 굴절의 배경(53.10절 FU10)이다: 반투명 뒤 장면 색에 TAA를 걸고 밉마다 흐린다. TAA는
        // view의 안티에일리어싱 방식과 상관없이 이어지는 view에서 돈다(UE
        // AddTemporalAAPass(RefractionBlur)).
        const auto addRoughRefractionBackground =
            [&](RoughRefractionApplyInputs& rough) noexcept -> Result<void> {
            const RoughRefractionSettings& settings = view.roughRefraction;
            const IntVec2 textureSize(static_cast<int32>(depthDesc.width),
                                      static_cast<int32>(depthDesc.height));
            RoughRefractionBackgroundInputs background;
            background.color = output.sceneColor;
            background.colorRectMin = view.view.viewRectMin;
            background.depth = output.depth;
            background.depthRectMin = view.view.viewRectMin;
            background.renderSize = view.view.renderSize;
            background.clipToView = view.view.clipToView;
            background.maxLuminance = settings.maxLuminance;
            if (viewSamples > 1) {
                auto resolvedColor = resolvedSceneColorCopy("RefractionSceneColor");
                if (!resolvedColor) {
                    return Result<void>::Failure(resolvedColor.Error());
                }

                background.color = resolvedColor.Value();
            }

            if (settings.temporalAntiAliasing && !captureView) {
                if (!post_.ready) {
                    if (auto opened = OpenPostChain(*allocator_, *shaders_, cache, post_);
                        !opened) {
                        return opened;
                    }
                }

                UpscaleInputs temporal;
                temporal.color = background.color;
                temporal.colorRectMin = view.view.viewRectMin;
                temporal.colorExtent = textureSize;
                temporal.renderSize = view.view.renderSize;
                temporal.outputSize = view.view.renderSize;
                temporal.depth = output.depth;
                temporal.motion = output.velocity;
                temporal.preExposure = view.view.preExposure;
                temporal.clipToPrevClip = view.clipToPrevClip;
                temporal.jitter = view.view.temporalJitter;
                temporal.resetHistory = view.historyReset;
                temporal.frameIndex = view.view.frameIndex;
                for (const ExposureEntry& entry : buffers.temporalExposure) {
                    if (!(entry.view == view.view.id) || !importedExposure.IsNull()) {
                        continue;
                    }

                    auto exposure = graph.ImportTexture(entry.handle, "RefractionExposure");
                    if (!exposure) {
                        return Result<void>::Failure(exposure.Error());
                    }

                    importedExposure = exposure.Value();
                    importedExposureHandle = entry.handle;
                }

                temporal.exposure = importedExposure;
                for (const RoughRefractionHistoryEntry& entry : buffers.previousRoughRefraction) {
                    if (entry.view == view.view.id) {
                        auto history = graph.ImportTexture(entry.handle, "RefractionHistory");
                        if (!history) {
                            return Result<void>::Failure(history.Error());
                        }

                        temporal.history = history.Value();
                        temporal.historySize = entry.size;
                        temporal.historyPreExposure = entry.preExposure;
                        ++lastFrameRoughRefractionHistories_;
                        break;
                    }
                }

                auto filtered =
                    TemporalUpscaler(post_.temporalMain, false).AddPasses(graph, cache, temporal);
                if (!filtered) {
                    return Result<void>::Failure(filtered.Error());
                }

                if (auto reserved = retired.TryReserve(retired.Size() + 1); !reserved) {
                    return reserved;
                }

                auto handle = graph.ExportTexture(filtered.Value());
                if (!handle) {
                    return Result<void>::Failure(handle.Error());
                }

                const RoughRefractionHistoryEntry exported{
                    view.view.id, handle.Value(), view.view.renderSize, view.view.preExposure};
                if (auto pushed = buffers.latestRoughRefraction.TryPushBack(exported); !pushed) {
                    // 위에서 자리를 확보했다.
                    (void)retired.TryPushBack(exported.handle);
                    return pushed;
                }

                background.color = filtered.Value();
                background.colorRectMin = IntVec2(0, 0);
            }

            rough.maxMip = static_cast<float>(RoughRefractionMaxMip(
                static_cast<double>(settings.maxScreenPercent), view.view.renderSize.x));
            rough.dithering = settings.dithering;
            background.mipCount =
                RoughRefractionMipCount(static_cast<double>(rough.maxMip), view.view.renderSize);
            auto made = AddRoughRefractionBackgroundPasses(graph, device, cache, *shaders_,
                                                           roughRefraction_, background);
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            // 파란 잡음 시스템 텍스처(RenderBase 11.6절)다. 머티리얼 문맥이 있으면 늘 있다.
            if (systemTextures_.blueNoise.IsNull()) {
                return Result<void>::Failure(ErrorCode::NotReady);
            }

            auto blueNoise = ImportTextureOnce(device, handles, graph, importedTextures,
                                               systemTextures_.blueNoise);
            if (!blueNoise) {
                return Result<void>::Failure(blueNoise.Error());
            }

            rough.background = made.Value();
            rough.blueNoise = blueNoise.Value();
            ++lastFrameRoughRefractionViews_;
            return Result<void>::Success();
        };

        // 굴절(28.4절 RS5c — 투명 뒤, 두 경로): 누적 pass가 offset을 모으고 적용 pass가
        // SceneColor를 다시 쓴다(분리 반투명이면 합성판 — 28.4.1절).
        if (distortionDraws) {
            graphics::TextureDesc distortionDesc;
            distortionDesc.width = depthDesc.width;
            distortionDesc.height = depthDesc.height;
            distortionDesc.format = RendererDistortionFormat;
            distortionDesc.usage = graphics::TextureUsage::RenderTarget;
            distortionDesc.sampleCount = viewSamples;
            auto distortionTexture = graph.CreateTexture(distortionDesc, "Distortion");
            if (!distortionTexture) {
                return Result<void>::Failure(distortionTexture.Error());
            }

            // 거친 굴절(53.10절 FU10)이면 분산·coverage와 표면 거리를 함께 모은다.
            const bool roughRefraction = view.roughRefraction.blur && RoughRefractionUsable(device);
            RoughRefractionApplyInputs roughInputs;
            if (roughRefraction) {
                distortionDesc.format = RoughRefractionVarianceFormat;
                auto varianceTexture =
                    graph.CreateTexture(distortionDesc, "RefractionVarianceCoverage");
                distortionDesc.format = RoughRefractionDistanceFormat;
                auto distanceTexture = graph.CreateTexture(distortionDesc, "RefractionDistance");
                if (!varianceTexture || !distanceTexture) {
                    return Result<void>::Failure(!varianceTexture ? varianceTexture.Error()
                                                                  : distanceTexture.Error());
                }

                roughInputs.varianceCoverage = varianceTexture.Value();
                roughInputs.distance = distanceTexture.Value();
            }

            GraphPassAccesses distortionAccesses(graph);
            distortionRoughPass = roughRefraction;
            auto drawsOf = recordMaterialDraws(MeshPass::Distortion, view.distortionBatches.View(),
                                               distortionAccesses);
            distortionRoughPass = false;
            MeshPassParameters* distortionParameters =
                graph.AllocateParameters<MeshPassParameters>();
            auto distortionFailures = graph.Arena().TryNew<PassFailures>();
            if (!drawsOf || distortionParameters == nullptr || !distortionFailures) {
                return Result<void>::Failure(!drawsOf ? drawsOf.Error() : ErrorCode::OutOfMemory);
            }

            *distortionParameters = *parameters;
            auto culledDraws =
                drawFromFinalList(drawsOf.Value(), *distortionParameters, distortionAccesses);
            if (!culledDraws) {
                return Result<void>::Failure(culledDraws.Error());
            }

            distortionParameters->sceneDepth.texture = depth.Value();
            // scene 공급(28.7절 RS5f)의 색 복사 자리는 1×1 검정이다(SceneColor 0 — UE distortion
            // pass에 SceneColorCopy가 없다).
            if (auto black = sceneColorCopyBlackOf(); !black) {
                return black;
            }

            distortionParameters->sceneColorCopy.texture = sceneColorCopyBlack;
            distortionParameters->sceneColorCopy.sampler =
                SamplerOverride::Of(SceneColorCopySampler());
            distortionAccesses.Texture(sceneColorCopyBlack, graphics::ResourceAccess::SrvGraphics);
            // 이종 볼륨 카메라 맵(47.5e절 HV6c1 — 굴절 AVSM 문턱, Fog 상수 칸이 0이면 읽지
            // 않는다)의 광원 데이터(카메라 기록)와 view AVSM 버퍼다.
            if (heterogeneousVolumeShadows.avsm.IsNull()) {
                auto empty = CreateHeterogeneousVolumeShadowAvsmEmpty(graph);
                if (!empty) {
                    return Result<void>::Failure(empty.Error());
                }

                heterogeneousVolumeShadows.avsm = empty.Value();
            }

            distortionParameters->forwardLight.lightData.view = lightGridOutput.lightDataView;
            distortionParameters->heterogeneousVolumeShadowAvsm.view =
                heterogeneousVolumeShadows.avsm;
            distortionAccesses
                .BufferView(lightGridOutput.lightDataView, graphics::ResourceAccess::SrvGraphics)
                .BufferView(heterogeneousVolumeShadows.avsm, graphics::ResourceAccess::SrvGraphics);
            // 굴절 누적 머티리얼의 GBuffer id·AO id 읽기다(투명과 같은 거름).
            bool distortionGBufferReads = false;
            bool distortionAoReads = false;
            uint32 distortionSceneTextures = 0;
            for (const InstanceBatch& batch : view.distortionBatches.View()) {
                if (const RenderMaterial* table = renderer_->Materials().Find(batch.material)) {
                    const uint32 used = table->traits.usedSceneTextures;
                    distortionSceneTextures |= used;
                    distortionGBufferReads =
                        distortionGBufferReads || SceneTexturesReadGBuffer(used);
                    distortionAoReads =
                        distortionAoReads || SceneTexturesReadAmbientOcclusion(used);
                }
            }

            if (auto bound = bindSceneTextures(*distortionParameters, distortionAccesses,
                                               distortionGBufferReads, distortionAoReads,
                                               distortionSceneTextures);
                !bound) {
                return bound;
            }

            GraphColorTarget distortionColor;
            distortionColor.texture = distortionTexture.Value();
            distortionColor.clear = graphics::ClearColor{0.0f, 0.0f, 0.0f, 0.0f};
            distortionAccesses.ColorTarget(distortionColor);
            if (roughRefraction) {
                GraphColorTarget varianceColor;
                varianceColor.texture = roughInputs.varianceCoverage;
                varianceColor.clear = graphics::ClearColor{0.0f, 0.0f, 0.0f, 0.0f};
                GraphColorTarget distanceColor;
                distanceColor.texture = roughInputs.distance;
                distanceColor.clear =
                    graphics::ClearColor{RoughRefractionMaximumDistance, 0.0f, 0.0f, 0.0f};
                distortionAccesses.ColorTarget(varianceColor).ColorTarget(distanceColor);
            }

            distortionAccesses.Texture(depth.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(instanceDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(skinDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(terrainDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(particleDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                .BufferView(morphDeltasView, graphics::ResourceAccess::SrvGraphics)
                .BufferView(clothVerticesView, graphics::ResourceAccess::SrvGraphics);
            // Fog 묶음은 굴절 view에도 만들었다(위 조건).
            if (fogBindings == nullptr) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            MeshPassRecord distortionRecord = record;
            distortionRecord.bindings = *fogBindings;
            distortionRecord.parameters = distortionParameters;
            distortionRecord.draws = culledDraws.Value();
            distortionRecord.failures = distortionFailures.Value();
            distortionRecord.passLabel = "distortion pass";
            if (auto added = graph.AddPass(DistortionPassName, GraphPassKind::Raster,
                                           GraphPassFlags::None, distortionAccesses,
                                           [distortionRecord](GraphPassContext& pass) noexcept {
                                               ExecuteMeshPass(pass, distortionRecord);
                                           });
                !added) {
                return Result<void>::Failure(added.Error());
            }

            output.distortion = distortionTexture.Value();
            DistortionApplyInputs apply;
            apply.sceneColor = output.sceneColor;
            apply.distortion = distortionTexture.Value();
            apply.bufferSize =
                IntVec2(static_cast<int32>(depthDesc.width), static_cast<int32>(depthDesc.height));
            apply.viewRectMin = view.view.viewRectMin;
            apply.renderSize = view.view.renderSize;
            apply.bindings = &record.bindings;
            apply.sampleCount = viewSamples;
            apply.translucentColor = separatedColor;
            apply.translucentTransmittance = separatedTransmittance;
            // holdout view는 holdout 합성이 쓴 alpha를 그대로 둔다(46.8절 HO5).
            apply.preserveAlpha = (view.constants.viewFlags & ViewFlagPrimitiveAlphaHoldout) != 0;
            if (roughRefraction) {
                if (auto background = addRoughRefractionBackground(roughInputs); !background) {
                    return background;
                }

                apply.rough = roughInputs;
            }

            if (auto added = AddDistortionApplyPasses(graph, cache, *shaders_, distortion_, apply);
                !added) {
                return added;
            }
        }

        // 반투명 뒤 이종 볼륨 합성(47.5e절 HV6c1 — UE DeferredShadingRenderer.cpp
        // HeterogeneousVolumes Composition AfterTranslucent): 반투명·holdout·굴절 뒤, DOF 뒤 분리
        // 반투명 합성 앞이다.
        if (!heterogeneousVolumes.radiance.IsNull() && heterogeneousVolumesAfterTranslucency) {
            if (auto composed = AddHeterogeneousVolumeComposePass(
                    graph, cache, output.sceneColor, heterogeneousVolumes, view.view, bindings);
                !composed) {
                return composed;
            }
        }

        // 반투명 velocity(54.6절 TS5a — UE RenderVelocities(EVelocityPass::Translucent)): 켠
        // 반투명의 깊이와 velocity를 1표본 장면 깊이·velocity에 쓴다. 뒤 pass(DOF·TAA·motion
        // blur·후처리 머티리얼)는 반투명 표면의 깊이를 본다.
        if (drawMaterials && !view.translucentVelocityBatches.IsEmpty()) {
            // 대상이 1표본이므로 MSAA view는 1표본 View 블록을 따로 묶는다(머티리얼 pass 표본 수
            // 검사 — 31.10절 RS8c1).
            SharedConstantBindings velocityBindings = record.bindings;
            const uint32 sceneConstantSamples = viewConstantSamples;
            if (sceneConstantSamples != 1) {
                auto velocityBlock = TranslucentVelocityViewConstantBlock(buffers, viewIndex);
                if (!velocityBlock) {
                    return Result<void>::Failure(velocityBlock.Error());
                }

                ViewConstants velocityView = view.constants;
                velocityView.msaaSampleCount = 1;
                if (auto set = velocityBlock.Value()->SetStruct(velocityView); !set) {
                    return set;
                }

                if (auto committed = velocityBlock.Value()->Commit(device); !committed) {
                    return committed;
                }

                if (!velocityBindings.Bind("View", velocityBlock.Value())) {
                    return Result<void>::Failure(ErrorCode::InvalidArgument);
                }
            }

            GraphPassAccesses accesses(graph);
            viewConstantSamples = 1;
            auto drawsOf = recordMaterialDraws(MeshPass::TranslucentVelocity,
                                               view.translucentVelocityBatches.View(), accesses);
            viewConstantSamples = sceneConstantSamples;
            MeshPassParameters* passParameters = graph.AllocateParameters<MeshPassParameters>();
            auto failures = graph.Arena().TryNew<PassFailures>();
            if (!drawsOf || passParameters == nullptr || !failures) {
                return Result<void>::Failure(!drawsOf ? drawsOf.Error() : ErrorCode::OutOfMemory);
            }

            if (!drawsOf.Value().IsEmpty()) {
                // 깊이를 쓰기로 묶으므로 머티리얼은 깊이 사본을 읽는다. SceneColor는 0이다.
                GraphTexture readDepth{};
                if (auto readable = readableDepth(depth.Value(), readDepth, true); !readable) {
                    return readable;
                }

                if (auto black = sceneColorCopyBlackOf(); !black) {
                    return black;
                }

                *passParameters = *parameters;
                auto culledDraws = drawFromFinalList(drawsOf.Value(), *passParameters, accesses);
                if (!culledDraws) {
                    return Result<void>::Failure(culledDraws.Error());
                }

                passParameters->sceneDepth.texture = readDepth;
                passParameters->sceneColorCopy.texture = sceneColorCopyBlack;
                passParameters->sceneColorCopy.sampler =
                    SamplerOverride::Of(SceneColorCopySampler());
                uint32 usedSceneTextures = 0;
                for (const InstanceBatch& batch : view.translucentVelocityBatches.View()) {
                    if (const RenderMaterial* table = renderer_->Materials().Find(batch.material)) {
                        usedSceneTextures |= table->traits.usedSceneTextures;
                    }
                }

                if (auto bound = bindSceneTextures(
                        *passParameters, accesses, SceneTexturesReadGBuffer(usedSceneTextures),
                        SceneTexturesReadAmbientOcclusion(usedSceneTextures), usedSceneTextures);
                    !bound) {
                    return bound;
                }

                // 이력이 이어지지 않는 view는 velocity 출력이 없다. 깊이만 남기고 버릴 대상을
                // 만든다.
                GraphColorTarget velocityTarget;
                velocityTarget.texture = output.velocity;
                velocityTarget.load = GraphLoadAction::Load;
                if (output.velocity.IsNull()) {
                    graphics::TextureDesc unusedDesc;
                    unusedDesc.width = depthDesc.width;
                    unusedDesc.height = depthDesc.height;
                    unusedDesc.format = sceneVelocityFormat_;
                    unusedDesc.usage = graphics::TextureUsage::RenderTarget;
                    auto unused = graph.CreateTexture(unusedDesc, "TranslucentVelocityUnused");
                    if (!unused) {
                        return Result<void>::Failure(unused.Error());
                    }

                    velocityTarget.texture = unused.Value();
                    velocityTarget.load = GraphLoadAction::Clear;
                    velocityTarget.clear =
                        graphics::ClearColor{RendererVelocityNotWrittenMarker, 0.0f, 0.0f, 0.0f};
                }

                GraphDepthTarget depthTarget;
                depthTarget.texture = depth.Value();
                depthTarget.depthLoad = GraphLoadAction::Load;
                depthTarget.stencilLoad = GraphLoadAction::Load;
                accesses.ColorTarget(velocityTarget)
                    .DepthTarget(depthTarget)
                    .Texture(readDepth, graphics::ResourceAccess::SrvGraphics)
                    .Texture(sceneColorCopyBlack, graphics::ResourceAccess::SrvGraphics)
                    .BufferView(instanceDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                    .BufferView(skinDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                    .BufferView(terrainDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                    .BufferView(particleDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                    .BufferView(morphDeltasView, graphics::ResourceAccess::SrvGraphics)
                    .BufferView(clothVerticesView, graphics::ResourceAccess::SrvGraphics);

                MeshPassRecord passRecord = record;
                passRecord.bindings = velocityBindings;
                passRecord.parameters = passParameters;
                passRecord.draws = culledDraws.Value();
                passRecord.failures = failures.Value();
                passRecord.passLabel = "translucent velocity pass";
                if (auto added = graph.AddPass(TranslucentVelocityPassName, GraphPassKind::Raster,
                                               GraphPassFlags::None, accesses,
                                               [passRecord](GraphPassContext& pass) noexcept {
                                                   ExecuteMeshPass(pass, passRecord);
                                               });
                    !added) {
                    return Result<void>::Failure(added.Error());
                }

                // 깊이가 바뀌었으니 뒤에서 읽는 사본은 다시 만든다.
                depthReadCopy = GraphTexture{};
            }
        }

        // MSAA 색 resolve(31.3절 13 — 휘도 가중, 한 번)다. 뒤 pass는 1표본 장면 색을 읽는다.
        uint32 composeSamples = viewSamples;
        const auto resolveSceneColor = [&]() noexcept -> Result<void> {
            auto resolvedColor = resolvedSceneColorCopy("SceneColor");
            if (!resolvedColor) {
                return Result<void>::Failure(resolvedColor.Error());
            }

            output.sceneColorMsaa = output.sceneColor;
            output.sceneColor = resolvedColor.Value();
            composeSamples = 1;
            return Result<void>::Success();
        };

        // 후처리 머티리얼(51.9.6절 PP6c)이다. 여기서 DOF 앞뒤와 분리 반투명 자리를 그리고, 나머지
        // 자리는 후처리 사슬이 부른다. capture view와 후처리를 끈 view의 목록은 비어 있다.
        PostMaterialContext postMaterialContext;
        postMaterialContext.renderer = this;
        postMaterialContext.device = &device;
        postMaterialContext.handles = &handles;
        postMaterialContext.graph = &graph;
        postMaterialContext.cache = &cache;
        postMaterialContext.importedTextures = &importedTextures;
        postMaterialContext.buffers = &buffers;
        postMaterialContext.bindings = &bindings;
        postMaterialContext.view = &view;
        postMaterialContext.blockIndex = &postMaterialBlockIndex;
        PostMaterialPasses postMaterials(*allocator_, postMaterialContext);
        if (drawMaterials && !view.postMaterials.IsEmpty() && !output.sceneColor.IsNull()) {
            if (auto prepared = postMaterials.Prepare(); !prepared) {
                return prepared;
            }
        }

        const PostMaterialRect viewColorRect{
            view.view.viewRectMin, view.view.renderSize,
            IntVec2(static_cast<int32>(depthDesc.width), static_cast<int32>(depthDesc.height))};
        const bool drawsPostMaterials = !postMaterials.IsEmpty();
        if (drawsPostMaterials) {
            if (auto black = sceneColorCopyBlackOf(); !black) {
                return black;
            }

            MeshPassParameters* postParameters = graph.AllocateParameters<MeshPassParameters>();
            if (postParameters == nullptr) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            // SceneColor id는 0이다(후처리 머티리얼은 PostProcessInput0을 읽는다 — UE와 같다).
            *postParameters = *parameters;
            postParameters->sceneDepth.texture = output.depth;
            postParameters->sceneColorCopy.texture = sceneColorCopyBlack;
            postParameters->sceneColorCopy.sampler = SamplerOverride::Of(SceneColorCopySampler());
            // 접근 선언은 pass마다 따로 한다. 여기서는 자원만 고른다.
            GraphPassAccesses chosen(graph);
            const uint32 used = postMaterials.UsedSceneTextures();
            if (auto bound =
                    bindSceneTextures(*postParameters, chosen, SceneTexturesReadGBuffer(used),
                                      SceneTexturesReadAmbientOcclusion(used), used);
                !bound) {
                return bound;
            }

            postMaterials.SetScene(postParameters, sceneColorCopyBlack);
            if (!output.velocity.IsNull()) {
                postMaterials.SetVelocity(PostMaterialImage{output.velocity, viewColorRect});
            }

            // 노출 pass 앞의 자리가 읽는 직전 노출이다(DOF·SSR 시간 필터와 같은 항목이다).
            for (const ExposureEntry& entry : buffers.temporalExposure) {
                if (!(entry.view == view.view.id) || !importedExposure.IsNull()) {
                    continue;
                }

                auto exposure = graph.ImportTexture(entry.handle, "PostMaterialExposure");
                if (!exposure) {
                    return Result<void>::Failure(exposure.Error());
                }

                importedExposure = exposure.Value();
                importedExposureHandle = entry.handle;
            }
        }

        const auto addScenePostMaterials =
            [&](material::BlendableLocation location) noexcept -> Result<PostMaterialResult> {
            PostMaterialStage stage;
            stage.location = location;
            stage.inputs[0] = PostMaterialImage{output.sceneColor, viewColorRect};
            stage.exposure = importedExposure;
            stage.format = RendererSceneColorFormat;
            return postMaterials.AddPasses(stage);
        };

        // DOF(51.5.9절 PP2d — UE PostProcessing.cpp DiaphragmDOF::AddPasses)와 후처리 머티리얼은
        // 1표본을 읽으므로 MSAA view는 여기서 먼저 resolve한다. 뒤에 합성할 분리 반투명은 표본
        // 평균으로 줄인다(합성이 선형이다).
        if ((drawsDepthOfField || drawsPostMaterials) && !output.sceneColor.IsNull()) {
            if (viewSamples > 1) {
                if (auto resolved = resolveSceneColor(); !resolved) {
                    return resolved;
                }

                for (GraphTexture* separated :
                     {&afterDofColor, &afterDofTransmittance, &afterMotionBlurColor}) {
                    if (separated->IsNull()) {
                        continue;
                    }

                    graphics::TextureDesc averagedDesc = separatedDesc;
                    averagedDesc.sampleCount = 1;
                    auto averaged = graph.CreateTexture(averagedDesc, "TranslucencyResolved");
                    if (!averaged) {
                        return Result<void>::Failure(averaged.Error());
                    }

                    GraphColorTarget source;
                    source.texture = *separated;
                    source.load = GraphLoadAction::Load;
                    source.resolveTarget = averaged.Value();
                    GraphPassAccesses accesses(graph);
                    accesses.ColorTarget(source);
                    if (auto added = graph.AddPass(TranslucencyResolvePassName,
                                                   GraphPassKind::Raster, GraphPassFlags::None,
                                                   accesses, [](GraphPassContext&) noexcept {});
                        !added) {
                        return Result<void>::Failure(added.Error());
                    }

                    *separated = averaged.Value();
                }
            }

            if (!afterDofColor.IsNull()) {
                postMaterials.SetTranslucency(PostMaterialImage{afterDofColor, viewColorRect});
            }

            if (postMaterials.Has(material::BlendableLocation::SceneColorBeforeDepthOfField)) {
                auto drawn = addScenePostMaterials(
                    material::BlendableLocation::SceneColorBeforeDepthOfField);
                if (!drawn) {
                    return Result<void>::Failure(drawn.Error());
                }

                output.sceneColor = drawn.Value().image.texture;
            }

            if (drawsDepthOfField) {
                if (auto added = AddViewDepthOfField(device, graph, cache, buffers, retired, view,
                                                     output, viewColorRect.extent, importedExposure,
                                                     importedExposureHandle);
                    !added) {
                    return added;
                }
            }

            if (postMaterials.Has(material::BlendableLocation::SceneColorAfterDepthOfField)) {
                auto drawn =
                    addScenePostMaterials(material::BlendableLocation::SceneColorAfterDepthOfField);
                if (!drawn) {
                    return Result<void>::Failure(drawn.Error());
                }

                output.sceneColor = drawn.Value().image.texture;
            }

            // 분리 반투명 자체를 바꾸는 자리다(그 반투명이 있는 프레임만 — UE와 같다).
            if (!afterDofColor.IsNull() &&
                postMaterials.Has(material::BlendableLocation::TranslucencyAfterDepthOfField)) {
                auto drawn = addScenePostMaterials(
                    material::BlendableLocation::TranslucencyAfterDepthOfField);
                if (!drawn) {
                    return Result<void>::Failure(drawn.Error());
                }

                afterDofColor = drawn.Value().image.texture;
                postMaterials.SetTranslucency(drawn.Value().image);
            }
        }

        // 분리 반투명 합성(28.4.2절 RS5c3 — UE DOF 자리 ComposeToNewSceneColor): 굴절·DOF 뒤, MSAA
        // resolve 앞에서 새 장면 색에 합성한다(MSAA view는 표본별, DOF view는 이미 1표본이다).
        // 투과가 없으면 흰 대체를 묶는다(1표본은 화면 AO 흰 1×1, MSAA는 view 표본 수의 흰 1×1).
        GraphTexture composeWhite{};
        const auto composeWhiteOf = [&]() noexcept -> Result<GraphTexture> {
            if (composeWhite.IsNull()) {
                if (composeSamples == 1) {
                    composeWhite = aoWhite;
                } else {
                    auto white = CreateTranslucencyWhiteTexture(graph, composeSamples);
                    if (!white) {
                        return white;
                    }

                    composeWhite = white.Value();
                }
            }

            return Result<GraphTexture>::Success(composeWhite);
        };
        const auto composeSeparated = [&](GraphTexture color,
                                          GraphTexture transmittance) noexcept -> Result<void> {
            if (transmittance.IsNull()) {
                auto white = composeWhiteOf();
                if (!white) {
                    return Result<void>::Failure(white.Error());
                }

                transmittance = white.Value();
            }

            TranslucencyComposeInputs compose;
            compose.sceneColor = output.sceneColor;
            compose.translucentColor = color;
            compose.translucentTransmittance = transmittance;
            compose.sampleCount = composeSamples;
            compose.bufferSize =
                IntVec2(static_cast<int32>(depthDesc.width), static_cast<int32>(depthDesc.height));
            compose.viewRectMin = view.view.viewRectMin;
            compose.renderSize = view.view.renderSize;
            // holdout view는 alpha 통과다(46.8절 HO5 — UE bPassthroughAlpha).
            compose.passthroughAlpha =
                (view.constants.viewFlags & ViewFlagPrimitiveAlphaHoldout) != 0;
            auto composed =
                AddTranslucencyComposePass(graph, cache, *shaders_, translucencyCompose_, compose);
            if (!composed) {
                return Result<void>::Failure(composed.Error());
            }

            output.sceneColor = composed.Value();
            return Result<void>::Success();
        };
        // 업스케일러가 합성하는 view(54.3절 TS3)는 Modulate 투과만 곱하고 분리 색을 사슬에 넘긴다.
        // 반투명 조명 볼륨 가시화는 반투명 위에 그려야 하므로 그때는 여기서 합성한다.
        const bool defersAfterDof =
            !afterDofColor.IsNull() && !captureView && !translucencyVolumeSettings.visualize &&
            DefersSeparateTranslucency(temporalUpscalerAvailability_, viewUpscaler, viewSamples);
        if (defersAfterDof) {
            if (!afterDofTransmittance.IsNull() && !output.sceneColor.IsNull()) {
                if (auto composed = composeSeparated(GraphTexture{}, afterDofTransmittance);
                    !composed) {
                    return composed;
                }
            }
        } else if (!afterDofColor.IsNull() && !output.sceneColor.IsNull()) {
            if (auto composed = composeSeparated(afterDofColor, afterDofTransmittance); !composed) {
                return composed;
            }
        }

        // AfterMotionBlur는 1표본이고 TAA나 motion blur가 있는 view면 후처리 사슬이 그 뒤에
        // 합성하고, 아니면 여기서 한 번 더 합성한다(둘 다 없으면 UE도 그 사이에 단이 없다 — MSAA
        // view는 UE와 다름).
        // super resolution 가시화(54.9절 TS5d)를 하는 view는 흐리지 않는다(UE bVisualizeTSR).
        const bool visualizesSuperResolution =
            view.view.temporalAA && !view.skyLightCapture && !view.reflectionCapture &&
            buffers.temporalUpscalerViews.MethodOf(view.view.id) ==
                TemporalUpscalerMethod::SuperResolution &&
            SuperResolutionVisualized(view.view.post.superResolution,
                                      view.view.visualizeSuperResolution);
        const bool drawsMotionBlur = !visualizesSuperResolution && DrawsMotionBlur(view, output);
        const bool afterMotionBlurInPost =
            !afterMotionBlurColor.IsNull() &&
            AfterMotionBlurComposedInPost(viewSamples, view.view.post.antiAliasing,
                                          drawsMotionBlur);
        if (!afterMotionBlurColor.IsNull() && !afterMotionBlurInPost &&
            !output.sceneColor.IsNull()) {
            output.sceneColorBeforeAfterMotionBlur = output.sceneColor;
            if (auto composed = composeSeparated(afterMotionBlurColor, GraphTexture{}); !composed) {
                return composed;
            }
        }

        // DOF를 넣지 않은 MSAA view는 후처리 앞인 여기서 resolve한다.
        if (composeSamples > 1 && !output.sceneColor.IsNull()) {
            if (auto resolved = resolveSceneColor(); !resolved) {
                return resolved;
            }
        }

        // 광선 축 bloom(40.5g절 LS1b — UE RenderLightShaftBloom: 투명 뒤, 후처리 앞)이다. 광원마다
        // 1표본 장면 색에 더한다. 합성을 미룬 반투명이 있으면 그 색에 더한다(장면 색에 더하면
        // 나중에 투과가 곱해진다). capture view는 그리지 않는다.
        if (drawMaterials && !output.sceneColor.IsNull() && !captureView) {
            for (const LightShaftParameters& bloom : view.lightShaftBlooms) {
                LightShaftInputs shaft;
                shaft.parameters = bloom;
                shaft.blurPasses = view.lightShaftBlurPasses;
                shaft.firstPassDistance = view.lightShaftFirstPassDistance;
                shaft.sceneDepth = depth.Value();
                shaft.sceneColor = output.sceneColor;
                shaft.bloomTarget = defersAfterDof ? afterDofColor : GraphTexture{};
                shaft.viewRectMin = view.view.viewRectMin;
                shaft.renderSize = view.view.renderSize;
                shaft.bindings = &bindings;
                if (auto added = addLightShaft(shaft, true); !added) {
                    return Result<void>::Failure(added.Error());
                }
            }
        }

        // 거리장 시각화(37.5d절 RD2c — UE RenderMeshDistanceFieldVisualization: 투명 뒤, 후처리
        // 앞)다.
        if (view.view.distanceFieldVisualization != DistanceFieldVisualization::None &&
            !captureView && !output.sceneColor.IsNull()) {
            DistanceFieldBinding meshField;
            GlobalDistanceFieldBinding globalField;
            const bool drawsGlobal =
                view.view.distanceFieldVisualization == DistanceFieldVisualization::Global;
            const bool found =
                drawsGlobal ? globalDistanceFields_.FindBinding(scene, view.view.id, globalField)
                            : distanceFields_.FindBinding(scene, meshField);
            if (!distanceFieldVisualize_.IsOpen() || !found) {
                if (!distanceFieldVisualizeReported_) {
                    distanceFieldVisualizeReported_ = true;
                    Log::Warning(LogRenderer,
                                 "Renderer cannot draw the distance field visualization: {Reason}; "
                                 "the scene is drawn as usual (reported once)",
                                 distanceFieldVisualize_.IsOpen()
                                     ? "the scene has no distance field (disabled by "
                                       "render.distance_fields.enabled or not supported)"
                                     : "the engine shader set has no visualization shaders");
                }
            } else {
                DistanceFieldVisualizeInputs visualize;
                visualize.mesh = drawsGlobal ? nullptr : &meshField;
                visualize.global = drawsGlobal ? &globalField : nullptr;
                visualize.bindings = &bindings;
                visualize.skyCube = sky.cube;
                visualize.skyIrradiance = sky.irradiance;
                visualize.sceneColor = output.sceneColor;
                visualize.viewRectMin = view.view.viewRectMin;
                visualize.renderSize = view.view.renderSize;
                visualize.monochrome = renderer_->DistanceFields().Settings().visualizeMonochrome;
                if (auto added = AddDistanceFieldVisualizePasses(
                        graph, cache, *shaders_, distanceFieldVisualize_, visualize);
                    !added) {
                    return added;
                }
            }
        }

        // Radia 카드 배치 시각화(37.5f절 4.3 — 같은 자리)다.
        if (view.view.radiaVisualization == RadiaVisualization::CardPlacement && !captureView &&
            !output.sceneColor.IsNull()) {
            RadiaSceneBinding radiaBinding;
            const RadiaScene* radiaScene = renderer_->Radia().FindScene(scene);
            const bool found =
                radiaScene != nullptr &&
                radiaScenes_.FindBinding(scene, renderer_->FrameNumber(), radiaBinding);
            if (!radiaCardPlacement_.IsOpen() || !found) {
                if (!radiaVisualizeReported_) {
                    radiaVisualizeReported_ = true;
                    Log::Warning(LogRenderer,
                                 "Renderer cannot draw the Radia card placement: {Reason}; the "
                                 "scene is drawn as usual (reported once)",
                                 radiaCardPlacement_.IsOpen()
                                     ? "the scene has no Radia scene (not supported by the device)"
                                     : "the engine shader set has no Radia visualization shaders");
                }
            } else {
                if (auto selected = SelectRadiaPlacementCards(
                        *radiaScene, renderer_->Radia().Settings().placement,
                        view.view.cameraLocation, radiaPlacementCards_);
                    !selected) {
                    return selected;
                }

                RadiaCardPlacementInputs visualize;
                visualize.radiaCards = radiaBinding.cards;
                visualize.cards = radiaPlacementCards_.View();
                visualize.translatedWorldToClip = ToShaderMatrix(view.view.translatedWorldToClip);
                visualize.translatedOrigin = view.view.cameraLocation;
                visualize.sceneColor = output.sceneColor;
                visualize.sceneDepth = depth.Value();
                visualize.depthFormat = sceneDepthFormat_;
                visualize.viewRectMin = view.view.viewRectMin;
                visualize.renderSize = view.view.renderSize;
                if (auto added = AddRadiaCardPlacementPass(graph, cache, *shaders_,
                                                           radiaCardPlacement_, visualize);
                    !added) {
                    return added;
                }
            }
        } else if (view.view.radiaVisualization != RadiaVisualization::None && !captureView &&
                   !output.sceneColor.IsNull()) {
            RadiaVisualizeInputs visualize;
            visualize.bindings = &bindings;
            visualize.skyCube = sky.cube;
            visualize.sceneColor = output.sceneColor;
            if (auto added = AddRadiaVisualization(sceneFrame, scene, view.view, visualize);
                !added) {
                return added;
            }
        }

        // 광선 추적 장면 시각화(Docs/Design/RayScene 4.6절 — 같은 자리)다.
        if (view.view.raySceneVisualization != RaySceneVisualization::None && !captureView &&
            !output.sceneColor.IsNull()) {
            RaySceneVisualizeInputs visualize;
            visualize.bindings = &bindings;
            visualize.sceneColor = output.sceneColor;
            const RayHitContext context{*renderScene, buffers,          *parameters,
                                        imported,     importedTextures, viewIndex};
            if (auto added =
                    AddRaySceneVisualization(sceneFrame, scene, view.view, context, visualize);
                !added) {
                return added;
            }
        }

        // 반투명 조명 볼륨 voxel 구 시각화(52.12절 TLV7a — UE
        // RenderTranslucencyVolumeVisualization: 투명 뒤, 후처리 앞)다. sky capture face는 그리지
        // 않는다.
        if (translucencyVolumeSettings.visualize && view.view.directLighting &&
            !view.skyLightCapture && !output.sceneColor.IsNull() &&
            !output.translucencyLightingVolume.ambient[0].IsNull()) {
            if (!translucencyLightingVolumeVisualize_.IsOpen()) {
                if (!translucencyLightingVolumeVisualizeMissingReported_) {
                    translucencyLightingVolumeVisualizeMissingReported_ = true;
                    Log::Error(LogRenderer,
                               "Renderer has no translucency lighting volume visualization "
                               "shaders in the engine shader set (recook the engine shaders with "
                               "the Deferred render path); the voxel spheres are not drawn");
                }
            } else {
                TranslucencyLightingVolumeVisualizeInputs visualize;
                visualize.volume = output.translucencyLightingVolume;
                visualize.space = translucencyVolumeConstants;
                visualize.settings = translucencyVolumeSettings;
                visualize.translatedWorldToClip = ToShaderMatrix(view.view.translatedWorldToClip);
                visualize.preExposure = view.view.preExposure;
                visualize.sceneColor = output.sceneColor;
                visualize.sceneDepth = depth.Value();
                visualize.depthFormat = sceneDepthFormat_;
                visualize.viewRectMin = view.view.viewRectMin;
                visualize.renderSize = view.view.renderSize;
                if (auto added = AddTranslucencyLightingVolumeVisualizePasses(
                        graph, cache, *shaders_, translucencyLightingVolumeVisualize_, visualize);
                    !added) {
                    return added;
                }
            }
        }

        // 장면 capture sky face view(30.3절 RS7b5c2)는 장면 색을 sky capture cube로 옮기고
        // 끝난다(마지막 face가 뒤 view의 sky 자원을 바꾼다).
        if (view.skyLightCapture) {
            if (auto captured =
                    AddSkyLightCaptureFace(graph, cache, bindings, view, output.sceneColor,
                                           output.depth, buffers, retired, sky);
                !captured) {
                return captured;
            }

            if (view.captureFace + 1 == ReflectionCaptureFaceCount && captureDrawsPending) {
                renderer_->RetrySkyLightCapture(scene, SkyLightCaptureRetry::SkippedMeshes);
            }

            continue;
        }

        // 반사 capture face view(30.3절 RS7b2)는 장면 색을 capture cube로 옮기고
        // 끝난다(후처리·이력·출력 없음).
        if (view.reflectionCapture) {
            if (auto captured = AddReflectionCaptureFace(
                    graph, cache, bindings, view, output.sceneColor, output.depth, captureArray,
                    captureScratch, buffers, retired);
                !captured) {
                return captured;
            }

            // 마지막 face까지 준비 안 된 메시를 건너뛰었으면 다음 프레임에 다시 찍는다.
            if (view.captureFace + 1 == ReflectionCaptureFaceCount && captureDrawsPending) {
                renderer_->RetryReflectionCapture(
                    scene, renderer_->ReflectionCaptures().jobs[view.captureJob].row,
                    ReflectionCaptureRetry::SkippedMeshes);
            }

            continue;
        }

        // 렌즈 왜곡(51.7.5절 PP4c): 표시 화면과 hit proxy가 같은 LUT를 쓴다.
        auto lensDistortion = PrepareLensDistortion(graph, cache, view);
        if (!lensDistortion) {
            return Result<void>::Failure(lensDistortion.Error());
        }

        const ViewLensDistortion& distortion = lensDistortion.Value();
        output.lensDistortionLut = distortion.lut;

        // 편집 hit proxy·picking·선택 깊이(49.4·49.5절 SP-RN2 — UE hit proxy pass·
        // EditorSelectionDepth): 출력 크기 대상(1표본)에 jitter 없는 편집 View 블록으로 그린다.
        // 마스크·양면·WPO·PDO section은 머티리얼 셰이더, 나머지는 엔진 셰이더다.
        GraphTexture editorSelectionDepth{};
        GraphTexture editorSelectionCode{};
        if (view.editorHitProxy || view.editorSelection) {
            const IntVec2 editorSize = EditorPickOutputSize(view.view);
            auto editorBlock = EditorViewConstantBlock(buffers, viewIndex);
            if (!editorBlock) {
                return Result<void>::Failure(editorBlock.Error());
            }

            if (auto set = editorBlock.Value()->SetStruct(view.editorConstants); !set) {
                return set;
            }

            if (auto committed = editorBlock.Value()->Commit(device); !committed) {
                return committed;
            }

            SharedConstantBindings editorBindings(*slots_);
            if (!editorBindings.Bind("View", editorBlock.Value()) ||
                !editorBindings.Bind("Scene", buffers.sceneConstants.Get()) ||
                !editorBindings.Bind("SkyLight", sky.constants)) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            if ((!hitProxyOpen_[0] || !editorSelectionOpen_[0]) && !hitProxyMissingReported_) {
                hitProxyMissingReported_ = true;
                Log::Error(LogRenderer, "The engine shader set has no hit proxy shaders (an old "
                                        "cook); editor views draw picking and selection without "
                                        "engine-shaded meshes");
            }

            const auto addEditorMeshPass =
                [&](MeshPass pass, Span<const InstanceBatch> batches, const char* colorName,
                    const char* depthName, TraceScopeName& passName, GraphTexture& colorOut,
                    GraphTexture& depthOut, GraphTexture* sectionOut) noexcept -> Result<void> {
                GraphPassAccesses editorAccesses(graph);
                Array<InstanceBatch> engineBatches(*allocator_);
                Array<InstanceBatch> materialBatches(*allocator_);
                for (const InstanceBatch& batch : batches) {
                    // 지형 묶음은 엔진 셰이더로 그려도 지형 기록이 만든다(45.2.13절 TNR1e).
                    Array<InstanceBatch>& target =
                        batch.material.IsNull() && batch.terrainRow == NoTerrainRow
                            ? engineBatches
                            : materialBatches;
                    if (auto pushed = target.TryPushBack(batch); !pushed) {
                        return Result<void>::Failure(pushed.Error());
                    }
                }

                Span<const DrawBatch> engineDraws;
                if (EditorPassOpen(pass, 0)) {
                    auto recorded = recordDraws(pass, engineBatches.View(), editorAccesses);
                    if (!recorded) {
                        return Result<void>::Failure(recorded.Error());
                    }

                    engineDraws = recorded.Value();
                }

                Span<const DrawBatch> materialDraws;
                if (materials && !materialBatches.IsEmpty()) {
                    auto recorded =
                        recordMaterialDraws(pass, materialBatches.View(), editorAccesses);
                    if (!recorded) {
                        return Result<void>::Failure(recorded.Error());
                    }

                    materialDraws = recorded.Value();
                }

                const usize drawCount = engineDraws.Size() + materialDraws.Size();
                auto draws = graph.Arena().TryNewArray<DrawBatch>(drawCount + 1);
                auto editorFailures = graph.Arena().TryNew<PassFailures>();
                if (!draws || !editorFailures) {
                    return Result<void>::Failure(!draws ? draws.Error() : ErrorCode::OutOfMemory);
                }

                for (usize index = 0; index < engineDraws.Size(); ++index) {
                    draws.Value()[index] = engineDraws[index];
                }

                for (usize index = 0; index < materialDraws.Size(); ++index) {
                    draws.Value()[engineDraws.Size() + index] = materialDraws[index];
                }

                const uint32 width = static_cast<uint32>(editorSize.x);
                const uint32 height = static_cast<uint32>(editorSize.y);
                graphics::TextureDesc colorDesc;
                colorDesc.width = width;
                colorDesc.height = height;
                colorDesc.format = EditorMeshPassColorFormat(pass);
                colorDesc.usage = graphics::TextureUsage::RenderTarget;
                graphics::TextureDesc editorDepthDesc = colorDesc;
                editorDepthDesc.format = sceneDepthFormat_;
                editorDepthDesc.usage = graphics::TextureUsage::DepthStencil;
                auto color = graph.CreateTexture(colorDesc, colorName);
                auto editorDepth = graph.CreateTexture(editorDepthDesc, depthName);
                if (!color || !editorDepth) {
                    return Result<void>::Failure(!color ? color.Error() : editorDepth.Error());
                }

                // 0은 "없음"이다(hit proxy 값은 GPU Scene 행 + 1, 선택 코드 0은 선택 없음).
                GraphColorTarget colorTarget;
                colorTarget.texture = color.Value();
                colorTarget.clear = graphics::ClearColor{0.0f, 0.0f, 0.0f, 0.0f};
                GraphDepthTarget depthTarget;
                depthTarget.texture = editorDepth.Value();
                depthTarget.clearDepth = 0.0f;
                editorAccesses.ColorTarget(colorTarget);
                if (sectionOut != nullptr) {
                    // 섹션 + 1의 byte 둘(0 = 섹션 없음 — 49.10절 SP-RN2d)이다.
                    auto section = graph.CreateTexture(colorDesc, "EditorHitProxySection");
                    if (!section) {
                        return Result<void>::Failure(section.Error());
                    }

                    GraphColorTarget sectionTarget = colorTarget;
                    sectionTarget.texture = section.Value();
                    editorAccesses.ColorTarget(sectionTarget);
                    *sectionOut = section.Value();
                }

                editorAccesses.DepthTarget(depthTarget)
                    .BufferView(instanceDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                    .BufferView(skinDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                    .BufferView(terrainDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                    .BufferView(particleDataView.Value(), graphics::ResourceAccess::SrvGraphics)
                    .BufferView(morphDeltasView, graphics::ResourceAccess::SrvGraphics)
                    .BufferView(clothVerticesView, graphics::ResourceAccess::SrvGraphics)
                    .BufferView(parameters->sceneResources.instanceIndices.view,
                                graphics::ResourceAccess::SrvGraphics);
                const PassShaders& engineShaders = EditorPassShaders(pass, 0);
                MeshPassRecord editorRecord = record;
                editorRecord.bindings = editorBindings;
                editorRecord.slotMap = engineShaders.slotMap;
                editorRecord.resourceMap = engineShaders.resourceMap.Get();
                editorRecord.parameters = parameters;
                editorRecord.draws = Span<const DrawBatch>(draws.Value().Data(), drawCount);
                editorRecord.viewport = graphics::Viewport{
                    0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height), 0.0f, 1.0f};
                editorRecord.scissor = graphics::ScissorRect{0u, 0u, width, height};
                editorRecord.failures = editorFailures.Value();
                editorRecord.passLabel = PositionPassLabel(pass);
                if (auto added = graph.AddPass(passName, GraphPassKind::Raster,
                                               GraphPassFlags::None, editorAccesses,
                                               [editorRecord](GraphPassContext& context) noexcept {
                                                   ExecuteMeshPass(context, editorRecord);
                                               });
                    !added) {
                    return Result<void>::Failure(added.Error());
                }

                PolyteViewListInputs polyteEditor;
                polyteEditor.use = pass == MeshPass::EditorSelection
                                       ? PolyteListUse::EditorSelection
                                       : PolyteListUse::HitProxy;
                polyteEditor.bindings = &editorBindings;
                polyteEditor.viewport = editorRecord.viewport;
                polyteEditor.scissor = editorRecord.scissor;
                polyteEditor.color = color.Value();
                polyteEditor.section = sectionOut != nullptr ? *sectionOut : GraphTexture{};
                polyteEditor.depth = editorDepth.Value();
                addPolyteViewList(polyteEditor);
                colorOut = color.Value();
                depthOut = editorDepth.Value();
                return Result<void>::Success();
            };

            // 편집 View 블록은 1표본이다(머티리얼 pass 표본 수 검사 — 31.10절 RS8c1).
            const uint32 sceneConstantSamples = viewConstantSamples;
            viewConstantSamples = 1;
            GraphTexture hitProxyIds{};
            GraphTexture hitProxySections{};
            GraphTexture hitProxyDepth{};
            if (view.editorHitProxy) {
                if (auto added =
                        addEditorMeshPass(MeshPass::HitProxy, view.hitProxyBatches.View(),
                                          "EditorHitProxy", "EditorHitProxyDepth", HitProxyPassName,
                                          hitProxyIds, hitProxyDepth, &hitProxySections);
                    !added) {
                    return added;
                }

                // 편집 요소(49.8절 SP-RN2c — UE DrawHitProxies의 BatchedViewElements)는 인스턴스
                // 다음 같은 대상에 id | 요소 표지로 그린다(World는 깊이 시험·쓰기, Foreground는
                // 위).
                if (!view.hitProxyElements.IsEmpty()) {
                    SimpleElementPassInputs elementInputs;
                    elementInputs.vertices = &view.hitProxyElements;
                    elementInputs.sceneColor = hitProxyIds;
                    elementInputs.depth = hitProxyDepth;
                    elementInputs.depthFormat = sceneDepthFormat_;
                    elementInputs.sampleCount = 1;
                    elementInputs.viewRectMin = IntVec2(0, 0);
                    elementInputs.renderSize = editorSize;
                    elementInputs.textures = SimpleElementTextureSource{
                        &device, &handles, &importedTextures, &simpleSpriteFailedReports_};
                    elementInputs.collectionMask = (1u << RenderSimpleElementCollectionCount) - 1u;
                    elementInputs.hitProxy = true;
                    elementInputs.hitProxySections = hitProxySections;
                    if (auto drawn = AddSimpleElementPass(graph, cache, *shaders_, elementInputs);
                        !drawn) {
                        if (drawn.Error() != ErrorCode::NotFound) {
                            return drawn;
                        }

                        if (!simpleElementShadersMissingReported_) {
                            simpleElementShadersMissingReported_ = true;
                            Log::Error(LogRenderer, "The engine shader set has no SimpleElement "
                                                    "hit proxy shaders (an old cook); simple "
                                                    "elements cannot be picked");
                        }
                    }
                }
            }

            if (view.editorSelection) {
                if (auto added = addEditorMeshPass(
                        MeshPass::EditorSelection, view.selectionBatches.View(),
                        "EditorSelectionCode", "EditorSelectionDepth", EditorSelectionPassName,
                        editorSelectionCode, editorSelectionDepth, nullptr);
                    !added) {
                    return added;
                }
            }

            viewConstantSamples = sceneConstantSamples;
            output.editorHitProxy = hitProxyIds;
            output.editorHitProxySection = hitProxySections;
            output.editorSelection = editorSelectionCode;

            // 왜곡한 화면에서 보이는 자리의 물체를 고른다. 픽셀마다의 깊이는 옮긴 자리의 값이다.
            bool picked = false;
            for (const EditorPickPlan& plan : editorPicks) {
                picked = picked || (plan.status == EditorPickStatus::Ok &&
                                    static_cast<usize>(plan.viewResult) == viewIndex);
            }

            if (picked && !hitProxyIds.IsNull() && !distortion.lut.IsNull()) {
                auto distorted = AddHitProxyDistortPass(
                    graph, cache, *shaders_, lensDistortion_, hitProxyIds, hitProxySections,
                    hitProxyDepth, editorSize, distortion.lut, distortion.plan.lutSize);
                if (!distorted) {
                    return Result<void>::Failure(distorted.Error());
                }

                hitProxyIds = distorted.Value().ids;
                hitProxySections = distorted.Value().sections;
                hitProxyDepth = distorted.Value().depth;
            }

            // 이 view의 Ok picking 요청마다 모음 pass와 결과 export다(49.4절 SP-RN2a).
            for (usize pick = 0; !hitProxyIds.IsNull() && pick < editorPicks.Size(); ++pick) {
                const EditorPickPlan& plan = editorPicks[pick];
                if (plan.status != EditorPickStatus::Ok ||
                    static_cast<usize>(plan.viewResult) != viewIndex) {
                    continue;
                }

                if (!editorPickOpen_) {
                    reportEditorPickMissing();
                    break;
                }

                if (editorPickIds.IsNull()) {
                    auto ids = UploadUintBuffer(graph, renderer_->EditorPickInstanceIds(),
                                                "EditorPickInstanceIds");
                    if (!ids) {
                        return Result<void>::Failure(ids.Error());
                    }

                    editorPickIds = ids.Value();
                }

                EditorPickPassInputs pickInputs;
                pickInputs.plan = &plan;
                pickInputs.hitProxyIds = hitProxyIds;
                pickInputs.hitProxySections = hitProxySections;
                pickInputs.hitProxyDepth = hitProxyDepth;
                pickInputs.instanceIds = editorPickIds;
                pickInputs.gpuRows = static_cast<uint32>(renderer_->EditorPickInstanceIds().Size() /
                                                         EditorPickInstanceIdWords);
                pickInputs.depthTransform =
                    ComputeInvDeviceZToWorldZTransform(view.view.viewToClipNoJitter);
                pickInputs.elementIds = view.hitProxyElementMax;
                pickInputs.frame = renderer_->FrameNumber();
                if (auto added = addEditorPickResult(pickInputs); !added) {
                    return added;
                }

                editorPickDone[pick] = 1;
            }
        }

        // 후처리 사슬(29장 RS6a–c): 장면 색 → 표시 색. 표시 대상이 있으면 그 스왑체인의 출력
        // 사각형에, 없으면 view 버퍼와 출력 사각형을 덮는 표시 색 텍스처에 쓴다. 노출 텍스처는 다음
        // 프레임 이력으로 export한다.
        if (!output.sceneColor.IsNull()) {
            if (!post_.ready) {
                if (auto opened = OpenPostChain(*allocator_, *shaders_, cache, post_); !opened) {
                    return opened;
                }
            }

            PostChainInputs post;
            post.sceneColor = output.sceneColor;
            post.sceneColorExtent =
                IntVec2(static_cast<int32>(depthDesc.width), static_cast<int32>(depthDesc.height));
            post.viewRectMin = view.view.viewRectMin;
            post.renderSize = view.view.renderSize;
            post.settings = &view.view.post;
            // gamma만 tone map(42.5a절 RN6a — UE PostProcessing 끔의 bGammaOnly)이다.
            post.gammaOnly = !view.view.postProcessing;
            post.alphaInvert = view.view.alphaInvert;
            post.preExposure = view.view.preExposure;
            post.exposureReadback = view.view.exposureReadback;
            // 지역 노출 대비 커브의 평균 장면 휘도(51.4.3절 PP1c1 — UE
            // View.GetLastAverageSceneLuminance, readback이 없는 view는 0이라 커브를 쓰지
            // 않는다)다.
            post.lastAverageSceneLuminance =
                view.view.exposureReadback
                    ? ExposureFeedbackOf(scene, view.view.id).lastAverageSceneLuminance
                    : 0.0f;
            // bloom setup의 지역 노출 적용(51.4.3절 PP1c2 — UE r.Bloom.ApplyLocalExposure), 처리
            // 해상도·축소 품질(51.4.6절 PP1f3 — UE r.PostProcessing.*), exposure fusion 목표
            // 휘도·단 수(51.4.4절 PP1d — UE r.LocalExposure.ExposureFusion.*), 가시화 방식·debug
            // type·휘도 배율(51.4.5절)이다. 렌더 lane은 CVar를 읽지 않는다(41.6c절 개정 606 —
            // 호스트가 프레임 설정으로 준다).
            FillPostChainSettings(renderer_->GetPostChainSettings(), post);
            // 지역 노출 가시화(51.4.5절 PP1e2 — UE show flag VisualizeLocalExposure,
            // r.LocalExposure.VisualizationMode — 사슬이 [0, 9]로 자른다)다.
            post.visualizeLocalExposure = view.view.visualizeLocalExposure;
            // HDR 가시화(51.4.5절 PP1e3 — UE show flag VisualizeHDR, r.EyeAdaptation.
            // VisualizeDebugType·VisualizeLuminanceScale)다. illuminance 계(51.4.5절 PP1e4 — UE
            // IsIlluminanceMeterSupportedByView)는 Deferred view이고 base pass 뒤 stamp가 계
            // 사각형을 흰 확산 표면으로 바꾼다.
            post.visualizeHdr = view.view.visualizeHdr;
            post.eyeAdaptation = view.view.eyeAdaptation;
            // illuminance 노출의 histogram 입력(51.4.6절 PP1f4 — 쓰지 않으면 null)이다.
            post.exposureIlluminance = output.exposureIlluminance;
            post.illuminanceMeter = view.view.renderPath == RenderPath::Deferred;
            // DOF 가시화(51.5.11절 PP2f — UE show flag VisualizeDOF)다. 값은 사슬을 넣는 동안만
            // 읽힌다.
            DepthOfFieldVisualization depthOfFieldVisualization;
            if (DepthOfFieldVisualized(view.view) && !view.skyLightCapture &&
                !view.reflectionCapture) {
                depthOfFieldVisualization = MakeDepthOfFieldVisualization(view.view);
                post.depthOfFieldVisualization = &depthOfFieldVisualization;
                post.sceneDepth = output.depth;
            }

            // 색 보정 가시화(51.8.7절 PP5b — UE show flag VisualizeColorGrading)다.
            post.visualizeColorGrading = ColorGradingVisualized(view.view) &&
                                         !view.skyLightCapture && !view.reflectionCapture;

            // 움직임 가시화(51.6.8절 PP3d·PP3e — UE show flag VisualizeMotionBlur·
            // VisualizeReprojection)다. 값은 사슬을 넣는 동안만 읽힌다.
            MotionBlurVisualization motionBlurVisualization;
            PostMotionVisualizationInputs motionVisualization;
            if (auto prepared =
                    PrepareMotionVisualization(graph, buffers, view, output,
                                               motionBlurVisualization, motionVisualization, post);
                !prepared) {
                return prepared;
            }

            // Polyte 시각화(Docs/Design/Polyte 6.5절)다. 값은 사슬을 넣는 동안만 읽힌다.
            PostPolyteVisualizationInputs polyteVisualization;
            PolyteFallbackRows polyteFallbacks(*allocator_);
            PolyteStatistics polyteStatistics;
            if (view.view.polyteVisualization != PolyteVisualization::None &&
                view.view.postProcessing && !view.skyLightCapture && !view.reflectionCapture) {
                if (polyteViews_.IsOpen()) {
                    polyteVisualization.pass = &polyteViews_.Visualizer();
                    polyteVisualization.frame = &sceneFrame;
                    PolyteVisualizeInputs& source = polyteVisualization.source;
                    source.mode = view.view.polyteVisualization;
                    source.drawn = &polyteDrawn;
                    source.view = &view.constants;
                    source.sections = polyteSections;
                    source.scene = instanceDataView.Value();
                    if (const PolyteBinding* const binding = polyte_.Binding();
                        binding != nullptr) {
                        source.pages = binding->pages;
                    }

                    polyteStatistics = PolyteStatisticsNow();
                    source.statistics = &polyteStatistics;
                    if (source.mode == PolyteVisualization::Fallback) {
                        const bool drawsPolyte = view.view.renderPath == RenderPath::Deferred &&
                                                 !view.view.wireframe && !view.view.lightmapDensity;
                        if (auto collected = CollectPolyteFallbacks(
                                {renderScene, gpuScene, &renderer_->Meshes(), &renderer_->Polyte(),
                                 view.MeshRows(), drawsPolyte,
                                 view.view.projection == ViewProjection::Perspective
                                     ? &view.view.cameraLocation
                                     : nullptr},
                                polyteFallbacks);
                            !collected) {
                            return collected;
                        }

                        source.fallbacks = &polyteFallbacks;
                    }

                    source.sceneDepth = output.depth;
                    source.depthOrigin = view.view.viewRectMin;
                    source.renderSize = view.view.renderSize;
                    post.polyteVisualization = &polyteVisualization;
                } else if (!polyteVisualizeReported_) {
                    polyteVisualizeReported_ = true;
                    Log::Warning(LogRenderer, "Polyte cannot be visualized: this device or its "
                                              "engine shader set has no Polyte shaders");
                }
            }

            // 표면 저장 시각화(Docs/Design/LayeredSurface 13장)다. 값은 사슬을 넣는 동안만 읽힌다.
            PostLayeredVisualizationInputs layeredVisualization;
            if (view.view.layeredVisualization != LayeredVisualization::None &&
                view.view.postProcessing && !view.skyLightCapture && !view.reflectionCapture) {
                const bool stored = !output.layeredSurface.IsNull() || !output.gbufferA.IsNull();
                if (layeredVisualize_.IsOpen() && stored) {
                    layeredVisualization.pass = &layeredVisualize_;
                    layeredVisualization.frame = &sceneFrame;
                    layeredVisualization.source = MakeLayeredVisualizeInputs(
                        view.view, output,
                        (view.constants.viewFlags & ViewFlagBakedLighting) != 0
                            ? view.constants.preExposure
                            : 0.0f);
                    post.layeredVisualization = &layeredVisualization;
                } else if (!layeredVisualizeReported_ && !view.view.IsViewModePass()) {
                    layeredVisualizeReported_ = true;
                    Log::Warning(LogRenderer, "Layered surfaces cannot be visualized: {Reason}",
                                 layeredVisualize_.IsOpen()
                                     ? "the view does not store surfaces (it needs the Deferred "
                                       "render path)"
                                     : "the engine shader set has no LayeredVisualizePixel shader "
                                       "(recook the engine shaders with the Deferred render path)");
                }
            }

            post.deltaTime = view.view.deltaTime;
            post.forceTarget = view.historyReset;
            post.outputRectMin = view.view.outputRectMin;
            post.outputSize = view.view.outputSize;
            post.frameIndex = view.view.frameIndex;
            // motion blur(51.6.7절 PP3c)다. 값은 사슬을 넣는 동안만 읽힌다.
            PostMotionBlurInputs motionBlurInputs;
            if (drawsMotionBlur) {
                motionBlurInputs.shaders = &motionBlur_;
                motionBlurInputs.shaderSet = shaders_;
                motionBlurInputs.view = &view.view;
                motionBlurInputs.depth = output.depth;
                motionBlurInputs.velocity = output.velocity;
                motionBlurInputs.clipToPrevClip = view.clipToPrevClip;
                motionBlurInputs.timeScale = view.motionBlurTime.timeScale;
                post.motionBlur = &motionBlurInputs;
            }

            // TAA·motion blur 뒤 AfterMotionBlur 합성(28.4.2절 RS5c3)이다.
            if (afterMotionBlurInPost) {
                post.afterMotionBlurTranslucency = afterMotionBlurColor;
            }

            post.passthroughTranslucencyAlpha =
                (view.constants.viewFlags & ViewFlagPrimitiveAlphaHoldout) != 0;

            // 노출 미터링 mask(51.4.2절 PP1b3 — UE AdaptationWeightTexture)다. Ready 2D 텍스처가
            // 아니면 mask 없이(가중 1) 측광하고 그 mask에 Warning을 한 번 남긴다(그 mask가 다시
            // 쓸 수 있게 되면 알림 표지를 비운다). import는 프레임의 다른 텍스처 import와 같은 표로
            // 한 번만 한다(같은 handle을 두 번 import하지 않는다 — 34장 규칙). 수동 노출은 측광하지
            // 않으므로 보지 않는다 — HDR 가시화가 histogram을 강제하면 그 histogram이 mask를
            // 읽는다(51.4.5절 PP1e3·PP1e4).
            const RenderTextureRef meterMask = view.view.post.autoExposureMeterMask;
            if (!meterMask.IsNull() &&
                (view.view.post.exposureMethod != AutoExposureMethod::Manual ||
                 view.view.visualizeHdr)) {
                auto mask =
                    ImportSettingTexture(device, handles, graph, importedTextures, meterMask);
                if (!mask) {
                    return Result<void>::Failure(mask.Error());
                }

                if (mask.Value().reason == nullptr) {
                    meterMaskReported_.Forget(meterMask);
                    post.meterMask = mask.Value().texture;
                } else if (meterMaskReported_.Report(meterMask)) {
                    Log::Warning(LogRenderer,
                                 "The auto exposure meter mask of view {Index} {Reason}; "
                                 "exposure is metered without the mask",
                                 view.view.id.slot.index, mask.Value().reason);
                }
            }

            // 렌즈·필름(51.7절 PP4)이다. 값은 사슬을 넣는 동안만 읽힌다.
            PostLensInputs lensInputs;
            if (auto prepared =
                    PrepareLens(device, handles, graph, importedTextures, view, lensInputs, post);
                !prepared) {
                return prepared;
            }

            // convolution bloom 입력(51.8.11절 PP5c)도 같다.
            PostConvolutionBloomInputs bloomInputs;
            BloomKernelKey bloomKey;
            if (auto prepared = PrepareBloom(device, handles, graph, importedTextures, buffers,
                                             view, bloomInputs, bloomKey, post);
                !prepared) {
                return prepared;
            }

            if (auto prepared = PrepareSmaa(graph, buffers, view, post); !prepared) {
                return prepared;
            }

            // 톤 매핑 LUT 입력(51.8절 PP5a)도 같다.
            PostColorInputs colorInputs;
            if (auto prepared =
                    PrepareColor(device, handles, graph, importedTextures, view, colorInputs, post);
                !prepared) {
                return prepared;
            }

            for (const ExposureEntry& entry : buffers.previousExposure) {
                if (entry.view == view.view.id) {
                    // SSR 시간 필터가 같은 handle을 이미 import했으면 그 텍스처다(34.2절 RS10c).
                    if (!importedExposure.IsNull() && importedExposureHandle == entry.handle) {
                        post.previousExposure = importedExposure;
                        continue;
                    }

                    auto previous = graph.ImportTexture(entry.handle, "PostExposurePrevious");
                    if (!previous) {
                        return Result<void>::Failure(previous.Error());
                    }

                    post.previousExposure = previous.Value();
                }
            }

            // TAA 입력(29.9절 RS6d1)이다. 외부 어댑터를 골랐으면(50.5절 UP1 7) 그 어댑터다.
            const TemporalUpscalerMethod temporalMethod =
                buffers.temporalUpscalerViews.MethodOf(view.view.id);
            post.scene = scene;
            post.view = view.view.id;
            if (view.view.temporalAA && temporalMethod != TemporalUpscalerMethod::Builtin) {
                post.temporalAdapter =
                    temporalUpscalers_[static_cast<uint32>(temporalMethod)].Get();
                // 어댑터 입력(50.6절 UP2c): 화각 반의 tan(x, y — 고르기가 직교 view를 원근만 받는
                // 어댑터에서 뺐다)이다.
                post.engineShaders = shaders_;
                post.nearPlane = static_cast<float>(view.view.nearPlane);
                post.tanHalfFov = Vec2(static_cast<float>(view.view.tanHalfFov[0]),
                                       static_cast<float>(view.view.tanHalfFov[1]));
                // RCAS 세기와 반투명 앞 장면 색(50.6절 UP2d)이다.
                post.upscalerSharpness = math::Clamp(view.view.post.upscalerSharpness, 0.0f, 1.0f);
                post.dlssModel = view.view.post.dlssModel;
                post.preTranslucencyColor = output.preTranslucencyColor;
                post.separateTranslucency = defersAfterDof ? afterDofColor : GraphTexture{};
                // 왜곡하지 않는 프레임에도 준다(앞 프레임의 이력이 왜곡됐을 수 있다).
                post.lensDistortionShaders = lensDistortion_.IsOpen() ? &lensDistortion_ : nullptr;
                post.visualizeSuperResolution = visualizesSuperResolution;
            }

            if (view.view.temporalAA) {
                post.temporal.depth = output.depth;
                post.temporal.velocity = output.velocity;
                if (responsiveStencilWritten && post.temporalAdapter == nullptr) {
                    auto stencil = stencilReadView(output.depth);
                    if (!stencil) {
                        return Result<void>::Failure(stencil.Error());
                    }

                    post.temporal.stencil = stencil.Value();
                }

                post.temporal.clipToPrevClip = view.clipToPrevClip;
                post.temporal.rotationalClipToPrevClip = view.rotationalClipToPrevClip;
                post.temporal.viewToClip = view.view.viewToClip;
                post.temporal.gbufferB = output.gbufferB;
                post.temporal.cameraLocation = view.view.cameraLocation;
                post.temporal.translatedWorldToClip = view.view.translatedWorldToClipNoJitter;
                post.temporal.clipToTranslatedWorld = view.view.clipToTranslatedWorldNoJitter;
                post.temporal.jitter = view.view.temporalJitter;
                post.temporal.reset = view.historyReset;
                // 노출 이력과 같은 항목이면(이어지는 프레임) 이미 import한 텍스처를 쓴다.
                post.temporal.exposure = post.previousExposure;
                for (const ExposureEntry& entry : buffers.temporalExposure) {
                    if (entry.view == view.view.id && post.temporal.exposure.IsNull()) {
                        // SSR 시간 필터가 같은 handle을 이미 import했으면 그 텍스처다(RS10c).
                        if (!importedExposure.IsNull() && importedExposureHandle == entry.handle) {
                            post.temporal.exposure = importedExposure;
                            continue;
                        }

                        auto exposure = graph.ImportTexture(entry.handle, "PostTemporalExposure");
                        if (!exposure) {
                            return Result<void>::Failure(exposure.Error());
                        }

                        post.temporal.exposure = exposure.Value();
                    }
                }

                for (const TemporalHistoryEntry& entry : buffers.previousTemporal) {
                    // 내장 TAA는 Builtin 항목만 읽는다(50.5절 UP1 5 — 어댑터 history는 어댑터 것).
                    if (entry.view == view.view.id &&
                        entry.method == TemporalUpscalerMethod::Builtin &&
                        post.temporalAdapter == nullptr) {
                        // SSR이 이미 import했으면 같은 그래프 텍스처를 쓴다(34.2절 RS10b).
                        GraphTexture imported = importedTemporalHistory;
                        if (imported.IsNull()) {
                            auto history = graph.ImportTexture(entry.handle, "PostTemporalHistory");
                            if (!history) {
                                return Result<void>::Failure(history.Error());
                            }

                            imported = history.Value();
                        }

                        post.temporal.history = imported;
                        post.temporal.historySize = entry.size;
                        post.temporal.historyPreExposure = entry.preExposure;
                    }
                }
            }

            // 출력 사각형을 표시 대상과 같은 좌표에 두는 표시 색 텍스처다.
            const graphics::PixelFormat displayFormat =
                DisplayOutputFormat(view.view.displayOutput);
            const auto createDisplayTexture = [&](const char* name) noexcept {
                const uint32 right =
                    static_cast<uint32>(view.view.outputRectMin.x + view.view.outputSize.x);
                const uint32 bottom =
                    static_cast<uint32>(view.view.outputRectMin.y + view.view.outputSize.y);
                graphics::TextureDesc displayDesc;
                displayDesc.width = math::Max(depthDesc.width, right);
                displayDesc.height = math::Max(depthDesc.height, bottom);
                displayDesc.format = displayFormat;
                displayDesc.usage = graphics::TextureUsage::RenderTarget;
                return graph.CreateTexture(displayDesc, name);
            };
            if (!view.view.outputTarget.IsNull()) {
                // view 출력 대상(41.6a절 RS14a — UE FSceneViewport 별도 렌더 타깃): import해 그
                // 출력 사각형에 쓰고 그래프 끝에 셰이더 읽기로 둔다(UI가 이어 읽는다). import
                // 쓰기는 culling root다. 이번 (프레임, 그래프)에 처음 쓰는 view가 지운다.
                if (outputTargetsFrame_ != renderer_->FrameNumber() ||
                    outputTargetsGraph_ != &graph) {
                    outputTargetsWritten_.Clear();
                    outputTargetsFrame_ = renderer_->FrameNumber();
                    outputTargetsGraph_ = &graph;
                }

                GraphTexture targetTexture{};
                for (const OutputTargetImport& entry : outputTargetsWritten_) {
                    if (entry.slot == view.view.outputTarget.slot) {
                        targetTexture = entry.texture;
                    }
                }

                const bool written = !targetTexture.IsNull();
                if (!written) {
                    GraphImportOptions targetImport;
                    targetImport.finalAccess = graphics::ResourceAccess::SrvGraphics;
                    // render target 에셋은 mip이 있을 수 있다(그리는 것은 mip 0이다).
                    if (auto resource = handles.Texture(RenderHandle{view.view.outputTarget.slot});
                        resource) {
                        if (auto shape = device.GetTextureSubresources(resource.Value()); shape) {
                            targetImport.mipLevels = shape.Value().mipLevels;
                            targetImport.slices = shape.Value().slices;
                        }
                    }

                    auto target = graph.ImportTexture(RenderHandle{view.view.outputTarget.slot},
                                                      "ViewOutputTarget", targetImport);
                    if (!target) {
                        Log::Error(LogRenderer,
                                   "View {Index}:{Generation} output target could not be "
                                   "imported: {Error}",
                                   view.view.id.slot.index, view.view.id.slot.generation,
                                   ErrorCodeName(target.Error()));
                        return Result<void>::Failure(target.Error());
                    }

                    targetTexture = target.Value();
                    if (auto pushed = outputTargetsWritten_.TryPushBack(
                            OutputTargetImport{view.view.outputTarget.slot, targetTexture});
                        !pushed) {
                        return pushed;
                    }
                }

                post.outputTexture = targetTexture;
                post.clearOutput = !written;
                post.clear = graphics::ClearColor{view.view.outputClear.r, view.view.outputClear.g,
                                                  view.view.outputClear.b, view.view.outputClear.a};
                output.displayColor = targetTexture;
            } else if (display != nullptr &&
                       (!display->swapChain.IsNull() || !display->texture.IsNull())) {
                if (!display->swapChain.IsNull() && !display->texture.IsNull()) {
                    Log::Error(LogRenderer,
                               "Renderer display target has both a swap chain and a texture; "
                               "give only one. The view is not displayed");
                    return Result<void>::Failure(ErrorCode::InvalidArgument);
                }

                if (display->format != displayFormat) {
                    Log::Error(LogRenderer,
                               "Renderer display target format {Format} is not the "
                               "post chain output format; the view is not displayed",
                               graphics::PixelFormatName(display->format));
                    return Result<void>::Failure(ErrorCode::InvalidArgument);
                }

                const IntVec2 outputMax = view.view.outputRectMin + view.view.outputSize;
                if (display->size != IntVec2(0, 0) &&
                    (view.view.outputRectMin.x < 0 || view.view.outputRectMin.y < 0 ||
                     outputMax.x > display->size.x || outputMax.y > display->size.y)) {
                    Log::Error(LogRenderer,
                               "Renderer view output rectangle ({MinX}, {MinY})-({MaxX}, {MaxY}) "
                               "is outside the {Width}x{Height} display target; the view is not "
                               "displayed",
                               view.view.outputRectMin.x, view.view.outputRectMin.y, outputMax.x,
                               outputMax.y, display->size.x, display->size.y);
                    return Result<void>::Failure(ErrorCode::InvalidArgument);
                }

                post.swapChain = display->swapChain;
                post.outputTexture = display->texture;
                post.clearOutput = !display->written;
                post.clear = display->clear;
                display->written = true;
                output.displayed = true;
            } else {
                auto displayColor = createDisplayTexture("DisplayColor");
                if (!displayColor) {
                    return Result<void>::Failure(displayColor.Error());
                }

                post.outputTexture = displayColor.Value();
                output.displayColor = displayColor.Value();
            }

            // 선택 외곽선을 그리는가다. 셰이더가 없으면 한 번 알린다.
            if (!editorSelectionCode.IsNull() && !selectionOutlineOpen_ &&
                !selectionOutlineMissingReported_) {
                selectionOutlineMissingReported_ = true;
                Log::Error(LogRenderer, "The engine shader set has no SelectionOutline shaders (an "
                                        "old cook); selected objects are not outlined");
            }

            const bool outline =
                !editorSelectionCode.IsNull() && selectionOutlineOpen_ && !output.depth.IsNull();

            // 렌즈 왜곡(51.7.5절 PP4c)은 시간 업스케일러가 하거나(54.8절 TS5c), 후처리 사슬부터
            // 편집·디버그 요소까지를 같은 좌표의 중간 텍스처에 그리게 하고 마지막에 그것을 왜곡해
            // 원래 대상에 쓴다.
            LensDistortionUses distortionUses;
            distortionUses.upscalerDistorts =
                post.temporalAdapter != nullptr &&
                temporalUpscalerAvailability_.methods[static_cast<uint32>(temporalMethod)]
                    .distortsLens;
            distortionUses.setting = view.view.post.superResolution.lensDistortion;
            distortionUses.selectionOutline = outline;
            distortionUses.simpleElements =
                (view.view.editorView &&
                 view.simpleElements.HasVertices(RenderSimpleElementCollection::Editor)) ||
                (ROCKS_DEBUG_DRAWING &&
                 view.simpleElements.HasVertices(RenderSimpleElementCollection::Debug));
            distortionUses.sceneVisualization =
                post.depthOfFieldVisualization != nullptr || post.motionVisualization != nullptr ||
                post.polyteVisualization != nullptr || post.layeredVisualization != nullptr;
            distortionUses.sceneMaterials =
                drawsPostMaterials && postMaterials.ReadsSceneAfterUpscale();
            const bool distortsInUpscaler =
                !distortion.lut.IsNull() && DistortsLensInUpscaler(distortionUses);
            const bool distortsLast = !distortion.lut.IsNull() && !distortsInUpscaler;
            const LensDistortionPlan historyDistortion =
                distortsInUpscaler ? distortion.plan : LensDistortionPlan{};
            if (distortsInUpscaler) {
                post.lensDistortion = distortion.plan;
                post.lensDistortionLut = distortion.lut;
            }

            LensDistortionInputs distortionInputs;
            if (distortsLast) {
                auto straight = createDisplayTexture("LensDistortionSceneColor");
                if (!straight) {
                    return Result<void>::Failure(straight.Error());
                }

                distortionInputs.sceneColor = straight.Value();
                distortionInputs.swapChain = post.swapChain;
                distortionInputs.outputTexture = post.outputTexture;
                distortionInputs.outputFormat = displayFormat;
                distortionInputs.clearOutput = post.clearOutput;
                distortionInputs.clear = post.clear;
                post.swapChain = graphics::SwapChainHandle{};
                post.outputTexture = straight.Value();
                post.clearOutput = true;
            }

            // 선택 외곽선(49.5절 SP-RN2b — UE PostProcessSelectionOutline: tone map 뒤, 편집 요소
            // 합성 앞)은 후처리 사슬 출력을 같은 좌표의 중간 텍스처로 돌리고 그것을 읽어 원래
            // 대상에 쓴다.
            SelectionOutlineInputs outlineInputs;
            if (outline) {
                outlineInputs.swapChain = post.swapChain;
                outlineInputs.outputTexture = post.outputTexture;
                outlineInputs.outputFormat = displayFormat;
                outlineInputs.clearOutput = post.clearOutput;
                outlineInputs.clear = post.clear;
                auto outlineColor = createDisplayTexture("SelectionOutlineSceneColor");
                if (!outlineColor) {
                    return Result<void>::Failure(outlineColor.Error());
                }

                outlineInputs.sceneColor = outlineColor.Value();
                post.swapChain = graphics::SwapChainHandle{};
                post.outputTexture = outlineColor.Value();
                post.clearOutput = true;
            }

            // 나머지 자리의 후처리 머티리얼(51.9.6절 PP6c)이다.
            if (drawsPostMaterials) {
                post.materials = &postMaterials;
            }

            // 렌더 통계의 글자(Docs/Design/VirtualTexture 9.1.5절)다. 화면을 그리는 view에만
            // 적는다.
            PostCanvasText overlayText;
            if (virtualTextures_.ShowsStatistics() && !view.skyLightCapture &&
                !view.reflectionCapture) {
                virtualTextures_.AddStatisticsText(device, scene, PostChainScreenSize(post),
                                                   overlayText);
                post.overlayText = &overlayText;
            }

            auto chain = AddPostChainPasses(graph, cache, post_, post);
            if (!chain) {
                return Result<void>::Failure(chain.Error());
            }

            if (auto kept =
                    KeepReprojectionColor(graph, buffers, retired, view.view.id, chain.Value());
                !kept) {
                return kept;
            }

            if (auto kept = KeepBloomKernel(graph, buffers, retired, view, bloomInputs, bloomKey,
                                            chain.Value());
                !kept) {
                return kept;
            }

            if (outline) {
                const LinearColor& selected = view.view.editorSelectionColor;
                const LinearColor& subdued = view.view.editorSubduedSelectionColor;
                outlineInputs.sceneDepth = output.depth;
                outlineInputs.selectionDepth = editorSelectionDepth;
                outlineInputs.selectionCode = editorSelectionCode;
                outlineInputs.outputRectMin = view.view.outputRectMin;
                outlineInputs.outputSize = EditorPickOutputSize(view.view);
                outlineInputs.viewRectMin = view.view.viewRectMin;
                outlineInputs.renderSize = view.view.renderSize;
                outlineInputs.selectionColor = {selected.r, selected.g, selected.b,
                                                view.view.editorSelectionHighlightIntensity};
                outlineInputs.subduedColor = {subdued.r, subdued.g, subdued.b, 0.0f};
                if (auto added = AddSelectionOutlinePass(graph, cache, *shaders_, selectionOutline_,
                                                         outlineInputs);
                    !added) {
                    return added;
                }

                ++lastFrameSelectionOutlines_;
                // 뒤 편집·디버그 요소 합성은 원래 대상에 쓴다.
                post.swapChain = outlineInputs.swapChain;
                post.outputTexture = outlineInputs.outputTexture;
            }

            // 단순 요소 합성(39.5b절 RS13b): PC9a(에디터 view의 편집 수집 — 가려진 World는 어둡게
            // dither) → PC9b(디버그 그리기 빌드의 디버그 수집 — 가려진 World는 버림), PostChain 뒤
            // 표시 대상의 출력 사각형이다.
            const auto composite = [&](RenderSimpleElementCollection collection, bool dither,
                                       uint32& passes) noexcept -> Result<void> {
                SimpleElementCompositeInputs compositeInputs;
                compositeInputs.vertices = &view.simpleElements;
                compositeInputs.collection = collection;
                compositeInputs.sceneDepth = output.depth;
                compositeInputs.swapChain = post.swapChain;
                compositeInputs.outputTexture = post.outputTexture;
                compositeInputs.outputFormat = displayFormat;
                compositeInputs.outputRectMin = view.view.outputRectMin;
                compositeInputs.outputSize =
                    view.view.outputSize.x > 0 && view.view.outputSize.y > 0 ? view.view.outputSize
                                                                             : view.view.renderSize;
                compositeInputs.viewRectMin = view.view.viewRectMin;
                compositeInputs.renderSize = view.view.renderSize;
                compositeInputs.sceneDepthJitter =
                    view.view.temporalAA ? view.view.temporalJitter : Vec2(0.0f, 0.0f);
                compositeInputs.occludedDither = dither;
                compositeInputs.groupMargin = SimpleElementGroupMargin(view.view);
                compositeInputs.textures = SimpleElementTextureSource{
                    &device, &handles, &importedTextures, &simpleSpriteFailedReports_};
                auto added = AddSimpleElementComposite(graph, cache, *shaders_, compositeInputs);
                if (!added) {
                    if (added.Error() != ErrorCode::NotFound) {
                        return Result<void>::Failure(added.Error());
                    }

                    if (!simpleElementShadersMissingReported_) {
                        simpleElementShadersMissingReported_ = true;
                        Log::Error(LogRenderer, "The engine shader set has no SimpleElement "
                                                "composite shaders (an old cook); composited "
                                                "simple elements are not drawn");
                    }

                    return Result<void>::Success();
                }

                passes += added.Value().composites;
                lastFrameElementGroupDepths_ += added.Value().groupDepths;
                return Result<void>::Success();
            };
            if (view.view.editorView) {
                if (auto added = composite(RenderSimpleElementCollection::Editor, true,
                                           lastFrameEditorComposites_);
                    !added) {
                    return added;
                }
            }

            if (ROCKS_DEBUG_DRAWING) {
                if (auto added = composite(RenderSimpleElementCollection::Debug, false,
                                           lastFrameDebugComposites_);
                    !added) {
                    return added;
                }
            }

            if (distortsLast) {
                distortionInputs.lut = distortion.lut;
                distortionInputs.lutSize = distortion.plan.lutSize;
                distortionInputs.outputRectMin = view.view.outputRectMin;
                distortionInputs.outputSize = EditorPickOutputSize(view.view);
                distortionInputs.method = view.view.post.upscaleMethod;
                // 알파를 내보내는 view에서만 화면 밖이 투명하다(반전이면 불투명 값이 0이다).
                distortionInputs.outsideAlpha =
                    view.view.post.propagateAlpha && !view.view.alphaInvert ? 0.0f : 1.0f;
                if (auto added = AddLensDistortionPass(graph, cache, *shaders_, lensDistortion_,
                                                       distortionInputs);
                    !added) {
                    return added;
                }

                post.swapChain = distortionInputs.swapChain;
                post.outputTexture = distortionInputs.outputTexture;
            }

            // 셰이더 print 그리기(52.12절 TLV7b1 — UE ShaderPrint::DrawView)다. 표시 대상에 가장
            // 마지막으로 그린다.
            if (!output.debugPrint.IsNull()) {
                DebugPrintDrawInputs printInputs;
                printInputs.swapChain = post.swapChain;
                printInputs.outputTexture = post.outputTexture;
                printInputs.outputFormat = displayFormat;
                printInputs.outputRectMin = view.view.outputRectMin;
                printInputs.outputSize = EditorPickOutputSize(view.view);
                printInputs.sceneDepth = output.depth;
                printInputs.viewRectMin = view.view.viewRectMin;
                printInputs.renderSize = view.view.renderSize;
                printInputs.sceneDepthJitter =
                    view.view.temporalAA ? view.view.temporalJitter : Vec2(0.0f, 0.0f);
                printInputs.translatedWorldToClip =
                    ToShaderMatrix(view.view.temporalAA ? view.view.translatedWorldToClipNoJitter
                                                        : view.view.translatedWorldToClip);
                if (auto added = AddDebugPrintDrawPasses(graph, cache, *shaders_, debugPrint_,
                                                         output.debugPrint, printInputs);
                    !added) {
                    return added;
                }
            }

            // 시간 AA가 아닌 Forward+ view에서 Forward+ SSR이 켜졌는가(34.2절 RS10d3 — UE
            // IsMobileSSREnabled: 설정, SSR 품질, 런타임 세기 ≠ 0, 반사 capture view 아님)다.
            const bool forwardSsrSceneColorHistory =
                !deferred && desc_.forwardScreenSpaceReflections && !view.view.temporalAA &&
                !view.reflectionCapture && desc_.forwardScreenSpaceReflectionIntensity != 0.0f &&
                SelectScreenSpaceReflectionQuality(view.view.post,
                                                   desc_.screenSpaceReflectionQuality) !=
                    ScreenSpaceReflectionQuality::Off;
            // Radia의 화면 추적도 지난 프레임의 장면 색을 읽는다(37.5m절 4).
            const bool sceneColorHistory =
                forwardSsrSceneColorHistory || ((radiaView || rayTracedReflections) &&
                                                !view.view.temporalAA && !view.reflectionCapture);

            auto exposureHandle = graph.ExportTexture(chain.Value().exposure);
            if (!exposureHandle) {
                return Result<void>::Failure(exposureHandle.Error());
            }

            if (auto pushed = buffers.latestExposure.TryPushBack(
                    ExposureEntry{view.view.id, exposureHandle.Value()});
                !pushed) {
                (void)retired.TryPushBack(exposureHandle.Value());
                return pushed;
            }

            // 노출 readback 판은 다음 AddScenePasses 시작에 요청한다(51.4.1절 PP1a).
            if (!chain.Value().exposureReadback.IsNull()) {
                auto boardHandle = graph.ExportTexture(chain.Value().exposureReadback);
                if (!boardHandle) {
                    return Result<void>::Failure(boardHandle.Error());
                }

                if (auto pushed = buffers.latestExposureReadback.TryPushBack(
                        ExposureEntry{view.view.id, boardHandle.Value()});
                    !pushed) {
                    (void)retired.TryPushBack(boardHandle.Value());
                    return pushed;
                }
            }

            if (!chain.Value().temporalHistory.IsNull()) {
                auto historyHandle = graph.ExportTexture(chain.Value().temporalHistory);
                if (!historyHandle) {
                    return Result<void>::Failure(historyHandle.Error());
                }

                if (auto pushed = buffers.latestTemporal.TryPushBack(TemporalHistoryEntry{
                        view.view.id, historyHandle.Value(), chain.Value().temporalHistorySize,
                        view.view.preExposure, IntVec2(0, 0), chain.Value().temporalHistorySize,
                        true, temporalMethod, historyDistortion});
                    !pushed) {
                    (void)retired.TryPushBack(historyHandle.Value());
                    return pushed;
                }
            } else if (sceneColorHistory) {
                // 시간 AA가 아닌 Forward+ SSR·Radia view는 후처리 입력 장면 색(TAA 자리)을
                // history로 둔다(34.2절 RS10d3 — UE PostProcessing.cpp:3484–3499 추출). 시험·진단이
                // 같은 장면 색을 export할 수 있어 복사본을 export한다.
                graphics::TextureDesc historyDesc;
                historyDesc.width = static_cast<uint32>(view.view.bufferSize.x);
                historyDesc.height = static_cast<uint32>(view.view.bufferSize.y);
                historyDesc.format = RendererSceneColorFormat;
                historyDesc.usage = graphics::TextureUsage::RenderTarget;
                auto history = graph.CreateTexture(historyDesc, "SceneColorHistory");
                if (!history) {
                    return Result<void>::Failure(history.Error());
                }

                const GraphTexture source = post.sceneColor;
                const GraphTexture target = history.Value();
                GraphPassAccesses copyAccesses(graph);
                copyAccesses.Texture(source, graphics::ResourceAccess::CopySource)
                    .Texture(target, graphics::ResourceAccess::CopyDestination);
                if (auto added = graph.AddPass(
                        SceneColorHistoryPassName, GraphPassKind::Copy, GraphPassFlags::None,
                        copyAccesses,
                        [source, target](GraphPassContext& pass) noexcept {
                            auto copied = pass.Commands().CopyTexture(pass.Texture(target),
                                                                      pass.Texture(source));
                            if (!copied) {
                                Log::Error(LogRenderer,
                                           "Renderer could not copy the scene color history for "
                                           "screen traces: {Error}",
                                           ErrorCodeName(copied.Error()));
                            }
                        });
                    !added) {
                    return Result<void>::Failure(added.Error());
                }

                if (auto reserved = retired.TryReserve(retired.Size() + 1); !reserved) {
                    return reserved;
                }

                auto historyHandle = graph.ExportTexture(target);
                if (!historyHandle) {
                    return Result<void>::Failure(historyHandle.Error());
                }

                if (auto pushed = buffers.latestTemporal.TryPushBack(TemporalHistoryEntry{
                        view.view.id, historyHandle.Value(), view.view.bufferSize,
                        view.view.preExposure, view.view.viewRectMin, view.view.renderSize, false,
                        TemporalUpscalerMethod::Builtin, LensDistortionPlan{}});
                    !pushed) {
                    (void)retired.TryPushBack(historyHandle.Value());
                    return pushed;
                }
            }

            // SSR 입력 자리의 머티리얼이 만든 색(51.9.6절 PP6c)은 다음 프레임 SSR이 추적한다.
            if (!chain.Value().screenSpaceReflectionInput.IsNull()) {
                auto inputHandle = graph.ExportTexture(chain.Value().screenSpaceReflectionInput);
                if (!inputHandle) {
                    return Result<void>::Failure(inputHandle.Error());
                }

                const PostMaterialRect& rect = chain.Value().screenSpaceReflectionInputRect;
                if (auto pushed = buffers.latestSsrInput.TryPushBack(TemporalHistoryEntry{
                        view.view.id, inputHandle.Value(), rect.extent, view.view.preExposure,
                        rect.min, rect.size, view.view.temporalAA, temporalMethod,
                        historyDistortion});
                    !pushed) {
                    (void)retired.TryPushBack(inputHandle.Value());
                    return pushed;
                }
            }

            output.postTemporalHistory = chain.Value().temporalHistory;
            output.postMotionBlurred = chain.Value().motionBlurred;
            output.postTranslucencyComposed = chain.Value().translucencyComposed;
            output.postHistogram = chain.Value().histogram;
            output.postHistogramRows = chain.Value().histogramRows;
            output.postExposure = chain.Value().exposure;
            output.postLut = chain.Value().lut;
            output.postBloom = chain.Value().bloom;
        }

        const IntVec2 hzbSize = finalHzb.size;
        auto furthestHandle = graph.ExportTexture(finalHzb.furthest);
        auto closestHandle = graph.ExportTexture(finalHzb.closest);
        if (!furthestHandle || !closestHandle) {
            return Result<void>::Failure(!furthestHandle ? furthestHandle.Error()
                                                         : closestHandle.Error());
        }

        if (auto pushed = buffers.latestHzb.TryPushBack(
                HzbEntry{view.view.id, RendererHzbHandles{furthestHandle.Value(),
                                                          closestHandle.Value(), hzbSize}});
            !pushed) {
            // 담지 못한 export handle은 주인이 회수하게 넘긴다(새지 않게).
            (void)retired.TryPushBack(furthestHandle.Value());
            (void)retired.TryPushBack(closestHandle.Value());
            return pushed;
        }

        output.hzbFurthest = finalHzb.furthest;
        output.hzbClosest = finalHzb.closest;
        if (auto pushed = outputs.TryPushBack(output); !pushed) {
            return pushed;
        }
    }

    // 결과를 만들지 못한 picking 요청(거부·hit proxy를 그리지 못한 view)은 헤더만 있는
    // 결과다(49.4절 SP-RN2a — 요청마다 결과 하나, 호스트가 기다리지 않게).
    for (usize pick = 0; pick < editorPicks.Size(); ++pick) {
        if (editorPickDone[pick] != 0) {
            continue;
        }

        if (!editorPickOpen_) {
            reportEditorPickMissing();
            break;
        }

        EditorPickPlan rejected = editorPicks[pick];
        if (rejected.status == EditorPickStatus::Ok) {
            Log::Warning(LogRenderer,
                         "Editor pick request {Request} gets a rejected result: its view drew no "
                         "hit proxy pass",
                         rejected.request.request);
            rejected.status = EditorPickStatus::Rejected;
        }

        EditorPickPassInputs pickInputs;
        pickInputs.plan = &rejected;
        pickInputs.frame = renderer_->FrameNumber();
        if (auto added = addEditorPickResult(pickInputs); !added) {
            return added;
        }
    }

    // 새로 만든 cube array는 다음 프레임에 이어 쓴다(옛 handle은 회수 — 30.3절 RS7b2).
    if (captureArray.created && captureArray.written) {
        // 옛 handle 둘의 자리를 먼저 잡아 export 뒤에는 실패하지 않게 한다.
        if (auto reserved = retired.TryReserve(retired.Size() + 3); !reserved) {
            return reserved;
        }

        auto exported = graph.ExportTexture(captureArray.array);
        if (!exported) {
            return Result<void>::Failure(exported.Error());
        }

        auto exportedBrightness =
            graph.ExportBuffer(captureArray.brightness, graphics::ResourceAccess::CopySource);
        if (!exportedBrightness) {
            (void)retired.TryPushBack(exported.Value());
            return Result<void>::Failure(exportedBrightness.Error());
        }

        if (!buffers.reflectionArray.IsNull()) {
            (void)retired.TryPushBack(buffers.reflectionArray);
        }

        if (!buffers.reflectionBrightness.IsNull()) {
            (void)retired.TryPushBack(buffers.reflectionBrightness);
        }

        buffers.reflectionArray = exported.Value();
        buffers.reflectionBrightness = exportedBrightness.Value();
        buffers.reflectionArrayCubes = captureArray.cubes;
        buffers.reflectionArraySize = renderer_->ReflectionCaptures().resolution;
    }

    return Result<void>::Success();
}

} // namespace rocks::render

#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Graphics/DeviceTypes.h>
#include <MaterialSchema/MaterialCollectionSignature.h>
#include <MaterialSchema/MaterialTextureKind.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/ShaderParameters.h>
#include <RenderBase/ShaderResourceMap.h>
#include <RenderBase/SharedConstantSlotMap.h>
#include <RenderBase/SharedConstantSlotTable.h>
#include <RenderBase/UiMaterialShaders.h>
#include <RenderData/PostSettings.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RendererFramePacket.h>
#include <RenderGraph/GraphTypes.h>
#include <Renderer/AmbientCubemapGpu.h>
#include <Renderer/AmbientOcclusionGpu.h>
#include <Renderer/ClothRecords.h>
#include <Renderer/LayeredGBufferResolveGpu.h>
#include <Renderer/LayeredRadiaSurfaceGpu.h>
#include <Renderer/LayeredRoughRefractionGpu.h>
#include <Renderer/LayeredSurfaceTargets.h>
#include <Renderer/CustomDepth.h>
#include <Renderer/CustomDepthGpu.h>
#include <Renderer/DebugPrintGpu.h>
#include <Renderer/DecalRendering.h>
#include <Renderer/DeferredLightingGpu.h>
#include <Renderer/ReadbackRing.h>
#include <Renderer/ScreenSpaceReflectionsGpu.h>
#include <Renderer/LightProfileAtlasGpu.h>
#include <Renderer/RectLightAtlasGpu.h>
#include <Renderer/SingleLayerWaterGpu.h>
#include <Renderer/SubsurfaceRecombineGpu.h>
#include <Renderer/SubsurfaceBurleyGpu.h>
#include <Renderer/SubsurfaceSeparableGpu.h>
#include <Renderer/SubsurfaceTilesGpu.h>
#include <Renderer/DistanceFieldGpu.h>
#include <Renderer/DistanceFieldVisualizeGpu.h>
#include <Renderer/GlobalDistanceFieldGpu.h>
#include <Renderer/PolyteGpu.h>
#include <Renderer/PolyteListGpu.h>
#include <Renderer/PolyteListRows.h>
#include <Renderer/PolyteStatistics.h>
#include <Renderer/PolyteTessellateGpu.h>
#include <Renderer/PolyteViewGpu.h>
#include <Renderer/RendererVirtualShadowsGpu.h>
#include <Renderer/DistortionGpu.h>
#include <Renderer/EditorPickGpu.h>
#include <Renderer/ExposureIlluminanceGpu.h>
#include <Renderer/HeightFogGpu.h>
#include <Renderer/VolumetricCloudGpu.h>
#include <Renderer/VolumetricCloudShadow.h>
#include <Renderer/VolumetricFogGpu.h>
#include <Renderer/LightShaftGpu.h>
#include <Renderer/IndirectLighting.h>
#include <Renderer/RadiaCardPlacementGpu.h>
#include <Renderer/RadiaGatherHistory.h>
#include <Renderer/RadiaLightingGpu.h>
#include <Renderer/RadiaHitLightingGpu.h>
#include <Renderer/RadiaProbeGpu.h>
#include <Renderer/RadiaReflectionGpu.h>
#include <Renderer/RadiaTranslucencyGpu.h>
#include <Renderer/RadiaWorldProbeGpu.h>
#include <Renderer/RadiaSceneGpu.h>
#include <Renderer/RadiaSurfaceGpu.h>
#include <Renderer/RadiaVisualizeGpu.h>
#include <Renderer/RayDecalGpu.h>
#include <Renderer/RayHitGatherGpu.h>
#include <Renderer/RaySceneGpu.h>
#include <Renderer/RaySceneSettings.h>
#include <Renderer/RaySceneVisualizeGpu.h>
#include <Renderer/RayShadowGpu.h>
#include <Renderer/RayShadowHistory.h>
#include <Renderer/RayTracedGiGpu.h>
#include <Renderer/PathTracingGpu.h>
#include <Renderer/PathTracingHistory.h>
#include <Renderer/SceneColorCopyGpu.h>
#include <Renderer/ShadowSetup.h>
#include <Renderer/SkyAtmosphereGpu.h>
#include <Renderer/TerrainBindingSlots.h>
#include <Renderer/TerrainDrawItem.h>
#include <Renderer/TerrainDrawRecord.h>
#include <Renderer/TerrainRecordFailure.h>
#include <Renderer/TerrainGeometryCache.h>
#include <Renderer/TerrainRayGridCache.h>
#include <Renderer/SkyLightGpu.h>
#include <Renderer/StaticAmbientOcclusionGpu.h>
#include <Renderer/StationaryLightOverlapGpu.h>
#include <Renderer/SkyLightTimeSlice.h>
#include <Renderer/SlottedCompute.h>
#include <Renderer/SparseVolumeTextureGpu.h>
#include <Renderer/SparseVolumeTextureStreaming.h>
#include <Renderer/SpecularProfileAtlasGpu.h>
#include <Renderer/SubsurfaceProfileAtlasCache.h>
#include <Renderer/ToonProfileAtlasGpu.h>
#include <Renderer/TemporalUpscalerAdapter.h>
#include <Renderer/TemporalUpscalerSelection.h>
#include <Renderer/TemporalUpscalerViewStates.h>
#include <Renderer/TextureReportSet.h>
#include <Renderer/TranslucencyComposeGpu.h>
#include <Renderer/TranslucencyComposition.h>
#include <Renderer/TranslucentHoldoutGpu.h>
#include <Renderer/TranslucencyLightingVolumeGpu.h>
#include <Renderer/TerrainVoxelsGpu.h>
#include <Renderer/TranslucencyLightingVolumeDebugGpu.h>
#include <Renderer/TranslucencyLightingVolumeVisualizeGpu.h>
#include <Renderer/VoxelConeTracingGpu.h>
#include <Renderer/DrawItemKey.h>
#include <Renderer/InstanceBatches.h>
#include <Renderer/InstanceCullingGpu.h>
#include <Renderer/LensDistortionGpu.h>
#include <Renderer/LightGridFeedback.h>
#include <Renderer/LightGridGpu.h>
#include <Renderer/MotionVectorOffsetGpu.h>
#include <Renderer/MsaaResolveGpu.h>
#include <Renderer/PostChainGpu.h>
#include <Renderer/PostDepthOfFieldGpu.h>
#include <Renderer/PostExposureReadback.h>
#include <Renderer/PostMotionBlurGpu.h>
#include <Renderer/RenderMaterialTable.h>
#include <Renderer/RenderSparseVolumeTextureTable.h>
#include <Renderer/RenderTargetDrawOrder.h>
#include <Renderer/RenderTargetDrawResult.h>
#include <Renderer/RuntimeVirtualTextureGpu.h>
#include <RendererShaders/VirtualTextureShaderTypes.h>
#include <Renderer/StaticLightingBindingSlots.h>
#include <Renderer/StaticShadowCaps.h>
#include <Renderer/VolumeLightmapGpu.h>
#include <Renderer/LightmapTexelBuffer.h>
#include <Renderer/VirtualShadowReads.h>
#include <Renderer/VolumeLightmapSamplesGpu.h>
#include <Renderer/VolumeLightmapUploadPlan.h>
#include <ShaderCore/ShaderType.h>

// 렌더러의 렌더 lane GPU 쪽이다(Docs/Design/Renderer 22.9.2절 RS0a2d, 23.5절 RS0b3). Renderer(CPU
// 테이블)가 만든 장면·view 결과로 장면마다 GPU Scene 버퍼를 올리고(UploadScene) 그래프에 장면
// pass(depth prepass·velocity·base pass·HZB)를 더한다(AddScenePasses). 렌더 lane 처리기가
// OnLaneStart에서 Open, 프레임마다 Renderer::ApplyFrame 뒤 UploadScene과 AddScenePasses,
// OnLaneStop에서 Close를 부른다. 렌더 lane 처리기와 독립이다(장치·handle 테이블·그래프·파이프라인
// 캐시를 인자로 받는다).
//
// handle 회수: 장면 GPU Scene 버퍼 handle은 이 객체가 handle 테이블에 잇고(Reserve·BindBuffer),
// 버릴 때는 회수할 handle을 돌려준다(RemoveScene·Close의 retired). 주인이 lane Retire(lane이 있을
// 때) 또는 BeginRetire·ReleaseRetiredResource·GPU 완료 뒤 Remove(lane 없는 도구·시험)로 회수한다.
//
// 사용 예(렌더 lane 프레임 — 장면 하나):
//   (void)renderer.ApplyFrame(packet, context.FrameNumber());
//   (void)gpu.UploadScene(device, handles, packet.scene);
//   Array<render::RendererSceneOutput> outputs(allocator);
//   (void)gpu.AddScenePasses(device, handles, graph, cache, packet.scene, outputs);
//
// 스레드: 렌더 lane(장치 소유 스레드) 전용이다.
namespace rocks::graphics {

class Device;

} // namespace rocks::graphics

namespace rocks::render {

struct RayTerrainGeometry;
struct MaterialVertexLayout;
struct SurfaceTraceRange;
struct MaterialTextureBinding;
struct MaterialPagedTextureBinding;
class GraphPassAccesses;

class BuiltinResources;
class GpuScene;
class PathTracingDenoiserRegistry;
class Renderer;
class TemporalUpscalerRegistry;
struct RenderViewResult;
struct RendererSystemSettings;
struct ShadowFrame;
class RenderGraph;
class RenderHandleTable;
class RenderLane;
class DeclaredTextures;
class ImportedTextures;
struct ImportedBuffer;
struct DrawBatch;
struct MaterialDraw;
struct RenderMeshSection;
class GraphPassAccesses;
class RenderTerrainTable;
struct MorphFrameData;
namespace polyte_bins {
struct ComputeDraw;
struct Draw;
struct TilePassInputs;
} // namespace polyte_bins
struct RenderMesh;
class RenderScene;
struct MeshPassParameters;
struct SystemTextureResources;
struct VirtualShadowViewFrame;
class SharedConstantBindings;
class ShaderSet;

// 장면 깊이·스텐실 형식 후보다(7.1절 테이블, PixelFormat 10절 — 능력 질의로 앞부터 고른다, UE
// D3D12·Vulkan 기본과 같은 순서, reversed-Z clear 0·스텐실 clear 0).
// RendererGpu::SceneDepthFormat이 고른 값이다.
inline constexpr graphics::PixelFormat RendererSceneDepthFormats[] = {
    graphics::PixelFormat::D32FloatS8Uint, graphics::PixelFormat::D24UnormS8Uint};
// 장면 스텐실의 decal 수신 bit다(UE STENCIL_RECEIVE_DECAL_BIT_ID 7 — 30.5절 RS7d0). base pass가
// decal을 받는 인스턴스에 쓰고 decal pass가 읽는다.
inline constexpr uint8 RendererStencilReceiveDecal = 1u << 7;
// 장면 스텐실의 responsive AA bit다(UE STENCIL_TEMPORAL_RESPONSIVE_AA_BIT_ID 3 — 53.8절).
// responsiveAntialiasing 반투명이 쓰고 TAA가 읽는다(PostTemporalAA.rsf TemporalResponsiveStencil과
// 같은 값).
inline constexpr uint8 RendererStencilResponsiveAA = 1u << 3;

// velocity 형식이다(22.9절 테이블·54.1절 5). clear 값은 (RendererVelocityNotWrittenMarker, 0, 0,
// 0)이다. RGBA16Float의 z는 깊이 비, w는 화소 표시다. OpenGL ES는 RG16Float다(그것을 읽는 temporal
// super resolution이 없다). 이종 볼륨이 image로 쓰므로 장치 능력이 아니라 backend로 정한다.
constexpr graphics::PixelFormat RendererSceneVelocityFormatOf(graphics::Backend backend) noexcept {
    return backend == graphics::Backend::OpenGL ? graphics::PixelFormat::RG16Float
                                                : graphics::PixelFormat::RGBA16Float;
}

// velocity 인코딩 값이다(C++ 소비자용 — 셰이더 공용 Shared/VelocityLayout.h와 같은 값임을
// RendererGpu.cpp가 static_assert로 묶는다, 22.9절 RA8). 쓰지 않은 표본은 x = 마커(half 최댓값),
// y = 0이고(소비자는 x ≥ 마커면 카메라 이동분만 쓴다), 쓴 표본은 (이전 − 현재) viewport UV를
// 성분마다 [−MaxMagnitude, MaxMagnitude]로 자른 값이며 clip w는 MinClipW 아래로 내리지 않는다.
inline constexpr float RendererVelocityNotWrittenMarker = 65504.0f;
// 시험 호스트(RendererGpuDesc::exportCaptureFaces)가 받는 실시간 sky light capture 구름 추적 face다
// (44.5f절 VC6d2 — ReflectionCaptureFaceRotation 순 +X, 수평을 보는 face: 지평선 쪽 먼 구름이
// 공중 원근을 분명히 받는다).
inline constexpr uint32 SkyCloudCaptureExportFace = 0;
inline constexpr float RendererVelocityMaxMagnitude = 2.0f;
inline constexpr float RendererVelocityMinClipW = 1.0e-6f;

// 장면 색 형식이다(23.5절 RB5 — clear (0, 0, 0, 1), base pass가 emissive × preExposure를 쓴다).
inline constexpr graphics::PixelFormat RendererSceneColorFormat =
    graphics::PixelFormat::RGBA16Float;
// 장면 색 clear 값이다(base pass와 MSAA 색 resolve 대상 — view 사각형 밖이 두 경로에서 같다,
// 31.9절 RS8b2). 알파는 배경 보임 1이다(46.4절 HO1 — UE FClearValueBinding::Black: 불투명 pass가
// 0을 쓰고 반투명이 덮은 만큼 줄인다).
inline constexpr graphics::ClearColor RendererSceneColorClear{0.0f, 0.0f, 0.0f, 1.0f};
// 굴절 누적 텍스처 형식이다(28.4절 RS5c — UE PF_FloatRGBA, offset 양수부·음수부).
inline constexpr graphics::PixelFormat RendererDistortionFormat =
    graphics::PixelFormat::RGBA16Float;
// 물체별 반투명 그림자 atlas 형식이다(52.12절 TLV6c2 — UE PF_FloatRGBA 두 장, Fourier 계수는 음수도
// 된다 — Rocks는 두 면을 한 2D 배열의 층 2·atlas + 면에 담는다).
inline constexpr graphics::PixelFormat TranslucentShadowAtlasFormat =
    graphics::PixelFormat::RGBA16Float;
// GBuffer A·B·C 형식이다(25.3절 — UE r.GBufferFormat 1, Renderer/GBufferEncoding.h 배치). 모두
// 0으로 지운다(A = 0·B.a = Unlit — 조명 pass가 건너뛴다).
inline constexpr graphics::PixelFormat RendererGBufferAFormat = graphics::PixelFormat::RGB10A2Unorm;
inline constexpr graphics::PixelFormat RendererGBufferBFormat = graphics::PixelFormat::RGBA8Unorm;
inline constexpr graphics::PixelFormat RendererGBufferCFormat =
    graphics::PixelFormat::RGBA8UnormSrgb;
// GBuffer D 형식이다(32.3절 RS9a1 — UE GBT_Unorm_8_8_8_8, Renderer/GBufferEncoding.h 배치). 0으로
// 지운다(D를 쓰지 않는 그리기는 쓰기 mask 0이라 0이 남는다). GBuffer base pass의 MRT 번호다.
inline constexpr graphics::PixelFormat RendererGBufferDFormat = graphics::PixelFormat::RGBA8Unorm;
inline constexpr uint32 RendererGBufferDTarget = 4;
// GBuffer E(구운 그림자 채널 넷 — 30.6.7절 RS7e2b)다. D와 형식·크기가 같아 한 텍스처 배열의 두
// 층이다. Deferred 조명 pass가 텍스처 한 자리로 둘을 읽는다(GLES 단계당 16장). E가 있는 view는 D
// 층도 있다.
inline constexpr uint32 RendererGBufferETarget = 5;
inline constexpr uint32 GBufferCustomDataLayer = 0;
inline constexpr uint32 GBufferStaticShadowLayer = 1;

// GBuffer D 그리기 거부 원인 bit다(32.3절 RS9a1): 형식에 그 머티리얼의 GBuffer pass가 없음(GLES
// MRT 4 — 결정 RN4), 장치에 타깃별 쓰기 mask 없음, D가 없는 pass에 D를 쓰는 PS.
inline constexpr uint8 GBufferDrawFailureNoPass = 1u << 0;
inline constexpr uint8 GBufferDrawFailureNoIndependentBlend = 1u << 1;
inline constexpr uint8 GBufferDrawFailureMissingTarget = 1u << 2;

// 머티리얼 하나의 GBuffer base pass 그리기 거부 원인(GBufferDrawFailure* 하나, 0이면 그린다)이다.
// noGBufferPass는 형식에 그 머티리얼의 GBuffer pass가 없음, writesD는 GBuffer PS가 D를 쓰는가(PS
// binding layout renderTargetMask bit RendererGBufferDTarget), passHasD는 view의 base pass에 D가
// 붙었는가, independentBlend는 장치의 타깃별 쓰기 mask 기능이다. 원인은 그 순서로 먼저 맞는 것
// 하나다. 예: GBufferDrawFailureOf(false, true, false, true) == GBufferDrawFailureMissingTarget.
ROCKS_RENDERER_API uint8 GBufferDrawFailureOf(bool noGBufferPass, bool writesD, bool passHasD,
                                              bool independentBlend) noexcept;

// GBuffer base pass에 붙는 선택 색 타깃이다. staticShadow면 customData도 참이다(번호가 고정이다).
struct GBufferOptionalTargets {
    // D(32.3절 RS9a1)다.
    bool customData = false;
    // E(30.6.7절 RS7e2b)다.
    bool staticShadow = false;
};

// base pass 파이프라인의 색 타깃(수·형식)과 GBuffer D·E 쓰기 mask를 채운다(25.4절·32.3절·30.6.7절):
// Forward+는 장면 색 하나, Deferred(gbuffer)는 장면 색과 GBuffer A·B·C, 그 뒤가 attached의 D·E다.
// 붙은 타깃을 쓰지 않는 PS(written의 칸이 거짓)는 그 쓰기 mask가 None이다(지운 값이 남는다 — 같은
// pass의 파이프라인들이 mask로 갈린다). 다른 칸은 바꾸지 않는다.
ROCKS_RENDERER_API void SetBasePassColorTargets(graphics::PipelineDesc& state, bool gbuffer,
                                                GBufferOptionalTargets attached,
                                                GBufferOptionalTargets written) noexcept;

// 머티리얼이 렌더러와 다른 ClearCoat 아래 법선 설정으로 컴파일됐는가(32.4절 RS9a2 — traits
// clearCoatBottomNormal은 ClearCoat를 내는 머티리얼만 설정 값이다). 참이면 그 머티리얼을 그리지
// 않는다(GBuffer D 인코딩·조명 식이 엔진 셰이더와 갈린다 — 대체 없음, 준비 때 Error 한 번). 예:
// ClearCoat 머티리얼을 끔으로 쿠킹하고 렌더러가 켬이면 참, DefaultLit 머티리얼은 늘 거짓.
ROCKS_RENDERER_API bool
ClearCoatBottomNormalMismatch(const material::MaterialShaderTraitsFixed& traits,
                              bool rendererClearCoatBottomNormal) noexcept;

// 머티리얼이 렌더러와 다른 Eye 홍채 법선 설정으로 컴파일됐는가(32.10.4절 RS9b5b — traits
// irisNormal은 Eye를 내는 머티리얼만 설정 값이다). 참이면 그 머티리얼을 그리지 않는다(ClearCoat와
// 같은 규칙).
ROCKS_RENDERER_API bool IrisNormalMismatch(const material::MaterialShaderTraitsFixed& traits,
                                           bool rendererIrisNormal) noexcept;

// 머티리얼이 렌더러와 다른 Forward+ screen-space 반사 설정으로 컴파일됐는가(34.2절 RS10d — traits
// forwardScreenSpaceReflections가 None이면 설정을 읽지 않은 머티리얼이라 늘 거짓). 참이면 그
// 머티리얼을 그리지 않는다(ClearCoat와 같은 규칙 — base pass 자원 배치가 갈린다).
ROCKS_RENDERER_API bool
ForwardScreenSpaceReflectionsMismatch(const material::MaterialShaderTraitsFixed& traits,
                                      bool rendererForwardScreenSpaceReflections) noexcept;
// DBuffer A·B·C 형식과 clear 값이다(30.5절 DBuffer 자원 — UE DBufferTextures.cpp: A sRGB 색,
// B 법선 × 0.5 + 128/255, C metallic·specular·roughness, alpha는 1 − 누적 opacity). clear 값은
// 표면을 바꾸지 않는 값이다(alpha 1).
inline constexpr graphics::PixelFormat RendererDBufferAFormat =
    graphics::PixelFormat::RGBA8UnormSrgb;
inline constexpr graphics::PixelFormat RendererDBufferBFormat = graphics::PixelFormat::RGBA8Unorm;
inline constexpr graphics::PixelFormat RendererDBufferCFormat = graphics::PixelFormat::RGBA8Unorm;
inline constexpr float RendererDBufferNormalZero = 128.0f / 255.0f;
inline constexpr graphics::ClearColor RendererDBufferAClear{0.0f, 0.0f, 0.0f, 1.0f};
inline constexpr graphics::ClearColor RendererDBufferBClear{
    RendererDBufferNormalZero, RendererDBufferNormalZero, RendererDBufferNormalZero, 1.0f};
inline constexpr graphics::ClearColor RendererDBufferCClear{0.0f, 0.0f, 0.0f, 1.0f};
// 그림자 atlas 형식이다(26.4절 — 보통 Z 선형 깊이, clear 1, LessEqual).
inline constexpr graphics::PixelFormat RendererShadowAtlasFormat = graphics::PixelFormat::D16Unorm;
// 편집 hit proxy(GPU Scene 행 + 1)와 선택 코드의 대상 형식이다(49.4·49.5절).
inline constexpr graphics::PixelFormat RendererHitProxyFormat = graphics::PixelFormat::RGBA8Unorm;
inline constexpr graphics::PixelFormat RendererEditorSelectionFormat =
    graphics::PixelFormat::R8Unorm;

// 그림자 atlas 표본 샘플러다(26.7절 — UE TStaticSamplerState<SF_Point, AM_Clamp>): Gather는 필터를
// 무시하고, GLES 깊이 형식은 비교 없이 선형 필터면 불완전 텍스처다.
constexpr graphics::SamplerDesc RendererShadowAtlasSampler() noexcept {
    graphics::SamplerDesc sampler;
    sampler.filter = graphics::Filter::Point;
    sampler.addressU = graphics::AddressMode::Clamp;
    sampler.addressV = graphics::AddressMode::Clamp;
    sampler.addressW = graphics::AddressMode::Clamp;
    return sampler;
}

// 물체별 반투명 그림자 atlas의 짝 샘플러다(52.12절 TLV6c3 — bilinear, 세 축 clamp, UE
// Transmission0Sampler). 예: parameters->translucentShadow.atlas.sampler =
// SamplerOverride::Of(TranslucentShadowAtlasSampler()).
constexpr graphics::SamplerDesc TranslucentShadowAtlasSampler() noexcept {
    graphics::SamplerDesc sampler;
    sampler.filter = graphics::Filter::Bilinear;
    sampler.addressU = graphics::AddressMode::Clamp;
    sampler.addressV = graphics::AddressMode::Clamp;
    sampler.addressW = graphics::AddressMode::Clamp;
    return sampler;
}

// HZB 크기다(22.9.1절 — UE SceneTextureReductions.cpp:136–138): 축마다 renderSize를 2의
// 거듭제곱으로 올린 뒤 절반(최소 1).
ROCKS_RENDERER_API IntVec2 HzbSizeFor(IntVec2 renderSize) noexcept;

// HZB mip 수다: max(floor(log2(max(x, y))), 1)(UE SceneTextureReductions.cpp:140).
ROCKS_RENDERER_API uint32 HzbMipCountFor(IntVec2 hzbSize) noexcept;

// view 하나의 장면 pass 결과다(Renderer::Views() 순서). depth·velocity는 view의 bufferSize이고
// 그리는 영역은 viewRectMin + renderSize다. depth는 밖이 clear 값 0이다. velocity는 움직인
// 인스턴스의 표본만 (이전 − 현재) viewport UV이고 나머지(밖·정지·teleport)는 마커
// (VelocityNotWrittenMarker, 0)다. historyReset view(처음·cut·빠진 프레임)는 velocity가 null이다
// (소비자는 깊이와 이전 view 행렬로 카메라 이동분만 쓴다 — 22.9절 RA8). hzbFurthest·hzbClosest는
// view 사각형 깊이의 피라미드(HzbSizeFor·HzbMipCountFor, R16Float 또는 R32Float — 22.9.1절)이고
// 매 프레임 만든다. sceneColor는 base pass 결과(RendererSceneColorFormat, view의 bufferSize, 밖은
// clear 0 — 23.5절)이고 Project 셰이더 집합 없이 열었으면 null이다.
struct RendererSceneOutput {
    ViewId view;
    GraphTexture depth;
    GraphTexture velocity;
    GraphTexture hzbFurthest;
    GraphTexture hzbClosest;
    GraphTexture sceneColor;
    // GPU 광원 데이터와 light grid 버퍼(24.4절 RS1c2 — LightGridGraphOutput)다.
    GraphBuffer lightData{};
    GraphBuffer lightGrid{};
    // Deferred view의 GBuffer A·B·C다(25.4절 RS2b — Forward+ view·머티리얼 pass가 없으면 비어
    // 있다).
    GraphTexture gbufferA{};
    GraphTexture gbufferB{};
    GraphTexture gbufferC{};
    // Deferred view의 GBuffer D다(32.3절 RS9a1 — 그 view의 GBuffer PS 가운데 D를 쓰는 것이 있을
    // 때만, 아니면 비어 있다).
    GraphTexture gbufferD{};
    // Deferred view의 표면 저장 방식과 다층 저장일 때의 화소 데이터(R32Uint 배열)·최상층
    // 데이터(R32Uint)다(LayeredSurface 8.6절 — GBuffer 저장이면 비어 있다). 다층 저장이면 base pass
    // 바로 뒤의 해독 pass가 GBuffer A–D를 채운다(8.7절).
    DeferredStorage deferredStorage = DeferredStorage::None;
    GraphTexture layeredSurface{};
    GraphTexture layeredTopLayer{};
    // 여러 겹 화소를 낼 수 있는 머티리얼이 view에 있는가다. 없으면 closure 조명 pass를 넣지 않는다.
    bool layeredClosures = false;
    // 다층 저장의 화소당 단어 수와, 화소 하나가 가질 수 있는 closure 수다.
    uint32 layeredWords = 0;
    uint32 layeredClosureCount = 1;
    // 거친 굴절을 켠 view(LayeredSurface 11.2절)의 최상층 빛(RendererSceneColorFormat — 거친 굴절
    // 화소만 0이 아니다)과 흐리기 전 장면 색이다. 여러 겹 화소가 없거나 끄면 비어 있다.
    GraphTexture layeredTopLight{};
    GraphTexture sceneColorBeforeRoughRefraction{};
    // view shading model mask다(32.6.13절 RS9b2b — UE ShadingModelMaskInView): Deferred view에서
    // GBuffer base pass가 그리는 머티리얼의 shading model 비트 OR, Forward+ view·머티리얼 pass가
    // 없으면 0이다.
    uint32 shadingModelMask = 0;
    // GBuffer D 층 0에 커스텀 데이터를 쓰는 묶음이 있는가다. 구운 그림자(E)만으로 D가 생긴 view는
    // 거짓이다(30.6.7절 RS7e2b).
    bool gbufferCustomData = false;
    // 구운 그림자를 담는가다. GBuffer 저장이면 D의 끝 층, 다층 저장이면 화소 데이터의 끝 장이다.
    bool gbufferStaticShadow = false;
    // Deferred 직접광에 DefaultLit 전용 PS를 썼는가다(43.5b절 BW2 — 시험·진단).
    bool deferredLightingDefaultLit = false;
    // Toon 픽셀의 조명·반사 합성 pass를 넣었는가다(ToonShading 6.5절 — 시험·진단).
    bool deferredToonLighting = false;
    // 재합성 전 SceneColor다(32.6.13절 RS9b2b — 재합성 pass가 있는 view만, 알파 = 산란 휘도 ×
    // preExposure). 재합성이 있으면 sceneColor는 재합성 결과(새 텍스처)다.
    GraphTexture sceneColorBeforeSubsurface{};
    // 재합성 pass가 쓴 모드다(32.8.5절 RS9b3c — 시험·진단): 산란 결과가 있으면 view 모드(FullRes·
    // HalfRes), 없으면 Bypass다. 재합성 pass가 없는 view도 Bypass다.
    SubsurfaceMode subsurfaceRecombineMode = SubsurfaceMode::Bypass;
    // 화면 공간 산란 타일 분류 결과(32.8.3절 RS9b3a — 산란 모드가 FullRes·HalfRes인 view만,
    // 시험·진단이 export해 읽는다)다: 타일 차원, 마커·목록·개수·간접 dispatch 인자(R32Uint)다.
    IntVec2 subsurfaceTileDimension{};
    GraphBuffer subsurfaceTileFlags{};
    GraphBuffer subsurfaceTileLists{};
    GraphBuffer subsurfaceTileCounts{};
    GraphBuffer subsurfaceTileDispatch{};
    // 화면 공간 산란 setup·분리형 결과(32.8.4절 RS9b3b — 타일 분류가 있는 view만, 산란 extent
    // RGBA16Float)다: Setup, 가로 결과 SubpassOne, 세로 결과·passthrough SubpassTwo다.
    GraphTexture subsurfaceSetup{};
    GraphTexture subsurfaceSubpassOne{};
    GraphTexture subsurfaceSubpassTwo{};
    // Burley AFIS 갈래 결과(32.9절 RS9b4 — 강제 분리형이 아닌 view만)다: Setup mip 수(강제 분리형은
    // 1), 타일 종류 OR(R32Uint), profile id cache(R32Uint — cache 끔이면 1×1), 새 품질
    // history(RGBA16Float — 렌더러가 다음 프레임 입력으로 export한다, 읽기는
    // RendererGpu::LatestSubsurfaceHistory)다.
    uint32 subsurfaceSetupMipCount = 1;
    GraphBuffer subsurfaceTileTypeFlags{};
    GraphTexture subsurfaceProfileIds{};
    GraphTexture subsurfaceQualityHistory{};
    // Forward+ view의 DBuffer A·B·C다(30.5절 RS7d3 — DBuffer decal이 없으면 비어 있다).
    GraphTexture dbufferA{};
    GraphTexture dbufferB{};
    GraphTexture dbufferC{};
    // view의 화면 AO(30.4절 RS7c1·RS7c2 — Deferred는 조명 pass, Forward+는 base pass가 읽는 것:
    // 켜졌으면 RGBA8Unorm R 장면 extent, 꺼졌거나 Forward+ prepass 끔·capture face view면 1×1 흰
    // 텍스처)와 단계 결과(시험·진단 — setup·step [0] ½, [1] ¼, 없는 level은 null)다.
    GraphTexture screenAmbientOcclusion{};
    // 화면 확산 irradiance(36.4b절 VC4c — 시험 readback, VoxelConeTracing 모드 ≥ 1 view만)다.
    GraphTexture screenIndirectIrradiance{};
    // voxel 반사(36.4d절 VC6 — 시험 readback, 모드 2 Deferred view만)다.
    GraphTexture screenVoxelSpecular{};
    // 반투명 GI 볼륨(36.4e절 VC7a — 시험 readback, 모드 ≥ 1·볼륨 켬 view만, 아니면 null)이다.
    GraphTexture voxelTranslucencyVolume{};
    // 반투명 조명 볼륨(52.5절 TLV1 — 볼륨을 만든 Deferred view만, 아니면 null)과 그 view의 상수
    // slot TranslucencyLightingVolume 값(모든 view — 시험·진단)이다.
    TranslucencyLightingVolumeTextures translucencyLightingVolume{};
    TranslucencyLightingVolumeConstants translucencyLightingVolumeConstants{};
    // illuminance 노출(51.4.6절 PP1f4 — 쓰는 view만, 아니면 null): base pass 뒤 emissive
    // 휘도(Deferred만)와 histogram이 세는 휘도다.
    GraphTexture exposureIlluminanceEmissive{};
    GraphTexture exposureIlluminance{};
    // 반투명 조명 볼륨 voxel 표지(52.11절 TLV5b2 — 표지를 그린 Deferred view만, 아니면 null —
    // cascade마다 Dim³ R32Uint, 0 또는 255)다.
    GraphTexture translucencyVolumeMark[TranslucencyLightingVolumeCascadeCount] = {};
    // 소비 표지(52.11절 TLV5b3 — 표지 목록을 만든 view만, blur 켬이면 dilate 결과, 아니면 표지와
    // 같다 — 시험·진단)다.
    GraphTexture translucencyVolumeMarkUsed[TranslucencyLightingVolumeCascadeCount] = {};
    // 보이는 voxel 수(52.12절 TLV7b2 — debug 출력을 그린 view만, 아니면 null — uint 둘
    // inner·outer)다.
    GraphBuffer translucencyVolumeVisibleVoxels{};
    // 셰이더 print 버퍼(52.12절 TLV7b1 — 요청이 있는 view만, 아니면 IsNull — 시험·진단)다.
    DebugPrintBuffers debugPrint{};
    // 추적한 Radia 반사 층(37.5o절 3 — 그 pass를 돌린 view만, 장면 extent RGBA16Float. rgb는 노출을
    // 곱한 빛 × 옅어짐, a는 옅어짐 — 시험·진단)이다.
    GraphTexture radiaReflections{};
    // screen-space 반사(34.2절 RS10b — Deferred view에서 SSR을 그렸을 때만, 장면 extent
    // RGBA16Float)와 그 추적 색(이전 TAA history 또는 현재 장면 색 — 시험·진단)이다.
    GraphTexture screenSpaceReflections{};
    GraphTexture screenSpaceReflectionTraced{};
    // 수면의 screen-space 반사(32.13.5절 RS9d3d — 물을 그린 Deferred view에서 SSR이 켜졌을 때만)다.
    // 물이 아닌 픽셀은 0이다.
    GraphTexture waterScreenSpaceReflections{};
    // SSR 시간 필터 출력(34.2절 RS10c — 그 pass를 돌린 view만, 반사 합성 입력·다음 프레임
    // history)이다.
    GraphTexture screenSpaceReflectionsTemporal{};
    // 그 pass의 상수 값(시험·진단 — 그 pass가 없으면 기본값)이다.
    ScreenSpaceReflectionTemporalSetup screenSpaceReflectionTemporalSetup{};
    GraphTexture ambientOcclusionSetup[2] = {};
    GraphTexture ambientOcclusionStep[2] = {};
    // GTAO Combined·공간 필터·시간 필터 출력(30.4절 RS7c3 — 시험·진단, GTAO가 아니면 null)이다.
    // 시간 필터 출력은 렌더러가 그 view의 다음 프레임 이력으로 export한다(RS7c3b — 읽기는
    // RendererGpu::LatestGtaoHistory, 다시 export하지 않는다).
    GraphTexture ambientOcclusionGtaoCombined{};
    GraphTexture ambientOcclusionGtaoFiltered{};
    GraphTexture ambientOcclusionGtaoTemporal{};
    // 장면 그림자 atlas(26.6절 RS3b — 장면의 view들이 같은 텍스처, 그림자가 없으면 비어 있다)다.
    GraphTexture shadowAtlas{};
    // GPU 인스턴스 culling 결과(27.8절 — 시험·진단이 export해 읽는다): 후보 마커(R32Uint, 그 view
    // RenderViewResult::MeshRows 다음 terrainCullRows 순 — 비트 0 1차 보임, 비트 1 2차 보임),
    // depth prepass P1·P2와 base pass의 간접 인자(DrawIndexedIndirectArguments 배열 — 그리기가
    // 없으면 null, 지형 그리기의 자리는 TerrainDrawRecord::indirectArg), occlusion을 했는가, 1차
    // 깊이의 현재 HZB furthest(V3 — occlusion일 때만)다.
    GraphBuffer cullingFlags{};
    GraphBuffer depthIndirectArgs[2] = {};
    GraphBuffer baseIndirectArgs{};
    bool occlusion = false;
    GraphTexture occlusionHzb{};
    // sky atmosphere LUT(28.5절 RS5d2 — 시험·진단이 export해 읽는다, 대기가 없거나 머티리얼 pass가
    // 없는 view는 비어 있다): 장면 transmittance·다중 산란·먼 하늘빛(28.8절 RS5g — 장면의 view들이
    // 같은 텍스처)과 view sky view·AP 볼륨이다.
    GraphTexture skyTransmittanceLut{};
    GraphTexture skyMultiScatteringLut{};
    GraphTexture skyDistantLightLut{};
    GraphTexture skyViewLut{};
    GraphTexture skyAerialPerspectiveVolume{};
    // Mie·Rayleigh 분리 AP 볼륨(44.5f절 VC6a2 — 분리하는 장면만, 아니면 1 × 1 × 2 자리)이다.
    GraphTexture skyAerialPerspectiveSeparated{};
    // 볼륨 구름 추적 결과(44.5b절 VC2 — 시험·진단이 export해 읽는다, 구름을 그린 view만): (휘도 ×
    // 노출 전 배율, 회색 투과율) RGBA16Float와 (앞 깊이 km, 추적 깊이 km) RG16Float, 크기는 view의
    // 1/2 올림이다. 고품질 공중 원근 view(44.5f절 VC6h1)의 색은 구름 위 AP·안개 pass를 덮은 결과다.
    GraphTexture volumetricCloudColor{};
    GraphTexture volumetricCloudDepth{};
    // 반투명 위 구름(44.5f절 VC6h2·VC6h3 — 시험·진단이 export해 읽는다)이 묶은 구름 색이다: Mode
    // 1은 추적 결과, Mode 0은 재구성 결과(늦은 안개 ∧ CVar
    // render.volumetric_cloud.apply_fog_late.cloud_on_translucent면 안개 든 재구성 결과)다. 구름을
    // 볼륨 렌더 타깃으로 그린 view만 있다.
    GraphTexture volumetricCloudOnTranslucentColor{};
    // 반투명 scene 공급의 장면 색 복사본(28.7절 RS5f — 시험·진단이 export해 읽는다,
    // SceneColorCopyFormat 장면 extent)이다. 복사 pass가 있는 view(픽셀 문맥 Scene 투명
    // 머티리얼을 그리는 view)만 있고 나머지는 비어 있다.
    GraphTexture sceneColorCopy{};
    // custom depth·stencil(51.9.5절 PP6b — 시험·진단이 export해 읽는다, 장면 깊이 형식·장면 크기·
    // 1표본)이다. 켠 물체를 그린 view만 있고 나머지는 비어 있다.
    GraphTexture customDepth{};
    // 편집 집기의 값과 선택 코드(49.4·49.5절 — 시험·진단이 export해 읽는다, RendererHitProxyFormat·
    // RendererEditorSelectionFormat, 출력 크기)다. 집기 요청이 있거나 선택한 물체가 보이는 편집
    // view만 있다.
    GraphTexture editorHitProxy{};
    // 집기의 섹션 + 1이다(49.10절 — editorHitProxy와 함께 있고 형식과 크기가 같다).
    GraphTexture editorHitProxySection{};
    GraphTexture editorSelection{};
    // 굴절 누적(28.5절 — 시험·진단이 export해 읽는다)이다. 굴절 머티리얼을 그린 view만 있다.
    GraphTexture distortion{};
    // 외부 업스케일러의 반투명 앞 장면 색(50.6절 UP2d — 시험·진단이 export해 읽는다,
    // SceneColorCopyFormat 장면 extent)이다. 고른 어댑터가 읽고(caps needsPreTranslucencyColor)
    // 반투명을 그린 view만 있다. scene 공급 복사본이 있으면 같은 텍스처다.
    GraphTexture preTranslucencyColor{};
    // 분리 반투명(28.4.2절 RS5c3 — 시험·진단이 export해 읽는다, 그 묶음이 없는 view는 비어
    // 있다): AfterDOF 분리 색·Modulate 투과(Modulate batch가 없으면 비어 있다), AfterMotionBlur
    // 분리 색(view 표본 수 — MSAA view는 AddMsaaUnpackPass로 읽는다), AfterMotionBlur를 장면 색
    // 단계에서 합성했으면 그 합성 앞 장면 색(TAA view는 후처리가 합성해 비어 있다)이다.
    GraphTexture translucencyAfterDofColor{};
    GraphTexture translucencyAfterDofModulate{};
    GraphTexture translucencyAfterMotionBlurColor{};
    GraphTexture sceneColorBeforeAfterMotionBlur{};
    // 후처리 사슬 결과(29장 RS6a — 장면 색이 없는 view는 비어 있다): 표시 대상에 썼는가(displayed),
    // 표시 대상이 없을 때의 표시 색(DisplayOutputFormat, view bufferSize — 사각형 밖은 clear),
    // 시험·진단용 histogram(행 수)·노출(1×1)·LUT다.
    bool displayed = false;
    GraphTexture displayColor{};
    // 이 view의 렌즈 왜곡 LUT다(51.7.5절). 왜곡하지 않았으면 비어 있다. 프레임 생성이 휜 화면의
    // 자리를 곧은 화면으로 옮길 때 읽는다(57.3절 D8).
    GraphTexture lensDistortionLut{};
    GraphTexture postHistogram{};
    uint32 postHistogramRows = 0;
    GraphTexture postExposure{};
    GraphTexture postLut{};
    GraphTexture postBloom{};
    // TAA 출력(새 history — 29.9절, TAA가 아니면 null)이다.
    GraphTexture postTemporalHistory{};
    // motion blur 결과(51.6.7절 PP3c — 그린 view만)다.
    GraphTexture postMotionBlurred{};
    // TAA·motion blur 뒤 AfterMotionBlur 합성 결과(28.4.2절 RS5c3 — 후처리에서 합성한 1표본
    // view만)다.
    GraphTexture postTranslucencyComposed{};
    // view MSAA 표본 수와 MSAA 원본(31.9절 RS8b2 — 2 이상인 view만, 시험·진단은 AddMsaaUnpackPass로
    // 읽는다)이다. depth·velocity·sceneColor는 늘 1표본(MSAA view는 resolve 결과)이다. MSAA view의
    // resolve된 depth는 스텐실이 0이다(decal 수신 bit는 depthMsaa에만 — resolve가 스텐실을 옮기지
    // 않는다).
    uint32 sampleCount = 1;
    GraphTexture depthMsaa{};
    GraphTexture velocityMsaa{};
    GraphTexture sceneColorMsaa{};
};

// 호스트 표시 대상이다(29.2절 RS6a). 장면 색이 있는 view마다 후처리 사슬의 마지막 pass가 이
// 스왑체인의 view 사각형에 쓴다(형식 DisplayOutputFormat(view의 displayOutput)). 이번 그래프에서
// 처음 쓰는 view가 clear 색으로 지우고 written을 세운다(뒤 view·호스트 UI는 Load).
struct RendererDisplayTarget {
    graphics::SwapChainHandle swapChain;
    graphics::PixelFormat format = RendererDisplayFormat;
    graphics::ClearColor clear;
    bool written = false;
    // 스왑체인 대신 쓸 그래프 텍스처다(창의 장면 층 — 51.8.17절). swapChain과 하나만 준다.
    GraphTexture texture{};
    // 대상의 크기(픽셀)다. 주면 view 출력 사각형이 그 안에 있는지 검사한다(0이면 하지 않는다).
    IntVec2 size;
};

// RendererGpu 설정이다(23.5절 개정 33).
struct RendererGpuDesc {
    // base pass 앞에 depth prepass를 그리는가(render.depth_prepass — DepthPrepassSetting()). 끄면
    // base pass가 깊이를 지우고 쓰며 velocity·HZB가 그 깊이를 쓴다.
    bool depthPrepass = true;
    // DBuffer decal을 허용하는가(render.dbuffer — DBufferDecalsSetting(), UE r.DBuffer, 30.5절
    // 개정 148). 켜면 Forward+ view는 장면 decal과 무관하게 늘 depth prepass를 그린다(UE
    // ShouldForceFullDepthPass — 정적 결정). 끄면 Forward+ view의 BeforeBasePass decal을 그리지
    // 않는다(Warning 한 번). Deferred(GBuffer decal)와 Emissive decal은 이 값과 무관하다.
    bool dbufferDecals = true;
    // Deferred view의 표면을 다층 화소 데이터로 저장하는가다(render.layered.storage —
    // LayeredSurfaceStorageSetting(), UE r.Substrate.GBufferFormat). 프로젝트 셰이더가 두 저장을
    // 모두 쿠킹했을 때만 고르고, 하나만 쿠킹했으면 그것을 쓴다(SelectDeferredStorage).
    bool layeredSurfaceStorage = true;
    // toon profile atlas의 폭이다(render.toon.profile_resolution — ToonProfileResolutionSetting(),
    // 64·128·256으로 올린다). ramp 표본 수이자 패턴 타일 한 변이다.
    uint32 toonProfileResolution = DefaultToonProfileResolution;
    // specular profile atlas의 폭이다(render.material.specular_profile_resolution —
    // SpecularProfileResolutionSetting(), 64·128·256으로 올린다).
    uint32 specularProfileResolution = DefaultSpecularProfileResolution;
    // Deferred view의 Toon 표면이 모든 광원을 모은 뒤 확산 ramp를 한 번만 읽는가다
    // (render.toon.unified_diffuse — ToonUnifiedDiffuseSetting(), ToonShading 6.2절).
    bool toonUnifiedDiffuse = false;
    // Deferred view의 Toon 표면이 간접 반사를 profile의 계단으로 나누는가다
    // (render.toon.reflection_quantization — ToonReflectionQuantizationSetting(), 6.3절).
    bool toonReflectionQuantization = false;
    // Forward+ 주 view의 MSAA 표본 수다(render.msaa_count — MsaaCountSetting(), 1·2·4, 31.2절 결정
    // RS8-1). 장치가 낮출 수 있다(SelectMsaaSampleCount).
    uint32 msaaSampleCount = 1;
    // 프로젝트 셰이더 설정 ClearCoat 아래 법선이다(32.4절 RS9a2 — 호스트가 프로젝트 쿠킹 매니페스트
    // shaderSettings에서 준다). DeferredLightingPixel 퍼뮤테이션을 이 값으로 고르고, 다른 값으로
    // 컴파일된 ClearCoat 머티리얼은 그리지 않는다(ClearCoatBottomNormalMismatch).
    bool clearCoatBottomNormal = false;
    // 프로젝트 셰이더 설정 Eye 홍채 법선이다(32.10.4절 RS9b5b — 매니페스트 shaderSettings).
    // DeferredLightingPixel 퍼뮤테이션 IRIS_NORMAL을 이 값으로 고르고, 다른 값으로 컴파일된 Eye
    // 머티리얼은 그리지 않는다(IrisNormalMismatch).
    bool irisNormal = false;
    // 프로젝트 셰이더 설정 Forward+ screen-space 반사다(34.2절 RS10d — 매니페스트 shaderSettings,
    // UE r.Mobile.ScreenSpaceReflections). 다른 값으로 컴파일된 머티리얼은 그리지 않는다
    // (ForwardScreenSpaceReflectionsMismatch). 런타임 세기는 UE r.Mobile.ScreenSpaceReflections.
    // Intensity(기본 −1 — 무시, 0이면 끔, 그 밖은 후처리 세기에 곱한다)다.
    bool forwardScreenSpaceReflections = false;
    float forwardScreenSpaceReflectionIntensity = -1.0f;
    // 쿠킹이 메시 거리장을 만들었는가다(매니페스트 — MeshDistanceFieldsCooked). 거짓이면 Radia를
    // 고를 수 없다(IndirectLightingLowering::NoMeshDistanceFields).
    bool meshDistanceFieldsCooked = false;
    // screen-space 반사 품질 상한이다(34.2절 RS10b — UE r.SSR.Quality 기본 3, 0이면 끔). view
    // 후처리 품질과 함께 등급을 정한다(SelectScreenSpaceReflectionQuality).
    uint32 screenSpaceReflectionQuality = DefaultScreenSpaceReflectionQuality;
    // SSR 시간 필터를 시간 AA view에도 돌리는가다(34.2절 RS10c — UE r.SSR.Temporal 기본 0: 시간
    // AA가 아닌 view만).
    bool screenSpaceReflectionTemporal = false;
    // VoxelConeTracing 설정이다(36.5절 VC2b — 호스트가 VoxelConeTracingSettingsFromCVars로 채운다).
    // view가 GI VoxelConeTracing을 요청하면 이 배치로 voxel화한다.
    VoxelConeTracingSettings voxelConeTracing{};
    // 볼륨 라이트맵 벽돌을 프레임마다 올리는 양의 한도(KiB)다(30.6.10절 RS7e4).
    uint32 volumeLightmapMaxUploadKib = DefaultVolumeLightmapMaxUploadKib;
    // 볼륨 라이트맵 표본 구의 크기다(Ignis 14.19.5절).
    VolumeLightmapSampleSettings volumeLightmapSamples;
    // 실시간 sky light capture 시간 분할이다(43.5e절 BW4 — 호스트가
    // SkyLightTimeSliceSettingsFromCVars로 채운다).
    SkyLightTimeSliceSettings skyLightTimeSlice{};
    // 반사 capture·비실시간 sky light capture의 필터 전 face 장면 색 cube를 시험 readback으로
    // export하는가다(44.5f절 VC6c2 리뷰 반영 — 개정 453). 시험 호스트만 켠다: 켜면 capture마다
    // scratch cube가 다음 AddScenePasses까지 산다(transient aliasing에서 빠진다).
    bool exportCaptureFaces = false;
    // 내장 자원 팩이다(RenderBase 11.4·11.5절 — 렌더러보다 오래 산다). 머티리얼 noise LUT 시스템
    // 텍스처(PerlinGradient2D·PerlinGradient3D)를 메시 pass에 묶는다(21.13절). 없거나 준비 전이면
    // InstallMaterialContext가 실패한다(머티리얼을 그리지 않는다 — 조용한 대체 없음).
    const BuiltinResources* builtinResources = nullptr;
    // 플러그인 업스케일러 공장 등록부다(50.7절 UP3c — 호스트 서비스, null이면 엔진이 싣는 FSR만).
    // RendererLaneScenes::Open이 칸마다 어댑터를 만든다. 렌더러보다 오래 산다.
    const TemporalUpscalerRegistry* temporalUpscalers = nullptr;
    // 플러그인이 낸 경로 추적 잡음 제거기의 등록부다(Docs/Design/RayScene 11.5절). null이면 잡음이
    // 남은 그림을 보인다. RendererLaneScenes::Open이 읽는다. 렌더러보다 오래 산다.
    const PathTracingDenoiserRegistry* pathTracingDenoisers = nullptr;
};

// 머티리얼 판정이 렌더러 밖에 묻는 것이다(23.4절). 텍스처 크기는 머티리얼 기술에 들어 있다
// (RenderMaterialDesc::textureExtents — 53.4절).
struct RendererGpuMaterialHooks {
    // 머티리얼 묶음 공급 상태를 물을 공급자다(MaterialSystem 11.6절 MDS-3 세부 — 개발 실행의
    // EngineShaderHost::Provider, null이면 모든 묶음이 Unknown). 렌더러보다 오래 산다.
    const ShaderProvider* provider = nullptr;
};

// export한 HZB 피라미드 둘의 handle과 크기다(없으면 null handle).
struct RendererHzbHandles {
    RenderHandle furthest;
    RenderHandle closest;
    IntVec2 size;

    bool IsNull() const noexcept {
        return furthest.IsNull();
    }
};

// 이종 볼륨 업샘플·필터 CS 항목과 자원 지도다(47.5d절 HV5). 옛 쿠킹이거나 형식이 compute를 쿠킹하지
// 않았으면 열리지 않는다(IsOpen 거짓 — 축소 view가 Error 한 번 알리고 남은 배율을 합성이 최근접으로
// 읽는다).
struct HeterogeneousVolumeUpsampleShaders {
    uint32 upsampleEntry = NoShaderSetEntry;
    uint32 filterEntry = NoShaderSetEntry;
    UniquePtr<ShaderResourceMap> upsampleMap;
    UniquePtr<ShaderResourceMap> filterMap;

    bool IsOpen() const noexcept {
        return upsampleMap != nullptr && filterMap != nullptr;
    }
};

// 업샘플·필터 CS를 연다(47.5d절 HV5). 둘 중 하나가 집합에 없으면 비워 두고 NotFound다. 지도를
// 만들지 못하면 Log Error와 그 오류다.
ROCKS_RENDERER_API Result<void>
OpenHeterogeneousVolumeUpsample(Allocator& allocator, ShaderSet& shaders,
                                HeterogeneousVolumeUpsampleShaders& out) noexcept;

// 이종 볼륨 AVSM 합치기·압축·Beer 카메라 변환 CS 항목과 자원 지도다(47.5e절 HV6b·HV6c1). 옛
// 쿠킹이거나 형식이 compute를 쿠킹하지 않았으면 열리지 않는다(IsOpen 거짓 — AVSM view가 Warning
// 한 번 알리고 HV 그림자를 그리지 않으며, 반투명 합성 카메라 맵을 만들지 않는다).
struct HeterogeneousVolumeAvsmShaders {
    uint32 combineEntry = NoShaderSetEntry;
    uint32 compressEntry = NoShaderSetEntry;
    uint32 beerToAvsmEntry = NoShaderSetEntry;
    UniquePtr<ShaderResourceMap> combineMap;
    UniquePtr<ShaderResourceMap> compressMap;
    UniquePtr<ShaderResourceMap> beerToAvsmMap;

    bool IsOpen() const noexcept {
        return combineMap != nullptr && compressMap != nullptr && beerToAvsmMap != nullptr;
    }
};

// AVSM 합치기·압축·Beer 변환 CS를 연다(47.5e절 HV6b·HV6c1). 하나라도 집합에 없으면 비워 두고
// NotFound다. 지도를 만들지 못하면 Log Error와 그 오류다.
ROCKS_RENDERER_API Result<void>
OpenHeterogeneousVolumeAvsm(Allocator& allocator, ShaderSet& shaders,
                            HeterogeneousVolumeAvsmShaders& out) noexcept;

// view의 이종 볼륨 그림자 자원이다(47.5e절 HV6a·HV6b): Beer 맵 배열(없으면 1×1×1 clear 값)과 AVSM
// 버퍼 읽기 view(없으면 원소 넷 0)다. 둘 다 늘 있다. avsmWrite는 view AVSM 버퍼(광원 AVSM 맵이나
// 반투명 합성 카메라 기록이 있을 때 — 47.5e절 HV6c1)의 쓰기 view이고 없으면 null이다(카메라
// 구역은 이종 볼륨 pass의 Beer 변환이 쓴다).
struct HeterogeneousVolumeShadowResources {
    GraphTexture maps;
    GraphBufferView avsm;
    GraphBufferView avsmWrite;
};

// 장면 렌더 하나의 voxel 격자 GPU 자원이다(47.5f절 HV7b1 — 격자 맵이나 디버그 보기를 처음 그리는
// view가 만들고 뒤 view가 읽는다). built가 거짓이면 아직 만들지 않았고, top이 null이면 만들지
// 않았다(빈 격자·엔진 CS 없음·장치 상한 — 격자 맵·디버그 보기를 그리지 않는다). 모두 R32Uint 읽기
// view다. majorant는 majorant 격자(47.5f절 HV7b2 — 원소 2·majorantCount, 꺼지면 0인 칸 하나)다.
struct HeterogeneousVolumeVoxelGridResources {
    bool built = false;
    GraphBufferView top;
    GraphBufferView indirection;
    GraphBufferView extinction;
    GraphBufferView emission;
    GraphBufferView scattering;
    GraphBufferView majorant;
    uint32 majorantCount = 1;
};

// voxel 격자 엔진 CS 항목과 자원 지도다(47.5f절 HV7b1·HV7b2): 만들기 넷(voxel 크기·할당·raster
// tile·간접 인자 순서), 격자 광원·카메라 맵, majorant 셋(칸·줄이기·복사 순서), 디버그 보기(View
// 상수 지도 포함)다. 옛 쿠킹이면 열리지 않는다(IsOpen 거짓 — 격자 pipeline view와 디버그 view가
// 각각 Warning 한 번 알리고 격자 맵·디버그 보기를 그리지 않는다).
struct HeterogeneousVolumeVoxelGridShaders {
    static constexpr uint32 BuildCount = 4;
    static constexpr uint32 MajorantCount = 3;
    uint32 buildEntries[BuildCount] = {NoShaderSetEntry, NoShaderSetEntry, NoShaderSetEntry,
                                       NoShaderSetEntry};
    UniquePtr<ShaderResourceMap> buildMaps[BuildCount];
    uint32 shadowEntry = NoShaderSetEntry;
    UniquePtr<ShaderResourceMap> shadowMap;
    uint32 majorantEntries[MajorantCount] = {NoShaderSetEntry, NoShaderSetEntry, NoShaderSetEntry};
    UniquePtr<ShaderResourceMap> majorantMaps[MajorantCount];
    uint32 debugEntry = NoShaderSetEntry;
    SharedConstantSlotMap debugSlotMap;
    UniquePtr<ShaderResourceMap> debugMap;

    bool IsOpen() const noexcept {
        for (const UniquePtr<ShaderResourceMap>& map : buildMaps) {
            if (map == nullptr) {
                return false;
            }
        }

        for (const UniquePtr<ShaderResourceMap>& map : majorantMaps) {
            if (map == nullptr) {
                return false;
            }
        }

        return shadowMap != nullptr && debugMap != nullptr;
    }
};

// voxel 격자 엔진 CS를 연다(47.5f절 HV7b1·HV7b2 — slots는 디버그 보기의 View 상수 테이블). 하나라도
// 집합에 없으면 비워 두고 NotFound다. 지도를 만들지 못하면 Log Error와 그 오류다.
ROCKS_RENDERER_API Result<void>
OpenHeterogeneousVolumeVoxelGrid(Allocator& allocator, ShaderSet& shaders,
                                 const SharedConstantSlotTable& slots,
                                 HeterogeneousVolumeVoxelGridShaders& out) noexcept;

// 이종 볼륨 pass 결과다(47.5d절 HV5): 합성이 읽는 휘도(업샘플·필터 뒤)와 그 배율(남은 배율),
// holdout 타깃(holdout 볼륨이 없으면 null)과 그 배율(처음 축소 배율)이다. 반투명 합성(47.5e절
// HV6c1)이 켜져 있으면 cameraComposite가 참이고, 카메라 맵을 채웠으면 cameraRecord가 그 기록
// 위치(아니면 −1 — 투과율 1)이며 합성 PS가 장면 깊이·광원 데이터·AVSM 버퍼(휘도가 있으면 늘
// 있다)에서 투과율을 읽는다.
struct HeterogeneousVolumeOutputs {
    GraphTexture radiance;
    int32 radianceFactor = 1;
    GraphTexture holdout;
    int32 holdoutFactor = 1;
    bool cameraComposite = false;
    int32 cameraRecord = -1;
    GraphTexture sceneDepth;
    GraphBufferView lightData;
    GraphBufferView avsm;
};

// 이종 볼륨 합성 PS의 이름 테이블이다(47.5e절 HV6c1 — 버퍼 view slot 0 광원 데이터, 1 AVSM 버퍼).
ROCKS_RENDERER_API graphics::PipelineBindingNames HeterogeneousVolumeComposeBindingNames() noexcept;

class ROCKS_RENDERER_API RendererGpu final : public ExposureFeedbackSource {
public:
    RendererGpu(Allocator& allocator, Renderer& renderer,
                const RendererGpuDesc& desc = {}) noexcept;
    ~RendererGpu();

    RendererGpu(const RendererGpu&) = delete;
    RendererGpu& operator=(const RendererGpu&) = delete;

    // 엔진 셰이더 집합에서 장면 pass 항목(depth: DepthPositionOnlyVertex·StaticMesh, DepthOnlyPixel
    // — velocity: VelocityPositionOnlyVertex·VelocityPositionOnlyPixel, 둘 다 StaticMesh)을 찾고
    // pass마다 공유 slot 지도·장면 자원 지도를 만든다. HZB 항목(HzbBuildCompute)은 장치 형식
    // 능력을 아는 첫 AddScenePasses가 고른다. projectShaders는 머티리얼 묶음 집합(RS0b1 —
    // EngineRenderResources::ProjectShaders)이고 null이면 base pass·머티리얼 depth를 그리지 않는다
    // (Info 한 번 — 장면 색 없음). 머티리얼 셰이더 항목은 머티리얼을 처음 그릴 때 찾는다. 오류:
    // 항목 없음 NotFound, 지도 실패 InvalidArgument(Log Error).
    Result<void> Open(ShaderSet& shaders, ShaderSet* projectShaders,
                      const SharedConstantSlotTable& slots) noexcept;

    // 실행 중에 바뀌는 설정 가운데 GPU 쪽이 쓰는 칸(SSR 품질·시간 필터·Forward+ 세기, sky light
    // 시간 분할, VoxelConeTracing)을 바꾼다(53.1절 FU1 — RendererLaneScenes::SetSystemSettings가
    // Renderer::SetSystemSettings와 함께 부른다). 그래프 기록 밖에서 부른다. 다음
    // AddScenePasses부터 쓴다. 주지 않으면 RendererGpuDesc 값이다.
    void SetSystemSettings(const RendererSystemSettings& settings) noexcept;

    // 머티리얼 판정 문맥(RendererMaterialContext — 23.5절)을 만들어 Renderer::SetMaterialContext로
    // 건다: 형식 사실은 Project 집합 라이브러리의 facts, 품질 None, 묶음 판정은
    // MaterialBundlePasses(Project 집합, 정점 입력), 텍스처 상태는 handles, 텍스처 크기는 hooks.
    // Close가 뗀다. handles는 Close까지 살아야 한다. 오류: Open 전이거나 Project 집합 없음
    // NotReady(문맥이 없으면 머티리얼은 Wait — 그리지 않는다).
    // Project 집합을 바꾼다(MaterialSystem 11.6절 MDS-3 세부 MRD19 — 프레임 첫머리, 그래프
    // 기록 전). 같은 집합(epoch)이면 아무 일도 하지 않는다. cache 항목을 새 집합으로 ReplaceSet하고
    // (코드가 같은 파이프라인은 남는다) 옛 집합의 lease를 놓고, 머티리얼 GPU 자원을 모두 놓을
    // 목록으로 옮기며, 판정 문맥이 걸려 있으면 새 집합으로 다시 건다(모든 머티리얼 다시 판정 —
    // null이면 문맥을 뗀다). 오류: 새 집합 lease 실패 NotReady(Retired·Ready 아님 — 지금 집합
    // 유지), 할당 실패 OutOfMemory.
    Result<void> ReplaceProjectShaders(PipelineCache& cache, ShaderSet* projectShaders) noexcept;

    // 엔진 집합을 바꾼다(Docs/Design/Renderer 23.10절 RS0b6 — 프레임 첫머리, 그래프 기록 전,
    // ReplaceProjectShaders보다 먼저). 같은 집합(포인터·epoch)이면 아무 일도 하지 않는다. 엔진
    // pass 셰이더·지도를 새 집합으로 다시 열어 lease를 옮기고, cache 항목을 새 집합으로
    // ReplaceSet하며 (코드가 같은 파이프라인은 남는다), 늦게 만드는 파이프라인(HZB·light
    // grid·인스턴스 culling·후처리·메시 pass)을 비우고, 머티리얼 GPU 자원을 모두 놓을 목록으로 옮겨
    // 판정 문맥을 다시 건다. 장면별 GPU 자원은 그대로다. 예:
    // EngineRenderResources::ApplyShaderUpdates가 참이면 ReplaceEngineShaders(cache,
    // *resources.Shaders()). 오류: Open 전 NotReady, 새 집합 열기 실패(항목 없음 NotFound·지도
    // 실패 — Log Error, 지금 상태 유지), 할당 실패 OutOfMemory.
    Result<void> ReplaceEngineShaders(PipelineCache& cache, ShaderSet& shaders) noexcept;

    // 지금 그리는 데 쓰는 집합이다(Open 전이면 null). 새 집합을 열지 못했으면 옛 집합이다.
    ShaderSet* EngineShaders() const noexcept {
        return shaders_;
    }

    ShaderSet* ProjectShaders() const noexcept {
        return project_;
    }

    // 공급자 묶음 상태 세대가 바뀌었으면 모든 머티리얼을 다시 판정한다(프레임 첫머리).
    void RefreshBundleProvision() noexcept;

    bool MaterialContextInstalled() const noexcept {
        return contextInstalled_;
    }

    Result<void> InstallMaterialContext(RenderHandleTable& handles,
                                        const RendererGpuMaterialHooks& hooks = {}) noexcept;

    // Project 집합에 Deferred 경로의 셰이더가 있는가다(집합이 없으면 참 — 아직 모른다).
    bool HasDeferredShaders() const noexcept;

    // 엔진 셰이더 집합에 가상 그림자의 셰이더가 있는가다. 장치 능력과 함께
    // Renderer::SetVirtualShadowCaps로 넣는다.
    bool HasVirtualShadowShaders() const noexcept {
        return virtualShadowsOpen_;
    }

    // 이 장치와 셰이더로 런타임 가상 텍스처를 그릴 수 있는가다(Docs/Design/VirtualTexture 결정
    // VTD14). 호스트가 Renderer::SetVirtualTextureSupport로 넣는다.
    bool SupportsVirtualTextures(const graphics::Device& device) const noexcept {
        return project_ != nullptr && virtualTextures_.IsSupported(device);
    }

    // 마지막 그래프의 머티리얼 slot에 묶은 가상 텍스처와 비어 있는 것의 수를 준다(통계와 시험).
    const RuntimeVirtualTextureBindings& VirtualTextureBindings() const noexcept {
        return virtualTextureBindings_;
    }

    // 만든 가상 텍스처와 페이지의 상태다(통계와 시험). 그래프를 기록하지 않는 동안 읽는다.
    const RuntimeVirtualTextureGpu& VirtualTextures() const noexcept {
        return virtualTextures_;
    }

    // 이 프레임에 장면이 pass를 다 더하지 못했다. 그 장면에 그린 가상 텍스처의 페이지를 버리고 다음
    // 프레임에 다시 그린다.
    void FailVirtualTextures(const RenderSceneId& scene) noexcept {
        virtualTextures_.Fail(scene);
    }

    // 그래프의 결과를 가상 텍스처에 알린다. 프레임마다 그래프가 끝난 뒤 한 번 부른다.
    void CompleteVirtualTextures(bool executed) noexcept {
        virtualTextures_.Complete(executed);
    }

    // depth prepass를 그리는가(desc)다.
    bool DepthPrepass() const noexcept {
        return desc_.depthPrepass;
    }

    // 모든 장면과 머티리얼의 GPU 자원을 놓는다: 상수 블록·머티리얼 상수 버퍼·공용 기본 stream은
    // 장치 Retire하고 GPU Scene 버퍼·HZB handle은 retired에 붙인다(주인이 회수한다). 건 판정 문맥을
    // 뗀다. 그 뒤 Open 전 상태다.
    void Close(graphics::Device& device, Array<RenderHandle>& retired) noexcept;

    // sparse volume texture binding이다(48.8절 9 — 이 렌더 lane의 마지막 AddScenePasses 그래프
    // 자원, 그 그래프의 pass를 넣는 동안만 쓴다). 행이 없거나 만들지 않았거나(장치 능력·크기·셰이더
    // 없음·설정 꺼짐) frame이 범위 밖이면 거짓이다.
    bool FindSparseVolumeTextureBinding(RenderSparseVolumeTextureId id, uint32 frame,
                                        SparseVolumeTextureBinding& out) const noexcept;

    // slot index의 SVT GPU 자원이다(시험 readback — 없으면 null).
    const SparseVolumeTextureGpuEntry* SparseVolumeTextureGpuAt(uint32 index) const noexcept;

    // 이 그래프의 SVT 없음 binding이다(48.10절 4 — 1×1×1 R32Uint 0 page table·검정 3D tile·packed 0
    // 상수, 그래프마다 처음 부를 때 만든다). 오류: 그래프 자원 만들기 실패.
    Result<void> SparseVolumeTextureFallback(RenderGraph& graph, SparseVolumeTextureBinding& out,
                                             GraphConstantBuffer& uniforms) noexcept;

    // SVT 표본 대조 pass를 넣는다(48.10절 5 — Sandbox GPU 시험·SVT6 디버그). binding의 page
    // table·tile A·B를 include SparseVolumeTextureSample(두 mip 보간 포함)로 읽는다. samples는
    // 표본마다 (uvw, mip) float4인 raw 읽기 view, output은 표본마다 A·B float4 둘(32 byte)을 쓰는
    // raw 쓰기 view, addressModes는 U·V·W 주소 모드(Clamp 0·Wrap 1·Mirror 2)다.
    //
    // 사용 예:
    //   SparseVolumeTextureBinding binding;
    //   if (gpu.FindSparseVolumeTextureBinding(id, 0, binding)) {
    //       const uint32 modes[3] = {0, 1, 2};
    //       gpu.RecordSparseVolumeTextureSample(graph, cache, binding, modes, in, n, out);
    //   }
    //
    // 오류: CS가 셰이더 집합에 없음 → NotFound, count 0·주소 모드 범위 밖 → InvalidArgument,
    // 파이프라인·pass 만들기 실패 → 그 오류(Log Error).
    Result<void> RecordSparseVolumeTextureSample(RenderGraph& graph, PipelineCache& cache,
                                                 const SparseVolumeTextureBinding& binding,
                                                 const uint32 (&addressModes)[3],
                                                 GraphBufferView samples, uint32 count,
                                                 GraphBufferView output) noexcept;

    // 마지막 Renderer::ApplyFrame의 장면(scene)의 GPU Scene 버퍼를 보장하고(처음이면 만들어 handle
    // 테이블에 잇는다) 이번 업로드 구간을 올린 뒤 Scene 상수를 commit한다. ApplyFrame이 성공한 뒤
    // 그 장면마다 늘 부른다(장면 pass를 그리지 않는 프레임도 — 올리지 않은 구간은 다음
    // GpuScene::Update가 전체 재동기화로 되살린다). 오류: scene이 마지막 적용 장면이 아님
    // InvalidArgument, 장치·할당 실패는 그 오류다.
    Result<void> UploadScene(graphics::Device& device, RenderHandleTable& handles,
                             RenderSceneId scene) noexcept;

    // 마지막 ApplyFrame의 view마다 View 상수를 commit하고 장면 pass를 graph에 더한다(23.5절 순서):
    // prepass 켬이면 depth prepass(위치 전용 + 머티리얼 depth, 깊이 쓰기) → velocity → base pass
    // (장면 색, 깊이 읽기 — early pass 마스크 머티리얼은 Equal) → HZB, 끔이면 base pass(깊이 쓰기)
    // → velocity → HZB. velocity는 historyReset이 아닌 view만(depth를 GreaterEqual로 읽고 쓰지
    // 않음, 움직인 인스턴스만)이고, HZB는 mip마다 compute dispatch다(두 피라미드를 export해 이
    // 객체가 handle을 갖는다). base pass·머티리얼 depth는 Project 집합이 있을 때만이다. 머티리얼
    // GPU 자원(상수 버퍼·셰이더 항목·자리)은 처음 그릴 때 만들고 revision이 바뀌면 다시 만든다 —
    // 만들지 못한 머티리얼은 그리지 않고 Log Error 한 번이다. tangent·법선 stream이 없는 메시는
    // 머티리얼 pass에서 빠지고 Warning 한 번이다. 장면 입력(GPU Scene import·InstanceIndices)은 한
    // 번 만든다. 같은 lane 프레임에 UploadScene을 먼저 불러야 한다. outputs에 view마다 결과를
    // 붙인다. 직전 프레임의 HZB handle은 retired에 붙는다(PreviousHzb가 이번 프레임 동안 돌려주므로
    // 주인은 이 그래프를 실행한 뒤 회수한다 — 이번 프레임에 없는 view의 handle도 함께, 실패한
    // 호출도 retired는 회수한다 — 공용 기본 stream을 늘리면 옛 버퍼 handle도 붙는다: 같은 그래프의
    // 앞 그리기가 읽을 수 있으므로 주인은 그래프 실행 뒤 회수한다). 메시 버퍼가 Pending·Failed면
    // 그 묶음을 그리지 않는다(상태가 바뀔
    // 때 Warning·Error 한 번). 상수·자원 묶기가 실패한 그리기는 건너뛰고 pass마다 Log Error 한
    // 번이다. 그래프 하나에 장면마다 한 번 부른다(View 상수 블록은 장면마다 따로다). 오류: scene이
    // 마지막 적용 장면이 아니거나 이번 프레임 UploadScene 전 InvalidArgument, Open 전 NotReady, HZB
    // 셰이더 항목 없음 NotFound, 장치·그래프·할당 실패는 그 오류다.
    Result<void> AddScenePasses(graphics::Device& device, RenderHandleTable& handles,
                                RenderGraph& graph, PipelineCache& cache, RenderSceneId scene,
                                Array<RendererSceneOutput>& outputs, Array<RenderHandle>& retired,
                                RendererDisplayTarget* display = nullptr) noexcept;

    // 이번 프레임 AddScenePasses가 export한 편집 picking 결과(49.4절 SP-RN2a — 요청마다 하나)의
    // readback을 lane에 게시하고(tag EditorPickReadbackTag, ReadbackReady 통지 frame = readback
    // 번호) handle을 retired에 붙인다(복사가 회수보다 먼저다 — lane FIFO). 그래프를 실행한 뒤
    // 부른다(executed = 실행 성공 — 실패면 GPU 결과를 게시하지 않고 Error 한 번). 그 뒤 packets의
    // 요청 가운데 게시한 결과가 없는 것(장면 기록 실패·그래프 실패·게시 실패·장면을 기록하지 않은
    // 프레임)은 CPU 거부 결과를 받는다(PostRejectedEditorPick — 요청마다 결과 하나).
    //
    // 사용 예(렌더 lane 처리기):
    //   auto executed = graph.Execute();
    //   gpu.PostEditorPickReadbacks(context.Lane(), executed.IsOk(), packet.scenes, retired);
    void PostEditorPickReadbacks(RenderLane& lane, bool executed,
                                 Span<const RendererFramePacket> packets,
                                 Array<RenderHandle>& retired) noexcept;

    // 이번 프레임에 기록한 볼륨 라이트맵 올리기를 확정한다(30.6.10절 RS7e4 — 다 올라간 볼륨은
    // Ready를 게시한다). 그래프를 실행한 뒤 부른다. executed가 거짓이면 이번에 만든 텍스처를 버리고
    // 다음 프레임에 다시 기록한다. 놓을 handle을 retired에 붙인다.
    // RendererLaneScenes::FinishFrame이 부른다.
    void FinishVolumeLightmaps(bool executed, Array<RenderHandle>& retired) noexcept;

    // 장면의 볼륨 라이트맵 텍스처다(시험 readback — 장면이 없으면 null).
    const VolumeLightmapGpu* VolumeLightmapOf(RenderSceneId scene) const noexcept;

    // 장면의 볼륨 라이트맵 통계다(장면이 없으면 모두 0).
    VolumeLightmapStats VolumeLightmapStatsOf(RenderSceneId scene) const noexcept;

    // 장면의 가상 그림자 통계다. GPU가 센 수라 몇 프레임 전의 값이다. 가상 그림자의 풀이 없는
    // 장면이면 모두 0이다.
    //
    // 사용 예:
    //   const VirtualShadowPageStats stats = gpu.VirtualShadowStatsOf(scene);
    //   // 장면이 멈춰 있으면 stats.initializedPages가 0이다(다시 그린 페이지가 없다).
    VirtualShadowPageStats VirtualShadowStatsOf(RenderSceneId scene) const noexcept {
        return virtualShadows_.StatsOf(scene);
    }

    // 가상 그림자에서 막는 물체에 가려져 그리지 않은 수다. 뜻과 늦는 정도는 위와 같다.
    VirtualShadowHiddenStats VirtualShadowHiddenOf(RenderSceneId scene) const noexcept {
        return virtualShadows_.HiddenOf(scene);
    }

    // 이번 프레임 AddScenePasses가 그린 grass map(55.7절 TNR10)의 readback을 lane에 게시하고
    // handle을 retired에 붙인다. PostEditorPickReadbacks와 같은 때에 부른다. packets의 모든 요청이
    // 통지를 꼭 하나 받는다: 그린 것은 그림, 그리지 못한 것은 그 오류, 장면을 기록하지 않은 것은
    // NotReady다(tag EncodeTerrainGrassMapTag).
    void PostTerrainGrassReadbacks(RenderLane& lane, bool executed,
                                   Span<const RendererFramePacket> packets,
                                   Array<RenderHandle>& retired) noexcept;

    // 이번 프레임 AddScenePasses가 그린 표면 물리 재질(Docs/Design/MaterialSystem 21.6절)의
    // readback을 게시한다. 부르는 때와 통지 규칙은 PostTerrainGrassReadbacks와 같다(tag
    // EncodeSurfaceMaterialTraceTag).
    void PostSurfaceTraceReadbacks(RenderLane& lane, bool executed,
                                   Span<const RendererFramePacket> packets,
                                   Array<RenderHandle>& retired) noexcept;

    // 이번 프레임의 render target 그리기 결과를 게시한다(Docs/Design/RenderTargetTexture 7.4절).
    // PostEditorPickReadbacks와 같은 때에 부른다. packets의 모든 요청이 빈 blob의 통지를 꼭 하나
    // 받는다(tag EncodeRenderTargetDrawTag, 내용은 RenderTargetDrawTagOf).
    void PostTargetDrawResults(RenderLane& lane, bool executed,
                               Span<const RendererFramePacket> packets) noexcept;

    // 마지막 AddScenePasses가 export한 view의 노출 텍스처(29.3절 — PostExposureFormat 1×1, 다음
    // 프레임의 이력, 시험 readback)다. 없으면 null이다.
    RenderHandle LatestExposure(RenderSceneId scene, ViewId view) const noexcept;

    // 장면의 마지막 sky light capture 결과(30.2절 RS7a2 — convolved cube·SH 8×1 텍스처 handle과
    // cube 크기, 시험 readback)다. sky light가 없거나 아직 찍지 않았으면 null·0이다.
    struct SkyLightHandles {
        RenderHandle cube;
        RenderHandle irradiance;
        uint32 size = 0;
        // 마지막 AddScenePasses가 찍은 비실시간 sky light capture의 face 장면 색 cube(필터 전 mip
        // 0, 크기 size — RendererGpuDesc::exportCaptureFaces일 때만, 44.5f절 VC6c2 리뷰 반영)다.
        // 실시간 capture는 한 프레임 전부 찍은 capture cube(하늘·구름·아래 반구 합성 뒤 — 44.5f절
        // VC6d1), 시간 분할이면 이어 쓰는 capture cube다. 그 프레임에 찍지 않았으면 null이다.
        RenderHandle captureFaces;
        // 마지막 AddScenePasses의 실시간 capture 구름 시험 export다(exportCaptureFaces일 때만 —
        // 44.5f절 VC6d2): capture 위치 360 AP 볼륨(대기가 있을 때 — 크기·형식은 카메라 AP 볼륨과
        // 같다)과 SkyCloudCaptureExportFace의 추적 결과(휘도·투과율 RGBA16F, 앞 깊이·추적 깊이 —
        // face 크기)다. 그 프레임에 만들지 않았으면 null이다.
        RenderHandle cloudAerialPerspective;
        RenderHandle cloudTraceColor;
        RenderHandle cloudTraceDepth;
    };
    SkyLightHandles LatestSkyLight(RenderSceneId scene) const noexcept;

    // 장면의 반사 capture cube array(30.3절 RS7b2 — handle, cube 수, cube 크기, 시험 readback)다.
    // 아직 없으면 null·0이다. 층 = slot × 6 + face(Renderer::ReflectionCaptures의 slot)다.
    struct ReflectionCaptureHandles {
        RenderHandle cubeArray;
        uint32 cubes = 0;
        uint32 size = 0;
        // slot마다의 평균 밝기 버퍼(R32Uint, float bit — ReflectionBrightnessGpu.h, 30.6.8절
        // RS7e3)다.
        RenderHandle brightness;
        // 마지막 AddScenePasses가 마지막으로 찍은 capture의 face 장면 색 cube(필터 전 mip 0 —
        // ReflectionCaptureFaceCompute 결과, 44.5f절 VC6c2 시험 readback)와 그 slot이다. 그
        // 프레임에 찍지 않았으면 null이다.
        RenderHandle faces;
        uint32 facesSlot = 0;
    };
    ReflectionCaptureHandles LatestReflectionCaptures(RenderSceneId scene) const noexcept;

    // 장면의 subsurface profile atlas(32.6.10절 RS9b1b2b — SubsurfaceAtlasWidth × 높이, 형식은
    // SubsurfaceProfileAtlasFormat, 시험 readback)와 그 높이다. 아직 없으면 null·0이다.
    struct SubsurfaceAtlasHandles {
        RenderHandle texture;
        uint32 height = 0;
        graphics::PixelFormat format = graphics::PixelFormat::Unknown;
    };
    SubsurfaceAtlasHandles LatestSubsurfaceProfileAtlas(RenderSceneId scene) const noexcept;

    // 장면의 toon profile atlas(ToonProfileAtlasFormat, 시험 readback)와 폭·slice 수다. 아직 없으면
    // null·0이다.
    struct ToonProfileAtlasHandles {
        RenderHandle texture;
        uint32 resolution = 0;
        uint32 slices = 0;
    };
    ToonProfileAtlasHandles LatestToonProfileAtlas(RenderSceneId scene) const noexcept;

    // 장면의 specular profile atlas(SpecularProfileAtlasFormat, 시험 readback)와 폭·slice 수다.
    // 아직 없으면 null·0이다.
    struct SpecularProfileAtlasHandles {
        RenderHandle texture;
        uint32 resolution = 0;
        uint32 slices = 0;
    };
    SpecularProfileAtlasHandles LatestSpecularProfileAtlas(RenderSceneId scene) const noexcept;

    // 마지막 AddScenePasses가 view 하나에 export한 볼륨 구름 재구성 결과(44.5c절 VC3 — Mode 0
    // history, 시험 readback: (휘도, 투과율) RGBA16Float·(앞 깊이 km, 깊이 버퍼 거리 km)
    // RG16Float)와 그 크기· 프레임 번호다. min/max 갈래(44.5g절 VC8c)면 minMax가 참이고 깊이는
    // RGBA16Float (앞, 장면, closest, furthest) km, secondary는 closest (휘도, 투과율)다. mode는
    // 볼륨 렌더 타깃 방식(44.5g절 VC8e1 — 0 또는 2)이다. 다음 AddScenePasses까지 유효하다. 없으면
    // null이다.
    struct VolumetricCloudHistoryHandles {
        RenderHandle color;
        RenderHandle depth;
        IntVec2 size;
        uint32 frameId = 0;
        RenderHandle secondary;
        bool minMax = false;
        uint32 mode = 0;
    };
    VolumetricCloudHistoryHandles LatestVolumetricCloudHistory(RenderSceneId scene,
                                                               ViewId view) const noexcept;

    // 마지막 AddScenePasses가 view 하나·대기 광원 번호 하나에 export한 구름 그림자 맵(44.5d절 VC4 —
    // UE VolumetricCloudShadowExtractedRenderTarget, 시험 readback: RGBA16Float (앞 깊이 km, 평균
    // 소멸, 최대 광학 깊이))이다: 추적 결과와 그 크기, 최종 맵(1/2 추적 복제·공간 필터 뒤)과 그
    // 크기, 맵 공간이다. 다음 AddScenePasses까지 유효하다. 없으면 null이다. light가
    // VolumetricCloudSkyAoSlot이면 구름 sky AO 맵(44.5e절 VC5b — 추적·필터 뒤 같은 크기)이다.
    struct VolumetricCloudShadowHandles {
        RenderHandle traced;
        IntVec2 tracedSize;
        RenderHandle map;
        IntVec2 mapSize;
        VolumetricCloudShadowMap space;
    };
    VolumetricCloudShadowHandles LatestVolumetricCloudShadow(RenderSceneId scene, ViewId view,
                                                             uint32 light) const noexcept;

    // 메시 pass에 묶는 noise 시스템 텍스처 handle이다(21.13절 — InstallMaterialContext가 내장 팩
    // 텍스처에 잇는다, 시험 확인용). 문맥 전이면 null이다.
    struct SystemTextureHandles {
        RenderHandle perlinNoiseGradient;
        RenderHandle perlinNoise3D;
        // 파란 잡음(RenderBase 11.6절 — 볼륨 구름 추적 jitter)이다.
        RenderHandle blueNoise;
        // 머티리얼 텍스처 자리의 종류별 기본값이다(21.13.1절 — 텍스처가 없거나 종류가 다를 때).
        // cube 배열은 장치에 그 능력이 없으면 null이다.
        RenderHandle white2D;
        RenderHandle whiteCube;
        RenderHandle black2DArray;
        RenderHandle blackCubeArray;
        RenderHandle black3D;
    };
    SystemTextureHandles SystemTextures() const noexcept {
        return systemTextures_;
    }

    // 이번 AddScenePasses 전에 담겨 있던 view의 직전 프레임 HZB다(RS4가 이번 그래프에서 import해
    // 읽는다 — 이번 그래프 기록 동안만 유효하다, 주인이 그래프 실행 뒤 retired로 회수한다). 직전
    // 프레임에 그 view가 없었거나 historyReset이거나 HZB 크기가 바뀌었거나 handle이 Ready가
    // 아니면(직전 그래프 실패) null이다.
    RendererHzbHandles PreviousHzb(RenderSceneId scene, ViewId view) const noexcept;

    // 마지막 AddScenePasses의 PC9a(편집)·PC9b(디버그) 합성 pass 수다(39.5b절 RS13b — 시험·진단).
    uint32 LastFrameEditorCompositePasses() const noexcept {
        return lastFrameEditorComposites_;
    }

    uint32 LastFrameDebugCompositePasses() const noexcept {
        return lastFrameDebugComposites_;
    }

    // 마지막 AddScenePasses의 단순 요소 그룹 깊이 pass 수다(39.5f절 — 시험·진단).
    uint32 LastFrameElementGroupDepthPasses() const noexcept {
        return lastFrameElementGroupDepths_;
    }

    // 마지막 AddScenePasses가 사슬에 그린 후처리 머티리얼 수다(51.9.6절 PP6c — 사용자 장면
    // 텍스처에만 쓴 것은 세지 않는다, 시험·진단).
    uint32 LastFramePostMaterials() const noexcept {
        return lastFramePostMaterials_;
    }

    // 마지막 AddScenePasses의 선택 외곽선 pass 수다(49.5절 SP-RN2b — 선택이 있는 에디터 view마다
    // 하나, 시험·진단).
    uint32 LastFrameSelectionOutlinePasses() const noexcept {
        return lastFrameSelectionOutlines_;
    }

    // view의 직전 노출 값이다(51.4.1절 PP1a — 노출 readback ring이 회수한 가장 새 값, 모르는
    // 장면·view면 처음 값 0·0·1). Renderer::BuildViews가 Automatic view의 노출 전 배율을 정할 때
    // 묻는다.
    ViewExposureFeedback ExposureFeedbackOf(RenderSceneId scene,
                                            ViewId view) const noexcept override;

    // scene의 readback을 회수한다: light grid 진단(53.4절)과 노출이다. 노출은 ring을 회수해 view
    // feedback을 갱신한다(51.4.1절 PP1a — UE UpdateLastExposureFromBuffer).
    // Renderer::ApplyFrame(BuildViews가 feedback을 읽는다)보다 먼저 불러야 프레임 f 노출이 f+2
    // view의 노출 전 배율이 된다(UE와 같은 지연). RendererLaneScenes::Record가 packet마다 부르고,
    // ApplyFrame을 직접 부르는 호출자도 같은 순서로 부른다. scene이 없으면 아무 일도 하지 않는다.
    void CollectSceneReadbacks(graphics::Device& device, RenderSceneId scene) noexcept;

    // scene의 light grid 목록에 필요한 항목 수와 용량이다(53.4절 FU4 — 몇 프레임 앞 값, 아직
    // 읽지 못했으면 0).
    LightGridFeedback LightGridFeedbackOf(RenderSceneId scene) const noexcept;

    // 마지막으로 처리한 scene의 CollectSceneReadbacks가 회수한 판 수와 AddScenePasses가
    // 요청한 노출 readback 수다(51.4.1절 — 진단·시험, scene마다 다시 센다).
    uint32 LastFrameExposureReadbackRequests() const noexcept {
        return lastFrameExposureReadbackRequests_;
    }

    uint32 LastFrameExposureReadbacksCollected() const noexcept {
        return lastFrameExposureReadbacksCollected_;
    }

    // 마지막 AddScenePasses에서 이어 쓴 광선 축 TAA history 수다(40.5h절 LS1c — 가림·bloom 광원마다
    // 하나, 시험·진단).
    uint32 LastFrameLightShaftHistories() const noexcept {
        return lastFrameLightShaftHistories_;
    }

    // 마지막 AddScenePasses에서 배경을 흐린 굴절 view 수와, 그 가운데 배경 TAA history를 이어 쓴
    // view 수다(53.10절 FU10 — 시험·진단).
    uint32 LastFrameRoughRefractionViews() const noexcept {
        return lastFrameRoughRefractionViews_;
    }

    uint32 LastFrameRoughRefractionHistories() const noexcept {
        return lastFrameRoughRefractionHistories_;
    }

    // 마지막 AddScenePasses에서 볼륨 안개 history를 이어 쓴 view 수다(40.5c절 VF3 — 시험·진단).
    uint32 LastFrameVolumetricFogHistoryViews() const noexcept {
        return lastFrameVolumetricFogHistoryViews_;
    }

    // 머티리얼 GPU 자원을 새로 만든 횟수(셰이더 열기 포함)와 값(상수·텍스처 묶기)만 바꾼 횟수다
    // (누적 — 45.2.11절 TNR1c0, 시험·진단).
    uint64 MaterialBuildCount() const noexcept {
        return materialBuilds_;
    }

    uint64 MaterialValueUpdateCount() const noexcept {
        return materialValueUpdates_;
    }

    // 마지막 AddScenePasses의 그림자 view(ShadowFrame::views 순)마다 캐시 방식이다(43.5c절 BW3a —
    // 시험·진단). 그림자를 그리지 않은 프레임은 비어 있다.
    Span<const ShadowCacheMode> LastFrameShadowCacheModes() const noexcept {
        return lastFrameShadowCacheModes_.View();
    }

    // 마지막 AddScenePasses가 기록한 지형 그리기다(45.2.10절 TNR1b3b2 — 기록 순, 시험·진단). pass
    // 묶음마다 pass·행·레코드 시작·LOD 블록 시작·LOD index 범위·fallback heightmap 여부다.
    Span<const TerrainDrawRecord> LastFrameTerrainDraws() const noexcept {
        return lastFrameTerrainDraws_.View();
    }

    // 마지막 AddScenePasses가 export한 view의 HZB다(시험·진단 readback, 다음 프레임의 PreviousHzb).
    RendererHzbHandles LatestHzb(RenderSceneId scene, ViewId view) const noexcept;

    // 마지막 AddScenePasses가 export한 view의 GTAO 시간 필터 출력(RGBA8Unorm R, 장면 extent — 다음
    // 프레임 이력, 30.4절 RS7c3b)이다. GTAO가 없던 view는 null이다. 시험·진단 readback용이다(출력
    // GraphTexture는 렌더러가 이미 export했다 — 다시 export하지 않는다).
    RenderHandle LatestGtaoHistory(RenderSceneId scene, ViewId view) const noexcept;

    // 마지막 AddScenePasses가 구한 view의 Radia 확산 간접광(RGBA16Float, view 사각형의 폭 × 높이
    // 2배 — RadiaProbeTargets::gather)이다. 구하지 않은 view는 null이다. 시험·진단 readback용이고
    // handle은 렌더러의 것이다.
    RenderHandle LatestRadiaGather(RenderSceneId scene, ViewId view) const noexcept;

    // 같은 view의 추적한 반사(RadiaReflectionTargets::accumulated·frames)다. 추적하지 않은 view는
    // 모두 null이다. 시험·진단 readback용이고 handle은 렌더러의 것이다.
    struct RadiaReflectionHistoryInfo {
        RenderHandle accumulated;
        RenderHandle frames;
    };

    RadiaReflectionHistoryInfo LatestRadiaReflection(RenderSceneId scene,
                                                     ViewId view) const noexcept;

    // 같은 view의 누적한 간접광 볼륨(RadiaTranslucencyTargets::accumulated)과 그 배치다. 만들지
    // 않은 view는 null이다. 용도와 수명은 위와 같다.
    struct RadiaTranslucencyHistoryInfo {
        RenderHandle volume;
        RadiaTranslucencyLayout layout;
    };

    RadiaTranslucencyHistoryInfo LatestRadiaTranslucency(RenderSceneId scene,
                                                         ViewId view) const noexcept;

    // 간접광 볼륨이 읽는, view마다의 world probe다(37.5p절 — 시험·진단의 되읽기).
    const RadiaWorldProbeGpu& RadiaTranslucencyProbes() const noexcept {
        return radiaTranslucencyProbes_;
    }

    // 마지막 AddScenePasses의 view VoxelConeTracing 상태다(36.5절 VC2b — 시험·진단 readback).
    // atlas(RGBA8 3D, r = opacity)·페이지 테이블(R32Uint 3D) export handle, clipmap, 이번 프레임에
    // voxel화한 페이지와 voxel화 section 수(페이지 × section)다. 요청이 없던 view는 모두 비어 있다.
    // clipmap·updates는 다음 AddScenePasses까지 유효하다.
    struct VoxelConeTracingInfo {
        RenderHandle atlas;
        RenderHandle pageTable;
        // 재질 atlas 셋(albedo·법선·emissive — 36.4b절 VC4a, 재질 voxel화가 없으면 null)이다.
        RenderHandle materialAtlases[VoxelMaterialAtlasCount];
        // radiance atlas(RGBA16Float — 36.4b절 VC4b, 주입이 없으면 null — 전파가 있으면 마지막
        // bounce)와 직접 주입 R₀(36.4c절 VC5 — 전파가 있을 때만)다.
        RenderHandle radianceAtlas;
        RenderHandle directRadianceAtlas;
        // 시간 필터 history(36.4e절 VC7b — 마지막 프레임 irradiance(rgb, a = V)·반사·device Z,
        // 필터를 끄면 null)와 그 프레임의 회전 kernel n이다.
        RenderHandle historyLighting;
        RenderHandle historySpecular;
        RenderHandle historyDepth;
        uint32 temporalFrame = 0;
        // 마지막 프레임에 직접광을 다시 주입한 단계 비트다(43.5a절 BW1 — 0이면 직전 radiance를
        // 그대로 썼다).
        uint32 injectedLevels = 0;
        // 시간 분할 재조명(36.6b절 BW5b)의 대기 brick 수와 마지막 프레임에 주입한 brick 수다.
        uint32 relightPending = 0;
        // 대기 표가 빈 뒤 모든 brick을 다시 주입할 횟수다(전파가 있을 때 — 36.7.7절).
        uint32 relightRounds = 0;
        uint32 injectedBricks = 0;
        // 6방향 텍스처(36.6d절 BW5d — 홀수·짝수 단계, 끄면 null)다.
        RenderHandle directionalOdd;
        RenderHandle directionalEven;
        const VoxelClipmap* clipmap = nullptr;
        Span<const VoxelPageUpdate> updates;
        uint64 sectionCount = 0;
    };

    VoxelConeTracingInfo LatestVoxelConeTracing(RenderSceneId scene, ViewId view) const noexcept;

    // 이 렌더러가 장치에서 쓸 수 있는 동적 GI·반사 방식 능력이다(36.4a절·37.5m절 6). 호스트가
    // Renderer::SetIndirectLightingCaps로 넣는다.
    IndirectLightingCaps IndirectLightingCapsFor(const graphics::Device& device) const noexcept;

    // 이 렌더러가 장치에서 구운 그림자 mask를 읽는 경로다(30.6.7절 RS7e2b — 프로젝트 셰이더의 정적
    // 조명과 색 대상 수, 장치의 색 대상 수와 대상마다의 쓰기 mask). 호스트가
    // Renderer::SetStaticShadowCaps로 넣는다.
    StaticShadowCaps StaticShadowCapsFor(const graphics::Device& device) const noexcept;

    // 엔진 셰이더 집합에 편집 보기 모드 Lightmap Density의 셰이더(정점 입력 넷)가 다 있는가다(Ignis
    // 14.19.3절 — 개발 전용이라 Shipping 라이브러리에는 없다). 호스트가
    // Renderer::SetLightmapDensityShaders로 넣는다.
    bool HasLightmapDensityShaders() const noexcept;

    // Stationary Light Overlap의 셰이더(Ignis 14.19.4절 — 개발 전용)가 있는가다. 호스트가
    // Renderer::SetStationaryLightOverlapShaders로 넣는다.
    bool HasStationaryLightOverlapShaders() const noexcept {
        return stationaryLightOverlap_.IsOpen();
    }

    // 이 장치에서 쓸 수 있는 장면 거리장 능력이다(37.5b절 RDD16). 호스트가
    // Renderer::SetDistanceFieldCaps로 넣는다.
    DistanceFieldCaps DistanceFieldCapsFor(const graphics::Device& device) const noexcept {
        DistanceFieldCaps caps = DistanceFieldCapsOf(device);
        caps.radia = caps.global && RadiaLightingSupported(device);
        return caps;
    }

    // 이 장치에서 쓸 수 있는 광선 추적 장면의 능력이다(Docs/Design/RayScene 4장). 호스트가
    // Renderer::SetRaySceneCaps로 넣는다.
    RaySceneCaps RaySceneCapsFor(const graphics::Device& device) const noexcept {
        RaySceneCaps caps;
        caps.supported = device.Caps().features.rayQuery && rayScenes_.IsOpen();
        caps.hitMaterials = caps.supported && rayHitGather_.IsOpen() && project_ != nullptr &&
                            project_->Library().Facts().rayHitMaterials;
        // 배경의 색 있는 투과를 dual-source로 합성한다(RayScene 10.13.3절).
        caps.pathTracing =
            caps.supported && pathTracing_.IsOpen() && device.Caps().features.dualSourceBlend;
        return caps;
    }

    // 광선 추적 장면의 GPU 자원이다(시험·진단).
    RaySceneGpu& RayScenes() noexcept {
        return rayScenes_;
    }

    const RaySceneGpu& RayScenes() const noexcept {
        return rayScenes_;
    }

    // Polyte의 지금 상태다. 화면의 값은 몇 프레임 늦다(Docs/Design/Polyte 6.5.3절).
    PolyteStatistics PolyteStatisticsNow() const noexcept;

    // Polyte의 GPU 자원이다(binding 조회).
    const PolyteGpu& Polyte() const noexcept {
        return polyte_;
    }

    // 장면 거리장의 GPU 자원이다(37.5b절 3.4 — binding 조회, 시험·진단의 표본 대조).
    DistanceFieldGpu& DistanceFields() noexcept {
        return distanceFields_;
    }

    const DistanceFieldGpu& DistanceFields() const noexcept {
        return distanceFields_;
    }

    // view마다의 전역 거리장이다(37.5c절 3.4 — binding 조회, 시험·진단의 표본 대조와 되읽기).
    GlobalDistanceFieldGpu& GlobalDistanceFields() noexcept {
        return globalDistanceFields_;
    }

    const GlobalDistanceFieldGpu& GlobalDistanceFields() const noexcept {
        return globalDistanceFields_;
    }

    // 장면마다의 Radia 표다(37.5f절 4.1 — binding 조회, 시험·진단의 표 대조).
    RadiaSceneGpu& RadiaScenes() noexcept {
        return radiaScenes_;
    }

    const RadiaSceneGpu& RadiaScenes() const noexcept {
        return radiaScenes_;
    }

    // 장면마다의 Radia surface cache atlas다(37.5g절 4.2 — 시험·진단의 되읽기).
    const RadiaSurfaceGpu& RadiaSurfaces() const noexcept {
        return radiaSurfaces_;
    }

    // 장면마다의 surface cache 조명 atlas다(37.5h절 3 — 시험·진단의 되읽기).
    const RadiaLightingGpu& RadiaLighting() const noexcept {
        return radiaLighting_;
    }

    // Radia view마다의 world probe다(37.5n절 3 — 시험·진단의 되읽기).
    const RadiaWorldProbeGpu& RadiaWorldProbes() const noexcept {
        return radiaWorldProbes_;
    }

    // 마지막 AddScenePasses가 export한 view의 TAA history(다음 프레임 SSR·TAA 입력 — 34.2절
    // RS10b)와 그 크기·preExposure다. TAA가 없던 view는 handle이 null이다. 시험·진단
    // readback용이다.
    // temporalAA가 거짓이면 시간 AA가 아닌 Forward+ SSR view의 장면 색 추출(34.2절 RS10d3)이고
    // rectMin·rectSize는 extent(size) 안 view 사각형이다.
    struct TemporalHistoryInfo {
        RenderHandle handle;
        IntVec2 size;
        float preExposure = 1.0f;
        IntVec2 rectMin;
        IntVec2 rectSize;
        bool temporalAA = true;
        // 이 history를 만든 TemporalAA 자리 방식이다(50.5절 UP1 — 외부 어댑터면 그 출력).
        TemporalUpscalerMethod method = TemporalUpscalerMethod::Builtin;
    };
    TemporalHistoryInfo LatestTemporalHistory(RenderSceneId scene, ViewId view) const noexcept;

    // 경로 추적의 잡음 제거기를 넣는다(Docs/Design/RayScene 11.5절). Open 뒤, 첫 프레임 앞에
    // 부른다(뒤에 넣으면 새로 쌓는 그림부터 쓴다). Close가 놓는다. 오류: null이면 InvalidArgument,
    // 이미 있으면 AlreadyRegistered.
    Result<void> SetPathTracingDenoiser(UniquePtr<PathTracingDenoiser> denoiser) noexcept;

    // TemporalAA 자리의 외부 업스케일러를 등록한다(Docs/Design/Renderer 50.5절 UP1 — UP2·UP3·UP4가
    // Open 뒤 부른다). 등록 때 QueryCaps(caps)로 그 방식의 쓸 수 있음(지원·비율 범위)을 적는다.
    // 오류: null·Builtin·알 수 없는 방식 InvalidArgument, 그 방식이 이미 있으면 AlreadyRegistered,
    // Kind가 Temporal이 아니면 InvalidArgument. Close가 ReleaseAll 뒤 놓는다.
    Result<void> SetTemporalUpscalerAdapter(const graphics::DeviceCaps& caps,
                                            UniquePtr<TemporalUpscalerAdapter> adapter) noexcept;

    // 방식마다의 쓸 수 있음이다(등록 전이면 모두 등록 안 됨).
    const TemporalUpscalerAvailability& TemporalUpscalerAvailabilityInfo() const noexcept {
        return temporalUpscalerAvailability_;
    }

    // 마지막 AddScenePasses가 view에 고른 TemporalAA 자리 방식이다(없는 장면·view는 Builtin).
    TemporalUpscalerMethod LatestTemporalUpscaler(RenderSceneId scene, ViewId view) const noexcept;

    // 마지막 AddScenePasses가 export한 view의 SSR 시간 필터 출력(다음 프레임 history — 34.2절
    // RS10c)과 그 extent·사각형·preExposure다. 그 pass를 돌리지 않은 view는 handle이 null이다.
    // 시험·진단 readback용이다(렌더러가 이미 export했다 — 다시 export하지 않는다).
    struct ScreenSpaceReflectionHistoryInfo {
        RenderHandle handle;
        IntVec2 extent;
        IntVec2 rectMin;
        IntVec2 rectSize;
        float preExposure = 1.0f;
    };
    ScreenSpaceReflectionHistoryInfo LatestScreenSpaceReflectionHistory(RenderSceneId scene,
                                                                        ViewId view) const noexcept;

    // 마지막 AddScenePasses가 export한 view의 Burley 품질 history(RGBA16Float, 산란 extent — 다음
    // 프레임 재투영 입력, 32.9.5절 RS9b4b2)다. Burley 갈래를 타지 않은 view는 null이다. 시험·진단
    // readback용이다(출력 subsurfaceQualityHistory는 렌더러가 이미 export했다 — 다시 export하지
    // 않는다).
    RenderHandle LatestSubsurfaceHistory(RenderSceneId scene, ViewId view) const noexcept;

    // HZB 텍스처 형식이다(첫 AddScenePasses가 고른다 — 그 전은 Unknown, 22.9.1절 결정 RA6).
    // 장면 깊이 형식이다(첫 AddScenePasses가 RendererSceneDepthFormats에서 고른다 — 그 전은
    // Unknown, 30.5절 RS7d0).
    graphics::PixelFormat SceneDepthFormat() const noexcept {
        return sceneDepthFormat_;
    }

    graphics::PixelFormat HzbPixelFormat() const noexcept {
        return hzb_.ready ? hzb_.format : graphics::PixelFormat::Unknown;
    }

    // 장면의 GPU 자원을 놓는다(Renderer::RemoveScene과 함께 — 22.7절 개정 25): 상수 블록은 장치
    // Retire, GPU Scene 버퍼·HZB handle은 retired에 붙인다. 없는 장면은 아무것도 하지 않는다.
    void RemoveScene(graphics::Device& device, RenderSceneId scene,
                     Array<RenderHandle>& retired) noexcept;

private:
    struct SceneBuffers;

    // 이번 프레임 view마다 TemporalAA 자리 방식을 정하고 Warning·어댑터 history 놓기를 한다(50.5절
    // UP1 3·6 — AddScenePasses가 history 잇기 앞에서 부른다).
    void UpdateTemporalUpscalerViews(SceneBuffers& buffers,
                                     Span<const RenderViewResult> frameViews) noexcept;
    // 어댑터 방식의 (scene, view) history를 놓는다(Builtin·등록 안 됨은 아무것도 하지 않는다).
    void RetireTemporalUpscalerView(RenderSceneId scene, ViewId view,
                                    TemporalUpscalerMethod method) noexcept;
    // 등록한 어댑터마다 놓은 렌더 handle을 retired에 붙인다(50.6절 UP2c — AddScenePasses·장면
    // 제거·Close).
    void TakeTemporalUpscalerHandles(Array<RenderHandle>& retired) noexcept;
    // view 하나의 export한 HZB다.
    struct HzbEntry {
        ViewId view;
        RendererHzbHandles handles;
    };

    // view 하나의 export한 노출 텍스처다(29.3절 — HZB 이력과 같은 수명 규칙).
    struct ExposureEntry {
        ViewId view;
        RenderHandle handle;
    };

    // view 하나의 반투명 조명 볼륨 history 경계다(52.5절 TLV1 — UE view state
    // TranslucencyLighting, 위치 고정 debug의 근거).
    struct TranslucencyLightingVolumeViewEntry {
        ViewId view;
        TranslucencyLightingVolumeHistory history;
    };

    // view 하나의 노출 readback 상태다(51.4.1절 PP1a — ring·직전 값·알림).
    struct ExposureReadbackState {
        ViewId view;
        ReadbackRing ring;
        ViewExposureFeedback feedback;
        bool badValueReported = false;
        // 회수 실패·요청 실패·판 상태 오류를 따로 한 번씩 알린다.
        bool collectFailureReported = false;
        bool requestFailureReported = false;
        bool boardStateReported = false;
        // ring이 가득 차 요청을 건너뛴 연속 프레임 수와 그 알림이다(ExposureReadbackStallFrames).
        uint32 fullSkips = 0;
        bool stallReported = false;
    };

    // view 하나의 export한 TAA history다(29.9절 — 크기가 바뀌어도 이어 쓴다, render path 바뀜은
    // historyReset이 덮는다).
    // temporalAA가 거짓이면 시간 AA가 아닌 Forward+ view의 장면 색 추출(34.2절 RS10d3 — UE
    // PostProcessing.cpp:3484–3499, Forward+ SSR 추적 색만 읽는다)이고 size는 그 extent, rectMin·
    // rectSize는 그 안 view 사각형이다(TAA history는 원점·size).
    struct TemporalHistoryEntry {
        ViewId view;
        RenderHandle handle;
        IntVec2 size;
        float preExposure = 1.0f;
        IntVec2 rectMin;
        IntVec2 rectSize;
        bool temporalAA = true;
        // 이 history를 만든 방식이다(50.5절 UP1 5 — 다음 프레임은 같은 방식일 때만 잇는다).
        TemporalUpscalerMethod method = TemporalUpscalerMethod::Builtin;
        // 업스케일러가 왜곡한 색이면(54.8절 TS5c) 그 왜곡이다. SSR은 StraightenHistory로 되돌려
        // 읽는다.
        LensDistortionPlan distortion;
    };

    // SSR이 추적하는 이전 색과 그 텍스처 크기, view 사각형이다.
    struct TracedHistory {
        GraphTexture color;
        IntVec2 extent;
        IntVec2 rectMin;
        IntVec2 rectSize;
    };

    // view 하나의 export한 GTAO 시간 필터 출력이다(30.4절 RS7c3b — TAA history와 같은 수명, 크기가
    // 바뀌어도 자기 extent·사각형으로 읽는다).
    struct GtaoHistoryEntry {
        ViewId view;
        RenderHandle handle;
        IntVec2 extent;
        IntVec2 rectMin;
        IntVec2 rectSize;
    };

    // view 하나의 export한 SSR 시간 필터 출력이다(34.2절 RS10c — 이번 프레임에 그 pass를 돌린
    // view만 이어 쓴다, historyReset이면 버린다. 크기가 바뀌어도 자기 extent·사각형으로 읽는다).
    struct ScreenSpaceReflectionHistoryEntry {
        ViewId view;
        RenderHandle handle;
        IntVec2 extent;
        IntVec2 rectMin;
        IntVec2 rectSize;
        float preExposure = 1.0f;
    };

    // view 하나의 export한 DOF 입력 TAA 결과다(51.5.9절 PP2d — SSR 시간 필터 출력과 같은 수명).
    // coc는 알파 view만 있다(아니면 null).
    struct DepthOfFieldHistoryEntry {
        ViewId view;
        RenderHandle color;
        RenderHandle coc;
        IntVec2 viewSize;
        int32 divisor = 0;
        float preExposure = 1.0f;
    };

    // view 하나의 export한 재투영 가시화 색이다(51.6.8절 PP3e — 다음 프레임의 이전 색, SSR 시간
    // 필터 출력과 같은 수명).
    struct ReprojectionColorEntry {
        ViewId view;
        RenderHandle handle;
        IntVec2 size;
    };

    // 준비해 둔 convolution bloom 커널 하나다(51.8.11절 PP5c). 같은 key의 view들이 함께 쓴다.
    // textures는 이번 프레임 그래프의 핸들이고(아직 import하지 않았으면 null), used는 마지막
    // AddScenePasses가 썼는가다.
    static constexpr uint32 BloomKernelTextureCount = 3;
    struct BloomKernelEntry {
        BloomKernelKey key;
        RenderHandle spectrum;
        RenderHandle centerEnergy;
        RenderHandle scatterEnergy;
        BloomKernelTextures textures;
        bool used = false;
    };

    // view 하나의 export한 볼륨 안개 history다(40.5c절 VF3 — 산란 볼륨·보수 깊이(없으면 null)와 그
    // 프레임 격자·Z 분포·노출 전 배율. historyReset이면 버리고, 격자·Z가 바뀌면 쓰지 않는다).
    // view 하나의 export한 광선 축 TAA 결과다(40.5h절 LS1c — 가림은 광원 id가 null, bloom은 광원
    // id). historyReset이면 버리고, 다운샘플 크기가 바뀌면 쓰지 않는다.
    struct LightShaftHistoryEntry {
        ViewId view;
        RenderLightId light;
        bool bloom = false;
        RenderHandle handle;
        IntVec2 size;
    };

    // view 하나의 export한 거친 굴절 배경 TAA 결과(원점 사각형)와 그 크기·노출 전 배율이다(53.10절
    // FU10). historyReset이면 버린다.
    struct RoughRefractionHistoryEntry {
        ViewId view;
        RenderHandle handle;
        IntVec2 size;
        float preExposure = 1.0f;
    };

    // view 하나의 export한 볼륨 구름 재구성 결과다(44.5c절 VC3 — UE VolumetricReconstructRT
    // ping-pong): 색·깊이, 크기, 프레임 번호, 노출 전 배율, min/max 갈래(44.5g절 VC8c)면 closest
    // 색, 볼륨 렌더 타깃 방식(44.5g절 VC8e1 — 0 또는 2), 만든 view의 시간
    // (초 — 바람 재투영). historyReset이면 버리고, 방식·크기나
    // min/max 갈래가 바뀌면 쓰지 않는다(깊이 형식·순환이 다르다).
    struct VolumetricCloudHistoryEntry {
        ViewId view;
        RenderHandle color;
        RenderHandle depth;
        IntVec2 size;
        uint32 frameId = 0;
        float preExposure = 1.0f;
        RenderHandle secondary;
        bool minMax = false;
        uint32 mode = 0;
        float time = 0.0f;
    };

    // view·맵 칸 하나(대기 광원 0·1, VolumetricCloudSkyAoSlot은 sky AO)의 export한 구름 맵이다
    // (44.5d절 VC4·44.5e절 VC5b — 다음 프레임에 retire).
    struct VolumetricCloudShadowEntry {
        ViewId view;
        uint32 light = 0;
        RenderHandle traced;
        IntVec2 tracedSize;
        RenderHandle map;
        IntVec2 mapSize;
        VolumetricCloudShadowMap space;
    };

    struct VolumetricFogHistoryEntry {
        ViewId view;
        RenderHandle scattering;
        RenderHandle conservativeDepth;
        IntVec3 grid;
        Vec3d zParams;
        float preExposure = 1.0f;
    };

    // view 하나의 export한 반투명 조명 볼륨 history다(52.10절 TLV5a — UE
    // FTranslucencyLightingViewState HistoryAmbient·HistoryDirectional): cascade마다 temporal pass
    // 뒤·공간 blur 앞의 볼륨과 그 Dim이다. marks는 그 프레임의 소비 표지다(52.11절 TLV5b3 — 표지
    // 목록이 있던 프레임만, 아니면 null — UE HistoryMark).
    struct TranslucencyLightingVolumeHistoryEntry {
        ViewId view;
        RenderHandle ambient[TranslucencyLightingVolumeCascadeCount];
        RenderHandle directional[TranslucencyLightingVolumeCascadeCount];
        RenderHandle marks[TranslucencyLightingVolumeCascadeCount] = {};
        int32 dim = 0;
    };

    // view 하나의 export한 Burley 품질 history다(32.9.5절 RS9b4b2 — 산란 extent가 같을 때만 이어
    // 쓴다, UE처럼 historyReset에도 남긴다. 그 프레임 Burley 갈래를 타지 않으면 버린다).
    struct SubsurfaceHistoryEntry {
        ViewId view;
        RenderHandle handle;
        IntVec2 extent;
    };

    // whole-scene 그림자 캐시 항목 하나다(43.5c절 BW3a — UE FCachedShadowMapData): (광원 행, 면)의
    // 정적 깊이(타일 크기, atlas 형식 — export handle, 다시 그리는 중이면 null)와 만들 때의
    // 투영·정적 시전 서명(머티리얼 변화 포함 — ShadowStaticCaster), 마지막 사용 시각(초)이다.
    struct ShadowCacheEntry {
        explicit ShadowCacheEntry(Allocator& allocator) noexcept : casters(allocator) {
        }

        RenderHandle depth;
        ShadowViewSetup projection;
        Array<ShadowStaticCaster> casters;
        // Polyte로 그린 몫이 있으면 그때의 PolyteListGpu::Revision이다(없으면 0).
        uint64 polyteRevision = 0;
        double lastUsedSeconds = 0.0;
        // 텍스처 byte 수(예산 계산)다.
        uint64 bytes = 0;
        // 정적 pass가 서명의 caster를 모두 제대로 그렸는가다(45.2.10절 TNR1b3b2 — 지형 caster를
        // heightmap Pending fallback·상한 초과·공유 기하·셰이더·기록 실패로 덜 그리면 거짓). 거짓인
        // 항목은 서명이 같아도 재사용하지 않는다. ExportShadowCacheEntry가 값을 다 쓴 뒤 정한다.
        bool complete = false;
    };

    // 지형 행의 heightmap 상태를 마지막으로 알린 값이다(45.2.10절 — 상태가 바뀔 때 Warning 한 번).
    struct TerrainHeightmapReport {
        RenderHandle heightmap;
        RenderResourceState state = RenderResourceState::Ready;
    };

    // 파라미터 컬렉션 하나의 상수 버퍼다.
    struct CollectionConstants {
        AssetId collection;
        ContentHash layout;
        // 장면의 값이면 RenderMaterialCollectionValues::revision이다.
        uint64 revision = 0;
        graphics::ConstantBufferHandle buffer;
    };

    struct SceneBuffers {
        explicit SceneBuffers(Allocator& allocator) noexcept
            : replacedInstanceData(allocator), collections(allocator), viewConstants(allocator),
              editorViewConstants(allocator), customDepthViewConstants(allocator),
              terrainGrassViewConstants(allocator), surfaceTraceViewConstants(allocator),
              targetDrawViewConstants(allocator), translucentVelocityViewConstants(allocator),
              shadowConstants(allocator), shadowViewConstants(allocator),
              translucentShadowConstants(allocator), shadowCache(allocator),
              voxelMaterialConstants(allocator), radiaViewConstants(allocator),
              virtualTextureViewConstants(allocator), virtualTexturePassConstants(allocator),
              postMaterialConstants(allocator), postMaterialOverrides(allocator),
              particleMaterialConstants(allocator), fogConstants(allocator),
              skyAtmosphereConstants(allocator), forwardSsrConstants(allocator),
              captureSkyLightConstants(allocator), dynamicGiSkyLightConstants(allocator),
              volumetricCloudConstants(allocator), volumetricCloudShadowConstants(allocator),
              latestVolumetricCloudShadow(allocator), cloudShadowSamplingConstants(allocator),
              cloudSkyAoSamplingConstants(allocator),
              translucencyLightingVolumeConstants(allocator),
              translucencyVolumeMarkViewConstants(allocator),
              translucencyVolumeMarkConstants(allocator),
              translucencyLightingVolumeViews(allocator),
              latestTranslucencyLightingVolume(allocator),
              previousTranslucencyLightingVolume(allocator), latestHzb(allocator),
              previousHzb(allocator), latestExposure(allocator), previousExposure(allocator),
              temporalExposure(allocator), latestExposureReadback(allocator),
              exposureReadbacks(allocator), latestTemporal(allocator), previousTemporal(allocator),
              latestSsrInput(allocator), previousSsrInput(allocator),
              temporalUpscalerViews(allocator), latestGtaoHistory(allocator),
              previousGtaoHistory(allocator), radiaGather(allocator), rayShadowHistory(allocator),
              pathTracingHistory(allocator), latestSsrHistory(allocator),
              previousSsrHistory(allocator), latestDepthOfFieldHistory(allocator),
              previousDepthOfFieldHistory(allocator), latestReprojectionColor(allocator),
              previousReprojectionColor(allocator), bloomKernels(allocator),
              latestSubsurfaceHistory(allocator), previousSubsurfaceHistory(allocator),
              latestVolumetricFog(allocator), previousVolumetricFog(allocator),
              latestLightShaft(allocator), previousLightShaft(allocator),
              latestRoughRefraction(allocator), previousRoughRefraction(allocator),
              latestVolumetricCloud(allocator), previousVolumetricCloud(allocator),
              toonProfileAtlasLayout(allocator), specularProfileAtlasLayout(allocator),
              rectLightAtlasLayout(allocator), lightProfileAtlasLayout(allocator),
              voxelViews(allocator), volumeLightmap(allocator), terrainHeightmapReports(allocator),
              terrainRecordFailures(allocator), radiaFeedbackBytes(allocator) {
        }

        RenderSceneId scene;
        RenderHandle instanceData;
        uint32 capacity = 0;
        // 다음 프레임부터 쓸 더 큰 버퍼(55.4절)와 그 행 수다.
        RenderHandle nextInstanceData;
        uint32 nextCapacity = 0;
        bool growthFailureReported = false;
        // 바꾼 옛 버퍼다. AddScenePasses가 지연 해제로 넘긴다.
        Array<RenderHandle> replacedInstanceData;
        // 인스턴스 묶음의 값과 custom data다(InstanceGroupData·InstanceCustomData).
        SceneTableBuffer instanceGroups;
        SceneTableBuffer instanceCustom;
        // 마지막 UploadScene의 Renderer 프레임 번호다(AddScenePasses 순서 검사).
        uint64 uploadedFrame = 0;
        // 겹침 보기의 광원 목록이 없다고 알렸는가다. 목록이 생기면 거짓으로 돌아간다.
        bool stationaryLightOverlapMissingReported = false;
        UniquePtr<ConstantBlock> sceneConstants;
        // 장면이 가진 파라미터 컬렉션 값의 버퍼다(MaterialSystem 9.9절). UploadScene이 맞춘다.
        Array<CollectionConstants> collections;
        // Polyte 섹션 상태 표다(Docs/Design/Polyte 6.3절).
        SceneTableBuffer polyteSections;
        // view 순번마다 View 상수 블록이다(장면마다 따로 — 같은 그래프에 장면이 여럿이어도 섞이지
        // 않는다).
        Array<UniquePtr<ConstantBlock>> viewConstants;
        // view 순번마다 편집 pass(hit proxy·선택 깊이 — 49.4·49.5절 SP-RN2)의 View 상수 블록이다.
        Array<UniquePtr<ConstantBlock>> editorViewConstants;
        // view 순번마다 custom depth pass(51.9.5절 PP6b)의 View 상수 블록이다.
        Array<UniquePtr<ConstantBlock>> customDepthViewConstants;
        // grass map 요청 순번마다 View 상수 블록이다(55.7절 TNR10).
        Array<UniquePtr<ConstantBlock>> terrainGrassViewConstants;
        // 표면 물리 재질 요청 순번마다 View 상수 블록이다(Docs/Design/MaterialSystem 21.6절).
        Array<UniquePtr<ConstantBlock>> surfaceTraceViewConstants;
        // render target 그리기 요청의 자리마다 View 블록 하나다(Docs/Design/RenderTargetTexture
        // 7.2절).
        Array<UniquePtr<ConstantBlock>> targetDrawViewConstants;
        // view 순번마다 MSAA view의 반투명 velocity pass(54.6절)가 쓰는 1표본 View 상수 블록이다.
        Array<UniquePtr<ConstantBlock>> translucentVelocityViewConstants;
        // 그림자 view 순번마다 ShadowDepth 상수 블록이다(26.6절).
        Array<UniquePtr<ConstantBlock>> shadowConstants;
        // 그림자 view 순번마다 머티리얼 문맥 View 상수 블록이다(53.3절).
        Array<UniquePtr<ConstantBlock>> shadowViewConstants;
        // 반투명 그림자 순번마다 TranslucentShadowDepth 상수 블록이다(52.12절 TLV6c2).
        Array<UniquePtr<ConstantBlock>> translucentShadowConstants;
        // whole-scene 그림자 캐시 항목이다(43.5c절 BW3a).
        Array<UniquePtr<ShadowCacheEntry>> shadowCache;
        // 재질 voxel화 slice마다 VoxelMaterial 상수 블록이다(36.4b절 VC4a).
        Array<UniquePtr<ConstantBlock>> voxelMaterialConstants;
        // 찍는 카드 페이지마다 View 상수 블록이다(37.5g절 4.1).
        Array<UniquePtr<ConstantBlock>> radiaViewConstants;
        // 그리는 가상 텍스처 페이지마다 View와 RuntimeVirtualTexturePass 상수 블록이다
        // (Docs/Design/VirtualTexture 6.3절).
        Array<UniquePtr<ConstantBlock>> virtualTextureViewConstants;
        Array<UniquePtr<ConstantBlock>> virtualTexturePassConstants;
        // 후처리 머티리얼 pass마다 PostMaterial 상수 블록이다(51.9.6절 PP6c).
        Array<UniquePtr<ConstantBlock>> postMaterialConstants;
        // 같은 번호의 pass가 머티리얼 상수 대신 쓰는 상수 버퍼다(51.9.7절 PP6d — view만의 값이
        // 없는 pass는 null). 다음에 그 번호를 쓸 때 놓는다.
        Array<graphics::ConstantBufferHandle> postMaterialOverrides;
        // 입자 묶음이 덮어쓴 머티리얼 상수(ParticleMaterialOverrides::Sets 순 — 53.13절 FU13)다.
        // 상수가 없는 벌은 null이고 다음 프레임에 놓는다.
        Array<graphics::ConstantBufferHandle> particleMaterialConstants;
        // view 순번마다 Fog 상수 블록이다(28.2절 — 안개가 있는 view만 채운다).
        Array<UniquePtr<ConstantBlock>> fogConstants;
        // view 순번마다 SkyAtmosphere 상수 블록이다(28.5절 — 대기가 있는 view만 채운다).
        Array<UniquePtr<ConstantBlock>> skyAtmosphereConstants;
        // view 순번마다 Forward+ screen-space 반사 상수 블록이다(34.2절 RS10d — 설정이 켜진
        // Forward+ view만 채운다).
        Array<UniquePtr<ConstantBlock>> forwardSsrConstants;
        // sky light 색 배율을 준 반사 capture의 상수 블록(job마다 하나 — 53.9절)이다.
        Array<UniquePtr<ConstantBlock>> captureSkyLightConstants;
        // view 순번마다 구운 하늘빛 대신 동적 하늘빛을 받는 SkyLight 상수 블록이다(30.6.5절 — 동적
        // 확산 GI를 그리고 sky light를 구운 view만 채운다).
        Array<UniquePtr<ConstantBlock>> dynamicGiSkyLightConstants;
        // view 순번마다 VolumetricCloud 상수 블록이다(44.5b절 VC2 — 구름을 그리는 view만 채운다).
        Array<UniquePtr<ConstantBlock>> volumetricCloudConstants;
        // 구름 맵 추적 상수(44.5d절 VC4·44.5e절 VC5b — view × 맵 칸(VolumetricCloudMapSlots)마다)와
        // 마지막 export한 맵이다.
        Array<UniquePtr<ConstantBlock>> volumetricCloudShadowConstants;
        Array<VolumetricCloudShadowEntry> latestVolumetricCloudShadow;
        // view 순번마다 CloudShadowSampling 상수 블록이다(44.5d절 VC4b — 모든 view가 채운다).
        Array<UniquePtr<ConstantBlock>> cloudShadowSamplingConstants;
        // view 순번마다 CloudSkyAoSampling 상수 블록이다(44.5e절 VC5b — 모든 view가 채운다).
        Array<UniquePtr<ConstantBlock>> cloudSkyAoSamplingConstants;
        // view 순번마다 TranslucencyLightingVolume 상수 블록이다(52.5절 TLV1 — 모든 view가 채운다).
        Array<UniquePtr<ConstantBlock>> translucencyLightingVolumeConstants;
        // view 순번마다 voxel 표지 pass의 View(축소 rect 사본)·TranslucencyVolumeMark 상수 블록이다
        // (52.11절 TLV5b2 — 표지를 그리는 view만 채운다).
        Array<UniquePtr<ConstantBlock>> translucencyVolumeMarkViewConstants;
        Array<UniquePtr<ConstantBlock>> translucencyVolumeMarkConstants;
        // view마다 반투명 조명 볼륨 history 경계다(52.5절 TLV1 — 이번 프레임에 없는 view는 놓는다).
        Array<TranslucencyLightingVolumeViewEntry> translucencyLightingVolumeViews;
        // 마지막 AddScenePasses가 export한 반투명 조명 볼륨 history와 이어 쓸 직전 것이다(52.10절
        // TLV5a — temporal이 켜진 view만 export한다).
        Array<TranslucencyLightingVolumeHistoryEntry> latestTranslucencyLightingVolume;
        Array<TranslucencyLightingVolumeHistoryEntry> previousTranslucencyLightingVolume;
        // 마지막 AddScenePasses가 export한 HZB(view마다)와 그 호출 전에 담겨 있던 직전 HZB다.
        Array<HzbEntry> latestHzb;
        Array<HzbEntry> previousHzb;
        // 마지막 AddScenePasses가 export한 노출과 그 호출 전에 담겨 있던 직전 노출이다.
        Array<ExposureEntry> latestExposure;
        Array<ExposureEntry> previousExposure;
        // TAA 노출 lookup(29.9절 — historyReset이어도 직전 노출, 이번 프레임에 있는 view만)이다.
        Array<ExposureEntry> temporalExposure;
        // 마지막 AddScenePasses가 export한 노출 readback 판(다음 AddScenePasses 시작에 요청한다)과
        // view마다 readback 상태다(51.4.1절 PP1a).
        Array<ExposureEntry> latestExposureReadback;
        Array<ExposureReadbackState> exposureReadbacks;
        // light grid 넘침 진단 상태와 마지막 AddScenePasses가 export한 판이다(53.4절 FU4 — 판은
        // 다음 AddScenePasses 시작에 요청한다. null이면 없음).
        LightGridFeedbackState lightGridFeedback;
        RenderHandle latestLightGridFeedback;
        // surface cache 되먹임(37.5l절)의 readback 상태와, 마지막 AddScenePasses가 export한 판과 그
        // byte 수(다음 AddScenePasses 시작에 요청한다), 이 그래프의 판이다.
        SizedReadbackRing radiaFeedback;
        RenderHandle latestRadiaFeedback;
        usize latestRadiaFeedbackBytes = 0;
        GraphTexture radiaFeedbackBoard;
        uint64 radiaFeedbackFrame = NumericLimits<uint64>::Max();
        // 마지막 AddScenePasses가 export한 TAA history와 이어 쓸 직전 history다.
        Array<TemporalHistoryEntry> latestTemporal;
        Array<TemporalHistoryEntry> previousTemporal;
        // view의 SSR 입력 자리 머티리얼이 만든 색이다(51.9.6절 PP6c — 있으면 SSR이 TAA history
        // 대신 추적한다). temporalAA·method는 쓰지 않는다.
        Array<TemporalHistoryEntry> latestSsrInput;
        Array<TemporalHistoryEntry> previousSsrInput;
        // view마다 지난 프레임 TemporalAA 자리 방식과 알린 Warning이다(50.5절 UP1 3·6).
        TemporalUpscalerViewStates temporalUpscalerViews;
        // 마지막 AddScenePasses가 export한 GTAO 이력과 이어 쓸 직전 이력이다(30.4절 RS7c3b).
        Array<GtaoHistoryEntry> latestGtaoHistory;
        Array<GtaoHistoryEntry> previousGtaoHistory;
        // Radia view마다 지난 프레임의 화면 probe와 확산 간접광이다(37.5m절 6).
        RadiaGatherHistoryList radiaGather;
        // view마다 지난 프레임의 잡음을 없앤 광선 추적 그림자다(Docs/Design/RayScene 7.5.6절).
        RayShadowHistoryList rayShadowHistory;
        // 경로 추적 view마다 쌓고 있는 그림이다(Docs/Design/RayScene 10.7절).
        PathTracingHistoryList pathTracingHistory;
        // 마지막 AddScenePasses가 export한 SSR 시간 필터 출력과 이어 쓸 직전 출력이다(34.2절
        // RS10c).
        Array<ScreenSpaceReflectionHistoryEntry> latestSsrHistory;
        Array<ScreenSpaceReflectionHistoryEntry> previousSsrHistory;
        // 마지막 AddScenePasses가 export한 DOF 입력 TAA 결과와 이어 쓸 직전 결과다(51.5.9절 PP2d).
        Array<DepthOfFieldHistoryEntry> latestDepthOfFieldHistory;
        Array<DepthOfFieldHistoryEntry> previousDepthOfFieldHistory;
        // 마지막 AddScenePasses가 export한 재투영 가시화 색과 이어 쓸 직전 색이다(51.6.8절 PP3e).
        Array<ReprojectionColorEntry> latestReprojectionColor;
        Array<ReprojectionColorEntry> previousReprojectionColor;
        // 준비해 둔 convolution bloom 커널이다(51.8.11절 PP5c). 한 프레임 쓰지 않으면 회수한다.
        Array<BloomKernelEntry> bloomKernels;
        // SMAA 넓이 테이블이다(53.8절 FU8 — 처음 쓰는 프레임에 만들고 계속 둔다). 그래프 텍스처는
        // 이번 그래프에서 처음 쓸 때 채운다.
        RenderHandle smaaArea;
        GraphTexture smaaAreaTexture{};
        // 마지막 AddScenePasses가 export한 Burley 품질 history와 이어 쓸 직전 history다(32.9.5절).
        Array<SubsurfaceHistoryEntry> latestSubsurfaceHistory;
        Array<SubsurfaceHistoryEntry> previousSubsurfaceHistory;
        // 마지막 AddScenePasses가 export한 볼륨 안개 history와 이어 쓸 직전 history다(40.5c절 VF3).
        Array<VolumetricFogHistoryEntry> latestVolumetricFog;
        Array<VolumetricFogHistoryEntry> previousVolumetricFog;
        Array<LightShaftHistoryEntry> latestLightShaft;
        Array<LightShaftHistoryEntry> previousLightShaft;
        Array<RoughRefractionHistoryEntry> latestRoughRefraction;
        Array<RoughRefractionHistoryEntry> previousRoughRefraction;
        // 마지막 AddScenePasses가 export한 볼륨 구름 재구성 결과와 이어 쓸 직전 것이다(44.5c절
        // VC3).
        Array<VolumetricCloudHistoryEntry> latestVolumetricCloud;
        Array<VolumetricCloudHistoryEntry> previousVolumetricCloud;
        // sky light(30.2절 RS7a2): 셰이딩 상수 블록(장면마다 하나), capture용
        // View(0)·SkyAtmosphere· Fog 상수 블록(capture 위치 값), 마지막 capture 결과(convolved
        // cube·SH — export handle)와 그 크기·찍은 desc다.
        UniquePtr<ConstantBlock> skyLightConstants;
        UniquePtr<ConstantBlock> skyCaptureView;
        UniquePtr<ConstantBlock> skyCaptureAtmosphere;
        UniquePtr<ConstantBlock> skyCaptureFog;
        // 실시간 capture 구름(44.5f절 VC6d1): face마다 View·VolumetricCloud 상수, 추적 안 Fog
        // 상수와 구름 그림자·sky AO 표본 상수(capture 위치 값)다.
        UniquePtr<ConstantBlock> skyCloudView[CubeFaceCount];
        UniquePtr<ConstantBlock> skyCloudConstants[CubeFaceCount];
        UniquePtr<ConstantBlock> skyCloudFog;
        UniquePtr<ConstantBlock> skyCloudShadowSampling;
        UniquePtr<ConstantBlock> skyCloudSkyAoSampling;
        RenderHandle skyCube;
        RenderHandle skyIrradiance;
        uint32 skyCubeSize = 0;
        // 실시간 capture 시간 분할(43.5e절 BW4)의 상태와 이어 쓰는 cube다: capture cube(mip 사슬)와
        // work convolved cube(skyCube가 ready cube — 한 바퀴가 끝나면 바꾼다).
        SkyLightTimeSliceState skyTimeSlice;
        RenderHandle skyCaptureCube;
        RenderHandle skyWorkCube;
        // 반사 capture cube array(30.3절 RS7b2 — 장면 수명, 키울 때 새 배열에 옛 층 복사)다.
        RenderHandle reflectionArray;
        // 그 slot마다의 평균 밝기 버퍼(30.6.8절 RS7e3)다. 배열과 함께 만들고 함께 놓는다.
        RenderHandle reflectionBrightness;
        uint32 reflectionArrayCubes = 0;
        uint32 reflectionArraySize = 0;
        // 마지막으로 찍은 반사 capture의 face 장면 색 cube export와 그 slot이다(44.5f절 VC6c2 —
        // 시험 readback, history 아님 — 다음 AddScenePasses가 놓는다).
        RenderHandle latestReflectionCaptureFaces;
        uint32 latestReflectionCaptureFacesSlot = 0;
        // 마지막으로 찍은 비실시간 sky light capture의 face 장면 색 cube export다(개정 453 — 시험
        // readback, 다음 AddScenePasses가 놓는다).
        RenderHandle latestSkyLightCaptureFaces;
        // 실시간 capture 구름의 시험 export(44.5f절 VC6d2 — SkyLightHandles 같은 이름 칸, 다음
        // AddScenePasses가 놓는다)다.
        RenderHandle latestSkyCloudAerialPerspective;
        RenderHandle latestSkyCloudTraceColor;
        RenderHandle latestSkyCloudTraceDepth;
        RenderSkyLightDesc skyCaptured;
        // 실시간이 아닌 sky light를 새로 찍을 때마다 오른다. 경로 추적의 누적이 다시 시작한다.
        uint64 skyCaptureSerial = 0;
        // subsurface profile atlas(32.6.10절 RS9b1b2b — export handle, 그 높이, 올린 값의 cache
        // revision)다. 값은 렌더러 전역이고 장면마다 텍스처 하나다(한 그래프에 장면 여럿 — 장면마다
        // 자기 handle을 import한다).
        RenderHandle subsurfaceAtlas;
        uint32 subsurfaceAtlasHeight = 0;
        uint64 subsurfaceAtlasRevision = 0;
        // toon profile atlas(ToonShading 5절 — export handle과 담은 내용)다. 내용이 같으면
        // import하고, 바뀌면 새로 만들어 export한다(옛 handle은 retired).
        RenderHandle toonProfileAtlas;
        ToonProfileAtlasLayout toonProfileAtlasLayout;
        // specular profile atlas(LayeredSurface 12.3절)다. 규칙은 toon profile atlas와 같다.
        RenderHandle specularProfileAtlas;
        SpecularProfileAtlasLayout specularProfileAtlasLayout;
        // rect light source texture atlas(32.14.5절 RS9e2c — export handle과 그 배치)다. 배치가
        // 같으면 import하고, 바뀌면 새로 그려 export한다(옛 handle은 retired).
        RenderHandle rectLightAtlas;
        RectLightAtlasLayout rectLightAtlasLayout;
        // 광원 profile atlas(32.14.6절 RS9e3 — slice 0 LTC 테이블, 1부터 IES, export handle과 그
        // 배치)다. 배치가 같으면 import하고, 바뀌면 새로 만들어 export한다(옛 handle은 retired).
        RenderHandle lightProfileAtlas;
        LightProfileAtlasLayout lightProfileAtlasLayout;
        // 배열이 RenderTarget 용도인가다(채우기 pass로 만들었다 — 광원 함수 slot을 그릴 수 있다,
        // 32.14.7절 RS9e4).
        bool lightProfileAtlasRenderTarget = false;
        // VoxelConeTracing을 요청한 view 상태(36.5절 VC2b — 그 프레임에 요청이 없으면 버린다)다.
        Array<UniquePtr<VoxelConeTracingViewState>> voxelViews;
        // 볼륨 라이트맵 텍스처(30.6.10절 RS7e4)다.
        VolumeLightmapGpu volumeLightmap;
        // 보기 모드 LightmapTexels의 texel 상태 버퍼(42.5g절)다.
        LightmapTexelBuffer lightmapTexels;
        // 지형 행마다 heightmap 상태를 알린 값이다(45.2.10절 TNR1b3b2 — 행 번호 순, 처음 쓰는
        // 행까지 늘린다).
        Array<TerrainHeightmapReport> terrainHeightmapReports;
        // 지형 행마다 기록 실패를 알린 단계다(같은 배열 규칙)와 이 장면의 지형 기록 프레임
        // 번호(AddScenePasses마다 1 는다)다.
        Array<TerrainRecordFailure> terrainRecordFailures;
        uint64 terrainRecordFrame = 0;
        // surface cache 되먹임의 판을 읽을 때 쓴다(프레임 사이에 다시 쓴다).
        Array<uint8> radiaFeedbackBytes;
    };

    // 한 장면 프레임의 sky light 셰이딩 자원이다(30.2절 RS7a2 — 그래프 자원).
    struct SkyLightGraphResources {
        GraphTexture cube;
        GraphTexture irradiance;
        // irradiance를 옮긴 버퍼와 옮길 때의 텍스처다(30.6.12절). 구운 조명이 있는 첫 view가
        // 만들고, sky face가 irradiance를 바꾸면 그 뒤의 view가 다시 만든다.
        GraphBuffer irradianceRows;
        GraphTexture irradianceRowsSource;
        GraphTexture preintegratedGf;
        // 광원 profile atlas(32.14.6절 RS9e3 — slice 0 rect light LTC 테이블, 1부터 IES)다.
        GraphTexture lightProfileAtlas;
        ConstantBlock* constants = nullptr;
        // constants 블록의 값이다(배율을 준 capture view가 색만 바꿔 쓴다 — 53.9절).
        SkyLightConstants values;
        // 이번 프레임에 sky face view가 채우는 장면 capture cube다(30.3절 RS7b5c2 — 그동안 cube·
        // irradiance는 검은 자원이고, 마지막 face가 필터 결과로 바꾼 뒤 null로 둔다).
        GraphTexture sceneCapture;
    };

    // 장면 sky light를 준비한다: 필요하면 capture하고(장면 대기 LUT를 먼저 만들어 luts에 둔다)
    // 셰이딩 자원·상수를 out에 둔다. sky light가 없으면 검은 cube·0 버퍼·셰이딩 없음 상수다.
    // 프레임의 반사 capture cube array다(새로 만들었으면 export할 것, 옛 배열 복사가 남았으면 첫
    // capture view가 한다).
    struct ReflectionArrayFrame {
        GraphTexture array;
        GraphTexture previous;
        // 배열과 짝인 slot 평균 밝기 버퍼(30.6.8절 RS7e3)다.
        GraphBuffer brightness;
        GraphBuffer previousBrightness;
        // 하늘을 뺀 capture에서 평균을 재려고 하늘을 빼지 않고 옮긴 임시 cube다(첫 face가 만든다).
        GraphTexture brightnessScratch;
        uint32 previousCubes = 0;
        uint32 cubes = 0;
        bool created = false;
        bool copyPending = false;
        // 새 배열의 복사하지 않는 slot(옛 cube 수부터 끝까지 — 키운 여유 포함)을 아직 지우지
        // 않았는가다. 셰이딩은 배열 전체를 읽으므로 이번 프레임에 찍지 않는 slot도 만들어져 있어야
        // 한다.
        bool clearPending = false;
        // 이번 그래프의 pass가 새 배열에 썼는가(쓴 배열만 export한다)다.
        bool written = false;
    };
    Result<void> PrepareReflectionCaptureArray(RenderHandleTable& handles, RenderGraph& graph,
                                               SceneBuffers& buffers,
                                               ReflectionArrayFrame& out) noexcept;
    // 배열을 키웠으면 옛 층을 새 배열로 한 번 복사하고, 새 배열의 나머지 slot을 검고 투명하게(0)
    // 지운다(30.3절 RS7b2 — 이번 프레임 첫 capture 쓰기 전에. 키운 여유 slot은 찍을 capture가
    // 없어도 셰이딩이 배열 전체를 읽는다).
    Result<void> CopyReflectionCaptureArray(RenderGraph& graph, PipelineCache& cache,
                                            const SharedConstantBindings& bindings,
                                            ReflectionArrayFrame& array) noexcept;
    // 이번 프레임의 지정 cube capture job을 face view 없이 slot에 쓴다(30.3절 RS7b5c). Ready가 아닌
    // cube(계약 밖)는 handle마다 Warning 한 번 뒤 다음 프레임에 다시 찍고, 쓰지 못한 slot은 검고
    // 투명하게 지운다.
    Result<void> AddSpecifiedReflectionCaptures(const graphics::Device& device,
                                                RenderHandleTable& handles, RenderGraph& graph,
                                                PipelineCache& cache, RenderSceneId scene,
                                                ReflectionArrayFrame& array) noexcept;
    // capture face view 하나의 장면 색을 capture cube에 옮기고 마지막 face면 축소·필터로 배열
    // slot에 쓴다(30.3절 RS7b2). 마지막 face면 face 장면 색 cube를 시험 readback으로 export한다
    // (44.5f절 VC6c2 — 같은 프레임 앞 job의 export는 retired로 넘긴다).
    Result<void> AddReflectionCaptureFace(RenderGraph& graph, PipelineCache& cache,
                                          const SharedConstantBindings& bindings,
                                          const RenderViewResult& view, GraphTexture sceneColor,
                                          GraphTexture sceneDepth, ReflectionArrayFrame& array,
                                          GraphTexture& scratch, SceneBuffers& buffers,
                                          Array<RenderHandle>& retired) noexcept;
    // profile 테이블을 atlas 값에 반영하고, 장면 텍스처가 올린 revision과 다르면 새 텍스처를 만들어
    // 올리고 export한다(옛 handle은 retired — UE도 profile이 바뀌면 텍스처 전체를 다시 만든다).
    // 32.6.10절 RS9b1b2b. 값 반영 실패는 Error 로그 뒤 옛 값을 쓴다(장면은 계속 그린다). out은
    // 이번 프레임 셰이딩이 읽는 atlas다(32.6.13절 RS9b2a — 한 번도 만들지 못했으면 기본 profile 한
    // 행 atlas).
    // 장면의 rect light source texture atlas를 이번 프레임 셰이딩 자원으로 둔다(32.14.5절 RS9e2c).
    // texture 있는 rect가 없거나 OpenGL ES 장치면(UE 모바일 — 셰이더가 읽지 않는다) 1×1 검은
    // 텍스처다. 채우기 셰이더가 없으면 Error 한 번 뒤 같은 검은 텍스처다.
    // VoxelConeTracing을 요청한 view마다 clipmap 갱신 페이지를 voxel화하고 페이지 테이블을
    // 올린다(36.5절 VC2b). 장치 능력·셰이더·설정이 없으면 렌더러마다 Warning·Error 한 번이고
    // 아무것도 넣지 않는다. imported·importedTextures는 같은 그래프의 메시 버퍼·텍스처 import
    // 목록이다(handle마다 한 번).
    Result<void> AddVoxelConeTracingPasses(graphics::Device& device,
                                           const RenderHandleTable& handles, RenderGraph& graph,
                                           PipelineCache& cache, SceneBuffers& buffers,
                                           const RenderScene& scene, const GpuScene& gpuScene,
                                           Array<ImportedBuffer>& imported,
                                           ImportedTextures& importedTextures,
                                           Array<RenderHandle>& retired) noexcept;
    Result<void>
    AddVoxelViewPasses(graphics::Device& device, const RenderHandleTable& handles,
                       RenderGraph& graph, PipelineCache& cache, const RenderScene& scene,
                       const GpuScene& gpuScene, const Vec3d& camera, uint32 materialUpdateLimit,
                       VoxelConeTracingViewState& state, Array<ImportedBuffer>& imported,
                       ImportedTextures& importedTextures, Array<RenderHandle>& retired) noexcept;
    // 결정 GI가 VoxelConeTracing이고 이번 그래프에 voxel 자원이 있는 view의 상태다(없으면
    // nullptr).
    VoxelConeTracingViewState* FindVoxelView(SceneBuffers& buffers,
                                             const RenderViewResult& view) const noexcept;
    // view가 voxel 확산 GI를 그리는가다. AddVoxelAmbientOcclusion이 화면 irradiance를 쓰는 조건과
    // 같다. 복셀 주입 뒤에 부른다.
    bool DrawsVoxelDiffuse(SceneBuffers& buffers, const RenderViewResult& view, bool deferred,
                           bool prepass) const noexcept;
    // 결정 GI가 VoxelConeTracing인 view의 화면 AO를 voxel AO로 바꾼다(36.4a절 VC3b — 화면 AO =
    // V × lerp(1, screen, ssaoAmount)). capture face view, 그 view의 voxel 상태가 없음(장치 능력·
    // 셰이더 없음 — 그쪽이 알린다)은 그대로 둔다. Forward+ prepass 끔은 Info 한 번, voxel AO
    // 셰이더 없음은 Error 한 번이다.
    Result<void>
    AddVoxelAmbientOcclusion(RenderGraph& graph, PipelineCache& cache, SceneBuffers& buffers,
                             const RenderViewResult& view, bool deferred, bool prepass,
                             const SharedConstantBindings& bindings, GraphTexture depth,
                             GraphTexture gbufferA, GraphTexture gbufferB, GraphTexture velocity,
                             GraphTexture white, GraphTexture& screen, GraphTexture& irradiance,
                             GraphTexture& specular, GraphTexture& translucencyVolume,
                             Array<RenderHandle>& retired) noexcept;
    // view 상태의 페이지 테이블 모든 brick에 직접광을 주입한다(36.4b절 VC4b — 매 프레임, radiance
    // atlas export·직전 것 retire). brick이 없으면 아무것도 하지 않는다. shadowAtlas는 이번 프레임
    // 장면 그림자 atlas(또는 1×1 대체)다 — voxel 전용 태양 그림자(36.6e절 BW5e)가 읽는다.
    Result<void> AddVoxelInjection(RenderGraph& graph, PipelineCache& cache,
                                   const RenderScene& scene, VoxelConeTracingViewState& state,
                                   GraphTexture shadowAtlas, Array<RenderHandle>& retired) noexcept;
    // 6방향 축소(36.6d절 BW5d)를 넣거나 이어 쓴다(RendererVoxelConeTracing.cpp). 설정이 꺼졌거나
    // radiance가 없으면 홀짝 텍스처를 놓는다.
    Result<void> AddVoxelDirectional(RenderGraph& graph, PipelineCache& cache,
                                     VoxelConeTracingViewState& state,
                                     Array<RenderHandle>& retired) noexcept;
    // 장면의 VoxelConeTracing view 상태 handle을 retired로 넘기고 버린다.
    void ReleaseVoxelViews(SceneBuffers& buffers, Array<RenderHandle>& retired) noexcept;
    Result<void> PrepareRectLightAtlas(graphics::Device& device, const RenderHandleTable& handles,
                                       RenderGraph& graph, PipelineCache& cache,
                                       SceneBuffers& buffers, Array<RenderHandle>& retired,
                                       GraphTexture& out) noexcept;
    // 한 장면 프레임의 그림자 캐시 계획이다(43.5c절 BW3a — ShadowFrame::views 순): 방식, 캐시
    // 텍스처 (Refresh면 새 그래프 텍스처, Reuse면 import), 항목 번호(SceneBuffers::shadowCache —
    // 없으면 NoShadowCacheEntry)다.
    static constexpr uint32 NoShadowCacheEntry = NumericLimits<uint32>::Max();
    struct ShadowCachePlan {
        explicit ShadowCachePlan(Allocator& allocator) noexcept
            : modes(allocator), textures(allocator), entries(allocator) {
        }

        Array<ShadowCacheMode> modes;
        Array<GraphTexture> textures;
        Array<uint32> entries;
        double now = 0.0;
    };

    // atlas 타일 하나의 캐시 복사다(43.5c절 BW3a).
    struct ShadowCacheCopyDraw {
        uint32 atlasX = 0;
        uint32 atlasY = 0;
        uint32 tileResolution = 0;
        GraphTexture cache;
    };

    // 그림자 캐시(43.5c절 BW3a — RendererShadowCache.cpp)다. OpenShadowCacheCopy는 엔진 집합의 복사
    // PS를 연다. PrepareShadowCache는 오래된·광원이 사라진 항목을 버리고 local view마다 방식을 정해
    // Refresh면 텍스처를 만들고 Reuse면 import한다. ExportShadowCacheEntry는 정적 pass를 넣은
    // Refresh view의 텍스처를 export해 항목에 둔다. AddShadowCacheCopyPass는 atlas를 지우고
    // 타일마다 캐시를 복사한다. ReleaseShadowCache는 장면의 항목을 모두 retire한다.
    Result<void> OpenShadowCacheCopy(ShaderSet& shaders, const SharedConstantSlotTable& slots,
                                     uint32& vertexEntry, FullscreenPixelShader& out) noexcept;
    Result<void> PrepareShadowCache(RenderHandleTable& handles, RenderGraph& graph,
                                    SceneBuffers& buffers, const ShadowFrame& frame, double now,
                                    ShadowCachePlan& plan, Array<RenderHandle>& retired) noexcept;
    // complete는 정적 pass가 서명의 caster를 모두 그렸는가다(ShadowCacheEntry::complete).
    Result<void> ExportShadowCacheEntry(RenderGraph& graph, SceneBuffers& buffers,
                                        const ShadowFrame& frame, const ShadowCachePlan& plan,
                                        usize view, bool complete) noexcept;
    Result<void> AddShadowCacheCopyPass(RenderGraph& graph, PipelineCache& cache,
                                        GraphTexture atlas,
                                        Span<const ShadowCacheCopyDraw> copies) noexcept;
    void ReleaseShadowCache(SceneBuffers& buffers, Array<RenderHandle>& retired) noexcept;

    // 장면의 광원 profile atlas를 이번 프레임 셰이딩 자원으로 둔다(32.14.6절 RS9e3 — 배치가 같으면
    // import, 아니면 새로 만든다: IES가 있고 채우기 셰이더가 있으면 slice마다 그리고, 아니면 LTC
    // slice와 IES 자리 1을 올린다 — 셰이더가 없는데 IES가 있으면 Error 한 번).
    Result<void> PrepareLightProfileAtlas(const RenderHandleTable& handles, RenderGraph& graph,
                                          PipelineCache& cache, SceneBuffers& buffers,
                                          Array<RenderHandle>& retired, GraphTexture& out) noexcept;

    // 렌더러 전역 SVT 테이블을 따라 GPU 자원을 이 그래프에 둔다(48.8절 9 — 장면 그래프 맨 앞):
    // 지운· 바뀐 행의 자원은 retired로 넘기고, 있는 자원은 들이고, 새 행은 만든다(page table 지우기
    // → tile 올리기 → page table 갱신). 없는 속성이 있으면 내장 검정 3D 텍스처를 만든다.
    Result<void> PrepareSparseVolumeTextures(graphics::Device& device,
                                             const RenderHandleTable& handles, RenderGraph& graph,
                                             PipelineCache& cache,
                                             Array<RenderHandle>& retired) noexcept;
    // 장치 자원이 Ready가 아니면 NotFound다(호출자가 놓고 다시 만든다).
    Result<void> ImportSparseVolumeTextureGpu(const RenderHandleTable& handles, RenderGraph& graph,
                                              const RenderSparseVolumeTexture& svt,
                                              SparseVolumeTextureGpuEntry& entry) noexcept;
    // 만들 수 없으면(형식·능력·크기·셰이더) entry.unavailable과 Warning 한 번이고 성공이다.
    Result<void> CreateSparseVolumeTextureGpu(graphics::Device& device, RenderGraph& graph,
                                              PipelineCache& cache,
                                              const RenderSparseVolumeTexture& svt,
                                              SparseVolumeTextureGpuEntry& entry) noexcept;
    // 자원을 retired로 넘기고 스트리밍 관리자를 Deactivate한다.
    void ReleaseSparseVolumeTextureGpu(SparseVolumeTextureGpuEntry& entry,
                                       Array<RenderHandle>& retired) noexcept;
    // 스트리밍 GPU 기록 거리(올리기 묶음·page table 갱신)를 SVT2 CS로 넣는다(48.9절 7).
    Result<void>
    RecordSparseVolumeTextureGpuUpdate(RenderGraph& graph, PipelineCache& cache,
                                       const RenderSparseVolumeTexture& svt,
                                       const SparseVolumeTextureGpuEntry& entry,
                                       const SparseVolumeTextureGpuUpdate& update) noexcept;
    // 렌더러 프레임마다 한 번 스트리밍 관리자를 갱신하고 출력을 기록한다(48.9절 7).
    Result<void>
    UpdateSparseVolumeTextureStreaming(RenderGraph& graph, PipelineCache& cache,
                                       const RenderSparseVolumeTextureTable& table) noexcept;
    // 장면의 toon profile atlas를 이번 프레임 셰이딩 자원으로 둔다. profile 값·폭·읽을 수 있는 패턴
    // texture가 그대로면 import하고, 하나라도 바뀌면 전체를 다시 만든다.
    Result<void> PrepareToonProfileAtlas(const RenderHandleTable& handles, RenderGraph& graph,
                                         PipelineCache& cache, SceneBuffers& buffers,
                                         Array<RenderHandle>& retired, GraphTexture& out) noexcept;
    // 장면의 specular profile atlas를 이번 프레임 셰이딩 자원으로 둔다(규칙은
    // PrepareToonProfileAtlas와 같다).
    Result<void> PrepareSpecularProfileAtlas(const RenderHandleTable& handles, RenderGraph& graph,
                                             PipelineCache& cache, SceneBuffers& buffers,
                                             Array<RenderHandle>& retired,
                                             GraphTexture& out) noexcept;
    Result<void> PrepareSubsurfaceProfileAtlas(graphics::Device& device,
                                               const RenderHandleTable& handles, RenderGraph& graph,
                                               SceneBuffers& buffers, Array<RenderHandle>& retired,
                                               GraphTexture& out) noexcept;
    // sky light 실시간 capture가 대기 ray march에 곱할 구름 그림자의 원본이다(44.5d절 VC4b5b — UE
    // 실시간 capture는 주 view 스냅숏의 맵을 읽는다): 맵 공간 주인 view(없으면 null — 맵 없음)와 그
    // view가 이번 프레임 만든 맵(없는 광원 null), 맵 공간, 맵 없는 광원 자리의 검정 1×1(처음 쓸 때
    // 만들어 view들과 함께 쓴다)이다.
    struct SkyCaptureCloudShadowSource {
        const RenderViewResult* owner = nullptr;
        GraphTexture maps[VolumetricCloudShadowMaxLights];
        const VolumetricCloudShadowMap* spaces = nullptr;
        GraphTexture* black = nullptr;
        // 주인 view의 구름 sky AO 맵과 그 공간(44.5e절 VC5b — 없으면 null)이다.
        GraphTexture skyAo;
        const VolumetricCloudShadowMap* skyAoSpace = nullptr;
        // 실시간 capture 구름(44.5f절 VC6d1)이 추적에 쓰는 장면 파라미터·import 목록과 표본할
        // 그림자 atlas(capture 구름 상수가 불투명 그림자를 끄면 읽지 않는 자리)다. 하나라도 없으면
        // 구름 없이 아래 반구만 합성한다(Warning 한 번).
        ImportedTextures* importedTextures = nullptr;
        const MeshPassParameters* sceneParameters = nullptr;
        GraphTexture shadowAtlas;
        // 그 그림자가 가상 그림자일 때 읽는 표와 풀이다(Docs/Design/VirtualShadows 8.4절).
        VirtualShadowReads virtualShadows;
    };
    Result<void> PrepareSkyLight(graphics::Device& device, RenderHandleTable& handles,
                                 RenderGraph& graph, PipelineCache& cache, RenderSceneId scene,
                                 SceneBuffers& buffers, Array<RenderHandle>& retired,
                                 SkyAtmosphereSceneLuts& luts, bool& lutsReady,
                                 const SkyCaptureCloudShadowSource& cloudShadow,
                                 SkyLightGraphResources& out) noexcept;
    // 시간 분할 실시간 capture의 이번 프레임 일(Full 말고)을 넣고 셰이딩이 읽을 ready cube·
    // irradiance를 준다(43.5e절 BW4 — RendererSkyLightTimeSlice.cpp). 한 바퀴가 끝났으면 먼저
    // ready·work cube를 바꾼다.
    Result<void> AddSkyLightTimeSlicePasses(
        graphics::Device& device, RenderHandleTable& handles, RenderGraph& graph,
        PipelineCache& cache, SceneBuffers& buffers, const SkyLightTimeSliceWork& work,
        const SkyLightCaptureInputs& inputs, const SkyCaptureCloudShadowSource& cloudSource,
        const SharedConstantBindings& bindings, uint32 size, Array<RenderHandle>& retired,
        GraphTexture& cube, GraphTexture& irradiance) noexcept;
    // 실시간 sky light capture 구름(44.5f절 VC6d1 — RendererSkyCloudCapture.cpp)이다. capture
    // cube 면 [firstFace, firstFace + faceCount)마다 SkyLightFrame에 구름이 있으면 저해상도 face
    // view로 추적하고, 합성 PS가 그 결과와 아래 반구 색을 capture cube mip 0에 섞는다(구름이
    // 없어도 아래 반구 때문에 합성은 돈다 — capture CS는 하늘·안개만 쓴다). 실패: 범위 밖
    // InvalidArgument, 블록 OutOfMemory, 그래프·파이프라인 오류.
    Result<void> AddSkyCloudCapturePasses(graphics::Device& device, RenderHandleTable& handles,
                                          RenderGraph& graph, PipelineCache& cache,
                                          SceneBuffers& buffers,
                                          const SkyCaptureCloudShadowSource& source,
                                          const SkyLightCaptureInputs& inputs, GraphTexture capture,
                                          uint32 firstFace, uint32 faceCount) noexcept;
    // 이 view에 DOF를 넣는가다(51.5.9절 PP2d). 켜진 view인데 셰이더가 없으면 Error 한 번이고
    // 거짓이다.
    bool DrawsDepthOfField(const RenderViewResult& view) noexcept;
    // 이 view에 motion blur를 그리는가다(51.6.7절 PP3c). 이력이 끊긴 프레임·capture view·velocity가
    // 없는 view는 거짓이다. 켜진 view인데 셰이더가 없으면 Error 한 번이고 거짓이다.
    bool DrawsMotionBlur(const RenderViewResult& view, const RendererSceneOutput& output) noexcept;
    // 후처리 사슬의 렌즈 입력(51.7.3절 PP4)을 채운다. view.post.lens가 가리키는 텍스처 가운데 Ready
    // 2D인 것만 import하고, 아니면 그 텍스처 없이 그리며 자리마다 Warning을 한 번 남긴다. inputs는
    // 사슬을 넣을 때까지 살아 있어야 한다.
    Result<void> PrepareLens(graphics::Device& device, const RenderHandleTable& handles,
                             RenderGraph& graph, ImportedTextures& imported,
                             const RenderViewResult& view, PostLensInputs& inputs,
                             PostChainInputs& post) noexcept;

    // convolution bloom을 켠 view의 입력(51.8.11절 PP5c)을 채운다. 커널 텍스처가 Ready 2D가 아니면
    // 내장 커널로 그리고 Warning을, 셰이더가 없으면 Standard로 그리고 Error를 한 번 남긴다.
    // inputs는 사슬을 넣을 때까지 살아 있어야 한다. key는 KeepBloomKernel에 그대로 준다.
    Result<void> PrepareBloom(graphics::Device& device, const RenderHandleTable& handles,
                              RenderGraph& graph, ImportedTextures& imported, SceneBuffers& buffers,
                              const RenderViewResult& view, PostConvolutionBloomInputs& inputs,
                              BloomKernelKey& key, PostChainInputs& post) noexcept;
    // 사슬이 새로 준비한 커널을 export해 다음 프레임에 남긴다(ViewBloomSettings::cacheKernel).
    Result<void> KeepBloomKernel(RenderGraph& graph, SceneBuffers& buffers,
                                 Array<RenderHandle>& retired, const RenderViewResult& view,
                                 const PostConvolutionBloomInputs& inputs,
                                 const BloomKernelKey& key,
                                 const PostChainOutputs& outputs) noexcept;
    // 직전 프레임에 쓰지 않았거나 Ready가 아닌 커널을 retired로 넘긴다. retired에는 자리가 있어야
    // 한다.
    static void BeginBloomKernelFrame(const RenderHandleTable& handles, SceneBuffers& buffers,
                                      Array<RenderHandle>& retired) noexcept;

    // SMAA를 쓰는 view의 넓이 테이블(53.8절 FU8)을 채운다. 없으면 만들어 export한다.
    Result<void> PrepareSmaa(RenderGraph& graph, SceneBuffers& buffers,
                             const RenderViewResult& view, PostChainInputs& post) noexcept;
    // Ready가 아닌 넓이 테이블을 retired로 넘긴다. retired에는 자리가 있어야 한다.
    static void BeginSmaaFrame(const RenderHandleTable& handles, SceneBuffers& buffers,
                               Array<RenderHandle>& retired) noexcept;

    // 후처리 사슬의 톤 매핑 LUT 입력(51.8절 PP5a)을 채운다. 섞을 LUT 텍스처 가운데 Ready이고 폭이
    // 높이²인 2D만 import한다. 아니면 그 가중을 원래 색에 더하고 자리마다 Warning을 한 번 남긴다.
    // inputs는 사슬을 넣을 때까지 살아 있어야 한다.
    Result<void> PrepareColor(graphics::Device& device, const RenderHandleTable& handles,
                              RenderGraph& graph, ImportedTextures& imported,
                              const RenderViewResult& view, PostColorInputs& inputs,
                              PostChainInputs& post) noexcept;

    // view 하나의 렌즈 왜곡(51.7.5절 PP4c)이다. lut가 null이면 왜곡하지 않는다.
    struct ViewLensDistortion {
        LensDistortionPlan plan;
        GraphTexture lut;
    };

    // view를 왜곡하면 LUT pass를 넣는다. 할 수 없는 설정과 셰이더가 없는 집합은 한 번 알린다.
    Result<ViewLensDistortion> PrepareLensDistortion(RenderGraph& graph, PipelineCache& cache,
                                                     const RenderViewResult& view) noexcept;
    // imported(entry의 텍스처)가 왜곡한 색이면 곧은 화면으로 되돌린 새 텍스처를 준다. 왜곡 셰이더가
    // 없으면(셰이더를 다시 연 뒤) color가 null이다 — 그 이력을 쓰지 않는다.
    Result<TracedHistory> StraightenHistory(RenderGraph& graph, PipelineCache& cache,
                                            const TemporalHistoryEntry& entry,
                                            GraphTexture imported) noexcept;
    // 이전 TAA history를 추적할 곧은 색으로 준다. imported가 비었으면 import해 채운다(한 그래프가
    // 같은 handle을 한 번만 import한다).
    Result<TracedHistory> TraceTemporalHistory(RenderGraph& graph, PipelineCache& cache,
                                               const TemporalHistoryEntry& entry,
                                               GraphTexture& imported) noexcept;
    // 움직임 가시화(51.6.8절 PP3d·PP3e)를 하는 view면 post에 입력을 잇고 직전 재투영 색을
    // import한다. motionBlur와 inputs는 사슬을 넣을 때까지 살아 있어야 한다. capture view는 하지
    // 않는다.
    Result<void> PrepareMotionVisualization(RenderGraph& graph, const SceneBuffers& buffers,
                                            const RenderViewResult& view,
                                            const RendererSceneOutput& output,
                                            MotionBlurVisualization& motionBlur,
                                            PostMotionVisualizationInputs& inputs,
                                            PostChainInputs& post) noexcept;
    // 사슬이 준 재투영 색을 export해 다음 프레임에 남긴다. 색이 없으면 아무것도 하지 않는다.
    Result<void> KeepReprojectionColor(RenderGraph& graph, SceneBuffers& buffers,
                                       Array<RenderHandle>& retired, ViewId view,
                                       const PostChainOutputs& outputs) noexcept;
    // view의 장면 색(1표본)에 DOF를 얹고 결과로 바꾼다. 이력을 import·export한다. exposure와
    // exposureHandle은 그 view가 이미 import한 직전 노출이다(없으면 import하고 채운다).
    Result<void> AddViewDepthOfField(const graphics::Device& device, RenderGraph& graph,
                                     PipelineCache& cache, SceneBuffers& buffers,
                                     Array<RenderHandle>& retired, const RenderViewResult& view,
                                     RendererSceneOutput& output, IntVec2 bufferSize,
                                     GraphTexture& exposure, RenderHandle& exposureHandle) noexcept;
    // 장면 capture sky의 face view 장면 색을 sky capture cube로 옮기고, 마지막 face 뒤 필터·SH
    // 결과를 export해 sky의 셰이딩 자원으로 바꾼다(30.3절 RS7b5c2 — 뒤에 기록하는 view가 읽는다).
    Result<void> AddSkyLightCaptureFace(RenderGraph& graph, PipelineCache& cache,
                                        const SharedConstantBindings& bindings,
                                        const RenderViewResult& view, GraphTexture sceneColor,
                                        GraphTexture sceneDepth, SceneBuffers& buffers,
                                        Array<RenderHandle>& retired,
                                        SkyLightGraphResources& sky) noexcept;

    // HZB 생성 파이프라인이다(첫 AddScenePasses가 장치 형식 능력으로 형식을 고른다 — 22.9.1절).
    struct HzbPipeline {
        bool ready = false;
        graphics::PixelFormat format = graphics::PixelFormat::R16Float;
        SlottedComputePipeline pipeline;
        uint32 furthestSourceSlot = 0;
        uint32 closestSourceSlot = 0;
    };

    // pass 하나의 셰이더 항목과 지도다(Open이 채운다).
    // 메시 정점을 셰이더가 옮겨 그리는 정점 입력이다(정적 메시와 다른 셰이더로 그린다). Skinned는
    // 38.5a절 RS12a, Morph는 38.5c절 RS12c, Cloth(천 섹션)는 38.5e절 RS12e, Spline은 56.4절이다.
    enum class DeformedMeshInput : uint8 {
        Skinned,
        Morph,
        Cloth,
        Spline
    };
    static constexpr uint32 DeformedMeshInputCount = 4;
    // 묶음의 정점 입력이다. 정적 메시로 그리는 묶음은 비어 있다. mesh는 그 묶음의 메시다(null
    // 가능).
    static Optional<DeformedMeshInput> DeformedInputOf(const InstanceBatch& batch,
                                                       const RenderMesh* mesh) noexcept;

    struct PassShaders {
        uint32 vertexEntry = 0;
        uint32 pixelEntry = 0;
        // VS가 읽는 정점 location 비트다(skinned 위치 전용 배치 — 38.5a절 RS12a).
        uint32 attributeMask = 0;
        SharedConstantSlotMap slotMap;
        UniquePtr<ShaderResourceMap> resourceMap;
        // pass만의 자원(OpenPass의 passLayout)의 지도다. 없으면 null이다.
        UniquePtr<ShaderResourceMap> passMap;
        // 지형 heightmap 묶기 자리다(45.2.10절 TNR1b3b1 — 지형 셰이더가 아니면 모두 없음).
        TerrainBindingSlots terrainSlots;
    };

    struct PipelineKey {
        MeshPass pass = MeshPass::PositionDepth;
        graphics::CullMode cull = graphics::CullMode::Back;
        uint32 stride = 0;
        // view MSAA 표본 수다(31.9절 RS8b2 — 그림자 depth는 늘 1).
        uint32 sampleCount = 1;
        // custom depth pass의 스텐실 갈래다(51.9.5절 PP6b — 다른 pass는 기본값).
        CustomDepthStencil customStencil;
        graphics::PipelineHandle pipeline;
    };

    struct MeshState {
        RenderMeshId mesh;
        RenderResourceState state = RenderResourceState::Ready;
        // 머티리얼 pass 정점 배치를 만들 수 없다고 알렸는가(메시마다 한 번).
        bool materialLayoutReported = false;
        // 움직이는 정점을 광선 추적에 쓸 수 없다고 알렸는가(메시마다 한 번 — RayScene 4.7절).
        bool rayDeformReported = false;
        // 정점을 읽지 못해 마스크를 광선 추적에 쓸 수 없다고 알렸는가(RayScene 8.2절)다.
        bool rayOpacityReported = false;
        // 정점을 읽지 못해 히트의 표면을 구할 수 없다고 알렸는가(RayScene 8.3절)다.
        bool rayHitReported = false;
    };

    // 머티리얼 pass 하나(base 또는 머티리얼 depth)의 셰이더 항목·지도·머티리얼 자원 자리다. 자리
    // 배열은 단계(0 정점, 1 픽셀)마다이고 없으면 NoMaterialBindingSlot이다.
    struct MaterialPassShaders {
        explicit MaterialPassShaders(Allocator& allocator) noexcept
            : textureSlots(allocator), textureSamplerSlots(allocator), sparseVolumeSlots(allocator),
              virtualTextureSlots(allocator) {
        }

        // 텍스처 slot textureCount개의 자리를 모두 "없음"으로 만든다. 할당에 실패하면 거짓이다.
        bool ResetTextureSlots(uint32 textureCount) noexcept;

        // 단계 stage의 자리를 layout에서 찾아 적는다. ResetTextureSlots 뒤에 부른다.
        void FindTextureSlots(const shader::ShaderBindingLayout& layout, uint32 stage) noexcept;

        // 단계 stage의 파라미터 컬렉션 자리를 layout에서 찾아 적는다. layout이 null이면 모두
        // "없음"이다.
        void FindCollectionSlots(const shader::ShaderBindingLayout* layout, uint32 stage) noexcept;

        void ClearTextureSlots() noexcept {
            textureSlots.Clear();
            textureSamplerSlots.Clear();
            sparseVolumeSlots.Clear();
            virtualTextureSlots.Clear();
        }

        ShaderSet* vertexSet = nullptr;
        uint32 vertexEntry = 0;
        ShaderSet* pixelSet = nullptr;
        uint32 pixelEntry = 0;
        // compute pass(44.5g절 VC8a — OpenMaterialComputePass)면 참이고 정점·픽셀 칸 대신
        // computeSet·computeEntry를 쓴다. 자원 자리 0이 compute 단계, 자리 1은 늘 없음이다.
        bool compute = false;
        ShaderSet* computeSet = nullptr;
        uint32 computeEntry = 0;
        // compute pass가 쓰는 자원의 slot이다. OpenMaterialComputePass에 준 이름의 차례이고,
        // 셰이더가 쓰지 않는 것은 NoMaterialBindingSlot이다.
        static constexpr uint32 MaxOutputs = 8;
        uint32 outputSlots[MaxOutputs] = {};
        // VS가 읽는 정점 location 비트다(binding layout attributeMask).
        uint32 attributeMask = 0;
        // PS가 쓰는 색 타깃 비트다(binding layout renderTargetMask — GBuffer PS bit 4가 GBuffer D,
        // 32.3절 RS9a1의 판정 근거).
        uint32 pixelRenderTargetMask = 0;
        SharedConstantSlotMap slotMap;
        UniquePtr<ShaderResourceMap> resourceMap;
        // pass만의 자원(OpenMaterialPass의 passLayout)의 지도다. 셰이더가 하나도 쓰지 않으면
        // null이다.
        UniquePtr<ShaderResourceMap> passMap;
        uint32 constantSlots[2] = {};
        // 파라미터 컬렉션 k(MaterialCollection<k>)의 단계 s 자리는 [k][s]다.
        uint32 collectionSlots[material::MaxMaterialCollections][2] = {};
        uint32 sharedWrapSlots[2] = {};
        uint32 sharedClampSlots[2] = {};
        // 텍스처 slot k의 단계 s 자리는 [k × 2 + s]다.
        Array<uint32> textureSlots;
        // 텍스처 slot k의 자기 샘플러(MaterialTexture<k>Sampler)의 단계 s 자리는 [k × 2 + s]다.
        Array<uint32> textureSamplerSlots;
        // SVT slot k의 단계 s 자리 j(MaterialSparseVolume*Slot — tile A·B·샘플러·상수 블록)는
        // [(k × 2 + s) × 4 + j]다(48.10절 4 — SVT slot이 아니면 모두 없음).
        Array<uint32> sparseVolumeSlots;
        // 런타임 가상 텍스처 slot k의 단계 s 자리 j(layer 셋, 상수 블록)는
        // [(k × 2 + s) × MaterialVirtualTextureSlotsPerStage + j]다(VirtualTexture 7.8절).
        Array<uint32> virtualTextureSlots;
        // 지형 heightmap 묶기 자리다(45.2.10절 TNR1b3b1 — Terrain 정점 입력 pass만).
        TerrainBindingSlots terrainSlots;
        // 라이트맵 atlas의 자리다(30.6.4절 RS7e1 — 라이트맵 정책 퍼뮤테이션만, 아니면 모두 없음).
        StaticLightingBindingSlots staticLightingSlots;
        // 피드백을 적는 픽셀 셰이더의 상수 자리다(VirtualTexture 7.8절 — 적지 않으면 없음).
        uint32 feedbackConstantsSlot = 0xFFFF'FFFFu;
        bool ready = false;
    };

    // pass 하나의 정적 조명 정책 셰이더 둘이다(30.6.4절 RS7e1·30.6.10절 RS7e4c·30.7절 RS7e5b).
    // 셰이더 거르기와 같은 조건(StaticLightingPolicyNeeded)으로 연다.
    struct StaticLightingPassShaders {
        explicit StaticLightingPassShaders(Allocator& allocator) noexcept
            : lightmap(allocator), volume(allocator) {
        }

        MaterialPassShaders lightmap;
        MaterialPassShaders volume;
        // 구운 조명 텍스처를 묶을 자리가 없는 형식이라 열지 않았는가다(30.7.9절 RL18).
        bool formatIsFull = false;
    };

    // 머티리얼 SVT slot 하나다(텍스처 slot 번호와 SVT — null이면 없음 binding, 48.10절 4).
    struct MaterialSparseVolumeSlot {
        uint32 slot = 0;
        RenderSparseVolumeTextureId id;
    };

    // 머티리얼의 런타임 가상 텍스처 slot 하나다. content와 isAdaptive는 셰이더가 읽는 배치다. id가
    // 가리키는 가상 텍스처가 장면에 없으면 비어 있는 것을 묶는다(VirtualTexture 7.8절).
    struct MaterialVirtualTextureSlot {
        uint32 slot = 0;
        RenderVirtualTextureId id;
        VirtualTextureContent content = VirtualTextureContent::BaseColor;
        bool isAdaptive = false;
    };

    // preshaded 조명 캐시·단일 산란 엔진 CS(47.5f절 HV7a)와 HeterogeneousVolume 상수 지도다.
    // set·epoch가 지금 엔진 집합과 다르면 다시 연다(OpenHeterogeneousVolumePreshaded).
    struct HeterogeneousVolumePreshadedShaders {
        explicit HeterogeneousVolumePreshadedShaders(Allocator& allocator) noexcept
            : cache(allocator), scatter(allocator) {
        }

        MaterialPassShaders cache;
        ShaderBindingMap cacheConstants;
        MaterialPassShaders scatter;
        ShaderBindingMap scatterConstants;
        const ShaderSet* set = nullptr;
        uint64 epoch = 0;
    };

    // decal stage 수(GBuffer·DBuffer·Emissive·AO — 30.5절 RS7d2)다.
    static constexpr uint32 DecalPassCount = 4;

    // UserInterface 머티리얼의 render target pass가 noise 시스템 텍스처를 묶는 자리다([noise][단계]
    // — 셰이더가 읽지 않으면 NoMaterialBindingSlot).
    struct TargetDrawNoiseSlots {
        uint32 textures[UiMaterialNoiseCount][2] = {};
        uint32 samplers[UiMaterialNoiseCount][2] = {};
    };

    // 머티리얼 하나의 GPU 자원이다(23.5절).
    struct MaterialGpu {
        explicit MaterialGpu(Allocator& allocator) noexcept
            : base(allocator), gbuffer(allocator), baseBaked(allocator), gbufferBaked(allocator),
              layeredGBuffer(allocator), layeredGBufferBaked(allocator), depth(allocator),
              velocity(allocator), shadow(allocator), wireframe(allocator),
              lightmapDensity(allocator), hitProxy(allocator), editorSelection(allocator),
              polyteCustomDepth(allocator), polyteClusterCompute(allocator),
              polytePatchCompute(allocator), polyteShadowClusterCompute(allocator),
              polyteShadowPatchCompute(allocator), voxel(allocator), radia(allocator),
              frontLayer(allocator), terrainGrass(allocator), surfaceTrace(allocator),
              targetDraw(allocator), rayDeform(allocator), rayOpacity(allocator),
              rayHitSurface(allocator), rayDecalSurface(allocator), translucent(allocator),
              translucentBaked(allocator), translucentVolume(allocator),
              translucentVolumeBaked(allocator), translucencyVolumeMark(allocator),
              translucentShadowDepth(allocator), distortion(allocator), water(allocator),
              waterGBuffer(allocator), waterBaked(allocator), waterGBufferBaked(allocator),
              decalGBuffer(allocator), decalDBuffer(allocator), decalEmissive(allocator),
              decalAmbientOcclusion(allocator), lightFunction(allocator), postMaterial(allocator),
              volumetricFogVoxelize(allocator), volumetricFogVoxelizeSprite(allocator),
              volumetricCloud(allocator), volumetricCloudCompute(allocator),
              volumetricCloudMinMaxCompute(allocator), volumetricCloudComputeLocalLights(allocator),
              volumetricCloudMinMaxComputeLocalLights(allocator),
              volumetricCloudEmptySpaceSkipping(allocator), volumetricCloudShadow(allocator),
              pathTracingClouds{MaterialPassShaders(allocator), MaterialPassShaders(allocator),
                                MaterialPassShaders(allocator)},
              heterogeneousVolume(allocator), heterogeneousVolumeCache(allocator),
              heterogeneousVolumeShadow(allocator), heterogeneousVolumeAvsmShadow(allocator),
              heterogeneousVolumeGridRasterize(allocator), heterogeneousVolumeBakeR16(allocator),
              heterogeneousVolumeBakeR11G11B10(allocator), heterogeneousVolumeBakeRgba16(allocator),
              textures(allocator), textureKinds(allocator), textureParameters(allocator),
              sparseVolumeSlots(allocator), virtualTextureSlots(allocator) {
        }

        // 텍스처 slot이 SVT나 런타임 가상 텍스처인지다. 그런 slot은
        // AppendMaterialPagedTextureBindings가 묶는다.
        bool IsPagedTexture(usize slot) const noexcept {
            return textureKinds[slot] == material::MaterialTextureKind::SparseVolumeTexture ||
                   textureKinds[slot] == material::MaterialTextureKind::RuntimeVirtualTexture;
        }

        RenderMaterialId id;
        // 상수·텍스처 묶기를 만든 RenderMaterial::revision과 셰이더를 연 structureRevision이다
        // (45.2.11절 TNR1c0 — 구조가 같으면 상수·텍스처만 바꾼다).
        uint64 revision = 0;
        uint64 structureRevision = 0;
        // 자원·셰이더를 갖췄는가(아니면 그리지 않는다 — 실패는 구조가 바뀔 때마다 한 번 로그).
        bool ready = false;
        graphics::ConstantBufferHandle constants;
        // 읽는 파라미터 컬렉션의 기본값이다(MaterialSystem 9.9절). 셰이더의 자리 순이고, 장면에
        // 같은 배치의 값이 있으면 그것을 대신 묶는다. 값이 바뀌면 구조가 바뀐 것이라 머티리얼을
        // 새로 만든다.
        CollectionConstants collections[material::MaxMaterialCollections];
        // 경로별 base pass다(25.4절 RS2b): base는 ForwardOpaque(Project 라이브러리 경로에
        // ForwardPlus가 있을 때), gbuffer는 GBuffer(Deferred가 있을 때).
        MaterialPassShaders base;
        MaterialPassShaders gbuffer;
        // base·gbuffer의 정적 조명 정책 셰이더다.
        StaticLightingPassShaders baseBaked;
        StaticLightingPassShaders gbufferBaked;
        // 정적 조명을 받는 pass를 가진 머티리얼인가다(StaticLightingPassNeeded). 라이브러리가
        // 정적 조명 없이 쿠킹됐어도 참이다.
        bool receivesStaticLighting = false;
        // GBuffer pass가 쿠킹 형식에 없다(32.3절 RS9a1 — GBuffer D 모델 머티리얼 × MRT 4 형식, 결정
        // RN4: Forward+ view에서만 그린다, Deferred view는 Error 한 번과 함께 뺀다).
        bool gbufferUnsupported = false;
        // 다층 저장 base pass다(LayeredSurface 8.6절 — 경로 DeferredLayered를 쿠킹했고 장치가 PS
        // 저장 이미지를 쓸 때만).
        MaterialPassShaders layeredGBuffer;
        StaticLightingPassShaders layeredGBufferBaked;
        // 다층 저장 base pass가 prepass 깊이 사본과 직접 비교하는가다(저장 이미지에 쓰는 PDO
        // 머티리얼 — 깊이 시험을 앞당길 수 없다).
        bool layeredDepthCompare = false;
        // 다층 저장에서 쓰는 shading model·단어 수다(layeredGBuffer가 있을 때만).
        LayeredMaterialUse layeredUse;
        MaterialPassShaders depth;
        bool hasDepth = false;
        // 머티리얼 velocity(53.5절 FU5 — 마스크·WPO·PDO, 엔진 기본 머티리얼)다.
        MaterialPassShaders velocity;
        bool hasVelocity = false;
        // 머티리얼 그림자 depth(26.5절 — WPO·마스크, 엔진 기본 머티리얼)다.
        MaterialPassShaders shadow;
        bool hasShadow = false;
        // WPO 머티리얼의 편집 Wireframe(42.5c절 RN6c)이다.
        MaterialPassShaders wireframe;
        bool hasWireframe = false;
        // 마스크나 WPO 머티리얼의 Lightmap Density(Ignis 14.19.3절)다. 개발 전용이라 묶음 필수
        // pass가 아니다.
        MaterialPassShaders lightmapDensity;
        bool hasLightmapDensity = false;
        // 그 셰이더가 없다고 알렸는가(revision마다 한 번)다.
        bool lightmapDensityMissingReported = false;
        // 편집 hit proxy·선택 깊이(49.4·49.5절 SP-RN2 — 마스크·양면·WPO·PDO 머티리얼, 묶음 필수
        // pass, 둘은 같이 있다)다.
        MaterialPassShaders hitProxy;
        MaterialPassShaders editorSelection;
        bool hasHitProxy = false;
        // Polyte의 custom depth다(Docs/Design/Polyte 5.8.3절). MaterialGpu::polyte에만 있다(그
        // depth 자리는 머티리얼 래스터다).
        MaterialPassShaders polyteCustomDepth;
        // 표면을 미는 머티리얼을 compute로 그리는 둘이다(Docs/Design/Polyte 13.4절).
        // MaterialGpu::polyte에만 있다. 장치가 wave 32를 고정하지 못하면 없다.
        MaterialPassShaders polyteClusterCompute;
        MaterialPassShaders polytePatchCompute;
        bool hasPolyteCompute = false;
        // 같은 머티리얼을 가상 그림자의 풀에 그리는 둘이다(13.4.3절).
        MaterialPassShaders polyteShadowClusterCompute;
        MaterialPassShaders polyteShadowPatchCompute;
        bool hasPolyteShadowCompute = false;
        // VoxelConeTracing 재질 voxel화(36.4b절 VC4a — 불투명·마스크, 묶음 필수 pass 아님)다.
        MaterialPassShaders voxel;
        bool hasVoxel = false;
        // Radia 카드 캡처(37.5g절 — 불투명·마스크, 묶음 필수 pass 아님)와, 셰이더가 없음을
        // 알렸는가다.
        MaterialPassShaders radia;
        bool hasRadia = false;
        bool radiaMissingReported = false;
        // Radia 앞층(37.5r절 — 앞층 반사를 켠 반투명, 묶음 필수 pass 아님)과, 셰이더가 없음을
        // 알렸는가다.
        MaterialPassShaders frontLayer;
        bool hasFrontLayer = false;
        // 지형 grass map(55.7절 TNR10 — terrain 묶음만, GrassWeight 출력이 있는 머티리얼, 묶음 필수
        // pass 아님)이다. 셰이더가 없으면 요청이 DependencyFailed를 받는다.
        MaterialPassShaders terrainGrass;
        bool hasTerrainGrass = false;
        // 광선이 맞은 표면의 물리 재질(Docs/Design/MaterialSystem 21.6절 — 메시 입력만,
        // RenderTracePhysicalMaterial 출력이 있는 머티리얼, 묶음 필수 pass 아님)이다. 셰이더가
        // 없으면 요청이 DependencyFailed를 받는다.
        MaterialPassShaders surfaceTrace;
        bool hasSurfaceTrace = false;
        // 런타임 가상 텍스처의 페이지를 그리는 pass(Docs/Design/VirtualTexture 6.3절)다. 번호가
        // RuntimeVirtualTexturePassOutput이다. 머티리얼이 내지 않는 출력과 셰이더가 없는 것은
        // null이다. 뒤의 것은 그릴 때 알린다.
        UniquePtr<MaterialPassShaders> virtualTexture[RuntimeVirtualTexturePassOutputCount];
        bool virtualTextureMissingReported = false;
        // render target에 그리는 pass(Docs/Design/RenderTargetTexture 7.3절 — Surface와
        // UserInterface, quadReady인 머티리얼만)다. UserInterface는 장면 자원과 공유 상수를 읽지
        // 않아 slotMap·resourceMap이 비어 있다.
        MaterialPassShaders targetDraw;
        TargetDrawNoiseSlots targetDrawNoise;
        bool hasTargetDraw = false;
        bool frontLayerMissingReported = false;
        // 광선 추적 장면의 움직이는 정점 CS(Docs/Design/RayScene 4.7절 — WPO와 엔진 기본 머티리얼,
        // 묶음 필수 pass 아님)와, 셰이더가 없음을 알렸는가다.
        MaterialPassShaders rayDeform;
        bool hasRayDeform = false;
        bool rayDeformMissingReported = false;
        // 광선 추적 장면의 마스크 CS(Docs/Design/RayScene 8.2.3절 — 정적 메시 입력의 마스크
        // 머티리얼, 묶음 필수 pass 아님)와, 셰이더가 없음을 알렸는가다.
        MaterialPassShaders rayOpacity;
        bool hasRayOpacity = false;
        bool rayOpacityMissingReported = false;
        // 광선 추적 장면의 히트에서 표면을 구하는 CS(Docs/Design/RayScene 8.3절 — 불투명·마스크,
        // 쿠킹 설정을 켠 프로젝트에만 있다)와, 셰이더가 없음을 알렸는가다.
        MaterialPassShaders rayHitSurface;
        bool hasRayHitSurface = false;
        bool rayHitMissingReported = false;
        // 광선이 맞은 자리에 데칼을 쌓는 CS와 그 Decal 상수 지도(Docs/Design/RayScene 10.15.3절 —
        // DeferredDecal 영역, 위와 같은 프로젝트에만 있다)다. 없음은 decalFailuresReported로
        // 알린다.
        MaterialPassShaders rayDecalSurface;
        ShaderBindingMap rayDecalConstants;
        bool hasRayDecalSurface = false;
        // 투명 pass(28.3절 — 투명 블렌드 머티리얼은 이것만 있다)다.
        MaterialPassShaders translucent;
        StaticLightingPassShaders translucentBaked;
        bool hasTranslucent = false;
        // 볼륨 조명 투명 pass(52.12절 TLV6a — Deferred view가 쓴다)다. translucentVolumeLighting은
        // 조명 방식이 볼륨(NonDirectional·Directional·Surface)인가이고, 그런데 셰이더가 없으면(옛
        // 쿠킹·Deferred를 쿠킹하지 않은 집합) Deferred view가 그 그리기를 Error 한 번과 함께 뺀다.
        MaterialPassShaders translucentVolume;
        StaticLightingPassShaders translucentVolumeBaked;
        bool hasTranslucentVolume = false;
        bool translucentVolumeLighting = false;
        bool translucentVolumeMissingReported = false;
        // 반투명 조명 볼륨 voxel 표지(52.11절 TLV5b2 — 투명 블렌드 머티리얼, Deferred 경로, 묶음
        // 필수 pass 아님, 쿠킹 형식·장치에 pixelStorage가 있을 때만)다.
        MaterialPassShaders translucencyVolumeMark;
        bool hasTranslucencyVolumeMark = false;
        // 물체별 반투명 그림자 깊이(52.12절 TLV6c2 — 투명 블렌드 머티리얼, 두 경로, 묶음 필수 pass
        // 아님 — 없으면 그 그림자에서 뺀다)다.
        MaterialPassShaders translucentShadowDepth;
        bool hasTranslucentShadowDepth = false;
        // 마스크처럼 그림자를 드리우는 반투명(UE CastDynamicShadowAsMasked)이라 깊이 pass에서
        // 뺀다(경고 없음)다.
        bool translucentShadowAsMasked = false;
        // 굴절 누적 pass(28.4절 — 굴절 머티리얼)다.
        MaterialPassShaders distortion;
        bool hasDistortion = false;
        // 물 pass(32.13절 RS9d3a — SingleLayerWater 머티리얼은 이것과 그림자만 있다): water는
        // Forward+ view(Project 라이브러리 경로에 ForwardPlus가 있을 때), waterGBuffer는 Deferred
        // view다.
        MaterialPassShaders water;
        MaterialPassShaders waterGBuffer;
        StaticLightingPassShaders waterBaked;
        StaticLightingPassShaders waterGBufferBaked;
        bool hasWater = false;
        // decal PS 넷(30.5절 RS7d2 — DeferredDecal 영역만, 쿠킹 경로와 desc stage에 있는 것만
        // 연다)과 Decal 상수 지도(DecalPassIndex 순)다.
        MaterialPassShaders decalGBuffer;
        MaterialPassShaders decalDBuffer;
        MaterialPassShaders decalEmissive;
        MaterialPassShaders decalAmbientOcclusion;
        ShaderBindingMap decalConstants[DecalPassCount];
        bool hasDecal[DecalPassCount] = {};
        // 광원 함수 atlas slot PS(32.14.7절 RS9e4 — atlas 호환 LightFunction 영역만)와 없다고
        // 알렸는가(구조가 바뀔 때마다 한 번)다.
        MaterialPassShaders lightFunction;
        bool hasLightFunction = false;
        bool lightFunctionFailureReported = false;
        // 후처리 머티리얼 PS(51.9.6절 PP6c — PostProcess 영역만)다.
        MaterialPassShaders postMaterial;
        bool hasPostMaterial = false;
        // 볼륨 머티리얼 voxel화(40.5i절 VF5 — Volume 영역만)와 없다고 알렸는가(구조가 바뀔 때마다
        // 한 번)다.
        MaterialPassShaders volumetricFogVoxelize;
        bool hasVolumetricFogVoxelize = false;
        bool volumetricFogVoxelizeFailureReported = false;
        // 입자 sprite의 voxel화(53.13d절 FU13d — 사용 대상에 PlumeSprite가 있는 Volume만)와 없다고
        // 알렸는가다.
        MaterialPassShaders volumetricFogVoxelizeSprite;
        bool hasVolumetricFogVoxelizeSprite = false;
        bool volumetricFogVoxelizeSpriteFailureReported = false;
        // 볼륨 구름 추적 PS(44.5b절 VC2 — Volume 영역만)와 없다고 알렸는가(구조가 바뀔 때마다 한
        // 번)다.
        MaterialPassShaders volumetricCloud;
        bool hasVolumetricCloud = false;
        bool volumetricCloudFailureReported = false;
        // 볼륨 구름 추적 CS(44.5g절 VC8a — 형식이 compute·typed UAV load를 컴파일했을 때만)다.
        MaterialPassShaders volumetricCloudCompute;
        bool hasVolumetricCloudCompute = false;
        // min/max 깊이 추적 CS(44.5g절 VC8c — 같은 형식 조건)다.
        MaterialPassShaders volumetricCloudMinMaxCompute;
        bool hasVolumetricCloudMinMaxCompute = false;
        // 두 추적 CS의 local 광원 퍼뮤테이션(44.5h절 VC7b — 그 CS가 있으면 늘 있다)이다.
        MaterialPassShaders volumetricCloudComputeLocalLights;
        MaterialPassShaders volumetricCloudMinMaxComputeLocalLights;
        // 빈 공간 건너뛰기 CS(44.5h절 VC7a — 같은 형식 조건)다.
        MaterialPassShaders volumetricCloudEmptySpaceSkipping;
        bool hasVolumetricCloudEmptySpaceSkipping = false;
        // 볼륨 구름 그림자 맵 추적 PS(44.5d절 VC4 — Volume 영역만)다.
        MaterialPassShaders volumetricCloudShadow;
        bool hasVolumetricCloudShadow = false;
        // 경로가 지나는 구름의 CS 셋과 PathTracingCloud 상수의 지도다(PathTracingCloudPass 순서 —
        // Docs/Design/RayScene 13.9절). 경로 추적이 있는 형식의 Volume 머티리얼만 갖는다. 없다고
        // 알렸는가는 구조가 바뀔 때마다 한 번이다.
        MaterialPassShaders pathTracingClouds[PathTracingCloudPassCount];
        ShaderBindingMap pathTracingCloudConstants[PathTracingCloudPassCount];
        bool hasPathTracingClouds = false;
        bool pathTracingCloudFailureReported = false;
        // 이종 볼륨 단일 산란 CS(47.5b절 HV2 — Volume 영역, 형식이 compute·typed UAV load를
        // 컴파일했을 때만)와 HeterogeneousVolume 상수 지도, 없다고 알렸는가(구조가 바뀔 때마다 한
        // 번)다.
        MaterialPassShaders heterogeneousVolume;
        ShaderBindingMap heterogeneousVolumeConstants;
        // 조명 캐시 CS와 그 상수 지도(47.5c절 HV3 — 단일 산란 CS와 같은 형식 조건, 둘이 함께 있어야
        // hasHeterogeneousVolume이다)다.
        MaterialPassShaders heterogeneousVolumeCache;
        ShaderBindingMap heterogeneousVolumeCacheConstants;
        bool hasHeterogeneousVolume = false;
        bool heterogeneousVolumeFailureReported = false;
        // Beer 그림자 맵 CS와 그 상수 지도(47.5e절 HV6a — 같은 형식 조건, 옛 쿠킹이면 없다), 없다고
        // 알렸는가(구조가 바뀔 때마다 한 번)다.
        MaterialPassShaders heterogeneousVolumeShadow;
        ShaderBindingMap heterogeneousVolumeShadowConstants;
        bool hasHeterogeneousVolumeShadow = false;
        // AVSM 그림자 맵 CS와 그 상수 지도(47.5e절 HV6b — 같은 형식 조건, 옛 쿠킹이면 없다)다. 두
        // 종류의 CS 없음은 위 마커 하나로 알린다.
        MaterialPassShaders heterogeneousVolumeAvsmShadow;
        ShaderBindingMap heterogeneousVolumeAvsmShadowConstants;
        bool hasHeterogeneousVolumeAvsmShadow = false;
        bool heterogeneousVolumeShadowFailureReported = false;
        // voxel 격자 래스터 CS와 그 상수 지도(47.5f절 HV7b1 — 같은 형식 조건, 옛 쿠킹이면 없다),
        // 없다고 알렸는가(구조가 바뀔 때마다 한 번)다.
        MaterialPassShaders heterogeneousVolumeGridRasterize;
        ShaderBindingMap heterogeneousVolumeGridRasterizeConstants;
        bool hasHeterogeneousVolumeGridRasterize = false;
        bool heterogeneousVolumeGridFailureReported = false;
        // preshading 굽기 CS(47.5f절 HV7a — 형식 퍼뮤테이션마다, HeterogeneousVolumeBakeFormat
        // 순서, 같은 형식 조건)와 상수 지도, 연 형식 bit(옛 쿠킹이면 0), preshading으로 그리지
        // 못한다고 알렸는가(구조가 바뀔 때마다 한 번)다.
        MaterialPassShaders heterogeneousVolumeBakeR16;
        MaterialPassShaders heterogeneousVolumeBakeR11G11B10;
        MaterialPassShaders heterogeneousVolumeBakeRgba16;
        ShaderBindingMap heterogeneousVolumeBakeConstants[3];
        uint32 heterogeneousVolumeBakeMask = 0;
        bool heterogeneousVolumePreshadingReported = false;
        // 텍스처 slot k의 렌더 handle이다(Material::referencedTextures → RenderTextureRef).
        // 텍스처가 없는 slot은 종류별 기본 텍스처다(21.13.1절). SVT와 런타임 가상 텍스처의 slot은
        // null이고 아래 두 목록에 있다(48.10절 4, VirtualTexture 7.8절).
        Array<RenderHandle> textures;
        // 텍스처 slot k를 셰이더가 읽는 종류다.
        Array<material::MaterialTextureKind> textureKinds;
        // 텍스처 slot k의 매개변수 번호다(없으면 NoMaterialReference).
        Array<uint32> textureParameters;
        Array<MaterialSparseVolumeSlot> sparseVolumeSlots;
        Array<MaterialVirtualTextureSlot> virtualTextureSlots;
        // 그리기 기록 실패(텍스처 import 등)를 알렸는가(값이나 구조가 바뀔 때마다 한 번).
        bool recordFailureReported = false;
        // 종류가 다른 텍스처를 기본 텍스처로 바꿨다고 알렸는가(값이나 구조가 바뀔 때마다 한 번).
        // 그리기 기록은 머티리얼을 읽기만 하므로 알림 자국만 mutable이다(기록 스레드는 하나다).
        mutable bool textureMismatchReported = false;
        // 종류가 다른 가상 텍스처를 비워 두었다고 알렸는가(값이나 구조가 바뀔 때마다 한 번)다.
        mutable bool virtualTextureMismatchReported = false;
        // decal을 그리지 못한다고 알린 원인 bit다(DecalDrawFailure* — 원인마다 구조가 바뀔 때마다
        // 한 번, 30.5절 RS7d2·RS7d3).
        uint8 decalFailuresReported = 0;
        // GBuffer D 그리기를 뺀다고 알린 원인 bit다(GBufferDrawFailure* — 원인마다 구조가 바뀔
        // 때마다 한 번, 32.3절 RS9a1).
        uint8 gbufferFailuresReported = 0;
        // 머티리얼 shading model 비트 집합이다(MaterialShaderTraitsFixed::shadingModels — view
        // shading model mask, 32.6.13절 RS9b2b).
        uint32 shadingModels = 0;
        // 정점을 옮기는 정점 입력(DeformedMeshInput)마다 메시 pass다(38.5절·56.4절 — 메시 pass
        // 셰이더만 채운다, 텍스처·상수는 이 항목 것). 묶음에 그 입력의 pass가 없으면 null이다.
        UniquePtr<MaterialGpu> deformed[DeformedMeshInputCount];
        // 그 입력의 그리기를 엔진 기본 머티리얼로 대체한다고 알렸는가(구조가 바뀔 때마다 한 번 —
        // UE의 usage 없는 머티리얼과 같은 규칙)다.
        bool deformedFallbackReported[DeformedMeshInputCount] = {};
        // Terrain 정점 입력의 메시 pass다(45.2.10절 TNR1b3b1 — 묶음이 Terrain pass를 모두 가질 때만
        // 연다). 없는 머티리얼은 고르기가 엔진 기본으로 바꾸고(45.2.12절 TNR1d2), 엔진 기본에도
        // 없으면 terrainMissingReported로 Error를 한 번 낸다.
        UniquePtr<MaterialGpu> terrain;
        bool terrainMissingReported = false;
        // 입자 모양(RenderParticleShape)마다 정점 입력의 메시 pass와 대체 알림이다(53.13절 FU13 —
        // skinned와 같은 규칙).
        UniquePtr<MaterialGpu> particles[ParticleShapeCount];
        bool particleFallbackReported[ParticleShapeCount] = {};
        // Polyte 정점 입력의 GBuffer pass와 velocity pass, depth 자리의 머티리얼 래스터,
        // 깊이만 그리는 pass들이다(Docs/Design/Polyte 6.2.3절, 6.1.2절, 5.7절, 5.8절).
        // RenderMaterial::polyteShaders가 거짓이면 null이다.
        UniquePtr<MaterialGpu> polyte;
    };

    // 그 가운데 compute로 그리는 것(화면의 둘, 가상 그림자의 둘)을 연다. 실패 원인 또는
    // nullptr이다.
    const char* PreparePolyteComputePasses(const RenderMaterial& found, uint32 textureCount,
                                           MaterialGpu& target) noexcept;
    // Polyte 정점 입력의 pass(MaterialGpu::polyte)를 target에 연다. 실패 원인 또는 nullptr이다.
    const char* PreparePolytePasses(graphics::Device& device, const RenderMaterial& found,
                                    uint32 textureCount, uint32 renderPaths,
                                    MaterialGpu& target) noexcept;

    // 볼륨 정책 셰이더가 읽는 텍스처 둘이다(30.6.10절 RS7e4c). 켜진 볼륨이 없으면 null이다.
    struct VolumeLightmapTextures {
        GraphTexture stack;
        GraphTexture ambient;

        bool IsNull() const noexcept {
            return stack.IsNull();
        }
    };

    // 그리기 하나가 묶는 구운 조명 텍스처다. 셰이더의 정책이 읽는 것만 묶는다.
    struct StaticLightingTextures {
        // 라이트맵 정책의 텍스처다(LightmapAtlasHandles).
        RenderHandle lightmap[LightmapTextureCount];
        VolumeLightmapTextures volume;
    };

    // 런타임 가상 텍스처의 페이지를 그리는 pass를 연다(RendererGpuVirtualTexture.cpp). 실패 원인
    // 또는 nullptr이다. 셰이더가 없는 것은 실패가 아니다.
    const char* PrepareVirtualTexturePasses(const RenderMaterial& material, uint64 meshInput,
                                            uint32 textureCount, MaterialGpu& target) noexcept;

    // 광선 추적 장면의 움직이는 정점 CS를 연다. 실패 원인 또는 nullptr이다.
    const char* PrepareRayDeformPass(const RenderMaterial& material, uint64 meshInput,
                                     uint32 textureCount, MaterialGpu& target) noexcept;

    // 광선 추적 장면의 마스크 CS를 연다. 실패 원인 또는 nullptr이다.
    const char* PrepareRayOpacityPass(const RenderMaterial& material, uint64 meshInput,
                                      uint32 textureCount, MaterialGpu& target) noexcept;

    // 광선 추적 장면의 히트에서 표면을 구하는 CS를 연다. 실패 원인 또는 nullptr이다.
    const char* PrepareRayHitSurfacePass(const RenderMaterial& material, uint64 meshInput,
                                         uint32 textureCount, MaterialGpu& target) noexcept;

    // 광선이 맞은 자리에 데칼을 쌓는 CS를 연다. 실패 원인 또는 nullptr이다.
    const char* PrepareRayDecalPass(const RenderMaterial& material, uint32 textureCount,
                                    MaterialGpu& target) noexcept;

    // 광선 추적 장면의 머티리얼 CS가 읽는 메시의 정점 입력이다.
    enum class RayMeshInput : uint8 {
        Static,
        Skinned,
        Morph,
        Cloth,
        Spline,
        Terrain
    };

    static uint64 RayMeshInputHash(RayMeshInput input) noexcept;
    // skinned 메시의 구획이 읽는 정점 입력이다.
    static RayMeshInput RaySkinnedInputOf(const RenderMesh& mesh, uint32 section) noexcept;
    // 그 정점 입력의 pass들이다. owner가 null이거나 그 입력의 pass가 없으면 null이다.
    static MaterialGpu* RayMeshPassesOf(MaterialGpu* owner, RayMeshInput input) noexcept;

    // 광선 추적 장면이 쓰는 머티리얼 CS 하나를 연다. 묶음에 없거나 RayMaterialConstants에 없는
    // 공유 상수를 읽으면 ready는 거짓 그대로이고, 쓸 때 알린다. 부르는 쪽이 공유 상수를 하나 더
    // 묶으면 그 이름이 ownConstant다. 실패 원인 또는 nullptr이다.
    const char* PrepareRayMaterialPass(const RenderMaterial& material, uint64 shaderType,
                                       uint64 meshInput, Span<const char* const> outputs,
                                       uint32 textureCount, MaterialPassShaders& shaders,
                                       bool& ready, const char* ownConstant = nullptr) noexcept;

    // 광선 추적 장면의 머티리얼 CS가 묶는 공유 상수(viewIndex번째 view의 View와 Scene, SkyLight)다.
    // 값은 그래프를 실행하기 전에 view 기록이 채운다.
    Result<SharedConstantBindings> RayMaterialConstants(SceneBuffers& buffers,
                                                        usize viewIndex) noexcept;

    // 머티리얼 CS가 읽는 장면 자원과 시스템 텍스처의 접근을 선언한다.
    static void DeclareRayMaterialResources(const MeshPassParameters& parameters,
                                            GraphPassAccesses& accesses) noexcept;

    // 그리기 하나의 머티리얼 상수·텍스처 묶기를 그래프 arena에 만들고 텍스처 접근을 선언한다(SVT는
    // 프레임 0). declared는 accesses에 이미 선언한 텍스처다. staticLighting은 정적 조명 정책
    // 셰이더일 때만 묶는다. 오류: 할당·import 실패.
    Result<const MaterialDraw*>
    RecordMaterialDraw(graphics::Device& device, const RenderHandleTable& handles,
                       RenderGraph& graph, const MaterialGpu& material,
                       const MaterialPassShaders& shaders, GraphPassAccesses& accesses,
                       ImportedTextures& importedTextures, DeclaredTextures& declared,
                       const StaticLightingTextures& staticLighting = {}) noexcept;

    // 셰이더가 읽는 종류의 기본 텍스처다(21.13.1절 — UE처럼 2D·cube는 흰색, 배열·볼륨은 0). 문맥
    // 전이거나 장치가 그 종류를 지원하지 않거나 SVT면 null이다.
    RenderHandle DefaultMaterialTexture(material::MaterialTextureKind kind) const noexcept;

    // 머티리얼 텍스처 slot에 묶을 텍스처 handle을 import한다(21.13.1절). handle이 null이거나
    // 셰이더가 읽는 종류와 맞지 않으면 그 종류의 기본 텍스처이고, 맞지 않는 까닭은 머티리얼마다
    // 값이나 구조가 바뀔 때 한 번 Error로 남긴다. SVT slot에는 부르지 않는다. 오류: 준비되지 않은
    // handle, import 실패, 장치가 지원하지 않는 종류 Unsupported.
    Result<GraphTexture> ImportMaterialTexture(graphics::Device& device,
                                               const RenderHandleTable& handles, RenderGraph& graph,
                                               ImportedTextures& importedTextures,
                                               const MaterialGpu& material, usize slot,
                                               RenderHandle handle) const noexcept;

    // 페이지로 나뉜 텍스처 slot(SVT와 런타임 가상 텍스처)의 묶기를 모두 더하고 텍스처
    // 접근(access)을 선언한다. 머티리얼을 그리는 pass는 모두 보통 텍스처를 묶은 뒤 이것을 부른다.
    // frame은 SVT의 프레임이다. declared가 있으면 그 목록으로 접근을 한 번만 선언하고(여러 그리기
    // pass), 없으면 이 호출 안에서만 거른다. textures와 pagedTextures의 크기는
    // MaterialTextureBindingCapacity와 MaterialPagedTextureBindingCapacity다. 오류: 그래프 상수와
    // 자원의 오류.
    Result<void> AppendMaterialPagedTextureBindings(
        RenderGraph& graph, GraphPassAccesses& accesses, graphics::ResourceAccess access,
        const MaterialGpu& material, const MaterialPassShaders& shaders, uint32 frame,
        MaterialTextureBinding* textures, uint32& textureCount,
        MaterialPagedTextureBinding* pagedTextures, uint32& pagedTextureCount,
        DeclaredTextures* declared) noexcept;

    // SVT slot의 몫이다(48.10절 4). slot마다 FindSparseVolumeTextureBinding(id, frame)의 page
    // table과 tile A·B를, 없으면 없음 binding(SparseVolumeTextureFallback)을 더한다.
    Result<void> AppendMaterialSparseVolumeBindings(
        RenderGraph& graph, GraphPassAccesses& accesses, graphics::ResourceAccess access,
        const MaterialGpu& material, const MaterialPassShaders& shaders, uint32 frame,
        MaterialTextureBinding* textures, uint32& textureCount,
        MaterialPagedTextureBinding* pagedTextures, uint32& pagedTextureCount,
        DeclaredTextures* declared) noexcept;

    // 런타임 가상 텍스처 slot의 몫이다(VirtualTexture 7.8절). 지금 연 장면의 것을, 없거나 종류가
    // 다르면 비어 있는 것을 더한다. 종류가 다르면 Warning을 한 번 남긴다.
    Result<void> AppendMaterialVirtualTextureBindings(
        RenderGraph& graph, GraphPassAccesses& accesses, graphics::ResourceAccess access,
        const MaterialGpu& material, const MaterialPassShaders& shaders,
        MaterialTextureBinding* textures, uint32& textureCount,
        MaterialPagedTextureBinding* pagedTextures, uint32& pagedTextureCount,
        DeclaredTextures* declared) noexcept;

    // 셰이더가 피드백을 적으면 지금 고른 view의 판과 상수를 draw에 넣고 판의 쓰기를 pass에
    // 선언한다(VirtualTexture 7.8절). declared는 AppendMaterialVirtualTextureBindings의 것이다.
    // 오류: 그래프 오류, 할당 실패.
    Result<void> AttachVirtualTextureFeedback(RenderGraph& graph, GraphPassAccesses& accesses,
                                              const MaterialPassShaders& shaders,
                                              DeclaredTextures& declared,
                                              MaterialDraw& draw) noexcept;

    // 이 머티리얼을 피드백을 적는 셰이더로 그리는가다(WritesVirtualTextureFeedback). 장치가 픽셀
    // 단계의 저장 이미지를 지원하는데 상한이 모자라 적지 못하면 Warning을 한 번 남긴다.
    bool UsesVirtualTextureFeedback(const graphics::Device& device,
                                    const material::MaterialShaderTraitsFixed& traits,
                                    uint32 otherStorageImages) noexcept;

    // view의 base pass가 피드백을 적으면서 자르는 머티리얼을 그리는가다. 그런 view는 깊이 pass를
    // 먼저 그린다(VirtualTextureFeedbackNeedsDepthPass).
    bool FeedbackNeedsDepthPass(const graphics::Device& device,
                                const RenderViewResult& view) const noexcept;

    // decal 그리기 실패 원인 bit다(MaterialGpu::decalFailuresReported).
    static constexpr uint8 DecalDrawFailureNoShader = 1u << 0;
    static constexpr uint8 DecalDrawFailureNoBlendState = 1u << 1;
    static constexpr uint8 DecalDrawFailureNoIndependentBlend = 1u << 2;
    static constexpr uint8 DecalDrawFailureNoRayShader = 1u << 3;

    // view 하나의 후처리 머티리얼을 그리는 구현과 그 문맥이다(51.9.6절 PP6c —
    // Private/RendererPostMaterials.h).
    struct PostMaterialContext;
    class PostMaterialPasses;

    // 놓을 머티리얼 GPU 자원이다(revision이 바뀌었거나 테이블에서 빠졌다). 같은 lane 프레임의
    // 그래프에 그 자원을 가리키는 그리기가 기록됐을 수 있으므로(장면 여럿이 한 그래프 — 앞 장면
    // 기록 뒤 다음 장면 packet이 머티리얼을 바꿈) Renderer 프레임 번호가 넘어간 뒤에 놓는다(그
    // 프레임 그래프는 이미 실행됐다). 값만 바뀐 머티리얼은 state 없이 옛 상수 버퍼만 둔다.
    struct RetiringMaterial {
        UniquePtr<MaterialGpu> state;
        graphics::ConstantBufferHandle constants;
        uint64 frame = 0;
    };

    SceneBuffers* FindScene(RenderSceneId scene) noexcept;
    Result<SceneBuffers*> CreateScene(graphics::Device& device, RenderHandleTable& handles,
                                      RenderSceneId scene, uint32 capacity) noexcept;

    // rows행을 담고 내용이 0인 GPU Scene 버퍼를 만든다. 오류: 할당 실패, 장치 오류.
    Result<RenderHandle> CreateInstanceDataBuffer(graphics::Device& device,
                                                  RenderHandleTable& handles,
                                                  uint32 rows) const noexcept;

    // 지금 버퍼의 모든 행을 다음 버퍼로 옮기는 GPU 복사를 업로드 기록에 쌓는다. 오류: 장치 오류.
    Result<void> CopyInstanceData(graphics::Device& device, const RenderHandleTable& handles,
                                  const SceneBuffers& buffers) const noexcept;

    // GPU Scene이 더 큰 버퍼를 원하면 만들어 두고 알린다. 다음 프레임이 바꿔 쓴다. 만들지 못하면
    // Error를 남기고 옛 버퍼로 계속 그린다.
    void GrowInstanceData(graphics::Device& device, RenderHandleTable& handles,
                          SceneBuffers& buffers, GpuScene& gpuScene) noexcept;

    // 메시 pass가 읽는 인스턴스 묶음 버퍼 둘이다(55.4절).
    struct InstanceGroupViews {
        GraphBufferView groups;
        GraphBufferView custom;
    };

    // 인스턴스 묶음 테이블 둘의 바뀐 부분을 올리고 이 그래프에서 읽는 view를 out에 담는다. 빈
    // 테이블의 view는 0 하나다. 오류: 할당 실패, 장치 오류(바뀐 부분은 남아 다음 프레임이 다시
    // 올린다).
    Result<void> UploadInstanceGroups(const SceneGpuFrame& frame, SceneBuffers& buffers,
                                      RenderSceneId scene, InstanceGroupViews& out) noexcept;
    static void RetireConstantBuffers(graphics::Device& device,
                                      Array<graphics::ConstantBufferHandle>& buffers) noexcept;
    // 입자 묶음이 덮어쓴 머티리얼 상수(53.13절 FU13)를 이번 프레임 버퍼에 담는다.
    Result<void> CreateParticleMaterialConstants(graphics::Device& device,
                                                 SceneBuffers& scene) noexcept;
    void ReleaseScene(graphics::Device& device, SceneBuffers& scene,
                      Array<RenderHandle>& retired) noexcept;
    Result<void> OpenPass(ShaderSet& shaders, const SharedConstantSlotTable& slots,
                          const shader::ShaderTypeName& vertexType,
                          const shader::ShaderTypeName& pixelType,
                          shader::VertexInputTypeId pixelVertexInput, PassShaders& out,
                          shader::VertexInputTypeId vertexInput,
                          const shader::ShaderParameterLayout* passLayout = nullptr) noexcept;
    // 가상 그림자의 셰이더(Docs/Design/VirtualShadows 8.1절)를 연다. 집합에 없으면(그 형식이
    // 지원하지 않음) 닫힌 채 두고, 다른 까닭으로 열지 못하면 Error를 낸다.
    void OpenVirtualShadows(ShaderSet& shaders, const SharedConstantSlotTable& slots) noexcept;
    Result<void> OpenVirtualShadowDepth(ShaderSet& shaders,
                                        const SharedConstantSlotTable& slots) noexcept;
    // 위치 전용 pass의 대상, 깊이, 래스터, 이름 표다. 정점 배치와 셰이더는 부르는 쪽이 채운다.
    void SetPositionPassState(graphics::PipelineDesc& state, MeshPass pass, graphics::CullMode cull,
                              uint32 sampleCount,
                              const CustomDepthStencil& customStencil) const noexcept;
    // 정적 메시가 아닌 정점 입력(DeformedMeshInput·Terrain)의 위치 전용 pass 파이프라인이다(배치는
    // VS attributeMask로 만든 메시 배치). shaders는 그 정점 입력의 위치 전용 셰이더다. input은 실패
    // 로그의 정점 입력 이름이다. 비었으면 로그 없이 오류만 준다(호출자가 알린다 — 지형은 행마다 한
    // 번).
    Result<graphics::PipelineHandle>
    VertexInputPositionPipelineFor(PipelineCache& cache, MeshPass pass, graphics::CullMode cull,
                                   const MaterialVertexLayout& layout, uint32 sampleCount,
                                   const PassShaders& shaders, StringView input,
                                   const CustomDepthStencil& customStencil = {}) noexcept;
    // morph gather pass(38.5c절 RS12c — 작업마다 CS dispatch 하나)를 더하고 더한 pass 수를 준다.
    // 자료가 준비되지 않은 메시·파이프라인 없음이면 그 행의 skinRecords를 NoSkinRecord로
    // 바꾼다(그리지 않음). 오류: 그래프 실패.
    Result<uint32> AddMorphGatherPasses(graphics::Device& device, RenderHandleTable& handles,
                                        RenderGraph& graph, PipelineCache& cache,
                                        const MorphFrameData& morph, GraphBufferView deltas,
                                        Array<ImportedBuffer>& imported,
                                        Span<uint32> skinRecords) noexcept;
    // 이번 장면 기록의 skinned 행 skin 레코드 헤더 원소 번호다(38.5a절 RS12a — NoSkinRow는 0,
    // 레코드가 없는 행은 NoSkinRecord).
    uint32 SkinRecordOf(uint32 row) const noexcept;
    // 그리기 하나(row의 mesh section)의 skin 레코드다(38.5e절 RS12e). 천 섹션이면 그 천 묶음
    // 헤더이고, 이번 프레임 천 레코드를 만들지 못했거나 천 변형을 쓰지 못한 섹션·행 레코드가 없는
    // 행은 NoSkinRecord다(그리지 않음). 천 섹션이 아니면 SkinRecordOf(row)다.
    uint32 SkinRecordOf(uint32 row, const RenderMesh* mesh, uint32 section) const noexcept;
    // 천 변형 pass(38.5e절 RS12e — 작업마다 CS dispatch 하나)를 더하고 더한 pass 수를 준다. 매핑
    // 버퍼가 준비되지 않은 메시·파이프라인 없음이면 그 천 섹션 레코드를 NoSkinRecord로
    // 바꾼다(그리지 않음 — 천 없이 조용히 그리지 않는다). 오류: 그래프 실패.
    Result<uint32> AddClothDeformPasses(RenderHandleTable& handles, RenderGraph& graph,
                                        PipelineCache& cache, GraphBufferView simData,
                                        GraphBufferView vertices,
                                        Array<ImportedBuffer>& imported) noexcept;
    // 렌더러 MSAA 표본 수를 한 번 정한다(31.9절 RS8b2 — 장면 깊이 형식을 고른 뒤, msaaSamples_).
    void DecideMsaaSampleCount(const graphics::Device& device) noexcept;

    // 이 장치에서 거친 굴절(53.10절 FU10)을 그릴 수 있는가다. 거짓이면 Warning을 한 번 남긴다.
    bool RoughRefractionUsable(const graphics::Device& device) noexcept;
    // Renderer::GetMaxAnisotropy(호스트가 준 render.max_anisotropy)를 장치 기본 이방성으로
    // 준다(33.2절 — 장면 pass 앞). 0(주지 않음)이면 장치를 건드리지 않는다. 장치가 Busy면
    // (다른 lane이 기록 중) 다음 프레임에 다시 준다. 다른 실패는 값마다 한 번 Warning을 남기고
    // 프레임은 그대로 그린다(장치 값·샘플러는 바뀌지 않는다).
    void ApplyMaxAnisotropy(graphics::Device& device) noexcept;
    Result<graphics::PipelineHandle> PipelineFor(PipelineCache& cache, MeshPass pass,
                                                 graphics::CullMode cull, uint32 stride,
                                                 uint32 sampleCount,
                                                 const CustomDepthStencil& customStencil) noexcept;
    // passLayout은 장면 자원 말고 pass가 따로 묶는 자원의 구조체다: Polyte 정점 입력의 것이거나
    // 가상 그림자의 풀(VirtualShadowDrawParameters)이다.
    Result<void>
    OpenMaterialPass(ShaderSet& vertexSet, uint32 vertexEntry, ShaderSet& pixelSet,
                     uint32 pixelEntry, uint32 textureCount, MaterialPassShaders& out,
                     const shader::ShaderParameterLayout* passLayout = nullptr) noexcept;
    // 머티리얼 compute pass를 연다(44.5g절 VC8a — UE SetupComputeBindings): layout 하나로 공유
    // 상수 지도·자원 지도·머티리얼 자리를 만든다. outputs는 셰이더가 쓰는 버퍼와 텍스처의 이름이고
    // 그 slot을 out.outputSlots에 같은 차례로 적는다(BindMaterialOutput이 쓴다). 컴파일러가 지운
    // 자원은 이름이 있어도 되지만, 셰이더가 쓰는 자원이 outputs에 없으면 NotFound다. passLayout이
    // 있으면 outputs를 보지 않고, pass만의 자원(쓰는 것도)을 그 구조체의 지도 out.passMap으로
    // 묶는다.
    Result<void>
    OpenMaterialComputePass(ShaderSet& set, uint32 entry, Span<const char* const> outputs,
                            uint32 textureCount, MaterialPassShaders& out,
                            const shader::ShaderParameterLayout* passLayout = nullptr) noexcept;
    // 머티리얼의 GPU 자원이다(없거나 revision이 바뀌었으면 만든다). 만들지 못하면 null이다.
    MaterialGpu* PrepareMaterial(graphics::Device& device, RenderMaterialId id) noexcept;
    // PrepareMaterial이 지금 값의 머티리얼을 만들지 못한 것으로 적었는가다. 값이 바뀔 때까지 다시
    // 해 보지 않는다. 아직 만들지 않았거나 메모리가 모자랐던 것이면 거짓이다.
    bool HasFailedMaterial(RenderMaterialId id) const noexcept;
    // PrepareMaterial이 null을 준 머티리얼을 다음 프레임에 다시 하면 만들 수 있는가다. 메모리가
    // 모자랐던 것만 참이다.
    bool IsMaterialRetryable(RenderMaterialId id) const noexcept;
    // 머티리얼 값(텍스처 묶기·상수 버퍼)을 entry에 채운다. 실패하면 까닭(영어 — 로그)이고 상수
    // 버퍼는 그대로다. 성공하면 nullptr이고 앞 상수 버퍼를 replaced에 돌려준다(없으면 null).
    const char* FillMaterialValues(graphics::Device& device, const RenderMaterial& material,
                                   MaterialGpu& entry,
                                   graphics::ConstantBufferHandle& replaced) noexcept;
    static Result<graphics::ConstantBufferHandle>
    CreateCollectionConstants(graphics::Device& device, Span<const Vec4> values) noexcept;
    // 장면 buffers의 컬렉션 버퍼를 렌더러가 가진 값에 맞춘다. 오류: 할당 실패, 장치 오류(그
    // 컬렉션은 앞 값 그대로다).
    Result<void> UploadSceneCollections(graphics::Device& device, SceneBuffers& buffers) noexcept;
    // 그리기 bound에 셰이더의 지도와 자리, 머티리얼의 상수와 파라미터 컬렉션을 적는다. 컬렉션은
    // 지금 그리는 장면(Renderer::LastScene)의 값이고, 장면에 없으면 머티리얼의 기본값이다. 머티리얼
    // 대신 쓸 상수나 pass만의 자원은 부른 쪽이 뒤에 적는다.
    void BindMaterialShaders(const MaterialPassShaders& shaders, const MaterialGpu& material,
                             MaterialDraw& bound) const noexcept;
    // 그리기 하나가 머티리얼 대신 쓰는 값이다. 빈 값은 머티리얼 것을 쓴다.
    struct MaterialDrawOverrides {
        Span<const RenderMaterialTextureOverride> textures;
        // null이면 머티리얼의 상수 버퍼다.
        graphics::ConstantBufferHandle constants;
        // 구운 조명 텍스처다. 정책 셰이더와 함께만 준다(MaterialPassShaderChoice의 lightmap과
        // volumeLightmap).
        StaticLightingTextures staticLighting;
    };

    // 머티리얼 그리기의 묶기 값을 그래프 arena에 만든다(24.5절): material의 텍스처를 import해
    // 처음 보는 것만 pass 접근에 SRV로 선언하고(declared에 더한다) shaders의 단계별 자리에 둔다.
    // shaders가 compute면 compute 단계의 접근과 자리다.
    // 상수·공유 샘플러 자리도 shaders 값이다. 실패하면 failedStep에 단계 이름("texture import"·
    // "lightmap atlas import"·"sparse volume texture bindings"·"frame arena")을 둔다. SVT 묶기는
    // 프레임 0이다(48.10절 4). overrides는 입자 묶음이 덮어쓴 값이다(53.13절). 오류: import 실패는
    // 그 오류, 할당 실패 OutOfMemory.
    Result<MaterialDraw*> BuildMaterialDraw(
        graphics::Device& device, const RenderHandleTable& handles, RenderGraph& graph,
        ImportedTextures& importedTextures, DeclaredTextures& declared, GraphPassAccesses& accesses,
        const MaterialGpu& material, const MaterialPassShaders& shaders, const char*& failedStep,
        const MaterialDrawOverrides& overrides = {}) noexcept;

    // 지형 그리기 기록(45.2.10절 TNR1b3b2 — RendererTerrainGpu.cpp)이다.
    //
    // 한 장면 기록 동안 같은 값이다(AddScenePasses가 채운다). fallbackHeightmap은 처음 쓰는
    // 그리기가 만드는 1×1 검정 텍스처다(UE GBlackTexture).
    struct TerrainDrawFrame {
        graphics::Device* device = nullptr;
        RenderHandleTable* handles = nullptr;
        RenderGraph* graph = nullptr;
        PipelineCache* cache = nullptr;
        SceneBuffers* buffers = nullptr;
        const RenderTerrainTable* table = nullptr;
        Array<ImportedBuffer>* imported = nullptr;
        ImportedTextures* importedTextures = nullptr;
        Array<RenderHandle>* retired = nullptr;
        GraphTexture fallbackHeightmap;
        // 장면의 볼륨 라이트맵이 켜져 있는가(buffers의 volumeLightmap을 읽을 수 있는가)다.
        bool volumeLightmap = false;
    };

    // 지형 그리기를 붙이는 pass 묶음이다(항목 pass로 거른다): Depth는 PositionDepth·MaterialDepth,
    // Shadow는 ShadowDepth·ShadowMaterial이다.
    enum class TerrainPassGroup : uint8 {
        Depth,
        Base,
        Shadow,
        Wireframe,
        LightmapDensity
    };

    // pass 묶음 하나의 기록 요청이다. blockStart는 LOD 블록 시작(float 번호 — view는 view 번호 ×
    // LodCellCount, 그림자는 terrainLodBlock × LodCellCount)이고, 가상 텍스처의 페이지는
    // PackTerrainFixedLod의 값이다. sampleCount는 대상 표본
    // 수(그림자는 1), viewConstantSamples는 묶인 View 블록의 표본 수다. gbuffer는 Deferred
    // view(base는 GBuffer pass, depth는 GBuffer가 거부하는 머티리얼을 뺀다), attached는 그 base
    // pass에 붙은 GBuffer D·E, prepass는 깊이를 prepass가 만들었는가(base 깊이 상태)다.
    // layered는 다층 저장 Deferred view인가(LayeredSurface 8.6절 — gbuffer와 함께 참이고 거부
    // 규칙이 없다)다. withoutDepth·translucentBlend는 투명 pass 상태이고 translucentVolumeView는
    // 투명 pass가 볼륨 조명 셰이더를 고르는 view인가다(셋 다 메시 묶음과 섞는 pass — 45.2.12절
    // TNR1d2). shadowCache는 그림자 캐시 정적 pass에 그리는가다(진단 값). skipUnready는 heightmap이
    // Ready가 아닌 행을 검정 fallback으로 그리지 않고 빼는가다(voxel 태양 그림자 — voxel에 없는
    // 표면이 그림자만 드리우지 않게, 45.2.12절 TNR1d3c). phase는 가림 단계다(Direct가 아니면 부르는
    // 쪽이 그 단계의 간접 인자를 만든다 — NoteTerrainIndirect).
    struct TerrainDrawRequest {
        TerrainPassGroup group = TerrainPassGroup::Base;
        Span<const TerrainDrawItem> items;
        uint32 blockStart = 0;
        uint32 sampleCount = 1;
        uint32 viewConstantSamples = 1;
        bool gbuffer = false;
        GBufferOptionalTargets attached;
        bool prepass = false;
        bool withoutDepth = false;
        TranslucentBlendPass translucentBlend = TranslucentBlendPass::Standard;
        bool translucentVolumeView = false;
        // 투명 pass가 responsive AA 스텐실을 쓰는가(53.8절), 굴절 누적 pass가 거친 굴절 대상 둘도
        // 쓰는가(53.10절)다.
        bool responsiveStencil = false;
        bool roughDistortion = false;
        bool layered = false;
        // custom depth pass의 stencil 상태와 기준 값(37.5s절 6)이다.
        CustomDepthStencil customStencil;
        uint8 customStencilValue = 0;
        bool shadowCache = false;
        bool skipUnready = false;
        TerrainDrawPhase phase = TerrainDrawPhase::Direct;
        // 가상 텍스처 페이지의 target이다. 그 pass(RuntimeVirtualTexture)만 읽고 그때는 반드시
        // 준다.
        const RuntimeVirtualTexturePageTargets* pageTargets = nullptr;
    };

    // 기록 결과다. incomplete는 그려야 할 항목을 하나라도 제대로 그리지 못했는가(heightmap Pending
    // fallback·상한 초과·레코드 없음·공유 기하·셰이더·기록 실패 — 그림자 캐시 완전성), pending은
    // heightmap Pending·상한 초과로 덜 그렸는가(capture를 다시 찍는다)다. 뒤의 둘은
    // MaterialPassShaderChoice의 같은 이름 값이다.
    struct TerrainDrawOutcome {
        bool incomplete = false;
        bool pending = false;
        // 제대로 그리지 못한 것 가운데 다시 하면 그려질 수 있는 것이 있는가다.
        bool retryable = false;
        bool translucentVolume = false;
        bool translucencyVolumeMarkMissing = false;
    };

    // 머티리얼 pass 셰이더를 고르는 조건이다. gbuffer는 Deferred view(base·물은 GBuffer 셰이더,
    // depth는 GBuffer가 거부하는 머티리얼을 뺀다), attached는 base pass에 붙은 GBuffer D·E,
    // translucentVolumeView는 투명 pass가 볼륨 조명 셰이더를 고르는 view인가(52.12절 TLV6a),
    // translucentBlend는 투명 pass의 블렌드(holdout 누적은 조명을 쓰지 않으므로 정적 조명 정책 없이
    // 그린다), layered는 다층 저장 Deferred view인가(LayeredSurface 8.6절 — base는 다층 저장
    // 셰이더이고 GBuffer 거부 규칙이 없다)다. lightmap은 그릴 인스턴스에 라이트맵이 있는가,
    // volumeLightmap은 라이트맵이 없는 그리기이고 장면의 볼륨 라이트맵이 켜져 있는가다(30.6.4절
    // RS7e1·30.6.10절 RS7e4c·30.7절 — base·물·투명 pass만 본다).
    struct MaterialPassSelection {
        MeshPass pass = MeshPass::BasePass;
        bool gbuffer = false;
        GBufferOptionalTargets attached;
        bool translucentVolumeView = false;
        TranslucentBlendPass translucentBlend = TranslucentBlendPass::Standard;
        bool layered = false;
        bool lightmap = false;
        bool volumeLightmap = false;
        // 가상 텍스처 페이지가 쓰는 출력이다(그 pass만).
        RuntimeVirtualTexturePassOutput virtualTextureOutput =
            RuntimeVirtualTexturePassOutput::BaseColor;
    };

    // 고른 셰이더다. shaders가 null이면 그 pass에 그리지 않는다(원인은 고르기가 알렸거나 묶음에 그
    // pass가 없다).
    struct MaterialPassShaderChoice {
        const MaterialPassShaders* shaders = nullptr;
        // GBuffer PS가 쓰는 D·E다(base pass — 다층 저장 셰이더의 D는 해독 pass가 쓰므로 거짓이다).
        GBufferOptionalTargets written;
        // 라이트맵이나 볼륨 정책의 셰이더를 골랐는가다. 요청했는데 거짓이면 그 셰이더가 없어 구운
        // 조명 없이 그린다(고르기가 원인마다 한 번 알린다).
        bool lightmap = false;
        bool volumeLightmap = false;
        // 볼륨 조명 투명 셰이더를 골랐는가다(pass가 볼륨과 파란 잡음을 묶어야 한다).
        bool translucentVolume = false;
        // 투명 머티리얼인데 반투명 조명 볼륨 마커 셰이더가 없다(그 view는 마커를 쓰지 않는다 —
        // 52.11절 TLV5b3).
        bool translucencyVolumeMarkMissing = false;
    };

    // passes(정적·skinned·지형 등 정점 입력마다의 pass 묶음)에서 pass의 셰이더를 고른다. owner는
    // 텍스처·상수 주인이다(로그의 머티리얼 id).
    MaterialPassShaderChoice
    ChooseMaterialPassShaders(const graphics::DeviceFeatures& features, MaterialGpu& owner,
                              MaterialGpu& passes, const MaterialPassSelection& selection) noexcept;

    // 정적 조명 정책(baked)을 고른다: 라이트맵이 먼저이고 없으면 볼륨이다. 고른 셰이더를 choice에
    // 쓴다. 요청한 정책의 셰이더가 없으면 choice를 두고 원인마다 한 번 알린다.
    void ChooseBakedShaders(const MaterialGpu& owner, const MaterialGpu& passes,
                            const StaticLightingPassShaders& baked,
                            const MaterialPassSelection& selection,
                            MaterialPassShaderChoice& choice) noexcept;

    // 지형 머티리얼의 Terrain pass 묶음(passes)과 텍스처·상수 주인(owner)이다. Terrain 셰이더가
    // 없는 머티리얼은 고르기(RenderTerrainTable::ChooseMaterial)가 이미 엔진 기본으로 바꿨다. 엔진
    // 기본에도 없으면 둘 다 null이다(Error 한 번).
    struct TerrainMaterialPasses {
        MaterialGpu* owner = nullptr;
        MaterialGpu* passes = nullptr;
    };

    // 지형 grass map이다(55.7절 TNR10 — RendererTerrainGrass.cpp).
    //
    // 요청 하나의 결과다. error가 None이면 handle이 내보낸 그림이다. pass가 실행되다 실패하면
    // error를 적는다(handle은 회수한다).
    struct TerrainGrassExport {
        uint32 request = 0;
        ErrorCode error = ErrorCode::None;
        RenderHandle handle;
    };

    // 이번 장면의 요청을 모두 그린다. parameters는 장면 자원을 채운 메시 pass 파라미터이고
    // bufferReads는 그 가운데 pass가 읽는다고 선언할 view다. 그리지 못한 요청은 오류를 남기고
    // 넘어간다. 오류: 할당 실패.
    Result<void> AddTerrainGrassPasses(TerrainDrawFrame& frame,
                                       const MeshPassParameters& parameters,
                                       Span<const GraphBufferView> bufferReads) noexcept;
    // 요청 하나를 그리고 내보낸 handle을 준다. 오류는 요청의 결과다(55.7절 "실패").
    Result<RenderHandle> AddTerrainGrassPass(TerrainDrawFrame& frame,
                                             const RenderTerrainGrassMapRequest& request,
                                             usize index, const MeshPassParameters& parameters,
                                             Span<const GraphBufferView> bufferReads) noexcept;
    // 요청한 행을 그릴 머티리얼 pass다. 오류: NotReady(기다림)·DependencyFailed(그릴 수 없음).
    Result<TerrainMaterialPasses> TerrainGrassPassesOf(TerrainDrawFrame& frame,
                                                       uint32 row) noexcept;
    Result<ConstantBlock*> TerrainGrassViewConstantBlock(SceneBuffers& scene, usize index) noexcept;
    // 그래프가 실행되는 동안 그 요청이 실패했다고 적는다.
    void FailTerrainGrass(uint32 request, ErrorCode error) noexcept;
    // 게시하지 않은 결과를 버린다(handle은 retired로).
    void DropTerrainGrassResults(Array<RenderHandle>& retired) noexcept;

    // 광선이 맞은 표면의 물리 재질이다(Docs/Design/MaterialSystem 21.6절 —
    // RendererSurfaceTrace.cpp).
    //
    // 요청 하나의 결과다. TerrainGrassExport와 같은 규칙이다.
    struct SurfaceTraceExport {
        uint32 request = 0;
        ErrorCode error = ErrorCode::None;
        RenderHandle handle;
    };

    // 한 장면 기록 동안 같은 값이다(AddScenePasses가 채운다).
    struct SurfaceTraceFrame {
        graphics::Device* device = nullptr;
        RenderHandleTable* handles = nullptr;
        RenderGraph* graph = nullptr;
        PipelineCache* cache = nullptr;
        SceneBuffers* buffers = nullptr;
        const RenderScene* scene = nullptr;
        const GpuScene* gpuScene = nullptr;
        Array<ImportedBuffer>* imported = nullptr;
        ImportedTextures* importedTextures = nullptr;
        Array<RenderHandle>* retired = nullptr;
    };

    // 이번 장면의 요청을 모두 그린다. parameters와 bufferReads는 AddTerrainGrassPasses와 같다.
    // 그리지 못한 요청은 오류를 남기고 넘어간다. 오류: 할당 실패.
    Result<void> AddSurfaceTracePasses(SurfaceTraceFrame& frame,
                                       const MeshPassParameters& parameters,
                                       Span<const GraphBufferView> bufferReads) noexcept;
    // 요청 하나를 그리고 내보낸 handle을 준다. 오류는 요청의 결과다(21.6절 "실패"). index는 요청의
    // 자리(View 블록)다.
    Result<RenderHandle> AddSurfaceTracePass(SurfaceTraceFrame& frame,
                                             const RenderSurfaceMaterialTraceRequest& request,
                                             usize index, const MeshPassParameters& parameters,
                                             Span<const GraphBufferView> bufferReads) noexcept;
    // 요청을 검사하고 그릴 깊이 범위를 준다. 광선이 닿는 표면이 없으면 비어 있다. 오류:
    // InvalidArgument(그릴 것이 없거나 너무 많음)·NotFound(행이나 섹션이 없음).
    static Result<Optional<SurfaceTraceRange>>
    SurfaceTraceRangeOf(const SurfaceTraceFrame& frame,
                        const RenderSurfaceMaterialTraceRequest& request) noexcept;
    // 요청의 섹션을 모두 기록한다. SurfaceTraceRangeOf가 받아들인 요청이어야 한다. indices에는
    // 그리는 인스턴스의 GPU 행을 담는다. 하나라도 그릴 수 없으면 그 오류다.
    Result<Span<const DrawBatch>>
    RecordSurfaceTraceDraws(SurfaceTraceFrame& frame,
                            const RenderSurfaceMaterialTraceRequest& request,
                            GraphPassAccesses& accesses, Array<uint32>& indices) noexcept;
    // 섹션 하나를 기록한다(인스턴스와 그리기 번호는 부르는 쪽이 채운다).
    Result<void> RecordSurfaceTraceDraw(SurfaceTraceFrame& frame,
                                        const RenderSurfaceTraceDraw& draw,
                                        GraphPassAccesses& accesses, DeclaredTextures& declared,
                                        DrawBatch& out) noexcept;
    // 정점과 index 버퍼를 import해 pass 접근에 선언하고 out에 둔다. 오류: NotReady(업로드를
    // 기다림)·DependencyFailed(올리지 못함)·import 실패.
    Result<void> BindSurfaceTraceMesh(SurfaceTraceFrame& frame, const RenderMesh& mesh,
                                      const MaterialVertexLayout& layout,
                                      GraphPassAccesses& accesses, DrawBatch& out) noexcept;
    // 그릴 머티리얼이다. 엔진 기본 머티리얼로 바꾸지 않는다. 오류: NotReady(기다림)·
    // Unsupported(출력이 없음)·DependencyFailed(그릴 수 없음).
    Result<MaterialGpu*> SurfaceTraceMaterialOf(SurfaceTraceFrame& frame,
                                                RenderMaterialId id) noexcept;
    // 광선을 따라 보는 view의 공유 상수 묶음이다.
    Result<const SharedConstantBindings*>
    BindSurfaceTraceView(SurfaceTraceFrame& frame, const RenderSurfaceMaterialTraceRequest& request,
                         usize index, const SurfaceTraceRange& range) noexcept;
    Result<ConstantBlock*> SurfaceTraceViewConstantBlock(SceneBuffers& scene, usize index) noexcept;
    // 그래프가 실행되는 동안 그 요청이 실패했다고 적는다.
    void FailSurfaceTrace(uint32 request, ErrorCode error) noexcept;
    // 모든 결과의 handle을 retired로 넘기고 비운다.
    void RetireSurfaceTraceResults(Array<RenderHandle>& retired) noexcept;
    // 게시하지 않은 결과가 있으면 알리고 버린다.
    void DropSurfaceTraceResults(Array<RenderHandle>& retired) noexcept;

    // render target 그리기다(Docs/Design/RenderTargetTexture 7장 — RendererTargetDraws.cpp).
    //
    // 한 장면 기록 동안 같은 값이다(AddScenePasses가 채운다).
    struct TargetDrawFrame {
        graphics::Device* device = nullptr;
        RenderHandleTable* handles = nullptr;
        RenderGraph* graph = nullptr;
        PipelineCache* cache = nullptr;
        SceneBuffers* buffers = nullptr;
        ImportedTextures* importedTextures = nullptr;
    };

    // 이번 장면의 요청을 번호 순서로 그린다. parameters는 장면 자원을 채운 메시 pass 파라미터이고
    // bufferReads는 그 가운데 pass가 읽는다고 선언할 view다. 그리지 못한 요청은 오류를 남긴다.
    // NotReady인 요청 뒤의 것은 모두 NotReady다(순서 — 7.4절). 오류: 할당 실패.
    Result<void> AddTargetDrawPasses(TargetDrawFrame& frame, const MeshPassParameters& parameters,
                                     Span<const GraphBufferView> bufferReads) noexcept;
    // 요청 하나의 pass를 넣는다. 오류는 요청의 결과다. index는 요청의 자리(View 블록)다.
    Result<void> AddTargetMaterialPass(TargetDrawFrame& frame,
                                       const RenderTargetDrawRequest& request, usize index,
                                       const MeshPassParameters& parameters,
                                       Span<const GraphBufferView> bufferReads) noexcept;
    Result<void> AddTargetClearPasses(TargetDrawFrame& frame,
                                      const RenderTargetDrawRequest& request) noexcept;
    Result<void> AddTargetCopyPass(TargetDrawFrame& frame,
                                   const RenderTargetDrawRequest& request) noexcept;
    Result<void> AddTargetDrawMips(TargetDrawFrame& frame,
                                   const RenderTargetDrawRequest& request) noexcept;
    Result<GraphTexture> ImportTargetDrawTarget(TargetDrawFrame& frame,
                                                const RenderTargetDrawTarget& target) noexcept;
    // 요청을 그릴 머티리얼이다. 오류: NotReady(기다림), 그 밖은 그릴 수 없는 까닭(7.4절).
    Result<MaterialGpu*> TargetDrawMaterialOf(TargetDrawFrame& frame,
                                              const RenderTargetDrawRequest& request) noexcept;
    Result<const SharedConstantBindings*> BindTargetDrawView(TargetDrawFrame& frame,
                                                             const RenderTargetDrawRequest& request,
                                                             usize index) noexcept;
    Result<ConstantBlock*> TargetDrawViewConstantBlock(SceneBuffers& scene, usize index) noexcept;
    // 머티리얼의 render target pass를 연다. 실패하면 까닭(영어 — 로그)이다.
    const char* PrepareTargetDrawPass(const RenderMaterial& material, uint32 textureCount,
                                      MaterialGpu& entry) noexcept;
    // UserInterface 셰이더(장면 자원이 없다)의 자리를 찾아 entry.targetDraw를 채운다.
    Result<void> OpenUiMaterialPass(uint32 vertexEntry, uint32 pixelEntry, uint32 textureCount,
                                    MaterialGpu& entry) noexcept;
    // 이미 적은 결과의 오류를 바꾼다(그래프가 실행되는 동안 실패했거나 mip을 만들지 못했다).
    void SetTargetDrawError(uint64 number, ErrorCode error) noexcept;
    // 이 요청의 명령을 적었다(pass 람다가 부른다).
    void NoteTargetDrawRecorded(uint64 number) noexcept;
    RenderTargetDrawResult* FindTargetDrawResult(uint64 number) noexcept;

    // request 묶음의 지형 그리기를 만든다(그래프 arena — 직접 그리기, instance 1). 그리지 못한
    // 항목은 건너뛰고 outcome에 적는다(원인 로그는 한 번). 오류: 할당·그래프 기록 실패.
    Result<Span<const DrawBatch>> RecordTerrainDraws(TerrainDrawFrame& frame,
                                                     const TerrainDrawRequest& request,
                                                     GraphPassAccesses& accesses,
                                                     TerrainDrawOutcome& outcome) noexcept;
    // 간접으로 바꾼 지형 그리기(draws — RecordTerrainDraws가 방금 만든 것과 같은 순서)의 인자
    // 번호를 진단 기록에 적는다.
    void NoteTerrainIndirect(Span<const DrawBatch> draws) noexcept;
    // 항목 하나를 draw·section에 만든다(그렸으면 참).
    Result<bool> RecordTerrainDraw(TerrainDrawFrame& frame, const TerrainDrawRequest& request,
                                   const TerrainDrawItem& item, GraphPassAccesses& accesses,
                                   DeclaredTextures& declared, DrawBatch& draw,
                                   RenderMeshSection& section,
                                   TerrainDrawOutcome& outcome) noexcept;
    TerrainMaterialPasses TerrainPassesOf(graphics::Device& device, RenderMaterialId id) noexcept;
    Result<graphics::PipelineHandle>
    TerrainMaterialPipelineFor(PipelineCache& cache, const TerrainDrawItem& item,
                               const MaterialGpu& owner, const MaterialGpu& passes,
                               const MaterialPassShaders& shaders,
                               const TerrainDrawRequest& request, GBufferOptionalTargets written,
                               uint32& targetSamples) noexcept;
    // Lightmap Density 항목을 원래 머티리얼 대신 엔진 셰이더로 그리는가다(Ignis 14.19.3절).
    // 머티리얼에 그 셰이더가 없으면 알리고 참이다. 준비하지 못한 머티리얼은 거짓이다(그리지
    // 않는다).
    bool TerrainDensityUsesEngineShaders(graphics::Device& device,
                                         const TerrainDrawItem& item) noexcept;
    // 머티리얼에 Lightmap Density 셰이더가 없다고 알린다(revision마다 Error 한 번).
    static void ReportLightmapDensityMissing(MaterialGpu& material) noexcept;
    // 행의 heightmap 상태가 바뀌었으면 알린다(Ready가 아니면 Warning).
    void ReportTerrainHeightmapState(SceneBuffers& buffers, uint32 row, RenderHandle heightmap,
                                     RenderResourceState state) noexcept;
    Result<GraphTexture> TerrainFallbackHeightmap(TerrainDrawFrame& frame) noexcept;
    // 광선 추적 장면이 읽을 지형 행의 heightmap이다. 아직 올라오지 않았으면 빈 값이고, 쓸 수
    // 없으면 래스터와 같은 검정이다(fallback이 갖는다). 오류: 그래프 실패.
    Result<GraphTexture> RayTerrainHeightmap(const SceneGpuFrame& frame,
                                             const RenderTerrainTable& table, uint32 row,
                                             ImportedTextures& importedTextures,
                                             TerrainDrawFrame& fallback) noexcept;
    struct RayTerrainInputs;
    struct RayTerrainDraw;
    // 광선 추적 장면의 머티리얼 CS가 지형 행을 읽을 값을 채운다. heightmap이나 격자가 아직
    // 준비되지 않았거나 지형 프레임 자료가 없으면 거짓이다. 오류: 할당·그래프 실패.
    Result<bool> PlanRayTerrain(const SceneGpuFrame& frame, const RayTerrainInputs& inputs,
                                uint32 row, const RayTerrainGeometry& terrain,
                                RayTerrainDraw& out) noexcept;
    // 행의 기록 실패를 Error로 알린다(행·단계마다 이어지는 실패에서 한 번 —
    // TerrainRecordFailure). detail은 단계의 영어 설명, device는 장치 오류 글(없으면 빈 글)이다.
    void ReportTerrainRecordFailure(SceneBuffers& buffers, uint32 row, TerrainRecordStep step,
                                    const char* detail, ErrorCode error,
                                    StringView device) noexcept;
    // DeferredDecal 머티리얼의 decal PS를 연다(30.5절 RS7d2 — RendererDecals.cpp). 실패면 영어
    // 이유다.
    const char* PrepareDecalPasses(const graphics::Device& device, const RenderMaterial& material,
                                   uint32 textureCount, uint32 renderPaths,
                                   MaterialGpu& entry) noexcept;
    // LightFunction 머티리얼의 atlas slot PS를 연다(32.14.7절 RS9e4 —
    // RendererLightFunctionAtlas.cpp, 호환 아닌 머티리얼은 열지 않는다). 실패면 영어 이유다.
    const char* PrepareLightFunctionPass(const RenderMaterial& material, uint32 textureCount,
                                         MaterialGpu& entry) noexcept;
    // PostProcess 머티리얼의 전체 화면 PS를 연다(51.9.6절 PP6c — RendererPostMaterials.cpp).
    // 실패면 영어 이유다.
    const char* PreparePostMaterialPass(const RenderMaterial& material, uint32 textureCount,
                                        MaterialGpu& entry) noexcept;
    // Volume 머티리얼의 voxel화 PS를 연다(40.5i절 VF5 — RendererVolumetricFogVoxelize.cpp). 실패면
    // 영어 이유다.
    const char* PrepareVolumetricFogVoxelizePass(const RenderMaterial& material,
                                                 uint32 textureCount, MaterialGpu& entry) noexcept;
    // Volume 머티리얼의 구름 추적 PS를 연다(44.5b절 VC2 — RendererVolumetricCloud.cpp). 실패면
    // 영어 이유다.
    const char* PrepareVolumetricCloudPass(const RenderMaterial& material, uint32 textureCount,
                                           MaterialGpu& entry) noexcept;
    // Volume 머티리얼에서 경로가 지나는 구름의 CS 셋을 연다(Docs/Design/RayScene 13.9절 —
    // RendererGpuPathTracingClouds.cpp). 형식에 없으면 열지 않고 성공이다. 실패면 영어 이유다.
    const char* PreparePathTracingCloudPasses(const RenderMaterial& material, uint32 textureCount,
                                              MaterialGpu& entry) noexcept;
    // Volume 머티리얼의 이종 볼륨 CS와 상수 지도를 연다(47.5b절 HV2 —
    // RendererHeterogeneousVolume.cpp). 형식에 CS가 없으면 열지 않고 성공이다. 실패면 영어 이유다.
    const char* PrepareHeterogeneousVolumePass(const RenderMaterial& material, uint32 textureCount,
                                               MaterialGpu& entry) noexcept;
    // preshaded 엔진 CS를 연다(47.5f절 HV7a — 엔진 집합에서 처음 쓸 때). 집합에 없거나 지도를
    // 만들지 못하면 null이다(그리려는 view가 알린다).
    const HeterogeneousVolumePreshadedShaders* OpenHeterogeneousVolumePreshaded() noexcept;
    // 이종 볼륨 pass 입력이다(장면 깊이(1표본), view 광원 데이터, 그림자 atlas).
    struct HeterogeneousVolumeInputs {
        GraphTexture sceneDepth;
        GraphBufferView lightData;
        GraphTexture shadowAtlas;
        // 가상 그림자의 표와 풀이다(Docs/Design/VirtualShadows 8.8절). 없는 화면도 빈 것을 준다.
        VirtualShadowReads virtualShadows;
        // 먼 하늘빛 LUT와 볼륨 안개 적분 볼륨이다(47.5d절 HV5 — 안개 평가, 없는 view는 검정 LUT·빈
        // 볼륨).
        GraphTexture distantSkyLightLut;
        GraphTexture volumetricFogIntegrated;
        // 장면 velocity다(storage 포함 — HeterogeneousVolumeVelocityStorage가 참일 때만, 아니면
        // null).
        GraphTexture velocity;
        // 이 view의 그림자 자원이다(47.5e절 HV6b — 자기 그림자 표본, 둘 다 null이 아니어야 한다).
        HeterogeneousVolumeShadowResources shadows;
        // 장면 렌더의 voxel 격자다(47.5f절 HV7b2 — 디버그 보기가 읽고, 아직 만들지 않았으면
        // 만든다). 디버그 보기가 켜졌으면 null이 아니어야 한다.
        HeterogeneousVolumeVoxelGridResources* voxelGrid = nullptr;
        // Radia의 간접광 볼륨(47.5h절 HV4)과 그 배치다. 볼륨이 없는 view는 indirectPresent가
        // 거짓이고, 그때도 texture와 배치는 묶을 수 있는 빈 자원이다.
        GraphTexture indirectVolume;
        GraphBufferView indirectGrid;
        bool indirectPresent = false;
    };
    // view의 이종 볼륨을 휘도 타깃((render 크기 + view min) ÷ 축소 배율, RGBA16Float, (0, 0, 0,
    // 1)에서 시작)에 가까운 것부터 그리고 업샘플·필터한 결과를 돌려준다(47.5b절·47.5d절 HV5 —
    // bindings는 View·Scene·SkyLight·Fog). 조명 캐시 방식(47.5c절 HV3)이 켜져 있으면 볼륨마다 캐시
    // 3D 텍스처를 지우고 광원마다 캐시 CS를 돌린다. holdout 볼륨이 있고 view가 primitive alpha
    // holdout이면 holdout 타깃(R32Float, 0에서 시작)도 돌려준다. 볼륨이 없거나 장치가 타깃을 읽고
    // 쓰지 못하면(Warning 한 번) 휘도가 null이다. 머티리얼에 CS가 없으면 그 볼륨을
    // 건너뛴다(머티리얼마다 Warning 한 번).
    Result<HeterogeneousVolumeOutputs> AddHeterogeneousVolumePasses(
        graphics::Device& device, const RenderHandleTable& handles, RenderGraph& graph,
        PipelineCache& cache, ImportedTextures& importedTextures, const RenderViewResult& view,
        const MeshPassParameters& sceneParameters, const SharedConstantBindings& bindings,
        const HeterogeneousVolumeInputs& inputs) noexcept;
    // 격자 디버그 보기(47.5f절 HV7b2 — UE RenderTransmittanceWithVoxelGridCS)를 휘도 타깃 쓰기
    // view output(지운 타깃)에 쓴다: 방식 mode(0–8), 축소 배율 downsampleFactor, sceneDepth는 장면
    // 깊이(1표본)다. 격자를 아직 만들지 않았으면 만든다(blueNoise·sceneParameters — 만들기 몫).
    // 빈 격자·장치 상한이면 dispatch하지 않고 성공이다(지운 타깃이 빈 격자 결과와 같다). CS가
    // 없으면(옛 쿠킹) Warning 한 번 뒤 성공이다. 오류: 파이프라인 실패·할당 실패.
    // view 후처리 설정의 ambient cubemap 항목(52.9절 TLV4b)을 그래프 cube로 묶는다: Ready이고 장치
    // slice가 6인 텍스처만 import하고(같은 handle은 한 번), 아닌 항목은 건너뛰며 그 ref에 Warning
    // 한 번이다(다시 쓸 수 있게 되면 표지를 비운다). out은 MaxAmbientCubemaps 칸, count는 묶은
    // 수다. 오류: import 실패.
    Result<void> ResolveAmbientCubemapDraws(graphics::Device& device,
                                            const RenderHandleTable& handles, RenderGraph& graph,
                                            ImportedTextures& importedTextures,
                                            const RenderViewResult& view, AmbientCubemapDraw* out,
                                            uint32& count) noexcept;
    Result<void> AddHeterogeneousVolumeVoxelGridDebug(
        graphics::Device& device, const RenderHandleTable& handles, RenderGraph& graph,
        PipelineCache& cache, ImportedTextures& importedTextures, const RenderViewResult& view,
        const MeshPassParameters& sceneParameters, const SharedConstantBindings& bindings,
        GraphTexture blueNoise, GraphTexture sceneDepth, GraphTextureView output, int32 mode,
        int32 downsampleFactor, HeterogeneousVolumeVoxelGridResources& voxelGrid) noexcept;
    // 휘도를 장면 색에 섞고(색 One·SrcAlpha, 알파 Zero·SrcAlpha — 47.5b절 합성, view 픽셀 ÷ 남은
    // 배율에서 읽는다) holdout 타깃이 있으면 alpha에 더한다(47.5d절 HV5 — mask A, One·One).
    Result<void> AddHeterogeneousVolumeComposePass(RenderGraph& graph, PipelineCache& cache,
                                                   GraphTexture sceneColor,
                                                   const HeterogeneousVolumeOutputs& volumes,
                                                   const RenderView& view,
                                                   const SharedConstantBindings& bindings) noexcept;
    // view의 이종 볼륨 그림자 맵(47.5e절 HV6a·HV6b — RenderViewResult::heterogeneousVolumeShadows의
    // 기록된 맵)을 그린다(bindings는 View·Scene·SkyLight, lightData는 기록이 붙은 광원 데이터).
    //   - Beer: 배열을 clear 값(무효 — 투과율 1)으로 지우고 맵마다 시전 볼륨마다 머티리얼 그림자 맵
    //     CS를 (⌈r/8⌉, ⌈r/8⌉, 면 수)로 dispatch한다. 장치가 형식을 storage 읽고 쓰기·선형 필터하지
    //     못하면(Warning 한 번) 1×1×1이다. 32-bit 형식만 안 되면 Warning 한 번 뒤 RGBA16Float다.
    //   - AVSM: view 버퍼를 0(노드 0개 — 투과율 1)으로 지우고 맵마다 시전 볼륨마다 AVSM CS가 list를
    //     만들어 앞 list와 합친 뒤 압축 CS가 view 버퍼에 쓴다. 합치기·압축 CS가 없으면 Warning 한
    //     번, 빈 버퍼다.
    //   - AVSM 카메라 맵(47.5e절 HV6c2): 광원 맵 뒤에 view 목록 볼륨마다 같은 AVSM CS가 카메라
    //     기록으로 list를 만들고 합쳐 카메라 구역에 압축한다(sceneDepth — base pass 깊이, 장면
    //     깊이 자르기에 쓴다).
    //   - 격자 pipeline(47.5f절 HV7b1 — 그림자 view의 voxelGrid·cameraGrid): 광원 맵·카메라 맵을
    //     머티리얼 CS 대신 격자 그림자 CS 하나로 만들어(합치기 없음) 압축한다. 격자 GPU 자원은
    //     voxelGrid가 아직 만들어지지 않았으면 이 view가 만든다(장면 렌더마다 한 번).
    // 머티리얼에 CS가 없으면 그 볼륨을 건너뛴다(머티리얼마다 Warning 한 번). 쓰지 않는 쪽은 빈
    // 자원이다. 오류: 광원 데이터가 없음·카메라 맵인데 장면 깊이가 없음(InvalidArgument), 할당
    // 실패.
    Result<HeterogeneousVolumeShadowResources> AddHeterogeneousVolumeShadowPasses(
        graphics::Device& device, const RenderHandleTable& handles, RenderGraph& graph,
        PipelineCache& cache, ImportedTextures& importedTextures, const RenderViewResult& view,
        const MeshPassParameters& sceneParameters, const SharedConstantBindings& bindings,
        GraphBufferView lightData, GraphTexture sceneDepth,
        HeterogeneousVolumeVoxelGridResources& voxelGrid) noexcept;
    // voxel 격자 grid(장면 렌더의 그림자 격자나 경로 추적 view의 격자)를 GPU에 만든다(47.5f절
    // HV7b1 — RendererHeterogeneousVolumeVoxelGrid.cpp): 만들기 테이블을 올리고 top·indirection을
    // 빈 값, 할당자를 0으로 지운 뒤 voxel 크기·할당·raster tile·간접 인자 CS와 볼륨마다 머티리얼
    // 래스터 CS 간접 dispatch를 넣고 majorant 격자(47.5f절 HV7b2 — 칸 CS, 켜졌으면 줄이기·복사)를
    // 만든다(이 view의 bindings·파라미터 — hvGrid*는 이 view translated). out.built는 늘 참이
    // 된다. 빈 격자·엔진 CS 없음(Warning 한 번)·top·indirection·raster tile이
    // 장치 typed buffer 상한을 넘음(Warning — 바뀔 때)이면 자원 없이 성공이다. bottom voxel 수가
    // 상한을 넘으면 줄이고 Warning 한 번이다. 머티리얼에 래스터 CS가 없으면 그 볼륨을 뺀다(머티리얼
    // 마다 Warning 한 번). jitterFrame은 grid.options.jitter가 참일 때 칸 안에서 재는 자리를 고르는
    // 번호다. 오류: 할당 실패.
    Result<void> AddHeterogeneousVolumeVoxelGridPasses(
        graphics::Device& device, const RenderHandleTable& handles, RenderGraph& graph,
        PipelineCache& cache, ImportedTextures& importedTextures, const RenderViewResult& view,
        const MeshPassParameters& sceneParameters, const SharedConstantBindings& bindings,
        GraphTexture blueNoise, const HeterogeneousVolumeVoxelGrid& grid, uint32 jitterFrame,
        HeterogeneousVolumeVoxelGridResources& out) noexcept;
    // 격자 광원·카메라 맵 하나의 list를 만든다(47.5f절 HV7b1 — 격자 그림자 CS를 (⌈w/8⌉, ⌈h/8⌉,
    // 면 수)로 dispatch한다, 기록 recordOffset, list 원소 listElements, cameraTraceDistance는
    // 카메라 기록의 광선 길이). list 읽기 view를 돌려준다. 오류: 파이프라인 실패·할당 실패.
    Result<GraphBufferView> AddHeterogeneousVolumeVoxelGridShadowMap(
        RenderGraph& graph, PipelineCache& cache, const RenderViewResult& view,
        const HeterogeneousVolumeVoxelGridResources& grid, GraphBufferView lightData,
        GraphTexture blueNoise, uint32 recordOffset, uint32 width, uint32 height, uint32 faces,
        uint64 listElements, float cameraTraceDistance) noexcept;
    // 이종 볼륨이 장면 velocity를 쓰는 view인가다(47.5d절 HV5 — HeterogeneousVolumeWritesVelocity ∧
    // 볼륨 있음 ∧ 장치가 RG16Float storage 쓰기를 함). 참이면 장면 velocity를 storage로도 만든다.
    bool HeterogeneousVolumeVelocityStorage(graphics::Device& device,
                                            const RenderViewResult& view) const noexcept;
    // view의 구름 추적이 min/max 깊이 갈래인가다(44.5g절 VC8c — 깊이 축소 전에 정한다). 추적 pass와
    // 같은 머티리얼 준비·CS 판정(VolumetricCloudTraceUsesCompute)에 Mode·직접 배치·min/max CS
    // 항목을 더한다(VolumetricCloudTraceUsesMinMaxDepth). 머티리얼을 준비하지 못하면 거짓이다.
    bool VolumetricCloudTraceMinMax(graphics::Device& device, RenderMaterialId cloudMaterial,
                                    uint32 mode, bool direct, bool disableCompute) noexcept;
    // 구름 머티리얼 추적 pass를 넣는다(44.5b절 VC2 — bindings는 View·Scene·SkyLight·
    // VolumetricCloud). 머티리얼에 PS가 없거나 기록하지 못하면 빈 결과(Warning·Error 한 번)다.
    Result<VolumetricCloudTraceTargets> AddVolumetricCloudTracePass(
        graphics::Device& device, const RenderHandleTable& handles, RenderGraph& graph,
        PipelineCache& cache, ImportedTextures& importedTextures,
        const MeshPassParameters& sceneParameters, const SharedConstantBindings& bindings,
        RenderMaterialId cloudMaterial, const VolumetricCloudTraceInputs& inputs) noexcept;
    // 빈 공간 건너뛰기 pass를 넣고 앞 깊이(32 × 32 VolumetricCloudEmptySpaceSkippingFormat)를
    // 돌려준다 (44.5h절 VC7a — 추적 pass가 CS 갈래에서 부른다). 기록하지 못하면 null(Error 한 번 —
    // 추적은 검정을 읽어 건너뛰지 않는다)이다.
    Result<GraphTexture> AddVolumetricCloudEmptySpaceSkippingPass(
        graphics::Device& device, const RenderHandleTable& handles, RenderGraph& graph,
        PipelineCache& cache, ImportedTextures& importedTextures,
        const MeshPassParameters& sceneParameters, const SharedConstantBindings& bindings,
        RenderMaterialId cloudMaterial, MaterialGpu& material) noexcept;
    // view 하나의 구름 그림자 맵을 대기 광원마다 만든다(44.5d절 VC4 — 추적 PS → 1/2 추적이면
    // 복제 CS → 공간 필터 CS 반복, 최종·추적 결과를 export). 맵을 원하지 않는 광원은 null이다.
    // skyAoSpace가 있고 view가 원하면 구름 sky AO 맵도 만든다(44.5e절 VC5b — 같은 추적 PS → 설정이
    // 켜면 sky AO 필터 CS 한 번, 칸 VolumetricCloudSkyAoSlot으로 export).
    struct VolumetricCloudShadowOutputs {
        GraphTexture maps[VolumetricCloudShadowMaxLights];
        GraphTexture skyAo;
    };
    Result<VolumetricCloudShadowOutputs> AddVolumetricCloudShadowPasses(
        graphics::Device& device, const RenderHandleTable& handles, RenderGraph& graph,
        PipelineCache& cache, ImportedTextures& importedTextures,
        const MeshPassParameters& sceneParameters, const SharedConstantBindings& bindings,
        SceneBuffers& buffers, Array<RenderHandle>& retired, const RenderViewResult& view,
        usize viewIndex, const VolumetricCloudShadowMap (&spaces)[VolumetricCloudShadowMaxLights],
        const bool (&present)[VolumetricCloudShadowMaxLights],
        const VolumetricCloudShadowMap* skyAoSpace) noexcept;
    Result<ConstantBlock*> VolumetricCloudShadowConstantBlock(SceneBuffers& scene,
                                                              usize index) noexcept;
    Result<ConstantBlock*> CloudShadowSamplingConstantBlock(SceneBuffers& scene,
                                                            usize index) noexcept;
    Result<ConstantBlock*> CloudSkyAoSamplingConstantBlock(SceneBuffers& scene,
                                                           usize index) noexcept;
    Result<ConstantBlock*> TranslucencyLightingVolumeConstantBlock(SceneBuffers& scene,
                                                                   usize index) noexcept;
    // voxel 표지 pass의 View 블록(view 참)·TranslucencyVolumeMark 블록이다(52.11절 TLV5b2).
    Result<ConstantBlock*> TranslucencyVolumeMarkConstantBlock(SceneBuffers& scene, usize index,
                                                               bool view) noexcept;
    // view의 반투명 조명 볼륨 history 칸이다(없으면 0으로 더한다 — UE view state, 실패면 null).
    TranslucencyLightingVolumeHistory* TranslucencyLightingVolumeHistoryOf(SceneBuffers& scene,
                                                                           ViewId view) noexcept;
    // view의 볼륨 머티리얼 묶음을 atlas 둘에 그린다(40.5i절 VF5·53.13d절 FU13d — bindings는
    // View·Scene·Fog). 그린 묶음이 없으면 null atlas다.
    Result<VolumetricFogVoxelTargets> AddVolumetricFogVoxelizePasses(
        graphics::Device& device, RenderHandleTable& handles, RenderGraph& graph,
        PipelineCache& cache, ImportedTextures& importedTextures,
        Array<ImportedBuffer>& importedBuffers, const SceneBuffers& buffers,
        const RenderScene& scene, const GpuScene& gpuScene,
        const MeshPassParameters* sceneParameters, const SharedConstantBindings& bindings,
        const RenderViewResult& view) noexcept;
    // 렌더러 광원 함수 slot마다 광원 profile atlas slice의 왼쪽 위 slot을 그린다(32.14.7절 RS9e4 —
    // view 0 상수, 장면 메시 pass 파라미터). PS가 없거나 기록하지 못한 slot은 1(광원 함수
    // 없음)이다. renderTarget이 거짓(CPU로 올린 배열)이면 그리지 않는다.
    Result<void> AddLightFunctionAtlasPasses(graphics::Device& device,
                                             const RenderHandleTable& handles, RenderGraph& graph,
                                             PipelineCache& cache,
                                             ImportedTextures& importedTextures,
                                             const MeshPassParameters* sceneParameters,
                                             const SharedConstantBindings& bindings,
                                             bool renderTarget, GraphTexture atlas) noexcept;
    // stage의 decal PS 자리(DecalPassIndex)다. decal stage가 아니면 DecalPassCount다.
    static uint32 DecalPassIndex(DecalRenderStage stage) noexcept;
    // 그리지 않는 decal의 원인을 바뀔 때만 로그한다(계약 위반 Error, 그릴 수 없음·행렬 Warning,
    // 준비 중은 로그 없음 — 30.5절 RS7d2). 기억한 항목은 그 decal이 이 view에서 그려지거나
    // 장면 테이블에서 사라질 때만 지운다(다른 view에 안 보인다고 지우지 않는다 — 같은 원인을 view·
    // 프레임마다 다시 알리지 않는다).
    void ReportDecalSkips(RenderSceneId scene, const RenderDecalTable& table,
                          Span<const DecalSkip> skipped, Span<const ViewDecal> drawn) noexcept;
    static MaterialPassShaders& DecalShadersOf(MaterialGpu& entry, uint32 index) noexcept;
    // GBuffer PS가 GBuffer D를 쓰는가다(PS binding layout renderTargetMask bit 4 — 쿠킹된 셰이더가
    // 판정 근거, 32.3절 RS9a1).
    static bool WritesGBufferD(const MaterialPassShaders& shaders) noexcept;
    // GBuffer PS가 GBuffer E를 쓰는가다(bit 5 — 라이트맵 정책만, 30.6.7절 RS7e2b).
    static bool WritesGBufferE(const MaterialPassShaders& shaders) noexcept;
    // 머티리얼의 GBuffer base pass 그리기 거부 원인 bit(GBufferDrawFailure*, 0이면 그린다)다.
    // passHasD는 그 view의 base pass에 GBuffer D가 붙었는가다.
    static uint8 GBufferDrawFailure(const MaterialGpu& material, bool passHasD,
                                    const graphics::DeviceFeatures& features) noexcept;
    // 거부 원인을 원인마다 revision마다 한 번 Error로 알린다.
    static void ReportGBufferDrawFailure(MaterialGpu& material, uint8 failure) noexcept;
    // view의 base pass에 GBuffer D가 필요한가(그 view 묶음과 지형 base 그리기의 GBuffer PS 가운데
    // 그릴 수 있고 D를 쓰는 것이 있다)다. 머티리얼을 준비하므로 recordMaterialDraws 전에 부른다.
    bool ViewNeedsGBufferD(graphics::Device& device, Span<const InstanceBatch> batches,
                           Span<const TerrainDrawItem> terrain) noexcept;
    // view의 base pass에 GBuffer E가 필요한가(라이트맵이나 볼륨 정책으로 그릴 묶음이나 볼륨
    // 정책으로 그릴 지형이 있다)다. hasVolumeLightmap은 장면의 볼륨 라이트맵이 켜져 있는가,
    // layered는 다층 저장 view인가다. 다층 저장 view면 화소 데이터 배열에도 정적 그림자 장이 있다.
    bool ViewNeedsGBufferE(graphics::Device& device, Span<const InstanceBatch> batches,
                           Span<const TerrainDrawItem> terrain, bool hasVolumeLightmap,
                           bool layered) noexcept;
    // view의 다층 저장 base pass에 prepass 깊이 사본이 필요한가다(LayeredSurface 8.6절).
    bool LayeredStorageNeedsDepthCopy(graphics::Device& device, Span<const InstanceBatch> batches,
                                      Span<const TerrainDrawItem> terrain) noexcept;
    // view의 GBuffer base pass가 그리는 머티리얼의 shading model 비트 OR다(32.6.13절 RS9b2b — UE
    // ShadingModelMaskInView). Deferred view에서 거부되는 머티리얼은 빼고, 열리지 않은 머티리얼은
    // 그리지 않으므로 뺀다. 불변식: GBuffer를 쓰는 그리기 전부(불투명·masked 목록)의 상위 집합이다.
    // 지형 base 그리기의 머티리얼(지형 pass 묶음 — 45.2.10절)도 넣는다. layered면 다층 저장 view라
    // GBuffer 거부 규칙이 없다.
    uint32 ViewShadingModelMask(graphics::Device& device, Span<const InstanceBatch> batches,
                                Span<const TerrainDrawItem> terrain, bool layered) noexcept;
    // bin 하나의 그리기를 out에 적는다. state는 pass의 상태를 등록한 결과이고(실패면 그리지 않는다)
    // 셰이더와 그리기 상수는 이 함수가 채운다. staticLighting은 정적 조명 정책 셰이더일 때 준다.
    // 거짓이면 그리지 않는다(이유는 머티리얼마다 한 번 로그에).
    bool RecordPolyteBinDraw(const SceneGpuFrame& frame, const PolyteShadingBin& bin,
                             MaterialGpu& material, const MaterialPassShaders& shaders,
                             const Result<PipelineStateId>& state, GraphPassAccesses& accesses,
                             ImportedTextures& importedTextures, DeclaredTextures& declared,
                             polyte_bins::Draw& out,
                             const StaticLightingTextures& staticLighting = {}) noexcept;
    // 머티리얼이 깊이를 정하는 섹션을 visibility buffer에 그리는 pass의 입력이다(Docs/Design/Polyte
    // 5.7절). view 하나의 Main과 Post가 같은 값을 쓴다.
    struct PolyteMaterialRasterInputs {
        const PolyteViewInputs* view = nullptr;
        // 이 view의 bin이다. 머티리얼 래스터가 필요 없는 bin은 건너뛴다.
        Span<const PolyteShadingBin> bins;
        const SharedConstantBindings* bindings = nullptr;
        const MeshPassParameters* parameters = nullptr;
        graphics::Viewport viewport;
        graphics::ScissorRect scissor;
    };

    // view의 bin 가운데 머티리얼 래스터가 필요한 것이 있는가다. 머티리얼을 준비한다.
    bool NeedsPolyteMaterialRaster(graphics::Device& device,
                                   Span<const PolyteShadingBin> bins) noexcept;
    // Polyte로 그릴 때 표면을 미는 머티리얼인가다(Docs/Design/Polyte 9장).
    bool IsPolyteDisplaced(RenderMaterialId id) const noexcept;
    // 표면을 미는 머티리얼이면 column이 쓰는 변위 값을 out에 더한다. 오류: 할당 실패.
    Result<void> AppendPolyteDisplacedColumn(RenderMaterialId id, uint32 column,
                                             Array<PolyteDisplacedColumn>& out) const noexcept;
    // 고정 기능 래스터 바로 뒤에 부른다(PolyteMaterialRasterHook). accesses에는 부르는 쪽이
    // parameters가 읽는 자원을 미리 선언한다. 오류: 할당·그래프 기록 실패.
    Result<void> AddPolyteMaterialRaster(const SceneGpuFrame& frame,
                                         const PolyteMaterialRasterInputs& inputs,
                                         const PolyteViewOutput& drawn,
                                         const PolyteMaterialClusterOutput& clusters,
                                         GraphPassAccesses& accesses,
                                         ImportedTextures& importedTextures) noexcept;
    // 표면을 미는 머티리얼을 compute로 그릴 bin들이다.
    struct PolyteComputeBins {
        PolyteMaterialRasterStage stage = PolyteMaterialRasterStage::Clusters;
        Span<const PolyteShadingBin> bins;
        const PolyteMaterialClusterOutput* clusters = nullptr;
        const MeshPassParameters* parameters = nullptr;
        // 가상 그림자의 풀에 그린다. 줄이 bin 번호가 아니라 binColumns의 칸이고, 칸 0인 bin은
        // 그리지 않는다.
        bool isVirtualShadow = false;
        Span<const uint32> binColumns;
        // PolyteListBins의 같은 이름과 같다.
        Array<uint32>* undrawnBins = nullptr;
    };

    // 장면 자원과 머티리얼 텍스처의 읽기를 accesses에 선언한다. 갖추지 못한 머티리얼은 뺀다. out은
    // 그래프 arena의 것이다. 오류: 할당 실패.
    Result<void> RecordPolyteComputeBins(const SceneGpuFrame& frame, const PolyteComputeBins& list,
                                         GraphPassAccesses& accesses,
                                         ImportedTextures& importedTextures,
                                         Span<const polyte_bins::ComputeDraw>& out) noexcept;
    // 표면을 미는 머티리얼을 compute로 그린다(13.4절). clusters에 compute 줄이 없으면 무동작이다.
    // 오류: 할당·그래프 기록 실패.
    Result<void> AddPolyteMaterialCompute(const SceneGpuFrame& frame,
                                          const PolyteMaterialRasterInputs& inputs,
                                          const PolyteViewOutput& drawn,
                                          const PolyteMaterialClusterOutput& clusters,
                                          PolyteMaterialRasterStage stage,
                                          ImportedTextures& importedTextures) noexcept;
    // 고른 cluster를 대상에 바로 그리는 pass다(Docs/Design/Polyte 5.8절). 보통 메시의 같은 pass와
    // 깊이 상태, 색 형식이 같다.
    enum class PolyteListPass : uint8 {
        Shadow,
        CustomDepth,
        HitProxy,
        EditorSelection,
        RadiaCard
    };
    static constexpr usize PolyteListPassCount = 5;
    // 머티리얼 셰이더를 쓰지 않는 칸이다: 고정 기능, voxel(10.6.5절).
    static constexpr usize PolyteListVoxelColumn = 1;
    static constexpr usize PolyteListColumnCount = 2;
    static constexpr uint32 NoPolyteListView = NumericLimits<uint32>::Max();

    // culling 한 번으로 고른 view들의 목록과, 셰이딩 bin의 칸이다.
    struct PolyteListPlan {
        explicit PolyteListPlan(Allocator& allocator) noexcept
            : binColumns(allocator), displaced(allocator), undrawnBins(allocator) {
        }

        bool IsEmpty() const noexcept {
            return lists.IsEmpty();
        }

        // 물체가 없거나 실패하면 비었다.
        PolyteListOutput lists;
        // 셰이딩 bin 번호마다의 칸(0은 고정 기능)과 view 하나의 칸 수다.
        Array<uint32> binColumns;
        uint32 columns = 1;
        // 변위 머티리얼의 칸들이다(PolyteListInputs::displaced).
        Array<PolyteDisplacedColumn> displaced;
        // 이번에 제대로 그리지 못했지만 다시 하면 그려질 수 있는 bin이다. 차례가 없고 겹칠 수 있다.
        // 그림자처럼 결과를 다음 프레임에 남기는 쪽이 본다.
        Array<uint32> undrawnBins;
    };

    // 그림자 묶음 하나의 목록이다(5.8.2절).
    struct PolyteShadowPlan {
        explicit PolyteShadowPlan(Allocator& allocator) noexcept
            : clusters(allocator), atlasViews(allocator), cacheViews(allocator) {
        }

        PolyteListPlan clusters;
        // 묶음 안의 그림자 view마다, atlas와 캐시 텍스처에 그릴 목록의 view 번호다(없으면
        // NoPolyteListView).
        Array<uint32> atlasViews;
        Array<uint32> cacheViews;
    };

    // 목록의 view 하나를 그릴 자리다.
    struct PolyteListTile {
        uint32 listView = 0;
        // 그 view의 후보가 쓰는 bin이다.
        Span<const PolyteShadingBin> bins;
        // 그래프 arena의 것이다.
        const SharedConstantBindings* bindings = nullptr;
        graphics::Viewport viewport;
        graphics::ScissorRect scissor;
        // CustomDepth만 쓴다.
        CustomDepthStencil customStencil;
        uint32 stencilReference = 0;
    };

    struct PolyteListPassInputs {
        PolyteListPass pass = PolyteListPass::Shadow;
        const PolyteListPlan* plan = nullptr;
        Span<const PolyteListTile> tiles;
        // 보통 메시가 이미 그린 대상이다(Load). 색의 수는 pass가 정한다.
        Span<const GraphTexture> colors;
        GraphTexture depth;
        const MeshPassParameters* parameters = nullptr;
        // 섹션 상태 표(R32Uint)다.
        GraphBufferView sections;
        // PolyteListBins의 같은 이름과 같다.
        Array<uint32>* undrawnBins = nullptr;
    };

    // Radia 카드 페이지 하나에 그릴 Polyte 물체다(5.8.4절).
    struct PolyteCardPage {
        uint32 gpuRow = 0;
        PolyteCullView view;
        // listView는 AddPolyteCards가 정한다.
        PolyteListTile tile;
    };

    // 장면 view의 custom depth, 집기, 선택을 그릴 자리다(5.8.3절).
    struct PolyteViewListInputs {
        PolyteListUse use = PolyteListUse::CustomDepth;
        const SharedConstantBindings* bindings = nullptr;
        graphics::Viewport viewport;
        graphics::ScissorRect scissor;
        GraphTexture color;
        // 집기만 쓰는 섹션 번호의 대상이다(Docs/Design/Renderer 49.10절).
        GraphTexture section;
        GraphTexture depth;
        const MeshPassParameters* parameters = nullptr;
        GraphBufferView sections;
        // custom depth가 스텐실도 쓰는가다.
        bool writesStencil = false;
    };

    // Polyte cluster 목록을 만드는 쪽이 읽는 장면 버퍼다.
    struct PolyteSceneBuffers {
        // GPU Scene 항목, skin 자료, 인스턴스 묶음의 값, InstanceCustomData다.
        GraphBufferView instances;
        GraphBufferView skin;
        GraphBufferView instanceGroups;
        GraphBufferView instanceCustomData;
        // 섹션 상태 표다.
        GraphBufferView sections;
    };

    // tile을 그리는 파이프라인의 상태다. 셰이더는 부르는 쪽이 채운다.
    graphics::PipelineDesc
    PolyteListPipelineState(PolyteListPass pass, const PolyteListTile& tile,
                            uint32 drawConstantBytes,
                            const graphics::PipelineBindingNames& bindings) const noexcept;
    // 엔진 셰이더에서 고정 기능 칸과 목록 셰이더를 연다. 오류: 집합에 없으면 NotFound, 할당 실패.
    Result<void> OpenPolyteLists(ShaderSet& shaders, const SharedConstantSlotTable& slots) noexcept;
    // pass의 머티리얼 칸 셰이더다. 필요 없는 머티리얼이면 닫혀 있다. material은
    // MaterialGpu::polyte다.
    static const MaterialPassShaders& PolyteListShadersOf(PolyteListPass pass,
                                                          const MaterialGpu& material) noexcept;
    // bin마다 칸을 준다. pass에 머티리얼 셰이더가 필요 없는 bin은 0으로 남는다. 머티리얼의 자리를
    // 잡지 못한 bin도 0으로 남고 plan.undrawnBins에 적는다. 오류: 할당 실패.
    Result<void> AssignPolyteListColumns(graphics::Device& device, PolyteListPass pass,
                                         Span<const PolyteShadingBin> bins,
                                         PolyteListPlan& plan) noexcept;
    // 목록의 view 하나에서 머티리얼 셰이더로 그릴 bin들이다.
    struct PolyteListBins {
        PolyteListPass pass = PolyteListPass::Shadow;
        Span<const PolyteShadingBin> bins;
        // PolyteListPlan의 같은 이름과 같다.
        Span<const uint32> binColumns;
        const PolyteListOutput* lists = nullptr;
        uint32 listView = 0;
        // 기록하지 못한 bin을 더한다(PolyteListPlan::undrawnBins). null이면 적지 않는다.
        Array<uint32>* undrawnBins = nullptr;
    };

    // state는 pass의 상태이고 셰이더는 이 함수가 채운다. 갖추지 못한 머티리얼은 뺀다. out은 그래프
    // arena의 것이다. 오류: 할당 실패.
    Result<void> RecordPolyteListBins(const SceneGpuFrame& frame, const PolyteListBins& list,
                                      const graphics::PipelineDesc& state,
                                      GraphPassAccesses& accesses,
                                      ImportedTextures& importedTextures,
                                      DeclaredTextures& declared,
                                      Span<const polyte_bins::Draw>& out) noexcept;
    // tiles를 pass 하나로 그린다. plan이나 tiles가 비었으면 아무것도 하지 않는다. accesses의 규칙은
    // AddPolyteBasePass와 같다. 오류: 할당·그래프·파이프라인 오류.
    Result<void> AddPolyteListPass(const SceneGpuFrame& frame, const PolyteListPassInputs& inputs,
                                   GraphPassAccesses& accesses,
                                   ImportedTextures& importedTextures) noexcept;
    // 그림자 묶음의 Polyte cluster를 고른다. modes는 그림자 view마다의 캐시 방식이다(캐시를 쓰지
    // 않는 묶음은 비었다). 실패하면 plan이 비어 있다. 오류: 할당·그래프·파이프라인 오류.
    Result<void> PreparePolyteShadows(const SceneGpuFrame& frame, const ShadowFrame& shadows,
                                      uint32 groupIndex, Span<const ShadowCacheMode> modes,
                                      const PolyteSceneBuffers& scene,
                                      PolyteShadowPlan& plan) noexcept;
    // 장면 view의 RenderViewResult::polyteLists가 가진 cluster를 모두 고른다. 목록의 view 번호는
    // PolyteListRows::views의 자리다. 실패하면 plan이 비어 있다. 오류는 위와 같다.
    Result<void> PreparePolyteViewLists(const SceneGpuFrame& frame, const RenderViewResult& view,
                                        const PolyteSceneBuffers& scene,
                                        PolyteListPlan& plan) noexcept;
    // 그 가운데 inputs.use를 그린다. 규칙과 오류는 AddPolyteListPass와 같다.
    Result<void> AddPolyteViewList(const SceneGpuFrame& frame, const PolyteListRows& rows,
                                   const PolyteListPlan& plan, const PolyteViewListInputs& inputs,
                                   GraphPassAccesses& accesses,
                                   ImportedTextures& importedTextures) noexcept;
    // 카드 페이지들을 한 번에 골라 캡처 atlas에 그린다. targets의 pass, plan, tiles, sections는 이
    // 함수가 채운다. accesses의 규칙과 오류는 AddPolyteListPass와 같다.
    Result<void> AddPolyteCards(const SceneGpuFrame& frame, Span<const PolyteCardPage> pages,
                                PolyteListPassInputs targets, const PolyteSceneBuffers& scene,
                                GraphPassAccesses& accesses,
                                ImportedTextures& importedTextures) noexcept;
    // Polyte 픽셀을 머티리얼로 칠하는 pass가 쓰는 대상이다(Docs/Design/Polyte 6.2.3절).
    struct PolyteBasePassInputs {
        // 보통 메시의 base pass가 쓴 색 대상이다(Load).
        Span<const GraphColorTarget> targets;
        // 다층 저장 view의 저장 이미지다(아니면 null).
        GraphTextureView layeredStorage;
        // targets에 붙은 선택 대상이다.
        GBufferOptionalTargets attached;
        // null이 아니면 라이트맵이 없는 bin의 조명을 받는 머티리얼을 볼륨 정책으로 그린다(Renderer
        // 30.7.13절).
        VolumeLightmapTextures volumeLightmap;
    };

    // bin이 쓸 라이트맵 텍스처를 out에 준다(Renderer 30.8.4절). bin에 atlas가 없거나, 라이트맵
    // 셰이더가 없거나, 텍스처가 준비되지 않았으면 거짓이다. 셰이더가 없는 것은 한 번 알린다.
    bool FindPolyteLightmap(const RenderHandleTable& handles, const PolyteShadingBin& bin,
                            const MaterialPassShaders& shaders,
                            RenderHandle (&out)[LightmapTextureCount]) noexcept;
    // 보통 메시의 base pass 바로 뒤에 부른다. accesses에는 부르는 쪽이 parameters가 읽는 자원을
    // 미리 선언한다. 갖추지 못한 머티리얼의 픽셀은 칠하지 않는다(그 이유는 로그에 한 번). 오류:
    // 할당·그래프 기록 실패.
    Result<void> AddPolyteBasePass(const SceneGpuFrame& frame,
                                   const polyte_bins::TilePassInputs& tiles,
                                   const PolyteBasePassInputs& inputs, GraphPassAccesses& accesses,
                                   ImportedTextures& importedTextures) noexcept;
    // 가상 그림자의 열린 화면에 Polyte 물체를 그린다(Docs/Design/VirtualShadows 5.4절). materials가
    // 거짓이면 머티리얼이 깊이를 정하는 섹션도 고정 기능 셰이더로 그린다. parameters는 장면
    // 자원이고 그래프 arena의 것이다. 이번에 제대로 그리지 못했지만 다시 하면 그려질 수 있는 셰이딩
    // bin을 undrawnBins에 번호 오름차순으로 담는다. 오류: 할당·그래프·파이프라인 오류.
    Result<void> AddVirtualShadowPolyte(const SceneGpuFrame& frame,
                                        const VirtualShadowViewFrame& view,
                                        const PolyteSceneBuffers& scene, bool materials,
                                        const MeshPassParameters& parameters,
                                        ImportedTextures& importedTextures,
                                        Array<uint32>& undrawnBins) noexcept;
    // bin의 velocity를 머티리얼 셰이더로 쓰면 그 머티리얼이다(Docs/Design/Polyte 6.1.2절).
    // motionVectorOffset은 offset도 쓰는 머티리얼을 찾는가, 쓰지 않는 머티리얼을 찾는가다. 아니면
    // nullptr이다.
    MaterialGpu* PolyteVelocityMaterialOf(graphics::Device& device, const PolyteShadingBin& bin,
                                          bool motionVectorOffset) noexcept;
    // AddPolyteMaterialVelocity가 그릴 bin이 있는가다. 머티리얼을 준비한다.
    bool NeedsPolyteMaterialVelocity(graphics::Device& device, Span<const PolyteShadingBin> bins,
                                     bool motionVectorOffset) noexcept;
    // 머티리얼이 velocity를 바꾸는 Polyte 픽셀을 다시 쓴다. Polyte의 velocity pass 뒤에 부르고
    // targets는 velocity와, motionVectorOffset이면 offset이다(모두 Load). accesses의 규칙과 오류는
    // AddPolyteBasePass와 같다.
    Result<void> AddPolyteMaterialVelocity(const SceneGpuFrame& frame,
                                           const polyte_bins::TilePassInputs& tiles,
                                           Span<const GraphColorTarget> targets,
                                           bool motionVectorOffset, GraphPassAccesses& accesses,
                                           ImportedTextures& importedTextures) noexcept;
    // 다층 저장 view가 그리는 머티리얼(지형 포함)의 저장을 합친 값이다(단어 수는 최댓값).
    LayeredMaterialUse ViewLayeredUse(graphics::Device& device, Span<const InstanceBatch> batches,
                                      Span<const TerrainDrawItem> terrain) noexcept;
    // view의 decal stage 하나를 그래프에 넣는다(30.5절 RS7d2 — 정렬·대상 모드 구간마다 pass 하나).
    // 그릴 decal이 없으면 아무것도 하지 않는다. 오류: 할당 실패·그래프 기록 실패.
    struct DecalStageInputs {
        DecalRenderStage stage = DecalRenderStage::None;
        Span<const ViewDecal> decals;
        const RenderView* view = nullptr;
        const SharedConstantBindings* bindings = nullptr;
        // 장면 자원 파라미터(메시 pass와 같은 값 — sceneDepth는 이 함수가 채운다)다. readsScene이면
        // sceneGBufferA(검정 자리)·sceneCustomDepth·sceneCustomStencil도 채워져 있다.
        const MeshPassParameters* sceneParameters = nullptr;
        // 이 stage의 어떤 decal이 장면 텍스처를 읽는가다(53.7절 FU7). readsWorldNormal이면 GBuffer
        // A를 attachment로 묶지 않은 구간이 그 법선을 읽는다.
        bool readsScene = false;
        bool readsWorldNormal = false;
        GraphTexture sceneColor;
        GraphTexture gbufferA;
        GraphTexture gbufferB;
        GraphTexture gbufferC;
        // DBuffer A·B·C(BeforeBasePass — 첫 구간이 clear 값으로 연다, 30.5절 RS7d3)다.
        GraphTexture dbufferA;
        GraphTexture dbufferB;
        GraphTexture dbufferC;
        // 최종 화면 AO(AmbientOcclusion stage — 30.5절 RS7d4)다.
        GraphTexture screenAmbientOcclusion;
        // 깊이 attachment(읽기 전용 — 스텐실·깊이 검사)와 PS sceneDepth SRV다(31.9절 RS8b2). 1표본
        // view는 같은 텍스처, MSAA view의 Emissive stage는 MSAA attachment와 resolve된 SRV다.
        GraphTexture depthTarget;
        GraphTexture depthRead;
        // 색 대상·깊이 attachment의 표본 수(파이프라인 표본 수)다.
        uint32 sampleCount = 1;
    };
    Result<void> AddDecalStage(graphics::Device& device, RenderHandleTable& handles,
                               RenderGraph& graph, PipelineCache& cache,
                               ImportedTextures& importedTextures,
                               const DecalStageInputs& inputs) noexcept;
    void ReleaseMaterial(graphics::Device& device, MaterialGpu& material) noexcept;
    // 지금 테이블에 없는 머티리얼의 GPU 자원을 놓을 목록으로 옮긴다.
    void RetireRemovedMaterials() noexcept;
    void RetireMaterial(UniquePtr<MaterialGpu>&& material) noexcept;
    // 이번 Renderer 프레임보다 앞 프레임에 옮긴 머티리얼 자원을 놓는다(all이면 모두 — Close).
    // 계약: Renderer 프레임 번호(ApplyFrame의 frame)가 오르는 것은 앞 번호의 그래프 기록이 모두
    // 끝나 실행에 넘어갔다는 뜻이다(렌더 lane — 한 lane 프레임에 그래프 하나). 놓는 것은 장치
    // Retire라 GPU가 그 그래프를 마칠 때까지 장치가 미룬다. 프레임 번호가 그대로인 동안(같은
    // 그래프에 장면 여럿) 옮긴 자원은 놓지 않는다.
    void FlushRetiringMaterials(graphics::Device& device, bool all) noexcept;
    // 공용 기본 stream 버퍼가 vertexCount 정점 이상인지 보장한다(21.5절).
    Result<RenderHandle> DefaultStream(graphics::Device& device, RenderHandleTable& handles,
                                       uint32 vertexCount, Array<RenderHandle>& retired) noexcept;
    // 입자 모양의 공용 index 버퍼다(53.13절 FU13 — 처음 쓸 때 만든다). 오류: 할당·버퍼 만들기
    // 실패.
    Result<RenderHandle> ParticleIndexBuffer(graphics::Device& device, RenderHandleTable& handles,
                                             RenderParticleShape shape) noexcept;
    // 메시 상태 항목이다(없으면 만든다 — 할당 실패면 null).
    MeshState* MeshStateOf(RenderMeshId mesh) noexcept;
    Result<ConstantBlock*> ViewConstantBlock(SceneBuffers& scene, usize index) noexcept;
    Result<ConstantBlock*> EditorViewConstantBlock(SceneBuffers& scene, usize index) noexcept;
    Result<ConstantBlock*> CustomDepthViewConstantBlock(SceneBuffers& scene, usize index) noexcept;
    Result<ConstantBlock*> TranslucentVelocityViewConstantBlock(SceneBuffers& scene,
                                                                usize index) noexcept;
    // 편집 pass(HitProxy·HitProxyTranslucent·EditorSelection)의 정점 입력 input 엔진 셰이더와
    // 열렸는가다.
    const PassShaders& EditorPassShaders(MeshPass pass, uint32 input) const noexcept {
        return pass == MeshPass::EditorSelection ? editorSelectionShaders_[input]
                                                 : hitProxyShaders_[input];
    }

    bool EditorPassOpen(MeshPass pass, uint32 input) const noexcept {
        return pass == MeshPass::EditorSelection ? editorSelectionOpen_[input]
                                                 : hitProxyOpen_[input];
    }

    // 장면의 SkyLight 상수 블록(30.2절 RS7a2 — 없으면 만든다)이다. 값은 PrepareSkyLight가 채운다.
    Result<ConstantBlock*> SkyLightConstantBlock(SceneBuffers& scene) noexcept;
    // view가 묶을 SkyLight 블록이다: sky light 색 배율을 준 반사 capture view(53.9절)면 job의
    // 블록을 배율을 곱한 값으로 채우고(첫 face에서 한 번), 아니면 장면 블록이다.
    Result<ConstantBlock*> ViewSkyLightConstantBlock(graphics::Device& device, SceneBuffers& scene,
                                                     const RenderViewResult& view,
                                                     const SkyLightGraphResources& sky) noexcept;
    // 동적 확산 GI를 그리는 view의 상수를 바꾼다(30.6.5절): 라이트맵 배율을 0으로 하고, 구운 sky
    // light 확산은 동적으로 더하는 블록을 bindings에 다시 묶는다. constants는 이미 채운 view
    // 상수이고 viewBlock은 그것을 올린 블록이다.
    Result<void> UseDynamicDiffuseLighting(graphics::Device& device, SceneBuffers& buffers,
                                           usize viewIndex, bool deferred,
                                           const ViewConstants& constants,
                                           const SkyLightGraphResources& sky,
                                           ConstantBlock& viewBlock,
                                           SharedConstantBindings& bindings) noexcept;
    Result<ConstantBlock*> ShadowConstantBlock(SceneBuffers& scene, usize index) noexcept;
    Result<ConstantBlock*> ShadowViewConstantBlock(SceneBuffers& scene, usize index) noexcept;
    Result<ConstantBlock*> TranslucentShadowConstantBlock(SceneBuffers& scene,
                                                          usize index) noexcept;
    Result<ConstantBlock*> VoxelMaterialConstantBlock(SceneBuffers& scene, usize index) noexcept;
    Result<ConstantBlock*> RadiaViewConstantBlock(SceneBuffers& scene, usize index) noexcept;
    // 가상 텍스처의 페이지 하나를 그릴 자리와 상수를 만든다(RendererGpuVirtualTexture.cpp). index는
    // 이 장면이 이 프레임에 그리는 페이지의 순번이다.
    struct VirtualTexturePagePlace {
        const SharedConstantBindings* bindings = nullptr;
        const graphics::Viewport* viewport = nullptr;
        const graphics::ScissorRect* scissor = nullptr;
    };
    Result<VirtualTexturePagePlace>
    OpenVirtualTexturePage(const SceneGpuFrame& frame, SceneBuffers& scene,
                           const RuntimeVirtualTextureShape& shape, const VirtualTexturePage& page,
                           const RuntimeVirtualTexturePageGrid& grid, uint32 cell,
                           const ViewConstants& sceneView, usize index) noexcept;
    // surface cache 조명의 자원을 그래프에 둔다(37.5h절 3 — 표와 surface cache를 준비한 뒤).
    Result<void> PrepareRadiaLighting(const SceneGpuFrame& frame, RenderSceneId scene) noexcept;
    // view의 광선 추적 장면을 채운다. 없는 view와 장치는 그대로 두고 거리장을 추적한다
    // (Docs/Design/RayScene 5.1절).
    void FillRadiaRays(RenderSceneId scene, ViewId view, RadiaRaySceneBinding& out) const noexcept;
    // 비추는 첫 view에서 이번 몫의 surface cache를 비춘다(37.5h절 4.2–4.6). 다른 view에서는
    // 아무것도 하지 않는다. inputs에는 공유 상수와 광원 텍스처를 채워 넘긴다.
    Result<void> AddRadiaLighting(const SceneGpuFrame& frame, RenderSceneId scene, usize viewIndex,
                                  RadiaLightingInputs& inputs) noexcept;
    // surface cache 시각화(37.5j절 5)로 장면 색을 덮는다. inputs에는 공유 상수, sky cube, 장면 색을
    // 채워 넘긴다. 셰이더나 Radia 장면이 없으면 한 번 알리고, 자원이 아직 없는 프레임은 그냥
    // 넘긴다.
    Result<void> AddRadiaVisualization(const SceneGpuFrame& frame, RenderSceneId scene,
                                       const RenderView& view,
                                       RadiaVisualizeInputs& inputs) noexcept;
    // 광선 추적 장면의 셰이더를 연다. 없거나 장치가 받지 않으면 닫힌 채 둔다.
    void OpenRayScene(ShaderSet& shaders, const SharedConstantSlotTable& slots) noexcept;
    // 광선 추적 장면을 갱신한다(Docs/Design/RayScene 4.4절). 움직이는 표면의 정점은 머티리얼
    // 셰이더로 쓴다(4.7절). parameters의 장면 자원과 시스템 텍스처를 모두 채운 뒤, 장면을 읽는 첫
    // pass 앞에서 부른다.
    class RayDeformPasses;
    class RayOpacityPasses;
    Result<void> PrepareRayScene(const SceneGpuFrame& frame, RenderSceneId scene,
                                 const RenderScene& renderScene, SceneBuffers& buffers,
                                 const MeshPassParameters& parameters,
                                 Array<ImportedBuffer>& imported,
                                 ImportedTextures& importedTextures) noexcept;
    // 광선이 맞은 자리에 데칼을 쌓는다(10.15절).
    class RayDecalPasses;
    // 히트의 표면을 구할 때 읽는 장면의 것이다(Docs/Design/RayScene 8.3절). parameters는 장면
    // 자원과 시스템 텍스처를 모두 채운 것이고, viewIndex는 추적한 view의 번호다. decals는 경로
    // 추적만 채운다(10.15절).
    struct RayHitContext {
        const RenderScene& renderScene;
        SceneBuffers& buffers;
        const MeshPassParameters& parameters;
        Array<ImportedBuffer>& imported;
        ImportedTextures& importedTextures;
        usize viewIndex = 0;
        RayDecalPasses* decals = nullptr;
    };

    class RayHitPasses;
    // Radia의 pass가 쏜 광선의 히트에 위의 것을 잇는다(8.4.2절).
    class RadiaHitSurfaces;
    // 경로 추적 view를 그린다(Docs/Design/RayScene 10장). inputs에는 공유 상수와 히트의 조명, sky
    // cube를, composite에는 장면 색과 깊이, 공중 원근을 채워 넘긴다. 이번 프레임의 그림을 buffers의
    // 이력에 담는다. 광선 추적 장면이 아직 없으면 아무것도 그리지 않는다.
    Result<void> AddPathTracing(const SceneGpuFrame& frame, SceneBuffers& buffers,
                                RenderSceneId scene, const RenderViewResult& view,
                                const RayHitContext& context, PathTracingInputs& inputs,
                                PathTracingCompositeInputs& composite) noexcept;
    // 경로가 걸을 이질 볼륨의 격자를 만든다(13.8절). 만들 수 없으면 inputs.volumes.heterogeneous를
    // 거짓으로 바꾼다.
    Result<void> AddPathTracingVoxelGrid(const SceneGpuFrame& frame, const RenderViewResult& view,
                                         const RayHitContext& context,
                                         PathTracingInputs& inputs) noexcept;
    // 격자의 지문이다(HeterogeneousVolumeVoxelGridContents). 볼륨의 머티리얼이 준비되거나 그
    // 텍스처의 mip 수가 달라지면 바뀐다.
    uint64 PathTracingVoxelGridContents(const SceneGpuFrame& frame,
                                        const HeterogeneousVolumeVoxelGrid& grid) noexcept;
    // 광원 함수 atlas에 그리는 머티리얼들의 지문이다. 셰이더가 준비되거나 그 텍스처의 mip 수가
    // 달라지면 바뀐다.
    uint64 PathTracingLightFunctionContents(const SceneGpuFrame& frame) noexcept;
    // 경로가 걷는 구름의 머티리얼을 부른다(13.9절).
    class PathTracingClouds;
    // 누적을 이을지 정하는 이번 프레임의 값이다. clouds는 구름을 걸을 수 있을 때만 있다.
    Result<PathTracingFrame>
    PathTracingFrameOf(const SceneGpuFrame& frame, const SceneBuffers& buffers, RenderSceneId scene,
                       const RenderViewResult& view, const RayHitContext& context,
                       const RaySceneBinding& rays, const PathTracingClouds* clouds) noexcept;
    // 다 쌓은 그림의 잡음을 없앤 것이다. 끄거나 아직 쌓는 중이거나 실패했으면 null이다. 그림마다 한
    // 번만 구해 이력에 담는다(RayScene 11.5절).
    Result<GraphTexture> DenoisePathTracing(const SceneGpuFrame& frame, SceneBuffers& buffers,
                                            const RenderView& view,
                                            const PathTracingTargets& image) noexcept;
    // 광선 추적 장면(Docs/Design/RayScene 4.6절)으로 장면 색을 덮는다. inputs에는 공유 상수와 장면
    // 색을 채워 넘긴다. 그리지 못하면 한 번 알리고 넘긴다.
    Result<void> AddRaySceneVisualization(const SceneGpuFrame& frame, RenderSceneId scene,
                                          const RenderView& view, const RayHitContext& context,
                                          RaySceneVisualizeInputs& inputs) noexcept;
    // 광선 추적 그림자의 마스크다(7장). inputs에는 공유 상수와 GBuffer, velocity, 광원 데이터를
    // 채워 넘긴다. 광선을 쓰는 광원이 없거나 장면이나 셰이더가 준비되지 않았으면 빈 마스크를
    // 돌려준다. 그때 조명은 그림자 맵을 읽는다. 누적한 신호는 buffers의 이력에 담는다.
    // 이 화면의 그림자 광선이 쓸 광선 장면이다. 쏘지 않으면 null이다.
    const RaySceneBinding* RayShadowSceneOf(RenderSceneId scene,
                                            const RenderViewResult& view) const noexcept;
    Result<GraphTexture> AddRayShadows(const SceneGpuFrame& frame, SceneBuffers& buffers,
                                       RenderSceneId scene, const RenderViewResult& view,
                                       RayShadowInputs& inputs) noexcept;
    // GI 방식이 Radia인 view의 확산 간접광(37.5m절)을 구해 irradiance에 둔다. inputs에는 공유
    // 상수와 view의 텍스처(sky cube, 파란 잡음, 깊이, HZB, GBuffer, velocity)를 채워 넘긴다.
    // importedHistory는 이 그래프가 이미 import한 TAA history이고, 여기서 import하면 채운다.
    // 셰이더나 Radia 장면이 없으면 한 번 알리고, 자원이 아직 없는 프레임은 그냥 넘긴다(irradiance와
    // reflection, translucency는 그대로다). 반사 방식이 Radia인 view는 추적한 반사 층(37.5o절)을
    // reflection에 둔다. 간접광 볼륨(37.5p절)을 만들면 translucency에 둔다. frontLayer가 null이
    // 아니면 그 표면의 반사(37.5r절)도 추적해 볼륨과 함께 담는다. surfaces.count가 2 이상이면
    // closure마다의 빛도 구해 closures에 둔다(LayeredSurface 14.2절). 그때 첫 closure의 표면이
    // inputs의 GBuffer를 대신한다.
    Result<void> AddRadiaGather(const SceneGpuFrame& frame, SceneBuffers& buffers,
                                const RenderViewResult& view, RadiaProbeInputs& inputs,
                                const RadiaReflectionSurface& frontLayer,
                                const LayeredRadiaSurfaces& surfaces, GraphTexture& importedHistory,
                                GraphTexture& irradiance, GraphTexture& reflection,
                                LayeredRadiaLighting& closures,
                                RadiaTranslucencyBinding& translucency) noexcept;
    // 간접광이 Radia가 아닌 view에서 광선으로 추적하는 간접광(RayScene 9.3절)과 반사(9.2절,
    // Deferred만)다. 방식이 RayTraced인 것만 구한다. inputs와 importedHistory, surfaces는 위와
    // 같다. 결과를 irradiance와 reflection에, closure마다의 것을 closures에 둔다. 구하지 않은 것은
    // 그대로이거나 null이다. 셰이더가 없으면 한 번 알리고, 이 view의 광선 추적 장면이 아직 없는
    // 프레임은 그냥 넘긴다.
    Result<void> AddRayTracedIndirect(const SceneGpuFrame& frame, SceneBuffers& buffers,
                                      const RenderViewResult& view, RadiaProbeInputs& inputs,
                                      const LayeredRadiaSurfaces& surfaces,
                                      GraphTexture& importedHistory, GraphTexture& irradiance,
                                      GraphTexture& reflection,
                                      LayeredRadiaLighting& closures) noexcept;
    // 광선 추적 GI의 셰이더와 view가 준비되었는가다. 아니면 한 번 알린다.
    bool CanTraceRayTracedGi(const SceneGpuFrame& frame, const RenderView& view,
                             const RadiaProbeInputs& inputs) noexcept;
    // 설정과 지난 프레임의 표본을 채운다. trace는 부르는 쪽이 넣는다.
    Result<RayTracedGiInputs> MakeRayTracedGiInputs(const SceneGpuFrame& frame,
                                                    const SceneBuffers& buffers,
                                                    const RenderView& view) const noexcept;
    // 둘째부터의 closure의 것이다(LayeredSurface 14.2절). first는 첫 closure의 입력이고, gi는
    // 간접광을 구하지 않는 view에서 null이다. 결과를 이력에 넘길 out과 조명이 읽을 lighting에
    // 둔다(lighting의 0번과 count는 부르는 쪽이 채운다).
    Result<void> AddRayTracedClosures(const SceneGpuFrame& frame, const SceneBuffers& buffers,
                                      const RenderView& view, const RadiaProbeInputs& first,
                                      const LayeredRadiaSurfaces& surfaces,
                                      const RayTracedGiTargets* gi, bool reflects,
                                      RadiaClosureTargets& out,
                                      LayeredRadiaLighting& lighting) noexcept;
    // 추적하는 반사 방식인 Deferred view의 반사를 추적한다(37.5o절 5·6). trace는 화면 probe에 넘긴
    // 입력이다. surface가 null이 아니면 불투명한 장면 대신 그 표면(앞층)의 반사다. closure는 이력을
    // 고르는 closure 번호다(여러 겹이 아니면 0). 아닌 view와, 셰이더가 없는 view(한 번 알린다)는 빈
    // 결과다.
    Result<RadiaReflectionTargets>
    AddRadiaReflections(const SceneGpuFrame& frame, const SceneBuffers& buffers,
                        const RenderView& view, const RadiaProbeInputs& trace,
                        const RadiaReflectionSurface& surface, uint32 closure) noexcept;
    // 둘째부터의 closure의 간접광과 반사를 구한다(LayeredSurface 14.2절). first는 첫 closure의
    // 입력이고 probes는 그 결과다.
    Result<void> AddRadiaClosures(const SceneGpuFrame& frame, const SceneBuffers& buffers,
                                  const RenderView& view, const RadiaProbeInputs& first,
                                  const LayeredRadiaSurfaces& surfaces,
                                  const RadiaProbeTargets& probes,
                                  RadiaClosureTargets& out) noexcept;
    // 반투명과 볼륨 안개가 읽는 간접광 볼륨(37.5p절)을 만든다. trace는 위와 같다. 설정에서 껐거나
    // 셰이더가 없으면(한 번 알린다) 빈 결과다. frontDepth와 frontReflection은 앞층의 깊이와 그
    // 반사이고, null이면 앞층이 없다.
    Result<RadiaTranslucencyTargets>
    AddRadiaTranslucency(const SceneGpuFrame& frame, const SceneBuffers& buffers,
                         const RenderView& view, const RadiaProbeInputs& trace,
                         GraphTexture frontDepth, GraphTexture frontReflection) noexcept;
    // 지난 프레임의 장면 색과 probe, 간접광을 inputs.previous에 잇는다.
    Result<void> ImportRadiaGatherHistory(const SceneGpuFrame& frame, const SceneBuffers& buffers,
                                          const RenderViewResult& view, RadiaProbeInputs& inputs,
                                          GraphTexture& importedHistory) noexcept;
    Result<ConstantBlock*> PostMaterialConstantBlock(SceneBuffers& scene, usize index) noexcept;
    // view 상태의 이번 프레임 갱신 brick마다 겹친 행의 BasePass 묶음을 만든다(36.4b절 VC4a).
    // ranges는 갱신마다 batches 안 자리 셋(시작, 지형 묶음의 시작, 끝)이다. indices는 메시 묶음의
    // 인스턴스 목록(그래프 버퍼로 올린다)이고 batchInstances는 나란한 인스턴스다. 지형
    // 묶음(45.2.12절 TNR1d3c)은 인스턴스 목록을 쓰지 않는다. 목록 상한 때문에 인스턴스가 빠진
    // brick은 다음에 다시 만들도록 state에 표시한다.
    Result<void> BuildVoxelMaterialBatches(const RenderScene& scene, const GpuScene& gpuScene,
                                           VoxelConeTracingViewState& state, Array<uint32>& indices,
                                           Array<VoxelBatchInstance>& batchInstances,
                                           Array<InstanceBatch>& batches,
                                           Array<uint32>& ranges) noexcept;
    Result<ConstantBlock*> FogConstantBlock(SceneBuffers& scene, usize index) noexcept;
    Result<ConstantBlock*> SkyAtmosphereConstantBlock(SceneBuffers& scene, usize index) noexcept;
    Result<ConstantBlock*> ForwardSsrConstantBlock(SceneBuffers& scene, usize index) noexcept;
    Result<ConstantBlock*> VolumetricCloudConstantBlock(SceneBuffers& scene, usize index) noexcept;
    // 장면 깊이 형식을 고른다(한 번 — 깊이·스텐실 attachment와 표본을 받는 첫 후보, 둘째 후보면 Log
    // Info). 후보가 없으면 Log Error와 Unsupported다.
    Result<void> PrepareSceneDepth(graphics::Device& device) noexcept;

    Result<void> PrepareHzb(graphics::Device& device, PipelineCache& cache) noexcept;
    // 노출 readback을 요청한다(51.4.1절 PP1a — 그래프 기록 전, UE EnqueueExposureBufferReadback —
    // 회수는 ApplyFrame 앞의 CollectSceneReadbacks): 이번 프레임에 없는 view의 상태와
    // readback을 끈 view의 ring을 놓고, readback view마다 직전 프레임 판을 요청한다. 담겨 있던 판
    // handle은 모두 retired로 넘긴다.
    void UpdateExposureReadbacks(graphics::Device& device, RenderHandleTable& handles,
                                 SceneBuffers& buffers, Span<const RenderViewResult> frameViews,
                                 Array<RenderHandle>& retired) noexcept;
    // light grid 넘침 진단이다(53.4절 FU4, RendererLightGridFeedback.cpp): 끝난 readback을 읽어
    // 넘쳤으면 Warning을 남긴다 / 앞 프레임의 판을 요청하고 handle을 retired로 넘긴다 / 고리의
    // 요청을 모두 놓는다.
    void CollectLightGridFeedback(graphics::Device& device, SceneBuffers& buffers) noexcept;
    void RequestLightGridFeedback(graphics::Device& device, RenderHandleTable& handles,
                                  SceneBuffers& buffers, Array<RenderHandle>& retired) noexcept;
    void ReleaseLightGridFeedback(graphics::Device& device, SceneBuffers& buffers,
                                  Array<RenderHandle>& retired) noexcept;
    // surface cache 되먹임이다(37.5l절, RendererRadiaFeedback.cpp): 이 그래프의 판과 그 안의 view의
    // 자리(처음 부를 때 만든다) / 끝난 readback을 Radia 장면에 넘긴다 / 앞 프레임의 판을 요청하고
    // handle을 retired로 넘긴다 / 고리의 요청을 모두 놓는다.
    Result<RadiaFeedbackBinding> RadiaFeedbackFor(const SceneGpuFrame& frame, RenderSceneId scene,
                                                  ViewId view) noexcept;
    void CollectRadiaFeedback(graphics::Device& device, SceneBuffers& buffers,
                              RenderSceneId scene) noexcept;
    void RequestRadiaFeedback(graphics::Device& device, RenderHandleTable& handles,
                              SceneBuffers& buffers, Array<RenderHandle>& retired) noexcept;
    void ReleaseRadiaFeedback(graphics::Device& device, SceneBuffers& buffers,
                              Array<RenderHandle>& retired) noexcept;
    // 엔진 집합의 pass 셰이더·지도를 열고 그 집합 lease를 잡는다(지금 집합이 있으면 그 lease를
    // 놓는다 — 23.10절 RS0b6). 늦게 만드는 파이프라인을 비운다. Open과 ReplaceEngineShaders가
    // 부른다. 실패하면 멤버를 바꾸지 않는다.
    Result<void> OpenEngineShaders(ShaderSet& shaders,
                                   const SharedConstantSlotTable& slots) noexcept;
    const SceneBuffers* FindScene(RenderSceneId scene) const noexcept;
    void ReportMeshState(RenderMeshId mesh, RenderResourceState state) noexcept;

    Allocator* allocator_;
    Renderer* renderer_;
    RendererGpuDesc desc_;
    ShaderSet* shaders_ = nullptr;
    ShaderSet* project_ = nullptr;
    RenderHandleTable* contextHandles_ = nullptr;
    RendererGpuMaterialHooks hooks_;
    RendererMaterialContext context_;
    bool contextInstalled_ = false;
    // Project 집합 epoch와 마지막으로 본 공급자 묶음 상태 세대다(MDS-3 세부).
    uint64 projectEpoch_ = 0;
    // 엔진 집합 epoch다(23.10절 RS0b6 — 같은 집합 교체를 건너뛴다).
    uint64 engineEpoch_ = 0;
    uint64 provisionGeneration_ = 0;
    const SharedConstantSlotTable* slots_ = nullptr;
    PassShaders depthShaders_;
    PassShaders velocityShaders_;
    // 정점을 옮기는 정점 입력 하나의 엔진 위치 전용 셰이더다. 엔진 집합에 그 조합이 있을 때만
    // 열린다.
    struct DeformedPositionPasses {
        PassShaders depth;
        PassShaders velocity;
        PassShaders shadow;
        // depth·velocity·shadow가 모두 열렸는가와 없다고 알렸는가(한 번)다.
        bool isOpen = false;
        bool isMissingReported = false;
        // 편집 Wireframe pass다(42.5c절 RN6c).
        PassShaders wireframe;
        bool isWireframeOpen = false;
    };
    DeformedPositionPasses deformedPositions_[DeformedMeshInputCount];
    // 지형 위치 전용 pass(45.2.10절 TNR1b3b1 — Terrain 조합의 depth·그림자, velocity 없음)와 없다고
    // 알렸는가(한 번)다.
    PassShaders depthTerrainShaders_;
    PassShaders shadowTerrainShaders_;
    bool terrainPositionOpen_ = false;
    bool terrainPositionMissingReported_ = false;
    // 지형 위치 전용 Wireframe 셰이더가 없다고 알렸는가(한 번)다.
    bool terrainWireframeMissingReported_ = false;
    // 편집 Wireframe pass(42.5c절 RN6c — 엔진 WireframeVertex·WireframePixel, 정점 입력마다)와
    // 없다고 알렸는가(한 번)다.
    PassShaders wireframeShaders_;
    PassShaders wireframeTerrainShaders_;
    bool wireframeOpen_ = false;
    bool wireframeTerrainOpen_ = false;
    bool wireframeMissingReported_ = false;
    // illuminance 계 stamp PS 항목(51.4.5절 PP1e4 — GBuffer D 없는 판 0·있는 판 1, 없으면
    // NoShaderSetEntry)과 없다고 알렸는가(한 번)다.
    uint32 illuminanceMeterStampEntries_[2] = {NoShaderSetEntry, NoShaderSetEntry};
    bool illuminanceMeterStampMissingReported_[2] = {false, false};
    // 편집 hit proxy·선택 깊이 pass(49.4·49.5절 SP-RN2 — 엔진 HitProxyVertex와 HitProxyPixel·
    // EditorSelectionPixel)의 정점 입력마다(Static 0, DeformedMeshInput 값 + 1, 마지막이 Terrain)
    // 셰이더와 열렸는가, 없다고 알렸는가(한 번)다.
    static constexpr uint32 EditorTerrainInput = DeformedMeshInputCount + 1;
    static constexpr uint32 EditorMeshInputCount = EditorTerrainInput + 1;
    // 그 순번의 정점 입력이다.
    static shader::VertexInputTypeId EditorMeshInputOf(uint32 input) noexcept;
    PassShaders hitProxyShaders_[EditorMeshInputCount];
    PassShaders editorSelectionShaders_[EditorMeshInputCount];
    bool hitProxyOpen_[EditorMeshInputCount] = {};
    bool editorSelectionOpen_[EditorMeshInputCount] = {};
    bool hitProxyMissingReported_ = false;
    // 편집 보기 모드 Lightmap Density(Ignis 14.19.3절)의 정점 입력마다 엔진 셰이더와 열렸는가다.
    PassShaders lightmapDensityShaders_[EditorMeshInputCount];
    bool lightmapDensityOpen_[EditorMeshInputCount] = {};
    bool hitProxyTerrainMissingReported_ = false;
    // morph gather를 못 했다고 알렸는가(파이프라인 없음·자료 상한 — 한 번)다.
    bool morphGatherFailureReported_ = false;
    // 천 변형을 못 했다고 알렸는가(파이프라인 없음 — 한 번)와 천 자료가 장치 상한을 넘었다고
    // 알렸는가(한 번)다(38.5e절 RS12e).
    bool clothDeformFailureReported_ = false;
    bool clothCapacityReported_ = false;
    // 천 매핑 view를 만들지 못했다고 알렸는가(한 번)다.
    bool clothMappingViewReported_ = false;
    // 단순 요소 셰이더가 없다고 알렸는가(한 번 — 39.5a절 RS13a)다.
    bool simpleElementShadersMissingReported_ = false;
    // 마지막 장면 기록의 PC9a·PC9b 합성 pass 수다(39.5b절 RS13b — 시험용).
    uint32 lastFrameEditorComposites_ = 0;
    uint32 lastFrameDebugComposites_ = 0;
    // 마지막 장면 기록의 단순 요소 그룹 깊이 pass 수다(39.5f절 — 시험용).
    uint32 lastFrameElementGroupDepths_ = 0;
    // 마지막 장면 기록의 선택 외곽선 pass 수다(49.5절 SP-RN2b — 시험용).
    uint32 lastFrameSelectionOutlines_ = 0;
    // 마지막 장면 기록에서 사슬에 그린 후처리 머티리얼 수다(51.9.6절 PP6c).
    uint32 lastFramePostMaterials_ = 0;
    // 마지막 AddScenePasses의 노출 readback 요청·회수 수다(51.4.1절 PP1a — 시험·진단).
    uint32 lastFrameExposureReadbackRequests_ = 0;
    uint32 lastFrameExposureReadbacksCollected_ = 0;
    uint32 lastFrameVolumetricFogHistoryViews_ = 0;
    uint32 lastFrameLightShaftHistories_ = 0;
    uint32 lastFrameRoughRefractionViews_ = 0;
    uint32 lastFrameRoughRefractionHistories_ = 0;
    // skin 레코드가 장치 typed buffer 상한을 넘었다고 알렸는가(한 번)다.
    bool skinCapacityReported_ = false;
    // 이번 장면 기록의 skin 레코드(장면 행 → 헤더 원소 번호, 그래프 arena — 38.5a절 RS12a)다.
    Span<const uint32> frameSkinRecords_;
    // 이번 장면 기록의 천 자료(천 섹션 레코드·작업·시뮬레이션 자료 — 38.5e절 RS12e, 프레임마다 다시
    // 채운다)와 천 레코드를 만들었는가다(못 만든 프레임은 천 섹션을 그리지 않는다).
    ClothFrameData frameCloth_;
    bool frameClothReady_ = false;
    // 위치 전용 그림자 depth(26.6절)다.
    PassShaders shadowShaders_;
    // 가상 그림자의 풀에 그리는 셰이더(정점 입력마다 — hitProxyShaders_와 같은 번호)다.
    // virtualShadowsOpen_은 virtualShadows_까지 모두 열렸는가다.
    class VirtualShadowMaterials;
    PassShaders virtualShadowDepthShaders_[EditorMeshInputCount];
    bool virtualShadowsOpen_ = false;
    // 셰이더를 새로 열었다. 다음 프레임이 앞선 실패를 지운다.
    bool virtualShadowsReopened_ = false;
    // 그림자 atlas가 장치 텍스처 한도를 넘음을 알렸는가(한 번)다.
    bool shadowAtlasLimitReported_ = false;
    // 그림자 캐시 복사 PS와 그 VS 항목(43.5c절 BW3a), 마지막 프레임의 그림자 view별 캐시 방식이다.
    FullscreenPixelShader shadowCacheCopy_;
    uint32 shadowCacheCopyVertex_ = NoShaderSetEntry;
    Array<ShadowCacheMode> lastFrameShadowCacheModes_;
    // 장치가 거부한 render.max_anisotropy 값이다(0 = 없음 — 같은 값의 Warning은 한 번).
    uint32 refusedMaxAnisotropy_ = 0;
    // Deferred 조명 pass 셰이더(25.4절 — 엔진 집합에 Deferred가 없으면 열리지 않는다)다.
    DeferredLightingShaders deferredLighting_;
    // DefaultLit 전용 Deferred 조명 PS(43.5b절 BW2 — deferredLighting_과 같이 열린다)다.
    DeferredLightingShaders defaultLitLighting_;
    // Toon 픽셀의 직접광·반사 합성 PS(ToonShading 6.5절 — deferredLighting_과 같이 열린다)다.
    DeferredLightingShaders toonLighting_;
    DeferredLightingShaders toonReflection_;
    // Deferred 반사 합성 pass(34.2절 RS10a — deferredLightingOpen_과 같이 열린다)다.
    DeferredLightingShaders reflectionEnvironment_;
    // screen-space 반사 PS(34.2절 RS10b — Deferred와 같이 쿠킹된다)다.
    ScreenSpaceReflectionShaders screenSpaceReflections_;
    bool screenSpaceReflectionsOpen_ = false;
    // SSR 시간 필터 PS(34.2절 RS10c — SSR과 같이 쿠킹된다)다.
    ScreenSpaceReflectionTemporalShaders screenSpaceReflectionsTemporal_;
    bool screenSpaceReflectionsTemporalOpen_ = false;
    bool deferredLightingOpen_ = false;
    // 물 반사 합성(32.13절 RS9d3c — Deferred와 같이 쿠킹된다)이다. 열리지 않았는데 물이 있는
    // Deferred view를 만나면 Error 한 번이다.
    SingleLayerWaterCompositeShaders waterComposite_;
    bool waterCompositeOpen_ = false;
    // ambient cubemap 합성(52.9절 TLV4b — Deferred와 같이 쿠킹된다)이다. 열리지 않았는데 항목이
    // 있는 Deferred view를 만나면 Error 한 번이다. 쓸 수 없는 cube ref는 항목 칸마다 Warning 한 번
    // 표지다.
    AmbientCubemapCompositeShaders ambientCubemapComposite_;
    // 보기 모드 Stationary Light Overlap(Ignis 14.19.4절)이다. 광원 목록이 없는 장면은 Warning
    // 한 번이다.
    StationaryLightOverlapShaders stationaryLightOverlap_;
    // 볼륨 라이트맵 표본 구(Ignis 14.19.5절)다. 셰이더가 없으면 Error 한 번이다.
    VolumeLightmapSamplesShaders volumeLightmapSamples_;
    bool volumeLightmapSamplesMissingReported_ = false;
    // 구운 조명에 화면 AO를 곱하는 pass(30.6.8절 RS7e3)다.
    StaticAmbientOcclusionShaders staticAmbientOcclusion_;
    // 다층 표면 화소 데이터 해독이다(LayeredSurface 8.7절 — DeferredLayered와 같이 쿠킹된다).
    // 열리지 않았는데 Project가 DeferredLayered를 쿠킹했으면 Error 한 번이다.
    LayeredGBufferResolveShaders layeredGBufferResolve_;
    // 여러 겹 화소의 직접광과 sky·반사 PS(LayeredSurface 8.7절)다. 해독 PS와 같이 열린다.
    DeferredLightingShaders layeredClosureLighting_;
    DeferredLightingShaders layeredClosureReflection_;
    // 겉층의 거친 굴절을 흐리는 pass(LayeredSurface 11.2절)다. 해독 PS와 같이 열린다.
    LayeredRoughRefractionShaders layeredRoughRefraction_;
    bool layeredGBufferResolveMissingReported_ = false;
    bool ambientCubemapCompositeMissingReported_ = false;
    bool staticAmbientOcclusionMissingReported_ = false;
    TextureReportSet ambientCubemapReported_[PostSettings::MaxAmbientCubemaps];
    // rect light source texture atlas 채우기·필터(32.14.5절 RS9e2c)와 알림 마커다.
    RectLightAtlasShaders rectAtlas_;
    bool rectAtlasOpen_ = false;
    bool rectAtlasMissingReported_ = false;
    bool rectAtlasGlesReported_ = false;
    // VoxelConeTracing voxel화 CS(36.5절 VC2b)와 알림 마커다(장치 능력 없음 Warning, 셰이더 없음·
    // 설정 오류·위치 stream 없는 메시 Error — 렌더러마다 한 번).
    VoxelizeShaders voxelize_;
    bool voxelizeOpen_ = false;
    // 지형 voxel화 CS(45.2.12절 TNR1d3c)와 옛 쿠킹 알림 마커다.
    VoxelizeTerrainShaders voxelizeTerrain_;
    bool voxelizeTerrainOpen_ = false;
    bool voxelizeTerrainMissingReported_ = false;
    // voxel AO CS(36.4a절 VC3b)와 알림 마커·묶기 실패 수다.
    VoxelAmbientOcclusionShaders voxelAmbientOcclusion_;
    bool voxelAmbientOcclusionOpen_ = false;
    bool voxelAmbientOcclusionMissingReported_ = false;
    bool voxelAmbientOcclusionPrepassReported_ = false;
    uint32 voxelAmbientOcclusionBindFailures_ = 0;
    // 재질 모으기 CS(36.4b절 VC4a)와 묶기 실패 수, 재질 voxel 셰이더 없는 머티리얼 알림 마커다.
    VoxelGatherShaders voxelGather_;
    bool voxelGatherOpen_ = false;
    // 직접광 주입 CS(36.4b절 VC4b)와 묶기 실패 수다.
    VoxelInjectShaders voxelInject_;
    bool voxelInjectOpen_ = false;
    // 6방향 축소 CS(36.6d절 BW5d)와 묶기 실패 수, 옛 쿠킹 알림 마커다.
    VoxelReduceShaders voxelReduce_;
    bool voxelReduceOpen_ = false;
    bool voxelReduceMissingReported_ = false;
    uint32 voxelReduceBindFailures_ = 0;
    bool voxelBounceMissingReported_ = false;
    bool voxelForwardSpecularReported_ = false;
    bool voxelBakedLightingReported_ = false;
    uint32 voxelInjectBindFailures_ = 0;
    uint32 voxelGatherBindFailures_ = 0;
    bool voxelMaterialMissingReported_ = false;
    bool voxelBatchLimitReported_ = false;
    bool voxelizeMissingReported_ = false;
    bool voxelDeviceReported_ = false;
    bool voxelSettingsReported_ = false;
    bool voxelMeshReported_ = false;
    // 광원 profile atlas 채우기(32.14.6절 RS9e3)와 알림 마커다.
    LightProfileAtlasShaders lightProfileAtlas_;
    bool lightProfileAtlasOpen_ = false;
    bool lightProfileAtlasMissingReported_ = false;
    // toon profile atlas 채우기 셰이더와, slice마다 읽을 패턴 texture(프레임마다 다시 채운다)다.
    ToonProfileAtlasShaders toonProfileAtlas_;
    bool toonProfileAtlasOpen_ = false;
    bool toonProfileAtlasMissingReported_ = false;
    Array<ToonProfileAtlasSource> toonSources_;
    // specular profile atlas 채우기 셰이더와, slice마다 읽을 텍스처(프레임마다 다시 채운다)다.
    SpecularProfileAtlasShaders specularProfileAtlas_;
    bool specularProfileAtlasOpen_ = false;
    bool specularProfileAtlasMissingReported_ = false;
    Array<RenderTextureRef> specularProfileTextures_;
    bool waterCompositeMissingReported_ = false;
    // SubsurfaceProfile 재합성 PS(32.6.13절 RS9b2b — Deferred와 같이 쿠킹, 없으면 열리지 않는다)와
    // 재합성이 필요한 view에서 없음을 알렸는가(한 번)다.
    SubsurfaceRecombineShaders subsurfaceRecombine_;
    bool subsurfaceRecombineOpen_ = false;
    bool subsurfaceRecombineMissingReported_ = false;
    // 재합성 pass 묶기 실패 수다(32.8.5절 RS9b3c — 원자로 더함, 렌더러마다 Error 한 번).
    uint32 subsurfaceRecombineBindFailures_ = 0;
    // 화면 공간 산란 타일 분류 CS(32.8.3절 RS9b3a — Deferred와 같이 쿠킹)와 없음을 알렸는가(한 번),
    // 묶기 실패 수다.
    SubsurfaceTileShaders subsurfaceTiles_;
    bool subsurfaceTilesOpen_ = false;
    bool subsurfaceTilesMissingReported_ = false;
    // 편집 picking 모음 CS·선택 외곽선 PS(49.4·49.5절 SP-RN2)와 없다고 알렸는가(한 번)다.
    EditorPickShaders editorPick_;
    bool editorPickOpen_ = false;
    bool editorPickMissingReported_ = false;
    // 결과 텍스처가 장치 2D 크기 상한을 넘어 거부한 사각형 요청을 Warning으로 알렸는가다(한 번).
    bool editorPickCapacityReported_ = false;
    SelectionOutlineShaders selectionOutline_;
    bool selectionOutlineOpen_ = false;
    bool selectionOutlineMissingReported_ = false;
    uint32 subsurfaceTileBindFailures_ = 0;
    // 화면 공간 산란 setup·분리형 CS(32.8.4절 RS9b3b — Deferred와 같이 쿠킹)와 없음을 알렸는가(한
    // 번), 묶기 실패 수다.
    SubsurfaceSeparableShaders subsurfaceSeparable_;
    bool subsurfaceSeparableOpen_ = false;
    bool subsurfaceSeparableMissingReported_ = false;
    uint32 subsurfaceSeparableBindFailures_ = 0;
    // 화면 공간 산란 Burley AFIS CS(32.9절 RS9b4 — Deferred와 같이 쿠킹)와 없음을 알렸는가(한 번),
    // 묶기 실패 수다.
    SubsurfaceBurleyShaders subsurfaceBurley_;
    bool subsurfaceBurleyOpen_ = false;
    bool subsurfaceBurleyMissingReported_ = false;
    uint32 subsurfaceBurleyBindFailures_ = 0;
    // 화면 AO CS(30.4절 RS7c1 — Deferred와 같이 쿠킹, 없으면 열리지 않는다)와 없음을 알렸는가(한
    // 번), 무작위 기저 텍스처 CPU 데이터(64×64 RG8 — 시작 때 한 번 만들고 프레임마다 올린다)다.
    AmbientOcclusionShaders ambientOcclusion_;
    bool ambientOcclusionOpen_ = false;
    bool ambientOcclusionMissingReported_ = false;
    // 30.4절 개정 121: pass 묶기 실패 수(그래프 실행이 원자로 더함 — 0이 아니면 AO를 넣지 않는다)와
    // 그 뒤 꺼짐을 알렸는가(한 번)다.
    uint32 ambientOcclusionBindFailures_ = 0;
    // 장면 깊이 형식(30.5절 RS7d0 — PrepareSceneDepth가 고른다)과 후보가 없음을 알렸는가(한
    // 번)다.
    graphics::PixelFormat sceneDepthFormat_ = graphics::PixelFormat::Unknown;
    // 장면 velocity 형식(RendererSceneVelocityFormatOf — 깊이 형식과 함께 정한다)이다.
    graphics::PixelFormat sceneVelocityFormat_ = graphics::PixelFormat::Unknown;
    bool sceneDepthMissingReported_ = false;
    // render.dbuffer 끔으로 Forward+ view의 BeforeBasePass decal을 그리지 않았다고 알렸는가(한 번 —
    // 30.5절 개정 148)다.
    bool dbufferDecalsOffReported_ = false;
    // (장면, decal)마다 마지막으로 알린 건너뛰기 원인이다(바뀔 때만 로그 — 30.5절 RS7d2).
    struct DecalSkipReport {
        RenderSceneId scene;
        RenderDecalId id;
        DecalSkipReason reason = DecalSkipReason::MissingMaterial;
    };
    Array<DecalSkipReport> decalSkipReports_;
    // 원인 목록이 자라지 못해 같은 원인을 다시 알릴 수 있다고 알렸는가(한 번)다.
    bool decalSkipReportsFullReported_ = false;
    bool ambientOcclusionDisabledReported_ = false;
    // 30.4절 RS7c2: AO를 켠 Forward+ view가 prepass 없이 와 AO 없이 그린다고 알렸는가(한 번)다.
    bool ambientOcclusionForwardPrepassReported_ = false;
    Array<uint8> aoRandom_;
    HeightFogShaders heightFog_;
    // 볼륨 안개 CS 셋(40.5b절 VF2 — 옛 쿠킹이면 열리지 않고, 쓰려는 view에서 Error 한 번)이다.
    VolumetricFogShaders volumetricFog_;
    // 광선 축 pass 셰이더다(40.5g절 LS1b).
    LightShaftShaders lightShafts_;
    bool volumetricFogMissingReported_ = false;
    // 반투명 조명 볼륨 CS 둘(52.5절 TLV1 — Deferred를 쿠킹하지 않은 집합이면 열리지 않고, 쓰려는
    // view에서 Error 한 번)과 장치가 볼륨 형식 storage를 못 씀을 알렸는가(한 번)다.
    TranslucencyLightingVolumeShaders translucencyLightingVolume_;
    bool translucencyLightingVolumeMissingReported_ = false;
    bool translucencyLightingVolumeUnsupportedReported_ = false;
    // voxel 구 시각화 VS·PS(52.12절 TLV7a — 옛 쿠킹이면 열리지 않고, 켠 view에서 Error 한 번)다.
    TranslucencyLightingVolumeVisualizeShaders translucencyLightingVolumeVisualize_;
    bool translucencyLightingVolumeVisualizeMissingReported_ = false;
    // 거리장 시각화 셰이더(37.5d절 RD2c — 옛 쿠킹·OpenGL이면 열리지 않는다)와, 켰는데 그리지 못함을
    // 알렸는가(한 번)다.
    DistanceFieldVisualizeShaders distanceFieldVisualize_;
    bool distanceFieldVisualizeReported_ = false;
    // Radia 카드 배치 시각화 셰이더(37.5f절 4.3)다. 알림은 위와 같다.
    RadiaCardPlacementShaders radiaCardPlacement_;
    // surface cache 시각화 셰이더(37.5j절 5)다. 덮는 셰이더는 distanceFieldVisualize_의 것이다.
    RadiaVisualizeShaders radiaVisualize_;
    bool radiaVisualizeReported_ = false;
    // 광선 추적 장면의 시각화 셰이더와, 켰는데 그리지 못함을 알렸는가(한 번)다. 덮는 셰이더는 위와
    // 같다.
    RaySceneVisualizeShaders raySceneVisualize_;
    RayHitGatherShaders rayHitGather_;
    RayDecalShaders rayDecals_;
    bool raySceneVisualizeReported_ = false;
    // Radia의 광선이 맞은 자리를 비추는 셰이더(8.4절)와, 광선이 버퍼에 다 담기지 않음을
    // 알렸는가(한 번)다.
    RadiaHitLightingShaders radiaHitLighting_;
    bool radiaHitRaysOverLimitReported_ = false;
    // 광선 추적 GI의 셰이더(9.3절)와, 구하지 못함을 알렸는가(한 번)다.
    RayTracedGiShaders rayTracedGi_;
    bool rayTracedGiReported_ = false;
    // 경로 추적의 셰이더다(Docs/Design/RayScene 10장).
    PathTracingShaders pathTracing_;
    // 유리가 있는 장면을 처음 경로 추적할 때 채운다. 장치에 매이지 않는다.
    Array<uint32> pathTracingGlassEnergy_;
    // 플러그인이 낸 잡음 제거기(없으면 null)와, 실패를 알렸는가(한 번)다(11.5절).
    UniquePtr<PathTracingDenoiser> pathTracingDenoiser_;
    bool pathTracingDenoiserReported_ = false;
    // 광선 추적 그림자의 셰이더다(Docs/Design/RayScene 7장).
    RayShadowShaders rayShadow_;
    // 화면 probe의 셰이더(37.5m절)와, Radia view를 비추지 못함을 알렸는가(한 번)다.
    RadiaProbeShaders radiaProbes_;
    bool radiaGatherReported_ = false;
    // 추적하는 반사의 셰이더(37.5o절)와, 추적하지 못함을 알렸는가(한 번)다.
    RadiaReflectionShaders radiaReflections_;
    bool radiaReflectionsReported_ = false;
    // 간접광 볼륨의 셰이더(37.5p절)와, 만들지 못함을 알렸는가(한 번)다.
    RadiaTranslucencyShaders radiaTranslucency_;
    bool radiaTranslucencyReported_ = false;
    // debug 출력 CS 둘(52.12절 TLV7b2)과 셰이더 print 셰이더 일곱(TLV7b1)이다. 옛 쿠킹이면 열리지
    // 않고, 쓰려는 view에서 Error 한 번이다.
    TranslucencyLightingVolumeDebugShaders translucencyLightingVolumeDebug_;
    DebugPrintShaders debugPrint_;
    bool translucencyLightingVolumeDebugMissingReported_ = false;
    // illuminance 노출 CS 둘(51.4.6절 PP1f4 — 옛 쿠킹이면 열리지 않고, 쓰려는 view에서 Error 한
    // 번)이다.
    ExposureIlluminanceShaders exposureIlluminance_;
    bool exposureIlluminanceMissingReported_ = false;
    // DOF 셰이더(51.5.9절 PP2d — 옛 쿠킹이면 열리지 않고, 쓰려는 view에서 Error 한 번)다.
    DepthOfFieldShaders depthOfField_;
    bool depthOfFieldMissingReported_ = false;
    // motion blur 셰이더(51.6.7절 PP3c — 옛 쿠킹이면 열리지 않고, 쓰려는 view에서 Error 한 번)다.
    MotionBlurShaders motionBlur_;
    bool motionBlurMissingReported_ = false;
    // 렌즈·필름 셰이더(51.7절 PP4)와, 쓸 수 없어 알린 텍스처(먼지 mask·vignette·grain 자리 순서)다.
    PostLensShaders lens_;
    bool lensMissingReported_ = false;
    static constexpr uint32 LensTextureReportCount = 4;
    TextureReportSet lensTexturesReported_[LensTextureReportCount];
    // convolution bloom 셰이더(51.8.11절 PP5c)와, 쓸 수 없어 알린 커널 텍스처다.
    ConvolutionBloomShaders convolutionBloom_;
    bool convolutionBloomMissingReported_ = false;
    TextureReportSet bloomKernelReported_;
    // ACES 2.0 표(51.8.4절 PP5a)와, 쓸 수 없어 알린 색 보정 LUT 텍스처다.
    AcesTransformTables acesTables_;
    TextureReportSet colorLutsReported_[GradingLutSelection::MaxLuts];
    // 렌즈 왜곡 셰이더(51.7.5절 PP4c)와, 왜곡할 수 없는 view를 이미 알렸는가다.
    LensDistortionShaders lensDistortion_;
    bool lensDistortionMissingReported_ = false;
    bool lensDistortionProblemReported_ = false;
    bool debugPrintMissingReported_ = false;
    // voxel 표지(52.11절 TLV5b2)를 장치가 그릴 수 없다고 알렸는가(한 번)다.
    bool translucencyVolumeMarkUnsupportedReported_ = false;
    // 표지 셰이더 없는 반투명 머티리얼을 알렸는가(한 번 — 52.11절 TLV5b3)다.
    bool translucencyVolumeMarkMaterialReported_ = false;
    // 장치의 상한 때문에 가상 텍스처의 피드백을 적지 못한다고 알렸는가(한 번)다.
    bool virtualTextureFeedbackLimitReported_ = false;
    // 반투명 그림자 깊이 셰이더 없는 반투명 머티리얼을 알렸는가(한 번 — 52.12절 TLV6c2)다.
    bool translucentShadowDepthMaterialReported_ = false;
    // 볼륨 구름 엔진 PS 둘(44.5b절 VC2 — 옛 쿠킹이면 열리지 않고, 쓰려는 view에서 Error 한 번)과
    // MSAA view에서 그리지 않음을 알렸는가(한 번)다.
    VolumetricCloudShaders volumetricCloud_;
    bool volumetricCloudMissingReported_ = false;
    // 실시간 sky light capture가 구름을 추적할 문맥이 없음을 알렸는가(44.5f절 VC6d1 — 한 번)다.
    bool skyCloudCaptureReported_ = false;
    // 마지막으로 알린 볼륨 구름 추적 갈래다(44.5g절 VC8a — 0 없음, 1 PS, 2 CS). 바뀔 때마다 Info
    // 한 번이다.
    uint8 volumetricCloudTracePath_ = 0;
    // Mode 3 holdout 덮개를 PS 추적 갈래가 쓰지 못함을 알렸는가(44.5g절 VC8e2 — 한 번)다.
    bool volumetricCloudHoldoutReported_ = false;
    // local 광원 표본을 PS 추적 갈래가 하지 못함을 알렸는가(44.5h절 VC7b — 한 번)다.
    bool volumetricCloudLocalLightsReported_ = false;
    // 이종 볼륨 합성 PS와 짝 VS 항목(47.5b절 HV2 — 옛 쿠킹이면 열리지 않는다), 합성 PS가
    // 없음·장치가 휘도 타깃을 읽고 쓰지 못함을 알렸는가(각 한 번)다.
    FullscreenPixelShader heterogeneousVolumeCompose_;
    uint32 heterogeneousVolumeVertexEntry_ = NoShaderSetEntry;
    bool heterogeneousVolumeComposeMissingReported_ = false;
    bool heterogeneousVolumeUnsupportedReported_ = false;
    // 이종 볼륨 holdout 합성 PS·업샘플·필터 CS(47.5d절 HV5 — 옛 쿠킹이면 열리지 않는다)와 없음을
    // 알렸는가(각 한 번)다.
    FullscreenPixelShader heterogeneousVolumeHoldoutCompose_;
    HeterogeneousVolumeUpsampleShaders heterogeneousVolumeUpsample_;
    // AVSM 합치기·압축 CS(47.5e절 HV6b — 옛 쿠킹이면 열리지 않는다)와 없음을 알렸는가다.
    HeterogeneousVolumeAvsmShaders heterogeneousVolumeAvsm_;
    bool heterogeneousVolumeAvsmMissingReported_ = false;
    // voxel 격자 엔진 CS(47.5f절 HV7b1 — 옛 쿠킹이면 열리지 않는다)와 없음을 알렸는가, 장치 상한을
    // 넘어 만들지 않은 top 칸 수(바뀔 때 알린다 — 0은 맞음), bottom voxel 수를 줄였다고 알렸는가다.
    HeterogeneousVolumeVoxelGridShaders heterogeneousVolumeVoxelGrid_;
    bool heterogeneousVolumeVoxelGridMissingReported_ = false;
    // 격자 디버그 보기(47.5f절 HV7b2)가 격자 CS 없음을 알렸는가다(한 번).
    bool heterogeneousVolumeVoxelGridDebugMissingReported_ = false;
    // sparse volume texture 엔진 CS·행마다 GPU 자원(slot index)·이 그래프의 내장 검정 3D 텍스처와
    // CS 없음을 알렸는가다(48.8절 8·9).
    SparseVolumeTextureShaders sparseVolumeTextureShaders_;
    Array<UniquePtr<SparseVolumeTextureGpuEntry>> sparseVolumeTextureGpu_;
    GraphTexture sparseVolumeTextureBlack_;
    // 이 그래프의 없음 binding page table·packed 0 상수다(48.10절 4 — PrepareSparseVolumeTextures가
    // 지우고 처음 쓸 때 만든다).
    GraphTexture sparseVolumeTextureBlackUint_;
    GraphConstantBuffer sparseVolumeTextureZeroUniforms_;
    bool sparseVolumeTextureShadersMissingReported_ = false;
    // 볼륨 라이트맵 올리기 CS(30.6.10절 RS7e4)다. 없는 집합이면 볼륨을 받을 때 거부하며 알린다.
    VolumeLightmapShaders volumeLightmapShaders_;
    // 스트리밍을 마지막으로 갱신한 렌더러 프레임 번호와 그 출력이다(48.9절 7).
    uint64 sparseVolumeTextureStreamingFrame_ = 0;
    Array<UniquePtr<SparseVolumeTextureGpuUpdate>> sparseVolumeTextureUpdates_;
    uint64 lastHeterogeneousVolumeVoxelGridTooLarge_ = 0;
    // AVSM list가 장치 typed buffer 상한을 넘어 맵을 건너뛴 것을 Warning으로 알렸는가다(한 번 —
    // 47.5e절).
    bool heterogeneousVolumeAvsmListTooLargeReported_ = false;
    bool heterogeneousVolumeVoxelGridBottomClampReported_ = false;
    bool heterogeneousVolumeHoldoutMissingReported_ = false;
    bool heterogeneousVolumeUpsampleMissingReported_ = false;
    // 이종 볼륨 그림자 맵(47.5e절 HV6a): 32-bit 형식이 안 돼 16-bit로 그림·형식이 전혀 안 돼 그리지
    // 않음을 알렸는가(각 한 번)다.
    bool heterogeneousVolumeShadow32Reported_ = false;
    bool heterogeneousVolumeShadowUnsupportedReported_ = false;
    // preshaded 엔진 CS(47.5f절 HV7a — 처음 쓰는 view가 연다)와 조명 캐시 방식 0이라 직접광 없이
    // 그림을 알렸는가(한 번)다.
    UniquePtr<HeterogeneousVolumePreshadedShaders> heterogeneousVolumePreshaded_;
    bool heterogeneousVolumePreshadingCacheReported_ = false;
    // view 출력 대상(41.6a절 RS14a): (렌더러 프레임 번호, 그래프) 쌍마다 이번에 들인 대상과 그
    // import다. 그래프는 같은 handle의 import를 합치지 않으므로(두 import의 끝 상태 전이가 겹친다)
    // 대상마다 한 번만 들이고 재사용하며, 처음 들인 view가 지운다. 쌍이 바뀌면 비운다.
    struct OutputTargetImport {
        SlotHandle slot;
        GraphTexture texture;
    };
    Array<OutputTargetImport> outputTargetsWritten_;
    uint64 outputTargetsFrame_ = 0;
    // TemporalAA 자리 외부 어댑터(방식 index — Builtin 칸은 비어 있다)와 그 쓸 수 있음, EndFrame이
    // 지운 view 목록(재사용)이다(50.5절 UP1).
    UniquePtr<TemporalUpscalerAdapter> temporalUpscalers_[TemporalUpscalerMethodCount];
    TemporalUpscalerAvailability temporalUpscalerAvailability_;
    Array<TemporalUpscalerViewRetire> temporalUpscalerRetired_;
    // 이번 프레임 AddScenePasses가 export한 편집 picking 결과(요청마다 하나 — 49.4절 SP-RN2a)와 그
    // Renderer 프레임 번호다. PostEditorPickReadbacks가 게시하고 비운다(게시 없이 다음 프레임이
    // 오면 Error 한 번과 함께 버린다).
    struct EditorPickExport {
        RenderHandle handle;
        // 결과의 호스트 요청 번호다(EditorPickRequest::request).
        uint64 request = 0;
    };
    Array<EditorPickExport> editorPickResults_;
    // 이번 프레임 AddScenePasses가 남긴 grass map 결과(요청마다 하나)와 그 프레임 번호다.
    // PostTerrainGrassReadbacks가 게시하고 비운다.
    Array<TerrainGrassExport> terrainGrassResults_;
    uint64 terrainGrassResultsFrame_ = 0;
    // 이번 프레임 AddScenePasses가 남긴 표면 물리 재질 결과와 그 프레임 번호다.
    // PostSurfaceTraceReadbacks가 게시하고 비운다.
    Array<SurfaceTraceExport> surfaceTraceResults_;
    uint64 surfaceTraceResultsFrame_ = 0;
    // 이번 프레임 AddScenePasses가 남긴 render target 그리기 결과와 그 프레임 번호다.
    // PostTargetDrawResults가 게시하고 비운다.
    Array<RenderTargetDrawResult> targetDrawResults_;
    uint64 targetDrawResultsFrame_ = 0;
    RenderTargetDrawOrder targetDrawOrder_;
    // PostEditorPickReadbacks가 게시한 요청 번호다(재사용 — 거부 결과 고르기).
    Array<uint64> editorPickAnswered_;
    uint64 editorPickResultsFrame_ = 0;
    const RenderGraph* outputTargetsGraph_ = nullptr;
    // sky atmosphere LUT·하늘 pass(28.5절 RS5d2)다.
    SkyAtmosphereShaders skyAtmosphere_;
    // sky light capture CS(30.2절 RS7a1)와 PreintegratedGF CPU 데이터(128×32, 형식은 장치 능력으로
    // 고른 RG16Unorm·RG8Unorm — 처음 sky light를 준비할 때 한 번 만들고 프레임마다 그래프로
    // 올린다)다.
    SkyLightShaders skyLight_;
    // 머티리얼 pass 없이 반사 capture를 찍지 못함을 알렸는가(Error 한 번)다.
    bool captureWithoutMaterialsReported_ = false;
    // 장면 색이 없어 sky light 장면 capture를 찍지 못함을 알렸는가(Error 한 번 — project 설정은
    // 렌더러 수명 동안 같으므로 그 뒤로 다시 찍기를 청하지 않는다, 30.3절 RS7b5c2)다.
    bool skySceneCaptureUnrenderable_ = false;
    // Ready가 아님을 알린 지정 sky cube(그 handle에 Warning 한 번 — capture가 성공하면 지운다)와
    // import가 거부한 cube(다른 cube가 올 때까지 sky light 없음 — 30.3절 RS7b5b)다.
    RenderTextureRef skyCubemapReported_;
    RenderTextureRef skyCubemapRejected_;
    // 쓸 수 없다고 알린 노출 미터링 mask다(51.4.2절 PP1b3 — 같은 mask에는 Warning 한 번, 쓸
    // 수 있게 되면 비운다).
    TextureReportSet meterMaskReported_;
    // 반사 capture의 같은 규칙이다(Ready 아님 Warning을 낸 cube, import가 거부한 cube — 거부한
    // cube의 capture는 다시 찍지 않는다, 30.3절 RS7b5c).
    RenderTextureRef captureCubemapReported_;
    RenderTextureRef captureCubemapRejected_;
    Array<uint8> preintegratedGf_;
    graphics::PixelFormat preintegratedGfFormat_ = graphics::PixelFormat::Unknown;
    // rect light GGX LTC 테이블 텍셀(32.14절 RS9e2b — 반정밀 64 × 128, 처음 준비할 때 만든다)이다.
    Array<uint8> ltcTable_;
    // subsurface profile atlas(32.6.10절 RS9b1b2b): 렌더러 전역 CPU 값, 텍스처 형식(처음 준비할 때
    // 장치 능력으로 고른다), 값 반영 실패를 알렸는가(성공하면 지운다)다.
    SubsurfaceProfileAtlasCache subsurfaceAtlas_;
    graphics::PixelFormat subsurfaceAtlasFormat_ = graphics::PixelFormat::Unknown;
    bool subsurfaceAtlasUpdateReported_ = false;
    // 후처리 사슬(29장 — 첫 장면 색 view가 연다)이다.
    PostChainShaders post_;
    // 굴절 적용 pass(28.4절 RS5c)다.
    DistortionShaders distortion_;
    // 거친 굴절의 배경 pass와, 장치가 받지 못함을 알렸는가(53.10절 FU10 — Warning 한 번)다.
    RoughRefractionShaders roughRefraction_;
    bool roughRefractionUnsupportedReported_ = false;
    // 반투명 scene 공급의 장면 색 복사(28.7절 RS5f)다.
    SceneColorCopyShaders sceneColorCopy_;
    // motion vector offset 합치기(54.7절 TS5b)다.
    MotionVectorOffsetShaders motionVectorOffset_;
    // texture view가 없는 장치의 custom stencil 복사(51.9.5절 PP6b)와 셰이더 없음을 알렸는가다.
    CustomStencilCopyShaders customStencilCopy_;
    bool customStencilCopyMissingReported_ = false;
    // 후처리 머티리얼(51.9.6절 PP6c)의 복사 셰이더 없음과, custom stencil 없는 스텐실 시험을
    // 알렸는가다.
    bool postMaterialCopyMissingReported_ = false;
    bool postMaterialStencilReported_ = false;
    // 분리 반투명 합성(28.4.2절 RS5c3)이다.
    TranslucencyComposeShaders translucencyCompose_;
    // 반투명 holdout 초기화·합성(46.7절 HO4)이다.
    TranslucentHoldoutShaders translucentHoldout_;
    // DBuffer decal이 아직 그리지 않은 custom depth를 읽음을 알렸는가(53.7절 FU7 —
    // render.custom_depth.order 1, Warning 한 번)다.
    bool decalCustomDepthReported_ = false;
    // Forward+ view에서 GBuffer scene texture를 읽는 투명 머티리얼을 알렸는가(28.7.1절 RS5f2a —
    // 검정 해독 값, Warning 한 번)다.
    bool forwardGBufferReadsReported_ = false;
    // MSAA view의 물을 아직 그리지 않는다는 Error를 냈는가(32.13절 RS9d3 후속 — 한 번)다.
    bool waterMsaaReported_ = false;
    // Deferred view에서 DBuffer 조회를 쓰는 불투명 머티리얼을 알렸는가(28.7.2절 RS5f2b — Deferred
    // view에는 DBuffer가 없어 (0, 0, 0, 1), Warning 한 번)다.
    bool deferredDBufferLookupReported_ = false;
    // 라이트맵이 있는 물체를 라이트맵 없이 그린 것을 알렸는가(30.6.4절 RS7e1)다.
    bool lightmapUnavailableReported_ = false;
    // 볼륨 라이트맵이 켜진 장면의 물체를 볼륨 없이 그린 것을 알렸는가(30.6.10절 RS7e4c)다.
    bool volumeLightmapUnavailableReported_ = false;
    // 텍스처 자리가 모자란 형식이라 투명이나 지형을 구운 조명 없이 그린 것을 알렸는가(30.7.9절
    // RL18)다.
    bool translucentBakedUnavailableReported_ = false;
    bool terrainBakedUnavailableReported_ = false;
    // 쓰이지 않는 렌더 경로를 고른 view를 알렸는가(경로별 한 번 — 25.4절)다.
    bool renderPathMissingReported_[2] = {};
    // Deferred view인데 장치가 SceneColor를 블렌드하지 못함을 알렸는가(한 번)다.
    bool deferredBlendMissingReported_ = false;
    // MSAA(31.9절 RS8b2): resolve 항목(요청이 2 이상일 때 Open이 연다), 렌더러 표본 수(장면 깊이
    // 형식을 고른 첫 AddScenePasses가 정한다 — msaaDecided_), Deferred view가 1표본임을 알렸는가.
    MsaaResolveShaders msaaResolve_;
    bool msaaResolveOpen_ = false;
    uint32 msaaSamples_ = 1;
    bool msaaDecided_ = false;
    bool msaaDeferredReported_ = false;
    Array<UniquePtr<SceneBuffers>> scenes_;
    Array<PipelineKey> pipelines_;
    Array<MeshState> meshStates_;
    // RenderMaterialId.slot.index로 찾는다(쓴 적 없는 칸은 null — 45.2.11절 TNR1c0).
    Array<UniquePtr<MaterialGpu>> materials_;
    Array<RetiringMaterial> retiringMaterials_;
    uint64 materialBuilds_ = 0;
    uint64 materialValueUpdates_ = 0;
    // Warning을 남긴 실패 sprite 텍스처다(텍스처마다 한 번 — 39.5c절 RS13c).
    Array<RenderTextureRef> simpleSpriteFailedReports_;
    // 실패 로그를 한 번만 내는 마커다(성공하면 다시 낸다).
    bool defaultStreamFailureReported_ = false;
    bool materialAllocationReported_ = false;
    // 공용 기본 stream(21.5절)과 그 정점 수다.
    RenderHandle defaultStream_;
    // 입자 모양마다의 공용 index 버퍼와 만들기 실패 알림이다(53.13절).
    RenderHandle particleIndices_[ParticleShapeCount];
    bool particleIndicesFailureReported_ = false;
    // 지형 공유 기하 GPU 캐시다(45.2.10절 TNR1b3b1 — 장치 수명, Close가 놓는다).
    TerrainGeometryCache terrainGeometry_;
    // 광선 추적 장면의 지형 격자다(Docs/Design/RayScene 4.8절 — 장치 수명, Close가 놓는다).
    TerrainRayGridCache terrainRayGrids_;
    // 마지막 장면 기록의 지형 그리기(진단)다(45.2.10절 TNR1b3b2).
    Array<TerrainDrawRecord> lastFrameTerrainDraws_;
    // 장면 거리장의 GPU 자원이다(37.5b절 3.4).
    DistanceFieldGpu distanceFields_;
    GlobalDistanceFieldGpu globalDistanceFields_;
    // Polyte page 버퍼와 표다(Docs/Design/Polyte 4.1절).
    PolyteGpu polyte_;
    // closure마다의 Radia 표면을 만드는 pass(LayeredSurface 14.2절)다. 해독 PS와 같이 열린다.
    LayeredRadiaSurfaceGpu layeredRadiaSurface_;
    // 표면 저장 시각화(LayeredSurface 13장)와, 그리지 못하는 까닭을 알렸는가다.
    LayeredVisualizeGpu layeredVisualize_;
    bool layeredVisualizeReported_ = false;
    PolyteViewGpu polyteViews_;
    RuntimeVirtualTextureGpu virtualTextures_;
    // 지금 장면의 머티리얼 pass가 읽는 가상 텍스처다.
    RuntimeVirtualTextureBindings virtualTextureBindings_;
    // 그 pass가 피드백을 적는 곳이다.
    RuntimeVirtualTextureFeedback virtualTextureFeedback_;
    // 페이지에서 상한에 걸려 그리지 못한 인스턴스를 알렸는가다.
    bool virtualTextureLimitReported_ = false;
    // 그림자(5.8.2절), 장면 view의 custom depth, 집기, 선택(5.8.3절), Radia 카드(5.8.4절)의 cluster
    // 목록이다.
    PolyteListGpu polyteShadowLists_;
    PolyteListGpu polyteViewLists_;
    PolyteListGpu polyteCardLists_;
    // 가상 그림자의 풀과 그릴 목록이다(Docs/Design/VirtualShadows 8.1절).
    RendererVirtualShadowsGpu virtualShadows_;
    // PolyteListPass마다의, 머티리얼 셰이더를 쓰지 않는 칸의 셰이더다. 카드에는 없다. 정점 셰이더는
    // 픽셀 셰이더가 열렸을 때만 읽는다.
    FullscreenPixelShader polyteListPixels_[PolyteListPassCount][PolyteListColumnCount];
    uint32 polyteListVertices_[PolyteListPassCount][PolyteListColumnCount] = {};
    bool polyteVisualizeReported_ = false;
    bool virtualShadowVisualizeReported_ = false;
    // 메시마다의 BLAS와 view마다의 TLAS다(Docs/Design/RayScene 4장).
    RaySceneGpu rayScenes_;
    // 장면마다의 Radia 표다(37.5f절 4.1).
    RadiaSceneGpu radiaScenes_;
    // 장면마다의 surface cache atlas(37.5g절)와, 카드 캡처 묶음이 목록 상한을 넘었음을 알렸는가다.
    RadiaSurfaceGpu radiaSurfaces_;
    RadiaLightingGpu radiaLighting_;
    // view마다의 world probe다(37.5n절).
    RadiaWorldProbeGpu radiaWorldProbes_;
    // 간접광 볼륨이 읽는, view마다의 다른 world probe다(37.5p절 RDD140).
    RadiaWorldProbeGpu radiaTranslucencyProbes_;
    bool radiaBatchLimitReported_ = false;
    // 카드 배치 시각화가 view마다 다시 채우는 카드 목록이다.
    Array<uint32> radiaPlacementCards_;
    // 내장 팩 noise 텍스처에 이은 handle이다(21.13절 — 수명은 팩 주인, retire는 아무것도 하지 않는
    // sink로 간다).
    SystemTextureHandles systemTextures_;
    uint32 defaultStreamVertices_ = 0;
    HzbPipeline hzb_;
    // light grid CS 파이프라인(첫 AddScenePasses가 만든다 — 24.4절 RS1c2)이다.
    LightGridPipelines lightGrid_;
    // 인스턴스 occlusion culling·간추리기·간접 인자 파이프라인(27.6절 RS4b)이다.
    InstanceCullingPipelines instanceCulling_;
};

} // namespace rocks::render

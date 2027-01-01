#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <MaterialSchema/MaterialContextValue.h>
#include <MaterialSchema/MaterialShaderTraitsFixed.h>
#include <RenderBase/SharedConstantSlotTable.h>
#include <ShaderCore/ShaderFormatFacts.h>
#include <ShaderCore/ShaderType.h>

// 렌더러 셰이더 타입이다(Docs/Design/Renderer 21.3–21.5절, RS0a1). 머티리얼 pass 타입 여섯은
// ShaderTypeMaterialShader라 머티리얼 쿠킹이 머티리얼마다 곱한다. 엔진 타입(위치 전용
// depth·velocity)은 엔진 라이브러리에 들어간다. 모듈 수명 객체가 호스트 등록부(ShaderTypeRegistry
// 서비스)에 넣고, 등록부를 직접 만드는 호스트(시험)는
// RendererShaderTypes()·RendererVertexInputTypes()를 등록한다.
//
// 공개 헤더에는 이름·해시 상수와 거르기 판정만 둔다(desc는 cpp — 셰이더 시스템 SSD2).
//
// 사용 예(렌더러가 머티리얼 하나의 지원 여부를 본다):
//   const bool supported = render::RendererSupportsMaterial(traits, facts);
//   if (!supported) { /* 머티리얼 단위로 엔진 기본 머티리얼을 쓴다 — 21.4절 */ }
namespace rocks::render {

class ShaderSet;

// 머티리얼 pass 타입(21.3절 테이블)이다. base pass는 렌더 경로마다 하나다(25.2절 — 타입 desc의
// renderPaths: ForwardOpaque*는 ForwardPlus, GBuffer*는 Deferred가 쿠킹 렌더 경로 집합에 있을 때만
// 컴파일한다). depth pass는 두 경로가 같이 쓴다.
ROCKS_SHADER_TYPE_NAME(DepthPassVertexType, "DepthPassVertex");
ROCKS_SHADER_TYPE_NAME(DepthPassPixelType, "DepthPassPixel");
ROCKS_SHADER_TYPE_NAME(ForwardOpaqueVertexType, "ForwardOpaqueVertex");
ROCKS_SHADER_TYPE_NAME(ForwardOpaquePixelType, "ForwardOpaquePixel");
// Deferred GBuffer base pass다(25.3절 RS2a, 원문 /Engine/Private/BasePass/GBufferPass.rsf). PS
// 출력은 SV_Target0 SceneColor(emissive)·1–3 GBuffer A·B·C(Renderer/GBufferEncoding.h 배치)다.
ROCKS_SHADER_TYPE_NAME(GBufferVertexType, "GBufferVertex");
ROCKS_SHADER_TYPE_NAME(GBufferPixelType, "GBufferPixel");
// 다층 표면 base pass다(LayeredSurface 8.6절, 원문
// /Engine/Private/BasePass/LayeredGBufferPass.rsf). 렌더 경로 DeferredLayered에서 GBuffer base
// pass를 대신한다. PS 출력은 SV_Target0 SceneColor, 1–3 화소 데이터 단어 0–2, 4 최상층 데이터다.
// 넷째 단어부터와 산란 데이터는 저장 이미지 LayeredStorage에 쓴다(그런 머티리얼만 선언한다).
ROCKS_SHADER_TYPE_NAME(LayeredGBufferVertexType, "LayeredGBufferVertex");
ROCKS_SHADER_TYPE_NAME(LayeredGBufferPixelType, "LayeredGBufferPixel");
// base pass 정적 조명 정책(Renderer 30.6.4절 RS7e1 — UE ELightMapPolicyType의 몫)이다.
// ForwardOpaque*·GBuffer*·Translucent*·TranslucentVolume*·SingleLayerWater* 타입의 퍼뮤테이션
// 번호(차원 STATIC_LIGHTING_POLICY 하나)이고, 셰이더 값은 Shared/StaticLightingPolicy.h다. None
// 밖의 조건은 StaticLightingPolicyNeeded다.
enum class StaticLightingPolicy : uint8 {
    // 구운 조명이 없다.
    None = 0,
    // 인스턴스의 라이트맵 atlas를 읽는다. StaticMesh 정점 입력과 GBuffer pass의 Polyte만이다.
    Lightmap = 1,
    // 장면의 볼륨 라이트맵을 읽는다(30.6.10절 RS7e4c). 모든 메시 정점 입력과 지형이다.
    Volume = 2
};

inline constexpr uint32 StaticLightingPolicyCount = 3;

// 가상 텍스처의 피드백을 적을 수 있는 픽셀 셰이더의
// 퍼뮤테이션이다(Docs/Design/VirtualTexture 7.8절, 차원 VIRTUAL_TEXTURE_FEEDBACK). 적는 쪽은
// VirtualTextureFeedbackPassNeeded인 머티리얼에만 있다. 정적 조명 정책(StaticLightingPolicy)이 있는
// 타입은 정책이 앞 차원이고 StaticLightingFeedbackPermutation을 쓴다.
//
// 사용 예:
//   const bool writes = VirtualTextureFeedbackPassNeeded(traits, facts) && device pixelStores;
//   set.FindMaterialEntry(bundleId, ForwardOpaquePixelType.hash, vertexInput,
//                         StaticLightingFeedbackPermutation(StaticLightingPolicy::None, writes));
constexpr uint32 VirtualTextureFeedbackPermutation(bool writesFeedback) noexcept {
    return writesFeedback ? 1u : 0u;
}

constexpr uint32 StaticLightingFeedbackPermutation(StaticLightingPolicy policy,
                                                   bool writesFeedback) noexcept {
    return static_cast<uint32>(policy) +
           StaticLightingPolicyCount * VirtualTextureFeedbackPermutation(writesFeedback);
}

// Deferred 조명 pass PS다(25.4절 RS2b, 원문 /Engine/Private/Deferred/DeferredLighting.rsf — 엔진
// 타입, 렌더 경로 Deferred일 때만). VS는 엔진 FullscreenTriangleVertex, 파라미터는
// View·DeferredLighting, 출력은 SceneColor 가산이다.
ROCKS_SHADER_TYPE_NAME(DeferredLightingPixelType, "DeferredLightingPixel");
// DefaultLit 전용 Deferred 조명 PS(43.5b절 BW2 — 같은 원문의 셋째 진입점, view의 base pass 모델이
// DefaultLit·Unlit뿐일 때): 파라미터·퍼뮤테이션은 DeferredLightingPixel과 같다.
ROCKS_SHADER_TYPE_NAME(DeferredDefaultLitPixelType, "DeferredDefaultLitPixel");
// Deferred 반사 합성 PS(34.2절 RS10a — 같은 원문의 둘째 진입점, UE ReflectionEnvironmentAndSky):
// sky light·반사 capture(RS10b부터 SSR)를 조명 pass 뒤 장면 색에 가산한다. 파라미터·퍼뮤테이션은
// DeferredLightingPixel과 같다.
ROCKS_SHADER_TYPE_NAME(ReflectionEnvironmentPixelType, "ReflectionEnvironmentPixel");
// Toon 픽셀만 조명하는 Deferred 직접광·반사 합성 PS 둘(Docs/Design/ToonShading 6.5절, 원문
// /Engine/Private/Deferred/DeferredToonLighting.rsf)이다. 파라미터는 DeferredLightingPixel과 같고
// profile atlas를 더 읽는다. 퍼뮤테이션은 DeferredLightingPixel의 것 뒤에 하나씩 더 있다
// (DeferredToonUnifiedDiffuse, ReflectionEnvironmentToonQuantization).
ROCKS_SHADER_TYPE_NAME(DeferredToonLightingPixelType, "DeferredToonLightingPixel");
ROCKS_SHADER_TYPE_NAME(ReflectionEnvironmentToonPixelType, "ReflectionEnvironmentToonPixel");
// screen-space 반사 PS(34.2절 RS10b, 원문 /Engine/Private/Deferred/ScreenSpaceReflections.rsf —
// 엔진 타입, Deferred 경로만, 퍼뮤테이션 SSR_QUALITY 1–4 = UE ESSRQuality Low–Epic): 파라미터 View·
// ScreenSpaceReflections 상수·자원, 출력 RGBA16Float(blend 없음). VS는 FullscreenTriangleVertex다.
ROCKS_SHADER_TYPE_NAME(ScreenSpaceReflectionsPixelType, "ScreenSpaceReflectionsPixel");
// SSR 시간 필터 PS(34.2절 RS10c, 원문 /Engine/Private/Deferred/ScreenSpaceReflectionsTemporal.rsf —
// 엔진 타입, Deferred 경로만, 퍼뮤테이션 없음): 파라미터 ScreenSpaceReflectionsTemporal 상수·자원,
// 출력 RGBA16Float(blend 없음). VS는 FullscreenTriangleVertex다.
ROCKS_SHADER_TYPE_NAME(ScreenSpaceReflectionsTemporalPixelType,
                       "ScreenSpaceReflectionsTemporalPixel");
// VoxelConeTracing voxel화 CS 둘(36.2절 VC2b, 원문 /Engine/Private/VoxelConeTracing/Voxelize.rsf —
// 엔진 타입, 퍼뮤테이션 없음, 모든 형식): brick 지우기와 삼각형 opacity voxel화다. 파라미터
// VoxelizePass 루트 상수·자원.
ROCKS_SHADER_TYPE_NAME(VoxelClearBrickComputeType, "VoxelClearBrickCompute");
ROCKS_SHADER_TYPE_NAME(VoxelizeOpacityComputeType, "VoxelizeOpacityCompute");
// 지형 voxel화 CS(45.2.12절 TNR1d3c, 소스 /Engine/Private/VoxelConeTracing/VoxelizeTerrain.rsf —
// 엔진 타입, 퍼뮤테이션 없음, 모든 형식)다. 파라미터 VoxelizeTerrainPass 루트 상수·자원, group 8×8
// (스레드마다 LOD 칸 하나)이다.
ROCKS_SHADER_TYPE_NAME(VoxelizeTerrainOpacityComputeType, "VoxelizeTerrainOpacityCompute");
// VoxelConeTracing voxel AO CS(36.4a절 VC3b, 원문
// /Engine/Private/VoxelConeTracing/VoxelAmbientOcclusion.rsf — 엔진 타입, 퍼뮤테이션 없음, 모든
// 형식): 픽셀마다 cone 여섯을 추적해 화면 AO를 쓴다. 파라미터 View·VoxelAmbientOcclusionPass·
// VoxelAmbientOcclusionResources, group 8×8.
ROCKS_SHADER_TYPE_NAME(VoxelAmbientOcclusionComputeType, "VoxelAmbientOcclusionCompute");
// 반 해상도 추적 결과를 깊이·법선을 보아 화면 크기로 키우는 CS(36.7.6절 VC8d — 같은
// 원문·파라미터)다.
ROCKS_SHADER_TYPE_NAME(VoxelAmbientOcclusionUpsampleComputeType,
                       "VoxelAmbientOcclusionUpsampleCompute");
// VoxelConeTracing 재질 voxel화(36.4b절 VC4a, 원문
// /Engine/Private/VoxelConeTracing/VoxelizeMaterial.rsf): 머티리얼 타입 VS·PS(불투명·마스크 Surface
// 머티리얼과 엔진 기본 머티리얼 — 파라미터 메시 pass 넷 + VoxelMaterial, 묶음 필수 pass 아님)와
// 엔진 모으기 CS(VoxelGatherMaterial.rsf — group 4³)다.
ROCKS_SHADER_TYPE_NAME(VoxelMaterialVertexType, "VoxelMaterialVertex");
ROCKS_SHADER_TYPE_NAME(VoxelMaterialPixelType, "VoxelMaterialPixel");
ROCKS_SHADER_TYPE_NAME(VoxelGatherMaterialComputeType, "VoxelGatherMaterialCompute");
// VoxelConeTracing 직접광 주입 CS(36.4b절 VC4b, 원문
// /Engine/Private/VoxelConeTracing/VoxelInjectLight.rsf — 엔진 타입, 모든 형식, group 4³)다.
ROCKS_SHADER_TYPE_NAME(VoxelInjectLightComputeType, "VoxelInjectLightCompute");
// VoxelConeTracing bounce 전파 CS(36.4c절 VC5 — 같은 원문·파라미터)다.
ROCKS_SHADER_TYPE_NAME(VoxelBounceComputeType, "VoxelBounceCompute");
// VoxelConeTracing 6방향 축소 CS(36.6d절 BW5d, 원문
// /Engine/Private/VoxelConeTracing/VoxelReduceDirectional.rsf — 엔진 타입, 모든 형식, group 4³)다.
ROCKS_SHADER_TYPE_NAME(VoxelReduceDirectionalComputeType, "VoxelReduceDirectionalCompute");
// 물 반사 합성 PS(32.13절 RS9d3c, 원문 /Engine/Private/Deferred/SingleLayerWaterComposite.rsf —
// Deferred 경로만, 파라미터 View·SingleLayerWaterComposite·SkyLight)다.
ROCKS_SHADER_TYPE_NAME(SingleLayerWaterCompositePixelType, "SingleLayerWaterCompositePixel");
// rect light source texture atlas 채우기·필터 PS(32.14.5절 RS9e2c, 원문
// /Engine/Private/Lighting/RectLightAtlas.rsf — 두 경로, 파라미터 RectLightAtlas 상수·자원)다. VS는
// 엔진 FullscreenTriangleVertex이고 viewport·scissor가 슬롯 사각형이다.
ROCKS_SHADER_TYPE_NAME(RectLightAtlasFillPixelType, "RectLightAtlasFillPixel");
ROCKS_SHADER_TYPE_NAME(RectLightAtlasFilterPixelType, "RectLightAtlasFilterPixel");
// 광원 profile atlas 채우기 PS(32.14.6절 RS9e3, 원문 /Engine/Private/Lighting/LightProfileAtlas.rsf
// — 두 경로, 파라미터 LightProfileAtlas 상수·자원)다. VS는 엔진 FullscreenTriangleVertex이고 대상은
// atlas slice 하나 전체다.
ROCKS_SHADER_TYPE_NAME(LightProfileAtlasFillPixelType, "LightProfileAtlasFillPixel");
// toon profile atlas 채우기 PS(Docs/Design/ToonShading 5절, 원문
// /Engine/Private/Lighting/ToonProfileAtlas.rsf — 두 경로)다. VS는 엔진
// FullscreenTriangleVertex이고 대상은 atlas slice 하나 전체다.
ROCKS_SHADER_TYPE_NAME(ToonProfileAtlasFillPixelType, "ToonProfileAtlasFillPixel");
// specular profile atlas 채우기 PS(Docs/Design/LayeredSurface 12.3절, 원문
// /Engine/Private/Lighting/SpecularProfileAtlas.rsf — 두 경로)다. VS는 엔진
// FullscreenTriangleVertex이고 대상은 atlas slice 하나 전체다.
ROCKS_SHADER_TYPE_NAME(SpecularProfileAtlasFillPixelType, "SpecularProfileAtlasFillPixel");
// DeferredLightingPixel의 퍼뮤테이션 id 비트다(Bool 차원 CLEAR_COAT_BOTTOM_NORMAL — 32.4절 RS9a2,
// IRIS_NORMAL — 32.10.4절 RS9b5b, 선언 순 혼합 기수): 0은 둘 다 끔, 비트를 OR한다.
inline constexpr uint32 DeferredLightingClearCoatBottomNormal = 1;
inline constexpr uint32 DeferredLightingIrisNormal = 2;
// DeferredToonLightingPixel의 TOON_UNIFIED_DIFFUSE 비트다(ToonShading 6.2절).
inline constexpr uint32 DeferredToonUnifiedDiffuse = 4;
// ReflectionEnvironmentToonPixel의 TOON_REFLECTION_QUANTIZATION 비트다(ToonShading 6.3절).
inline constexpr uint32 ReflectionEnvironmentToonQuantization = 4;
// SubsurfaceProfile 재합성 PS다(32.6.13절 RS9b2b, 원문
// /Engine/Private/Deferred/SubsurfaceRecombine.rsf — 엔진 타입, 렌더 경로 Deferred일 때만,
// 퍼뮤테이션 없음). VS는 엔진 FullscreenTriangleVertex, 파라미터는 SubsurfaceRecombine, 출력은 새
// SceneColor(blend 없음)다.
ROCKS_SHADER_TYPE_NAME(SubsurfaceRecombinePixelType, "SubsurfaceRecombinePixel");
// 화면 공간 산란 타일 분류 CS 둘이다(32.8.3절 RS9b3a, 원문
// /Engine/Private/Deferred/SubsurfaceTileMark.rsf· SubsurfaceTileList.rsf — 엔진 타입, 렌더 경로
// Deferred일 때만, 퍼뮤테이션 없음). 상수는 SubsurfaceTileConstants, 자원은
// SubsurfaceTileParameters다. mark는 타일당 한 그룹(8×8 — 쓰기 tileFlags), list는 한 그룹(256 —
// 쓰기 tileLists·tileCounts·tileDispatch)이다.
ROCKS_SHADER_TYPE_NAME(SubsurfaceTileMarkComputeType, "SubsurfaceTileMarkCompute");
ROCKS_SHADER_TYPE_NAME(SubsurfaceTileListComputeType, "SubsurfaceTileListCompute");
// 화면 공간 산란 setup·분리형 CS 둘이다(32.8.4절 RS9b3b, 원문
// /Engine/Private/Deferred/SubsurfaceSeparable.rsf — 엔진 타입, 렌더 경로 Deferred일 때만,
// 퍼뮤테이션 없음). 상수는 SubsurfaceSeparableConstants, 자원은 SubsurfaceSeparableParameters다. 둘
// 다 타일당 한 그룹(64 — 1차원)이고 타일 목록의 간접 dispatch로 돈다(쓰기 subsurfaceTarget).
ROCKS_SHADER_TYPE_NAME(SubsurfaceSetupComputeType, "SubsurfaceSetupCompute");
ROCKS_SHADER_TYPE_NAME(SubsurfaceSeparableComputeType, "SubsurfaceSeparableCompute");
// 화면 공간 산란 Burley AFIS 갈래 CS 여섯이다(32.9절 RS9b4 — 엔진 타입, 렌더 경로 Deferred일 때만,
// 퍼뮤테이션 없음). 종류 목록(SubsurfaceTileList.rsf — 상수·자원은 타일 분류와 같다, 한 그룹 256),
// Burley setup(SubsurfaceSeparable.rsf — 상수·자원은 setup·분리형과 같다, 타일당 64), cache
// 지우기·mip· PassOne·PassTwo(SubsurfaceBurley.rsf — 상수 SubsurfaceBurleyConstants, 자원
// SubsurfaceBurleyPassParameters, 64 스레드 1차원)다.
ROCKS_SHADER_TYPE_NAME(SubsurfaceTileTypeListComputeType, "SubsurfaceTileTypeListCompute");
ROCKS_SHADER_TYPE_NAME(SubsurfaceBurleySetupComputeType, "SubsurfaceBurleySetupCompute");
ROCKS_SHADER_TYPE_NAME(SubsurfaceBurleyProfileIdClearComputeType,
                       "SubsurfaceBurleyProfileIdClearCompute");
ROCKS_SHADER_TYPE_NAME(SubsurfaceBurleyMipComputeType, "SubsurfaceBurleyMipCompute");
ROCKS_SHADER_TYPE_NAME(SubsurfaceBurleySampleComputeType, "SubsurfaceBurleySampleCompute");
ROCKS_SHADER_TYPE_NAME(SubsurfaceBurleyVarianceComputeType, "SubsurfaceBurleyVarianceCompute");
// 화면 AO CS 둘이다(30.4절 RS7c1, 원문 /Engine/Private/AmbientOcclusion/ — 엔진 타입, 렌더 경로
// Deferred일 때만, 퍼뮤테이션 없음). setup(AmbientOcclusionSetupConstants, 쓰기 slot 0
// setupTarget RGBA16Float)과 step·final(AmbientOcclusionPassConstants, 쓰기 slot 0 aoTarget
// RGBA8Unorm)이고 자원은 AmbientOcclusionParameters, group은 8×8이다.
ROCKS_SHADER_TYPE_NAME(AmbientOcclusionSetupComputeType, "AmbientOcclusionSetupCompute");
ROCKS_SHADER_TYPE_NAME(AmbientOcclusionComputeType, "AmbientOcclusionCompute");
inline constexpr char AmbientOcclusionSetupTargetName[] = "setupTarget";
inline constexpr char AmbientOcclusionTargetName[] = "aoTarget";
inline constexpr uint32 AmbientOcclusionGroupSide = 8;
// Deferred GTAO CS 넷이다(30.4절 RS7c3, 원문
// /Engine/Private/AmbientOcclusion/GroundTruthOcclusion.rsf, 시간 필터는
// GroundTruthOcclusionTemporal.rsf — 엔진 타입, 렌더 경로 Deferred일 때만, 퍼뮤테이션 없음).
// Combined·공간 필터·upsample은 GroundTruthOcclusionConstants, 시간 필터(RS7c3b)는
// GtaoTemporalConstants와 AmbientOcclusionParameters(쓰기 slot 0 aoTarget RGBA8Unorm)를 쓴다.
// group은 Combined·시간 필터·upsample 8×8, 공간 필터 16×8이다.
ROCKS_SHADER_TYPE_NAME(GtaoCombinedComputeType, "GtaoCombinedCompute");
ROCKS_SHADER_TYPE_NAME(GtaoSpatialFilterComputeType, "GtaoSpatialFilterCompute");
ROCKS_SHADER_TYPE_NAME(GtaoTemporalFilterComputeType, "GtaoTemporalFilterCompute");
ROCKS_SHADER_TYPE_NAME(GtaoUpsampleComputeType, "GtaoUpsampleCompute");
inline constexpr uint32 GtaoGroupSide = 8;
inline constexpr uint32 GtaoFilterGroupWidth = 16;
inline constexpr uint32 GtaoFilterGroupHeight = 8;
// height fog pass PS다(28.2절 RS5a, 원문 /Engine/Private/Fog/HeightFogPass.rsf — 엔진 타입, 두 렌더
// 경로). VS는 엔진 FullscreenTriangleVertex, 파라미터는 View·Fog·HeightFog, 출력은 SceneColor
// (One·SrcAlpha 블렌드)다.
ROCKS_SHADER_TYPE_NAME(HeightFogPixelType, "HeightFogPixel");
// 광선 축 PS 다섯이다(Renderer 40.5g절 LS1b, 원문 /Engine/Private/Lighting/LightShaft.rsf — 엔진
// 타입, 두 렌더 경로). VS는 엔진 FullscreenTriangleVertex, 파라미터는 View·LightShaft(draw
// 상수)·LightShaftPass다. 다운샘플 둘·흐림·가림 마무리는 RGBA16Float 다운샘플 텍스처에 쓰고, 적용은
// 장면 색에 더한다(One·One).
ROCKS_SHADER_TYPE_NAME(LightShaftDownsampleOcclusionPixelType,
                       "LightShaftDownsampleOcclusionPixel");
ROCKS_SHADER_TYPE_NAME(LightShaftDownsampleBloomPixelType, "LightShaftDownsampleBloomPixel");
ROCKS_SHADER_TYPE_NAME(LightShaftPrefilterPixelType, "LightShaftPrefilterPixel");
ROCKS_SHADER_TYPE_NAME(LightShaftBlurPixelType, "LightShaftBlurPixel");
ROCKS_SHADER_TYPE_NAME(LightShaftFinishOcclusionPixelType, "LightShaftFinishOcclusionPixel");
ROCKS_SHADER_TYPE_NAME(LightShaftApplyPixelType, "LightShaftApplyPixel");
// 표본별 판(31.9절 RS8b1 — MSAA Forward+ view): 하늘·안개·굴절 적용 PS가 같은 원문의 진입점
// …MsaaPixel(SV_SampleIndex)이고 퍼뮤테이션 MSAA_SAMPLE_COUNT {4, 2}(RenderBase
// MsaaSampleCountPermutation 번호), 요구 기능 sampleRateShading이다. 파라미터는 …MsaaParameters다.
ROCKS_SHADER_TYPE_NAME(HeightFogMsaaPixelType, "HeightFogMsaaPixel");
ROCKS_SHADER_TYPE_NAME(SkyAtmosphereMsaaPixelType, "SkyAtmosphereMsaaPixel");
ROCKS_SHADER_TYPE_NAME(DistortionApplyMsaaPixelType, "DistortionApplyMsaaPixel");
// 그림자 depth(26.6절 RS3b): 머티리얼 pass 타입(WPO·마스크 caster와 엔진 기본 머티리얼)과 엔진 메시
// pass 타입(위치 전용 caster — VS·PS 모두 정점 입력 축)이다. 파라미터는 메시 pass 넷 +
// ShadowDepth다.
ROCKS_SHADER_TYPE_NAME(ShadowDepthVertexType, "ShadowDepthVertex");
// 투명 pass(28.3절 RS5b, 원문 /Engine/Private/BasePass/TranslucentPass.rsf): 투명 블렌드
// 머티리얼만의 머티리얼 pass 타입(두 렌더 경로)이다. 파라미터는 메시 pass 넷 + Fog다.
ROCKS_SHADER_TYPE_NAME(TranslucentVertexType, "TranslucentVertex");
ROCKS_SHADER_TYPE_NAME(TranslucentPixelType, "TranslucentPixel");
// 볼륨 조명 투명 pass(Renderer 52.12절 TLV6a, 원문
// /Engine/Private/BasePass/TranslucentVolumePass.rsf — 엔트리는 투명 pass와 같은
// TranslucentVertex·TranslucentPixel): 투명 블렌드 lit 머티리얼 중 조명 방식이 Volumetric
// NonDirectional·Directional·Surface TranslucencyVolume인 것만의 머티리얼 pass 타입(Deferred
// 경로만, 묶음 필수 pass)이다. 파라미터는 투명 pass 여덟 + TranslucencyLightingVolume 상수이고 메시
// pass 파라미터 translucencyLightingVolume(볼륨 넷)을 읽는다.
ROCKS_SHADER_TYPE_NAME(TranslucentVolumeVertexType, "TranslucentVolumeVertex");
ROCKS_SHADER_TYPE_NAME(TranslucentVolumePixelType, "TranslucentVolumePixel");
// 물 pass(32.13절 RS9d3a, 원문 /Engine/Private/BasePass/SingleLayerWaterPass.rsf): SingleLayerWater
// 머티리얼만의 머티리얼 pass 타입이다. VS는 두 경로, Forward PS는 Forward+(장면 색 — 반사 포함),
// GBuffer PS는 Deferred(장면 색 + GBuffer A·B·C)다. 파라미터는 메시 pass 넷 + SkyLight다(물 없는
// 장면은 scene 공급 칸 — 장면 색 복사본·장면 깊이).
ROCKS_SHADER_TYPE_NAME(SingleLayerWaterVertexType, "SingleLayerWaterVertex");
ROCKS_SHADER_TYPE_NAME(SingleLayerWaterForwardPixelType, "SingleLayerWaterForwardPixel");
ROCKS_SHADER_TYPE_NAME(SingleLayerWaterGBufferPixelType, "SingleLayerWaterGBufferPixel");
// 굴절 누적 pass(28.4절 RS5c, 원문 /Engine/Private/BasePass/DistortionPass.rsf): 굴절 머티리얼만의
// 머티리얼 pass 타입(두 렌더 경로)이다. 파라미터는 메시 pass 넷이다.
ROCKS_SHADER_TYPE_NAME(DistortionVertexType, "DistortionVertex");
ROCKS_SHADER_TYPE_NAME(DistortionPixelType, "DistortionPixel");
// 굴절 적용 PS(28.4절, 원문 /Engine/Private/Distortion/DistortionApply.rsf — 엔진 타입, View ·
// DistortionApply)다.
ROCKS_SHADER_TYPE_NAME(DistortionApplyPixelType, "DistortionApplyPixel");
// 굴절 적용 합성판 PS(28.4.1절 RS5c2, 원문 /Engine/Private/Distortion/DistortionApplyComposite.rsf
// — 엔진 타입, View · DistortionApplyComposite, 1표본만)다.
ROCKS_SHADER_TYPE_NAME(DistortionApplyCompositePixelType, "DistortionApplyCompositePixel");
// 장면 색 복사 PS(28.7절 RS5f, 원문 /Engine/Private/Translucency/SceneColorCopy.rsf — 엔진 타입,
// 두 렌더 경로)다. VS는 엔진 FullscreenTriangleVertex, 파라미터는 SceneColorCopy, 출력은 부호화
// RGBA8 복사본이다. MSAA 판 SceneColorCopyMsaaPixel은 퍼뮤테이션 MSAA_SAMPLE_COUNT {4, 2}(표본별
// resolve — 픽셀 빈도라 요구 기능 없음), Forward+만, 파라미터 SceneColorCopyMsaa다.
ROCKS_SHADER_TYPE_NAME(SceneColorCopyPixelType, "SceneColorCopyPixel");
ROCKS_SHADER_TYPE_NAME(SceneColorCopyMsaaPixelType, "SceneColorCopyMsaaPixel");
// motion vector offset을 velocity에 합치는 PS(54.7절 TS5b, 원문
// /Engine/Private/BasePass/MotionVectorOffset.rsf — 엔진 타입, 두 렌더 경로)다. VS는
// FullscreenTriangleVertex, 상수는 MotionVectorOffsetConstants다.
ROCKS_SHADER_TYPE_NAME(MotionVectorOffsetPixelType, "MotionVectorOffsetPixel");
inline constexpr char MotionOffsetDepthName[] = "MotionOffsetDepthTexture";
inline constexpr char MotionOffsetVelocityName[] = "MotionOffsetVelocityTexture";
inline constexpr char MotionOffsetName[] = "MotionOffsetTexture";
// custom stencil 복사 PS(51.9.5절 PP6b, 원문 /Engine/Private/Utility/CustomStencilCopy.rsf — 엔진
// 타입)다. texture view가 없는 GLES 장치만 쓴다. VS는 FullscreenTriangleVertex, 파라미터는
// CustomStencilCopy, 출력은 RG8Uint다.
ROCKS_SHADER_TYPE_NAME(CustomStencilCopyPixelType, "CustomStencilCopyPixel");
// deferred decal(30.5절 개정 136, 원문 /Engine/Private/Decal/): VS는 엔진 타입(정점 입력 없음 —
// unit cube, Decal 상수), PS 넷은 DeferredDecal 영역 전용 머티리얼 타입(정점 입력 축 없음,
// ShaderTypeDomainSpecific)이다. 파라미터는 메시 pass 넷 + Decal이다. PS는 경로·stage마다 하나다:
// DeferredDecalPixel(Deferred BeforeLighting), DBufferDecalPixel(Forward+ BeforeBasePass),
// DeferredDecalEmissivePixel(Forward+ Emissive), DeferredDecalAmbientOcclusionPixel(Deferred AO).
ROCKS_SHADER_TYPE_NAME(DeferredDecalVertexType, "DeferredDecalVertex");
ROCKS_SHADER_TYPE_NAME(DeferredDecalPixelType, "DeferredDecalPixel");
ROCKS_SHADER_TYPE_NAME(DBufferDecalPixelType, "DBufferDecalPixel");
ROCKS_SHADER_TYPE_NAME(DeferredDecalEmissivePixelType, "DeferredDecalEmissivePixel");
ROCKS_SHADER_TYPE_NAME(DeferredDecalAmbientOcclusionPixelType,
                       "DeferredDecalAmbientOcclusionPixel");
// 광원 함수 atlas slot PS(32.14.7절 RS9e4, 원문
// /Engine/Private/Lighting/LightFunctionAtlasRender.rsf): LightFunction 영역 전용 머티리얼
// 타입(정점 입력 축 없음, ShaderTypeDomainSpecific, 경로 무관)이다. VS는 FullscreenTriangleVertex,
// 파라미터는 메시 pass 넷이다.
ROCKS_SHADER_TYPE_NAME(LightFunctionAtlasPixelType, "LightFunctionAtlasPixel");
// 후처리 머티리얼 PS(Renderer 51.9.6절 PP6c — PostProcess 영역 전용 머티리얼 타입, 정점 입력 축
// 없음)와 섞거나 스텐실로 버리는 pass 앞에 입력을 옮기는 엔진 PS다. VS는
// FullscreenTriangleVertex다.
ROCKS_SHADER_TYPE_NAME(PostMaterialPixelType, "PostMaterialPixel");
ROCKS_SHADER_TYPE_NAME(PostMaterialCopyPixelType, "PostMaterialCopyPixel");
// 볼륨 머티리얼 voxel화(40.5i절 VF5, 원문 /Engine/Private/Fog/VolumetricFogVoxelize*.rsf): 엔진
// VS(정점 입력 축 없음 — instance마다 slice 사각형)와 Volume 영역 전용 머티리얼
// PS(ShaderTypeDomainSpecific, 경로 무관)다. 파라미터는 메시 pass 넷과 Fog(격자)다. 출력은 atlas
// 둘(RGBA16Float — (산란, 소멸)·발광, One·One)이다.
ROCKS_SHADER_TYPE_NAME(VolumetricFogVoxelizeVertexType, "VolumetricFogVoxelizeVertex");
ROCKS_SHADER_TYPE_NAME(VolumetricFogVoxelizePixelType, "VolumetricFogVoxelizePixel");
// 입자 sprite의 볼륨 머티리얼 voxel화(53.13d절 FU13d, 원문
// /Engine/Private/Fog/VolumetricFogVoxelizeSprite.rsf): Volume 영역 전용 머티리얼 VS·PS이고 정점
// 입력 PlumeSprite만 컴파일한다. 파라미터와 출력은 위 PS와 같다.
ROCKS_SHADER_TYPE_NAME(VolumetricFogVoxelizeSpriteVertexType, "VolumetricFogVoxelizeSpriteVertex");
ROCKS_SHADER_TYPE_NAME(VolumetricFogVoxelizeSpritePixelType, "VolumetricFogVoxelizeSpritePixel");
// 볼륨 구름(44.5b절 VC2, 원문 /Engine/Private/Fog/VolumetricCloud*.rsf): Volume 영역 전용 머티리얼
// 추적 PS(정점 입력 축 없음, ShaderTypeDomainSpecific, 경로 무관 — 파라미터는 메시 pass 넷·
// SkyLight·VolumetricCloud, 출력 RGBA16Float (휘도, 투과율)·RG16Float (앞 깊이 km, 추적 깊이 km)),
// 엔진 1/2 깊이 PS(R32Float — checkerboard min/max)와 엔진 합성 PS(장면 색에 One·SrcAlpha)다. VS는
// FullscreenTriangleVertex다.
ROCKS_SHADER_TYPE_NAME(VolumetricCloudTracePixelType, "VolumetricCloudTracePixel");
// 볼륨 구름 추적 CS(44.5g절 VC8a — UE MainCS): PS와 같은 원문·거르기·파라미터의 머티리얼 타입이고
// compute·typed UAV load 형식만 컴파일한다. 출력은 쓰기 slot 0·1
// (VolumetricCloudTraceColorOutputName·VolumetricCloudTraceDepthOutputName — PS의 RT0·RT1과 같은
// 값), 묶음은 VolumetricCloudTraceGroupSize² 스레드다.
ROCKS_SHADER_TYPE_NAME(VolumetricCloudTraceComputeType, "VolumetricCloudTraceCompute");
inline constexpr char VolumetricCloudTraceColorOutputName[] = "VolumetricCloudTraceColorOutput";
inline constexpr char VolumetricCloudTraceDepthOutputName[] = "VolumetricCloudTraceDepthOutput";
inline constexpr uint32 VolumetricCloudTraceGroupSize = 8;
// min/max 깊이 추적 CS(44.5g절 VC8c — UE FCloudMinAndMaxDepth 퍼뮤테이션): 추적 CS와 같은 원문·
// 거르기·요구 기능이고 진입점만 다르다. 쓰기 slot 0 색, 1 깊이 RGBA16Float
// (VolumetricCloudTraceMinMaxDepthOutputName — 앞, 추적, closest, furthest), 2 closest 색
// (VolumetricCloudTraceSecondaryOutputName)이다.
ROCKS_SHADER_TYPE_NAME(VolumetricCloudTraceMinMaxComputeType, "VolumetricCloudTraceMinMaxCompute");
inline constexpr char VolumetricCloudTraceMinMaxDepthOutputName[] =
    "VolumetricCloudTraceMinMaxDepthOutput";
inline constexpr char VolumetricCloudTraceSecondaryOutputName[] =
    "VolumetricCloudTraceSecondaryOutput";
// 일반 추적 CS의 쓰기 slot 2(44.5g절 VC8e2 — UE OutCloudAlphaHoldout, R16Float holdout 덮개)다.
inline constexpr char VolumetricCloudTraceHoldoutOutputName[] = "VolumetricCloudTraceHoldoutOutput";
// 빈 공간 건너뛰기 CS(44.5h절 VC7a — UE FRenderVolumetricCloudEmptySpaceSkippingCS): 추적 CS와 같은
// 원문·거르기·요구 기능·파라미터이고 진입점만 다르다. 쓰기 slot 0이 앞 깊이
// (VolumetricCloudEmptySpaceSkippingOutputName — R16Float km)이고 묶음은 1 × 1 × 64(Renderer
// VolumetricCloudEmptySpaceSkippingSliceCount) 스레드다.
ROCKS_SHADER_TYPE_NAME(VolumetricCloudEmptySpaceSkippingComputeType,
                       "VolumetricCloudEmptySpaceSkippingCompute");
inline constexpr char VolumetricCloudEmptySpaceSkippingOutputName[] =
    "VolumetricCloudEmptySpaceSkippingOutput";
// 추적 CS 두 타입(VolumetricCloudTraceCompute·VolumetricCloudTraceMinMaxCompute)의 Bool 차원
// VOLUMETRIC_CLOUD_LOCAL_LIGHTS(44.5h절 VC7b — UE FCloudSampleLocalLights)다. 퍼뮤테이션 1이
// 표본마다 광원 격자의 local 광원을 더하는 판이다.
inline constexpr char VolumetricCloudTraceLocalLightsDefine[] = "VOLUMETRIC_CLOUD_LOCAL_LIGHTS";
inline constexpr uint32 VolumetricCloudTraceLocalLightsPermutation = 1;
// 추적 CS 둘이 읽는 지역 안개 볼륨 버퍼(44.5g절 VC8d — MeshPassParameters 멤버, 버퍼 view slot
// 4·5)의 이름이다.
inline constexpr char VolumetricCloudTraceLocalFogVolumeDataName[] = "cloudLocalFogVolumeData";
inline constexpr char VolumetricCloudTraceLocalFogVolumeTilesName[] = "cloudLocalFogVolumeTiles";
// 이종 볼륨 단일 산란 CS(47.5b절 HV2 — UE RenderSingleScatteringWithLiveShadingCS): Volume 영역
// 머티리얼 타입(정점 입력 축 없음, ShaderTypeDomainSpecific — 구름 추적 CS와 같은 거르기·요구
// 기능)이다. 파라미터는 메시 pass 넷·HeterogeneousVolume(PerDraw)이고 쓰기 slot 0이 휘도 타깃
// (HeterogeneousVolumeRadianceOutputName — RGBA16Float 읽고 쓰기), 버퍼 view slot 4가 광원 번호
// 목록(HeterogeneousVolumeLightsName)이다. 묶음은 HeterogeneousVolumeGroupSize² 스레드다.
ROCKS_SHADER_TYPE_NAME(HeterogeneousVolumeSingleScatteringComputeType,
                       "HeterogeneousVolumeSingleScatteringCompute");
inline constexpr char HeterogeneousVolumeRadianceOutputName[] = "HeterogeneousVolumeRadianceOutput";
// 쓰기 slot 1은 holdout 타깃(R32Float 읽고 쓰기), slot 2는 장면 velocity(RG16Float 쓰기)다(47.5d절
// HV5 — 쓰지 않는 dispatch는 1×1을 묶는다).
inline constexpr char HeterogeneousVolumeHoldoutOutputName[] = "HeterogeneousVolumeHoldoutOutput";
inline constexpr char HeterogeneousVolumeVelocityOutputName[] = "HeterogeneousVolumeVelocityOutput";
// 쓰기 slot 3은 Beer 카메라 텍스처(47.5e절 HV6c1 — RGBA16Float 읽고 쓰기, HeterogeneousVolume 상수
// hvLights.z가 0이면 쓰지 않는다 — 그때 1×1)다.
inline constexpr char HeterogeneousVolumeBeerCameraOutputName[] =
    "HeterogeneousVolumeBeerCameraOutput";
inline constexpr char HeterogeneousVolumeLightsName[] = "heterogeneousVolumeLights";
inline constexpr uint32 HeterogeneousVolumeGroupSize = 8;
// 이종 볼륨 조명 캐시 머티리얼 CS(47.5c절 HV3 — UE FRenderLightingCacheWithLiveShadingCS, 같은
// 원문)다. 파라미터는 단일 산란 CS와 같고 쓰기 slot 0이 캐시 3D 텍스처
// (HeterogeneousVolumeLightingCacheOutputName — RGBA16Float 읽고 쓰기)다. 묶음은 4³ 스레드다.
ROCKS_SHADER_TYPE_NAME(HeterogeneousVolumeLightingCacheComputeType,
                       "HeterogeneousVolumeLightingCacheCompute");
inline constexpr char HeterogeneousVolumeLightingCacheOutputName[] =
    "HeterogeneousVolumeLightingCacheOutput";
// 이종 볼륨 Beer 그림자 맵 머티리얼 CS(47.5e절 HV6a — UE
// RenderVolumetricShadowMapForLightWithLiveShadingCS, 같은 원문)다. 파라미터는 단일 산란 CS와 같고
// (HeterogeneousVolume 상수 hvShadow = (추적 거리, 기록 위치, 배열 층, 32-bit 0/1)) 쓰기 slot 0이
// RGBA16Float, slot 1이 RGBA32Float 2D 배열 읽고 쓰기다. 묶음은 HeterogeneousVolumeGroupSize²
// 스레드, z가 면이다.
ROCKS_SHADER_TYPE_NAME(HeterogeneousVolumeShadowMapComputeType,
                       "HeterogeneousVolumeShadowMapCompute");
inline constexpr char HeterogeneousVolumeShadowMapOutputName[] =
    "HeterogeneousVolumeShadowMapOutput";
inline constexpr char HeterogeneousVolumeShadowMapOutput32Name[] =
    "HeterogeneousVolumeShadowMapOutput32";
// 이종 볼륨 AVSM 그림자 맵 머티리얼 CS(47.5e절 HV6b — UE
// RenderVolumetricShadowMapForLightWithLiveShadingCS SHADOW_MAP_TYPE_AVSM, 같은 원문)다. 파라미터는
// 단일 산란 CS와 같고(hvShadow = (추적 거리, 기록 위치, 절대·상대 오차 문턱), hvFeatures.z = 압축)
// 쓰기 버퍼 slot 0이 linked list(R32Uint — 원소 2·r²·n·M)다. 묶음은 Beer CS와 같다.
ROCKS_SHADER_TYPE_NAME(HeterogeneousVolumeAvsmShadowMapComputeType,
                       "HeterogeneousVolumeAvsmShadowMapCompute");
inline constexpr char HeterogeneousVolumeAvsmLinkedListOutputName[] =
    "HeterogeneousVolumeAvsmLinkedListOutput";
// 반투명 pass·이종 볼륨 CS가 버퍼 view slot 7로, Deferred 직접광이 slot 2로 읽는 AVSM 버퍼
// (MeshPassParameters·DeferredLightingParameters 멤버 — 47.5e절 HV6b)의 이름이다.
inline constexpr char HeterogeneousVolumeShadowAvsmName[] = "heterogeneousVolumeShadowAvsm";
// 이종 볼륨 preshading 머티리얼 굽기 CS(47.5f절 HV7a — UE FHeterogeneousVolumesBakeMaterialCS)다.
// 원문·파라미터·거르기는 단일 산란 CS와 같고 퍼뮤테이션 HETEROGENEOUS_VOLUME_BAKE_FORMAT
// (HeterogeneousVolumeBakeFormat 번호)이 쓰기 형식이다. 쓰기 slot 0·1·2가 소멸·발광·albedo 3D
// 텍스처이고 묶음은 HeterogeneousVolumeBakeGroupSize³ 스레드다.
ROCKS_SHADER_TYPE_NAME(HeterogeneousVolumeBakeMaterialComputeType,
                       "HeterogeneousVolumeBakeMaterialCompute");
inline constexpr char HeterogeneousVolumeBakeExtinctionOutputName[] =
    "HeterogeneousVolumeBakeExtinctionOutput";
inline constexpr char HeterogeneousVolumeBakeEmissionOutputName[] =
    "HeterogeneousVolumeBakeEmissionOutput";
inline constexpr char HeterogeneousVolumeBakeAlbedoOutputName[] =
    "HeterogeneousVolumeBakeAlbedoOutput";
inline constexpr uint32 HeterogeneousVolumeBakeGroupSize = 4;
// 굽기 쓰기 형식이다(퍼뮤테이션 번호 — 47.5f절 HV7a): R16Float, R11G11B10Float(RG11B10Ufloat),
// RGBA16Float.
enum class HeterogeneousVolumeBakeFormat : uint32 {
    R16Float = 0,
    R11G11B10Float = 1,
    Rgba16Float = 2
};
inline constexpr uint32 HeterogeneousVolumeBakeFormatCount = 3;
// preshaded 조명 캐시·단일 산란 엔진 CS(47.5f절 HV7a — UE RenderLightingCacheWithPreshadingCS·
// RenderSingleScatteringWithPreshadingCS)다. 원문 HeterogeneousVolumePreshaded.rsf가 단일 산란
// 원문을 구운 텍스처 판으로 include한다. 엔트리·파라미터·이름 표·묶음 크기는 머티리얼 판
// (HeterogeneousVolumeLightingCacheCompute·HeterogeneousVolumeSingleScatteringCompute)과 같다.
ROCKS_SHADER_TYPE_NAME(HeterogeneousVolumePreshadedLightingCacheComputeType,
                       "HeterogeneousVolumePreshadedLightingCacheCompute");
ROCKS_SHADER_TYPE_NAME(HeterogeneousVolumePreshadedSingleScatteringComputeType,
                       "HeterogeneousVolumePreshadedSingleScatteringCompute");
// AVSM 합치기·압축 엔진 CS(47.5e절 HV6b — UE CombineVolumetricShadowMapsCS·
// CompressVolumetricShadowMapCS)와 Beer 카메라 변환 CS(47.5e절 HV6c1 — UE
// ConvertBeerLawShadowMapToVolumetricShadowMapCS)다. 파라미터는 HeterogeneousVolumeAvsm(버퍼 view
// slot 0·1 = list 입력, 쓰기 버퍼 slot 0 = 출력, Beer 카메라 텍스처)과 root 상수
// HeterogeneousVolumeAvsmRoot, 묶음은 HeterogeneousVolumeGroupSize² 스레드, z가 면이다.
ROCKS_SHADER_TYPE_NAME(HeterogeneousVolumeAvsmCombineComputeType,
                       "HeterogeneousVolumeAvsmCombineCompute");
ROCKS_SHADER_TYPE_NAME(HeterogeneousVolumeAvsmCompressComputeType,
                       "HeterogeneousVolumeAvsmCompressCompute");
ROCKS_SHADER_TYPE_NAME(HeterogeneousVolumeBeerToAvsmComputeType,
                       "HeterogeneousVolumeBeerToAvsmCompute");
inline constexpr char HeterogeneousVolumeAvsmListInput0Name[] = "heterogeneousVolumeAvsmListInput0";
inline constexpr char HeterogeneousVolumeAvsmListInput1Name[] = "heterogeneousVolumeAvsmListInput1";
inline constexpr char HeterogeneousVolumeAvsmOutputName[] = "heterogeneousVolumeAvsmOutput";
// voxel 격자 만들기 엔진 CS(47.5f절 HV7b1 — UE TopLevelGridCalculateVoxelSize·
// AllocateBottomLevelGrid·GenerateRasterTiles·SetRasterizeBottomLevelGridIndirectArgs)다. 원문
// HeterogeneousVolumeVoxelGrid.rsf, 파라미터 HeterogeneousVolumeVoxelGrid(버퍼 view slot 0 =
// 테이블, 쓰기 버퍼 slot 0–5 = top·indirection·indirection 할당자·raster tile·tile 할당자·간접
// 인자)와 root 상수 HeterogeneousVolumeVoxelGridRoot, 묶음은 4³ 스레드(간접 인자는 1)다.
ROCKS_SHADER_TYPE_NAME(HeterogeneousVolumeVoxelGridVoxelSizeComputeType,
                       "HeterogeneousVolumeVoxelGridVoxelSizeCompute");
ROCKS_SHADER_TYPE_NAME(HeterogeneousVolumeVoxelGridAllocateComputeType,
                       "HeterogeneousVolumeVoxelGridAllocateCompute");
ROCKS_SHADER_TYPE_NAME(HeterogeneousVolumeVoxelGridRasterTilesComputeType,
                       "HeterogeneousVolumeVoxelGridRasterTilesCompute");
ROCKS_SHADER_TYPE_NAME(HeterogeneousVolumeVoxelGridIndirectArgsComputeType,
                       "HeterogeneousVolumeVoxelGridIndirectArgsCompute");
inline constexpr char HeterogeneousVolumeGridTableName[] = "heterogeneousVolumeGridTable";
inline constexpr char HeterogeneousVolumeGridTopName[] = "heterogeneousVolumeGridTop";
inline constexpr char HeterogeneousVolumeGridIndirectionName[] =
    "heterogeneousVolumeGridIndirection";
inline constexpr char HeterogeneousVolumeGridIndirectionAllocatorName[] =
    "heterogeneousVolumeGridIndirectionAllocator";
inline constexpr char HeterogeneousVolumeGridRasterTilesName[] =
    "heterogeneousVolumeGridRasterTiles";
inline constexpr char HeterogeneousVolumeGridRasterTileAllocatorName[] =
    "heterogeneousVolumeGridRasterTileAllocator";
inline constexpr char HeterogeneousVolumeGridIndirectArgsName[] =
    "heterogeneousVolumeGridIndirectArgs";
// 격자 광원·카메라 맵 엔진 CS(47.5f절 HV7b1 — UE
// RenderVolumetricShadowMapForLightWithVoxelGridCS)다. 원문 같음, 파라미터
// HeterogeneousVolumeVoxelGridShadow(버퍼 view slot 0 = 광원 데이터, 1–3 = top·indirection·소멸,
// 파란 잡음 텍스처, 쓰기 버퍼 slot 0 = list)와 root 상수 HeterogeneousVolumeVoxelGridShadowRoot,
// 묶음은 HeterogeneousVolumeGroupSize² 스레드, z가 면이다.
ROCKS_SHADER_TYPE_NAME(HeterogeneousVolumeVoxelGridShadowMapComputeType,
                       "HeterogeneousVolumeVoxelGridShadowMapCompute");
inline constexpr char HeterogeneousVolumeGridShadowDataName[] = "heterogeneousVolumeGridShadowData";
inline constexpr char HeterogeneousVolumeGridTopInputName[] = "heterogeneousVolumeGridTopInput";
inline constexpr char HeterogeneousVolumeGridIndirectionInputName[] =
    "heterogeneousVolumeGridIndirectionInput";
inline constexpr char HeterogeneousVolumeGridExtinctionInputName[] =
    "heterogeneousVolumeGridExtinctionInput";
inline constexpr char HeterogeneousVolumeGridShadowListName[] = "heterogeneousVolumeGridShadowList";
// majorant 격자 엔진 CS(47.5f절 HV7b2 — UE BuildMajorantVoxelGrid의 셋)다. 원문
// HeterogeneousVolumeVoxelGrid.rsf, 파라미터 HeterogeneousVolumeVoxelGridMajorant(버퍼 view slot
// 0–3 = top·indirection·소멸·입력, 쓰기 버퍼 slot 0 = 출력)와 root 상수
// HeterogeneousVolumeVoxelGridMajorantRoot, 묶음은 4³ 스레드(복사는 1)다.
ROCKS_SHADER_TYPE_NAME(HeterogeneousVolumeVoxelGridMajorantComputeType,
                       "HeterogeneousVolumeVoxelGridMajorantCompute");
ROCKS_SHADER_TYPE_NAME(HeterogeneousVolumeVoxelGridMajorantDownsampleComputeType,
                       "HeterogeneousVolumeVoxelGridMajorantDownsampleCompute");
ROCKS_SHADER_TYPE_NAME(HeterogeneousVolumeVoxelGridMajorantCopyComputeType,
                       "HeterogeneousVolumeVoxelGridMajorantCopyCompute");
inline constexpr char HeterogeneousVolumeMajorantTopName[] = "heterogeneousVolumeMajorantTop";
inline constexpr char HeterogeneousVolumeMajorantIndirectionName[] =
    "heterogeneousVolumeMajorantIndirection";
inline constexpr char HeterogeneousVolumeMajorantExtinctionName[] =
    "heterogeneousVolumeMajorantExtinction";
inline constexpr char HeterogeneousVolumeMajorantInputName[] = "heterogeneousVolumeMajorantInput";
inline constexpr char HeterogeneousVolumeMajorantOutputName[] = "heterogeneousVolumeMajorantOutput";
// 격자 디버그 보기 엔진 CS(47.5f절 HV7b2 — UE RenderTransmittanceWithVoxelGridCS)다. 원문
// HeterogeneousVolumeVoxelGridDebug.rsf, 파라미터 ViewConstants·HeterogeneousVolumeVoxelGridDebug
// (장면 깊이 텍스처, 버퍼 view slot 0–5 = top·indirection·소멸·발광·산란·majorant, 쓰기 텍스처
// slot 0 = 출력)와 root 상수 HeterogeneousVolumeVoxelGridDebugRoot, 묶음은
// HeterogeneousVolumeGroupSize² 스레드다.
ROCKS_SHADER_TYPE_NAME(HeterogeneousVolumeVoxelGridDebugComputeType,
                       "HeterogeneousVolumeVoxelGridDebugCompute");
inline constexpr char HeterogeneousVolumeGridDebugDepthName[] = "heterogeneousVolumeGridDebugDepth";
inline constexpr char HeterogeneousVolumeGridDebugTopName[] = "heterogeneousVolumeGridDebugTop";
inline constexpr char HeterogeneousVolumeGridDebugIndirectionName[] =
    "heterogeneousVolumeGridDebugIndirection";
inline constexpr char HeterogeneousVolumeGridDebugExtinctionName[] =
    "heterogeneousVolumeGridDebugExtinction";
inline constexpr char HeterogeneousVolumeGridDebugEmissionName[] =
    "heterogeneousVolumeGridDebugEmission";
inline constexpr char HeterogeneousVolumeGridDebugScatteringName[] =
    "heterogeneousVolumeGridDebugScattering";
inline constexpr char HeterogeneousVolumeGridDebugMajorantName[] =
    "heterogeneousVolumeGridDebugMajorant";
inline constexpr char HeterogeneousVolumeGridDebugOutputName[] =
    "heterogeneousVolumeGridDebugOutput";
// sparse volume texture 엔진 CS(48.8절 8 — UE UpdateSparseVolumeTexture.usf)다. 원문
// SparseVolumeTexture/UpdateSparseVolumeTexture.rsf, 묶음은 64 스레드다.
// - tile 올리기: 파라미터 SparseVolumeTextureUpload(버퍼 view slot 0–3 = 대상 좌표·occupancy·시작
//   voxel·voxel 바이트)와 root 상수 SparseVolumeTextureUploadRoot, 쓰기 텍스처 slot 0 = tile 텍스처
//   (원문 선언 SparseVolumeTextureUploadTarget), 퍼뮤테이션 SPARSE_VOLUME_TEXTURE_UPLOAD_FORMAT
//   (SparseVolumeTextureUploadFormat — GLES는 core image 형식 넷만).
// - page table 갱신: 파라미터 SparseVolumeTexturePageTableUpdate(버퍼 view slot 0 = 갱신, 쓰기
// 텍스처
//   slot 0 = page table mip)와 root 상수 SparseVolumeTexturePageTableUpdateRoot.
ROCKS_SHADER_TYPE_NAME(SparseVolumeTextureUploadTilesComputeType,
                       "SparseVolumeTextureUploadTilesCompute");
ROCKS_SHADER_TYPE_NAME(SparseVolumeTexturePageTableUpdateComputeType,
                       "SparseVolumeTexturePageTableUpdateCompute");
// SVT 표본 대조 CS(48.10절 5)다. 원문 SparseVolumeTexture/SparseVolumeTextureSample.rsf, 64
// 스레드, 파라미터 SparseVolumeTextureSample(버퍼 view slot 0 = 표본 입력, 쓰기 버퍼 slot 0 =
// 결과)와 root 상수 SparseVolumeTextureSampleRoot다.
ROCKS_SHADER_TYPE_NAME(SparseVolumeTextureSampleComputeType, "SparseVolumeTextureSampleCompute");
// 장면 거리장 CS 셋이다(37.5b절 3.4 — OpenGL 밖의 형식). 원문
// DistanceField/DistanceFieldAtlasUpload·DistanceFieldAtlasCopy·DistanceFieldSample.rsf:
// - brick 올리기(8³ 스레드가 brick 하나): 버퍼 view slot 0·1 = brick 번호·voxel byte, 쓰기 텍스처
//   slot 0 = atlas, root 상수 DistanceFieldAtlasUploadRoot,
// - atlas 옮기기(8³ 스레드): 이전 atlas Load, 쓰기 텍스처 slot 0 = 새 atlas,
// - 표본 대조(64 스레드 — 시험·진단): 버퍼 view slot 0–3 = 객체·에셋·칸 값·표본 입력, atlas, 쓰기
// 버퍼
//   slot 0 = 결과, root 상수 DistanceFieldSampleRoot.
ROCKS_SHADER_TYPE_NAME(DistanceFieldAtlasUploadComputeType, "DistanceFieldAtlasUploadCompute");
ROCKS_SHADER_TYPE_NAME(DistanceFieldAtlasCopyComputeType, "DistanceFieldAtlasCopyCompute");
ROCKS_SHADER_TYPE_NAME(DistanceFieldSampleComputeType, "DistanceFieldSampleCompute");
// 전역 거리장 CS들이다(37.5c절 3.3 — OpenGL 밖의 형식). 원문은 DistanceField/ 아래 같은 이름의
// .rsf다. 갱신은 clipmap의 층마다 이 순서로 부른다: 객체 고르기, 칸과 page 고르기, 칸마다 객체
// 목록(간접), page 잡고 놓기(간접), 돌려주기 준비, 돌려주기(간접), 합치기(간접). 그 뒤 거친
// 거리장을 만들어 네 번 퍼뜨린다. 앞의 일곱(돌려주기 둘 제외)이 root 상수
// GlobalDistanceFieldUpdateRoot를 쓴다. Initialize는 빈 page 목록을 채우고, Sample은 표본
// 대조다(시험·진단).
ROCKS_SHADER_TYPE_NAME(GlobalDistanceFieldObjectsComputeType, "GlobalDistanceFieldObjectsCompute");
ROCKS_SHADER_TYPE_NAME(GlobalDistanceFieldPageTilesComputeType,
                       "GlobalDistanceFieldPageTilesCompute");
ROCKS_SHADER_TYPE_NAME(GlobalDistanceFieldObjectGridComputeType,
                       "GlobalDistanceFieldObjectGridCompute");
ROCKS_SHADER_TYPE_NAME(GlobalDistanceFieldPagesComputeType, "GlobalDistanceFieldPagesCompute");
ROCKS_SHADER_TYPE_NAME(GlobalDistanceFieldReturnArgumentsComputeType,
                       "GlobalDistanceFieldReturnArgumentsCompute");
ROCKS_SHADER_TYPE_NAME(GlobalDistanceFieldReturnComputeType, "GlobalDistanceFieldReturnCompute");
ROCKS_SHADER_TYPE_NAME(GlobalDistanceFieldInitializeComputeType,
                       "GlobalDistanceFieldInitializeCompute");
ROCKS_SHADER_TYPE_NAME(GlobalDistanceFieldCompositeComputeType,
                       "GlobalDistanceFieldCompositeCompute");
ROCKS_SHADER_TYPE_NAME(GlobalDistanceFieldPageObjectsComputeType,
                       "GlobalDistanceFieldPageObjectsCompute");
ROCKS_SHADER_TYPE_NAME(GlobalDistanceFieldMipComputeType, "GlobalDistanceFieldMipCompute");
ROCKS_SHADER_TYPE_NAME(GlobalDistanceFieldMipPropagateComputeType,
                       "GlobalDistanceFieldMipPropagateCompute");
ROCKS_SHADER_TYPE_NAME(GlobalDistanceFieldSampleComputeType, "GlobalDistanceFieldSampleCompute");
// 반투명 조명 볼륨 CS 둘(52.5절 TLV1 — Deferred만)이다. 원문
// Lighting/TranslucencyLightingVolumeClear.rsf·TranslucencyLightingVolumeProbe.rsf: clear(4³
// 스레드, 쓰기 텍스처 slot 0–3 = ambient inner·outer, directional inner·outer — UE
// FClearTranslucentLightingVolumeCS)와 표본 대조(64 스레드, 버퍼 view slot 0 = 표본 입력, 쓰기 버퍼
// slot 0 = 결과, root 상수 TranslucencyLightingVolumeProbeRoot — 시험·진단).
ROCKS_SHADER_TYPE_NAME(TranslucencyLightingVolumeClearComputeType,
                       "TranslucencyLightingVolumeClearCompute");
ROCKS_SHADER_TYPE_NAME(TranslucencyLightingVolumeProbeComputeType,
                       "TranslucencyLightingVolumeProbeCompute");
// 반투명 조명 볼륨 광원 주입 CS(52.6절 TLV2 — Deferred만)다. 원문
// Lighting/TranslucencyLightingVolumeInject.rsf(4³ 스레드, 버퍼 view slot 0·1 = 광원 데이터·light
// grid, slot 2 = 주입 항목, slot 3 = AVSM, slot 4 = 볼륨 라이트맵 행, 쓰기 텍스처 slot 0·1 =
// ambient·directional, 상수 slot View· TranslucencyLightingVolume, root 상수
// TranslucencyLightingVolumeInjectRoot).
ROCKS_SHADER_TYPE_NAME(TranslucencyLightingVolumeInjectComputeType,
                       "TranslucencyLightingVolumeInjectCompute");
// 반투명 조명 볼륨 공간 필터 CS다(Renderer 52.9절 TLV4a — Deferred만,
// Lighting/TranslucencyLightingVolumeFilter.rsf(4³ 스레드, 앞 볼륨 둘 bilinear clamp 표본, 쓰기
// 텍스처 slot 0·1 = 새 ambient·directional, root 상수 TranslucencyLightingVolumeFilterRoot).
ROCKS_SHADER_TYPE_NAME(TranslucencyLightingVolumeFilterComputeType,
                       "TranslucencyLightingVolumeFilterCompute");
// 반투명 조명 볼륨 temporal CS다(Renderer 52.10절 TLV5a — Deferred만,
// Lighting/TranslucencyLightingVolumeTemporal.rsf(4³ 스레드): 이번 볼륨·history Load, 쓰기 텍스처
// slot 0·1 = 새 ambient·directional, root 상수 TranslucencyLightingVolumeTemporalRoot).
ROCKS_SHADER_TYPE_NAME(TranslucencyLightingVolumeTemporalComputeType,
                       "TranslucencyLightingVolumeTemporalCompute");
// 반투명 조명 볼륨 ambient cubemap 주입 CS다(Renderer 52.9절 TLV4b — Deferred만,
// Lighting/TranslucencyLightingVolumeAmbientCubemap.rsf(4³ 스레드, 쓰기 텍스처 slot 0 = 새 ambient,
// root 상수 TranslucencyLightingVolumeAmbientCubemapRoot).
ROCKS_SHADER_TYPE_NAME(TranslucencyLightingVolumeAmbientCubemapComputeType,
                       "TranslucencyLightingVolumeAmbientCubemapCompute");
// 반투명 조명 볼륨 표지 소비 퍼뮤테이션이다(Renderer 52.11절 TLV5b3 — Bool, 0이 표지 없는 CS):
// 주입 CS의 표지된 voxel 목록 간접 갈래(UE INDIRECT_VOXEL_DISPATCH)와 temporal·필터 CS의 표지
// 갈래(UE USE_MARK_TEXTURE)다.
inline constexpr char TranslucencyVolumeIndirectVoxelsDefine[] =
    "TRANSLUCENCY_VOLUME_INDIRECT_VOXELS";
inline constexpr char TranslucencyVolumeMarkTextureDefine[] = "TRANSLUCENCY_VOLUME_MARK_TEXTURE";
// 반투명 조명 볼륨 표지 소비 CS 넷이다(Renderer 52.11절 TLV5b3 — Deferred만, 원문
// Lighting/TranslucencyVolumeMarkDilate·Gather·IndirectArgs·Copy.rsf, UE
// DilateMarkedVoxelsCS·GatherMarkedVoxelsCS· InitIndirectArgsCS): dilate(4³ — 텍스처 dilateSource,
// 쓰기 텍스처 slot 0 dilateTarget), gather(4³ — 텍스처 gatherMarks, 쓰기 버퍼 slot 0 gatherVoxels),
// 간접 인자(1 — 버퍼 view slot 0 argsVoxels, 쓰기 버퍼 slot 0 argsTarget), 표지 밖 복사(4³ — 텍스처
// copyMarks·copyAmbient· copyDirectional, 쓰기 텍스처 slot 0·1 ambientTarget·directionalTarget).
ROCKS_SHADER_TYPE_NAME(TranslucencyVolumeMarkDilateComputeType,
                       "TranslucencyVolumeMarkDilateCompute");
ROCKS_SHADER_TYPE_NAME(TranslucencyVolumeMarkGatherComputeType,
                       "TranslucencyVolumeMarkGatherCompute");
ROCKS_SHADER_TYPE_NAME(TranslucencyVolumeMarkIndirectArgsComputeType,
                       "TranslucencyVolumeMarkIndirectArgsCompute");
ROCKS_SHADER_TYPE_NAME(TranslucencyVolumeMarkCopyComputeType, "TranslucencyVolumeMarkCopyCompute");
// 반투명 조명 볼륨 voxel 구 시각화 VS·PS다(Renderer 52.12절 TLV7a — Deferred만, 원문
// Lighting/TranslucencyLightingVolumeVisualize.rsf, UE FVisualizeTranslucencyVolumeVS·PS): 정점
// 입력 없이 정육면체 36 정점 × voxel 수 인스턴스, 텍스처 visualizeAmbient·visualizeDirectional,
// root 상수 TranslucencyLightingVolumeVisualizeRoot.
ROCKS_SHADER_TYPE_NAME(TranslucencyLightingVolumeVisualizeVertexType,
                       "TranslucencyLightingVolumeVisualizeVertex");
ROCKS_SHADER_TYPE_NAME(TranslucencyLightingVolumeVisualizePixelType,
                       "TranslucencyLightingVolumeVisualizePixel");
// 반투명 조명 볼륨 debug 출력 CS 둘이다(52.12절 TLV7b2 — Deferred만, 원문
// Lighting/TranslucencyVolumeFrustumCull.rsf·TranslucencyLightingVolumeDebug.rsf, UE
// FFrustumCullVoxelsCS·FDebugTranslucencyLightingVolumeCS): 쓰기 버퍼 slot 0(보이는 voxel 수, print
// 항목), debug CS의 버퍼 view slot 0·1·2(표지 목록 inner·outer, 보이는 수), root 상수.
ROCKS_SHADER_TYPE_NAME(TranslucencyVolumeFrustumCullComputeType,
                       "TranslucencyVolumeFrustumCullCompute");
ROCKS_SHADER_TYPE_NAME(TranslucencyLightingVolumeDebugComputeType,
                       "TranslucencyLightingVolumeDebugCompute");
// 셰이더 print 타입 일곱이다(52.12절 TLV7b1, 원문 Debug/DebugPrintClear·Expand·Args·Primitive·
// Text.rsf — UE ShaderPrint): 머리 쓰기·숫자 펼치기·간접 인자 CS, 선·삼각형 VS·PS, 글자 VS·PS. CS는
// 쓰기 버퍼 slot 0(간접 인자 CS는 버퍼 view slot 0도), VS는 버퍼 view slot 0(항목 typed view)이다.
ROCKS_SHADER_TYPE_NAME(DebugPrintClearComputeType, "DebugPrintClearCompute");
ROCKS_SHADER_TYPE_NAME(DebugPrintExpandComputeType, "DebugPrintExpandCompute");
ROCKS_SHADER_TYPE_NAME(DebugPrintArgsComputeType, "DebugPrintArgsCompute");
ROCKS_SHADER_TYPE_NAME(DebugPrintPrimitiveVertexType, "DebugPrintPrimitiveVertex");
ROCKS_SHADER_TYPE_NAME(DebugPrintPrimitivePixelType, "DebugPrintPrimitivePixel");
ROCKS_SHADER_TYPE_NAME(DebugPrintTextVertexType, "DebugPrintTextVertex");
ROCKS_SHADER_TYPE_NAME(DebugPrintTextPixelType, "DebugPrintTextPixel");
// ambient cubemap 합성 PS다(Renderer 52.9절 TLV4b, 원문
// /Engine/Private/Deferred/AmbientCubemapComposite.rsf — Deferred만, FullscreenTriangleVertex와 짝,
// 파라미터 View·AmbientCubemapComposite·root 상수 AmbientCubemapCompositeRoot, 퍼뮤테이션은
// Deferred 조명과 같은 CLEAR_COAT_BOTTOM_NORMAL·IRIS_NORMAL).
ROCKS_SHADER_TYPE_NAME(AmbientCubemapCompositePixelType, "AmbientCubemapCompositePixel");
// 구운 조명에 화면 AO를 곱하는 PS다(Renderer 30.6.8절 RS7e3, 원문
// /Engine/Private/Deferred/StaticAmbientOcclusion.rsf — Deferred만, FullscreenTriangleVertex와 짝,
// 파라미터 StaticAmbientOcclusion·root 상수 StaticAmbientOcclusionRoot, 퍼뮤테이션 없음).
ROCKS_SHADER_TYPE_NAME(StaticAmbientOcclusionPixelType, "StaticAmbientOcclusionPixel");
// 반투명 조명 볼륨 voxel 표지 머티리얼 타입 VS·PS다(Renderer 52.11절 TLV5b2, 원문
// /Engine/Private/Lighting/TranslucencyVolumeMark.rsf — UE
// FLumenTranslucencyRadianceCacheMarkVS·PS의 볼륨 갈래): 투명 블렌드 Surface 머티리얼, Deferred
// 경로만, 요구 기능 pixelStorage(PS storage image — 형식에 없으면 쿠킹이 빼고 장치에 없으면
// Unsupported), 묶음 필수 pass 아님. 파라미터는 메시 pass 넷 +
// TranslucencyLightingVolume·TranslucencyVolumeMark 상수이고, PS가 멤버가 아닌 storage image
// 둘(아래 이름 — 쓰기 텍스처 slot 0 inner·1 outer, R32Uint 3D)에 쓴다.
ROCKS_SHADER_TYPE_NAME(TranslucencyVolumeMarkVertexType, "TranslucencyVolumeMarkVertex");
ROCKS_SHADER_TYPE_NAME(TranslucencyVolumeMarkPixelType, "TranslucencyVolumeMarkPixel");
// 물체별 반투명 그림자 깊이 pass(Renderer 52.12절 TLV6c2, 원문
// /Engine/Private/Shadow/TranslucentShadowDepth.rsf — UE TranslucencyShadowDepthVS·MainOpacityPS):
// 투명 블렌드 머티리얼의 머티리얼 pass 타입(두 렌더 경로, 묶음 필수 pass 아님 — 없으면 그 그림자를
// 뺀다)이다. 파라미터는 메시 pass 넷 + TranslucentShadowDepth이고 PS는 RGBA16F 대상 둘(Fourier
// 계수)에 덧셈으로 쓴다.
ROCKS_SHADER_TYPE_NAME(TranslucentShadowDepthVertexType, "TranslucentShadowDepthVertex");
ROCKS_SHADER_TYPE_NAME(TranslucentShadowDepthPixelType, "TranslucentShadowDepthPixel");
// 다층 표면 화소 데이터 해독 PS다(LayeredSurface 8.7절, 원문
// /Engine/Private/Layered/LayeredGBufferResolve.rsf — 렌더 경로 DeferredLayered만,
// FullscreenTriangleVertex와 짝, 파라미터 LayeredGBufferResolve). 색 타깃은 GBuffer A·B·C이고
// 퍼뮤테이션 LAYERED_RESOLVE_TARGETS가 1이면 D까지, 2면 정적 그림자 채널 넷인 E까지다. 퍼뮤테이션
// id는 DeferredLightingClearCoatBottomNormal·DeferredLightingIrisNormal과 아래 값 하나를 OR한다.
ROCKS_SHADER_TYPE_NAME(LayeredGBufferResolvePixelType, "LayeredGBufferResolvePixel");
inline constexpr uint32 LayeredGBufferResolveCustomData = 4;
inline constexpr uint32 LayeredGBufferResolveStaticShadow = 8;
// 여러 겹 화소의 조명 PS 둘이다(LayeredSurface 8.7절, 원문
// /Engine/Private/Layered/LayeredClosureLighting.rsf — 렌더 경로 DeferredLayered만). 화소
// 데이터에서 closure마다 직접광, sky light·반사를 평가한다. 퍼뮤테이션은 DeferredLightingPixel과
// 같고, 파라미터는 거기에 draw 상수 LayeredClosureLight(더할 빛 — 11.2절, 그릴 closure —
// 14.3절)를 더한 것이다.
ROCKS_SHADER_TYPE_NAME(LayeredClosureLightingPixelType, "LayeredClosureLightingPixel");
ROCKS_SHADER_TYPE_NAME(LayeredClosureReflectionPixelType, "LayeredClosureReflectionPixel");

// Deferred 조명 PS 타입이 구별하는 퍼뮤테이션 비트다(ShaderSystem 16.7절 SSD112). 나머지 비트는
// 결과를 바꾸지 않으므로 그 비트를 켠 퍼뮤테이션은 컴파일하지 않는다. 퍼뮤테이션을 찾는 쪽은 id를
// 이 값과 AND한다. 예: Toon 직접광 PS의 id 7(세 비트 모두 켬)은 4로 찾는다.
// - DefaultLit 전용 PS와 Toon PS는 모델이 상수라 ClearCoat·Eye 해독 결과를 쓰지 않는다.
// - 여러 겹 화소의 PS는 closure를 단어에서 읽고, closure 모델에 Eye가 없다.
constexpr uint32 DeferredLightingPermutationMask(const shader::ShaderTypeName& type) noexcept {
    if (type.hash == DeferredDefaultLitPixelType.hash) {
        return 0;
    }

    if (type.hash == DeferredToonLightingPixelType.hash) {
        return DeferredToonUnifiedDiffuse;
    }

    if (type.hash == ReflectionEnvironmentToonPixelType.hash) {
        return ReflectionEnvironmentToonQuantization;
    }

    if (type.hash == LayeredClosureLightingPixelType.hash ||
        type.hash == LayeredClosureReflectionPixelType.hash) {
        return DeferredLightingClearCoatBottomNormal;
    }

    return DeferredLightingClearCoatBottomNormal | DeferredLightingIrisNormal;
}

// 겉층의 거친 굴절을 흐리는 PS다(LayeredSurface 11.2절, 원문
// /Engine/Private/Layered/LayeredRoughRefraction.rsf — 렌더 경로 DeferredLayered만, 퍼뮤테이션
// 없음). FullscreenTriangleVertex와 짝으로 가로·세로 두 번 그린다.
ROCKS_SHADER_TYPE_NAME(LayeredRoughRefractionPixelType, "LayeredRoughRefractionPixel");
// closure 하나를 Radia가 읽는 GBuffer 칸으로 옮기는 PS다(LayeredSurface 14.2절, 원문
// /Engine/Private/Layered/LayeredRadiaSurface.rsf — 렌더 경로 DeferredLayered만,
// FullscreenTriangleVertex와 짝). 색 타깃은 GBuffer A·B의 형식이고, 퍼뮤테이션
// LAYERED_RADIA_CUSTOM_DATA(1)면 D까지다.
ROCKS_SHADER_TYPE_NAME(LayeredRadiaSurfacePixelType, "LayeredRadiaSurfacePixel");
// 표면 저장 시각화 PS다(LayeredSurface 13.4절, 원문 /Engine/Private/Layered/LayeredVisualize.rsf —
// Deferred 렌더 경로 둘, 퍼뮤테이션 없음). FullscreenTriangleVertex와 짝이다.
ROCKS_SHADER_TYPE_NAME(LayeredVisualizePixelType, "LayeredVisualizePixel");
// LayeredGBufferPixel의 저장 이미지 이름이다(LayeredSurface 8.6절 — 쓰기 텍스처 slot 0, R32Uint
// 배열).
inline constexpr char LayeredStorageName[] = "LayeredStorage";
// 그 셰이더가 피드백 판 말고 쓰는 저장 이미지의 수다.
inline constexpr uint32 LayeredStorageImages = 1;
// 피드백을 적는 픽셀 셰이더의 저장 이미지 이름이다(VirtualTextureFeedbackPass.rsh — R32Uint).
inline constexpr char VirtualTextureFeedbackBoardName[] = "VirtualTextureFeedbackBoard";
// 그 셰이더의 상수 블록 이름이다(VirtualTextureFeedbackConstants). 그리기마다 판과 함께 묶는다.
inline constexpr char VirtualTextureFeedbackConstantsName[] = "VirtualTextureFeedback";
inline constexpr char TranslucencyVolumeMarkInnerName[] = "TranslucencyVolumeMarkInner";
inline constexpr char TranslucencyVolumeMarkOuterName[] = "TranslucencyVolumeMarkOuter";
inline constexpr char SparseVolumeUploadDstCoordsName[] = "sparseVolumeUploadDstCoords";
inline constexpr char SparseVolumeUploadOccupancyName[] = "sparseVolumeUploadOccupancy";
inline constexpr char SparseVolumeUploadVoxelStartsName[] = "sparseVolumeUploadVoxelStarts";
inline constexpr char SparseVolumeUploadVoxelsName[] = "sparseVolumeUploadVoxels";
inline constexpr char SparseVolumeTextureUploadTargetName[] = "SparseVolumeTextureUploadTarget";
inline constexpr char SparseVolumePageTableUpdatesName[] = "sparseVolumePageTableUpdates";
inline constexpr char SparseVolumePageTableName[] = "sparseVolumePageTable";
inline constexpr char SparseVolumeSampleInputsName[] = "sparseVolumeSampleInputs";
inline constexpr char SparseVolumeSampleResultsName[] = "sparseVolumeSampleResults";
// 장면 거리장 자원의 이름이다(37.5b절 — 읽는 넷은 DistanceFieldSceneCommon.rsh의 계약이다).
inline constexpr char DistanceFieldObjectsName[] = "distanceFieldObjects";
inline constexpr char DistanceFieldAssetsName[] = "distanceFieldAssets";
inline constexpr char DistanceFieldIndirectionName[] = "distanceFieldIndirection";
inline constexpr char DistanceFieldUploadBricksName[] = "distanceFieldUploadBricks";
inline constexpr char DistanceFieldUploadDataName[] = "distanceFieldUploadData";
inline constexpr char DistanceFieldUploadTargetName[] = "distanceFieldUploadTarget";
inline constexpr char DistanceFieldCopyTargetName[] = "distanceFieldCopyTarget";
inline constexpr char DistanceFieldSampleInputsName[] = "distanceFieldSampleInputs";
inline constexpr char DistanceFieldSampleResultsName[] = "distanceFieldSampleResults";
// 전역 거리장 자원의 이름이다(37.5c절 — 마지막 둘은 GlobalDistanceFieldCommon.rsh의 계약이다).
inline constexpr char GlobalFieldObjectsName[] = "globalFieldObjects";
inline constexpr char GlobalFieldObjectsOutputName[] = "globalFieldObjectsOutput";
inline constexpr char GlobalFieldUpdateBoxesName[] = "globalFieldUpdateBoxes";
inline constexpr char GlobalFieldCellsName[] = "globalFieldCells";
inline constexpr char GlobalFieldCellsOutputName[] = "globalFieldCellsOutput";
inline constexpr char GlobalFieldPagesName[] = "globalFieldPages";
inline constexpr char GlobalFieldPagesOutputName[] = "globalFieldPagesOutput";
inline constexpr char GlobalFieldArgumentsOutputName[] = "globalFieldArgumentsOutput";
inline constexpr char GlobalFieldCellObjectsName[] = "globalFieldCellObjects";
inline constexpr char GlobalFieldCellObjectsOutputName[] = "globalFieldCellObjectsOutput";
inline constexpr char GlobalFieldPageTableOutputName[] = "globalFieldPageTableOutput";
inline constexpr char GlobalFieldFreePagesOutputName[] = "globalFieldFreePagesOutput";
inline constexpr char GlobalFieldReturnedName[] = "globalFieldReturned";
inline constexpr char GlobalFieldReturnedOutputName[] = "globalFieldReturnedOutput";
inline constexpr char GlobalFieldCompositeName[] = "globalFieldComposite";
inline constexpr char GlobalFieldCompositeOutputName[] = "globalFieldCompositeOutput";
inline constexpr char GlobalFieldPageAtlasOutputName[] = "globalFieldPageAtlasOutput";
inline constexpr char GlobalFieldCoverageAtlasOutputName[] = "globalFieldCoverageAtlasOutput";
inline constexpr char GlobalFieldMipOutputName[] = "globalFieldMipOutput";
inline constexpr char GlobalDistanceFieldPageObjectsName[] = "globalDistanceFieldPageObjects";
inline constexpr char GlobalFieldPageObjectsOutputName[] = "globalFieldPageObjectsOutput";
inline constexpr char GlobalFieldSampleInputsName[] = "globalFieldSampleInputs";
inline constexpr char GlobalFieldSampleResultsName[] = "globalFieldSampleResults";
inline constexpr char GlobalDistanceFieldClipmapsName[] = "globalDistanceFieldClipmaps";
inline constexpr char GlobalDistanceFieldPageTableName[] = "globalDistanceFieldPageTable";
// 표본 대조 CS의 묶음 스레드 수다.
inline constexpr uint32 DistanceFieldSampleGroupSize = 64;
// 올리기·page table CS 묶음 스레드 수다.
inline constexpr uint32 SparseVolumeTextureUploadGroupSize = 64;
// 격자 래스터 머티리얼 CS(47.5f절 HV7b1 — UE RasterizeBottomLevelOrthoGridCS, 단일 산란 원문)다.
// 거르기·파라미터는 단일 산란 CS와 같고(격자 값은 HeterogeneousVolume 상수 hvGrid*), 쓰기 버퍼
// slot 0–7이 top·indirection·bottom 할당자·소멸·발광·산란·raster tile·tile 할당자다(R32Uint 읽고
// 쓰기·atomics — 읽기만 하는 tile 둘도 쓰기 slot이다). 묶음은 4³ 스레드이고 간접 dispatch다.
ROCKS_SHADER_TYPE_NAME(HeterogeneousVolumeVoxelGridRasterizeComputeType,
                       "HeterogeneousVolumeVoxelGridRasterizeCompute");
inline constexpr char HeterogeneousVolumeGridTopOutputName[] = "HeterogeneousVolumeGridTopOutput";
inline constexpr char HeterogeneousVolumeGridIndirectionOutputName[] =
    "HeterogeneousVolumeGridIndirectionOutput";
inline constexpr char HeterogeneousVolumeGridBottomAllocatorOutputName[] =
    "HeterogeneousVolumeGridBottomAllocatorOutput";
inline constexpr char HeterogeneousVolumeGridExtinctionOutputName[] =
    "HeterogeneousVolumeGridExtinctionOutput";
inline constexpr char HeterogeneousVolumeGridEmissionOutputName[] =
    "HeterogeneousVolumeGridEmissionOutput";
inline constexpr char HeterogeneousVolumeGridScatteringOutputName[] =
    "HeterogeneousVolumeGridScatteringOutput";
inline constexpr char HeterogeneousVolumeGridRasterTilesOutputName[] =
    "HeterogeneousVolumeGridRasterTilesOutput";
inline constexpr char HeterogeneousVolumeGridRasterTileAllocatorOutputName[] =
    "HeterogeneousVolumeGridRasterTileAllocatorOutput";
// 이종 볼륨 합성 엔진 PS(47.5b절 HV2 — UE HeterogeneousVolumesComposite.usf,
// FullscreenTriangleVertex와 짝): 휘도 타깃을 (휘도, 투과율)로 내고 블렌드가 장면 색에 합성한다.
ROCKS_SHADER_TYPE_NAME(HeterogeneousVolumeComposePixelType, "HeterogeneousVolumeComposePixel");
// 합성 PS가 버퍼 view slot 0으로 읽는 광원 데이터(카메라 기록 — 47.5e절 HV6c1)의 이름이다(slot 1은
// HeterogeneousVolumeShadowAvsmName).
inline constexpr char HeterogeneousVolumeComposeLightDataName[] =
    "heterogeneousVolumeComposeLightData";
// holdout alpha 합성 PS(47.5d절 HV5 — UE HeterogeneousVolumesCompositeCS의 VolumeOpacity 몫, 같은
// 원문)다. 색 쓰기 mask A, One·One으로 alpha에 holdout을 더한다.
ROCKS_SHADER_TYPE_NAME(HeterogeneousVolumeHoldoutComposePixelType,
                       "HeterogeneousVolumeHoldoutComposePixel");
// 업샘플·필터 엔진 CS(47.5d절 HV5 — UE HeterogeneousVolumesUpsampleCS·FilterCS)다. 파라미터는
// HeterogeneousVolumeUpsample(쓰기 slot 0 = heterogeneousVolumeUpsampleTarget)과 root 상수
// HeterogeneousVolumeUpsampleRoot, 묶음은 HeterogeneousVolumeGroupSize² 스레드다.
ROCKS_SHADER_TYPE_NAME(HeterogeneousVolumeUpsampleComputeType,
                       "HeterogeneousVolumeUpsampleCompute");
ROCKS_SHADER_TYPE_NAME(HeterogeneousVolumeFilterComputeType, "HeterogeneousVolumeFilterCompute");
inline constexpr char HeterogeneousVolumeUpsampleTargetName[] = "heterogeneousVolumeUpsampleTarget";
ROCKS_SHADER_TYPE_NAME(VolumetricCloudDepthDownsamplePixelType,
                       "VolumetricCloudDepthDownsamplePixel");
// 1/4 장면 깊이 min/max 엔진 PS 둘(44.5g절 VC8c — UE MinAndMaxDepth·
// MinAndMaxDepthFromMinAndMaxDepth, 출력 RG16Float): 전체 → 1/2와 1/2 → 1/4다.
ROCKS_SHADER_TYPE_NAME(VolumetricCloudDepthMinMaxPixelType, "VolumetricCloudDepthMinMaxPixel");
ROCKS_SHADER_TYPE_NAME(VolumetricCloudDepthMinMaxReducePixelType,
                       "VolumetricCloudDepthMinMaxReducePixel");
ROCKS_SHADER_TYPE_NAME(VolumetricCloudComposePixelType, "VolumetricCloudComposePixel");
// 볼륨 구름 합성의 표본별 판(44.5f절 VC6g — MSAA Forward+ view, 31.9절 RS8b1과 같은 퍼뮤테이션·요구
// 기능)이다.
ROCKS_SHADER_TYPE_NAME(VolumetricCloudComposeMsaaPixelType, "VolumetricCloudComposeMsaaPixel");
// min/max 합성(44.5g절 VC8c — UE FMinMaxDepthAvailable, MSAA와 독립)의 1표본 판과 표본별 판이다.
ROCKS_SHADER_TYPE_NAME(VolumetricCloudComposeMinMaxPixelType, "VolumetricCloudComposeMinMaxPixel");
ROCKS_SHADER_TYPE_NAME(VolumetricCloudComposeMinMaxMsaaPixelType,
                       "VolumetricCloudComposeMinMaxMsaaPixel");
// 한 표본 합성(44.5g절 VC8e1 — UE UpsamplingMode 2, Mode 2·3)의 1표본 판과 표본별 판이다.
ROCKS_SHADER_TYPE_NAME(VolumetricCloudComposeNearestPixelType,
                       "VolumetricCloudComposeNearestPixel");
ROCKS_SHADER_TYPE_NAME(VolumetricCloudComposeNearestMsaaPixelType,
                       "VolumetricCloudComposeNearestMsaaPixel");
// 덮개 합성(44.5g절 VC8e2 — UE OutputAlphaHoldout, Mode 3)의 1표본 판과 표본별 판이다. 합성과 같은
// 파라미터 구조체이고 cloudColor 자리에 R16Float 덮개를 읽어 (0, 0, 0, 덮개)를 낸다.
ROCKS_SHADER_TYPE_NAME(VolumetricCloudComposeHoldoutPixelType,
                       "VolumetricCloudComposeHoldoutPixel");
ROCKS_SHADER_TYPE_NAME(VolumetricCloudComposeHoldoutMsaaPixelType,
                       "VolumetricCloudComposeHoldoutMsaaPixel");
// 볼륨 구름 재구성 엔진 PS(44.5c절 VC3 — Mode 0, 1/4 추적 + history → 1/2, 출력 RGBA16Float·
// RG16Float)다.
ROCKS_SHADER_TYPE_NAME(VolumetricCloudReconstructPixelType, "VolumetricCloudReconstructPixel");
// 재구성 PS의 안개 판(44.5f절 VC6h3 — 늦은 안개 ∧ CVar
// render.volumetric_cloud.apply_fog_late.cloud_on_translucent, 출력에 반투명용 안개 든 RGBA16Float
// 하나를 더한다)이다.
ROCKS_SHADER_TYPE_NAME(VolumetricCloudReconstructFogPixelType,
                       "VolumetricCloudReconstructFogPixel");
// min/max 재구성(44.5g절 VC8c — UE PERMUTATION_CLOUD_MIN_AND_MAX_DEPTH): RT0 색, RT1 깊이
// RGBA16Float, RT2 closest 색이고 안개 판은 RT3에 안개 든 색이다.
ROCKS_SHADER_TYPE_NAME(VolumetricCloudReconstructMinMaxPixelType,
                       "VolumetricCloudReconstructMinMaxPixel");
ROCKS_SHADER_TYPE_NAME(VolumetricCloudReconstructMinMaxFogPixelType,
                       "VolumetricCloudReconstructMinMaxFogPixel");
// Mode 2 재구성(44.5g절 VC8e1 — 추적이 재구성의 1/4, 4 × 4 순환)과 그 안개 판이다. 출력은 기본 판과
// 같다.
ROCKS_SHADER_TYPE_NAME(VolumetricCloudReconstructFullPixelType,
                       "VolumetricCloudReconstructFullPixel");
ROCKS_SHADER_TYPE_NAME(VolumetricCloudReconstructFullFogPixelType,
                       "VolumetricCloudReconstructFullFogPixel");
// 구름 위 고품질 공중 원근 PS와 구름 위 안개 PS(44.5f절 VC6h1 — 엔진 타입, 두 렌더 경로,
// FullscreenTriangleVertex와 짝, 출력 RGBA16Float 추적 크기 또는 장면 색에 One·SrcAlpha)다.
ROCKS_SHADER_TYPE_NAME(VolumetricCloudAerialPerspectivePixelType,
                       "VolumetricCloudAerialPerspectivePixel");
ROCKS_SHADER_TYPE_NAME(VolumetricCloudFogPixelType, "VolumetricCloudFogPixel");
// 볼륨 구름 그림자 맵(44.5d절 VC4): Volume 영역 전용 머티리얼 추적 PS(추적 PS와 같은 거르기·공급 —
// 파라미터는 메시 pass 넷·VolumetricCloudShadow, 출력 RGBA16Float (앞 깊이 km,
// 평균 소멸, 최대 광학 깊이))와 엔진 CS 둘(2×2 축소·1/2 추적 복제 — VolumetricCloudShadowFilter
// 파라미터, 모든 경로)이다.
ROCKS_SHADER_TYPE_NAME(VolumetricCloudShadowPixelType, "VolumetricCloudShadowPixel");
ROCKS_SHADER_TYPE_NAME(VolumetricCloudShadowFilterComputeType,
                       "VolumetricCloudShadowFilterCompute");
ROCKS_SHADER_TYPE_NAME(VolumetricCloudShadowTemporalComputeType,
                       "VolumetricCloudShadowTemporalCompute");
// 구름 sky AO 필터 엔진 CS(44.5e절 VC5b — 위쪽 원뿔 16방향 투과율 모으기, 파라미터
// VolumetricCloudSkyAoFilter root 상수·VolumetricCloudShadowFilter, 모든 경로)다.
ROCKS_SHADER_TYPE_NAME(VolumetricCloudSkyAoFilterComputeType, "VolumetricCloudSkyAoFilterCompute");
// 후처리 사슬(29장 RS6a, 원문 /Engine/Private/PostProcess/ — 엔진 타입, 퍼뮤테이션 없음):
// histogram CS(PostHistogramConstants, 읽기 SceneColor, 쓰기 slot 0 HistogramTarget R32Float),
// 노출 CS(EyeAdaptationConstants, 읽기 Histogram·PreviousExposure, 쓰기 slot 0 ExposureTarget
// RGBA32Float 1×1), tone map PS(PostTonemapConstants, 읽기 SceneColor·Exposure·CombinedLut, VS는
// FullscreenTriangleVertex). LUT를 만드는 CS는 RendererShaders/ColorShaderTypes.h다.
ROCKS_SHADER_TYPE_NAME(PostHistogramComputeType, "PostHistogramCompute");
// histogram CS의 진단 출력 퍼뮤테이션(51.4.6절 PP1f4 — UE USE_DEBUG_OUTPUT, Bool)과 그 쓰기 slot 1
// 이름(R32Float — 센 휘도)이다.
inline constexpr char PostHistogramDebugOutputDefine[] = "POST_HISTOGRAM_DEBUG_OUTPUT";
inline constexpr char PostHistogramDebugTargetName[] = "HistogramDebugTarget";
// illuminance 노출 CS 둘이다(51.4.6절 PP1f4 — UE FSetupExposureIlluminanceCS·
// FCalculateExposureIlluminanceCS): 축소 휘도 CS(모든 경로 — ExposureIlluminanceSetupParameters)와
// 계산 CS(Deferred만, Deferred 조명과 같은 퍼뮤테이션 — ExposureIlluminanceParameters, 공유 상수
// View·TranslucencyLightingVolume). 쓰기 텍스처 slot 0은 각각 illuminanceSetupTarget·
// illuminanceTarget이다.
ROCKS_SHADER_TYPE_NAME(ExposureIlluminanceSetupComputeType, "ExposureIlluminanceSetupCompute");
ROCKS_SHADER_TYPE_NAME(ExposureIlluminanceComputeType, "ExposureIlluminanceCompute");
ROCKS_SHADER_TYPE_NAME(EyeAdaptationComputeType, "EyeAdaptationCompute");
ROCKS_SHADER_TYPE_NAME(PostTonemapPixelType, "PostTonemapPixel");
inline constexpr char PostSceneColorName[] = "SceneColor";
inline constexpr char PostHistogramTargetName[] = "HistogramTarget";
inline constexpr char EyeAdaptationHistogramName[] = "Histogram";
inline constexpr char EyeAdaptationPreviousName[] = "PreviousExposure";
inline constexpr char EyeAdaptationTargetName[] = "ExposureTarget";
inline constexpr char PostExposureName[] = "Exposure";
inline constexpr char PostCombinedLutName[] = "CombinedLut";
// 노출 readback 판 CS(51.4.1절 PP1a — 상수 없음, 읽기 Exposure·AverageLocalExposure, 쓰기 slot 0
// ExposureReadbackTarget RGBA8Unorm 8×1)다.
ROCKS_SHADER_TYPE_NAME(PostExposureReadbackComputeType, "PostExposureReadbackCompute");
inline constexpr char PostExposureReadbackTargetName[] = "ExposureReadbackTarget";
// Basic 노출 CS(51.4.2절 PP1b2 — BasicEyeAdaptationConstants, 읽기 BasicColor·PreviousExposure,
// 쓰기 slot 0 ExposureTarget RGBA32Float 1×1)다.
ROCKS_SHADER_TYPE_NAME(BasicEyeAdaptationComputeType, "BasicEyeAdaptationCompute");
inline constexpr char BasicEyeAdaptationColorName[] = "BasicColor";
// 노출 보정 커브 LUT(노출·Basic 노출 CS)와 미터링 mask(histogram·Basic 노출 CS) 읽기
// 자리다(51.4.2절 PP1b3).
inline constexpr char ExposureCurveLutName[] = "CurveLut";
inline constexpr char ExposureMeterMaskName[] = "MeterMask";
// 지역 노출(51.4.3절 PP1c1): grid CS(LocalExposureGridConstants, 읽기 SceneColor, 쓰기 slot 0
// LocalExposureGridTarget RGBA32Float 3D)와 blurred 입력 log 휘도
// CS(LocalExposureLogLuminanceConstants, 읽기 SceneColor, 쓰기 slot 0 LogLuminanceTarget
// RGBA16Float)다. 노출 CS 둘은 쓰기 slot 1 AverageLocalExposureTarget(RGBA32Float 1×1)과 상수 블록
// LocalExposure(LocalExposureConstants)를 더하고, readback 판 CS는 AverageLocalExposure를 읽는다.
ROCKS_SHADER_TYPE_NAME(LocalExposureGridComputeType, "LocalExposureGridCompute");
ROCKS_SHADER_TYPE_NAME(LocalExposureLogLuminanceComputeType, "LocalExposureLogLuminanceCompute");
inline constexpr char LocalExposureGridTargetName[] = "LocalExposureGridTarget";
inline constexpr char LocalExposureLogLuminanceTargetName[] = "LogLuminanceTarget";
inline constexpr char AverageLocalExposureTargetName[] = "AverageLocalExposureTarget";
inline constexpr char AverageLocalExposureName[] = "AverageLocalExposure";
inline constexpr char LocalExposureBlockName[] = "LocalExposure";
// tone map PS·bloom 축소 CS의 지역 노출 읽기 자리(51.4.3절 PP1c2 — UE 이름)다.
inline constexpr char LocalExposureGridName[] = "LumBilateralGrid";
inline constexpr char BlurredLogLuminanceName[] = "BlurredLogLum";
// exposure fusion(51.4.4절 PP1d): setup CS(LocalExposureFusionSetupConstants, 읽기 SceneColor·
// Exposure, 쓰기 slot 0 FusionExposures·slot 1 FusionWeights RGBA16Float)와 섞기
// CS(LocalExposureFusionBlendConstants, 읽기 FusionExposures·FusionWeights·CoarserExposures·
// PrevResult, 쓰기 slot 0 FusionResult RGBA16Float)다. tone map PS는 ExposureFusion을 더 읽는다.
ROCKS_SHADER_TYPE_NAME(LocalExposureFusionSetupComputeType, "LocalExposureFusionSetupCompute");
ROCKS_SHADER_TYPE_NAME(LocalExposureFusionBlendComputeType, "LocalExposureFusionBlendCompute");
inline constexpr char FusionExposuresName[] = "FusionExposures";
inline constexpr char FusionWeightsName[] = "FusionWeights";
inline constexpr char FusionCoarserExposuresName[] = "CoarserExposures";
inline constexpr char FusionPrevResultName[] = "PrevResult";
inline constexpr char FusionResultName[] = "FusionResult";
inline constexpr char ExposureFusionName[] = "ExposureFusion";
// bloom(29.7절 RS6b): 축소 CS(BloomDownsampleConstants, 읽기 BloomInput·Exposure, 쓰기 slot 0
// BloomTarget RGBA16Float), blur CS(BloomBlurConstants, 읽기 BloomFilter·BloomAdditive, 쓰기 slot 0
// BloomTarget). tone map PS는 Bloom을 더 읽는다.
ROCKS_SHADER_TYPE_NAME(BloomDownsampleComputeType, "BloomDownsampleCompute");
ROCKS_SHADER_TYPE_NAME(BloomBlurComputeType, "BloomBlurCompute");
inline constexpr char BloomTargetName[] = "BloomTarget";
inline constexpr char BloomInputName[] = "BloomInput";
inline constexpr char BloomFilterName[] = "BloomFilter";
inline constexpr char BloomAdditiveName[] = "BloomAdditive";
inline constexpr char PostBloomName[] = "Bloom";
// convolution bloom이 장면 색에 곱할 배율(1×1 — 51.8.11절 PP5c)이다.
inline constexpr char PostBloomApplyName[] = "BloomApply";
// FXAA PS(29.8절 RS6c — PostFxaaConstants, 읽기 LdrColor)·spatial upscale PS(PostUpscaleConstants,
// 읽기 LdrColor). VS는 FullscreenTriangleVertex다.
ROCKS_SHADER_TYPE_NAME(PostFxaaPixelType, "PostFxaaPixel");
ROCKS_SHADER_TYPE_NAME(PostUpscalePixelType, "PostUpscalePixel");
inline constexpr char PostLdrColorName[] = "LdrColor";
// SMAA PS 셋(53.8절 FU8 — PostSmaaConstants)이다. 가장자리는 SceneColor, 가중은 SmaaEdges·SmaaArea,
// 섞기는 LdrColor·SmaaEdges·SmaaWeights를 읽는다. VS는 FullscreenTriangleVertex다.
ROCKS_SHADER_TYPE_NAME(PostSmaaEdgePixelType, "PostSmaaEdgePixel");
ROCKS_SHADER_TYPE_NAME(PostSmaaWeightPixelType, "PostSmaaWeightPixel");
ROCKS_SHADER_TYPE_NAME(PostSmaaBlendPixelType, "PostSmaaBlendPixel");
inline constexpr char SmaaEdgesName[] = "SmaaEdges";
inline constexpr char SmaaWeightsName[] = "SmaaWeights";
inline constexpr char SmaaAreaName[] = "SmaaArea";
// canvas 글자 PS(51.4.5절 PP1e1 — PostCanvasTextConstants, 읽기 LdrColor·MiniFontTexture·
// CanvasLines·CanvasChars)다. VS는 FullscreenTriangleVertex다.
ROCKS_SHADER_TYPE_NAME(PostCanvasTextPixelType, "PostCanvasTextPixel");
inline constexpr char MiniFontTextureName[] = "MiniFontTexture";
inline constexpr char CanvasLinesName[] = "CanvasLines";
inline constexpr char CanvasCharsName[] = "CanvasChars";
// 지역 노출 가시화 PS(51.4.5절 PP1e2 — VisualizeLocalExposureConstants·상수 블록 LocalExposure,
// 읽기 HDRSceneColorTexture·SceneColorTexture·Exposure·LumBilateralGrid·BlurredLogLum·
// ExposureFusionTexture·ExposuresTexture·WeightsTexture — UE 이름)와 가시화 칸 섞기
// PS(VisualizeBufferConstants, 읽기 InputTexture)다. VS는 FullscreenTriangleVertex다.
ROCKS_SHADER_TYPE_NAME(VisualizeLocalExposurePixelType, "VisualizeLocalExposurePixel");
ROCKS_SHADER_TYPE_NAME(VisualizeBufferPixelType, "VisualizeBufferPixel");
inline constexpr char VisualizeHdrSceneColorName[] = "HDRSceneColorTexture";
inline constexpr char VisualizeSceneColorName[] = "SceneColorTexture";
inline constexpr char VisualizeExposureFusionName[] = "ExposureFusionTexture";
inline constexpr char VisualizeExposuresName[] = "ExposuresTexture";
inline constexpr char VisualizeWeightsName[] = "WeightsTexture";
inline constexpr char VisualizeBufferInputName[] = "InputTexture";
// HDR 가시화 PS(51.4.5절 PP1e3 — VisualizeHdrConstants, 읽기
// SceneColorTexture·HDRSceneColorTexture·Exposure·Histogram·MiniFontTexture — UE 이름)와 histogram
// 행 축소 CS(PostHistogramReduceConstants, 읽기 Histogram, 쓰기 slot 0 ReducedHistogram R32Float 64
// × 1)다.
ROCKS_SHADER_TYPE_NAME(VisualizeHdrPixelType, "VisualizeHdrPixel");
ROCKS_SHADER_TYPE_NAME(PostHistogramReduceComputeType, "PostHistogramReduceCompute");
inline constexpr char VisualizeHdrHistogramName[] = "Histogram";
inline constexpr char PostHistogramReducedName[] = "ReducedHistogram";
// HDR 가시화 PS가 읽는 illuminance 휘도(51.4.6절 PP1f4 — 없으면 빈 1×1)다.
inline constexpr char VisualizeHdrIlluminanceName[] = "IlluminanceTexture";
// DOF 가시화 PS(51.5.11절 PP2f — VisualizeDepthOfFieldConstants, 읽기 SceneColorTexture·
// SceneDepthTexture)다.
ROCKS_SHADER_TYPE_NAME(VisualizeDepthOfFieldPixelType, "VisualizeDepthOfFieldPixel");
inline constexpr char VisualizeSceneDepthName[] = "SceneDepthTexture";
// 움직임 가시화 PS 둘(51.6.8절 PP3d·PP3e — 상수 블록 VisualizeMotion, 읽기 SceneDepthTexture·
// SceneVelocityTexture, 재투영은 SceneColorTexture·PreviousColorTexture도)이다.
ROCKS_SHADER_TYPE_NAME(VisualizeMotionBlurPixelType, "VisualizeMotionBlurPixel");
ROCKS_SHADER_TYPE_NAME(VisualizeReprojectionPixelType, "VisualizeReprojectionPixel");
inline constexpr char VisualizeMotionBlockName[] = "VisualizeMotion";
inline constexpr char VisualizeSceneVelocityName[] = "SceneVelocityTexture";
inline constexpr char VisualizePreviousColorName[] = "PreviousColorTexture";
// TAA 뒤 AfterMotionBlur 합성 CS(28.4.2절 RS5c3 — PostTranslucencyComposeConstants, 읽기
// SceneColorInput·TranslucencyColor, 쓰기 slot 0 ComposeTarget RGBA16Float)다.
ROCKS_SHADER_TYPE_NAME(PostTranslucencyComposeComputeType, "PostTranslucencyComposeCompute");
inline constexpr char PostComposeSceneColorName[] = "SceneColorInput";
inline constexpr char PostComposeTranslucencyName[] = "TranslucencyColor";
inline constexpr char PostComposeTargetName[] = "ComposeTarget";
// 분리 반투명 합성 PS(28.4.2절 RS5c3, 원문 /Engine/Private/Translucency/TranslucencyCompose.rsf —
// 엔진 타입, 두 렌더 경로)다. VS는 FullscreenTriangleVertex, 파라미터는 TranslucencyCompose, 출력은
// 새 장면 색이다. MSAA 판 TranslucencyComposeMsaaPixel은 퍼뮤테이션 MSAA_SAMPLE_COUNT {4, 2}, 요구
// 기능 sampleRateShading(표본별), Forward+만, 파라미터 TranslucencyComposeMsaa다.
ROCKS_SHADER_TYPE_NAME(TranslucencyComposePixelType, "TranslucencyComposePixel");
ROCKS_SHADER_TYPE_NAME(TranslucencyComposeMsaaPixelType, "TranslucencyComposeMsaaPixel");
// 분리 반투명 합성 PS의 alpha 통과 판(46.8절 HO5 — primitive alpha holdout view, UE
// bPassthroughAlpha: 출력 a = 장면 색 a)이다. 원문·파라미터·MSAA 판 규칙은 위와 같다.
ROCKS_SHADER_TYPE_NAME(TranslucencyComposePassthroughPixelType,
                       "TranslucencyComposePassthroughPixel");
ROCKS_SHADER_TYPE_NAME(TranslucencyComposePassthroughMsaaPixelType,
                       "TranslucencyComposePassthroughMsaaPixel");
// 반투명 holdout 초기화·합성 PS(46.7절 HO4, 원문
// /Engine/Private/Translucency/TranslucentHoldout.rsf — 엔진 타입, 두 렌더 경로)다. VS는
// FullscreenTriangleVertex, 파라미터는 TranslucentHoldoutInput이다. 표본별 판 *MsaaPixel은
// 퍼뮤테이션 MSAA_SAMPLE_COUNT {4, 2}, 요구 기능 sampleRateShading, Forward+만, 파라미터
// TranslucentHoldoutInputMsaa다.
ROCKS_SHADER_TYPE_NAME(TranslucentHoldoutInitPixelType, "TranslucentHoldoutInitPixel");
ROCKS_SHADER_TYPE_NAME(TranslucentHoldoutInitMsaaPixelType, "TranslucentHoldoutInitMsaaPixel");
ROCKS_SHADER_TYPE_NAME(TranslucentHoldoutComposePixelType, "TranslucentHoldoutComposePixel");
ROCKS_SHADER_TYPE_NAME(TranslucentHoldoutComposeMsaaPixelType,
                       "TranslucentHoldoutComposeMsaaPixel");
// TAA MainUpsampling CS(29.9절 RS6d1 — PostTemporalAAConstants, 읽기 SceneColor·SceneDepth·
// SceneVelocity·History·Exposure·SceneStencil, 쓰기 slot 0 TemporalTarget RGBA16Float)와 group 한
// 변(UE GTemporalAATileSize 8)이다.
ROCKS_SHADER_TYPE_NAME(PostTemporalAAUpsampleComputeType, "PostTemporalAAUpsampleCompute");
// TAA Main CS(29.9절 RS6d2 — 같은 소스·상수·slot, 출력 = render 크기)다.
ROCKS_SHADER_TYPE_NAME(PostTemporalAAMainComputeType, "PostTemporalAAMainCompute");
// 광선 축 TAA CS(40.5h절 LS1c — UE TAA_PASS_CONFIG 4, 같은 원문·상수, 읽기
// SceneColor·SceneDepth·History)다.
ROCKS_SHADER_TYPE_NAME(PostTemporalAALightShaftComputeType, "PostTemporalAALightShaftCompute");
inline constexpr char PostTemporalTargetName[] = "TemporalTarget";
inline constexpr char PostSceneDepthName[] = "SceneDepth";
inline constexpr char PostSceneVelocityName[] = "SceneVelocity";
inline constexpr char PostHistoryName[] = "History";
inline constexpr char PostSceneStencilName[] = "SceneStencil";
inline constexpr uint32 PostTemporalAAGroupSide = 8;
// bloom CS group 한 변이다.
inline constexpr uint32 BloomGroupSide = 8;
// TAA 뒤 AfterMotionBlur 합성 CS group 한 변이다(PostTranslucencyCompose.rsf numthreads).
inline constexpr uint32 PostTranslucencyComposeGroupSide = 8;
// histogram CS group(UE THREADGROUP_SIZEX·Y 8×4)과 thread마다 texel(LOOP_SIZEX·Y 8×8)이다. group
// 하나가 64×32 texel을 맡는다.
inline constexpr uint32 PostHistogramGroupSizeX = 8;
inline constexpr uint32 PostHistogramGroupSizeY = 4;
inline constexpr uint32 PostHistogramLoopSize = 8;
// 노출 CS group(bucket마다 thread 하나)이다.
inline constexpr uint32 EyeAdaptationGroupSize = 64;
// sky atmosphere(28.5절 RS5d2, 원문 /Engine/Private/Sky/SkyAtmosphereLuts.rsf·SkyAtmospherePass.rsf
// — 엔진 타입, 퍼뮤테이션 없음): LUT CS 다섯(파라미터 View·SkyAtmosphere·SkyAtmosphereLuts — 쓰기
// slot 0은 lutTarget 또는 volumeTarget, 먼 하늘빛은 28.8절 RS5g)과 하늘 pass
// PS(View·SkyAtmosphere·SkyAtmospherePass, VS는 FullscreenTriangleVertex, 출력은 SceneColor
// One·SrcAlpha 블렌드)다.
ROCKS_SHADER_TYPE_NAME(SkyTransmittanceLutComputeType, "SkyTransmittanceLutCompute");
ROCKS_SHADER_TYPE_NAME(SkyMultiScatteringLutComputeType, "SkyMultiScatteringLutCompute");
ROCKS_SHADER_TYPE_NAME(SkyViewLutComputeType, "SkyViewLutCompute");
ROCKS_SHADER_TYPE_NAME(SkyAerialPerspectiveVolumeComputeType, "SkyAerialPerspectiveVolumeCompute");
ROCKS_SHADER_TYPE_NAME(SkyDistantLightLutComputeType, "SkyDistantLightLutCompute");
ROCKS_SHADER_TYPE_NAME(SkyAtmospherePixelType, "SkyAtmospherePixel");
// sky atmosphere LUT CS의 쓰기 대상 이름과 group 크기(2D 8×8, AP 4×4×4)다.
inline constexpr char SkyLutTargetName[] = "lutTarget";
inline constexpr char SkyVolumeTargetName[] = "volumeTarget";
inline constexpr uint32 SkyLutGroupSide = 8;
inline constexpr uint32 SkyAerialPerspectiveGroupSide = 4;
ROCKS_SHADER_TYPE_NAME(ShadowDepthPixelType, "ShadowDepthPixel");
ROCKS_SHADER_TYPE_NAME(ShadowDepthPositionOnlyVertexType, "ShadowDepthPositionOnlyVertex");
ROCKS_SHADER_TYPE_NAME(ShadowDepthLinearPixelType, "ShadowDepthLinearPixel");
// 그림자 캐시 복사 PS(43.5c절 BW3a, 원문 /Engine/Private/Shadow/ShadowCacheCopy.rsf — 엔진 타입, 두
// 경로): FullscreenTriangleVertex와 짝, 파라미터 ShadowCacheCopy(루트
// 상수)·ShadowCacheCopyResources, 출력은 atlas 타일의 SV_Depth다.
ROCKS_SHADER_TYPE_NAME(ShadowCacheCopyPixelType, "ShadowCacheCopyPixel");
// illuminance 계 stamp PS(51.4.5절 PP1e4, 원문 /Engine/Private/Deferred/DebugProbes.rsf — 엔진
// 타입, 두 경로 — UE DebugProbes.usf ILLUMINANCEMETER·BASEPASS): FullscreenTriangleVertex와 짝,
// 파라미터 IlluminanceMeterStamp(루트 상수), 출력은 장면 색·GBuffer A·B·C(GBufferD 판은 D도)와
// SV_Depth다.
ROCKS_SHADER_TYPE_NAME(IlluminanceMeterStampPixelType, "IlluminanceMeterStampPixel");
ROCKS_SHADER_TYPE_NAME(IlluminanceMeterStampGBufferDPixelType,
                       "IlluminanceMeterStampGBufferDPixel");
// 엔진 타입(머티리얼 없음, 정점 입력 축만)이다.
ROCKS_SHADER_TYPE_NAME(DepthPositionOnlyVertexType, "DepthPositionOnlyVertex");
ROCKS_SHADER_TYPE_NAME(VelocityPositionOnlyVertexType, "VelocityPositionOnlyVertex");
ROCKS_SHADER_TYPE_NAME(VelocityPositionOnlyPixelType, "VelocityPositionOnlyPixel");
// 머티리얼 velocity(53.5절 FU5 — /Engine/Private/BasePass/VelocityMaterialPass.rsf, UE
// VelocityShader.usf): VelocityMaterialNeeded 머티리얼과 엔진 기본 머티리얼이 메시 정점 입력으로
// 컴파일한다. 반투명 velocity(54.6절)도 이 타입이다.
ROCKS_SHADER_TYPE_NAME(VelocityMaterialVertexType, "VelocityMaterialVertex");
ROCKS_SHADER_TYPE_NAME(VelocityMaterialPixelType, "VelocityMaterialPixel");
// 편집 보기 모드 Wireframe(Renderer 42.5c절 RN6c, 원문 /Engine/Private/BasePass/WireframePass.rsf —
// 엔진 타입, 정점 입력 축)이다. 머티리얼 없는 section을 인스턴스 Wireframe 색으로 그린다.
ROCKS_SHADER_TYPE_NAME(WireframeVertexType, "WireframeVertex");
ROCKS_SHADER_TYPE_NAME(WireframePixelType, "WireframePixel");
// WPO 머티리얼의 Wireframe(원문 /Engine/Private/BasePass/WireframeMaterialPass.rsf — 머티리얼
// 타입, WireframeMaterialNeeded일 때만)이다.
ROCKS_SHADER_TYPE_NAME(WireframeMaterialVertexType, "WireframeMaterialVertex");
ROCKS_SHADER_TYPE_NAME(WireframeMaterialPixelType, "WireframeMaterialPixel");
// 편집 보기 모드 Lightmap Density(Ignis 14.19.3절, 원문
// /Engine/Private/BasePass/LightmapDensityPass.rsf — 엔진 타입, 정점 입력 축, 개발 전용)다.
// 마스크도 WPO도 없는 section을 머티리얼 없이 그린다.
ROCKS_SHADER_TYPE_NAME(LightmapDensityVertexType, "LightmapDensityVertex");
ROCKS_SHADER_TYPE_NAME(LightmapDensityPixelType, "LightmapDensityPixel");
// 마스크나 WPO 머티리얼의 Lightmap Density(원문
// /Engine/Private/BasePass/LightmapDensityMaterialPass.rsf — 머티리얼 타입, 개발 전용,
// LightmapDensityMaterialNeeded일 때만)다. 묶음 완결 검사는 요구하지 않는다.
ROCKS_SHADER_TYPE_NAME(LightmapDensityMaterialVertexType, "LightmapDensityMaterialVertex");
ROCKS_SHADER_TYPE_NAME(LightmapDensityMaterialPixelType, "LightmapDensityMaterialPixel");
// 편집 보기 모드 Stationary Light Overlap의 전체 화면 PS(Ignis 14.19.4절, 원문
// /Engine/Private/Lighting/StationaryLightOverlap.rsf — 엔진 타입, 두 렌더 경로, 개발 전용)다.
// FullscreenTriangleVertex와 짝이고 파라미터는 View·StationaryLightOverlap·root 상수
// StationaryLightOverlapRoot다.
ROCKS_SHADER_TYPE_NAME(StationaryLightOverlapPixelType, "StationaryLightOverlapPixel");
// 편집 hit proxy·선택 깊이(Renderer 49.4·49.5절 SP-RN2, 원문
// /Engine/Private/Editor/HitProxyPass.rsf — 엔진 타입, 정점 입력 축)다. 위치만 그린다:
// HitProxyPixel은 GPU Scene 행 + 1을 RGBA8 byte로, EditorSelectionPixel은 선택 코드를 R8로
// 쓴다(VS는 둘 다 HitProxyVertex).
ROCKS_SHADER_TYPE_NAME(HitProxyVertexType, "HitProxyVertex");
ROCKS_SHADER_TYPE_NAME(HitProxyPixelType, "HitProxyPixel");
ROCKS_SHADER_TYPE_NAME(EditorSelectionPixelType, "EditorSelectionPixel");
// 마스크·양면·WPO·PDO 머티리얼의 hit proxy·선택 깊이(원문
// /Engine/Private/Editor/HitProxyMaterialPass.rsf — 머티리얼 타입, HitProxyMaterialNeeded일
// 때만)다.
ROCKS_SHADER_TYPE_NAME(HitProxyMaterialVertexType, "HitProxyMaterialVertex");
ROCKS_SHADER_TYPE_NAME(HitProxyMaterialPixelType, "HitProxyMaterialPixel");
ROCKS_SHADER_TYPE_NAME(EditorSelectionMaterialPixelType, "EditorSelectionMaterialPixel");
// 지형 component의 grass map이다(55.7절, 원문 /Engine/Private/BasePass/TerrainGrassPass.rsf —
// 머티리얼 타입, Terrain 정점 입력만, TerrainGrassMaterialNeeded일 때만).
ROCKS_SHADER_TYPE_NAME(TerrainGrassVertexType, "TerrainGrassVertex");
ROCKS_SHADER_TYPE_NAME(TerrainGrassPixelType, "TerrainGrassPixel");
// 광선이 맞은 표면의 물리 재질을 그린다(Docs/Design/MaterialSystem 21.6절, 원문
// /Engine/Private/BasePass/SurfaceMaterialTracePass.rsf — 머티리얼 타입, 메시 정점 입력만,
// SurfaceMaterialTraceNeeded일 때만). 엔진 기본 머티리얼에는 없다.
ROCKS_SHADER_TYPE_NAME(SurfaceMaterialTraceVertexType, "SurfaceMaterialTraceVertex");
ROCKS_SHADER_TYPE_NAME(SurfaceMaterialTracePixelType, "SurfaceMaterialTracePixel");
// 머티리얼을 render target에 그린다(Docs/Design/RenderTargetTexture 7장, 원문
// /Engine/Private/BasePass/RenderTargetQuadPass.rsf — 머티리얼 타입, RenderTargetQuad 정점 입력만,
// Surface 영역만).
ROCKS_SHADER_TYPE_NAME(RenderTargetQuadVertexType, "RenderTargetQuadVertex");
ROCKS_SHADER_TYPE_NAME(RenderTargetQuadPixelType, "RenderTargetQuadPixel");
// 편집 picking 모음 CS(49.4절, 원문 /Engine/Private/Editor/EditorPick.rsf — 엔진 타입)다.
// 퍼뮤테이션 EDITOR_PICK_STEP(EditorPickStep 값 — 0 점, 1–5 사각형 지우기·표시·세기·scan·쓰기, 6
// 거부), 파라미터 EditorPickConstants(루트 상수)·EditorPickParameters, 1차원 64 스레드(감싼
// dispatch)다.
ROCKS_SHADER_TYPE_NAME(EditorPickComputeType, "EditorPickCompute");
// 선택 외곽선 합성 PS(49.5절 SP-RN2b, 원문 /Engine/Private/Editor/SelectionOutline.rsf — 엔진
// 타입): FullscreenTriangleVertex와 짝, 파라미터 SelectionOutlineConstants(루트 상수)·
// SelectionOutlineParameters, 출력은 표시 형식이다.
ROCKS_SHADER_TYPE_NAME(SelectionOutlinePixelType, "SelectionOutlinePixel");
// EditorPickCompute 퍼뮤테이션 값(EDITOR_PICK_STEP)이다.
enum class EditorPickStep : uint32 {
    Point = 0,
    RectClear = 1,
    RectMark = 2,
    RectCount = 3,
    RectScan = 4,
    RectWrite = 5,
    Reject = 6
};
inline constexpr uint32 EditorPickStepCount = 7;
// HZB 생성 CS다(22.9.1절 개정 30, 원문 /Engine/Private/Scene/BuildHzb.rsf). 퍼뮤테이션
// HZB_FORMAT(HzbFormat — GLES는 R32f만). 자원은 원문 선언 + 아래 이름(쓰기 slot 0 furthest, 1
// closest), dispatch별 상수는 HzbBuildConstants다.
ROCKS_SHADER_TYPE_NAME(HzbBuildComputeType, "HzbBuildCompute");
// sky light capture CS 넷(30.2절 RS7a1 — SkyLightCapture.rsf, 쓰기 대상 captureTarget·cubeTarget·
// irradianceTarget, group 한 변 8)이다.
ROCKS_SHADER_TYPE_NAME(SkyCaptureComputeType, "SkyCaptureCompute");
ROCKS_SHADER_TYPE_NAME(SkyCubeDownsampleComputeType, "SkyCubeDownsampleCompute");
ROCKS_SHADER_TYPE_NAME(SkyCubeFilterComputeType, "SkyCubeFilterCompute");
ROCKS_SHADER_TYPE_NAME(SkyIrradianceComputeType, "SkyIrradianceCompute");
// 반사 capture CS 둘(30.3절 RS7b2 — 같은 원문·같은 상수 테이블·자원 구조체): face view 장면 색을
// capture cube face mip 0에 옮기고(captureTarget — α·미리 곱하기), cube array를 키울 때 옛 층을
// 복사한다 (cubeTarget).
ROCKS_SHADER_TYPE_NAME(ReflectionCaptureFaceComputeType, "ReflectionCaptureFaceCompute");
ROCKS_SHADER_TYPE_NAME(ReflectionCaptureCopyComputeType, "ReflectionCaptureCopyCompute");
// capture cube의 평균 밝기 CS(30.6.8절 RS7e3 — 같은 원문)다. slot의 자리에 쓴다
// (reflectionBrightnessTarget).
ROCKS_SHADER_TYPE_NAME(ReflectionCaptureBrightnessComputeType,
                       "ReflectionCaptureBrightnessCompute");
// sky 조도 텍스처를 광원 데이터에 넣을 버퍼로 옮기는 CS(30.6.12절 — 같은 원문)다
// (irradianceRowsTarget).
ROCKS_SHADER_TYPE_NAME(SkyIrradianceRowsComputeType, "SkyIrradianceRowsCompute");
// 지정 cube 복사 CS(30.3절 RS7b5b — 같은 원문): 원본 cube를 Z축으로 돌려 capture cube mip 0에
// 쓴다(captureTarget).
ROCKS_SHADER_TYPE_NAME(SkyCubemapCopyComputeType, "SkyCubemapCopyCompute");
// 실시간 sky light capture 구름 합성 PS(44.5f절 VC6d1 — SkyCloudCompose.rsf,
// FullscreenTriangleVertex와 짝): capture cube face mip 0에 저해상도 구름과 아래 반구 단색을
// One·SrcAlpha로 섞는다.
ROCKS_SHADER_TYPE_NAME(SkyCloudComposePixelType, "SkyCloudComposePixel");
inline constexpr char SkyCaptureTargetName[] = "captureTarget";
inline constexpr char SkyCubeTargetName[] = "cubeTarget";
inline constexpr char SkyIrradianceTargetName[] = "irradianceTarget";
inline constexpr char SkyCubeSourceName[] = "cubeSource";
inline constexpr uint32 SkyLightGroupSide = 8;

inline constexpr char HzbFurthestSourceName[] = "HzbFurthestSource";
inline constexpr char HzbClosestSourceName[] = "HzbClosestSource";
inline constexpr char HzbFurthestTargetName[] = "HzbFurthestTarget";
inline constexpr char HzbClosestTargetName[] = "HzbClosestTarget";
// HZB 생성 CS의 group 한 변이다([numthreads(8, 8, 1)]).
inline constexpr uint32 HzbBuildGroupSide = 8;

// light grid CS 넷이다(Renderer 24.4절 RS1c2, 원문 /Engine/Private/Lighting/LightGrid*.rsf).
// 개수·쓰기는 LightGridConstants, scan 둘은 LightGridScanConstants다. 큰 dispatch는
// WrapGroupCount로 감싼다.
ROCKS_SHADER_TYPE_NAME(LightGridCountComputeType, "LightGridCountCompute");
ROCKS_SHADER_TYPE_NAME(LightGridScanGroupComputeType, "LightGridScanGroupCompute");
ROCKS_SHADER_TYPE_NAME(LightGridScanAddComputeType, "LightGridScanAddCompute");
ROCKS_SHADER_TYPE_NAME(LightGridWriteComputeType, "LightGridWriteCompute");
// 목록 넘침 진단 CS다(53.4절 FU4 — LightGridConstants, grid 버퍼 → RGBA8 2×1 판).
ROCKS_SHADER_TYPE_NAME(LightGridFeedbackComputeType, "LightGridFeedbackCompute");
inline constexpr char LightGridFeedbackSourceName[] = "LightGridFeedbackSource";
inline constexpr char LightGridFeedbackTargetName[] = "LightGridFeedbackTarget";

// light grid 자원 이름이다(읽기 Buffer·쓰기 RWBuffer, 모두 typed).
inline constexpr char LightGridCullingName[] = "LightGridCulling";
inline constexpr char LightGridCountsOutName[] = "LightGridCountsOut";
inline constexpr char LightGridCountsName[] = "LightGridCounts";
inline constexpr char LightGridOffsetsName[] = "LightGridOffsets";
inline constexpr char LightGridOutName[] = "LightGridOut";
inline constexpr char LightGridScanInputName[] = "LightGridScanInput";
inline constexpr char LightGridScanOutputName[] = "LightGridScanOutput";
inline constexpr char LightGridScanGroupSumsName[] = "LightGridScanGroupSums";
inline constexpr char LightGridScanGroupOffsetsName[] = "LightGridScanGroupOffsets";
// 셀 판정 CS(셀당 스레드)와 scan CS의 그룹 스레드 수다(scan은 GLES computeGroupInvocations 최소
// 128 안).
inline constexpr uint32 LightGridCellGroupSize = 64;
inline constexpr uint32 LightGridScanGroupSize = 128;

// 인스턴스 occlusion culling·간추리기·간접 인자 CS다(Renderer 27.6절 RS4b, 원문
// /Engine/Private/Scene/InstanceOcclusionCull.rsf·InstanceListSelect.rsf·InstanceListWrite.rsf·
// IndirectArgsBuild.rsf). 판정은 InstanceCullConstants, 나머지는 InstanceListConstants이고 scan은
// light grid scan 타입 둘을 그대로 쓴다. 쓰기 자원은 모두 typed r32ui이고 원자 연산은 없다.
ROCKS_SHADER_TYPE_NAME(InstanceOcclusionCullComputeType, "InstanceOcclusionCullCompute");
ROCKS_SHADER_TYPE_NAME(InstanceListSelectComputeType, "InstanceListSelectCompute");
ROCKS_SHADER_TYPE_NAME(InstanceListWriteComputeType, "InstanceListWriteCompute");
ROCKS_SHADER_TYPE_NAME(IndirectArgsBuildComputeType, "IndirectArgsBuildCompute");

// morph gather CS다(Renderer 38.5c절 RS12c, 원문 /Engine/Private/Skinning/MorphGather.rsf —
// MorphGatherConstants, 퍼뮤테이션 없음, 모든 형식). 읽기 셋은 typed, 쓰기는 typed r32ui이고 원자
// 연산은 없다(정점마다 고정 순서 gather).
ROCKS_SHADER_TYPE_NAME(MorphGatherComputeType, "MorphGatherCompute");
// 천 변형 CS다(Renderer 38.5e절 RS12e, 원문 /Engine/Private/Skinning/ClothDeform.rsf —
// ClothDeformConstants, 퍼뮤테이션 없음, 모든 형식). 읽기 둘은 typed, 쓰기는 typed r32ui이고 원자
// 연산은 없다(정점마다 독립).
ROCKS_SHADER_TYPE_NAME(ClothDeformComputeType, "ClothDeformCompute");
// 볼륨 안개 CS 넷이다(Renderer 40.5b·40.5c절 VF2·VF3, 원문 /Engine/Private/Fog/VolumetricFog.rsf —
// View·Fog·SkyLight 상수와 VolumetricFogParameters, 퍼뮤테이션 없음, 모든 경로).
ROCKS_SHADER_TYPE_NAME(VolumetricFogConservativeDepthComputeType,
                       "VolumetricFogConservativeDepthCompute");
ROCKS_SHADER_TYPE_NAME(VolumetricFogMaterialSetupComputeType, "VolumetricFogMaterialSetupCompute");
ROCKS_SHADER_TYPE_NAME(VolumetricFogLightScatteringComputeType,
                       "VolumetricFogLightScatteringCompute");
ROCKS_SHADER_TYPE_NAME(VolumetricFogFinalIntegrationComputeType,
                       "VolumetricFogFinalIntegrationCompute");

// 단순 요소 VS·PS다(Renderer 39.5a절 RS13a, 원문 /Engine/Private/Utility/SimpleElement.rsf — 정점
// 입력 축 없음, 모든 경로). PS는 Bool 차원 셋이다: SIMPLE_ELEMENT_LINEAR_OUTPUT(bit 0 — 1 = 장면 색
// 선형 출력, 0 = sRGB 부호화 값), SIMPLE_ELEMENT_TEXTURED(bit 1 — sprite, 39.5c절 RS13c:
// SimpleElementTexture·SimpleElementTextureSampler, masked 판정), SIMPLE_ELEMENT_HIT_PROXY(bit 2 —
// 편집 hit proxy id 그대로, 49.8절 SP-RN2c — bit 0과 함께는 컴파일하지 않는다). 정점 속성은
// location 0 Float4 clip, 1 UByte4Unorm 색, 2 Float4 texcoord(u, v, masked 기준, 0)다. DepthPixel은
// 그룹 깊이 pass(39.5f절)의 빈 PS다(퍼뮤테이션 없음).
ROCKS_SHADER_TYPE_NAME(SimpleElementVertexType, "SimpleElementVertex");
ROCKS_SHADER_TYPE_NAME(SimpleElementPixelType, "SimpleElementPixel");
ROCKS_SHADER_TYPE_NAME(SimpleElementDepthPixelType, "SimpleElementDepthPixel");
inline constexpr uint32 SimpleElementLinearOutputPermutation = 1;
inline constexpr uint32 SimpleElementEncodedOutputPermutation = 0;
inline constexpr uint32 SimpleElementTexturedPermutationBit = 2;
inline constexpr uint32 SimpleElementHitProxyPermutationBit = 4;
// 단순 요소 합성 PS다(39.5b절 RS13b, 원문 /Engine/Private/Utility/SimpleElementComposite.rsf —
// SimpleElementCompositeConstants, 장면 깊이 텍스처 SimpleElementSceneDepth). Bool 차원
// SIMPLE_ELEMENT_TEXTURED(bit 0 — sprite)와 SIMPLE_ELEMENT_GROUP_DEPTH(bit 1 — 같은 그룹의 깊이
// SimpleElementGroupDepth보다 뒤인 조각을 버림, 39.5f절)다.
ROCKS_SHADER_TYPE_NAME(SimpleElementCompositePixelType, "SimpleElementCompositePixel");
inline constexpr uint32 SimpleElementCompositeTexturedPermutationBit = 1;
inline constexpr uint32 SimpleElementCompositeGroupDepthPermutationBit = 2;
inline constexpr char SimpleElementSceneDepthName[] = "SimpleElementSceneDepth";
inline constexpr char SimpleElementGroupDepthName[] = "SimpleElementGroupDepth";
inline constexpr char SimpleElementTextureName[] = "SimpleElementTexture";
inline constexpr char SimpleElementTextureSamplerName[] = "SimpleElementTextureSampler";
inline constexpr char MorphOffsetsName[] = "MorphOffsets";
inline constexpr char MorphEntriesName[] = "MorphEntries";
inline constexpr char MorphWeightsName[] = "MorphWeights";
inline constexpr char MorphDeltasOutName[] = "MorphDeltasOut";
// gather CS의 그룹 스레드 수다([numthreads(64, 1, 1)]).
inline constexpr uint32 MorphGatherGroupSize = 64;
inline constexpr char ClothMappingsName[] = "ClothMappings";
inline constexpr char ClothSimDataName[] = "ClothSimData";
inline constexpr char ClothVerticesOutName[] = "ClothVerticesOut";
// 천 변형 CS의 그룹 스레드 수다([numthreads(64, 1, 1)]).
inline constexpr uint32 ClothDeformGroupSize = 64;

inline constexpr char InstanceCullSceneDataName[] = "InstanceCullSceneData";
inline constexpr char InstanceCullCandidatesName[] = "InstanceCullCandidates";
inline constexpr char InstanceCullViewName[] = "InstanceCullView";
inline constexpr char InstanceCullGroupsName[] = "InstanceCullGroups";
inline constexpr char InstanceCullHzbName[] = "InstanceCullHzb";
inline constexpr char InstanceCullFlagsName[] = "InstanceCullFlags";
inline constexpr char InstanceListCandidatesName[] = "InstanceListCandidates";
inline constexpr char InstanceListFlagsName[] = "InstanceListFlags";
inline constexpr char InstanceListSelectedName[] = "InstanceListSelected";
inline constexpr char InstanceListIndicesName[] = "InstanceListIndices";
inline constexpr char InstanceListBatchStartsName[] = "InstanceListBatchStarts";
inline constexpr char InstanceListSelectionName[] = "InstanceListSelection";
inline constexpr char InstanceListPrefixName[] = "InstanceListPrefix";
inline constexpr char InstanceListOutputName[] = "InstanceListOutput";
inline constexpr char IndirectArgsTemplatesName[] = "IndirectArgsTemplates";
inline constexpr char IndirectArgsSelectionName[] = "IndirectArgsSelection";
inline constexpr char IndirectArgsPrefixName[] = "IndirectArgsPrefix";
inline constexpr char IndirectArgsOutputName[] = "IndirectArgsOutput";
// 그룹 스레드 수다(셰이더 [numthreads]와 같다).
inline constexpr uint32 InstanceCullGroupSize = 64;
inline constexpr uint32 InstanceListGroupSize = 128;
inline constexpr uint32 IndirectArgsGroupSize = 64;
// 판정 후보의 늘 보임 비트(WPO 인스턴스 — 27.3절)다. 하위 비트는 GPU Scene 행이다.
inline constexpr uint32 InstanceCullAlwaysVisibleBit = 0x80000000u;
// 간접 인자 template(indexCount, firstIndex, 묶음 시작, 묶음의 항목 수, 항목마다 인스턴스 수)과
// 인자(DrawIndexedIndirectArguments)의 uint 수다.
inline constexpr uint32 IndirectArgsTemplateUints = 5;
inline constexpr uint32 IndirectArgsUints = 5;

// HZB 텍스처 형식 퍼뮤테이션 값이다(HZB_FORMAT — 결정 RA6).
enum class HzbFormat : uint8 {
    R16f,
    R32f
};

inline constexpr uint32 HzbFormatCount = 2;

// sparse volume texture tile 올리기 형식 퍼뮤테이션 값이다(SPARSE_VOLUME_TEXTURE_UPLOAD_FORMAT —
// 48.8절 4, tile 텍스처 형식 순서: R8Unorm·RG8Unorm·RGBA8Unorm(BGRA8Unorm 포함)·R16Float·RG16Float·
// RGBA16Float·R32Float·RG32Float·RGBA32Float·RGB10A2Unorm·RG11B10Ufloat).
enum class SparseVolumeTextureUploadFormat : uint8 {
    R8,
    Rg8,
    Rgba8,
    R16f,
    Rg16f,
    Rgba16f,
    R32f,
    Rg32f,
    Rgba32f,
    Rgb10a2,
    R11g11b10f
};

inline constexpr uint32 SparseVolumeTextureUploadFormatCount = 11;

// 정적 메시 정점 입력 타입이다(21.5절). 이름은 머티리얼 사용 대상 이름(MaterialSchema
// VertexInputUsage "StaticMesh")과 같아 이름 해시가 곧 정점 입력 id다.
ROCKS_SHADER_TYPE_NAME(StaticMeshVertexInputName, "StaticMesh");
// skinned 메시 정점 입력 타입이다(38.5a절 RS12a — 머티리얼 사용 대상 "SkinnedMesh"와 같은 이름).
ROCKS_SHADER_TYPE_NAME(SkinnedMeshVertexInputName, "SkinnedMesh");
// morph target이 있는 skinned 메시 정점 입력 타입이다(38.5c절 RS12c — 사용 대상
// "SkinnedMeshMorph").
ROCKS_SHADER_TYPE_NAME(SkinnedMeshMorphVertexInputName, "SkinnedMeshMorph");
// 천 섹션 skinned 메시 정점 입력 타입이다(38.5e절 RS12e — 사용 대상 "SkinnedMeshCloth").
ROCKS_SHADER_TYPE_NAME(SkinnedMeshClothVertexInputName, "SkinnedMeshCloth");
// 지형 정점 입력 타입이다(45.2.4·45.2.8절 TNR1b2 — 사용 대상 "Terrain", UE
// FLandscapeVertexFactory).
ROCKS_SHADER_TYPE_NAME(TerrainVertexInputName, "Terrain");
// 입자 sprite 정점 입력 타입이다(53.13절 FU13 — 사용 대상 "PlumeSprite", UE
// FNiagaraSpriteVertexFactory). 머티리얼 pass만 있다: 카메라를 보고 도는 정점이라 위치 전용
// 셰이더로 그리지 않는다.
ROCKS_SHADER_TYPE_NAME(PlumeSpriteVertexInputName, "PlumeSprite");
// 입자 ribbon 정점 입력 타입이다(53.13b절 FU13b — 사용 대상 "PlumeRibbon", UE
// FNiagaraRibbonVertexFactory). pass 규칙은 PlumeSprite와 같다.
ROCKS_SHADER_TYPE_NAME(PlumeRibbonVertexInputName, "PlumeRibbon");
// 입자 mesh 정점 입력 타입이다(53.13c절 FU13c — 사용 대상 "PlumeMesh", UE
// FNiagaraMeshVertexFactory). pass 규칙은 PlumeSprite와 같다.
ROCKS_SHADER_TYPE_NAME(PlumeMeshVertexInputName, "PlumeMesh");
// Polyte 정점 입력 타입이다(Docs/Design/Polyte 6.2.3절 — 사용 대상 "Polyte", UE
// FNaniteVertexFactory). GBuffer base pass만 있고 D3D12·Vulkan만 컴파일한다. 메시를 그리지 않고
// visibility buffer에서 표면을 되찾는다.
ROCKS_SHADER_TYPE_NAME(PolyteVertexInputName, "Polyte");
// 스플라인 메시 정점 입력 타입이다(56.5절 — 사용 대상 "SplineMesh", UE FSplineMeshVertexFactory).
// 재질 voxel화와 Radia 카드 캡처가 없다.
ROCKS_SHADER_TYPE_NAME(SplineMeshVertexInputName, "SplineMesh");
// render target을 덮는 사각형의 정점 입력 타입이다(Docs/Design/RenderTargetTexture 7.3절 — 사용
// 대상 "RenderTargetQuad"). RenderTargetQuad pass만 있다.
ROCKS_SHADER_TYPE_NAME(RenderTargetQuadVertexInputName, "RenderTargetQuad");

// shading model 하나의 집합 비트(1u << 번호 — 머티리얼 생성 정의 MATERIAL_SHADING_MODELS와 같은
// 배치)다.
constexpr uint32 ShadingModelBit(ShadingModel model) noexcept {
    return 1u << static_cast<uint32>(model);
}

// GBuffer D(custom data)를 쓰는 shading model 집합이다(32.3절 RS9a1, 32.6.5절 RS9b1b3 — 셰이더 공용
// 정의 Shared/ShadingModelDefinitions.h SHADINGMODEL_CUSTOM_DATA_MASK와 같다, Renderer가
// static_assert로 대조).
inline constexpr uint32 GBufferCustomDataShadingModels =
    ShadingModelBit(ShadingModel::Subsurface) | ShadingModelBit(ShadingModel::ClearCoat) |
    ShadingModelBit(ShadingModel::SubsurfaceProfile) |
    ShadingModelBit(ShadingModel::TwoSidedFoliage) | ShadingModelBit(ShadingModel::Cloth) |
    ShadingModelBit(ShadingModel::Eye) | ShadingModelBit(ShadingModel::Hair) |
    ShadingModelBit(ShadingModel::Toon);
// SSS 투과 그림자를 받는 shading model 집합이다(SHADINGMODEL_SUBSURFACE_SHADOW_MASK와 같다 — Eye는
// density 1, 32.10절 RS9b5a).
inline constexpr uint32 SubsurfaceShadowShadingModels =
    ShadingModelBit(ShadingModel::Subsurface) | ShadingModelBit(ShadingModel::TwoSidedFoliage) |
    ShadingModelBit(ShadingModel::Eye) | ShadingModelBit(ShadingModel::Hair);
// GBuffer D를 쓰는 GBuffer base pass의 색 타깃 수(SceneColor·A·B·C·D — MRT 5)다.
inline constexpr uint32 GBufferPassTargetsWithCustomData = 5;
// 구운 그림자 mask(GBuffer E)까지 쓰는 GBuffer base pass의 색 타깃 수다(Renderer 30.6.7절 RS7e2b).
// 형식이 이보다 적으면 라이트맵 정책의 PS도 E를 쓰지 않는다(GBufferPass.rsf GBUFFER_PASS_WRITES_E).
inline constexpr uint32 GBufferPassTargetsWithStaticShadow = 6;

// 렌더러가 지원하는 shading model 집합 비트(1u << ShadingModel)다. RS0은 Unlit만이고 RS1이
// DefaultLit을, RS9a1(32.3절)이 GBuffer D 모델 넷(Subsurface·ClearCoat·TwoSidedFoliage·Cloth)을,
// RS9b1b3(32.6.5절)이 SubsurfaceProfile을 더한다(21.4절).
// RS9d2(32.12절)가 ThinTranslucent(투명 전용 — GBuffer에 오지 않는다)를, RS9d3a(32.13절)가
// SingleLayerWater(물 pass 전용)를 더한다. ToonShading TO3이 Toon을 더한다.
inline constexpr uint32 RendererSupportedShadingModels =
    ShadingModelBit(ShadingModel::Unlit) | ShadingModelBit(ShadingModel::DefaultLit) |
    GBufferCustomDataShadingModels | ShadingModelBit(ShadingModel::ThinTranslucent) |
    ShadingModelBit(ShadingModel::SingleLayerWater);

// GBuffer base pass 타입(GBufferVertex·GBufferPixel)을 이 형식에서 컴파일하는가의 형식
// 조건이다(32.3절 RS9a1 — 결정 RN4): 머티리얼이 GBuffer D 모델을 가지면 형식의 색 타깃 상한이 5
// 이상이어야 한다. 아니면 (GLES MRT 4) 그 머티리얼은 Forward+ view에서만 그린다 — 런타임 Deferred
// view는 Error와 함께 뺀다.
ROCKS_RENDERERSHADERS_API bool
GBufferPassFitsFormat(const material::MaterialShaderTraitsFixed& traits,
                      const shader::ShaderFormatFacts& format) noexcept;

// 머티리얼 단위 지원 판정이다(21.4절): Surface는 Opaque·Masked·투명 블렌드이고 shading model이 0이
// 아니며 RendererSupportedShadingModels의 부분집합, DeferredDecal은 블렌드·shading model과 무관
// (30.5절 개정 133 — desc가 블렌드를 바꾸고 DefaultLit 고정), 둘 다 형식 등급 ≥ minimumTier. 메시
// pass 타입은 이 판정에 더해 Surface 영역만 컴파일한다. 엔진 기본 머티리얼도 이 판정을 만족해야
// 한다(어기면 셰이더 라이브러리 단계의 Inconsistent).
ROCKS_RENDERERSHADERS_API bool
RendererSupportsMaterial(const material::MaterialShaderTraitsFixed& traits,
                         const shader::ShaderFormatFacts& format) noexcept;

// pass 타입별 판정이다(21.4절). 지원 머티리얼이 아니면 늘 false다.
// DepthPassVertex: WPO·PDO·마스크 가운데 하나라도 쓴다(아니면 DepthPositionOnlyVertex가 그린다).
ROCKS_RENDERERSHADERS_API bool
DepthPassVertexNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept;
// 불투명·Masked section을 머티리얼 velocity(VelocityMaterialVertex·VelocityMaterialPixel)로
// 그리는가다(53.5절 FU5): DepthPassVertexNeeded이거나 temporal 반응성(54.6절 TS5a) 또는 motion
// vector offset(54.7절 TS5b)을 낸다. 물과 하늘은 velocity가 없다.
ROCKS_RENDERERSHADERS_API bool
OpaqueMaterialVelocityNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept;
// 그 가운데 motion vector offset도 쓰는 pass(MeshPass::MotionVectorOffset — 54.7절 TS5b)에
// 그리는가다.
ROCKS_RENDERERSHADERS_API bool
MotionVectorOffsetPassNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept;
// Polyte로 그린 section의 velocity를 머티리얼 셰이더로 쓰는가다(Docs/Design/Polyte 6.1.2절): 위
// 조건에 들지만 마스크뿐이면 아니다(래스터가 이미 버렸다).
ROCKS_RENDERERSHADERS_API bool
PolyteMaterialVelocityNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept;
// Polyte 그림자를 머티리얼 셰이더로 그리는가다(Docs/Design/Polyte 5.8.2절): WPO나 마스크를 쓴다.
// 그림자는 PDO를 쓰지 않는다.
ROCKS_RENDERERSHADERS_API bool
PolyteMaterialShadowNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept;
// 반투명 velocity pass(깊이와 velocity를 함께 쓴다 — 54.6절 TS5a)에 그리는가다: 투명 블렌드이고
// 머티리얼이 켰다(writesVelocity).
ROCKS_RENDERERSHADERS_API bool
TranslucentVelocityPassNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept;
// 위 둘 가운데 하나다 — VelocityMaterialVertex·VelocityMaterialPixel 타입의 컴파일 조건.
ROCKS_RENDERERSHADERS_API bool
VelocityMaterialNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept;
// 투명 블렌드(Translucent·Additive·Modulate·AlphaComposite — 28.3절, AlphaHoldout — 46.7절
// HO4)인가다. 투명 머티리얼은 투명 pass 타입만 갖고 depth·base·그림자 pass 타입은 갖지 않는다.
ROCKS_RENDERERSHADERS_API bool
TranslucentPassNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept;
// 볼륨 조명 투명 pass가 있는가다(Renderer 52.12절 TLV6a — 투명 pass 조건 ∧ 반투명 조명 방식이
// Surface ForwardShading 밖 — Volumetric NonDirectional·Directional·PerVertex 둘(TLV6b1)·Surface
// TranslucencyVolume; 번역이 lit 반투명 밖은 SurfacePerPixelLighting으로 둔다).
ROCKS_RENDERERSHADERS_API bool
TranslucentVolumePassNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept;
// 구운 정적 조명을 받는 pass가 있는가다(30.6.4절 RS7e1·30.7절 RS7e5b — Surface 영역, 하늘이 아니고
// Unlit 하나뿐이 아닌 shading model). 참인 머티리얼만 라이트맵·볼륨 정책으로 그린다.
ROCKS_RENDERERSHADERS_API bool
StaticLightingPassNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept;
// 보통 메시로 그릴 때 라이트맵 정책을 쓰는 정점 입력인가다(StaticMesh·SplineMesh — RenderData
// CanHaveLightmap과 같은 물체다). 인스턴스 묶음은 라이트맵 없이 StaticMesh 입력으로 그린다.
ROCKS_RENDERERSHADERS_API bool
HasLightmapPolicy(shader::VertexInputTypeId vertexInputType) noexcept;

// 정적 조명 정책 퍼뮤테이션이 있는 pass다. GBuffer는 다층 저장의 base pass도 포함한다.
enum class StaticLightingPass : uint8 {
    ForwardOpaque,
    GBuffer,
    Translucent,
    TranslucentVolume,
    SingleLayerWater
};

// 이 pass의 화소 셰이더에 구운 조명 텍스처를 묶을 자리가 있는 형식인가다(30.7.9절 RL18). 텍스처
// 상한이 16장인 형식(GLES)에서 TranslucentPass와 지형의 ForwardOpaque는 조명 자원만으로
// 자리가 거의 차서 거짓이고, 정책 없이 그린다.
ROCKS_RENDERERSHADERS_API bool
StaticLightingPassFitsFormat(StaticLightingPass pass, shader::VertexInputTypeId vertexInputType,
                             const shader::ShaderFormatFacts& format) noexcept;
// 이 조합의 정적 조명 정책 퍼뮤테이션을 컴파일하는가다. 셰이더 거르기, 묶음 완결 검사, 렌더러가
// 여는 조건이 모두 이 함수다. 정책 없음은 늘 참이다. 라이트맵은 HasLightmapPolicy인
// 입력과 GBuffer pass의 Polyte만(30.8.3절 RS7e6), 볼륨은 메시와 입자의 정점 입력 모두, 불투명
// pass의 지형, GBuffer pass의 Polyte가 받는다(30.7.7절 RS7e5d·30.7.13절 RS7e5f).
//
// 예: StaticLightingPolicyNeeded(StaticLightingPass::GBuffer, StaticLightingPolicy::Volume, traits,
//                                TerrainVertexInputName.hash, library.Facts())
ROCKS_RENDERERSHADERS_API bool
StaticLightingPolicyNeeded(StaticLightingPass pass, StaticLightingPolicy policy,
                           const material::MaterialShaderTraitsFixed& traits,
                           shader::VertexInputTypeId vertexInputType,
                           const shader::ShaderFormatFacts& format) noexcept;
// 굴절 누적 pass가 있는가다(투명 pass 조건 ∧ usesDistortion — 28.4절).
ROCKS_RENDERERSHADERS_API bool
DistortionPassNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept;
// Radia의 앞층 반사를 받는 반투명인가다(37.5r절 4.1): 투명 pass 조건 ∧ 머티리얼이 끄지 않았다 ∧
// 픽셀 단위 표면 조명 ∧ 조명을 받는 모델이 있다 ∧ 모션 블러 뒤에 그리지 않는다.
ROCKS_RENDERERSHADERS_API bool
RadiaFrontLayerPassNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept;
// 물 pass 머티리얼인가다(32.13절 RS9d3a — Surface 영역, 불투명·Masked, 단일 모델 SingleLayerWater):
// 물 머티리얼은 물 pass 타입만 갖고 base·depth prepass·velocity pass 타입은 갖지 않는다(그림자는
// 갖는다 — UE와 같다).
ROCKS_RENDERERSHADERS_API bool
SingleLayerWaterPassNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept;
// 하늘 section(Renderer 53.2절 FU2 — UE Material.IsSky())이다. 셰이더는 base pass 것 그대로다.
ROCKS_RENDERERSHADERS_API bool
SkyPassNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept;
// WireframeMaterialVertex·WireframeMaterialPixel: Surface 영역이고 WPO를 쓴다(Renderer 42.5c절 RN6c
// — UE는 위치를 바꾸는 머티리얼만 원래 머티리얼로 그린다, PrimitiveDrawingUtils.cpp:1640–1650).
// 블렌드와 무관하다(투명·물 section도 Wireframe 항목을 갖는다).
ROCKS_RENDERERSHADERS_API bool
WireframeMaterialNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept;
// LightmapDensityMaterialVertex·LightmapDensityMaterialPixel: base pass가 그리는 Surface
// 머티리얼이고 마스크나 WPO를 쓴다(Ignis 14.19.3절 — UE LightMapDensityRendering.cpp:266–290).
ROCKS_RENDERERSHADERS_API bool
LightmapDensityMaterialNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept;
// RayVertexDeformCompute: Surface 영역이고 WPO를 쓴다(Docs/Design/RayScene 4.7절). 나머지
// 머티리얼의 섹션은 엔진 기본 머티리얼의 셰이더로 위치를 만든다.
ROCKS_RENDERERSHADERS_API bool
RayVertexDeformNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept;
// RayOpacityCompute: Surface 영역이고 opacity mask를 쓴다(Docs/Design/RayScene 8.2절).
ROCKS_RENDERERSHADERS_API bool
RayOpacityNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept;
// 같은 CS가 반투명 머티리얼의 투과를 구한다(10.13.4절). 가리는 것이 없는 Additive는 빼고, 히트의
// 머티리얼을 쿠킹하는 형식(rayHitMaterials)에만 있다.
ROCKS_RENDERERSHADERS_API bool
RayTransmissionNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept;
// RayHitSurfaceCompute: Surface 영역이고 하늘이 아니다(Docs/Design/RayScene 8.3.3절과 10.13.1절).
// 물은 경로 추적의 광선만 맞는다(10.14.6절).
ROCKS_RENDERERSHADERS_API bool
RayHitSurfaceNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept;
// HitProxyMaterial*·EditorSelectionMaterialPixel: Surface 영역이고 마스크·양면·WPO·PDO 가운데
// 하나다(Renderer 49.4절 SP-RN2a — UE TryAddMeshBatch: 모든 픽셀을 쓰고 양면이 아니고 위치를 바꾸지
// 않는 머티리얼은 기본 머티리얼로 그린다, SceneHitProxyRendering.cpp:840–884). 블렌드와 무관하다.
ROCKS_RENDERERSHADERS_API bool
HitProxyMaterialNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept;
// TerrainGrass*: Surface 영역이고 GrassWeight 출력이 있다(Renderer 55.7절).
ROCKS_RENDERERSHADERS_API bool
TerrainGrassMaterialNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept;
// SurfaceMaterialTrace*: Surface 영역이고 RenderTracePhysicalMaterial 출력이 있다(MaterialSystem
// 21.6절).
ROCKS_RENDERERSHADERS_API bool
SurfaceMaterialTraceNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept;
// RuntimeVirtualTexture*: Surface 영역이고 RuntimeVirtualTextureOutput 노드에 연결한 출력이 있거나
// 엔진 기본 머티리얼이다(Docs/Design/VirtualTexture 6.3절). PS는 출력마다 더 거른다
// (RendererShaders/VirtualTextureShaderTypes.h RuntimeVirtualTexturePassOutputs).
ROCKS_RENDERERSHADERS_API bool
RuntimeVirtualTexturePassNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept;
// RuntimeVirtualTexturePixel의 퍼뮤테이션(RuntimeVirtualTexturePassOutput)마다다: 머티리얼이 그
// 출력을 하나라도 낸다. 엔진 기본 머티리얼은 표면의 값으로 모두 낸다.
ROCKS_RENDERERSHADERS_API bool
RuntimeVirtualTexturePixelNeeded(const material::MaterialShaderTraitsFixed& traits,
                                 uint32 permutationId) noexcept;

// 이 머티리얼의 픽셀 셰이더에 피드백을 적는 퍼뮤테이션이
// 있는가다(Docs/Design/VirtualTexture 7.8절): 가상 텍스처를 읽고, 형식이 픽셀 단계의 저장 이미지를
// 지원한다. 장치에 그 기능이 없으면 렌더러가 적지 않는 쪽을 쓴다.
ROCKS_RENDERERSHADERS_API bool
VirtualTextureFeedbackPassNeeded(const material::MaterialShaderTraitsFixed& traits,
                                 const shader::ShaderFormatFacts& format) noexcept;
// DepthPassPixel: 마스크 또는 PDO를 쓴다.
ROCKS_RENDERERSHADERS_API bool
DepthPassPixelNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept;

// custom depth에 그릴 수 있는가다(Renderer 51.9.5절 PP6b — UE FCustomDepthPassMeshProcessor):
// Surface 영역이고, 반투명 블렌드면 translucentCustomDepthWrites를 켰다.
ROCKS_RENDERERSHADERS_API bool
CustomDepthPassNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept;
// custom depth를 머티리얼 depth 셰이더(DepthPassVertex)로 그리는가다: 그릴 수 있고 WPO·PDO·마스크
// 가운데 하나를 쓰거나 반투명이다. 거짓이면 엔진 위치 전용 depth다. DepthPassVertexNeeded를
// 포함한다(물·반투명이 더해진다) — DepthPassVertex 타입의 컴파일 조건이다.
ROCKS_RENDERERSHADERS_API bool
CustomDepthMaterialNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept;
// 그 가운데 픽셀이 머티리얼 값을 읽는가(마스크·PDO·반투명)다 — DepthPassPixel 타입의 컴파일 조건.
ROCKS_RENDERERSHADERS_API bool
CustomDepthPixelNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept;

// decal PS 타입마다의 stage 판정이다(30.5절 개정 136 — DeferredDecal 영역이고 그 stage가 블렌드
// desc에 있을 때: Renderer/DecalRendering.h ComputeDecalBlendDesc와 같은 규칙, 시험이 대조한다).
// Deferred GBuffer: base color·법선(AlphaComposite 아님)·roughness·emissive 중 하나. DBuffer: 앞의
// 표면 셋 중 하나. Emissive: emissive. AO: AO.
ROCKS_RENDERERSHADERS_API bool
DeferredDecalPassNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept;
ROCKS_RENDERERSHADERS_API bool
DBufferDecalPassNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept;
ROCKS_RENDERERSHADERS_API bool
DecalEmissivePassNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept;
ROCKS_RENDERERSHADERS_API bool
DecalAmbientOcclusionPassNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept;
// 광선이 맞은 자리에 쌓는 CS(Docs/Design/RayScene 10.15.3절)의 판정이다: DBuffer의 표면 셋이나
// emissive 가운데 하나를 쓴다.
ROCKS_RENDERERSHADERS_API bool
RayDecalPassNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept;

// 광원 함수 atlas PS를 컴파일하는가다(32.14.7절 RS9e4 — LightFunction 영역이고 번역 결과가 atlas
// 호환, UE MaterialIsLightFunctionAtlasCompatible).
ROCKS_RENDERERSHADERS_API bool
LightFunctionAtlasPassNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept;

// 후처리 머티리얼 PS를 컴파일하는가다(51.9.6절 PP6c — PostProcess 영역, UE MD_PostProcess).
ROCKS_RENDERERSHADERS_API bool
PostMaterialPassNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept;

// 볼륨 머티리얼 voxel화 PS를 컴파일하는가다(40.5i절 VF5 — Volume 영역, UE MD_Volume).
ROCKS_RENDERERSHADERS_API bool
VolumetricFogVoxelizePassNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept;

// 볼륨 구름 추적 PS를 컴파일하는가다(44.5b절 VC2 — Volume 영역. 주의: UE는 사용 플래그
// bUsedWithVolumetricCloud로 더 거른다 — Rocks 사용 대상에 pass 사용 대상이 없다).
ROCKS_RENDERERSHADERS_API bool
VolumetricCloudTracePassNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept;

// 이종 볼륨 단일 산란 CS를 컴파일하는가다(47.5b절 HV2 — Volume 영역. 주의: UE는 사용 플래그
// bUsedWithHeterogeneousVolumes로 더 거른다 — Rocks 머티리얼에는 사용 체계가 아직 없다, 47.2절).
ROCKS_RENDERERSHADERS_API bool
HeterogeneousVolumePassNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept;

// 그림자 depth를 머티리얼 셰이더로 그려야 하는가(Renderer 26.5절 — UE ShadowDepthRendering.cpp:
// 2190–2193: 위치를 바꾸는 머티리얼(MaterialModifiesMeshPosition — WPO·PDO,
// HLSLMaterialTranslator.cpp:1730) 또는 모든 화소를 쓰지 않는 머티리얼(마스크)). 그림자 depth 값에
// PDO는 적용하지 않는다(UE ShadowDepthPixelShader도 적용하지 않는다).
ROCKS_RENDERERSHADERS_API bool
ShadowDepthMaterialNeeded(const material::MaterialShaderTraitsFixed& traits) noexcept;

// 이 정점 입력으로 그릴 때 pass를 고르는 traits다(53.13절 FU13). 입자 입력은 정점이 view마다
// 달라 usesWpo가 켜진 머티리얼처럼 depth·velocity·그림자·hit proxy·Wireframe을 모두 머티리얼 pass로
// 그린다(UE RendersPrimitivesAsCameraFacing). 변위는 Polyte만 한다: 그 입력에서는 정점을 움직이는
// 머티리얼처럼 그리고 pixel depth offset은 쓰지 않으며(Docs/Design/Polyte 9.4절), 다른 입력에서는
// usesDisplacement가 꺼진다. 셰이더 거르기, 묶음 판정, 렌더러가 여는 pass가 이 함수를 같이 쓴다.
ROCKS_RENDERERSHADERS_API material::MaterialShaderTraitsFixed
MaterialTraitsForVertexInput(const material::MaterialShaderTraitsFixed& traits,
                             shader::VertexInputTypeId vertexInputType) noexcept;

// 머티리얼 묶음 판정이다(23.3절 RS0b1).
enum class MaterialBundleState : uint8 {
    // 집합의 쿠킹 렌더 경로마다 base pass 둘과 traits가 요구하는 depth pass 타입이 있다.
    Complete,
    // 요구하는 pass 타입이 빠졌다(머티리얼 단위 대체 — 23.6절).
    Incomplete
};

// Project 셰이더 집합에서 머티리얼 묶음(bundleId)의 정점 입력 vertexInputType 조합을 판정한다:
// 집합 라이브러리의 렌더 경로(형식 사실 renderPaths — 25.2절)마다 그 경로의 base pass 둘
// (ForwardPlus면 ForwardOpaqueVertex·ForwardOpaquePixel, Deferred면 GBufferVertex·GBufferPixel)은
// 늘, DepthPassVertex·DepthPassPixel은 traits가 요구할
// 때(DepthPassVertexNeeded·DepthPassPixelNeeded)만 있어야 한다. 쿠킹이 거른 조합(traits가 요구하지
// 않는 pass)은 판정에 들지 않는다. 엔진 기본 머티리얼(traits.engineDefaultMaterial)은 집합의
// 경로에서 쓰이는 머티리얼 pass 타입 모두를 요구한다(21.4절 — 대체 대상이 어떤 pass든 그린다).
// base pass 둘과 투명·물 pass는 형식 사실 staticLighting이 참이고 StaticLightingPassNeeded면 그
// 정점 입력이 받는 정적 조명 정책(StaticLightingPolicy) 퍼뮤테이션도 모두 있어야 한다(30.6.4절
// RS7e1·30.6.10절 RS7e4c). 가상 텍스처를 읽는 머티리얼은 그 조합마다 피드백을 적는 PS도 있어야
// 한다(VirtualTexture 7.8절). 가상 텍스처의 페이지를 그리는 PS는 머티리얼이 내는 출력의
// 퍼뮤테이션마다 있어야 한다(VirtualTexture 6.3절). 다른 타입은 퍼뮤테이션 0만 본다.
//
// 사용 예(렌더러가 머티리얼을 테이블에 넣을 때):
//   if (render::MaterialBundlePasses(*project, bundle, StaticMeshVertexInputName.hash, traits) !=
//       render::MaterialBundleState::Complete) { /* 대체 */ }
ROCKS_RENDERERSHADERS_API MaterialBundleState MaterialBundlePasses(
    const ShaderSet& set, uint64 bundleId, shader::VertexInputTypeId vertexInputType,
    const material::MaterialShaderTraitsFixed& traits) noexcept;

// 묶음이 Polyte로 그릴 셰이더를 다 가졌는가다(Docs/Design/Polyte 6.2.3절): 집합의 Deferred 경로마다
// 그 base pass 둘의 Polyte 판이 있어야 하고, 머티리얼이 필요로 하면 머티리얼 래스터 둘과 velocity
// 둘도, 정적 조명을 쿠킹하는 형식이면 base pass의 볼륨 정책도 있어야 한다. Deferred 경로나 Polyte
// 형식이 없으면 거짓이다. 거짓인 머티리얼을 쓰는 인스턴스는 대체 메시로 그린다. 쿠킹 profile이
// Polyte를 켜지 않은 묶음이 그렇다.
ROCKS_RENDERERSHADERS_API bool
MaterialHasPolytePasses(const ShaderSet& set, uint64 bundleId,
                        const material::MaterialShaderTraitsFixed& traits) noexcept;

// 이 머티리얼을 render target에 그릴 수 있는 종류인가다(Docs/Design/RenderTargetTexture 7.2절):
// Surface는 RendererSupportsMaterial과 같고, UserInterface는 형식 등급과 블렌드를 본다. 다른 영역과
// 엔진 기본 머티리얼은 아니다. 셰이더가 있는지는 보지 않는다.
ROCKS_RENDERERSHADERS_API bool
RenderTargetDrawSupported(const material::MaterialShaderTraitsFixed& traits,
                          const shader::ShaderFormatFacts& format) noexcept;

// 묶음이 머티리얼을 render target에 그릴 셰이더를 가졌는가다. Surface는 RenderTargetQuad 정점
// 입력의 pass(머티리얼의 Usage에 그 이름을 넣은 때만 쿠킹된다), UserInterface는 UI 머티리얼 pass의
// 사각형 모양(이 영역은 늘 쿠킹된다)을 본다. RenderTargetDrawSupported가 거짓이면 거짓이다.
ROCKS_RENDERERSHADERS_API bool
MaterialHasRenderTargetDrawPasses(const ShaderSet& set, uint64 bundleId,
                                  const material::MaterialShaderTraitsFixed& traits) noexcept;

// 등록할 셰이더 타입 desc 목록이다(정적 수명).
ROCKS_RENDERERSHADERS_API Span<const shader::ShaderTypeDesc* const> RendererShaderTypes() noexcept;

// 등록할 정점 입력 타입 목록이다(정적 수명). 차례는 StaticMesh·SkinnedMesh·SkinnedMeshMorph·
// SkinnedMeshCloth·Terrain·PlumeSprite·PlumeRibbon·PlumeMesh·Polyte·
// SplineMesh다.
ROCKS_RENDERERSHADERS_API Span<const shader::ShaderVertexInputType>
RendererVertexInputTypes() noexcept;

// 렌더러 공유 상수 slot 선언이다(Renderer 22.8절 — RS0은 View·Scene, 수명 PerFrame, 정적 수명).
// Renderer 모듈 Startup이 EngineShaderHost 테이블에 등록한다.
ROCKS_RENDERERSHADERS_API Span<const SharedConstantSlotDesc> RendererSharedConstantSlots() noexcept;

} // namespace rocks::render

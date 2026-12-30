#pragma once

#include "ForwardLightingReference.h"

#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/Allocator.h>
#include <GraphicsTypes/PixelFormat.h>
#include <MaterialSchema/SubsurfaceProfileSettings.h>
#include <RenderData/RenderLightDesc.h>
#include <Renderer/RenderView.h>
#include <Renderer/ScreenSpaceReflectionsTemporal.h>
#include <Renderer/ShadowSetup.h>
#include <Renderer/VoxelConeTracing.h>
#include <Renderer/SubsurfaceProfileAtlas.h>

// 머티리얼 장면 self-test의 shading model 몫이다(Docs/Design/Renderer 32.3절 RS9a1 장면 G). GBuffer
// D 모델 넷(ClearCoat·Subsurface·TwoSidedFoliage·Cloth)과 DefaultLit 큐브를 Forward+·Deferred
// view로 그린 프레임을 CPU 참조(ForwardLightingReference — UE BxDF 식)와 대조한다.
// - (a) Deferred view의 GBuffer D가 CPU 인코딩(Renderer GBufferEncoding)과 같다(채널 ±1).
// DefaultLit
//   픽셀의 D는 지운 0 그대로다(D write mask 0).
// - (b) 두 경로 영상이 같다(채널 8/255 + 2%).
// - (c) 모델별 정면·스치는 각·뒷면 투과 픽셀이 CPU 참조와 같다(그림자 없는 광원 — SSS 항 1).
// - (d) DefaultLit만 보는 Deferred view는 D를 만들지 않고, D 모델을 보는 Deferred view는 만든다.
// - (e) 그림자 광원의 SSS 투과: 뒷면 밝기가 남고(> 0), 그림자 없는 프레임보다 밝지 않으며, 광원
//   쪽 두께가 두꺼운 픽셀이 얇은 픽셀보다 어둡다.
// - (f) 겹침(depth prepass 끔): D 모델 큐브 → DefaultLit 큐브 순서와 그 반대 순서로 그린 두 겹침
//   모두에서 DefaultLit이 이긴 픽셀이 D 모델 큐브를 뺀 프레임(D 없음)과 bit 단위로 같다.
// - (g)(간접광 단독 — 직접광을 끄고 sky light만)은 sky 참조와 함께 MaterialSceneSelfTest가 본다.
// - golden: CPU 참조가 UE 식을 손으로 옮긴 값(독립 계산)과 같다.
// GBuffer D를 받지 않는 형식(GLES — MRT 4, 결정 RN4)에서는 Deferred view의 D 모델 그리기가 빠지는지
// (음성 단언)와 DefaultLit이 정상인지만 본다.
namespace sandbox {

// 장면 G 큐브 순서다(시험 머티리얼 M_ClearCoat·M_Subsurface·M_TwoSidedFoliage·M_Cloth, 마지막은
// DefaultLit M_LitConstant).
inline constexpr rocks::uint32 ShadingModelCubeClearCoat = 0;
inline constexpr rocks::uint32 ShadingModelCubeSubsurface = 1;
inline constexpr rocks::uint32 ShadingModelCubeTwoSidedFoliage = 2;
inline constexpr rocks::uint32 ShadingModelCubeCloth = 3;
inline constexpr rocks::uint32 ShadingModelCubeDefaultLit = 4;
inline constexpr rocks::uint32 ShadingModelCubeCount = 5;
inline constexpr rocks::uint32 ShadingModelDModelCount = 4;

// 픽셀 중심 광선이 큐브에 맞지 않았다는 표지다.
inline constexpr rocks::uint32 ShadingModelSceneMiss = 0xFFFF'FFFFu;

// 장면 G 광원 순서다(directional은 큐브 뒤 위에서 와 카메라가 보는 면이 뒷면 투과를 받고, point는
// 카메라 쪽에서 정면을 비춘다).
inline constexpr rocks::uint32 ShadingModelLightDirectional = 0;
inline constexpr rocks::uint32 ShadingModelLightPoint = 1;
inline constexpr rocks::uint32 ShadingModelLightCount = 2;

// 장면 H(32.4절 RS9a2b2 — ClearCoat 아래 법선, 둘째 시험 프로젝트 TestContentClearCoatNormal) 큐브
// 순서다: 아래 법선 custom 출력이 있는 M_ClearCoatBottomNormal, 출력이 없는
// M_ClearCoatNoBottomNormal (아래 법선 = 픽셀 법선). 두 머티리얼의 나머지 값은 M_ClearCoat(장면 G
// 큐브 0)와 같다.
inline constexpr rocks::uint32 ClearCoatNormalCubeOutput = 0;
inline constexpr rocks::uint32 ClearCoatNormalCubeNoOutput = 1;
inline constexpr rocks::uint32 ClearCoatNormalCubeCount = 2;
// M_ClearCoatBottomNormal의 ClearCoatBottomNormal 출력(tangent 공간 상수 — 정규화 전)이다.
inline constexpr double ClearCoatNormalTangentBottom[3] = {0.35, -0.25, 0.9};

// 장면 J(32.10절 RS9b5a — Eye, TestContent) 큐브 순서다: M_Eye(TangentOutput 출력 —
// IrisPlaneNormal)와 M_EyeNoTangent(출력 없음 — 코드 0). 둘 다 SP_SkinDefault, base color
// EyeCubeBaseColor, roughness EyeCubeRoughness, IrisMask EyeCubeIrisMask, IrisDistance
// EyeCubeIrisDistance다. Deferred view는 산란 끔(실제 base color 조명)이다.
inline constexpr rocks::uint32 EyeCubeTangent = 0;
inline constexpr rocks::uint32 EyeCubeNoTangent = 1;
inline constexpr rocks::uint32 EyeCubeCount = 2;
inline constexpr double EyeCubeBaseColor[3] = {0.75, 0.7, 0.65};
inline constexpr double EyeCubeRoughness = 0.3;
inline constexpr double EyeCubeIrisMask = 0.7;
inline constexpr double EyeCubeIrisDistance = 0.6;
// M_Eye TangentOutput(world — 정규화 전)이다.
inline constexpr double EyeCubeIrisPlaneNormal[3] = {0.2, 0.1, 0.97};
// 설정 켬 프로젝트(32.10.4절 RS9b5b — TestContentClearCoatNormal, irisNormal 켬)의 M_EyeIrisNormal
// ClearCoatNormalOutput(tangent 공간 — 정규화 전)이다. 큐브 순서는 EyeCube*(출력 둘 있음·없음)다.
inline constexpr double EyeCubeIrisNormalTangent[3] = {0.3, -0.2, 0.93};

// 장면 L(32.12절 RS9d2 — ThinTranslucent, TestContent) 큐브 순서다: 불투명 배경 둘(LitConstant —
// 같은 장면을 배경만으로 한 번 더 그려 배경 색 B를 읽는다), M_ThinTranslucent(BeforeDOF)·
// M_ThinTranslucentAfterDof(AfterDOF). ThinTranslucent 큐브는 단면이라 픽셀마다 한 층이고 결과는
// Add + Mul × B다. 표면 값은 두 머티리얼이 같다.
inline constexpr rocks::uint32 ThinCubeBackdropCount = 2;
inline constexpr rocks::uint32 ThinCubeStandard = 2;
inline constexpr rocks::uint32 ThinCubeAfterDof = 3;
inline constexpr rocks::uint32 ThinCubeCount = 4;
inline constexpr double ThinCubeBaseColor[3] = {0.2, 0.4, 0.8};
inline constexpr double ThinCubeRoughness = 0.3;
// 머티리얼 Opacity(UE TopMaterialCoverage)다.
inline constexpr double ThinCubeTopCoverage = 0.25;
inline constexpr double ThinCubeTransmittance[3] = {0.9, 0.5, 0.2};
inline constexpr double ThinCubeSurfaceCoverage = 0.8;

// ThinTranslucent 한 층의 CPU 결과다(UE AccumulateThinTranslucentModel + 안개 없는 dual 출력): 결과
// = add + mul × 배경이다.
struct ThinTranslucentExpected {
    rocks::Vec3d add;
    rocks::Vec3d mul;
};

// surface는 ThinTranslucent 표면(f0 = 0.08 specular — metallic 0), diffuse·specular는 따로 모은
// 확산·반사 휘도(× preExposure)다.
ThinTranslucentExpected ExpectedThinTranslucent(const ReferenceSurface& surface,
                                                const rocks::Vec3d& normal,
                                                const rocks::Vec3d& toCamera,
                                                const rocks::Vec3d& diffuse,
                                                const rocks::Vec3d& specular) noexcept;

// 결과 add + mul × background(채널마다)다.
rocks::Vec3d ThinTranslucentResult(const ThinTranslucentExpected& expected,
                                   const rocks::Vec3d& background) noexcept;

// 장면 M(32.13절 RS9d3a — SingleLayerWater, TestContent) 큐브 순서다: 불투명 배경 둘(장면 L과 같은
// 자리 — 배경만 한 번 더 그려 물 없는 장면 색·위치를 얻는다), M_Water 큐브 둘. 머티리얼 값은 아래
// 상수다(specular 0.5 — IOR 1.5).
inline constexpr rocks::uint32 WaterCubeBackdropCount = 2;
// 굴절 물 큐브(M_WaterRefract — IndexOfRefraction 1.33, RS9d3b)다. 다른 값은 M_Water와 같다.
inline constexpr rocks::uint32 WaterCubeRefract = 3;
inline constexpr double WaterCubeRefractionIor = 1.33;
// 굴절 큐브 재질의 emissive = (SceneDepthWithoutWater − PixelDepth) × 이 값이다(M_WaterRefract).
inline constexpr double WaterCubeDepthEmissiveScale = 0.001;
inline constexpr rocks::uint32 WaterCubeCount = 4;
inline constexpr double WaterCubeBaseColor[3] = {0.1, 0.2, 0.3};
inline constexpr double WaterCubeRoughness = 0.1;
// 물 위 머티리얼 coverage(머티리얼 Opacity — UE BaseMaterialCoverageOverWater)다.
inline constexpr double WaterCubeCoverage = 0.2;
inline constexpr double WaterCubeScattering[3] = {0.002, 0.004, 0.005};
inline constexpr double WaterCubeAbsorption[3] = {0.005, 0.002, 0.001};
inline constexpr double WaterCubePhaseG = 0.3;
inline constexpr double WaterCubeColorScale[3] = {0.8, 0.9, 1.0};

// 물 부피 조명 CPU 입력이다(셰이더 WaterVolumeInputs와 같은 뜻 — 32.13.1절 5항).
struct WaterVolumeExpectedInputs {
    rocks::Vec3d normal;
    rocks::Vec3d toCamera;
    // 물 표면·뒤 장면의 translated z와 view 깊이다.
    double waterZ = 0.0;
    double waterDepth = 0.0;
    double behindDepth = 0.0;
    // 뒤 장면 색(× preExposure — 배경만 그린 readback)과 preExposure다.
    rocks::Vec3d behindColor;
    double preExposure = 1.0;
    rocks::Vec3d sunIlluminance;
    rocks::Vec3d sunDirection;
    rocks::Vec3d ambientIlluminance;
    rocks::Vec3d envBrdf;
};

// UE EvaluateWaterVolumeLighting(굴절 offset 0, bilateral 무게 1 — 내부 픽셀)의 휘도다(preExposure
// 전).
rocks::Vec3d ExpectedWaterVolume(const WaterVolumeExpectedInputs& inputs) noexcept;

// 장면 K(32.11절 RS9c — Hair, TestContent) 큐브 순서다: M_Hair·M_HairRough. 둘 다 base color
// HairCubeBaseColor, Backlit HairCubeBacklit이고 normal 입력(hair tangent — tangent 공간, 정규화
// 전)·Scatter·roughness가 다르다. Deferred view는 장면 G와 같다(Hair는 profile 모델이 아니다).
inline constexpr rocks::uint32 HairCubeSmooth = 0;
inline constexpr rocks::uint32 HairCubeRough = 1;
inline constexpr rocks::uint32 HairCubeCount = 2;
inline constexpr double HairCubeBaseColor[3] = {0.35, 0.22, 0.12};
inline constexpr double HairCubeBacklit = 0.5;
inline constexpr double HairCubeScatter[HairCubeCount] = {0.6, 0.2};
inline constexpr double HairCubeRoughness[HairCubeCount] = {0.4, 0.8};
inline constexpr double HairCubeTangent[HairCubeCount][3] = {{0.6, 0.0, 0.8}, {0.0, 0.6, 0.8}};

// 장면 I(32.6.12절 RS9b1b4b — subsurface profile, TestContent) 큐브 순서다: profile A
// (SP_SkinDefault — UE 기본값), profile B(SP_SkinCustom), profile 없음(기본 행 0), opacity 0.05인
// profile A(문턱 이하 — DefaultLit), opacity 1 반투명 profile A(M_ProfileTranslucent — 32.6.17절
// RS9b2b3, 늘 forward 조명: Forward+ view 단일 lobe, Deferred view 이중 lobe·실제 base color,
// GBuffer를 쓰지 않는다). 다섯 머티리얼 모두 SubsurfaceProfile 모델에 base color
// SubsurfaceProfileCubeBaseColor·roughness 0.5다.
inline constexpr rocks::uint32 SubsurfaceProfileCubeSkinDefault = 0;
inline constexpr rocks::uint32 SubsurfaceProfileCubeSkinCustom = 1;
inline constexpr rocks::uint32 SubsurfaceProfileCubeNone = 2;
inline constexpr rocks::uint32 SubsurfaceProfileCubeBelowThreshold = 3;
inline constexpr rocks::uint32 SubsurfaceProfileCubeTranslucent = 4;
inline constexpr rocks::uint32 SubsurfaceProfileCubeCount = 5;
// 장면 I 투과 프레임(32.6.19절 RS9b2c1)의 instance 수와 판 번호다: 큐브 다섯 뒤에 얇은 profile 판
// (M_ProfileSkinDefault)을 더한다.
inline constexpr rocks::uint32 SubsurfaceTransmissionPlate = SubsurfaceProfileCubeCount;
// 두께 계단 경우(32.7.7절 RS9b2c3a)의 둘째 판(M_ProfileTransmission) 번호다.
inline constexpr rocks::uint32 SubsurfaceTransmissionPlateB = SubsurfaceProfileCubeCount + 1;
inline constexpr rocks::uint32 SubsurfaceTransmissionInstanceCount = SubsurfaceProfileCubeCount + 2;
// 투과 프레임에서 광원 데이터를 복사하는 Deferred view 수와 순서다(산란 끔, 산란 켬).
inline constexpr rocks::uint32 SubsurfaceTransmissionScatterOff = 0;
inline constexpr rocks::uint32 SubsurfaceTransmissionScatterOn = 1;
inline constexpr rocks::uint32 SubsurfaceTransmissionDeferredViews = 2;
// 투과 프레임 장면 색
// 자리다(SubsurfaceTransmissionCase::on·ShadingModelSceneReadback::transmissionOff): Forward+, 산란
// 끔 Deferred, 산란 켬 Deferred의 재합성 전·뒤.
inline constexpr rocks::uint32 TransmissionTargetForward = 0;
inline constexpr rocks::uint32 TransmissionTargetDeferred = 1;
inline constexpr rocks::uint32 TransmissionTargetScatterLit = 2;
inline constexpr rocks::uint32 TransmissionTargetScatterFinal = 3;
inline constexpr rocks::uint32 TransmissionTargetCount = 4;
// 투과 대조 경우다(32.6.19절 directional, 32.7절 spot·point, 32.7.6절 point 퇴화 축 — 판 아래
// point).
inline constexpr rocks::uint32 TransmissionCaseDirectional = 0;
inline constexpr rocks::uint32 TransmissionCaseSpot = 1;
inline constexpr rocks::uint32 TransmissionCasePoint = 2;
inline constexpr rocks::uint32 TransmissionCasePointAxis = 3;
// 두께 계단(32.7.7절 — directional, 판 A 1 cm M_ProfileSkinDefault·판 B 2 cm
// M_ProfileTransmission)이다.
inline constexpr rocks::uint32 TransmissionCaseSteps = 4;
// cascade 전환(32.7.8절 RS9b2c3b1 — directional 단 둘, 판 가운데가 0단 전환 구간 가운데)이다.
inline constexpr rocks::uint32 TransmissionCaseCascadeBlend = 5;
// point 면 경계(32.7.9절 RS9b2c3b2 — 광원이 판에서 방위 45°, −X/−Y 면 경계가 판을 지난다)다.
inline constexpr rocks::uint32 TransmissionCasePointEdge = 6;
inline constexpr rocks::uint32 TransmissionCaseCount = 7;

// 장면 I의 등록 profile 수(A·B·T — T는 SP_Transmission, 32.7.7절)다.
inline constexpr rocks::uint32 SubsurfaceProfileSceneProfiles = 3;
inline constexpr rocks::uint32 SubsurfaceProfileSceneTransmission = 2;
// SP_Transmission이 기본값에서 바꾼 법선 배율이다(asset-new 인자와 같다).
inline constexpr float SubsurfaceTransmissionProfileNormalScale = 0.9f;
inline constexpr double SubsurfaceProfileCubeBaseColor[3] = {0.7, 0.6, 0.5};
inline constexpr double SubsurfaceProfileCubeRoughness = 0.5;
// opacity는 × 255가 정수에 가까운 값이다(D a를 bit로 대조한다 — 0.5처럼 x.5인 값은 UNORM 변환의
// 반올림이 장치마다 다를 수 있다: D3D 허용 0.6 ULP, 하드웨어 D3D12·D3D11·Vulkan은 127.5 → 127).
inline constexpr double SubsurfaceProfileCubeOpacity = 0.6;
inline constexpr double SubsurfaceProfileCubeThresholdOpacity = 0.05;
inline constexpr double SubsurfaceProfileCubeTranslucentOpacity = 1.0;
// 장면 I가 렌더러에 직접 주는 atlas 표본 채널이다(32.6.12절 — 월드가 없는 화면은 설정을 읽지
// 않는다; UE r.SSProfilesSamplingChannelSelection 기본 1).
inline constexpr rocks::render::SubsurfaceSamplingChannel SubsurfaceProfileSceneChannel =
    rocks::render::SubsurfaceSamplingChannel::MaxMeanFreePath;

// RunShadingModelScene 장면 종류다.
enum class ShadingModelSceneKind : rocks::uint8 {
    // 장면 G(ShadingModelCube* — GBuffer D 모델 넷과 DefaultLit).
    ShadingModels = 0,
    // 장면 H(ClearCoatNormalCube* — 둘째 시험 프로젝트).
    ClearCoatNormal = 1,
    // 장면 I(SubsurfaceProfileCube*).
    SubsurfaceProfile = 2,
    // 장면 J(EyeCube* — 32.10절 RS9b5a).
    Eye = 3,
    // 장면 K(HairCube* — 32.11절 RS9c).
    Hair = 4,
    // 장면 L(ThinCube* — 32.12절 RS9d2).
    ThinTranslucent = 5,
    // 장면 M(WaterCube* — 32.13절 RS9d3a).
    Water = 6,
    // 장면 N(장면 G 큐브, point 광원이 캡슐 — 32.14절 RS9e1).
    Capsule = 7,
    // 장면 O(장면 G 큐브, point 자리에 rect light — 32.14절 RS9e2b)와 그 barn door 판이다.
    Rect = 8,
    RectBarnDoor = 9,
    // 장면 O 텍스처 판(rect source texture 체커 — 32.14.5절 RS9e2c)과 그 배율·offset 판이다.
    RectTexture = 10,
    RectTextureScaled = 11,
    // 장면 P(장면 G 큐브, IES light profile — 32.14.6절 RS9e3): point 자리 광원이 IES
    // point·spot·rect 이고(profile 셋이 서로 다르다), spot은 IES 없는 비교 판이 하나 있다.
    IesPoint = 12,
    Spot = 13,
    IesSpot = 14,
    IesRect = 15,
    // 장면 Q(장면 G 큐브, 광원 함수 — 32.14.7절 RS9e4): point 판(point 무늬 + directional 상수),
    // spot 판(spot·directional이 무늬 머티리얼 하나 — slot 공유), rect 판(cone 30°), fade 판(spot,
    // 짧은 fade 거리), 비호환 판(spot + TextureCoordinate 머티리얼 — 광원 함수 없는 spot과 같아야
    // 한다).
    LightFunctionPoint = 16,
    LightFunctionSpot = 17,
    LightFunctionRect = 18,
    LightFunctionFade = 19,
    LightFunctionIncompatible = 20,
    // 장면 R(34.2절 RS10b — screen-space 반사): 거울·거친 바닥과 Unlit 큐브, Deferred view TAA,
    // 마지막 프레임이 직전 history를 추적한다(ssrCvarQuality 0이면 끈 비교 판).
    ScreenSpaceReflections = 21,
    // 장면 T(34.2절 RS10e2 — contact shadow): 바닥(DefaultLit·Subsurface 반씩)과 큐브 셋(시전·
    // contact 끔·그림자 맵 없음)·뒤 벽, 그림자 directional의 contact 길이·세기는 contact* 칸이다.
    ContactShadows = 22,
    // 장면 U(35.2절 RS11a — 간접광 배율·GI 방식 요청): 장면 G 큐브 + 반사 capture 하나, view 후처리
    // 간접광 세기·GI 요청은 indirect* 칸이다.
    IndirectLighting = 23,
    // 장면 V(36.4a절 VC3b — voxel AO): 장면 T 불투명 배경(바닥 판 둘·선반·벽), 두 view의 결정 GI가
    // VoxelConeTracing이고 화면 AO(SSAO 끔 — 입력 흰색)가 voxel 가시도다.
    VoxelConeTracing = 24,
};

// 장면 V view 하나의 readback이다(마지막 프레임 — 깊이 float, 화면 AO RGBA8, brick atlas RGBA8 3D,
// 페이지 표, 창 원점).
struct VoxelSceneViewReadback {
    explicit VoxelSceneViewReadback(rocks::Allocator& allocator) noexcept
        : depth(allocator), screen(allocator), atlas(allocator), pageTable(allocator),
          albedo(allocator), normal(allocator), emissive(allocator), radiance(allocator),
          lights(allocator), directDepth(allocator), directGBufferA(allocator),
          irradiance(allocator), directRadiance(allocator), directGBufferB(allocator),
          specular(allocator), translucencyVolume(allocator), temporalFirstLighting(allocator),
          temporalFirstSpecular(allocator), temporalFirstDepth(allocator),
          directionalOdd(allocator), directionalEven(allocator), sunDepth(allocator) {
    }

    rocks::render::RenderView view;
    rocks::Array<rocks::uint8> depth;
    rocks::Array<rocks::uint8> screen;
    rocks::Array<rocks::uint8> atlas;
    rocks::Array<rocks::uint32> pageTable;
    rocks::IntVec3 origins[8];
    // 재질 atlas 셋(36.4b절 VC4a — albedo·법선 RGBA8, emissive RGBA16Float)이다.
    rocks::Array<rocks::uint8> albedo;
    rocks::Array<rocks::uint8> normal;
    rocks::Array<rocks::uint8> emissive;
    // radiance atlas(36.4b절 VC4b — RGBA16Float)와 그 프레임 장면 광원(주입 광원 — 직접광 프레임,
    // 간접광 프레임은 광원을 뺀다)이다.
    rocks::Array<rocks::uint8> radiance;
    rocks::Array<rocks::render::VoxelInjectLight> lights;
    // 직접광 프레임의 깊이(float)·GBuffer A(Deferred — RGB10A2)·화면 확산 irradiance(RGBA16Float —
    // 36.4b절 VC4c)다.
    rocks::Array<rocks::uint8> directDepth;
    rocks::Array<rocks::uint8> directGBufferA;
    rocks::Array<rocks::uint8> irradiance;
    // 전파가 있을 때 직접 주입 radiance R₀(36.4c절 VC5 — radiance는 마지막 bounce)다.
    rocks::Array<rocks::uint8> directRadiance;
    // 모드 2 직접광 프레임의 GBuffer B(Deferred — RGBA8, roughness z)와 화면 반사(RGBA16Float
    // premultiplied — 36.4d절 VC6)다.
    rocks::Array<rocks::uint8> directGBufferB;
    rocks::Array<rocks::uint8> specular;
    // 직접광 프레임의 반투명 GI 볼륨(RGBA16Float 2D — 36.4e절 VC7a, 볼륨이 없으면 비어 있다)과 그
    // 격자 X·Y다.
    rocks::Array<rocks::uint8> translucencyVolume;
    rocks::IntVec2 translucencyGrid;
    // 시간 필터 run(36.4e절 VC7b)의 첫 프레임 history(irradiance(rgb, a = V)·반사
    // RGBA16Float·device Z float)와 둘째(직접광) 프레임의 clipToPrevClip·회전 n이다. 둘째 프레임
    // 출력은 irradiance·specular에 담는다(렌더러 history handle에서 읽는다).
    rocks::Array<rocks::uint8> temporalFirstLighting;
    rocks::Array<rocks::uint8> temporalFirstSpecular;
    rocks::Array<rocks::uint8> temporalFirstDepth;
    // 직접광 프레임의 6방향 텍스처(36.6d절 BW5d — 홀수·짝수 단계 RGBA16Float, 방향 run만)다.
    rocks::Array<rocks::uint8> directionalOdd;
    rocks::Array<rocks::uint8> directionalEven;
    // 직접광 프레임의 voxel 전용 태양 그림자(36.6e절 BW5e — 태양 맵 run만): 장면 그림자 atlas
    // 깊이(D16 → 0–1)·한 변, 이 view의 단계별 VoxelSun 자료(world), lights의 태양 번호다.
    bool sunShadowMap = false;
    rocks::Array<float> sunDepth;
    rocks::uint32 sunAtlasSize = 0;
    rocks::render::VoxelSunLevel sunLevels[rocks::render::VoxelMaxLevels];
    rocks::uint32 sunLightIndex = 0;
    rocks::Mat4d temporalClipToPrevClip;
    rocks::uint32 temporalFrame = 0;
};

// 장면 V 두 view 자리다([0] Forward+, [1] Deferred).
inline constexpr rocks::uint32 VoxelSceneForwardPath = 0;
inline constexpr rocks::uint32 VoxelSceneDeferredPath = 1;
// 장면 V 시간 필터 run(36.4e절 VC7b)의 카메라 옆 이동(cm — 화면 몇 픽셀)이다.
inline constexpr double VoxelSceneTemporalShift = 40.0;

// 장면 O rect light다: 장면 G point 자리(카메라 쪽 위)에서 큐브 중심(400, 0, 0)을 비추는 120 × 80
// cm 면, 색은 point 세기 ÷ (0.5 × 면적)(UE rect 단위 변환과 같은 꼴), barn door 판은 각 10°·길이 60
// cm다(큐브가 면 축에서 15–30° 벗어나 있어 문이 면의 일부를 가린다 — 25°는 큐브 각보다 커 가림이
// 없다).
inline constexpr double RectSceneTarget[3] = {400.0, 0.0, 0.0};
inline constexpr float RectSceneHalfWidth = 60.0f;
inline constexpr float RectSceneHalfHeight = 40.0f;
inline constexpr double RectSceneBarnDoorDegrees = 10.0;
inline constexpr float RectSceneBarnDoorLength = 60.0f;
// 장면 O 텍스처 판의 source texture 배율·offset(UV = 원 UV × 배율 + offset)이다: 배율 판은 체커의
// 오른쪽 절반·세로 가운데(위 초록, 아래 흰색)를 써서 배율 없는 판(네 사분면)과 다르다.
inline constexpr float RectSceneTextureScaleOffset[4] = {1.0f, 1.0f, 0.0f, 0.0f};
inline constexpr float RectSceneTextureScaledScaleOffset[4] = {0.5f, 0.5f, 0.5f, 0.25f};
// 장면 P spot의 안·바깥 반각(도)이다(큐브 중심을 비추고 바깥 큐브는 원뿔 가장자리에 걸린다).
inline constexpr double IesSceneSpotInnerDegrees = 20.0;
inline constexpr double IesSceneSpotOuterDegrees = 35.0;
// 장면 P profile 셋(TestContent /Game/Ies — 축 대칭 고리·사분면 십자·대칭 없음)의 순서다.
inline constexpr rocks::uint32 IesSceneProfileCount = 3;
// IES profile 한 변(임포터 표본 텍스처 — UE FIESLoader 256)이다.
inline constexpr rocks::uint32 IesSceneProfileSide = 256;
// 장면 Q rect 판의 광원 함수 원뿔 각(도)과 fade 판의 fade 거리·끈 밝기다(앞 큐브 넷은 카메라에서
// 약 290–370 cm, 뒤 큐브는 510–590 cm라 fade 구간 360–450 cm에서 앞 큐브 가장자리가 섞이고 뒤
// 큐브는 끈 밝기다).
inline constexpr double LightFunctionSceneRectConeDegrees = 30.0;
inline constexpr float LightFunctionSceneFadeDistance = 450.0f;
inline constexpr float LightFunctionSceneDisabledBrightness = 0.75f;
// 장면 Q CPU slot 수(무늬·상수 머티리얼)다.
inline constexpr rocks::uint32 LightFunctionSceneSlotCount = 2;

// 장면 N point 광원의 캡슐 길이(cm)와 축이다(장면 G point 광원 — 큐브까지 거리 260–320이라 선이
// 큐브 두 열(y ±110)을 지나 이루는 각이 크다).
inline constexpr float CapsuleSceneSourceLength = 400.0f;
inline constexpr double CapsuleSceneTangent[3] = {0.0, 1.0, 0.0};

// 큐브의 표면 값이다(원본 .rmaterial 상수 — 셰이더 ApplyShadingModelSurfaceRules 뒤와 같다).
ReferenceSurface ShadingModelCubeSurface(rocks::uint32 cube) noexcept;

// 픽셀 하나의 CPU 기하다(카메라 상대가 아닌 world).
struct ShadingModelPixel {
    // 큐브 × 8 + 면 축 비트(경계 판정 — 맞지 않으면 ShadingModelSceneMiss)다.
    rocks::uint32 id = ShadingModelSceneMiss;
    rocks::Vec3d position;
    rocks::Vec3d normal;
    // 메시 tangent(world 단위 벡터 — 면마다 같다, Sandbox 머티리얼 메시 기저)다. 쌍법선은
    // cross(normal, tangent)다(부호 1 — 시험 큐브는 반사 변환이 없다).
    rocks::Vec3d tangent;
    rocks::Vec3d toCamera;
    // directional 쪽으로 큐브를 지나는 거리(cm — 뒷면 투과 두께, 앞면은 0)다.
    double thickness = 0.0;
};

// 투과 경우 하나의 readback이다: 그렸는가, 그 경우의 판 localToWorld, 판까지 넣은 CPU 기하, 투과
// 광원, Deferred view 둘(SubsurfaceTransmission* 순)의 GPU 광원 데이터(forwardLightData — 그림자
// view 데이터 포함, 셰이더가 읽는 값 그대로), 그림자 view 설정(저장 깊이의 depth bias·slope 재현 —
// Renderer::Shadows().views), 투과 켬 장면 색(TransmissionTarget* 순)이다.
struct SubsurfaceTransmissionCase {
    explicit SubsurfaceTransmissionCase(rocks::Allocator& allocator) noexcept;

    bool present = false;
    rocks::Mat4d plate;
    // 둘째 판(두께 계단 경우만)이다.
    bool hasPlateB = false;
    rocks::Mat4d plateB;
    rocks::Array<ShadingModelPixel> pixels;
    rocks::render::RenderLightDesc light;
    rocks::Array<rocks::render::ShadowViewSetup> shadowViews;
    rocks::Array<rocks::shader::ShaderFloat4> lightData[SubsurfaceTransmissionDeferredViews];
    rocks::Array<rocks::uint8> on[TransmissionTargetCount];
};

// 산란 타일 분류 readback 자리다(32.8.3절 RS9b3a — 장면 I Deferred 산란 켬 view): 간접광
// 프레임(기본 설정 — HalfRes, 문턱 1)과 직접광 프레임(FullRes, 낮은 문턱 — passthrough 타일이
// 생긴다)이다. 두 프레임은 GBuffer가 같다(광원만 다르다).
inline constexpr rocks::uint32 SubsurfaceTileFrameHalfRes = 0;
inline constexpr rocks::uint32 SubsurfaceTileFrameFullRes = 1;
inline constexpr rocks::uint32 SubsurfaceTileFrameCount = 2;
// 직접광 프레임의 passthrough 문턱이다(중심 표본 CDF — 장면 I 산란 픽셀의 CDF 범위 안: FullRes에서
// 0.843–1.0, 측정. 0.5는 모든 타일이 passthrough였다).
inline constexpr float SubsurfaceTileTestThreshold = 0.95f;
// 간접광 프레임(HalfRes)의 문턱이다(HalfRes CDF 0.968–1.0 — 측정. 기본 1은 대부분 모호였다 — 리뷰
// 반영).
inline constexpr float SubsurfaceTileHalfResThreshold = 0.99f;

// 산란 타일 분류 하나의 readback이다(GPU 버퍼 그대로 — R32Uint). setup·분리형(32.8.4절 RS9b3b)의
// 입력 깊이(장면 extent float device Z)와 결과 셋(산란 extent RGBA16Float), 그 프레임의 설정도
// 둔다.
struct SubsurfaceTileReadback {
    explicit SubsurfaceTileReadback(rocks::Allocator& allocator) noexcept
        : flags(allocator), lists(allocator), counts(allocator), dispatch(allocator),
          depth(allocator), setup(allocator), subpassOne(allocator), subpassTwo(allocator) {
    }

    bool present = false;
    bool halfRes = true;
    float threshold = 1.0f;
    rocks::IntVec2 tileDimension;
    rocks::Array<rocks::uint32> flags;
    rocks::Array<rocks::uint32> lists;
    rocks::Array<rocks::uint32> counts;
    rocks::Array<rocks::uint32> dispatch;
    bool separablePresent = false;
    // 그 프레임 Deferred view의 산란 배율(ViewDesc::subsurfaceScale)이다.
    float subsurfaceScale = 1.0f;
    // 렌더러가 그 프레임 재합성에 쓴 모드(32.8.5절 RS9b3c)다.
    rocks::render::SubsurfaceMode recombineMode = rocks::render::SubsurfaceMode::Bypass;
    rocks::uint32 frameIndexMod8 = 0;
    rocks::uint32 sampleSet = 0;
    bool bilinear = true;
    rocks::Array<rocks::uint8> depth;
    rocks::Array<rocks::uint8> setup;
    rocks::Array<rocks::uint8> subpassOne;
    rocks::Array<rocks::uint8> subpassTwo;
};

// 장면 I Burley 첫 프레임(32.9.5절 RS9b4b2 — FullRes Burley, history 없음)의 readback이다: 그
// 프레임 Deferred view의 GBuffer A(RGB10A2)·B·C·D(RGBA8), 조명 뒤 장면
// 색(sceneColorBeforeSubsurface — RGBA16Float), 장면 깊이(R32Float device Z), 타일 종류
// OR·목록·개수(R32Uint), Setup mip 0과 SubpassOne(RGBA16Float), profile id cache(R32Uint)와 그
// 프레임 설정이다.
struct SubsurfaceBurleyReadback {
    explicit SubsurfaceBurleyReadback(rocks::Allocator& allocator) noexcept
        : gbufferA(allocator), gbufferB(allocator), gbufferC(allocator), gbufferD(allocator),
          lit(allocator), depth(allocator), setup(allocator), subpassOne(allocator),
          profileIds(allocator), typeFlags(allocator), lists(allocator), counts(allocator) {
    }

    bool present = false;
    rocks::IntVec2 tileDimension;
    rocks::uint32 frameNumber = 0;
    rocks::uint32 frameIndexMod8 = 0;
    float subsurfaceScale = 1.0f;
    rocks::uint32 minMipsTileCount = 0;
    bool profileIdCache = true;
    bool bilateralNormal = true;
    rocks::Array<rocks::uint8> gbufferA;
    rocks::Array<rocks::uint8> gbufferB;
    rocks::Array<rocks::uint8> gbufferC;
    rocks::Array<rocks::uint8> gbufferD;
    rocks::Array<rocks::uint8> lit;
    rocks::Array<rocks::uint8> depth;
    rocks::Array<rocks::uint8> setup;
    rocks::Array<rocks::uint8> subpassOne;
    rocks::Array<rocks::uint8> profileIds;
    rocks::Array<rocks::uint32> typeFlags;
    rocks::Array<rocks::uint32> lists;
    rocks::Array<rocks::uint32> counts;
};

// 장면 G 실행 하나(depth prepass 켬)의 readback이다. 색은 RGBA16Float, GBuffer B·D는
// RGBA8Unorm이다.
struct ShadingModelSceneReadback {
    explicit ShadingModelSceneReadback(rocks::Allocator& allocator) noexcept
        : pixels(allocator), directForward(allocator), directDeferred(allocator),
          gbufferD(allocator), shadowedForward(allocator), shadowedDeferred(allocator),
          indirectForward(allocator), indirectDeferred(allocator), indirectGbufferA(allocator),
          indirectGbufferB(allocator), indirectGbufferC(allocator), indirectGbufferD(allocator),
          skyCube(allocator), skyIrradiance(allocator), subsurfaceAtlas(allocator),
          directScatterLit(allocator), directScatterFinal(allocator), indirectScatterLit(allocator),
          indirectScatterFinal(allocator),
          transmissionCases{
              SubsurfaceTransmissionCase(allocator), SubsurfaceTransmissionCase(allocator),
              SubsurfaceTransmissionCase(allocator), SubsurfaceTransmissionCase(allocator),
              SubsurfaceTransmissionCase(allocator), SubsurfaceTransmissionCase(allocator),
              SubsurfaceTransmissionCase(allocator)},
          transmissionOff{
              rocks::Array<rocks::uint8>(allocator), rocks::Array<rocks::uint8>(allocator),
              rocks::Array<rocks::uint8>(allocator), rocks::Array<rocks::uint8>(allocator)},
          subsurfaceTiles{SubsurfaceTileReadback(allocator), SubsurfaceTileReadback(allocator)},
          subsurfaceBurley(allocator), rectAtlas(allocator), lightProfile(allocator),
          lightFunctions{ReferenceLightFunction(allocator), ReferenceLightFunction(allocator)},
          ssr(allocator), ssrDepth(allocator), ssrVelocity(allocator), ssrHistory(allocator),
          ssrHzb(allocator), ssrTemporal(allocator), ssrTemporalHistory(allocator),
          contactDepth(allocator), contactLightData(allocator),
          voxel{VoxelSceneViewReadback(allocator), VoxelSceneViewReadback(allocator)} {
    }

    bool present = false;
    // 형식이 GBuffer D를 받는가(셰이더 형식 limits.renderTargets ≥ 5 — 아니면 Deferred view의 D
    // 모델 그리기가 빠진다)다.
    bool deferredCustomData = true;
    // 장면 종류다(큐브 표와 대조 함수가 갈린다).
    ShadingModelSceneKind kind = ShadingModelSceneKind::ShadingModels;
    // point 자리의 광원을 장면 O의 rect light로 바꾼다(장면 H·I·J·K의 면 광원 판 — 셰이더 시스템
    // 16.7절 SSD113). 큐브와 표면은 kind 그대로다.
    bool rectLight = false;
    // 장면 G holdout 판(46.5절 HO2)의 렌더러 지원(RendererDesc::supportPrimitiveAlphaHoldout)과
    // view 알파 전파(PostSettings::propagateAlpha)다. 다른 실행은 둘 다 끔이다.
    bool alphaHoldoutSupport = false;
    bool alphaHoldoutPropagate = false;
    // 쿠킹의 셰이더 설정 ClearCoat 아래 법선(CookedManifest shaderSettings — 셰이더
    // CLEAR_COAT_BOTTOM_NORMAL)이다.
    bool clearCoatBottomNormal = false;
    // 쿠킹의 셰이더 설정 Eye 홍채 법선(셰이더 IRIS_NORMAL — 32.10.4절 RS9b5b)이다.
    bool irisNormal = false;
    rocks::IntVec2 size;
    // 렌더러 그림자 설정(spot 해상도 fade 기대값 — 32.7.8절)이다.
    rocks::render::ShadowSettings shadowSettings;
    // Forward+ view(Deferred view와 같은 카메라)다.
    rocks::render::RenderView view;
    rocks::Array<ShadingModelPixel> pixels;
    // 그림자 없는 광원(직접광 프레임)이다. 그림자 프레임은 같은 광원에 그림자만 켠다.
    rocks::render::RenderLightDesc lights[ShadingModelLightCount];
    // 직접광 프레임(그림자 없음)의 두 경로 장면 색과 Deferred GBuffer D다.
    rocks::Array<rocks::uint8> directForward;
    rocks::Array<rocks::uint8> directDeferred;
    rocks::Array<rocks::uint8> gbufferD;
    // 직접광 프레임 Deferred view들의 D 유무다(D 모델 view, DefaultLit만 보는 view).
    bool deferredHasCustomData = false;
    bool defaultLitViewHasCustomData = true;
    // 직접광 프레임 Deferred view들이 DefaultLit 전용 조명 PS를 썼는가다(43.5b절 BW2 — D 모델 view,
    // DefaultLit만 보는 view).
    bool deferredDefaultLitLighting = true;
    bool defaultLitViewDefaultLitLighting = false;
    // 그림자 프레임(두 광원 그림자)의 두 경로 장면 색과 놓인 directional 그림자 view가 있는가다.
    rocks::Array<rocks::uint8> shadowedForward;
    rocks::Array<rocks::uint8> shadowedDeferred;
    bool directionalShadowPlaced = false;
    // 간접광 프레임(광원 없음, sky light)의 두 경로 장면 색, Deferred GBuffer A·B·C·D(양자화 표면 —
    // CPU 참조), sky capture(convolved cube mip마다 RGBA16Float, SH 8×1 RGBA32Float)다.
    rocks::Array<rocks::uint8> indirectForward;
    rocks::Array<rocks::uint8> indirectDeferred;
    rocks::Array<rocks::uint8> indirectGbufferA;
    rocks::Array<rocks::uint8> indirectGbufferB;
    rocks::Array<rocks::uint8> indirectGbufferC;
    rocks::Array<rocks::uint8> indirectGbufferD;
    rocks::Array<rocks::uint8> skyCube;
    rocks::Array<rocks::uint8> skyIrradiance;
    rocks::uint32 skyCubeSize = 0;
    // sky light 색과 Deferred EnvBRDF 표 형식(UE 규칙 — RG16Unorm을 거르지 못하면 RG8Unorm)이다.
    rocks::Vec3d skyColor;
    rocks::graphics::PixelFormat preintegratedGfFormat = rocks::graphics::PixelFormat::RG16Unorm;
    // 장면 I만: 등록 profile A·B의 설정 값(쿠킹 에셋 — 호스트가 렌더러에 넘긴 값)과 렌더러 profile
    // 표의 행(RenderSubsurfaceProfileTable::RowOf — D r과 atlas 기대값의 기준), 표 행 수(RowCount),
    // 마지막 프레임 뒤 atlas(LatestSubsurfaceProfileAtlas — 행 순, texel마다 RGBA uint16, 표본 채널
    // SubsurfaceProfileSceneChannel)와 높이·형식이다.
    rocks::material::SubsurfaceProfileSettings subsurfaceProfiles[SubsurfaceProfileSceneProfiles];
    rocks::uint32 subsurfaceProfileRows[SubsurfaceProfileSceneProfiles] = {};
    rocks::uint32 subsurfaceTableRows = 0;
    rocks::Array<rocks::uint8> subsurfaceAtlas;
    rocks::uint32 subsurfaceAtlasHeight = 0;
    rocks::graphics::PixelFormat subsurfaceAtlasFormat = rocks::graphics::PixelFormat::Unknown;
    // 장면 I 산란(32.6.13절 RS9b2b): directDeferred·indirectDeferred는 산란 끔 Deferred view(같은
    // 카메라, ViewDesc::subsurfaceEnable 거짓 — 실제 base color 조명)의 장면 색이다. scatter*는
    // 산란 켬 Deferred view의 재합성 전 장면 색(sceneColorBeforeSubsurface — profile 픽셀은 base
    // color 1 조명, 알파 = 산란 휘도 × preExposure)과 재합성 뒤 장면 색이다(직접광·간접광 프레임).
    rocks::Array<rocks::uint8> directScatterLit;
    rocks::Array<rocks::uint8> directScatterFinal;
    rocks::Array<rocks::uint8> indirectScatterLit;
    rocks::Array<rocks::uint8> indirectScatterFinal;
    // 직접광 프레임 view마다 재합성 pass가 붙었는가(sceneColorBeforeSubsurface 유무)다: Deferred
    // view(장면 I는 산란 켬), 장면 I 산란 끔 Deferred view, Forward+ view.
    bool deferredRecombined = false;
    bool scatterOffRecombined = false;
    bool forwardRecombined = false;
    // 장면 I pass 순서 프레임(sky atmosphere·height fog 켬 — 픽셀은 대조하지 않는다)의 graph
    // 대조다: 그 프레임을 그렸는가, 재합성 pass 수, 재합성 pass 바로 앞 pass가 Deferred 조명인가,
    // 재합성 뒤에 sky atmosphere pass가 있고 그 뒤에 height fog pass가 있는가(UE 순서 재합성 <
    // 대기 < 안개).
    bool passOrderPresent = false;
    rocks::uint32 recombinePasses = 0;
    bool recombineAfterLighting = false;
    bool atmosphereAfterRecombine = false;
    bool fogAfterAtmosphere = false;
    // 장면 I 투과 프레임(32.6.19절 RS9b2c1 directional, 32.7절 RS9b2c2 spot·point — sky light를
    // 끄고 얇은 profile 판과 투과 광원 하나를 더한 프레임)이다: 경우마다의
    // readback(TransmissionCase* 순), 큐브 다섯의 localToWorld(판은 경우마다), Deferred view 둘의
    // view 번호와 view(같은 카메라), directional 투과 끔 프레임의 장면 색(TransmissionTarget*
    // 순)이다.
    SubsurfaceTransmissionCase transmissionCases[TransmissionCaseCount];
    rocks::Mat4d transmissionCubes[SubsurfaceProfileCubeCount];
    rocks::uint32 transmissionViewIndex[SubsurfaceTransmissionDeferredViews] = {};
    rocks::render::RenderView transmissionView;
    rocks::Array<rocks::uint8> transmissionOff[TransmissionTargetCount];
    // 산란 타일 분류(SubsurfaceTileFrame* 순 — 32.8.3절 RS9b3a)다.
    SubsurfaceTileReadback subsurfaceTiles[SubsurfaceTileFrameCount];
    // Burley 첫 프레임(32.9.5절 RS9b4b2)이다.
    SubsurfaceBurleyReadback subsurfaceBurley;
    // 장면 O 텍스처 판의 CPU atlas(32.14.5절 RS9e2c — GLES 장치는 없음: 셰이더가 texture를 읽지
    // 않는다)다.
    bool rectAtlasPresent = false;
    ReferenceRectAtlas rectAtlas;
    // 장면 P의 IES profile(32.14.6절 RS9e3 — CPU 참조가 읽는 쿠킹 texel)이다.
    bool lightProfilePresent = false;
    ReferenceLightProfile lightProfile;
    // 장면 Q의 광원 함수 slot(32.14.7절 RS9e4 — 무늬·상수 머티리얼의 CPU slot texel)이다.
    bool lightFunctionsPresent = false;
    ReferenceLightFunction lightFunctions[LightFunctionSceneSlotCount];
    // 장면 R(34.2절 RS10b): 입력 품질 상한(r.SSR.Quality — 0이면 끔)과 마지막 프레임
    // SSR(RGBA16Float)· 깊이(float)·velocity(RG16Float — 있을 때만)·HZB furthest mip 사슬, 직전
    // 프레임 TAA history (RGBA16Float)·크기·preExposure, 마지막 프레임 view
    // 상수·재투영·preExposure·후처리다. ssrPostQuality는 Deferred view의 후처리 SSR 품질(UE
    // ScreenSpaceReflectionQuality — High·Epic 판은 60·80, 34.4절 RS10b2)이다.
    rocks::uint32 ssrCvarQuality = 0;
    float ssrPostQuality = rocks::render::PostSettings::DefaultScreenSpaceReflectionQuality;
    bool ssrPresent = false;
    bool ssrHistoryPresent = false;
    bool ssrVelocityPresent = false;
    rocks::Array<rocks::uint8> ssr;
    rocks::Array<rocks::uint8> ssrDepth;
    rocks::Array<rocks::uint8> ssrVelocity;
    rocks::Array<rocks::uint8> ssrHistory;
    rocks::IntVec2 ssrHistorySize;
    float ssrHistoryPreExposure = 1.0f;
    rocks::Array<float> ssrHzb;
    rocks::IntVec2 ssrHzbSize;
    rocks::render::ViewConstants ssrConstants;
    rocks::Mat4d ssrClipToPrevClip = rocks::Mat4d::Identity();
    float ssrPreExposure = 1.0f;
    rocks::render::PostSettings ssrPost;
    // SSR 시간 필터 판(34.4절 RS10c): Deferred view를 AA 없이 그리고(시간 필터가 돈다) 마지막
    // 프레임 필터 출력(RGBA16Float)·그 상수, 직전 프레임 필터 출력(history — extent)·직전 노출
    // x(1×1 RGBA32Float — 있을 때만)를 읽는다. 이 판은 TAA history를 읽지 않는다.
    bool ssrTemporalView = false;
    // 수면 SSR 판(32.13.5절 RS9d3d)이다. ssr에 불투명 표면의 것 대신 수면의 것을 읽는다.
    bool ssrWater = false;
    bool ssrTemporalPresent = false;
    bool ssrTemporalHistoryPresent = false;
    bool ssrExposurePresent = false;
    rocks::Array<rocks::uint8> ssrTemporal;
    rocks::Array<rocks::uint8> ssrTemporalHistory;
    rocks::IntVec2 ssrTemporalHistoryExtent;
    float ssrExposure = 1.0f;
    rocks::render::ScreenSpaceReflectionTemporalSetup ssrTemporalSetup;
    // Forward+ SSR 판(34.4절 RS10d2 — Forward+ SSR 켬 콘텐츠): Forward+ view를 TAA로 그리고 위 SSR
    // 칸(history·HZB·view 상수·재투영·preExposure·후처리)을 Forward+ view 것으로 읽는다(Deferred
    // SSR export는 읽지 않는다). ssrFrameIndex는 마지막 프레임 view 번호(noise 번호)다.
    bool ssrForwardView = false;
    rocks::uint64 ssrFrameIndex = 0;
    // Forward+ SSR 판의 Forward+ view AA(거짓이면 AA 없음 — 추적 색은 장면 색 추출, 34.4절
    // RS10d3)와 읽은 history의 extent 안 사각형·출처(TAA인가)다.
    bool ssrForwardTemporalAA = true;
    rocks::IntVec2 ssrHistoryRectMin;
    rocks::IntVec2 ssrHistoryRectSize;
    bool ssrHistoryTemporalAA = true;
    // 콘텐츠 쿠킹 매니페스트의 Forward+ screen-space 반사 설정이다(34.2절 RS10d).
    bool forwardScreenSpaceReflections = false;
    // 장면 T(34.2절 RS10e2)의 directional contact 설정(길이 — WS면 cm, 아니면 화면 배율, 시전·
    // 비시전 세기)과 광원 끈 판(diffuse·specular 배율 0 — 그림자·광원 데이터 배치는 같다)이다.
    float contactLength = 0.0f;
    bool contactWorldSpace = false;
    float contactCastingIntensity = 1.0f;
    float contactNonCastingIntensity = 0.0f;
    bool contactLightOff = false;
    // 장면 T 반투명 판들(34.4절 RS10f)의 directional(카메라 쪽 위 — 판 면이 빛을 받는다)이다.
    bool contactTranslucentLight = false;
    // 장면 U(35.2절 RS11a)의 view 후처리 간접광 세기와 동적 GI 요청이다.
    float indirectIntensity = 1.0f;
    rocks::render::DynamicGiMethod indirectGiRequest = rocks::render::DynamicGiMethod::None;
    // 그 요청이 이 장치에서 결정된 방식이다(36.4a절 — VoxelConeTracing이 있으면 Radia·RayTraced도
    // 그것으로 내려간다).
    rocks::render::DynamicGiMethod indirectGiResolved = rocks::render::DynamicGiMethod::None;
    // 장면 T 그림자 프레임(ShadingModelShadowedFrame)의 Deferred 깊이(float)·광원 데이터(셰이더가
    // 읽은 값)·view 상수다.
    bool contactPresent = false;
    rocks::Array<rocks::uint8> contactDepth;
    rocks::Array<rocks::shader::ShaderFloat4> contactLightData;
    rocks::render::ViewConstants contactConstants;
    // 장면 V(36.4a절 VC3b)의 voxel 설정과 마지막 프레임 readback(두 view — Deferred 법선은 같은
    // 프레임의 indirectGbufferA)이다.
    bool voxelPresent = false;
    rocks::render::VoxelConeTracingSettings voxelSettings;
    // 직접광 프레임에 다시 주입한 단계 비트다(43.5a절 BW1 — RendererGpu::VoxelConeTracingInfo).
    rocks::uint32 voxelInjectedLevels = 0;
    // 시간 필터 run(36.4e절 VC7b)이 직접광 프레임부터 두 view 카메라에 더하는 이동(cm)이다.
    rocks::Vec3d voxelTemporalShift;
    VoxelSceneViewReadback voxel[2];
};

// 겹침 실행(depth prepass 끔, Deferred view 하나)의 readback이다(32.3절 (f)).
struct ShadingModelOverlapReadback {
    explicit ShadingModelOverlapReadback(rocks::Allocator& allocator) noexcept
        : winners(allocator), withCustomData(allocator), withoutCustomData(allocator) {
    }

    bool present = false;
    bool deferredCustomData = true;
    // 겹친 프레임에 D가 있었는가와 D 모델 큐브를 뺀 프레임에 D가 없었는가다.
    bool overlapHasCustomData = false;
    bool removedHasCustomData = true;
    // 픽셀마다 DefaultLit이 이긴 겹침 번호(0 = D 모델 먼저, 1 = DefaultLit 먼저 — 아니면
    // ShadingModelSceneMiss)다(CPU — 경계 1 픽셀은 뺐다).
    rocks::Array<rocks::uint32> winners;
    rocks::Array<rocks::uint8> withCustomData;
    rocks::Array<rocks::uint8> withoutCustomData;
};

// 픽셀의 머티리얼 표면이다(Forward+가 보는 값 — GBuffer 양자화 전). 장면 G는
// ShadingModelCubeSurface, 장면 H는 M_ClearCoat 값, 장면 I는 DefaultLit 조명 표면(base color·
// roughness — RS9b2 전 SubsurfaceProfile 조명은 DefaultLit 식)이다. 아래 법선 설정이 켜진
// ClearCoat는 아래 법선을 더한다: 출력 큐브는 ClearCoatNormalTangentBottom을 픽셀 기저(tangent,
// cross(normal, tangent), normal)로 옮겨 정규화한 값(셰이더 TransformTangentNormalToWorld), 출력이
// 없으면 픽셀 법선이다.
ReferenceSurface ShadingModelPixelSurface(const ShadingModelSceneReadback& run,
                                          const ShadingModelPixel& pixel) noexcept;

// 장면 큐브 수다(장면 G ShadingModelCubeCount, 장면 H ClearCoatNormalCubeCount, 장면 I
// SubsurfaceProfileCubeCount).
rocks::uint32 ShadingModelSceneCubeCount(const ShadingModelSceneReadback& run) noexcept;

// 큐브가 GBuffer D 모델 머티리얼인가다(D를 받지 않는 형식에서는 Deferred view가 그리지 않는다).
// 장면 G는 D 모델 넷, 장면 H는 모든 큐브, 장면 I는 반투명 큐브 밖의 모든 큐브다(장면 I의 문턱
// 큐브도 SubsurfaceProfile 머티리얼이라 그리기 판정은 머티리얼 모델로 한다 — 픽셀의 DefaultLit
// 전환은 셰이더가 한다).
bool ShadingModelCubeUsesGBufferD(const ShadingModelSceneReadback& run,
                                  rocks::uint32 cube) noexcept;

// 큐브가 반투명(GBuffer를 쓰지 않고 두 경로 모두 forward 조명)인가다(장면 I
// SubsurfaceProfileCubeTranslucent).
bool ShadingModelCubeTranslucent(const ShadingModelSceneReadback& run, rocks::uint32 cube) noexcept;

// 장면 이름이다("scene G"·"scene H"·"scene I").
const char* ShadingModelSceneName(const ShadingModelSceneReadback& run) noexcept;

// 픽셀의 셰이딩 법선이다: 장면 K(Hair)는 머티리얼 normal 입력(hair tangent — tangent 공간 상수)을
// 면 기저로 옮긴 값, 다른 장면은 면 법선이다.
rocks::Vec3d ShadingModelPixelNormal(const ShadingModelSceneReadback& run,
                                     const ShadingModelPixel& pixel) noexcept;

using ShadingModelSceneCheck = void (*)(bool condition, const char* what) noexcept;

// CPU 참조 golden(32.3절 — UE ShadingModels.ush 식을 독립으로 옮겨 계산한 값)을 확인한다.
void CheckShadingModelReferenceGolden(ShadingModelSceneCheck check) noexcept;

// 장면 G (a)–(e)를 대조한다.
void CheckShadingModelScene(const char* label, const ShadingModelSceneReadback& run,
                            rocks::Allocator& allocator, ShadingModelSceneCheck check) noexcept;

// 장면 H(32.4절 RS9a2b2) 직접광 프레임을 대조한다: GBuffer D(출력 없는 큐브 z·a = 128), 두 경로와
// CPU 참조(아래 법선 켬), 경로 사이, 출력 큐브에서 아래 법선이 결과를 바꾸는가, 출력 없는 큐브가
// 끔 갈래 CPU와 허용 안에서 같은가다.
void CheckClearCoatNormalScene(const char* label, const ShadingModelSceneReadback& run,
                               ShadingModelSceneCheck check) noexcept;

// 장면 J(32.10절 RS9b5a — Eye)를 대조한다: GBuffer D(g·b = IrisPlaneNormal 코드 — 출력 없는 큐브는
// 0, a = 1 − IrisMask)가 CPU 인코딩과 ±1, 직접광 두 경로가 CPU EyeBxDF 참조와, 경로 사이가 같고,
// 그림자 프레임(Eye SSS 그림자 density 1)에서 두 경로가 같고 그림자가 Eye 확산을 줄인다.
void CheckEyeScene(const char* label, const ShadingModelSceneReadback& run,
                   ShadingModelSceneCheck check) noexcept;

// 장면 K(32.11절 RS9c — Hair)를 대조한다: GBuffer D(xy = oct(hair tangent), z = Backlit, w = 0)가
// CPU 인코딩과 ±1, 직접광 두 경로가 CPU HairShading 참조와, 경로 사이가 같고, 그림자 프레임(SSS
// 그림자 density 1)에서 두 경로가 같고 그림자가 Hair 확산을 줄인다.
void CheckHairScene(const char* label, const ShadingModelSceneReadback& run,
                    ShadingModelSceneCheck check) noexcept;

// 장면 L(32.12절 RS9d2 — ThinTranslucent)의 직접광 프레임을 대조한다: ThinTranslucent 큐브 픽셀의
// Forward+·Deferred 결과가 CPU Add + Mul × 배경(같은 장면을 배경만으로 그린 backdrop readback)과
// 같고, 두 큐브(BeforeDOF·AfterDOF)마다 배경이 보이는 픽셀이 충분하다.
void CheckThinTranslucentScene(const char* label, const ShadingModelSceneReadback& backdrop,
                               const ShadingModelSceneReadback& run,
                               ShadingModelSceneCheck check) noexcept;

// 장면 M Deferred view sky 프레임 GBuffer A·B·C가 CPU 인코딩(모델 SingleLayerWater)과 ±1인가를
// 대조한다.
void CheckWaterGBuffer(const char* label, const ShadingModelSceneReadback& run,
                       ShadingModelSceneCheck check) noexcept;

// 장면 I(32.6.12절 RS9b1b4b) 직접광 프레임과 atlas를 대조한다: GBuffer D(r = 렌더러 표의 행/255 —
// profile 없음은 행 0, a = opacity)가 CPU EncodeGBuffer(ApplyShadingModelSurfaceRules(...))와 bit,
// 문턱 큐브의 GBuffer B shading model이 DefaultLit이고 D가 0, 네 큐브의 두 경로 직접광이 DefaultLit
// CPU 참조와 허용 안(RS9b2 전 조명), atlas readback이 CPU BuildSubsurfaceProfileRow(그 장치 형식
// 갈래, 표본 채널 SubsurfaceProfileSceneChannel — 행 0 기본 사람 피부, A·B 행은 그 설정, 그 밖의
// 표 안 행은 설정 기본값, 표 밖 행은 0)와 bit다.
void CheckSubsurfaceProfileScene(const char* label, const ShadingModelSceneReadback& run,
                                 ShadingModelSceneCheck check) noexcept;

// 장면 R(34.2절 RS10b)을 대조한다: SSR 텍스처가 readback 입력으로 돌린 CPU 추적(Renderer
// ComputeScreenSpaceReflectionReference)과 같고(경계 픽셀 제외), SSR이 있는 픽셀 ≥ 256, 끈 판과
// 장면 색이 다른 픽셀 ≥ 256이고 SSR 0인 픽셀은 끈 판과 byte까지 같다.
void CheckScreenSpaceReflectionScene(const char* label, const ShadingModelSceneReadback& on,
                                     const ShadingModelSceneReadback& off,
                                     rocks::Allocator& allocator,
                                     ShadingModelSceneCheck check) noexcept;

// 장면 R 시간 필터 판(34.4절 RS10c)을 대조한다: 마지막 프레임 필터 출력이 readback한 SSR·직전
// 출력·깊이·velocity·직전 노출로 돌린 CPU 참조(ComputeScreenSpaceReflectionTemporalReference)와
// 허용 안이고, 반사가 남은 픽셀 ≥ 256, 필터가 SSR과 다르게 만든 픽셀 ≥ 256이다.
void CheckScreenSpaceReflectionTemporalScene(const char* label,
                                             const ShadingModelSceneReadback& run,
                                             rocks::Allocator& allocator,
                                             ShadingModelSceneCheck check) noexcept;

// 장면 U(35.4절 RS11a)를 대조한다: 간접광 프레임(sky light·반사 capture) 장면 색이 세기 1·0.5·0
// 판에서 선형이고(0.5 판 = 두 판 평균, half 허용 안 — 두 경로), 0 판과 1 판이 다른 픽셀(capture
// 몫)이 충분하다.
void CheckIndirectLightingScene(const char* label, const ShadingModelSceneReadback& one,
                                const ShadingModelSceneReadback& half,
                                const ShadingModelSceneReadback& zero,
                                ShadingModelSceneCheck check) noexcept;

// 장면 U GI 요청 판(VoxelConeTracing·Radia·RayTraced)의 직접광·그림자·간접광 프레임을 GI 없음 판과
// 비교한다(17절 RS11): 낮춘 요청(Radia·RayTraced — 지금 구현 없음)은 두 경로 모두 byte 같고,
// VoxelConeTracing(36.4a절 VC3b — voxel AO가 sky·반사를 가린다)은 간접광 프레임이 다르다.
void CheckIndirectLightingRequest(const char* label, const ShadingModelSceneReadback& none,
                                  const ShadingModelSceneReadback& requested,
                                  ShadingModelSceneCheck check) noexcept;

// 장면 V(36.4a절 VC3b)를 대조한다: view마다 화면 AO가 readback 깊이·법선(Deferred GBuffer A,
// Forward+ 깊이 재구성)·brick atlas·페이지 표로 같은 추적을 한 CPU
// 참조(TraceVoxelAmbientOcclusion)와 허용 안(이산 판정이 갈리는 경계 픽셀 비율 상한)이고 가려진
// 픽셀이 충분하다. 두 경로는 같은 함수로 각자 CPU 참조와 맞고, 경로 사이 값은 진단 출력이다(법선
// 출처가 달라 모서리를 스치는 cone이 갈린다).
void CheckVoxelConeTracingScene(const char* label, const ShadingModelSceneReadback& run,
                                ShadingModelSceneCheck check) noexcept;

// 장면 V 확산 GI 합성(36.4b절 VC4c)을 본다: 모드 1 run과 모드 0 run의 직접광 프레임 장면 색 차가 두
// 경로 모두 irradiance가 있는 픽셀에서만 양수(밝아짐)이고 그런 픽셀이 충분하다.
// 장면 V 모드 2 반사(36.4d절 VC6)를 본다: Deferred 화면 반사가 CPU 반사 cone(readback 깊이·법선·
// roughness·radiance)과 허용 안이고 맞은 픽셀이 충분하며, 모드 1 run과 Deferred 장면 색은 반사 α가
// 있는 픽셀에서만, Forward+ 장면 색은 하나도 다르지 않다. diffuseOnly가 null이면 합성 대조는
// 건너뛴다(6방향 run — 확산 GI도 방향 표본으로 달라져 무방향 모드 1 run과 비교할 수 없고, 합성
// 규칙은 무방향 run이 이미 본다).
void CheckVoxelSpecularScene(const char* label, const ShadingModelSceneReadback& reflections,
                             const ShadingModelSceneReadback* diffuseOnly,
                             ShadingModelSceneCheck check) noexcept;

// 장면 V 6방향 run(36.6d절 BW5d)의 방향 atlas readback이 CPU 축소(같은 radiance)와 허용 안이고,
// 덮인 칸이 있다.
void CheckVoxelDirectionalAtlas(const char* label, const ShadingModelSceneReadback& run,
                                ShadingModelSceneCheck check) noexcept;

// 장면 V 태양 그림자 맵 run(36.6e절 BW5e)을 본다: 단계 맵이 배치되어 읽히고, radiance가 readback
// 그림자 atlas로 만든 CPU 주입과 허용 안이며, 맵을 쓴 voxel(태양을 향한 방향 법선·깊이 축·맵 안)이
// 있고, 두 방식의 CPU 가시성이 같은 빛 받은 voxel은 voxel 광선 run(rayRun — 같은 설정, 맵 끔)과
// radiance가 같다.
void CheckVoxelSunShadowScene(const char* label, const ShadingModelSceneReadback& sunRun,
                              const ShadingModelSceneReadback& rayRun,
                              ShadingModelSceneCheck check) noexcept;

void CheckVoxelIndirectComposite(const char* label, const ShadingModelSceneReadback& withGi,
                                 const ShadingModelSceneReadback& withoutGi,
                                 ShadingModelSceneCheck check) noexcept;

// 장면 V 시간 필터(36.4e절 VC7b)를 본다: 둘째 프레임(카메라 이동)의 두 경로 irradiance(rgb, a =
// V)와 Deferred 반사가 픽셀마다 같은 재투영의 기대 — 유효 ? 0.9 × 첫 프레임 GPU history + 0.1 × CPU
// 추적(회전 n) : CPU 추적 — 와 허용 안이고, 섞인 픽셀과 새로 들어온 픽셀이 모두 충분하다.
void CheckVoxelTemporalScene(const char* label, const ShadingModelSceneReadback& run,
                             ShadingModelSceneCheck check) noexcept;

// 장면 V 반 해상도 추적(36.7.6절 VC8d)을 본다: 화면 해상도 run(full — 같은 설정)의 짝수 픽셀 값이
// 반 해상도 추적 결과와 같으므로, 그 값을 깊이·법선으로 키운 CPU 기대와 두 경로 irradiance(rgb, a =
// V)가 허용 안이다. 화면 해상도 값과 다른 픽셀이 있어야 한다(실제로 반 해상도로 추적했다).
void CheckVoxelHalfResolutionScene(const char* label, const ShadingModelSceneReadback& half,
                                   const ShadingModelSceneReadback& full,
                                   ShadingModelSceneCheck check) noexcept;

// voxel radiance를 CPU 주입 참조와 대조한다(장면 V와 같은 허용 — 장면 VR 36.6b절 BW5b도 쓴다).
// minLit는 빛을 받아야 하는 voxel 하한이다.
void CheckVoxelRelightRadiance(const char* label,
                               const rocks::render::VoxelConeTracingSettings& settings,
                               const VoxelSceneViewReadback& voxel, rocks::uint32 minLit,
                               ShadingModelSceneCheck check) noexcept;

// 전파 radiance를 CPU 전파 참조와 대조한다(voxel.directRadiance가 R₀, voxel.radiance가 R₁ —
// 36.4c절 VC5). minAdded는 전파로 밝아져야 하는 voxel 하한이다.
void CheckVoxelBounce(const char* label, const rocks::render::VoxelConeTracingSettings& settings,
                      const VoxelSceneViewReadback& voxel, rocks::uint32 minAdded,
                      ShadingModelSceneCheck check) noexcept;

// 장면 V 반사 1회 run(43.5a절 BW1)을 본다: 첫 프레임과 광원·장면이 같은 직접광 프레임은 직접광을
// 다시 주입하지 않고(단계 비트 0) 이어 쓴 radiance가 CPU 주입 참조와 허용 안이다.
void CheckVoxelInjectionReuse(const char* label, const ShadingModelSceneReadback& run,
                              ShadingModelSceneCheck check) noexcept;

// 장면 V 반투명 GI 볼륨(36.4e절 VC7a)을 본다: 판 run(볼륨 켬)의 직접광 프레임 Deferred 볼륨이 CPU
// 셀 추적(TraceVoxelTranslucencyIrradiance — 셰이더와 같은 셀 중심)과 허용 안이고 빛을 받은 셀이
// 충분하며, 볼륨 끔 run과 비교해 두 경로 장면 색이 판이 덮은 픽셀(판 없는 run과 다른 픽셀) 안에서만
// 밝아진다.
void CheckVoxelTranslucencyVolume(const char* label, const ShadingModelSceneReadback& volumeOn,
                                  const ShadingModelSceneReadback& volumeOff,
                                  const ShadingModelSceneReadback& withoutSlab,
                                  ShadingModelSceneCheck check) noexcept;

// 장면 T(34.2절 RS10e2 — contact shadow)를 대조한다: 그림자 프레임 Deferred 장면 색이 광원 끈 판 +
// (contact 끈 판 − 광원 끈 판) × (1 − CPU 가림)(Renderer ComputeContactShadowReference — readback
// 깊이·GBuffer·광원 데이터)과 허용 안(경계 픽셀 제외)이고 가림이 장면 색을 바꾼 픽셀 ≥ 256, 그림자
// 없는 직접광 프레임과 Forward+ view(contact 없음 — UE)는 contact 끈 판과 byte 같다.
// 장면 G holdout 판(46.5절 HO2 — DefaultLit 큐브가 holdout)을 대조한다. 두 경로 장면 색(직접광·
// 그림자 프레임)에서 다음을 본다:
// - 지원 끈 판(supportOff)은 전파 끈 판(propagateOff)과 byte 같다.
// - 켠 판(holdout)의 holdout 큐브 안쪽 픽셀은 정확히 (0, 0, 0, 1)(half)이고, 그런 픽셀이 256
//   이상이며, 전파 끈 판에서는 그 값이 아니다(공허한 통과 방지).
// - 그 큐브에서 2 픽셀 넘게 떨어진 픽셀은 전파 끈 판과 byte 같다.
void CheckAlphaHoldoutScene(const char* label, const ShadingModelSceneReadback& holdout,
                            const ShadingModelSceneReadback& propagateOff,
                            const ShadingModelSceneReadback& supportOff,
                            ShadingModelSceneCheck check) noexcept;

void CheckContactShadowScene(const char* label, const ShadingModelSceneReadback& on,
                             const ShadingModelSceneReadback& off,
                             const ShadingModelSceneReadback& lightOff, rocks::Allocator& allocator,
                             ShadingModelSceneCheck check) noexcept;

// 장면 T 반투명 판(34.4절 RS10f — contact shadow를 켠 반투명 머티리얼)을 대조한다: Deferred view
// 그림자 프레임에서 판 픽셀(slab 번호 인스턴스 안쪽)의 켬 판 장면 색 = 끈 판 − CPU 가림(머티리얼
// 규칙, 판 표면 위치 — CPU 기하) × α·directional 몫((끈 판 − 판 없는 배경) − (광원 끈 판 − 판 없는
// 광원 끈 배경) — Additive)이 허용 안(경계 제외)이고 가려진 판 픽셀 ≥ 256, Forward+ view는 켬·끈
// 판이 byte 같다.
void CheckTranslucentContactShadowScene(const char* label, const ShadingModelSceneReadback& on,
                                        const ShadingModelSceneReadback& off,
                                        const ShadingModelSceneReadback& lightOff,
                                        const ShadingModelSceneReadback& background,
                                        const ShadingModelSceneReadback& backgroundLightOff,
                                        rocks::uint32 slab, rocks::Allocator& allocator,
                                        ShadingModelSceneCheck check) noexcept;

// 면 광원 장면(32.14절 — N 캡슐 RS9e1, O rect·barn door RS9e2b: 장면 G 큐브에 point 자리만
// 다르다)의 직접광 프레임 두 경로를 CPU 식과 대조하고, comparison(같은 큐브의 다른 광원 판 — 구
// 광원 또는 barn door 없음)의 CPU 기대값과 대조 허용보다 다른 픽셀 하한(구현이 그 갈래를 쓰는가)을
// 본다. 그림자 프레임이 있으면 두 경로가 같다.
void CheckAreaLightScene(const char* label, const ShadingModelSceneReadback& comparison,
                         const ShadingModelSceneReadback& run,
                         ShadingModelSceneCheck check) noexcept;

// 장면 G 밖의 셰이딩 모델(장면 H·I·J·K)을 rect light로 비춘 판(run.rectLight)의 직접광 두 경로를
// CPU 식과 대조한다. comparison은 같은 장면의 point 판이다. 큐브마다 CPU 기대값이 대조 허용보다
// 다른 픽셀이 있어야 한다: rect 반사를 빠뜨리거나 다른 lobe의 값을 쓰는 구현이면 그 픽셀이
// 어긋난다.
void CheckRectLightModels(const char* label, const ShadingModelSceneReadback& comparison,
                          const ShadingModelSceneReadback& run,
                          ShadingModelSceneCheck check) noexcept;

// 장면 G (f)를 대조한다.
void CheckShadingModelOverlap(const char* label, const ShadingModelOverlapReadback& run,
                              ShadingModelSceneCheck check) noexcept;

// 다른 장면 대조 파일(MaterialSceneTransmission)이 같이 쓰는 helper다.
// readback 장면 색(RGBA16Float) 픽셀 pixel의 rgb와 알파다.
rocks::Vec3d ShadingModelColorAt(const rocks::Array<rocks::uint8>& bytes,
                                 rocks::usize pixel) noexcept;
double ShadingModelAlphaAt(const rocks::Array<rocks::uint8>& bytes, rocks::usize pixel) noexcept;

// Deferred가 보는 표면(GBuffer 양자화 — DecodeGBuffer(EncodeGBuffer))과 그 법선·GBuffer AO다.
ReferenceSurface ShadingModelQuantizedSurface(const ReferenceSurface& surface,
                                              const rocks::Vec3d& normal,
                                              rocks::Vec3d& quantizedNormal,
                                              double& gbufferAo) noexcept;

// 장면 I 큐브의 profile 행이다(A·문턱·반투명 큐브는 profile A 행, B는 B 행 — 렌더러 표 상태, 없음은
// 행 0).
rocks::uint32 SubsurfaceProfileCubeRow(const ShadingModelSceneReadback& run,
                                       rocks::uint32 cube) noexcept;

// atlas readback 행 row의 열 column texel을 셰이더처럼 해독한 값이다(Unorm16은 값 / 65535,
// Float16은 half). 행이 atlas 높이 밖이면 행 0이다(셰이더 SubsurfaceProfileRow). readback이 없으면
// 0이다.
rocks::Vec4d SubsurfaceProfileAtlasTexel(const ShadingModelSceneReadback& run, rocks::uint32 row,
                                         rocks::uint32 column) noexcept;

} // namespace sandbox

// 직접광 공용 함수다(Docs/Design/Renderer 24.5절 RS1d·25.3절 RS2a — Forward+ base pass와 Deferred 조명
// pass가 같은 함수를 부른다). UE ForwardLightingCommon.ush·DeferredLightingCommon.ush
// GetDynamicLightingSplit·GetLocalLightAttenuation, CapsuleLightIntegrate.ush CreateCapsuleIntegrateLight,
// ShadingModels.ush DefaultLitBxDF·ClearCoatBxDF·SubsurfaceBxDF·TwoSidedBxDF·ClothBxDF(RS9a1 — Renderer 32.3절,
// CLEAR_COAT_BOTTOM_NORMAL 두 값 — 32.4절 RS9a2)·SpecularGGX·EnergyNormalization·New_a2, BRDF.ush SphereMaxNoH·D_GGX·D_InvGGX·Vis_Cloth·
// Vis_SmithJointApprox·F_Schlick, CapsuleLight.ush SphereHorizonCosWrap를 그대로 옮겼다. 그림자 항은 26.7절(RS3c),
// 에너지 보존 항은 UE 기본처럼 끈다. 광원 데이터 배치는 Renderer/LightGrid.h PackForwardLightData와 같다
// (UE도 clustered deferred가 같은 ForwardLightData를 읽는다 — 이름은 그대로 둔다).
//
// include하기 전에 광원 데이터(float4 Buffer — 그림자 view 데이터가 광원들 뒤에 붙는다, 26.7절),
// grid(uint Buffer), 그림자 atlas(Texture2D<float>)·그 짝 샘플러, subsurface profile atlas(Texture2D float4 —
// 32.6.13절 RS9b2a) 이름을 정의한다:
//   #define DIRECT_LIGHTING_LIGHT_DATA forwardLight_lightData
//   #define DIRECT_LIGHTING_LIGHT_GRID forwardLight_lightGrid
//   #define DIRECT_LIGHTING_SHADOW_ATLAS forwardLight_shadowAtlas
//   #define DIRECT_LIGHTING_SHADOW_SAMPLER forwardLight_shadowAtlasSampler
//   #define SUBSURFACE_PROFILE_ATLAS forwardLight_subsurfaceProfileAtlas
//   #define DIRECT_LIGHTING_LIGHT_PROFILE_ATLAS forwardLight_lightProfileAtlas  // LTC 표 + IES(32.14.6절 RS9e3)
//   #define DIRECT_LIGHTING_LIGHT_PROFILE_ATLAS_SAMPLER forwardLight_lightProfileAtlasSampler
//   #define DIRECT_LIGHTING_RECT_ATLAS forwardLight_rectLightAtlas  // rect source texture(32.14.5절 RS9e2c)
//   #define DIRECT_LIGHTING_RECT_ATLAS_SAMPLER forwardLight_rectLightAtlasSampler
//   #define TOON_PROFILE_ATLAS forwardLight_toonProfileAtlas // TOON_SHADING이 1일 때(ToonShading 5절, Texture2DArray)
//   #define SPECULAR_PROFILE_ATLAS forwardLight_specularProfileAtlas // LAYERED_SLAB_SHADING이 1일 때(LayeredSurface
//                                             // 12.3절, Texture2DArray)
//   #define DIRECT_LIGHTING_RECEIVER_BIAS 1   // Deferred 조명만(UE Deferred 수신자 bias — 26.7절)
//   #define DIRECT_LIGHTING_TRANSMISSION 1    // Deferred 조명만(UE USE_TRANSMISSION profile 투과 — 32.6.19절)
//   #define DIRECT_LIGHTING_CONTACT_SHADOWS 1 // Deferred 조명만(UE SUPPORT_CONTACT_SHADOWS — 34.2절 RS10e, 장면
//                                             // 텍스처 이름 CONTACT_SHADOW_*는 Deferred/ContactShadows.rsh)
//   #define DIRECT_LIGHTING_CLOUD_SHADOW 1    // Deferred 조명만(44.5d절 VC4b3 — 대기 광원 directional에 구름
//                                             // 그림자 맵 표본을 곱한다, CloudShadowSampling 상수와
//                                             // cloudShadowMaps 묶음·Fog/VolumetricCloudShadowSample.rsh를 먼저)
//   #define DIRECT_LIGHTING_CLOUD_SHADOW 2    // 반투명·물만(44.5d절 VC4b3b — directional 번호 0 광원에
//                                             // DirectLightingSurface::directionalCloudShadow(정점 보간
//                                             // 값)를 곱한다)
//   #define DIRECT_LIGHTING_ATMOSPHERE_TRANSMITTANCE 1 // Deferred 조명·Forward+ 불투명·반투명 조명 볼륨 주입만(53.6절 —
//                                             // 켠 대기 광원의 색을 표면마다 우주 색 × 투과율로 바꾼다)
//   #define DIRECT_LIGHTING_HETEROGENEOUS_VOLUME_SHADOW 1 // Deferred 조명·반투명만(47.5e절 HV6a·HV6b — 광원 칸
//                                             // 10.y ≥ 0인 광원 기여에 이종 볼륨 그림자 맵 표본을 곱한다,
//                                             // Beer 텍스처 heterogeneousVolumeShadowMaps·짝 샘플러와 AVSM
//                                             // 버퍼 heterogeneousVolumeShadowAvsm)
//   #define DIRECT_LIGHTING_VIRTUAL_SHADOWS 1 // 가상 그림자의 광원을 읽는 pass(Docs/Design/VirtualShadows 8.8절). 풀에
//                                             // 그리지 않는 형식에서는 켜도 읽지 않는다. 자원 이름 둘을 함께 정한다:
//   #define DIRECT_LIGHTING_VIRTUAL_SHADOW_PAGES forwardLight_virtualShadowPages // 페이지 표와 맵 자료
//   #define DIRECT_LIGHTING_VIRTUAL_SHADOW_POOL forwardLight_virtualShadowPool   // 깊이의 풀
//   #define DIRECT_LIGHTING_SHADOW_VOLUME 1   // 면이 아니라 부피 속의 점을 비추는 pass만. 가상 그림자의 거친 페이지를
//                                             // 읽고 면의 치우침을 쓰지 않는다
//   #include "/Engine/Private/Lighting/DirectLighting.rsh"
//
// 사용 예(Deferred 조명 pass — 해독한 GBuffer 표면):
//   DirectLightingSurface lit;
//   lit.translatedWorldPosition = P;
//   lit.normal = gbuffer.normal;
//   lit.cameraVector = V;
//   lit.svPosition = svPosition;
//   lit.shading = MakeShadingParameters(surface);
//   const float3 direct = EvaluateDirectLighting(lit);
#pragma once

#include "/Engine/Private/Color/ColorSpaces.rsh"
#include "/Engine/Private/Shading/DiffuseTerms.rsh"
#include "/Engine/Private/Shading/SurfaceShading.rsh"
#include "/Engine/Private/Shading/ClearCoatBottomNormal.rsh"
#include "/Engine/Private/Shading/IrisNormal.rsh"
#include "/Engine/Private/Lighting/IesProfile.rsh"
#include "/Engine/Private/Shading/HairShading.rsh"
#include "/Engine/Private/Shading/SubsurfaceProfileShading.rsh"
#include "/Engine/Private/Lighting/RectLight.rsh"
#include "/Engine/Generated/RendererShaders/ViewConstants.rsh"
#include "/Engine/Shared/ViewFlagDefinitions.h"
#if TOON_SHADING
#include "/Engine/Private/Shading/ToonShading.rsh"
#endif

#ifndef DIRECT_LIGHTING_RECEIVER_BIAS
#define DIRECT_LIGHTING_RECEIVER_BIAS 0
#endif

#ifndef DIRECT_LIGHTING_TRANSMISSION
#define DIRECT_LIGHTING_TRANSMISSION 0
#endif

#ifndef DIRECT_LIGHTING_CONTACT_SHADOWS
#define DIRECT_LIGHTING_CONTACT_SHADOWS 0
#endif

// 광선 추적 그림자(Docs/Design/RayScene 7장)다. Deferred 조명만 켜고, 마스크 이름 DIRECT_LIGHTING_RAY_SHADOW_MASK
// (Texture2DArray float2 — 그리는 사각형 크기, 층은 광원 칸 9)를 함께 정의한다.
#ifndef DIRECT_LIGHTING_RAY_SHADOWS
#define DIRECT_LIGHTING_RAY_SHADOWS 0
#endif

// 표면 구름 그림자(44.5d절 VC4b3 — UE GetAtmosphereAndCloudAttenuation)다: 0 없음, 1 픽셀마다 맵 표본
// (Deferred 조명 PS).
#ifndef DIRECT_LIGHTING_CLOUD_SHADOW
#define DIRECT_LIGHTING_CLOUD_SHADOW 0
#endif

// 물체별 반투명 그림자 받기(Renderer 52.12절 TLV6c4 — UE 반투명 그림자 투영은 불투명 화면 그림자 mask만)다. Deferred
// 조명과 Forward+ 불투명 pass가 1로 정의한다(TranslucentShadowResources를 translucentShadow로 묶는다). 반투명·볼륨
// 주입·안개는 0이다(UE).
#ifndef DIRECT_LIGHTING_TRANSLUCENT_SHADOWS
#define DIRECT_LIGHTING_TRANSLUCENT_SHADOWS 0
#endif

// 이종 볼륨 그림자(47.5e절 HV6a — UE RenderVolumetricShadowMaskForLight·반투명 조명 볼륨 주입)다: 0 없음, 1 광원 칸
// 10.y의 기록으로 Beer·AVSM 그림자 맵을 표본해 기여에 곱한다(Deferred 조명 PS·반투명 pass).
#ifndef DIRECT_LIGHTING_HETEROGENEOUS_VOLUME_SHADOW
#define DIRECT_LIGHTING_HETEROGENEOUS_VOLUME_SHADOW 0
#endif

// 화소별 대기 투과율(53.6절 — UE USE_ATMOSPHERE_TRANSMITTANCE)이다.
#ifndef DIRECT_LIGHTING_ATMOSPHERE_TRANSMITTANCE
#define DIRECT_LIGHTING_ATMOSPHERE_TRANSMITTANCE 0
#endif

#ifndef DIRECT_LIGHTING_VIRTUAL_SHADOWS
#define DIRECT_LIGHTING_VIRTUAL_SHADOWS 0
#endif

// 가상 그림자의 화면 마스크(Docs/Design/VirtualShadows 6.1절)다. GBuffer가 있는 Deferred 직접광만 켜고, 텍스처
// virtualShadowDirectionalMask와 virtualShadowLocalMask를 선언한다.
#ifndef DIRECT_LIGHTING_VIRTUAL_SHADOW_MASKS
#define DIRECT_LIGHTING_VIRTUAL_SHADOW_MASKS 0
#endif

#ifndef DIRECT_LIGHTING_SHADOW_VOLUME
#define DIRECT_LIGHTING_SHADOW_VOLUME 0
#endif

#include "/Engine/Private/VirtualShadow/VirtualShadowFormat.rsh"
// 이 셰이더가 가상 그림자를 읽는가다.
#define DIRECT_LIGHTING_READS_VIRTUAL_SHADOWS (DIRECT_LIGHTING_VIRTUAL_SHADOWS && VIRTUAL_SHADOW_POOL_FORMAT)

#if DIRECT_LIGHTING_ATMOSPHERE_TRANSMITTANCE
#include "/Engine/Private/Lighting/AtmosphereTransmittance.rsh"
#endif

#if DIRECT_LIGHTING_HETEROGENEOUS_VOLUME_SHADOW
#define HETEROGENEOUS_VOLUME_SHADOW_DATA DIRECT_LIGHTING_LIGHT_DATA
#define HETEROGENEOUS_VOLUME_SHADOW_MAPS heterogeneousVolumeShadowMaps
#define HETEROGENEOUS_VOLUME_SHADOW_SAMPLER heterogeneousVolumeShadowMapsSampler
#define HETEROGENEOUS_VOLUME_SHADOW_AVSM heterogeneousVolumeShadowAvsm
#include "/Engine/Private/HeterogeneousVolumes/HeterogeneousVolumeShadowSampling.rsh"
#endif

// 볼륨 안개 광원 칸(10 — Renderer 40.5b절 VF2)을 읽는가다(볼륨 안개 산란 CS만 켠다).
#ifndef DIRECT_LIGHTING_VOLUMETRIC
#define DIRECT_LIGHTING_VOLUMETRIC 0
#endif

// 수신자 깊이 상한이다(UE LightSpacePixelDepthForOpaque — clear 1로 남은 atlas 영역은 늘 빛).
static const float ShadowMaxReceiverDepth = 0.99999;
// SSS 그림자 표본에서 쓰지 않은 깊이로 보는 문턱이다(UE CalculateShadowVisibilityTransmittanceFactor
// bSubsurface — 저장 깊이 > 0.99는 가리지 않는다, ShadowFilteringCommon.ush:153–159).
static const float ShadowSubsurfaceUnwrittenDepth = 0.99;
// SSS 그림자 density를 쓰지 않는 픽셀의 표지(음수)다.
static const float ShadowNoSubsurfaceDensity = -1.0;
// UE SubsurfaceDensityFromOpacity(DeferredShadingCommon.ush:216–219): −0.05·log(1 − min(opacity, 0.99)).
static const float SubsurfaceDensityScale = 0.05;
static const float SubsurfaceMaxOpacity = 0.99;
// UE SubsurfaceBxDF(ShadingModels.ush:716–751): in scatter 지수와 세기(opacity 0 → 3, 1 → 0.1), wrap 확산
// (w 0.5, n 1.5).
static const float SubsurfaceInScatterPower = 12.0;
static const float SubsurfaceInScatterAtZeroOpacity = 3.0;
static const float SubsurfaceInScatterAtFullOpacity = 0.1;
static const float SubsurfaceWrap = 0.5;
static const float SubsurfaceWrapPower = 1.5;
// UE ParticipatingMediaCommon.ush PARTICIPATING_MEDIA_MIN_TRANSMITTANCE·MIN_MFP_METER다.
static const float ParticipatingMediaMinTransmittance = 1.0e-12;
static const float ParticipatingMediaMinMfpMeter = 1.0e-12;
// UE TwoSidedBxDF(ShadingModels.ush:940–951): wrap 0.5, 산란 분포 D_GGX(0.6², −V·L)다.
static const float TwoSidedWrap = 0.5;
static const float TwoSidedScatterAlpha = 0.6;
// UE ClearCoatBxDF(ShadingModels.ush:358–590): 위층 F0(IOR 1.5 — polyurethane), coat roughness 하한, 굴절률
// 역수, 굴절 내적 하한(NaN 방지)이다.
static const float ClearCoatF0 = 0.04;
static const float ClearCoatMinRoughness = 0.02;
static const float ClearCoatEta = 1.0 / 1.5;
static const float ClearCoatMinRefractedCosine = 0.001;
// UE SimpleClearCoatTransmittance(BRDF.ush:733–)의 투과 색 하한이다.
static const float ClearCoatMinTransmittanceColor = 0.0001;
// UE D_InvGGX(BRDF.ush:685–690)의 A다.
static const float InverseGgxAmplitude = 4.0;
// UE EyeBxDF(ShadingModels.ush:1013–1015): caustic 지수 lerp(12, 1, IrisNoL), Caustic = 0.8 + 0.2(Power + 1) ×
// saturate(CausticNormal·L)^Power다. SSS 그림자 density는 1이다(UE ShadowProjectionPixelShader.usf bIsEyeOrHair).
static const float EyeCausticMaxPower = 12.0;
static const float EyeCausticBase = 0.8;
static const float EyeCausticScale = 0.2;
static const float EyeSubsurfaceShadowDensity = 1.0;

#if !defined(DIRECT_LIGHTING_LIGHT_DATA) || !defined(DIRECT_LIGHTING_LIGHT_GRID) ||                \
    !defined(DIRECT_LIGHTING_SHADOW_ATLAS) || !defined(DIRECT_LIGHTING_SHADOW_SAMPLER)
#error "DIRECT_LIGHTING_* must name the light data, light grid, shadow atlas and its sampler"
#endif

#include "/Engine/Private/Lighting/ForwardLightData.rsh"
#include "/Engine/Private/Lighting/ForwardLightGrid.rsh"
#include "/Engine/Private/Shadow/PointShadowFace.rsh"
#if DIRECT_LIGHTING_READS_VIRTUAL_SHADOWS
#define VIRTUAL_SHADOW_MAPS DIRECT_LIGHTING_VIRTUAL_SHADOW_PAGES
#define VIRTUAL_SHADOW_POOL DIRECT_LIGHTING_VIRTUAL_SHADOW_POOL
#include "/Engine/Private/VirtualShadow/VirtualShadowSampling.rsh"
#if DIRECT_LIGHTING_VIRTUAL_SHADOW_MASKS
#include "/Engine/Private/VirtualShadow/VirtualShadowMask.rsh"
#endif
#endif

// 그림자 view 데이터의 view당 float4 수다(Renderer/ShadowSetup.h ShadowViewFloat4Count — 26.7절).
static const uint ShadowViewFloat4Count = 9u;

// 광원 함수 atlas 표본(32.14.7절 RS9e4 — 위 종류 번호를 쓴다)이다.
#include "/Engine/Private/Lighting/LightFunction.rsh"
#if DIRECT_LIGHTING_TRANSLUCENT_SHADOWS
#include "/Engine/Private/Shadow/TranslucentShadowCommon.rsh"
#endif

// UE ApproximateHG(ShadingModels.ush:568–577)의 등방 위상 정규화 값과 분모 하한이다.
static const float ApproximateHgIsotropicPhase = 0.5;
static const float ApproximateHgMinDenominator = 1e-5;

struct ForwardLight {
    float3 position;
    float invRadius;
    float3 color;
    float falloffExponent;
    float3 direction;
    uint kind;
    uint channels;
    float cosOuterCone;
    float invCosConeDifference;
    float sourceRadius;
    float softSourceRadius;
    float3 tangent;
    float sourceLength;
    float specularScale;
    float diffuseScale;
    // 동적 그림자 광원인가(UE ShadowedBits — 아니면 그림자 항이 표면 AO다, 30.4절 개정 121)다.
    bool castsShadows;
    // 동적 그림자를 드리운다(UE ShadowedBits > 1 — 구운 mask뿐인 광원은 거짓).
    bool castsDynamicShadows;
    // profile 투과 광원인가(UE Transmission() — 그림자 광원만, 32.6.19절)다.
    bool transmission;
    // 그림자(26.7절): 첫 그림자 view 데이터의 광원 데이터 안 float4 위치·그림자 view 수(0이면 그림자
    // 없음)·해상도 fade alpha·sharpen 배율이다.
    uint shadowFirst;
    uint shadowCount;
    float shadowFade;
    float shadowSharpen;
    // 구운 그림자 mask의 채널 표지다(하나만 1이거나 모두 0 — UE ShadowMapChannelMask, 30.6.6절 RS7e2b).
    float4 staticShadowChannel;
    bool usesStaticShadow;
    // 구운 물체의 그림자가 따로 있는가다. 구운 mask가 없는 화소가 읽는다.
    bool hasStaticCasterViews;
    // directional의 거리 fade다(칸 7.xy — UE DistanceFadeMAD). mask를 쓰는 광원만 읽는다.
    float2 distanceFade;
    // rect barn door(UE RectLightBarnCosAngle·RectLightBarnLength — 32.14절 RS9e2b)와 source texture atlas
    // 슬롯(UV offset xy·scale zw, 최대 mip — 무효면 texture 없음, 32.14.5절 RS9e2c)이다. rect만 읽는다.
    float rectBarnCosAngle;
    float rectBarnLength;
    float4 rectAtlasUv;
    float rectAtlasMaxMip;
    // directional의 물체별 그림자 수다(칸 8.x — 53.3절, cascade 데이터 뒤에 이어진다. 다른 종류는 0).
    uint objectShadowCount;
    // IES profile의 광원 profile atlas slice다(없으면 −1 — UE IESAtlasIndex, 32.14.6절 RS9e3). local만 읽는다.
    float iesSlice;
    // 광원 함수 정보의 시작 float4 번호다(0이면 없음 — 32.14.7절 RS9e4). 모든 광원 종류가 읽는다.
    float lightFunctionRow;
#if DIRECT_LIGHTING_CONTACT_SHADOWS
    // contact shadow 칸 9(34.2절 RS10e — 길이(WS면 음수), 시전·비시전 세기, 평가 대상)다. Deferred 조명만 읽는다.
    float contactShadowLength;
    float contactShadowCastingIntensity;
    float contactShadowNonCastingIntensity;
    bool contactShadowEligible;
#endif
#if DIRECT_LIGHTING_RAY_SHADOWS
    // 광선 추적 그림자 마스크의 층 + 1이다(0이면 그림자 맵을 읽는다).
    uint rayShadowLayer;
#endif
#if DIRECT_LIGHTING_READS_VIRTUAL_SHADOWS
    // 가상 그림자의 첫 맵 번호 + 1이다. 0이면 그림자 atlas를 읽는다.
    uint virtualShadow;
    // 화면 마스크의 자리를 쓰는 광원인가다.
    bool takesVirtualShadowMask;
    // 화면 마스크에서 읽은 그림자다. 음수면 읽지 않았으므로 페이지를 읽는다.
    float virtualShadowMask;
    // 막은 물체까지의 거리를 두께로 보고 밀도를 곱하는 표면인가다. 광원을 읽을 때는 거짓이고 표면을 아는 쪽이 정한다.
    bool virtualShadowMeasuresThickness;
#endif
#if DIRECT_LIGHTING_VOLUMETRIC
    // 볼륨 안개 산란 배율(칸 10.x)과 볼륨 안개 그림자(표지 bit 2 — Renderer 40.5b절 VF2)다.
    float volumetricScatteringIntensity;
    bool castsVolumetricShadow;
#endif
#if DIRECT_LIGHTING_TRANSLUCENT_SHADOWS
    // 칸 10(z·w = 그 광원의 반투명 그림자 첫 float4 위치·수 — 52.12절 TLV6c4)이다.
    float4 translucentShadowCell;
#endif
};

#if DIRECT_LIGHTING_CONTACT_SHADOWS
#include "/Engine/Private/Deferred/ContactShadows.rsh"
#endif

ForwardLight LoadForwardLight(uint index) {
    const uint base = index * ForwardLightFloat4Count;
    const float4 d0 = DIRECT_LIGHTING_LIGHT_DATA[base];
    const float4 d1 = DIRECT_LIGHTING_LIGHT_DATA[base + 1u];
    const float4 d2 = DIRECT_LIGHTING_LIGHT_DATA[base + 2u];
    const float4 d3 = DIRECT_LIGHTING_LIGHT_DATA[base + 3u];
    const float4 d4 = DIRECT_LIGHTING_LIGHT_DATA[base + 4u];
    const float4 d5 = DIRECT_LIGHTING_LIGHT_DATA[base + 5u];
    ForwardLight light;
    light.position = d0.xyz;
    light.invRadius = d0.w;
    light.color = d1.xyz;
    light.falloffExponent = d1.w;
    light.direction = d2.xyz;
    // 정수 값 float(종류 + 4·channel)다(denormal 묶음이 아니다 — 24.4절).
    const uint kindAndChannels = (uint)(d2.w + 0.5);
    light.kind = kindAndChannels % ForwardLightChannelScale;
    light.channels = kindAndChannels / ForwardLightChannelScale;
    light.cosOuterCone = d3.x;
    light.invCosConeDifference = d3.y;
    light.sourceRadius = d3.z;
    light.softSourceRadius = d3.w;
    light.tangent = d4.xyz;
    light.sourceLength = d4.w;
    light.specularScale = d5.x;
    light.diffuseScale = d5.y;
    // 정수 값 float 표지다(bit 0 그림자, bit 1 투과 — 32.6.19절).
    const uint flags = (uint)(d5.z + 0.5);
    light.castsShadows = (flags & ForwardLightFlagShadows) != 0u;
    light.castsDynamicShadows = light.castsShadows && (flags & ForwardLightFlagMaskOnly) == 0u;
    light.transmission = (flags & ForwardLightFlagTransmission) != 0u;
    const uint staticShadowBits = (flags >> ForwardLightStaticShadowShift) & ForwardLightStaticShadowMask;
    light.usesStaticShadow = staticShadowBits != 0u;
    light.hasStaticCasterViews = (flags & ForwardLightFlagStaticCasters) != 0u;
    light.staticShadowChannel =
        float4((staticShadowBits & 1u) != 0u ? 1.0 : 0.0, (staticShadowBits & 2u) != 0u ? 1.0 : 0.0,
               (staticShadowBits & 4u) != 0u ? 1.0 : 0.0, (staticShadowBits & 8u) != 0u ? 1.0 : 0.0);
    const float4 d6 = DIRECT_LIGHTING_LIGHT_DATA[base + 6u];
    light.shadowFirst = (uint)(d6.x + 0.5);
    light.shadowCount = ForwardLightShadowViewCount(d6.y);
    light.shadowFade = d6.z;
    light.shadowSharpen = d6.w;
    const float4 d7 = DIRECT_LIGHTING_LIGHT_DATA[base + 7u];
    light.rectBarnCosAngle = d7.x;
    light.rectBarnLength = d7.y;
    light.distanceFade = d7.xy;
    light.iesSlice = d7.z;
    light.lightFunctionRow = d7.w;
    light.rectAtlasUv = DIRECT_LIGHTING_LIGHT_DATA[base + 8u];
    light.rectAtlasMaxMip = d5.w;
    light.objectShadowCount =
        light.kind == ForwardLightKindDirectional ? (uint)(light.rectAtlasUv.x + 0.5) : 0u;
#if DIRECT_LIGHTING_CONTACT_SHADOWS
    const float4 d9 = DIRECT_LIGHTING_LIGHT_DATA[base + 9u];
    light.contactShadowLength = d9.x;
    light.contactShadowCastingIntensity = d9.y;
    light.contactShadowNonCastingIntensity = d9.z;
    light.contactShadowEligible = ForwardLightContactShadowEligible(d9.w);
#endif
#if DIRECT_LIGHTING_RAY_SHADOWS
    light.rayShadowLayer = ForwardLightRayShadowLayer(DIRECT_LIGHTING_LIGHT_DATA[base + 9u].w);
#endif
#if DIRECT_LIGHTING_READS_VIRTUAL_SHADOWS
    light.virtualShadow = ForwardLightVirtualShadow(d6.y);
#if DIRECT_LIGHTING_VIRTUAL_SHADOW_MASKS
    light.takesVirtualShadowMask = TakesVirtualShadowMask(d6.y, DIRECT_LIGHTING_LIGHT_DATA[base + 9u].w);
#else
    light.takesVirtualShadowMask = false;
#endif
    light.virtualShadowMask = -1.0;
    light.virtualShadowMeasuresThickness = false;
#endif
#if DIRECT_LIGHTING_VOLUMETRIC
    light.volumetricScatteringIntensity = DIRECT_LIGHTING_LIGHT_DATA[base + 10u].x;
    light.castsVolumetricShadow = (flags & ForwardLightFlagVolumetricShadow) != 0u;
#endif
#if DIRECT_LIGHTING_TRANSLUCENT_SHADOWS
    light.translucentShadowCell = DIRECT_LIGHTING_LIGHT_DATA[base + 10u];
#endif
    return light;
}

// local 광원의 거리 감쇠의 창, 스폿의 원뿔, rect의 앞뒤를 곱한 값이다(UE GetLocalLightAttenuation·RadialAttenuation·
// SpotAttenuation). L은 표면에서 광원 중심으로 가는 단위 벡터다. 역제곱 감쇠의 1 ÷ 거리²은 들어 있지 않다.
float ForwardLocalLightMask(ForwardLight light, float3 L, float distSqr) {
    float mask = 1.0;
    if (light.falloffExponent == 0.0) {
        mask = Pow2(saturate(1.0 - Pow2(distSqr * Pow2(light.invRadius))));
    } else {
        mask = pow(1.0 - saturate(distSqr * Pow2(light.invRadius)), light.falloffExponent);
    }

    if (light.kind == ForwardLightKindSpot) {
        mask *= Pow2(saturate((dot(L, light.direction) - light.cosOuterCone) * light.invCosConeDifference));
    }

    // rect 면 뒤는 빛이 없다(32.14절 RS9e2b).
    if (light.kind == ForwardLightKindRect && dot(light.direction, L) < 0.0) {
        mask = 0.0;
    }

    return mask;
}

// UE BxDFContext(등방 몫)다.
struct ForwardBxDFContext {
    float NoV;
    float NoL;
    float VoL;
    float NoH;
    float VoH;
};

// UE Init(Context, N, V, L)이다.
ForwardBxDFContext InitForwardBxDFContext(float3 N, float3 V, float3 L) {
    ForwardBxDFContext context;
    context.NoL = dot(N, L);
    context.NoV = dot(N, V);
    context.VoL = dot(V, L);
    const float invLenH = rsqrt(2.0 + 2.0 * context.VoL);
    context.NoH = saturate((context.NoL + context.NoV) * invLenH);
    context.VoH = saturate(invLenH + invLenH * context.VoL);
    return context;
}

// UE SphereMaxNoH(BRDF.ush:63–137): 구 광원 안에서 NoH가 가장 큰 방향으로 반사 문맥을 옮긴다. newton이면 Newton
// 한 번으로 다듬는다(UE bNewtonIteration — ClearCoat 아래 법선이 켜지면 위층만 끈다, ShadingModels.ush:401).
void ForwardSphereMaxNoH(inout ForwardBxDFContext context, float sinAlpha, bool newton) {
    if (sinAlpha > 0.0) {
        const float cosAlpha = sqrt(1.0 - Pow2(sinAlpha));
        const float RoL = 2.0 * context.NoL * context.NoV - context.VoL;
        if (RoL >= cosAlpha) {
            context.NoH = 1.0;
            context.VoH = abs(context.NoV);
        } else {
            const float rInvLengthT = sinAlpha * rsqrt(1.0 - RoL * RoL);
            float NoTr = rInvLengthT * (context.NoV - RoL * context.NoL);
            float VoTr = rInvLengthT * (2.0 * context.NoV * context.NoV - 1.0 - RoL * context.VoL);
            if (newton) {
                const float NxLoV = sqrt(saturate(1.0 - Pow2(context.NoL) - Pow2(context.NoV) - Pow2(context.VoL) +
                                                  2.0 * context.NoL * context.NoV * context.VoL));
                const float NoBr = rInvLengthT * NxLoV;
                const float VoBr = rInvLengthT * NxLoV * 2.0 * context.NoV;
                const float NoLVTr = context.NoL * cosAlpha + context.NoV + NoTr;
                const float VoLVTr = context.VoL * cosAlpha + 1.0 + VoTr;
                const float p = NoBr * VoLVTr;
                const float q = NoLVTr * VoLVTr;
                const float s = VoBr * NoLVTr;
                const float xNum = q * (-0.5 * p + 0.25 * VoBr * NoLVTr);
                const float xDenom = p * p + s * (s - 2.0 * p) +
                                     NoLVTr * ((context.NoL * cosAlpha + context.NoV) * Pow2(VoLVTr) +
                                               q * (-0.5 * (VoLVTr + context.VoL * cosAlpha) - 0.5));
                const float twoX1 = 2.0 * xNum / (Pow2(xDenom) + Pow2(xNum));
                const float sinTheta = twoX1 * xDenom;
                const float cosTheta = 1.0 - twoX1 * xNum;
                NoTr = cosTheta * NoTr + sinTheta * NoBr;
                VoTr = cosTheta * VoTr + sinTheta * VoBr;
            }

            context.NoL = context.NoL * cosAlpha + NoTr;
            context.VoL = context.VoL * cosAlpha + VoTr;
            const float invLenH = rsqrt(2.0 + 2.0 * context.VoL);
            context.NoH = saturate((context.NoL + context.NoV) * invLenH);
            context.VoH = saturate(invLenH + invLenH * context.VoL);
        }
    }
}

// UE SphereHorizonCosWrap(Hermite 근사 — CapsuleLight.ush:74–104)다.
float ForwardSphereHorizonCosWrap(float NoL, float sinAlphaSqr) {
    const float sinAlpha = sqrt(sinAlphaSqr);
    if (NoL < sinAlpha) {
        NoL = max(NoL, -sinAlpha);
        NoL = Pow2(sinAlpha + NoL) / (4.0 * sinAlpha);
    }

    return NoL;
}

// UE 캡슐 광원 거리 bias(GetCapsule DistBiasSqr — DeferredLightingCommon.ush:303)다.
static const float CapsuleDistanceBiasSqr = 1.0;
// 거친 확산이 Lambert로 돌아가는 광원 크기(cm)다(UE SizeFadesOutDiffuseMicroRefl).
static const float RoughDiffuseFadeSize = 20.0;

// 같은 함수의 호출 자리를 하나로 합칠지다(ShaderSystem 16.7절 SSD113·SSD121). FXC는 호출 자리마다 함수를 펼쳐
// 컴파일이 몇 배로 느려지므로 합친다. DXC는 합쳐도 빨라지지 않고 GPU 시간만 늘어 합치지 않는다. DXC에서는 합치기
// 전과 같은 DXIL이 나오도록, 합칠 때만 쓰는 필드와 인자도 이 값으로 가른다.
#if defined(ROCKS_COMPILER_FXC)
#define MERGE_LIGHTING_CALL_SITES 1
#else
#define MERGE_LIGHTING_CALL_SITES 0
#endif

// UE FAreaLight의 구·선 광원 몫(CapsuleLightIntegrate.ush CreateAreaLight — Docs/Design/Renderer 32.14절 RS9e1)이다.
// diffuseL은 확산 쪽 대표 방향(선 광원이면 두 끝 방향의 평균), specularL은 반사 쪽 방향(선 광원이면 반사 광선에 가장
// 가까운 선 위 점), lineCosSubtended는 선이 이루는 각의 cos(선 광원이 아니면 1)이다.
struct ForwardAreaLight {
    float falloff;
    float NoL;
    float3 diffuseL;
    float3 specularL;
    float sphereSinAlpha;
    float sphereSinAlphaSoft;
    float lineCosSubtended;
    // rect light인가와 그 (보이는) 사각형이다(UE IsRectLight·AreaLight.Rect — 32.14절 RS9e2b). LTC를 쓰는
    // 모델은 반사를 사각형 적분으로 바꾼다.
    bool isRect;
    RectLightRect rect;
    // 거친 확산의 거칠기에 곱하는 무게다(UE DiffuseMicroReflWeight). 큰 광원일수록 0에 가깝다.
    float roughDiffuseWeight;
    // 확산·투과 몫에 곱하는 광원 색(UE FalloffColor — rect source texture, 아니면 1)이다. LTC 반사는 자기
    // 방향으로 따로 읽는다.
    float3 falloffColor;
#if MERGE_LIGHTING_CALL_SITES
    // rect 반사(LTC)의 값이다. EvaluateRectSpecular가 채우고 RectSpecularLobe가 읽는다. 0은 모델의 (바닥) lobe, 1은
    // SubsurfaceProfile의 둘째 lobe나 ClearCoat의 위층이다.
    float3 rectSpecular0;
    float3 rectSpecular1;
#endif
};

// rect가 아닌 면 광원의 빈 사각형이다(FXC는 모든 칸이 초기화된 struct를 요구한다).
RectLightRect EmptyRectLightRect() {
    RectLightRect rect;
    rect.origin = float3(0.0, 0.0, 0.0);
    rect.axisX = float3(1.0, 0.0, 0.0);
    rect.axisY = float3(0.0, 1.0, 0.0);
    rect.axisZ = float3(0.0, 0.0, 1.0);
    rect.extent = float2(0.0, 0.0);
    rect.fullExtent = float2(0.0, 0.0);
    rect.offset = float2(0.0, 0.0);
    rect.atlasUvOffset = float2(0.0, 0.0);
    rect.atlasUvScale = float2(0.0, 0.0);
    rect.atlasMaxMip = RectLightAtlasInvalidMip;
    return rect;
}

// UE ClosestPointLineToRay(CapsuleLight.ush:30–40)다.
float3 CapsuleClosestPointLineToRay(float3 line0, float3 line1, float length, float3 R) {
    const float3 line01 = line1 - line0;
    const float A = Pow2(length);
    const float B = dot(R, line01);
    const float t = saturate(dot(line0, B * R - line01) / (A - B * B));
    return line0 + t * line01;
}

// N은 BxDF 법선, V는 시선이다. directional은 길이가 0이다(렌더러가 0 아닌 길이를 받지 않는다).
ForwardAreaLight MakeForwardAreaLight(float3 toLight, ForwardLight light, float3 N, float3 V, float roughness,
                                      bool inverseSquared) {
    // UE GetCapsule: 두 끝 = ToLight ∓ 0.5 × 길이 × Tangent.
    const float length = light.sourceLength;
    const float3 line0 = toLight - 0.5 * length * light.tangent;
    const float3 line1 = toLight + 0.5 * length * light.tangent;
    ForwardAreaLight area;
    area.lineCosSubtended = 1.0;
    area.isRect = false;
    area.rect = EmptyRectLightRect();
    area.roughDiffuseWeight = saturate(1.0 - max(length, light.sourceRadius) / RoughDiffuseFadeSize);
    area.falloffColor = float3(1.0, 1.0, 1.0);
#if MERGE_LIGHTING_CALL_SITES
    area.rectSpecular0 = float3(0.0, 0.0, 0.0);
    area.rectSpecular1 = float3(0.0, 0.0, 0.0);
#endif
    if (length > 0.0) {
        // UE LineIrradiance(CapsuleLight.ush:60–72)다.
        const float invLength0 = rsqrt(dot(line0, line0));
        const float invLength1 = rsqrt(dot(line1, line1));
        const float invLength01 = invLength0 * invLength1;
        area.lineCosSubtended = dot(line0, line1) * invLength01;
        area.falloff = invLength01 / (area.lineCosSubtended * 0.5 + 0.5 + CapsuleDistanceBiasSqr * invLength01);
        const float3 diffuseL = 0.5 * (line0 * invLength0 + line1 * invLength1);
        area.NoL = dot(N, diffuseL);
        area.diffuseL = normalize(diffuseL);
    } else {
        const float distSqr = dot(line0, line0);
        area.falloff = rcp(distSqr + CapsuleDistanceBiasSqr);
        area.diffuseL = line0 * rsqrt(distSqr);
        area.NoL = dot(N, area.diffuseL);
    }

    if (light.sourceRadius > 0.0) {
        const float sinAlphaSqr = saturate(Pow2(light.sourceRadius) * area.falloff);
        area.NoL = ForwardSphereHorizonCosWrap(area.NoL, sinAlphaSqr);
    }

    area.NoL = saturate(area.NoL);
    area.falloff = inverseSquared ? area.falloff : 1.0;
    float3 specularToLight = line0;
    if (length > 0.0) {
        const float3 R = reflect(-V, N);
        specularToLight = CapsuleClosestPointLineToRay(line0, line1, length, R);
    }

    const float invDist = rsqrt(dot(specularToLight, specularToLight));
    area.specularL = specularToLight * invDist;
    const float a = Pow2(roughness);
    area.sphereSinAlpha = saturate(light.sourceRadius * invDist * (1.0 - a));
    area.sphereSinAlphaSoft = saturate(light.softSourceRadius * invDist);
    return area;
}

// rect light 면 광원이다(UE RectLightIntegrate.ush CreateAreaLight — 32.14절 RS9e2b): 보이는 사각형의 Lambert
// vector irradiance 방향이 확산·반사 대표 L, falloff는 휘도 1의 조도, NoL은 지평 근사다. 구·선 몫은 없다. 사각형이
// 보이지 않으면(barn door가 가림·면 뒤) NoL 0이다.
ForwardAreaLight MakeForwardRectAreaLight(float3 toLight, ForwardLight light, float3 N) {
    ForwardAreaLight area;
    area.isRect = true;
    area.rect = MakeRectLightRect(toLight, light.direction, light.tangent, light.sourceRadius, light.sourceLength,
                                  light.rectBarnCosAngle, light.rectBarnLength, light.rectAtlasUv,
                                  light.rectAtlasMaxMip);
    area.roughDiffuseWeight = 0.0;
    area.falloffColor = float3(1.0, 1.0, 1.0);
#if MERGE_LIGHTING_CALL_SITES
    area.rectSpecular0 = float3(0.0, 0.0, 0.0);
    area.rectSpecular1 = float3(0.0, 0.0, 0.0);
#endif
    area.lineCosSubtended = 1.0;
    area.sphereSinAlpha = 0.0;
    area.sphereSinAlphaSoft = 0.0;
    area.falloff = 0.0;
    area.NoL = 0.0;
    area.diffuseL = normalize(toLight);
    area.specularL = area.diffuseL;
    if (RectLightVisible(area.rect)) {
        float baseIrradiance = 0.0;
        float NoL = 0.0;
        area.diffuseL = RectIrradianceLambert(N, area.rect, baseIrradiance, NoL);
        area.specularL = area.diffuseL;
        area.falloff = baseIrradiance;
        area.NoL = NoL;
        // 확산 몫의 source texture 색(UE CreateAreaLight FalloffColor — 확산 L 방향)이다.
        area.falloffColor = SampleRectLightSource(area.diffuseL, area.rect);
    }

    return area;
}

// UE New_a2(ShadingModels.ush:122)다.
float ForwardAreaNewA2(float a2, float sinAlpha, float VoH) {
    return a2 + 0.25 * sinAlpha * (3.0 * sqrt(a2) + sinAlpha) / (VoH + 0.001);
}

// UE 선 광원 에너지 정규화의 문턱(EnergyNormalization — 1.0001·1e-5)이다.
static const float LineEnergyCosBias = 1.0001;
static const float LineEnergyMinA2 = 1e-5;

// UE EnergyNormalization(ShadingModels.ush:129–160)이다: 부드러운 구 → a2 넓힘, 구 광원·선 광원 에너지 배율.
float ForwardEnergyNormalization(inout float a2, float VoH, ForwardAreaLight area) {
    if (area.sphereSinAlphaSoft > 0.0) {
        a2 = saturate(a2 + Pow2(area.sphereSinAlphaSoft) / (VoH * 3.6 + 0.4));
    }

    float sphereA2 = a2;
    float energy = 1.0;
    if (area.sphereSinAlpha > 0.0) {
        sphereA2 = ForwardAreaNewA2(a2, area.sphereSinAlpha, VoH);
        energy = a2 / sphereA2;
    }

    if (area.lineCosSubtended < 1.0) {
        const float lineCosTwoAlpha = area.lineCosSubtended;
        const float lineTanAlpha = sqrt((LineEnergyCosBias - lineCosTwoAlpha) / (1.0 + lineCosTwoAlpha));
        const float lineA2 = ForwardAreaNewA2(sphereA2, lineTanAlpha, VoH);
        energy *= sqrt(sphereA2 / max(lineA2, LineEnergyMinA2));
    }

    return energy;
}

// UE D_GGX(a2 — BRDF.ush)다.
float ForwardDistributionGgx(float a2, float NoH) {
    const float d = (NoH * a2 - NoH) * NoH + 1.0;
    return a2 / (Pi * d * d);
}

// UE Vis_SmithJointApprox(BRDF.ush)다.
float ForwardVisibilitySmithJointApprox(float a2, float NoV, float NoL) {
    const float a = sqrt(a2);
    const float visibilityV = NoL * (NoV * (1.0 - a) + a);
    const float visibilityL = NoV * (NoL * (1.0 - a) + a);
    return 0.5 * rcp(visibilityV + visibilityL);
}

// UE D_InvGGX(BRDF.ush:685–690 — 옷감 asperity 산란)다.
float ForwardDistributionInverseGgx(float a2, float NoH) {
    const float d = (NoH - a2 * NoH) * NoH + a2;
    return rcp(Pi * (1.0 + InverseGgxAmplitude * a2)) * (1.0 + 4.0 * a2 * a2 / (d * d));
}

// UE SpecularGGX(등방): D_GGX(a2)·Energy × Vis_SmithJointApprox(a2) × F_Schlick(F90 = saturate(50·F0.g))다.
float3 ForwardSpecularGgx(float roughness, float3 specularColor, ForwardBxDFContext context, ForwardAreaLight area) {
    float a2 = Pow4(roughness);
    const float energy = ForwardEnergyNormalization(a2, context.VoH, area);
    const float distribution = ForwardDistributionGgx(a2, context.NoH) * energy;
    const float visibility = ForwardVisibilitySmithJointApprox(a2, context.NoV, area.NoL);
    return (distribution * visibility) * ForwardFresnelSchlick(specularColor, context.VoH);
}

// UE DualSpecularGGX(ShadingModels.ush:194–208): lobe마다 α²·EnergyNormalization, D = lerp(D_GGX(α0²)·E0,
// D_GGX(α1²)·E1, mix), Vis = Vis_SmithJointApprox(평균 거칠기 α² — EnergyNormalization 전), F = F_Schlick다.
float3 ForwardDualSpecularGgx(float averageRoughness, SubsurfaceProfileLobes lobes, float3 specularColor,
                              ForwardBxDFContext context, ForwardAreaLight area) {
    const float averageA2 = Pow4(averageRoughness);
    float lobe0A2 = Pow4(lobes.roughness0);
    float lobe1A2 = Pow4(lobes.roughness1);
    const float lobe0Energy = ForwardEnergyNormalization(lobe0A2, context.VoH, area);
    const float lobe1Energy = ForwardEnergyNormalization(lobe1A2, context.VoH, area);
    const float distribution = lerp(ForwardDistributionGgx(lobe0A2, context.NoH) * lobe0Energy,
                                    ForwardDistributionGgx(lobe1A2, context.NoH) * lobe1Energy, lobes.mix);
    const float visibility = ForwardVisibilitySmithJointApprox(averageA2, context.NoV, area.NoL);
    return (distribution * visibility) * ForwardFresnelSchlick(specularColor, context.VoH);
}

// UE Diffuse_Burley(BRDF.ush:163–169 — 재정규화 없는 Burley 2012 원식)다. DiffuseTerms.rsh DiffuseBurley(Lagarde
// 재정규화)와 다른 식이라 이름에 2012를 붙인다.
float3 ForwardDiffuseBurley2012(float3 diffuseColor, float roughness, float NoV, float NoL, float VoH) {
    const float fd90 = 0.5 + 2.0 * VoH * VoH * roughness;
    const float fdV = 1.0 + (fd90 - 1.0) * Pow5(1.0 - NoV);
    const float fdL = 1.0 + (fd90 - 1.0) * Pow5(1.0 - NoL);
    return diffuseColor * (InversePi * fdV * fdL);
}

// 이 view가 거친 확산을 쓰는가다.
bool ForwardRoughDiffuseEnabled() {
    return (viewFlags & VIEW_FLAG_ROUGH_DIFFUSE) != 0u;
}

// 미세면 확산이다(UE MATERIAL_ROUGHDIFFUSE — 꺼지면 Lambert). context는 구 광원 보정(SphereMaxNoH) 전의 값이다.
float3 ForwardDiffuse(float3 diffuseColor, float roughness, ForwardBxDFContext context, ForwardAreaLight area) {
    float3 diffuse = DiffuseLambert(diffuseColor);
    if (ForwardRoughDiffuseEnabled()) {
        diffuse = DiffuseRough(diffuseColor, roughness * area.roughDiffuseWeight, context.NoV, area.NoL, context.VoH);
    }

    return diffuse;
}

#if LAYERED_SLAB_SHADING
#include "/Engine/Private/Layered/LayeredSlabShading.rsh"
#endif

// rect 광원의 반사(LTC) lobe 하나다. 컴파일러마다 갈리는 곳은 여기와 ForwardLightContribution의 모델 갈래뿐이다.
// lobe는 상수이고 0이 모델의 (바닥) lobe, 1이 SubsurfaceProfile의 둘째 lobe나 ClearCoat의 위층이다. 나머지 인자는
// EvaluateRectSpecular가 그 lobe에 쓰는 값과 같아야 한다(두 갈래의 화소 값이 같아야 한다).
#if MERGE_LIGHTING_CALL_SITES
float3 RectSpecularLobe(ForwardAreaLight area, uint lobe, float roughness, float3 f0, float3 N, float3 V) {
    return lobe == 0u ? area.rectSpecular0 : area.rectSpecular1;
}
#else
// 함수로 감싸면 DXC가 내는 명령의 차례가 달라지므로 매크로로 바로 부른다.
#define RectSpecularLobe(area, lobe, roughness, f0, N, V) RectGgxApproxLtc(roughness, f0, N, V, (area).rect)
#endif

// UE DefaultLitBxDF(등방)의 확산·반사다. closure 조명 pass에서는 slab의 바닥 lobe다.
void ForwardDefaultLitBxDF(ShadingParameters shading, float3 N, float3 V, ForwardAreaLight area,
                           out float3 diffuse, out float3 specular) {
#if LAYERED_SLAB_SHADING
    LayeredSlabBxDF(shading, N, V, area, diffuse, specular);
#else
    diffuse = float3(0.0, 0.0, 0.0);
    specular = float3(0.0, 0.0, 0.0);
    if (area.NoL > 0.0) {
        ForwardBxDFContext context = InitForwardBxDFContext(N, V, area.specularL);
        const float weight = area.falloff * area.NoL;
        diffuse = ForwardDiffuse(shading.diffuseColor, shading.roughness, context, area) * weight;
        ForwardSphereMaxNoH(context, area.sphereSinAlpha, true);
        context.NoV = saturate(abs(context.NoV) + 1e-5);
        // rect는 GGX를 사각형 위에서 LTC로 적분한다(UE RectGGXApproxLTC — ShadingModels.ush:271).
        specular = area.isRect ? RectSpecularLobe(area, 0u, shading.roughness, shading.f0, N, V)
                               : weight * ForwardSpecularGgx(shading.roughness, shading.f0, context, area);
    }
#endif
}

// 광원 하나의 BxDF 결과다(UE FDirectLighting — 광원 색·mask·그림자를 곱하기 전, 투과는 TransmissionShadow를
// 곱한다).
struct ForwardDirectLightingTerms {
    float3 diffuse;
    float3 specular;
    float3 transmission;
};

ForwardDirectLightingTerms ForwardDefaultLitTerms(ShadingParameters shading, float3 N, float3 V,
                                                  ForwardAreaLight area) {
    ForwardDirectLightingTerms terms;
    ForwardDefaultLitBxDF(shading, N, V, area, terms.diffuse, terms.specular);
    terms.transmission = float3(0.0, 0.0, 0.0);
    return terms;
}

// UE SimpleClearCoatTransmittance(BRDF.ush:733–)다: 바닥층 base color를 정규화 두께 1 층의 투과 색으로 보고
// 굴절 경로 길이로 흡수한다. coverage는 UE처럼 metallic이다.
float3 ForwardClearCoatTransmittance(float NoL, float NoV, float metallic, float3 baseColor) {
    float3 transmittance = float3(1.0, 1.0, 1.0);
    if (metallic > 0.0) {
        const float thinDistance = rcp(NoV) + rcp(NoL);
        const float3 transmittanceColor = DiffuseLambert(baseColor);
        const float3 extinction =
            -log(max(transmittanceColor, float3(ClearCoatMinTransmittanceColor, ClearCoatMinTransmittanceColor,
                                                ClearCoatMinTransmittanceColor))) /
            2.0;
        const float3 opticalDepth = extinction * max(thinDistance - 2.0, 0.0);
        transmittance = lerp(float3(1.0, 1.0, 1.0), exp(-opticalDepth), metallic);
    }

    return transmittance;
}

// UE ClearCoatBxDF(ShadingModels.ush:358–562, 이방 없음·rect 없음)다. customData0 = ClearCoat, customData1 =
// ClearCoatRoughness다. 위층은 F0 0.04 GGX, 바닥층은 위층 Fresnel 두 번 통과·굴절 내적(RefractClearCoatContext)·
// 투과 흡수를 거친 DefaultLit이다. 에너지 보존 항은 UE 기본(끔)이다. N은 BxDF 법선(area의 NoL·falloff를 만든
// 법선 — CLEAR_COAT_BOTTOM_NORMAL이면 아래 법선), Nspec은 위 법선이다(32.4절 RS9a2 — 끄면 둘이 같다). 켜면 위층
// 문맥은 Nspec으로 Newton 없이 만들고, 바닥층은 아래 법선으로 내적을 다시 계산(모두 saturate)한 뒤 원래 구
// 광원 각으로 SphereMaxNoH(Newton)를 다시 한다(UE :443–483).
ForwardDirectLightingTerms ForwardClearCoatBxDF(ShadingParameters shading, float3 N, float3 Nspec, float3 V,
                                                ForwardAreaLight area) {
    ForwardDirectLightingTerms terms;
    terms.diffuse = float3(0.0, 0.0, 0.0);
    terms.specular = float3(0.0, 0.0, 0.0);
    terms.transmission = float3(0.0, 0.0, 0.0);
    // 모든 항이 NoL을 곱한다(UE도 NoL 0이면 0).
    if (!(area.NoL > 0.0)) {
        return terms;
    }

    const float clearCoat = shading.customData0;
    const float coatRoughness = max(shading.customData1, ClearCoatMinRoughness);
    ForwardBxDFContext context = InitForwardBxDFContext(Nspec, V, area.specularL);
    // 위층: 바닥층 roughness로 정한 구 광원 각을 coat roughness 몫으로 바꾼다(UE RoughnessCompensation — 바닥층
    // roughness는 254/255 이하라 역이 있다).
    const float coatAlpha = coatRoughness * coatRoughness;
    float compensation = 1.0 - Pow2(shading.roughness);
    compensation = compensation > 0.0 ? (1.0 - coatAlpha) / compensation : 0.0;
    ForwardAreaLight coatArea = area;
    coatArea.sphereSinAlpha = saturate(area.sphereSinAlpha * compensation);
    ForwardSphereMaxNoH(context, coatArea.sphereSinAlpha, CLEAR_COAT_BOTTOM_NORMAL == 0);
    context.NoV = saturate(abs(context.NoV) + 1e-5);
    // rect는 VoH 대신 NoV다(UE ShadingModels.ush:403–404).
    context.VoH = area.isRect ? context.NoV : context.VoH;
    const float fc = Pow5(1.0 - context.VoH);
    const float coatFresnel = fc + (1.0 - fc) * ClearCoatF0;
    if (area.isRect) {
        const float3 coatF0 = float3(ClearCoatF0, ClearCoatF0, ClearCoatF0);
        terms.specular = clearCoat * RectSpecularLobe(area, 1u, coatRoughness, coatF0, Nspec, V);
    } else {
        float coatA2 = Pow2(coatAlpha);
        const float coatEnergy = ForwardEnergyNormalization(coatA2, context.VoH, coatArea);
        const float coatVisibility = ForwardVisibilitySmithJointApprox(coatA2, context.NoV, area.NoL);
        const float coatDistribution = ForwardDistributionGgx(coatA2, context.NoH) * coatEnergy;
        terms.specular = clearCoat * (area.falloff * area.NoL * coatDistribution * coatVisibility * coatFresnel);
    }

    // 위층 Fresnel을 들어갈 때·나올 때 두 번 지난다(UE USE_ENERGY_CONSERVATION 0 — 1 − F).
    float fresnelCoeff = 1.0 - coatFresnel;
    fresnelCoeff *= fresnelCoeff;
#if CLEAR_COAT_BOTTOM_NORMAL
    {
        // 바닥층 내적을 아래 법선으로 다시 계산한다(UE :449–483 — VoL도 saturate라 Init의 부호 있는 VoL과 다르다).
        const float3 L = area.specularL;
        const float3 H = normalize(V + L);
        context.NoH = saturate(dot(N, H));
        context.NoV = saturate(dot(N, V));
        context.NoL = saturate(dot(N, L));
        context.VoL = saturate(dot(V, L));
        context.VoH = saturate(dot(V, H));
        ForwardSphereMaxNoH(context, area.sphereSinAlpha, true);
        context.NoV = saturate(abs(context.NoV) + 1e-5);
    }
#endif
    // 바닥층 문맥(UE RefractClearCoatContext — 굴절을 내적으로 전한다, 굴절 혼합 근사 ShadingModels.ush:322–326).
    const float refractionBlend = (0.63 - 0.22 * context.VoH) * context.VoH - 0.745;
    const float refractionProjection = refractionBlend * context.NoH;
    const float bottomNoV = clamp(ClearCoatEta * context.NoV - refractionProjection, ClearCoatMinRefractedCosine, 1.0);
    const float bottomNoL = clamp(ClearCoatEta * context.NoL - refractionProjection, ClearCoatMinRefractedCosine, 1.0);
    // rect의 바닥층 VoH는 바닥층 NoV다(UE ShadingModels.ush:503).
    const float bottomVoH =
        area.isRect ? bottomNoV : saturate(ClearCoatEta * context.VoH - refractionBlend);
    const float bottomNoH = context.NoH;
    const float3 transmission = ForwardClearCoatTransmittance(bottomNoL, bottomNoV, shading.metallic, shading.baseColor);

    const float3 defaultDiffuse = (area.falloff * area.NoL) * DiffuseLambert(shading.diffuseColor);
    terms.diffuse = lerp(defaultDiffuse, fresnelCoeff * transmission * defaultDiffuse, clearCoat);

    // rect 바닥층 반사는 V 그대로 LTC다(UE ShadingModels.ush:515–521 — LTC는 굴절 방향에 맞추지 않았다).
    if (area.isRect) {
        const float3 defaultSpecular = RectSpecularLobe(area, 0u, shading.roughness, shading.f0, N, V);
        terms.specular += lerp(defaultSpecular, fresnelCoeff * transmission * defaultSpecular, clearCoat);
        return terms;
    }

    // 바닥층 반사: 굴절 문맥의 D·Vis를 DefaultLit 반사와 함께 쓴다(UE — NoL은 DefaultLit과 맞추려고 원래 값).
    float a2 = Pow4(shading.roughness);
    const float energy = ForwardEnergyNormalization(a2, context.VoH, area);
    const float visibility = ForwardVisibilitySmithJointApprox(a2, bottomNoV, area.NoL);
    const float distribution = ForwardDistributionGgx(a2, bottomNoH);
    const float3 bottomFresnel = ForwardFresnelSchlick(shading.f0, bottomVoH);
    const float3 defaultFresnel = ForwardFresnelSchlick(shading.f0, context.VoH);
    const float common = energy * area.falloff * area.NoL * distribution * visibility;
    terms.specular += common * lerp(defaultFresnel, fresnelCoeff * transmission * bottomFresnel, clearCoat);
    return terms;
}

// UE SubsurfaceBxDF(ShadingModels.ush:716–751)다: DefaultLit에 wrap 확산 back scatter와 시선 방향 in scatter의
// 투과를 더한다. 투과 색은 subsurfaceColor를 기준 거리(View subsurfaceTransmittanceDistance — UE
// r.SSS.SubSurfaceColorAsTansmittanceAtDistance)의 투과율로 보고 1 m의 Beer-Lambert 색에 원래 명도를 입힌 값과
// SSS 그림자 값(transmittance — UE TransmittanceOrOpticalThickness)으로 섞는다. gbufferAo는 GBuffer AO다. terms는
// 같은 입력의 ForwardDefaultLitTerms 결과다. MERGE_LIGHTING_CALL_SITES면 호출자가 한 자리에서 구해 넘긴다.
ForwardDirectLightingTerms ForwardSubsurfaceBxDF(
#if MERGE_LIGHTING_CALL_SITES
    ForwardDirectLightingTerms terms,
#endif
    ShadingParameters shading, float3 N, float3 V, ForwardAreaLight area, float transmittance, float gbufferAo) {
#if !MERGE_LIGHTING_CALL_SITES
    ForwardDirectLightingTerms terms = ForwardDefaultLitTerms(shading, N, V, area);
#endif
    // UE AreaLight.DiffuseL이다.
    const float3 L = area.diffuseL;
    const float opacity = shading.opacity;
    const float3 subsurfaceColor = shading.subsurfaceColor;
    const float inScatter = PowPositive(saturate(dot(L, -V)), SubsurfaceInScatterPower) *
                            lerp(SubsurfaceInScatterAtZeroOpacity, SubsurfaceInScatterAtFullOpacity, opacity);
    const float wrappedDiffuse =
        PowPositive(saturate((dot(N, L) + SubsurfaceWrap) / (1.0 + SubsurfaceWrap)), SubsurfaceWrapPower) *
        ((SubsurfaceWrapPower + 1.0) / (1.0 + SubsurfaceWrap));
    const float normalContribution = lerp(1.0, wrappedDiffuse, opacity);
    const float backScatter = gbufferAo * normalContribution / (2.0 * Pi);
    // UE TransmittanceToExtinction·ExtinctionToTransmittance(ParticipatingMediaCommon.ush:170–185)다.
    const float3 extinction =
        -log(clamp(subsurfaceColor, float3(ParticipatingMediaMinTransmittance, ParticipatingMediaMinTransmittance,
                                           ParticipatingMediaMinTransmittance),
                   float3(1.0, 1.0, 1.0))) /
        max(ParticipatingMediaMinMfpMeter, subsurfaceTransmittanceDistance);
    const float3 rawTransmittedColor = exp(-extinction);
    const float3 transmittedColor =
        HsvToRgb(float3(RgbToHsvBranchless(rawTransmittedColor).xy, RgbToHsvBranchless(subsurfaceColor).z));
    terms.transmission = area.falloff * lerp(backScatter, 1.0, inScatter) *
                         lerp(transmittedColor, subsurfaceColor, transmittance);
    return terms;
}

// 표면의 profile 반사 lobe다(UE GetProfileDualSpecular — View viewFlags SubsurfaceViewDualSpecular면 atlas
// 이중 lobe(Deferred view), 아니면 단일 lobe(UE FORWARD_SHADING)). 광원과 무관하므로 EvaluateDirectLighting이 픽셀마다
// 한 번 구한다(atlas 크기 질의·Load를 광원마다 하지 않는다). profile 모델이 아니면 단일 lobe다(쓰지 않는다).
SubsurfaceProfileLobes ForwardSubsurfaceProfileLobes(ShadingParameters shading) {
    // 한 변수로 돌려준다(FXC는 갈래마다 struct를 return하면 초기화되지 않은 값으로 본다 — X4000).
    SubsurfaceProfileLobes lobes = SubsurfaceProfileSingleLobe(shading.roughness);
    if (shading.shadingModel == ShadingModelSubsurfaceProfile &&
        (viewFlags & SubsurfaceViewDualSpecular) != 0u) {
        lobes = SubsurfaceProfileDualSpecular(SubsurfaceProfileRow(shading.subsurfaceProfile), shading.roughness,
                                              shading.opacity);
    }

    return lobes;
}

// 표면의 profile 투과 값이다(32.6.19절 RS9b2c1 — 광원과 무관해 EvaluateDirectLighting이 픽셀마다 한 번 구한다).
// enabled는 DIRECT_LIGHTING_TRANSMISSION(Deferred 조명 pass) ∧ SubsurfaceProfile 픽셀이다(UE
// bHasSubsurfaceTransmission). 광원마다 투과 광원일 때만 쓴다(point는 32.7절 RS9b2c2).
struct ForwardProfileTransmission {
    bool enabled;
    uint row;
    SubsurfaceTransmissionParams params;
    // 광학 깊이 식의 법선 배율(UE NormalScale × 0.5)이다.
    float normalScale;
    // UE CalculateEncodedOpticalDepth의 법선 축소 위치(카메라 상대 world)다.
    float3 shrunkPosition;
    // 광학 깊이에서 두께를 되돌려 쓰는 화소다(Docs/Design/LayeredSurface 11.1절 LSD33). UE의 과블러 보정 제곱과
    // 점광원의 소광 배율은 두께를 바꾸므로 쓰지 않는다.
    bool measuresThickness;
};

// UE CalculateEncodedOpticalDepth의 축소 위치다: 화면 위치 S = (clip.x, clip.y, clip.w)에서 normalScale × view 법선을
// 뺀 값을 view 공간에서 푼다(32.6.19절 — v'.z = v.z − NS·Vn.z, v'.x = (S.x − NS·Vn.x − v'.z·P20 − P30) / P00, y도 같다,
// P = viewToClip 행 벡터). jitter 항(P20·P21)까지 UE와 같다.
float3 SubsurfaceShrunkPosition(float3 P, float3 N, float normalScale) {
    const float3 viewPosition = mul(float4(P, 1.0), translatedWorldToView).xyz;
    const float3 viewNormal = mul(N, (float3x3)translatedWorldToView);
    const float4 clip = mul(float4(viewPosition, 1.0), viewToClip);
    float3 shrunk;
    shrunk.z = viewPosition.z - normalScale * viewNormal.z;
    shrunk.x = (clip.x - normalScale * viewNormal.x - shrunk.z * viewToClip[2][0] - viewToClip[3][0]) / viewToClip[0][0];
    shrunk.y = (clip.y - normalScale * viewNormal.y - shrunk.z * viewToClip[2][1] - viewToClip[3][1]) / viewToClip[1][1];
    return mul(float4(shrunk, 1.0), viewToTranslatedWorld).xyz;
}

ForwardProfileTransmission ForwardSubsurfaceProfileTransmission(ShadingParameters shading, float3 P, float3 N) {
    // 한 변수로 모든 칸을 채워 돌려준다(FXC X4000).
    ForwardProfileTransmission transmission;
    transmission.enabled = false;
    transmission.row = 0u;
    transmission.params.extinctionScale = 0.0;
    transmission.params.normalScale = 0.0;
    transmission.params.scatteringDistribution = 0.0;
    transmission.params.oneOverIor = 1.0;
    transmission.normalScale = 0.0;
    transmission.shrunkPosition = P;
    transmission.measuresThickness = false;
#if DIRECT_LIGHTING_TRANSMISSION
    if (shading.shadingModel == ShadingModelSubsurfaceProfile) {
        transmission.enabled = true;
        transmission.row = SubsurfaceProfileRow(shading.subsurfaceProfile);
        transmission.params = SubsurfaceProfileTransmissionParams(transmission.row);
        transmission.normalScale = transmission.params.normalScale * SubsurfaceTransmissionNormalScaleFactor;
        transmission.shrunkPosition = SubsurfaceShrunkPosition(P, N, transmission.normalScale);
    }

#if LAYERED_SLAB_SHADING
    if (LayeredScatterKind(shading.slab.state) == LayeredScatterDiffusion) {
        transmission.enabled = true;
        transmission.measuresThickness = true;
        transmission.params = LayeredScatterTransmissionParams(shading.slab);
        transmission.normalScale = transmission.params.normalScale * SubsurfaceTransmissionNormalScaleFactor;
        transmission.shrunkPosition = SubsurfaceShrunkPosition(P, N, transmission.normalScale);
    }
#endif
#endif
    return transmission;
}

// UE ApproximateHG(ShadingModels.ush:568–577)다: Henyey-Greenstein 근사(등방 0.5 정규화).
float ApproximateHg(float cosJ, float g) {
    const float g2 = g * g;
    const float gcos = 1.0 - g * cosJ;
    return ApproximateHgIsotropicPhase * (1.0 - g2) / max(ApproximateHgMinDenominator, gcos * gcos);
}

// UE SubsurfaceProfileBxDF(ShadingModels.ush:592–669, 32.6.13절 RS9b2a)다: Burley 확산과 profile 반사(lobes —
// ForwardSubsurfaceProfileLobes). energy 항은 Rocks에 없다(다른 모델과 같다). 투과(USE_TRANSMISSION
// — 32.6.19절 RS9b2c1)는 transmissionActive일 때 encodedOpticalDepth(그림자 y — UE TransmittanceOrOpticalThickness)를
// 해독한 광학 깊이의 투과 profile × falloff × 위상(굴절 시선과 −L)이다. UE 투과 항은 NoL과 무관하므로(뒷면 픽셀이 대상)
// NoL > 0 갈래 밖에서 만든다.
ForwardDirectLightingTerms ForwardSubsurfaceProfileBxDF(ShadingParameters shading, float3 N, float3 V,
                                                        ForwardAreaLight area, SubsurfaceProfileLobes lobes,
                                                        ForwardProfileTransmission transmission,
                                                        bool transmissionActive, float encodedOpticalDepth) {
    ForwardDirectLightingTerms terms;
    terms.diffuse = float3(0.0, 0.0, 0.0);
    terms.specular = float3(0.0, 0.0, 0.0);
    terms.transmission = float3(0.0, 0.0, 0.0);
#if DIRECT_LIGHTING_TRANSMISSION
    if (transmissionActive) {
        const float opticalDepth = (1.0 - encodedOpticalDepth) * SubsurfaceMaxTransmissionProfileDistance;
        const float3 profile = SubsurfaceTransmissionProfile(transmission.row, opticalDepth);
        const float3 refractedV = refract(V, -N, transmission.params.oneOverIor);
        // UE AreaLight.DiffuseL이다.
        const float phase = ApproximateHg(dot(-area.diffuseL, refractedV), transmission.params.scatteringDistribution);
        terms.transmission = profile * (area.falloff * phase);
    }
#endif
    if (area.NoL > 0.0) {
        ForwardBxDFContext context = InitForwardBxDFContext(N, V, area.specularL);
        ForwardSphereMaxNoH(context, area.sphereSinAlpha, true);
        context.NoV = saturate(abs(context.NoV) + 1e-5);
        const float averageRoughness = lerp(lobes.roughness0, lobes.roughness1, lobes.mix);
        const float weight = area.falloff * area.NoL;
        // 거친 확산을 켜면 DefaultLit과 같은 식이다(UE — 문맥은 여기서 구 광원 보정 뒤의 값이다).
        terms.diffuse = weight * (ForwardRoughDiffuseEnabled()
                                      ? ForwardDiffuse(shading.diffuseColor, shading.roughness, context, area)
                                      : ForwardDiffuseBurley2012(shading.diffuseColor, shading.roughness, context.NoV,
                                                                 area.NoL, context.VoH));
        // rect는 lobe마다 LTC를 섞는다(UE ShadingModels.ush:638–643).
        terms.specular = area.isRect
                             ? lerp(RectSpecularLobe(area, 0u, lobes.roughness0, shading.f0, N, V),
                                    RectSpecularLobe(area, 1u, lobes.roughness1, shading.f0, N, V), lobes.mix)
                             : weight * ForwardDualSpecularGgx(averageRoughness, lobes, shading.f0, context, area);
#if LAYERED_SLAB_SHADING
        terms.specular *= LayeredGlintFactor(shading.slab, Pow2(averageRoughness),
                                             area.isRect ? 0.0 : area.sphereSinAlpha, N, V, area.specularL);
#endif
    }

    return terms;
}

// UE TwoSidedBxDF(ShadingModels.ush:845–957의 활성 갈래)다: DefaultLit에 뒷면 wrap NoL과 GGX(0.6²) 산란
// 분포의 투과를 더한다. terms는 ForwardSubsurfaceBxDF와 같다.
ForwardDirectLightingTerms ForwardTwoSidedBxDF(
#if MERGE_LIGHTING_CALL_SITES
    ForwardDirectLightingTerms terms,
#endif
    ShadingParameters shading, float3 N, float3 V, ForwardAreaLight area) {
#if !MERGE_LIGHTING_CALL_SITES
    ForwardDirectLightingTerms terms = ForwardDefaultLitTerms(shading, N, V, area);
#endif
    const float3 L = area.diffuseL;
    const float wrapNoL = saturate((-dot(N, L) + TwoSidedWrap) / Pow2(1.0 + TwoSidedWrap));
    const float VoL = dot(V, L);
    const float scatter = ForwardDistributionGgx(Pow2(TwoSidedScatterAlpha), saturate(-VoL));
    terms.transmission = area.falloff * wrapNoL * scatter * shading.subsurfaceColor;
    return terms;
}

// UE ClothBxDF(ShadingModels.ush:674–714)다: GGX 반사와 asperity 산란(inverse GGX·Vis_Cloth(Neubelt)·fuzz 색
// Fresnel)을 cloth(customData0)로 섞는다. fuzz 색은 subsurfaceColor다. 에너지 보존 항은 UE 기본(끔)이다.
ForwardDirectLightingTerms ForwardClothBxDF(ShadingParameters shading, float3 N, float3 V, ForwardAreaLight area) {
    ForwardDirectLightingTerms terms;
    terms.diffuse = float3(0.0, 0.0, 0.0);
    terms.specular = float3(0.0, 0.0, 0.0);
    terms.transmission = float3(0.0, 0.0, 0.0);
    if (area.NoL > 0.0) {
        ForwardBxDFContext context = InitForwardBxDFContext(N, V, area.specularL);
        ForwardSphereMaxNoH(context, area.sphereSinAlpha, true);
        context.NoV = saturate(abs(context.NoV) + 1e-5);
        const float weight = area.falloff * area.NoL;
        // rect의 GGX 층은 LTC다(UE ShadingModels.ush:685–688).
        const float3 specular1 = area.isRect
                                     ? RectSpecularLobe(area, 0u, shading.roughness, shading.f0, N, V)
                                     : weight * ForwardSpecularGgx(shading.roughness, shading.f0, context, area);
        const float distribution2 = ForwardDistributionInverseGgx(Pow4(shading.roughness), context.NoH);
        const float visibility2 = rcp(4.0 * (area.NoL + context.NoV - area.NoL * context.NoV));
        // asperity 층은 FalloffColor를 곱한다(UE ClothBxDF Spec2 — rect source texture).
        const float3 specular2 = area.falloffColor * weight * (distribution2 * visibility2) *
                                 ForwardFresnelSchlick(shading.subsurfaceColor, context.VoH);
        terms.diffuse = weight * DiffuseLambert(shading.diffuseColor);
        terms.specular = lerp(specular1, specular2, shading.customData0);
    }

    return terms;
}

// UE EyeBxDF(ShadingModels.ush:959–1050 — IRIS_NORMAL 0, rect 없음, 에너지 보존 끔: Docs/Design/Renderer 32.10절
// RS9b5a)다. 반사는 DefaultLit lobe(SphereMaxNoH Newton 없음)에 F0 = specular × 0.08의 스칼라 Fresnel(F90 1)이다.
// 확산은 Transmission 몫(SSS 그림자를 받는다)이다: lerp(Sclera = NoL, Iris = IrisNoL × Caustic, IrisMask) × (1 − F) ×
// Lambert. IrisNormal = IrisPlaneNormal, CausticNormal = normalize(lerp(IrisNormal, −N, IrisMask × IrisDistance))다.
ForwardDirectLightingTerms ForwardEyeBxDF(ShadingParameters shading, float3 N, float3 V, ForwardAreaLight area) {
    ForwardDirectLightingTerms terms;
    terms.diffuse = float3(0.0, 0.0, 0.0);
    const float irisMask = shading.customData0;
    const float irisDistance = shading.customData1;
#if IRIS_NORMAL
    // 두 법선은 픽셀 법선 기준 차이 코드다(32.10.4절 RS9b5b — UE ShadingModels.ush:962–968).
    const float3 causticNormal = DecodeIrisNormalDelta(shading.irisCausticCode, N);
    const float3 irisNormal = DecodeIrisNormalDelta(shading.irisPlaneNormalCode, N);
#else
    const float3 irisNormal = DecodeOctahedral(shading.irisPlaneNormalCode * 2.0 - 1.0);
    const float3 causticNormal = normalize(lerp(irisNormal, -N, irisMask * irisDistance));
#endif
    ForwardBxDFContext context = InitForwardBxDFContext(N, V, area.specularL);
    ForwardSphereMaxNoH(context, area.sphereSinAlpha, false);
    context.NoV = saturate(abs(context.NoV) + 1e-5);
    // rect는 VoH 대신 NoV이고 반사는 LTC다(UE ShadingModels.ush:985–1000).
    context.VoH = area.isRect ? context.NoV : context.VoH;
    const float f0 = shading.specular * DielectricSpecularScale;
    const float fc = Pow5(1.0 - context.VoH);
    const float fresnel = fc + (1.0 - fc) * f0;
    if (area.isRect) {
        terms.specular = RectSpecularLobe(area, 0u, shading.roughness, float3(f0, f0, f0), N, V);
    } else {
        float a2 = Pow4(shading.roughness);
        const float energy = ForwardEnergyNormalization(a2, context.VoH, area);
        const float visibility = ForwardVisibilitySmithJointApprox(a2, context.NoV, area.NoL);
        const float distribution = ForwardDistributionGgx(a2, context.NoH) * energy;
        const float specular = area.falloff * area.NoL * distribution * visibility * fresnel;
        terms.specular = float3(specular, specular, specular);
    }

    const float irisNoL = saturate(dot(irisNormal, area.specularL));
    const float power = lerp(EyeCausticMaxPower, 1.0, irisNoL);
    const float caustic =
        EyeCausticBase + EyeCausticScale * (power + 1.0) * pow(saturate(dot(causticNormal, area.specularL)), power);
    const float iris = irisNoL * caustic;
    const float sclera = area.NoL;
    terms.transmission = area.falloff * lerp(sclera, iris, irisMask) * (1.0 - fresnel) * DiffuseLambert(shading.diffuseColor);
    return terms;
}

#if TOON_SHADING
// UE SubstrateToonEvaluateCommon(SubstrateToonBSDF.ush, Docs/Design/ToonShading 6.1절)이다. 확산은 그림자 투과율을 이미
// 담았으므로 transmission 칸에 둔다. 호출자는 표면 그림자를 반사에만 곱한다. ramp 자리의 N·L은 부호가 있어 빛의
// 반대쪽도 ramp가 정한다. rampWeight는 광원 색을 곱하기 전의 무게와 무게 × ramp 자리다(6.2절 — TOON_UNIFIED_DIFFUSE면
// 확산에 ramp를 곱하지 않는다).
ForwardDirectLightingTerms ForwardToonBxDF(ShadingParameters shading, float3 N, float3 V, ForwardAreaLight area,
                                           float shadowTransmittance, out float2 rampWeight) {
    const ToonSurface toon = shading.toon;
    ForwardBxDFContext context = InitForwardBxDFContext(N, V, area.specularL);
    float highlight = 0.0;
    if (area.isRect) {
        highlight = dot(RectSpecularLobe(area, 0u, shading.roughness, shading.f0, N, V), float3(1.0, 1.0, 1.0) / 3.0);
    } else if (toon.anisotropy != 0.0) {
        // UE는 이방이면 구 광원 표본을 옮기지 않는다.
        const float3 H = normalize(V + area.specularL);
        const float3 Y = normalize(cross(N, toon.tangent));
        highlight = ToonAnisotropicHighlight(Pow2(shading.roughness), toon.anisotropy, context.NoH,
                                             dot(toon.tangent, H), dot(Y, H));
    } else {
        ForwardSphereMaxNoH(context, area.sphereSinAlpha, true);
        highlight = ToonHighlight(Pow4(shading.roughness), context.NoH);
    }

    const float transmittance = ToonShadowTransmittance(toon, shadowTransmittance);
    const float wrappedNoL = context.NoL * 0.5 + 0.5;
    const float rampPosition = toon.includeShadow ? wrappedNoL * transmittance : wrappedNoL;
    rampWeight = float2(1.0, rampPosition) * (transmittance * area.falloff);
#if TOON_UNIFIED_DIFFUSE
    const float3 diffuseRamp = float3(1.0, 1.0, 1.0);
#else
    const float3 diffuseRamp = ToonDiffuseRamp(toon, rampPosition);
#endif
    ForwardDirectLightingTerms terms;
    terms.diffuse = float3(0.0, 0.0, 0.0);
    terms.transmission =
        DiffuseLambert(shading.diffuseColor * diffuseRamp) * (area.falloff * (toon.includeShadow ? 1.0 : transmittance));
    // 반사도 FalloffColor를 곱한다(UE).
    terms.specular = area.falloffColor * shading.f0 * ToonSpecularRamp(toon, highlight) * (area.falloff * area.NoL);
    return terms;
}
#endif

#if MERGE_LIGHTING_CALL_SITES
// rect 반사(LTC)를 모델이 읽는 lobe마다 구해 area에 담는다. BxDF마다 부르면 FXC가 사각형 적분을 호출 자리마다 펼쳐
// 컴파일이 몇 배로 느려지므로 이 한 자리에서만 부른다(ShaderSystem 16.7절 SSD113). N은 BxDF 법선, coatNormal은
// ClearCoat 위층의 법선이다. shading.roughness는 rect 하한을 적용한 값이다.
void EvaluateRectSpecular(ShadingParameters shading, SubsurfaceProfileLobes profileLobes, float3 N, float3 coatNormal,
                          float3 V, inout ForwardAreaLight area) {
    const bool profile = shading.shadingModel == ShadingModelSubsurfaceProfile;
    const bool coat = shading.shadingModel == ShadingModelClearCoat;
    const bool eye = shading.shadingModel == ShadingModelEye;
#if LAYERED_SLAB_SHADING
    // slab의 바닥 lobe는 F90이 따로 있어 LayeredGgxLobe가 구한다.
    const uint lobeCount = profile || coat ? 2u : 0u;
#else
    const uint lobeCount = profile || coat ? 2u : (shading.shadingModel == ShadingModelHair ? 0u : 1u);
#endif
    // 다른 모델은 NoL이 0이면 반사가 0이다.
    [branch] if (area.isRect && (area.NoL > 0.0 || eye)) {
        // 횟수를 lobeCount로 두지 않는다. 모델이 상수인 PS는 한 번짜리 반복이 되어 FXC가 경고한다(X3557).
        [loop] for (uint lobe = 0u; lobe < 2u; ++lobe) {
            [branch] if (lobe < lobeCount) {
                float roughness = shading.roughness;
                float3 f0 = shading.f0;
                float3 normal = N;
                if (profile) {
                    roughness = lobe == 0u ? profileLobes.roughness0 : profileLobes.roughness1;
                } else if (eye) {
                    const float eyeF0 = shading.specular * DielectricSpecularScale;
                    f0 = float3(eyeF0, eyeF0, eyeF0);
                } else if (lobe == 1u) {
                    roughness = max(shading.customData1, ClearCoatMinRoughness);
                    f0 = float3(ClearCoatF0, ClearCoatF0, ClearCoatF0);
                    normal = coatNormal;
                }

                const float3 value = RectGgxApproxLtc(roughness, f0, normal, V, area.rect);
                if (lobe == 0u) {
                    area.rectSpecular0 = value;
                } else {
                    area.rectSpecular1 = value;
                }
            }
        }
    }
}

#endif

// UE CalculateShadowVisibilityTransmittanceFactor(불투명 — ShadowFilteringCommon.ush): 부드러운 전이
// saturate((stored − receiver)·scale + 1).
float4 ShadowTransition(float4 stored, float receiver, float scale) {
    return saturate(stored * scale - (receiver * scale - 1.0));
}

// 그림자 PCF 표본 변환의 설정이다(UE FPCFSamplerSettings의 몫): 불투명은 수신 깊이(자름)·전이 배율, SSS 갈래는
// 수신 깊이(자르지 않음 + 깊이 bias)·density × 깊이 범위(cm — UE DensityMulConstant)다.
struct ShadowFilterSettings {
    float receiver;
    float scale;
    bool subsurface;
    float density;
};

ShadowFilterSettings MakeShadowSurfaceFilter(float receiver, float scale) {
    ShadowFilterSettings settings;
    settings.receiver = receiver;
    settings.scale = scale;
    settings.subsurface = false;
    settings.density = 0.0;
    return settings;
}

ShadowFilterSettings MakeShadowSubsurfaceFilter(float receiver, float density) {
    ShadowFilterSettings settings;
    settings.receiver = receiver;
    settings.scale = 0.0;
    settings.subsurface = true;
    settings.density = density;
    return settings;
}

// UE CalculateShadowVisibilityTransmittanceFactor(ShadowFilteringCommon.ush:151–181)다: SSS 갈래는 가린 거리
// max(수신 − 저장, 0)의 투과율 saturate(exp(−거리·density))이고 쓰지 않은 깊이(> 0.99)는 1이다.
float4 ShadowSampleFactor(float4 stored, ShadowFilterSettings settings) {
    if (settings.subsurface) {
        const float4 occluderDistance = max(settings.receiver - stored, float4(0.0, 0.0, 0.0, 0.0));
        const float4 transmittance = saturate(exp(-occluderDistance * settings.density));
        const float4 unwritten = (float4)(stored > ShadowSubsurfaceUnwrittenDepth);
        return lerp(transmittance, float4(1.0, 1.0, 1.0, 1.0), unwritten);
    }

    return ShadowTransition(stored, settings.receiver, settings.scale);
}


// 그림자 view 데이터 칸 6.x의 PCF 필터 번호다(Docs/Design/Renderer 53.3절 — directional 1 + d, local −d, d = 3 − 번호):
// 0 가까운 texel, 1 bilinear, 2 3×3, 3 5×5.
uint ShadowFilterIndex(float encoded) {
    const float reduction = encoded > 0.5 ? encoded - 1.0 : -encoded;
    return 3u - (uint)(reduction + 0.5);
}

// UE ManualPCF다(ShadowFilteringCommon.ush — 1×1·Manual2x2PCF·Manual3x3PCF·Manual5x5PCF를 반복문 하나로 묶었다). 한 축에
// Gather를 g번(필터 번호, 최소 1) 하면 texel 2g개이고, 양 끝 texel의 가중치는 1 − f와 f, 나머지는 1이다. 가까운 texel은
// f를 반올림한 bilinear다. atlas 한 변은 2의 거듭제곱이라 texel 모서리 uv가 정확하다. atlas 크기는 그림자 view 데이터가
// 준다(GLES는 같은 텍스처에 Gather와 크기 조회를 함께 못 쓴다).
float ShadowManualPcf(float2 uv, ShadowFilterSettings filter, float2 atlasSize, uint filterIndex) {
    const uint gathers = max(filterIndex, 1u);
    const float2 texelPos = uv * atlasSize.x - 0.5;
    float2 fraction = frac(texelPos);
    if (filterIndex == 0u) {
        fraction = floor(fraction + 0.5);
    }

    const float2 firstCorner = floor(texelPos) + 2.0 - float(gathers);
    float sum = 0.0;
    [loop] for (uint row = 0u; row < gathers; ++row) {
        const float top = row == 0u ? 1.0 - fraction.y : 1.0;
        const float bottom = row + 1u == gathers ? fraction.y : 1.0;
        [loop] for (uint column = 0u; column < gathers; ++column) {
            const float left = column == 0u ? 1.0 - fraction.x : 1.0;
            const float right = column + 1u == gathers ? fraction.x : 1.0;
            const float2 corner = (firstCorner + 2.0 * float2(float(column), float(row))) * atlasSize.y;
            const float4 values =
                ShadowSampleFactor(DIRECT_LIGHTING_SHADOW_ATLAS.Gather(DIRECT_LIGHTING_SHADOW_SAMPLER, corner), filter);
            // Gather 순서는 (왼쪽 아래, 오른쪽 아래, 오른쪽 위, 왼쪽 위)다.
            sum += dot(values, float4(left * bottom, right * bottom, right * top, left * top));
        }
    }

    const float side = 2.0 * float(gathers) - 1.0;
    return sum / (side * side);
}

// UE CalculateOpticalDepth(TransmissionThickness.ush:104–119)다: 두께(깊이 범위 비율) × 소광(× 깊이 범위)에 법선
// 배율을 더하고 [0.15, 5]로 자른 뒤 0.25를 더한다. NoL은 od ≤ 0 갈래만 쓴다(directional·spot 1, point saturate(−L·N)).
float SubsurfaceOpticalDepth(float stored, float receiver, float extinction, float normalScale, float NoL) {
    const float opticalDepth = (receiver - stored) * extinction;
    const float adjusted =
        opticalDepth > 0.0 ? opticalDepth + normalScale : max(0.0, opticalDepth * NoL + normalScale);
    return clamp(abs(adjusted), SubsurfaceOpticalDepthMin, SubsurfaceOpticalDepthMax) + SubsurfaceOpticalDepthOffset;
}

#if DIRECT_LIGHTING_TRANSMISSION
// 그림자 view 하나의 부호화 광학 깊이다(UE CalculateEncodedOpticalDepth — 32.6.19절): 축소 위치의 자르지 않은 선형
// 깊이 + 깊이 bias(칸 8 w)를 수신 깊이로, Poisson 16 표본(× atlas texel — 칸 8 y, 타일 경계로 자름)의 저장 깊이(point
// Load)마다 광학 깊이를 구해 평균하고 1 − od / 5로 부호화한다. 그 뒤 UE ShadowProjection처럼 제곱(과블러 보정)하고
// 해상도 fade로 섞는다. 배치되지 않은 view는 1(광학 깊이 0)이다.
float ShadowViewOpticalDepth(uint base, ForwardLight light, ForwardProfileTransmission transmission) {
    const float4 parameters = DIRECT_LIGHTING_LIGHT_DATA[base + 6u];
    if (!(parameters.w > 0.0)) {
        return 1.0;
    }

    const float4x4 toClip = float4x4(DIRECT_LIGHTING_LIGHT_DATA[base], DIRECT_LIGHTING_LIGHT_DATA[base + 1u],
                                     DIRECT_LIGHTING_LIGHT_DATA[base + 2u], DIRECT_LIGHTING_LIGHT_DATA[base + 3u]);
    const float4 clip = mul(float4(transmission.shrunkPosition, 1.0), toClip);
    if (!(clip.w > 0.0)) {
        return 1.0;
    }

    const float4 extra = DIRECT_LIGHTING_LIGHT_DATA[base + 8u];
    const float depth = parameters.x > 0.5 ? clip.z : (clip.w - parameters.y) * parameters.z;
    const float receiver = depth + extra.w;
    // UE ExtinctionTimesDepthScale = ExtinctionScale × (MaxSubjectZ − MinSubjectZ)(깊이 범위 = 1 / 칸 6 z).
    const float extinction = transmission.params.extinctionScale / parameters.z;
    const float4 mapping = DIRECT_LIGHTING_LIGHT_DATA[base + 4u];
    const float4 bounds = DIRECT_LIGHTING_LIGHT_DATA[base + 5u];
    const float2 ndc = clip.xy / clip.w;
    const float2 uv = float2(ndc.x * mapping.x + mapping.y, ndc.y * mapping.z + mapping.w);
    float sum = 0.0;
    // 펼치지 않는다(FXC 컴파일 시간 — 32.7.9절).
    [loop] for (uint index = 0u; index < SubsurfaceTransmissionSampleCount; ++index) {
        const float2 sampleUv = clamp(uv + SubsurfaceTransmissionPoissonDisk[index] * extra.y, bounds.xy, bounds.zw);
        const int2 texel = int2(sampleUv * extra.x);
        const float stored = DIRECT_LIGHTING_SHADOW_ATLAS.Load(int3(texel, 0));
        sum += SubsurfaceOpticalDepth(stored, receiver, extinction, transmission.normalScale, 1.0);
    }

    const float encoded = 1.0 - (sum / float(SubsurfaceTransmissionSampleCount)) / SubsurfaceMaxTransmissionProfileDistance;
    return lerp(1.0, transmission.measuresThickness ? encoded : encoded * encoded, light.shadowFade);
}

// point 광원의 부호화 광학 깊이다(UE CalculateEncodedOpticalDepth 점광원판 — TransmissionThickness.ush:171–223,
// 32.7절 RS9b2c2). 편향 위치(광원 상대 − N × NS)의 중심 면 축 거리 × invRadius가 수신 깊이이고, 표본 5개
// (DiscSamples5 × 1/면 해상도 — 칸 7 x)는 방향마다 면을 다시 골라 저장 깊이를 point Load해 축 거리 × invRadius로
// 되돌린다. 소광 = ExtinctionScale × 10 / invRadius, NoL = saturate(−L·N), 제곱·fade 없음. 반경 밖은 UE처럼 od
// 1(TransmissionThickness.ush:177 — 광원 mask가 0이라 결과는 같다), 중심 면이 배치되지 않았으면 1(od 0 — 그림자
// 없음), 다시 고른 표본 면이 배치되지 않았으면 그 표본은 od 0이다(32.7.6절 — int(NaN) Load를 막는다). firstView는 읽을
// 면 여섯의 첫 데이터 위치다.
float PointLightOpticalDepth(uint firstView, ForwardLight light, float3 P, float3 N,
                             ForwardProfileTransmission transmission) {
    const float3 toLight = light.position - P;
    const float distance = length(toLight);
    float encoded = 1.0;
    const uint centerBase = firstView + PointShadowFace(-toLight) * ShadowViewFloat4Count;
    if (!(distance * light.invRadius < 1.0)) {
        encoded = 1.0 - 1.0 / SubsurfaceMaxTransmissionProfileDistance;
    } else if (distance > 0.0 && DIRECT_LIGHTING_LIGHT_DATA[centerBase + 6u].w > 0.0) {
        const float3 d = toLight / distance;
        const float3 biased = light.position - toLight - N * transmission.normalScale;
        const float4x4 centerToClip =
            float4x4(DIRECT_LIGHTING_LIGHT_DATA[centerBase], DIRECT_LIGHTING_LIGHT_DATA[centerBase + 1u],
                     DIRECT_LIGHTING_LIGHT_DATA[centerBase + 2u], DIRECT_LIGHTING_LIGHT_DATA[centerBase + 3u]);
        const float sceneDepth = mul(float4(biased, 1.0), centerToClip).w * light.invRadius;
        const float3 crossAxis =
            abs(d.z) > SubsurfacePointAxisParallelLimit ? float3(1.0, 0.0, 0.0) : float3(0.0, 0.0, 1.0);
        const float3 side = normalize(cross(d, crossAxis));
        const float3 up = cross(side, d);
        const float invResolution = DIRECT_LIGHTING_LIGHT_DATA[centerBase + 7u].x;
        const float pointScale = transmission.measuresThickness ? 1.0 : SubsurfacePointExtinctionScale;
        const float extinction = transmission.params.extinctionScale * pointScale / light.invRadius;
        const float NoL = saturate(dot(-d, N));
        float sum = 0.0;
        // 펼치지 않는다(FXC 컴파일 시간 — 32.7.9절).
        [loop] for (uint index = 0u; index < SubsurfacePointTransmissionSampleCount; ++index) {
            const float2 offset = SubsurfacePointTransmissionDisk[index] * invResolution;
            // UE 방향(표본 → 광원 쪽)의 반대 — Rocks 면은 광원 → 표본 방향으로 고른다(32.6.13절).
            const float3 direction = -(d + side * offset.x + up * offset.y);
            const uint base = firstView + PointShadowFace(direction) * ShadowViewFloat4Count;
            const float4x4 toClip =
                float4x4(DIRECT_LIGHTING_LIGHT_DATA[base], DIRECT_LIGHTING_LIGHT_DATA[base + 1u],
                         DIRECT_LIGHTING_LIGHT_DATA[base + 2u], DIRECT_LIGHTING_LIGHT_DATA[base + 3u]);
            const float4 clip = mul(float4(light.position + direction, 1.0), toClip);
            const float4 parameters = DIRECT_LIGHTING_LIGHT_DATA[base + 6u];
            if (!(parameters.w > 0.0)) {
                continue;
            }

            const float4 mapping = DIRECT_LIGHTING_LIGHT_DATA[base + 4u];
            const float4 bounds = DIRECT_LIGHTING_LIGHT_DATA[base + 5u];
            const float4 extra = DIRECT_LIGHTING_LIGHT_DATA[base + 8u];
            const float2 ndc = clip.xy / clip.w;
            const float2 uv =
                clamp(float2(ndc.x * mapping.x + mapping.y, ndc.y * mapping.z + mapping.w), bounds.xy, bounds.zw);
            const float stored = DIRECT_LIGHTING_SHADOW_ATLAS.Load(int3(int2(uv * extra.x), 0));
            const float shadowDepth = (parameters.y + stored / parameters.z) * light.invRadius;
            sum += SubsurfaceOpticalDepth(shadowDepth, sceneDepth, extinction, transmission.normalScale, NoL);
        }

        encoded = 1.0 - (sum / float(SubsurfacePointTransmissionSampleCount)) / SubsurfaceMaxTransmissionProfileDistance;
    }

    return encoded;
}
#endif

// 그림자 view 하나의 PCF 가시도다(1 = 빛 — base는 광원 데이터 안 그 그림자 view 데이터의 float4 위치). x는 표면
// 그림자, y는 SSS 그림자(subsurfaceDensity ≥ 0일 때만 — 아니면 1)다. 배치되지 않은 그림자 view(전이 배율 0)는
// 둘 다 1이다. UE ShadowProjectionPixelShader 순서다(26.7절·32.3절): 표면은 수신자 깊이 clamp → PCF → sharpen →
// 과블러 보정 제곱(ApplyPCFOverBlurCorrection) → 해상도 fade, SSS는 자르지 않은 수신 깊이 + 깊이 bias → SSS
// 갈래 PCF → 제곱 → fade(sharpen 없음). overBlurCorrection이 거짓이면 SSS 값을 제곱하지 않는다(UE
// bApplyPCFOverBlurCorrection — Toon). NoL은 Deferred 수신자 bias에만 쓴다.
float2 ShadowViewPcfVisibility(uint base, float3 P, ForwardLight light, float NoL, float subsurfaceDensity,
                               bool overBlurCorrection) {
    const float4 parameters = DIRECT_LIGHTING_LIGHT_DATA[base + 6u];
    if (!(parameters.w > 0.0)) {
        return float2(1.0, 1.0);
    }

    const float4x4 toClip = float4x4(DIRECT_LIGHTING_LIGHT_DATA[base], DIRECT_LIGHTING_LIGHT_DATA[base + 1u],
                                     DIRECT_LIGHTING_LIGHT_DATA[base + 2u], DIRECT_LIGHTING_LIGHT_DATA[base + 3u]);
    const float4 clip = mul(float4(P, 1.0), toClip);
    // 저장 깊이와 같은 선형 깊이다(directional은 근평면 pancaking과 같게 0 아래는 0 — SSS는 자르지 않는다).
    const float unclampedDepth = parameters.x > 0.5 ? clip.z : (clip.w - parameters.y) * parameters.z;
    float linearDepth = parameters.x > 0.5 ? max(clip.z, 0.0) : unclampedDepth;
    const float4 faceBias = DIRECT_LIGHTING_LIGHT_DATA[base + 7u];
    if (parameters.x < 0.5 && faceBias.w > 0.5) {
        // point 면은 bias를 수신 쪽에 건다(UE CubemapHardwarePCF — 32.7.6절): reversed-Z 장치 깊이에
        // B / w(B = depth bias + (1 − NoL) × slope bias)를 더한 것은 거리 w' = w × C / (C + B)다
        // (C = near × far / (far − near)).
        const float nearZ = parameters.y;
        const float farZ = nearZ + 1.0 / parameters.z;
        const float c = nearZ * farZ * parameters.z;
        const float bias = faceBias.y + (1.0 - NoL) * faceBias.z;
        linearDepth = (clip.w * c / (c + bias) - nearZ) * parameters.z;
    }
    if (!(clip.w > 0.0)) {
        return float2(1.0, 1.0);
    }

    const float receiver = min(linearDepth, ShadowMaxReceiverDepth);
    float scale = parameters.w;
    const float4 extra = DIRECT_LIGHTING_LIGHT_DATA[base + 8u];
#if DIRECT_LIGHTING_RECEIVER_BIAS
    // UE Deferred: TransitionScale × lerp(ProjectionDepthBiasParameters.z, 1, NoL).
    scale *= lerp(extra.z, 1.0, NoL);
#endif

    const float4 mapping = DIRECT_LIGHTING_LIGHT_DATA[base + 4u];
    const float4 bounds = DIRECT_LIGHTING_LIGHT_DATA[base + 5u];
    const float2 ndc = clip.xy / clip.w;
    const float2 uv = clamp(float2(ndc.x * mapping.x + mapping.y, ndc.y * mapping.z + mapping.w), bounds.xy, bounds.zw);
    const uint filterIndex = ShadowFilterIndex(parameters.x);
    float shadow = ShadowManualPcf(uv, MakeShadowSurfaceFilter(receiver, scale), extra.xy, filterIndex);
    shadow = saturate((shadow - 0.5) * light.shadowSharpen + 0.5);
    shadow = shadow * shadow;
    float2 visibility = float2(lerp(1.0, shadow, light.shadowFade), 1.0);
    if (subsurfaceDensity >= 0.0) {
        // UE: SceneDepth = LightSpacePixelDepthForSSS + ProjectionDepthBiasParameters.x(칸 8 w),
        // DensityMulConstant = density × (MaxSubjectZ − MinSubjectZ)(깊이 범위 = 1 / 칸 6 z).
        float subsurface = ShadowManualPcf(
            uv, MakeShadowSubsurfaceFilter(unclampedDepth + extra.w, subsurfaceDensity / parameters.z), extra.xy,
            filterIndex);
        subsurface = overBlurCorrection ? subsurface * subsurface : subsurface;
        visibility.y = lerp(1.0, subsurface, light.shadowFade);
    }

    return visibility;
}

// 그림자 view 하나의 가시도다(ShadowViewPcfVisibility). opticalDepth면(32.6.19절 — profile 투과 광원) y는 SSS PCF
// 대신 부호화 광학 깊이(ShadowViewOpticalDepth)다(UE — 같은 pass의 bHasSubsurfaceTransmission 갈래).
float2 ShadowViewVisibility(uint base, float3 P, ForwardLight light, float NoL, float subsurfaceDensity,
                            ForwardProfileTransmission transmission, bool opticalDepth, bool overBlurCorrection) {
    // PCF 호출 자리는 하나다(FXC가 호출마다 펼친다 — 컴파일 시간, 32.7.9절 측정). 투과면 SSS 갈래를 끄고 y를
    // 광학 깊이로 바꾼다. 한 변수로 돌려준다(FXC는 갈래마다 다른 return을 초기화되지 않은 값으로 본다 — X4000).
#if DIRECT_LIGHTING_TRANSMISSION
    float2 visibility =
        ShadowViewPcfVisibility(base, P, light, NoL, opticalDepth ? ShadowNoSubsurfaceDensity : subsurfaceDensity,
                                overBlurCorrection);
    if (opticalDepth) {
        visibility.y = ShadowViewOpticalDepth(base, light, transmission);
    }
#else
    float2 visibility = ShadowViewPcfVisibility(base, P, light, NoL, subsurfaceDensity, overBlurCorrection);
#endif
    return visibility;
}

// 물체별 그림자 데이터 칸 7 z가 이보다 크면 preshadow다(값 2).
static const float ObjectShadowPreshadowThreshold = 1.5;

// 물체별 그림자(53.3절)가 표면 점 P에 걸리는 무게다. 안쪽 타일 밖, 물체 앞(광원 쪽), 배치되지 않은 view는 0이고 받는
// 거리 끝에서 사라진다(UE PerObjectShadowFadeStart). 자기 전용 그림자는 그 표지가 있는 화소가 물체 구의 깊이 범위 안에
// 있을 때만이다(칸 7 = fade 시작, 1/fade 길이, 받는 쪽 0 모두·1 자기만·2 preshadow, 해상도 fade alpha). preshadow
// (30.6.6절 RS7e2c — 구운 물체가 이 물체 자리에 드리운 그림자)는 구운 mask가 없는 화소가 물체 구의 깊이 범위 안에서만
// 받는다.
float ObjectShadowWeight(uint base, float3 P, uint objectReceiver, bool isMasked) {
    const float4x4 toClip = float4x4(DIRECT_LIGHTING_LIGHT_DATA[base], DIRECT_LIGHTING_LIGHT_DATA[base + 1u],
                                     DIRECT_LIGHTING_LIGHT_DATA[base + 2u], DIRECT_LIGHTING_LIGHT_DATA[base + 3u]);
    const float3 clip = mul(float4(P, 1.0), toClip).xyz;
    const float4 mapping = DIRECT_LIGHTING_LIGHT_DATA[base + 4u];
    const float4 bounds = DIRECT_LIGHTING_LIGHT_DATA[base + 5u];
    const float2 uv = float2(clip.x * mapping.x + mapping.y, clip.y * mapping.z + mapping.w);
    const float4 object = DIRECT_LIGHTING_LIGHT_DATA[base + 7u];
    const bool isPreshadow = object.z > ObjectShadowPreshadowThreshold;
    const bool selfOnly = object.z > 0.5 && !isPreshadow;
    const bool covered = DIRECT_LIGHTING_LIGHT_DATA[base + 6u].w > 0.0 && uv.x >= bounds.x && uv.y >= bounds.y &&
                         uv.x <= bounds.z && uv.y <= bounds.w && clip.z >= 0.0;
    const bool receives = isPreshadow ? !isMasked && clip.z <= 1.0
                                      : !selfOnly || (objectReceiver == ObjectShadowReceiverSelf && clip.z <= 1.0);
    const float fade = isPreshadow ? 0.0 : saturate((clip.z - object.x) * object.y);
    return covered && receives ? object.w * (1.0 - fade) : 0.0;
}

// 광원 하나의 구운 그림자 항이다(UE GetShadowTermsBase — DeferredLightingCommon.ush:90–155, 30.6.6절 RS7e2b).
struct ForwardStaticShadow {
    // 구운 mask 값이다. mask가 없는 화소면 볼륨 라이트맵의 태양 가림이고, 그것도 없으면 1이다.
    float shadow;
    // directional에서 동적 그림자가 구운 값으로 넘어간 비율이다(0 = 동적, 1 = 구운 값). mask를 쓰지 않으면 0이다.
    float fade;
    // shadow가 이 화소의 구운 mask인가다. 아니면 구운 물체의 그림자를 그림자 view에서 읽고, 그 view가 덮지 않은 몫만
    // shadow다(RS7e2c).
    bool isMasked;
};

ForwardStaticShadow NoForwardStaticShadow() {
    ForwardStaticShadow result;
    result.shadow = 1.0;
    result.fade = 0.0;
    result.isMasked = false;
    return result;
}

// 이 화소가 광원의 구운 mask를 갖는가다. 한 점 그림자(30.6.10절 RS7e4)는 채널 0인 directional만이다.
bool HasForwardStaticShadowMask(ForwardLight light, ShadingParameters shading) {
    const bool isSingleSample = shading.hasSingleSampleShadow && light.kind == ForwardLightKindDirectional &&
                                light.staticShadowChannel.x > 0.0;
    return shading.hasStaticShadowMask || isSingleSample;
}

// view 깊이에서 동적 그림자가 구운 값으로 넘어간 비율이다(UE DistanceFromCameraFade).
float ForwardStaticShadowFade(ForwardLight light, float viewDepth) {
    return Pow2(saturate(viewDepth * light.distanceFade.x + light.distanceFade.y));
}

// 표면이 아닌 자리(볼륨 안개, 반투명 조명 볼륨)의 정적 그림자다(30.7.3절 RL22). sunVisibility는 볼륨 라이트맵의
// directional 가림이고 채널 0인 광원만 쓴다. 볼륨이 없거나 그 밖이면 1을 준다. 그때도 CSM 끝의 fade는 구운 mask를 쓰는
// 표면과 같다.
ForwardStaticShadow VolumeForwardStaticShadow(ForwardLight light, float viewDepth, float sunVisibility) {
    ForwardStaticShadow result = NoForwardStaticShadow();
    if (light.usesStaticShadow && light.kind == ForwardLightKindDirectional && light.staticShadowChannel.x > 0.0) {
        result.shadow = sunVisibility;
        result.fade = ForwardStaticShadowFade(light, viewDepth);
    }

    return result;
}

ForwardStaticShadow EvaluateForwardStaticShadow(ForwardLight light, ShadingParameters shading, float viewDepth) {
    ForwardStaticShadow result = NoForwardStaticShadow();
    if (light.usesStaticShadow) {
        if (HasForwardStaticShadowMask(light, shading)) {
            result.shadow = dot(shading.staticShadows, light.staticShadowChannel);
            result.isMasked = true;
        } else if (shading.hasVolumeSunShadow && light.kind == ForwardLightKindDirectional &&
                   light.staticShadowChannel.x > 0.0) {
            result.shadow = shading.staticShadows.x;
        }

        result.fade = ForwardStaticShadowFade(light, viewDepth);
    }

    return result;
}

#if DIRECT_LIGHTING_READS_VIRTUAL_SHADOWS
// 가상 그림자의 가시도다(Docs/Design/VirtualShadows 8.7절). x는 표면, y는 투과다. 투과는 atlas의 값과 뜻이 같다: opticalDepth면
// 부호화한 광학 깊이, 두께를 재는 표면(virtualShadowMeasuresThickness)이면 막은 물체까지의 투과율이다. 그 밖에는
// 밀도가 있는 표면과 point, rect, 화면 마스크를 읽은 화소가 x이고, 나머지는 1이다. overBlurCorrection이면 투과율을
// 제곱한다(atlas와 같다).
float2 ForwardVirtualShadowTerms(ForwardLight light, float3 P, float3 N, float viewDepth, float subsurfaceDensity,
                                 ForwardProfileTransmission transmission, bool opticalDepth, bool overBlurCorrection) {
    const bool isPoint = light.kind == ForwardLightKindPoint || light.kind == ForwardLightKindRect;
    const bool hasDensity = subsurfaceDensity >= 0.0;
    // 두께는 표면과 다른 점에서 재므로 필요한 화소만 한 번 더 읽는다.
    const bool measures = opticalDepth || (light.virtualShadowMeasuresThickness && hasDensity && !isPoint);
    const bool isMasked = light.virtualShadowMask >= 0.0;
    float2 visibility = isMasked ? light.virtualShadowMask.xx : float2(1.0, 1.0);
    // 읽는 자리는 하나다. 함수를 부르는 자리마다 코드가 펼쳐진다.
    [loop] for (uint index = isMasked ? 1u : 0u; index < (measures ? 2u : 1u); ++index) {
        const bool isSurface = index == 0u;
        VirtualShadowQuery query = MakeVirtualShadowQuery(P, float3(0.0, 0.0, 0.0), viewDepth);
#if DIRECT_LIGHTING_SHADOW_VOLUME
        query.coarse = true;
#else
        if (isSurface) {
            query.normal = N;
            query.pushes = true;
        }
#endif
        if (!isSurface && opticalDepth) {
            // atlas의 두께와 같은 점이다: 원근 그림자 한 장은 화면에서 줄인 위치, 여섯 면은 법선 안쪽이다.
            query.position = isPoint ? P - N * transmission.normalScale : transmission.shrunkPosition;
            query.levelOffset = P - query.position;
        }

        const VirtualShadowSample found = SampleVirtualShadow(light.virtualShadow - 1u, light.kind, query);
        if (isSurface) {
            visibility.x = found.occluded ? 1.0 - light.shadowFade : 1.0;
            visibility.y = isPoint || hasDensity ? visibility.x : 1.0;
        } else if (!opticalDepth) {
            const float transmitted = exp(-found.distance * subsurfaceDensity);
            visibility.y = lerp(1.0, overBlurCorrection ? transmitted * transmitted : transmitted, light.shadowFade);
        } else if (found.found) {
            const bool scales = isPoint && !transmission.measuresThickness;
            const float extinction =
                transmission.params.extinctionScale * (scales ? SubsurfacePointExtinctionScale : 1.0);
            const float NoL = isPoint ? saturate(dot(normalize(P - light.position), N)) : 1.0;
            // 막은 것이 없으면 atlas의 빈 texel과 같이 가장 얇은 값이다.
            const float thinnest = SubsurfaceOpticalDepthMin + SubsurfaceOpticalDepthOffset;
            const float depth = found.occluded ? SubsurfaceOpticalDepth(0.0, found.distance, extinction,
                                                                        transmission.normalScale, NoL)
                                               : thinnest;
            const float encoded = 1.0 - depth / SubsurfaceMaxTransmissionProfileDistance;
            visibility.y =
                isPoint ? encoded
                        : lerp(1.0, transmission.measuresThickness ? encoded : encoded * encoded, light.shadowFade);
        } else {
            visibility.y = 1.0;
        }
    }

    return visibility;
}
#endif

// 광원의 그림자 가시도다(26.7절 — x 표면, y SSS). directional은 view 깊이로 단을 고르고 전환 구간은 다음 단과
// 섞으며(두 단 모두 sharpen·제곱·fade를 마친 값 — UE BlendFactor, SSS 값도 같은 섞기) 마지막 단은 FadePlane부터
// 1로 사라진다. point는 주축으로 면을 고르고 SSS 값은 표면 그림자다(UE MainOnePassPointLightPS — point 광원
// SSS 그림자 없음, ShadowProjectionPixelShader.usf:564–566). 면 순서 −X, +X, −Y, +Y, −Z, +Z. opticalDepth면
// (directional·spot profile 투과 — 32.6.19절) y는 부호화 광학 깊이이고 단 선택·섞기는 같다.
//
// objectReceiver가 ObjectShadowReceiverNone이 아니면 directional의 물체별 그림자(53.3절 — inset·자기 전용)도 읽는다.
// 물체끼리는 최솟값이고, 표면 그림자는 cascade × 물체, SSS·광학 깊이는 둘의 최솟값에 물체 그림자를 곱한다(UE
// GetShadowTerms).
//
// 정적 항(30.6.6절 RS7e2c)은 구운 mask가 있는 화소면 mask이고, 없으면 구운 물체만 그린 그림자다. 그 그림자는 local이면
// 동적 view 뒤에 같은 수만큼 있는 view이고, directional이면 물체별 그림자 사이의 preshadow다. directional에서 preshadow가
// 덮지 않은 몫은 baked.shadow다(30.6.6절 "볼륨이 메우는 몫").
float3 ForwardLightShadowTerms(ForwardLight light, float3 P, float3 N, float viewDepth, float NoL,
                               float subsurfaceDensity, ForwardProfileTransmission transmission, bool opticalDepth,
                               bool overBlurCorrection, uint objectReceiver, ForwardStaticShadow baked) {
    const uint objects = objectReceiver != ObjectShadowReceiverNone ? light.objectShadowCount : 0u;
    const bool directional = light.kind == ForwardLightKindDirectional;
    const float missing = directional ? lerp(1.0, baked.shadow, baked.fade) : baked.shadow;
    float2 shadow = float2(1.0, 1.0);
#if DIRECT_LIGHTING_READS_VIRTUAL_SHADOWS
    // 구운 mask를 쓰는 광원은 가상 그림자를 쓰지 않으므로 정적 항이 없다(VirtualShadows VSD4).
    const bool isVirtual = light.virtualShadow != 0u;
    if (isVirtual) {
        shadow = ForwardVirtualShadowTerms(light, P, N, viewDepth, subsurfaceDensity, transmission, opticalDepth,
                                           overBlurCorrection);
    }

    if (isVirtual && objects == 0u) {
        return shadow.xyy;
    }
#endif
    if (light.shadowCount + objects == 0u) {
        return float3(missing, 1.0, missing);
    }

    // 정적 항이다(x 표면, y SSS). mask는 두께가 아니므로 thickness에 들지 않는다.
    float2 baseline = float2(baked.shadow, baked.shadow);
    float thickness = 1.0;
    const bool readsStaticViews = light.hasStaticCasterViews && !baked.isMasked;
    // rect는 point와 같은 cube 그림자다(UE FRectLightSceneProxy one-pass point 그림자 — 32.14절 RS9e2b).
    if (light.kind == ForwardLightKindPoint || light.kind == ForwardLightKindRect) {
        const uint face = PointShadowFace(P - light.position);
        const uint parts = readsStaticViews ? 2u : 1u;
        [loop] for (uint part = 0u; part < parts; ++part) {
            const uint firstView = light.shadowFirst + part * light.shadowCount * ShadowViewFloat4Count;
            float2 value = ShadowViewPcfVisibility(firstView + face * ShadowViewFloat4Count, P, light, NoL,
                                                   ShadowNoSubsurfaceDensity, true)
                               .xx;
#if DIRECT_LIGHTING_TRANSMISSION
            // profile 투과는 광학 깊이다(UE MainOnePassPointLightPS USE_TRANSMISSION — 32.7절).
            if (opticalDepth) {
                value.y = PointLightOpticalDepth(firstView, light, P, N, transmission);
            }
#endif
            if (part == 0u) {
                shadow = value;
            } else {
                baseline = value;
                thickness = value.y;
            }
        }

        return float3(shadow.x * baseline.x, min(shadow.y, thickness), shadow.y * baseline.y);
    }

    // spot은 view 하나, directional은 view 깊이로 고른 단과 전환 구간이면 다음 단이다. 그 뒤에 물체별 그림자가 온다.
    // 모두 한 호출 자리에서 읽는다(FXC가 호출 자리마다 PCF·광학 깊이 표본을 펼친다 — 컴파일 시간, 32.7.9절).
    uint view = light.shadowFirst;
    uint views = 1u;
    float blend = 0.0;
    if (directional) {
        uint cascade = light.shadowCount;
        for (uint index = 0u; index < light.shadowCount; ++index) {
            const float4 range = DIRECT_LIGHTING_LIGHT_DATA[light.shadowFirst + index * ShadowViewFloat4Count + 7u];
            if (cascade == light.shadowCount && viewDepth < range.y) {
                cascade = index;
            }
        }

        // 단 밖 화소는 물체별 그림자만 받는다.
        views = 0u;
        if (cascade < light.shadowCount) {
            view = light.shadowFirst + cascade * ShadowViewFloat4Count;
            const float4 split = DIRECT_LIGHTING_LIGHT_DATA[view + 7u];
            blend = split.w > 0.0 ? saturate((viewDepth - split.z) / split.w) : 0.0;
            // 마지막 단의 전환은 1(그림자 없음)과 섞는다.
            views = blend > 0.0 && cascade + 1u < light.shadowCount ? 2u : 1u;
        }
    }

    // 뒤에 오는 것은 directional이면 물체별 그림자(preshadow 포함), spot이면 구운 물체의 그림자다.
    const uint extras = directional ? objects : (readsStaticViews ? light.shadowCount : 0u);
    const uint firstExtra = light.shadowFirst + light.shadowCount * ShadowViewFloat4Count;
    float2 objectShadow = float2(1.0, 1.0);
    // 화소를 덮는 정적 그림자의 무게 × 값(x 표면, y SSS), 무게의 합, 무게의 최댓값이다.
    float2 staticSum = float2(0.0, 0.0);
    float staticWeight = 0.0;
    float staticCoverage = 0.0;
    [loop] for (uint step = 0u; step < views + extras; ++step) {
        const bool isExtra = step >= views;
        const uint base =
            isExtra ? firstExtra + (step - views) * ShadowViewFloat4Count : view + step * ShadowViewFloat4Count;
        const bool isStatic =
            isExtra && (!directional || DIRECT_LIGHTING_LIGHT_DATA[base + 7u].z > ObjectShadowPreshadowThreshold);
        const float weight =
            isExtra && directional ? ObjectShadowWeight(base, P, objectReceiver, baked.isMasked) : 1.0;
        if (weight > 0.0) {
            const float2 value = ShadowViewVisibility(base, P, light, NoL, subsurfaceDensity, transmission,
                                                      opticalDepth, overBlurCorrection);
            if (isStatic) {
                staticSum += value * weight;
                staticWeight += weight;
                staticCoverage = max(staticCoverage, weight);
                thickness = min(thickness, lerp(1.0, value.y, weight));
            } else if (isExtra) {
                objectShadow = min(objectShadow, lerp(float2(1.0, 1.0), value, weight));
            } else {
                shadow = step == 0u ? value : lerp(shadow, value, blend);
            }
        }
    }

    if (views == 1u && blend > 0.0) {
        shadow = lerp(shadow, float2(1.0, 1.0), blend);
    }

    if (staticWeight > 0.0) {
        baseline = lerp(baseline, staticSum / staticWeight, staticCoverage);
    }

    // z는 UE TransmissionShadow다: 동적 그림자가 구운 값으로 넘어가는 비율도 받는다. 두께로 쓰는 y는 받지 않는다.
    const float2 blended = directional ? lerp(shadow, baseline, baked.fade) : shadow * baseline;
    return float3(blended.x * objectShadow.x, min(min(shadow.y, thickness), objectShadow.y) * objectShadow.x,
                  min(blended.y, objectShadow.y) * objectShadow.x);
}

// 구운 조명을 읽지 않는 화소의 그림자다.
float2 ForwardLightShadowFiltered(ForwardLight light, float3 P, float3 N, float viewDepth, float NoL,
                                  float subsurfaceDensity, ForwardProfileTransmission transmission, bool opticalDepth,
                                  bool overBlurCorrection, uint objectReceiver) {
    return ForwardLightShadowTerms(light, P, N, viewDepth, NoL, subsurfaceDensity, transmission, opticalDepth,
                                   overBlurCorrection, objectReceiver, NoForwardStaticShadow())
        .xy;
}

float2 ForwardLightShadow(ForwardLight light, float3 P, float3 N, float viewDepth, float NoL, float subsurfaceDensity,
                          ForwardProfileTransmission transmission, bool opticalDepth) {
    return ForwardLightShadowFiltered(light, P, N, viewDepth, NoL, subsurfaceDensity, transmission, opticalDepth, true,
                                      ObjectShadowReceiverNone);
}

// SSS 그림자 density다(UE SubsurfaceDensityFromOpacity — SSS 그림자 모델만, 아니면 음수 표지). Toon은 profile의 소멸
// 계수다(UE ShadowProjectionPixelShader bIsToon).
float ForwardSubsurfaceShadowDensity(ShadingParameters shading) {
#if TOON_SHADING
    if (shading.shadingModel == ShadingModelToon) {
        return shading.toon.shadowExtinction;
    }
#endif

    if (!ShadingModelUsesSubsurfaceShadow(shading.shadingModel)) {
        return ShadowNoSubsurfaceDensity;
    }

    // Eye·Hair는 opacity와 무관하게 1이다(UE ShadowProjectionPixelShader.usf bIsEyeOrHair — 32.10절 RS9b5a·32.11절 RS9c).
    if (shading.shadingModel == ShadingModelEye || shading.shadingModel == ShadingModelHair) {
        return EyeSubsurfaceShadowDensity;
    }

    return -SubsurfaceDensityScale * log(1.0 - min(shading.opacity, SubsurfaceMaxOpacity));
}

#if DIRECT_LIGHTING_RAY_SHADOWS
// 광원의 마스크를 읽는다. 이 광원이 그림자 맵을 쓰거나 이번 프레임에 마스크가 없으면(폭 1) 거짓이다.
bool LoadRayShadow(ForwardLight light, float4 svPosition, out float2 shadow) {
    uint width = 0u;
    uint height = 0u;
    uint layers = 0u;
    DIRECT_LIGHTING_RAY_SHADOW_MASK.GetDimensions(width, height, layers);
    shadow = float2(1.0, 1.0);
    const bool traced = light.rayShadowLayer > 0u && light.rayShadowLayer <= layers && width > 1u;
    if (traced) {
        const int2 pixel = int2(svPosition.xy - viewRectMin);
        shadow = DIRECT_LIGHTING_RAY_SHADOW_MASK.Load(int4(pixel, int(light.rayShadowLayer) - 1, 0)).xy;
    }

    return traced;
}

// 광선 추적 그림자를 구운 항과 합친다(x 표면, y SSS, z 투과 몫 — ForwardLightShadowTerms와 같은 뜻). 광선은 굽지 않은
// 물체와 구운 물체를 모두 보므로, 구운 mask가 있는 화소만 그 값을 섞거나 곱한다(UE GetShadowTerms — LightAttenuation
// 자리에 광선의 값이 온다). UE는 mask가 없는 화소에도 거리에 따라 1을 섞어, 먼 이동 물체가 그늘에서 밝다.
float3 ForwardRayShadowTerms(ForwardLight light, float2 rayShadow, ForwardStaticShadow baked) {
    float2 blended = rayShadow;
    if (baked.isMasked) {
        blended = light.kind == ForwardLightKindDirectional
                      ? lerp(rayShadow, float2(baked.shadow, baked.shadow), baked.fade)
                      : rayShadow * baked.shadow;
    }

    return float3(blended.x, rayShadow.y, blended.y);
}
#endif

// 광원 하나의 기여다(UE GetDynamicLightingSplit — 색 × mask × (표면 그림자 × (확산·diffuseScale + 반사·
// specularScale) + TransmissionShadow × 투과·diffuseScale), DeferredLightingCommon.ush:340–432). 확산 몫은 확산과
// 투과, 반사 몫은 반사다(UE LightAccumulator_AddSplit — 32.6.13절 RS9b2b). 그림자 없는
// 광원의 표면 그림자 항은 ambientOcclusion(UE SurfaceShadow 시작값 — Deferred는 화면 AO, Forward는 1)이고 SSS 항은
// 1이다. gbufferAo는 GBuffer AO(Subsurface back scatter)다. profileLobes는 SubsurfaceProfile 반사 lobe
// (ForwardSubsurfaceProfileLobes — 픽셀마다 한 번), profileTransmission은 profile 투과 값
// (ForwardSubsurfaceProfileTransmission — 픽셀마다 한 번)이다. 투과는 투과 광원(32.6.19절, point는 32.7절)일 때만
// 그림자 y를 부호화 광학 깊이로 바꾸고 투과 항을 만든다. svPosition은 픽셀 좌표(contact shadow 잡음 — 34.2절 RS10e)다.
LightingSplit ForwardLightContribution(ForwardLight light, ShadingParameters shading, float3 P, float3 N, float3 V,
                                float viewDepth, float ambientOcclusion, float gbufferAo,
                                SubsurfaceProfileLobes profileLobes, ForwardProfileTransmission profileTransmission,
                                float4 svPosition) {
    // 모든 return이 같은 변수다(FXC는 갈래마다 다른 struct 값을 return하면 초기화되지 않은 값으로 본다 — X4000).
    LightingSplit result = MakeLightingSplit(float3(0.0, 0.0, 0.0), float3(0.0, 0.0, 0.0));
    if ((light.channels & ForwardPrimitiveLightingChannels) == 0u) {
        return result;
    }

    float3 toLight = light.direction;
    float mask = 1.0;
    bool inverseSquared = false;
    if (light.kind != ForwardLightKindDirectional) {
        toLight = light.position - P;
        const float distSqr = dot(toLight, toLight);
        inverseSquared = light.falloffExponent == 0.0;
        mask = ForwardLocalLightMask(light, toLight * rsqrt(distSqr), distSqr);
        // IES profile은 광원 색에 곱한다(UE ForwardLightingCommon·ClusteredDeferredShadingPixelShader·
        // DeferredLightPixelShaders ComputeLightProfileMultiplier — Direction 인자는 −Direction, 32.14.6절 RS9e3).
        mask *= ComputeLightProfileMultiplier(P, light.position, -light.direction, light.tangent, light.iesSlice);
    }

    // 광원 함수는 모든 광원 색에 곱한다(UE DeferredLightingCommon.ush:412 GetLocalLightFunctionCommon — 32.14.7절
    // RS9e4).
    mask *= ComputeLightFunctionMultiplier(P, light.kind, light.lightFunctionRow);

    if (!(mask > 0.0)) {
        return result;
    }

    // BxDF 법선이다: CLEAR_COAT_BOTTOM_NORMAL이 켜진 ClearCoat는 아래 법선(UE GetDynamicLighting·forward
    // GetDynamicLightingSplit이 받는 N — area의 NoL·falloff와 확산이 이 법선, 32.4절 RS9a2), 나머지는 위 법선이다.
    float3 bxdfNormal = N;
#if CLEAR_COAT_BOTTOM_NORMAL
    if (shading.shadingModel == ShadingModelClearCoat) {
        bxdfNormal = shading.clearCoatBottomNormal;
    }
#endif

    // rect는 사각형 면 광원이고 BxDF roughness 하한이 0.02다(UE RectLightIntegrate.ush IntegrateBxDF).
    const bool rect = light.kind == ForwardLightKindRect;
    // HLSL 조건 연산자는 struct를 고르지 못한다(if/else).
    ForwardAreaLight area;
    if (rect) {
        area = MakeForwardRectAreaLight(toLight, light, bxdfNormal);
    } else {
        area = MakeForwardAreaLight(toLight, light, bxdfNormal, V, shading.roughness, inverseSquared);
    }

    // 투과를 켠 광원이고 표면이 투과를 갖는가다. 이 표면은 빛을 등진 면과 그림자 안에서도 결과가 있다.
    const bool transmissionActive = profileTransmission.enabled && light.transmission;
    // DefaultLit은 투과 항이 없고 NoL ≤ 0이면 ForwardDefaultLitBxDF가 확산·반사 모두 0이다(rect LTC 포함). 그림자와
    // contact shadow 표본을 읽기 전에 끝낸다(43.5a절 BW1).
    if (shading.shadingModel == ShadingModelDefaultLit && area.NoL <= 0.0 && !transmissionActive) {
        return result;
    }

    ShadingParameters bxdfShading = shading;
    bxdfShading.roughness = rect ? max(shading.roughness, RectLightMinRoughness) : shading.roughness;
    // x = 표면 그림자(UE SurfaceShadow), y = SSS 그림자(UE TransmissionShadow·TransmittanceOrOpticalThickness). 수신자
    // bias의 NoL은 위 법선이다(UE 그림자 투영은 GBufferData.WorldNormal).
    // z = 투과 몫의 그림자(UE TransmissionShadow — 구운 그림자가 없으면 y와 같다)다.
    float3 shadow = float3(ambientOcclusion, 1.0, 1.0);
    float translucentTransmission = 1.0;
    if (light.castsShadows) {
        const float subsurfaceDensity = ForwardSubsurfaceShadowDensity(shading);
        const ForwardStaticShadow baked = EvaluateForwardStaticShadow(light, shading, viewDepth);
        bool readsShadowMaps = true;
#if DIRECT_LIGHTING_RAY_SHADOWS
        float2 rayShadow = float2(1.0, 1.0);
        const bool rayShadowed = LoadRayShadow(light, svPosition, rayShadow);
#if LAYERED_SLAB_SHADING
        // 한 픽셀에 산란이 다른 closure가 여럿일 수 있어 마스크의 y는 그 픽셀의 값이 아니다.
        rayShadow.y = rayShadow.x;
        readsShadowMaps = !rayShadowed || transmissionActive || subsurfaceDensity >= 0.0;
#else
        readsShadowMaps = !rayShadowed;
#endif
#endif
#if DIRECT_LIGHTING_READS_VIRTUAL_SHADOWS
        // 마스크의 값에는 두께로 구한 투과가 이미 섞여 있다. Toon은 밀도가 profile에 있고, 여러 겹 화소는 겹마다
        // 밀도가 달라 마스크에 담지 못한다.
#if LAYERED_SLAB_SHADING
        const bool maskHasTransmission = false;
#else
        const bool maskHasTransmission = light.virtualShadowMask >= 0.0;
#endif
        light.virtualShadowMeasuresThickness =
            shading.shadingModel == ShadingModelToon ||
            (ShadingModelMeasuresShadowThickness(shading.shadingModel) && !maskHasTransmission);
#endif
        [branch] if (readsShadowMaps) {
            shadow = ForwardLightShadowTerms(light, P, N, viewDepth, saturate(dot(N, normalize(toLight))),
                                             subsurfaceDensity, profileTransmission, transmissionActive,
                                             shading.shadingModel != ShadingModelToon, shading.objectShadowReceiver,
                                             baked);
        }

#if DIRECT_LIGHTING_RAY_SHADOWS
        if (rayShadowed) {
            const float3 traced = ForwardRayShadowTerms(light, rayShadow, baked);
            shadow = readsShadowMaps ? float3(traced.x, shadow.yz) : traced;
        }
#endif
#if DIRECT_LIGHTING_TRANSLUCENT_SHADOWS
        // 반투명 그림자는 표면 그림자에 건다(UE 투영의 SSS 채널 값 1): directional은 CSM × 반투명(UE R × B),
        // local은 광원 그림자와의 최소(UE 같은 B 채널 BO_Min)다. directional은 Hair 투과 그림자에도 곱한다(UE
        // GetShadowTerms TransmissionShadow *= z — SSS 그림자 y는 그대로).
        const float translucentVisibility =
            TranslucentShadowLightVisibility(light.translucentShadowCell, light.shadowSharpen, P);
        const bool directionalLight = light.kind == ForwardLightKindDirectional;
        shadow.x = directionalLight ? shadow.x * translucentVisibility : min(shadow.x, translucentVisibility);
        translucentTransmission = directionalLight ? translucentVisibility : 1.0;
#endif
    }

    // 그림자 x가 0이면 contact shadow를 곱해도 0이고 DefaultLit 결과는 그림자 x에 비례한다.
    if (shading.shadingModel == ShadingModelDefaultLit && shadow.x == 0.0 && !transmissionActive) {
        return result;
    }

    // UE TransmissionShadow(투과 몫 곱 — Hair BxDF 입력)다. 그림자 y는 SSS 그림자(UE TransmittanceOrOpticalThickness
    // 자리 — Subsurface·profile BxDF 입력)이고 둘은 contact shadow 전에는 같다.
    float transmissionShadow = shadow.z * translucentTransmission;
#if DIRECT_LIGHTING_CONTACT_SHADOWS
    // contact shadow는 SurfaceShadow·TransmissionShadow에만 곱한다(UE ApplyContactShadowWithShadowTerms — 34.2절 RS10e).
    const float contactOcclusion =
        ContactShadowOcclusion(light.contactShadowLength, light.contactShadowCastingIntensity,
                               light.contactShadowNonCastingIntensity, light.contactShadowEligible,
                               light.castsShadows, light.castsDynamicShadows, shading.shadingModel, shading.opacity, P,
                               normalize(toLight), viewDepth, svPosition);
    shadow.x *= 1.0 - contactOcclusion;
    transmissionShadow *= 1.0 - contactOcclusion;
#endif

#if MERGE_LIGHTING_CALL_SITES
    EvaluateRectSpecular(bxdfShading, profileLobes, bxdfNormal, N, V, area);
#endif
#if TOON_SHADING
    float2 toonRampWeight = float2(0.0, 0.0);
#endif
    ForwardDirectLightingTerms terms;
    if (shading.shadingModel == ShadingModelClearCoat) {
        terms = ForwardClearCoatBxDF(bxdfShading, bxdfNormal, N, V, area);
#if !MERGE_LIGHTING_CALL_SITES
    } else if (shading.shadingModel == ShadingModelSubsurface) {
        terms = ForwardSubsurfaceBxDF(bxdfShading, N, V, area, shadow.y, gbufferAo);
#endif
    } else if (shading.shadingModel == ShadingModelSubsurfaceProfile) {
        terms = ForwardSubsurfaceProfileBxDF(bxdfShading, N, V, area, profileLobes, profileTransmission, transmissionActive,
                                             shadow.y);
#if !MERGE_LIGHTING_CALL_SITES
    } else if (shading.shadingModel == ShadingModelTwoSidedFoliage) {
        terms = ForwardTwoSidedBxDF(bxdfShading, N, V, area);
#endif
#if !LAYERED_SLAB_SHADING
    // slab closure에는 이 모델들이 없다(천은 fuzz로 얹고 Hair·Eye는 GBuffer로 푼다).
    } else if (shading.shadingModel == ShadingModelCloth) {
        terms = ForwardClothBxDF(bxdfShading, N, V, area);
    } else if (shading.shadingModel == ShadingModelEye) {
        terms = ForwardEyeBxDF(bxdfShading, N, V, area);
    } else if (shading.shadingModel == ShadingModelHair) {
        // UE HairBxDF(ShadingModels.ush:110–119): 투과 몫만, SSS 그림자(shadow.y)를 받고 Backlit 입력은 1이다.
        terms.diffuse = float3(0.0, 0.0, 0.0);
        terms.specular = float3(0.0, 0.0, 0.0);
        terms.transmission = area.falloff * HairShading(bxdfShading, area.diffuseL, V, N, transmissionShadow, 1.0, 0.0);
#endif
#if TOON_SHADING
    } else if (shading.shadingModel == ShadingModelToon) {
        // 투과율은 거리 기반 그림자(shadow.y)와 구운 그림자까지 든 투과 몫(shadow.z)의 작은 쪽이다(30.6.6절). 접촉·반투명
        // 그림자는 반사에만 건다(UE).
        terms = ForwardToonBxDF(bxdfShading, N, V, area, min(shadow.y, shadow.z), toonRampWeight);
        transmissionShadow = 1.0;
#endif
    } else {
        // DefaultLit에 투과를 더하는 모델도 여기서 한 번만 부른다. FXC는 함수를 호출 자리마다 펼친다.
        terms = ForwardDefaultLitTerms(bxdfShading, N, V, area);
#if MERGE_LIGHTING_CALL_SITES
        if (shading.shadingModel == ShadingModelSubsurface) {
            terms = ForwardSubsurfaceBxDF(terms, bxdfShading, N, V, area, shadow.y, gbufferAo);
        } else if (shading.shadingModel == ShadingModelTwoSidedFoliage) {
            terms = ForwardTwoSidedBxDF(terms, bxdfShading, N, V, area);
        }
#endif
    }

#if LAYERED_SLAB_SHADING
#if DIRECT_LIGHTING_TRANSMISSION
    if (transmissionActive && LayeredScatterKind(shading.slab.state) == LayeredScatterDiffusion) {
        terms.transmission =
            LayeredScatterTransmission(bxdfShading, profileTransmission.params, N, V, area, shadow.y);
    }

#endif
    ApplyLayeredSlabCover(bxdfShading, N, V, area, terms.diffuse, terms.specular, terms.transmission);
#endif

    const float3 scale = light.color * mask;
    // 확산·투과 몫은 FalloffColor를 곱한다(UE BxDF마다 AreaLight.FalloffColor — rect source texture).
    terms.diffuse *= area.falloffColor;
    terms.transmission *= area.falloffColor;
    result.diffuse = scale * (shadow.x * terms.diffuse + transmissionShadow * terms.transmission) * light.diffuseScale;
    result.specular = scale * shadow.x * terms.specular * light.specularScale;
#if TOON_UNIFIED_DIFFUSE
    // 표면 색은 광원의 무게가 아니다(UE).
    result.toonRamp = toonRampWeight * Luminance(scale);
#endif
    return result;
}

// 직접광 표면 입력이다(25.3절 — 표면 값만, 머티리얼 문맥 없음).
struct DirectLightingSurface {
    // 셰이딩 위치(카메라 상대 world — PDO를 옮긴 위치)다.
    float3 translatedWorldPosition;
    // 단위 world 법선(양면 부호 적용 — UE GBuffer.WorldNormal)이다.
    float3 normal;
    // 표면에서 카메라 쪽 단위 벡터(UE CameraVector — 직교면 −view 전방)다.
    float3 cameraVector;
    // 픽셀 좌표(xy — light grid 셀)다.
    float4 svPosition;
    ShadingParameters shading;
    // 그림자 없는 광원의 그림자 항(UE ScreenSpaceData.AmbientOcclusion — Deferred는 화면 AO, Forward는 1)이다.
    float ambientOcclusion;
    // GBuffer AO(UE GBufferAO — Deferred는 GBuffer C.a, Forward+는 같은 식 GBufferAmbientOcclusion)다. Subsurface
    // back scatter가 읽는다.
    float gbufferAmbientOcclusion;
#if DIRECT_LIGHTING_CLOUD_SHADOW == 2
    // directional 번호 0 광원(대표 광원 — UE forward directional)의 구름 그림자다(44.5d절 VC4b3b — VS가
    // 표본한 값의 보간, 꺼져 있으면 1).
    float directionalCloudShadow;
#endif
};

#if DIRECT_LIGHTING_CLOUD_SHADOW == 1
// 광원 데이터 번호 lightIndex인 directional의 표면 구름 그림자다(44.5d절 VC4b3 — UE
// DeferredLightPixelShaders.usf:198–205). 상수 cloudShadowLights x·y가 대기 광원 0·1의 번호(없으면 음수)이고
// lerp(1, T(P), 표면 강도)다. 다른 광원은 1이다.
float DirectLightingCloudShadow(uint lightIndex, float3 P) {
    float cloud = 1.0;
    if (cloudShadowLights.x >= 0.0 && lightIndex == (uint)(cloudShadowLights.x + 0.5)) {
        cloud = lerp(1.0, SampleCloudShadowTransmittance(0u, P), cloudShadowSampling0.y);
    } else if (cloudShadowLights.y >= 0.0 && lightIndex == (uint)(cloudShadowLights.y + 0.5)) {
        cloud = lerp(1.0, SampleCloudShadowTransmittance(1u, P), cloudShadowSampling1.y);
    }

    return cloud;
}
#endif

// 광원 기여를 확산·반사 몫마다 더한다.
void AccumulateLightingSplit(inout LightingSplit total, LightingSplit light) {
    total.diffuse += light.diffuse;
    total.specular += light.specular;
#if TOON_UNIFIED_DIFFUSE
    total.toonRamp += light.toonRamp;
#endif
}

// 광원 밖에서 정한 그림자(구름, 이종 볼륨)를 기여 전체에 곱한다.
void ShadowLightingSplit(inout LightingSplit light, float shadow) {
    light.diffuse *= shadow;
    light.specular *= shadow;
#if TOON_UNIFIED_DIFFUSE
    light.toonRamp *= shadow;
#endif
}

#if DIRECT_LIGHTING_READS_VIRTUAL_SHADOWS && DIRECT_LIGHTING_VIRTUAL_SHADOW_MASKS
// 화소 하나가 읽는 가상 그림자의 화면 마스크다. 광원을 도는 차례로 자리를 센다(VirtualShadowMask.rsh).
struct VirtualShadowMaskReader {
    // 화면 사각형의 왼쪽 위가 0인 화소다.
    int2 pixel;
    uint4 localShadows;
    // 마스크에 있는 자리의 수다. 이 프레임에 마스크가 없으면 0이다.
    uint directionalSlots;
    uint localSlots;
    // 다음 광원의 자리다.
    uint nextDirectional;
    uint nextLocal;
};

VirtualShadowMaskReader OpenVirtualShadowMasks(float4 svPosition) {
    VirtualShadowMaskReader reader;
    reader.pixel = int2(svPosition.xy - viewRectMin);
    reader.localShadows = uint4(0u, 0u, 0u, 0u);
    reader.nextDirectional = 0u;
    reader.nextLocal = 0u;
    uint width = 0u;
    uint height = 0u;
    uint layers = 0u;
    // 마스크가 없는 프레임은 폭이 1이다.
    virtualShadowDirectionalMask.GetDimensions(width, height, layers);
    reader.directionalSlots = width > 1u ? layers : 0u;
    virtualShadowLocalMask.GetDimensions(width, height);
    reader.localSlots = width > 1u ? VirtualShadowMaskSlots : 0u;
    if (reader.localSlots > 0u) {
        reader.localShadows = virtualShadowLocalMask.Load(int3(reader.pixel, 0));
    }

    return reader;
}

// 광원의 그림자를 읽고 자리를 하나 넘긴다. 이 화소가 비추지 않는 광원도 부른다. 마스크에 없으면 음수다.
float NextVirtualShadowMask(inout VirtualShadowMaskReader reader, ForwardLight light) {
    float shadow = -1.0;
    if (light.takesVirtualShadowMask) {
        if (light.kind == ForwardLightKindDirectional) {
            if (reader.nextDirectional < reader.directionalSlots) {
                shadow = virtualShadowDirectionalMask.Load(int4(reader.pixel, int(reader.nextDirectional), 0));
            }

            ++reader.nextDirectional;
        } else {
            if (reader.nextLocal < reader.localSlots) {
                shadow = UnpackVirtualShadow(reader.localShadows, reader.nextLocal);
            }

            ++reader.nextLocal;
        }
    }

    return shadow;
}
#endif

// 표면의 직접광 확산·반사 몫이다(32.3절 — DefaultLit과 GBuffer D 모델 다섯(SubsurfaceProfile — 32.6.13절). Unlit과
// 렌더러가 평가하지 않는 모델은 0 — emissive는 호출자가 더한다).
LightingSplit EvaluateDirectLighting(DirectLightingSurface surface) {
    LightingSplit lighting = MakeLightingSplit(float3(0.0, 0.0, 0.0), float3(0.0, 0.0, 0.0));
    if (surface.shading.shadingModel == ShadingModelUnlit || !surface.shading.supported) {
        return lighting;
    }

    const ShadingParameters shading = surface.shading;
    const float3 N = surface.normal;
    const float3 V = surface.cameraVector;
    const float3 P = surface.translatedWorldPosition;
    // view 깊이(light grid 셀·CSM 단 선택)다.
    const float viewDepth = mul(float4(P, 1.0), translatedWorldToView).z;
    const SubsurfaceProfileLobes profileLobes = ForwardSubsurfaceProfileLobes(shading);
    const ForwardProfileTransmission profileTransmission = ForwardSubsurfaceProfileTransmission(shading, P, N);
    // directional 전부, 그다음 셀의 local(넘친 셀은 가시 local 전체 — 8.1절 보수 대체)을 한 반복·한 호출 자리에서
    // 평가한다(FXC가 호출 자리마다 광원 평가 전체를 펼친다 — 컴파일 시간, 32.7.9절). 순서는 전과 같다.
    const uint directionalCount = forwardLightCounts.x;
    const uint localCount = forwardLightCounts.y;
    ForwardLightCell cell = (ForwardLightCell)0;
    if (localCount > 0u) {
        cell = LoadForwardLightCell(ForwardLightGridCell(surface.svPosition, viewDepth));
    }

    const uint lightIterations = directionalCount + cell.count;
#if DIRECT_LIGHTING_READS_VIRTUAL_SHADOWS && DIRECT_LIGHTING_VIRTUAL_SHADOW_MASKS
    VirtualShadowMaskReader virtualShadowMasks = OpenVirtualShadowMasks(surface.svPosition);
#endif
    [loop] for (uint item = 0u; item < lightIterations; ++item) {
        uint lightIndex = item;
        if (item >= directionalCount) {
            lightIndex = directionalCount + ForwardLightCellEntry(cell, item - directionalCount);
        }

        ForwardLight light = LoadForwardLight(lightIndex);
#if DIRECT_LIGHTING_READS_VIRTUAL_SHADOWS && DIRECT_LIGHTING_VIRTUAL_SHADOW_MASKS
        light.virtualShadowMask = NextVirtualShadowMask(virtualShadowMasks, light);
#endif
#if DIRECT_LIGHTING_ATMOSPHERE_TRANSMITTANCE
        if (item < directionalCount) {
            light.color = AtmosphereTransmittanceLightColor(lightIndex * ForwardLightFloat4Count, light.color, P,
                                                            light.direction);
        }
#endif
        LightingSplit contribution =
            ForwardLightContribution(light, shading, P, N, V, viewDepth, surface.ambientOcclusion,
                                     surface.gbufferAmbientOcclusion, profileLobes, profileTransmission,
                                     surface.svPosition);
#if DIRECT_LIGHTING_CLOUD_SHADOW == 1
        // 구름 그림자는 광원 감쇠 전체(확산·투과·반사)에 곱한다(UE AttenuationRGB).
        if (item < directionalCount) {
            ShadowLightingSplit(contribution, DirectLightingCloudShadow(lightIndex, P));
        }
#elif DIRECT_LIGHTING_CLOUD_SHADOW == 2
        // 대표 광원의 정점 구름 그림자는 확산·반사에 곱한다(UE ForwardLightingCommon.ush:250–252).
        if (item == 0u && directionalCount > 0u) {
            ShadowLightingSplit(contribution, surface.directionalCloudShadow);
        }
#endif
#if DIRECT_LIGHTING_HETEROGENEOUS_VOLUME_SHADOW
        // 이종 볼륨 그림자는 광원 기여 전체(확산·투과·반사)에 곱한다(47.5e절 — UE 화면 mask sqrt(T)의 제곱).
        {
            const float record = DIRECT_LIGHTING_LIGHT_DATA[lightIndex * ForwardLightFloat4Count + 10u].y;
            if (record >= 0.0) {
                ShadowLightingSplit(contribution, SampleHeterogeneousVolumeShadow(uint(record), P));
            }
        }
#endif
        AccumulateLightingSplit(lighting, contribution);
    }

#if TOON_UNIFIED_DIFFUSE
    // 무게로 평균한 자리에서 ramp를 한 번 읽는다. 광원마다 읽지 않으므로 계단이 겹치지 않는다.
    const float rampPosition = lighting.toonRamp.y / max(lighting.toonRamp.x, ToonMinRampWeight);
    lighting.diffuse *= ToonDiffuseRamp(shading.toon, rampPosition);
#endif
    return lighting;
}

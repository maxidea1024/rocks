#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>
#include <GraphicsTypes/ChannelSwizzle.h>
#include <RenderData/RenderIds.h>

// 장면 광원 기술이다(Docs/Design/Renderer 24.2절 — RS1). 게임 lane이 단위 변환·온도·밝기를 반영한
// 셰이더 값으로 보낸다(UE FLightSceneProxy의 셰이더 파라미터 몫).
namespace rocks::render {

// 광원 종류다. 값은 UE light type 번호와 같다(Sh/Shared/LightDefinitions.h — 0 directional, 1
// point, 2 spot, 3 rect).
enum class RenderLightKind : uint8 {
    Directional = 0,
    Point = 1,
    Spot = 2,
    // 사각 면 광원(Renderer 32.14절 RS9e2b — UE FRectLightSceneProxy)이다.
    Rect = 3
};

// rect light 범위다(UE FRectLightSceneProxy — 반 크기 ≥ 0.5 cm(너비·높이 1 이상), barn door 각 cos
// 하한 cos 88°(UE GetRectLightBarnDoorMaxAngle), 길이 0.1 cm 이상).
inline constexpr float RenderRectLightMinHalfExtent = 0.5f;
inline constexpr float RenderRectLightMinBarnCosAngle = 0.0348994967f;
inline constexpr float RenderRectLightMinBarnLength = 0.1f;

// 한 장면에 그리는 directional 광원 상한이다(24.4절 — 결정적 순서로 앞에서부터).
inline constexpr uint32 RendererMaxDirectionalLights = 4;
// lighting channel 비트 마스크다(UE 채널 0–2).
inline constexpr uint32 RenderLightChannelMask = 0x7;
// point 광원의 원뿔 값이다(UE FPointLightSceneProxy — 원뿔 감쇠가 늘 1이 된다).
inline constexpr float RenderPointLightCosOuterCone = -2.0f;
inline constexpr float RenderPointLightInvCosConeDifference = 1.0f;

// 그림자 칸 기본값과 범위다(UE 광원 컴포넌트 기본·Clamp — 26.2절).
inline constexpr float RenderLightDefaultShadowBias = 0.5f;
inline constexpr float RenderLightMaxShadowBias = 10.0f;
inline constexpr double RenderLightDefaultDynamicShadowDistance = 40000.0;
inline constexpr uint32 RenderLightDefaultShadowCascades = 4;
// CSM 거리 fade 비율 기본값(UE ShadowDistanceFadeoutFraction 0.1 — Renderer 44.5d절 VC4b2)이다.
inline constexpr float RenderLightDefaultShadowDistanceFadeoutFraction = 0.1f;
inline constexpr uint32 RenderLightMaxShadowCascades = 10;
inline constexpr float RenderLightDefaultCascadeDistributionExponent = 3.0f;
inline constexpr float RenderLightMinCascadeDistributionExponent = 0.1f;
inline constexpr float RenderLightMaxCascadeDistributionExponent = 10.0f;
inline constexpr float RenderLightDefaultCascadeTransitionFraction = 0.1f;
inline constexpr float RenderLightMaxCascadeTransitionFraction = 0.3f;

// 광원 함수 기본값이다(UE ULightComponent 생성자 — LightComponent.cpp:484–487).
inline constexpr double RenderLightDefaultLightFunctionScale = 1024.0;
inline constexpr float RenderLightDefaultLightFunctionFadeDistance = 100000.0f;
inline constexpr float RenderLightDefaultLightFunctionDisabledBrightness = 0.5f;

// 대기 태양이 아님을 뜻하는 번호와 대기 태양 수(UE NUM_ATMOSPHERE_LIGHTS)다.
inline constexpr int32 RenderNoAtmosphereSunLight = -1;
inline constexpr uint32 RenderAtmosphereLightCount = 2;

// 광원의 mobility다(UE EComponentMobility). 정적 조명과 그림자의 규칙이 쓴다(Renderer 30.6.6절).
enum class RenderLightMobility : uint8 {
    Movable,
    // 직접광은 동적이고 간접광과 정적 그림자 mask를 굽는다.
    Stationary,
    // 직접광과 간접광을 모두 굽는다.
    Static
};

// 구운 그림자 채널이 없음을 뜻하는 번호와 채널 수(UE FLightmapQualityLevel 그림자 texture 네
// 채널)다.
inline constexpr int32 RenderNoShadowMapChannel = -1;
inline constexpr int32 RenderShadowMapChannelCount = 4;

// 그림자를 하드웨어 광선 추적으로 구하는가다(UE ECastRayTracedShadow — Docs/Design/RayScene 7.1절).
enum class RenderRayShadowMode : uint8 {
    Disabled,
    // CVar render.ray_shadows.enabled를 따른다.
    UseProjectSetting,
    Enabled
};

// 광선 추적 그림자가 픽셀마다 쏘는 광선 수의 상한이다.
inline constexpr uint32 RenderLightMaxRayShadowSamples = 64;

struct RenderLightDesc {
    RenderLightKind kind = RenderLightKind::Point;
    // world 위치(cm)다(directional은 쓰지 않는다).
    Vec3d position;
    // 광원이 비추는 방향의 반대(단위 벡터 — UE 저장값 −GetDirection)와 접선이다.
    Vec3d direction{0.0, 0.0, 1.0};
    Vec3d tangent{1.0, 0.0, 0.0};
    // 선형 셰이더 색(색 × 밝기 × 온도 — 24.2절 단위 표)이다.
    Vec3d color;
    // local 광원 감쇠 반경(cm, > 0)이다.
    double attenuationRadius = 1000.0;
    // local 광원을 그리는 최대 카메라 거리와 그 앞의 fade 구간(cm — UE MaxDrawDistance·
    // MaxDistanceFadeRange, Renderer 53.4절)이다. 최대 거리가 0 이하면 제한이 없다.
    float maxDrawDistance = 0.0f;
    float maxDistanceFadeRange = 0.0f;
    // 역제곱이면 0, 아니면 지수 falloff다.
    float falloffExponent = 0.0f;
    // spot 원뿔(UE CosOuterCone·1/(cosInner − cosOuter)) — point는 (−2, 1)이어야 한다.
    float cosOuterCone = RenderPointLightCosOuterCone;
    float invCosConeDifference = RenderPointLightInvCosConeDifference;
    // 구 광원 크기다(local cm — directional은 sin(반각)이라 1 이하). rect는 너비의 반이다(UE
    // SourceRadius = SourceWidth × 0.5).
    float sourceRadius = 0.0f;
    float softSourceRadius = 0.0f;
    // 캡슐 길이(cm — Renderer 32.14절 RS9e1)다. rect는 높이의 반이다(UE SourceLength = SourceHeight
    // × 0.5). directional은 0이어야 한다.
    float sourceLength = 0.0f;
    // rect barn door(UE RectLightBarnCosAngle = cos(각), RectLightBarnLength — cm)다. rect만
    // 쓴다(기본은 UE 기본 88°·20 cm).
    float rectBarnCosAngle = RenderRectLightMinBarnCosAngle;
    float rectBarnLength = 20.0f;
    // rect source texture(UE SourceTexture — Renderer 32.14.5절 RS9e2c)다: 렌더 lane 텍스처
    // handle(없으면 null — 게임 lane은 Ready Texture2D만 보내고 이 desc를 바꾼 packet이 끝날 때까지
    // 잡는다), GPU mip 수, 논리 크기(쿠킹 mip 0), 쿠킹 swizzle(atlas 채우기가 적용), UV (배율 xy,
    // offset xy)(UE SourceTextureScale·SourceTextureOffset — 각 [0, 1])다.
    RenderTextureRef rectSourceTexture;
    uint32 rectSourceTextureMips = 0;
    uint32 rectSourceTextureSize[2] = {};
    graphics::ChannelSwizzle rectSourceTextureSwizzle;
    float rectSourceTextureScaleOffset[4] = {1.0f, 1.0f, 0.0f, 0.0f};
    // rectSourceTexture가 render target이면 그 내용의 번호다. 바뀌면 렌더러가 atlas를 다시 채운다.
    uint64 rectSourceTextureRevision = 0;
    // IES light profile(Renderer 32.14.6절 RS9e3 — local 광원만, 없으면 null): TextureLightProfile
    // handle(장면 연결이 Ready만 싣는다)과 GPU mip 수다. 렌더러가 광원 profile atlas slice로
    // 복사한다.
    RenderTextureRef iesTexture;
    uint32 iesTextureMips = 0;
    // 광원 함수(Renderer 32.14.7절 RS9e4 — UE LightFunctionMaterial·LightFunctionScale·
    // LightFunctionFadeDistance·DisabledBrightness, rect LightFunctionConeAngle): LightFunction
    // 영역 렌더 머티리얼(없으면 null — 장면 연결이 Ready 머티리얼만 싣는다), 투영 축척(cm — X·Y는
    // 광원 방향에 수직, Z는 광원 방향, 성분 > 0), fade 거리(cm, > 0 — 이 카메라 거리에서
    // disabledBrightness가 된다), 끈 밝기(≥ 0), rect 원근 투영 tan(UE LightFunctionConeAngleTangent
    // — rect만, 0이면 직교).
    RenderMaterialId lightFunctionMaterial;
    Vec3d lightFunctionScale{RenderLightDefaultLightFunctionScale,
                             RenderLightDefaultLightFunctionScale,
                             RenderLightDefaultLightFunctionScale};
    float lightFunctionFadeDistance = RenderLightDefaultLightFunctionFadeDistance;
    float lightFunctionDisabledBrightness = RenderLightDefaultLightFunctionDisabledBrightness;
    float lightFunctionConeTan = 0.0f;
    float specularScale = 1.0f;
    float diffuseScale = 1.0f;
    // 간접광에만 곱하는 배율이다(UE IndirectLightingIntensity, 0 이상). Radia의 surface cache와
    // VoxelConeTracing이 쓴다.
    float indirectLightingScale = 1.0f;
    // lighting channel 비트(RenderLightChannelMask 안)다.
    uint32 lightingChannels = 1;
    // directional forward shading 우선순위(UE ForwardShadingPriority — 높은 것이 앞)다.
    int32 forwardShadingPriority = 0;
    // 동적 그림자를 만드는가(UE CastShadows && CastDynamicShadows — Renderer 26.2절)다. 컴포넌트를
    // 읽는 쪽이 채운다 — 기본은 거짓(손으로 만든 desc는 그림자가 없다).
    bool castShadows = false;
    // 빛이 subsurface profile 표면을 지나가는가(UE bTransmission — Renderer 32.6.19절)다. 그림자
    // 광원에서만 효과가 있다(UE Transmission()).
    bool transmission = false;
    // 물체별 반투명 그림자를 만드는가(UE bCastTranslucentShadows — Renderer 52.12절 TLV6c, 그림자
    // 광원에서만 효과가 있다)다. 컴포넌트를 읽는 쪽이 채운다(World 기본 directional 참·나머지
    // 거짓).
    bool castTranslucentShadows = false;
    // 사용자 bias·slope bias(UE GetUserShadowBias·GetUserShadowSlopeBias — 0–10), 해상도 배율,
    // 그림자 경계 선명도(UE ShadowSharpen 0–1)다.
    float shadowBias = RenderLightDefaultShadowBias;
    float shadowSlopeBias = RenderLightDefaultShadowBias;
    float shadowResolutionScale = 1.0f;
    float shadowSharpen = 0.0f;
    // contact shadow(Renderer 34.2절 RS10e — UE ContactShadowLength·LengthInWS·CastingIntensity·
    // NonCastingIntensity): 길이(0이면 끔 — 화면 비율, WS면 cm), 맞은 표면이 caster일 때와 아닐
    // 때의 가림 세기다.
    float contactShadowLength = 0.0f;
    bool contactShadowLengthInWorldSpace = false;
    float contactShadowCastingIntensity = 1.0f;
    float contactShadowNonCastingIntensity = 0.0f;
    // 광선 추적 그림자(Docs/Design/RayScene 7장 — UE CastRaytracedShadow·SamplesPerPixel·
    // ShadowSourceAngleFactor): 쓰는 방식, 픽셀마다 쏘는 광선 수(1–RenderLightMaxRayShadowSamples),
    // 그림자를 구할 때만 sourceRadius에 곱하는 배율(directional만, 0 이상)이다.
    RenderRayShadowMode rayShadow = RenderRayShadowMode::UseProjectSetting;
    uint32 rayShadowSamples = 1;
    float shadowSourceAngleFactor = 1.0f;
    // 볼륨 안개 산란 배율(UE VolumetricScatteringIntensity — ≥ 0)과 볼륨 안개 그림자(UE
    // bCastVolumetricShadow)다(Renderer 40.5a절 VF1).
    float volumetricScatteringIntensity = 1.0f;
    bool castVolumetricShadow = false;
    // 반투명 조명 볼륨에 주입하는가다(UE bAffectTranslucentLighting — Renderer 52.6절 TLV2).
    bool affectTranslucentLighting = true;
    // directional CSM(UE DynamicShadowDistanceMovableLight·DynamicShadowCascades·
    // CascadeDistributionExponent·CascadeTransitionFraction·ShadowCascadeBiasDistribution)이다.
    double dynamicShadowDistance = RenderLightDefaultDynamicShadowDistance;
    uint32 dynamicShadowCascades = RenderLightDefaultShadowCascades;
    float cascadeDistributionExponent = RenderLightDefaultCascadeDistributionExponent;
    float cascadeTransitionFraction = RenderLightDefaultCascadeTransitionFraction;
    float shadowCascadeBiasDistribution = 1.0f;
    // CSM 거리 fade 비율(UE ShadowDistanceFadeoutFraction — [0, 1])이다. 구름 불투명 그림자의 거리
    // fade가 쓴다(Renderer 44.5d절 VC4b2).
    float shadowDistanceFadeoutFraction = RenderLightDefaultShadowDistanceFadeoutFraction;
    // Stationary directional이 구운 그림자가 없는 물체마다 그림자를 따로 만드는가다(UE
    // bUseInsetShadowsForMovableObjects — Renderer 30.6.6절 RS7e2c).
    bool insetShadowsForMovableObjects = true;
    // 대기 태양 번호(UE AtmosphereSunLightIndex — directional만, 0·1, 대기 태양이 아니면 −1)와
    // 원반 색 배율(UE AtmosphereSunDiskColorScale)이다(Renderer 28.5절 RS5d).
    int32 atmosphereSunLightIndex = RenderNoAtmosphereSunLight;
    Vec3d atmosphereSunDiskColorScale{1.0, 1.0, 1.0};
    // 볼륨 구름 산란 휘도 배율(UE CloudScatteredLuminanceScale — Renderer 44.5b절 VC2, 대기 광원일
    // 때 구름 조명에 곱한다)이다.
    Vec3d cloudScatteredLuminanceScale{1.0, 1.0, 1.0};
    // 구름 그림자 맵(Renderer 44.5d절 VC4 — UE bCastCloudShadows·CloudShadowStrength·
    // CloudShadowOnAtmosphereStrength·CloudShadowOnSurfaceStrength·CloudShadowDepthBias(km)·
    // CloudShadowExtent(km)·CloudShadowMapResolutionScale·CloudShadowRaySampleCountScale·
    // bCastShadowsOnClouds)다. 대기 태양 광원일 때만 쓴다.
    bool castCloudShadows = false;
    float cloudShadowStrength = 1.0f;
    float cloudShadowOnAtmosphereStrength = 1.0f;
    float cloudShadowOnSurfaceStrength = 1.0f;
    float cloudShadowDepthBias = 0.0f;
    float cloudShadowExtent = 150.0f;
    float cloudShadowMapResolutionScale = 1.0f;
    float cloudShadowRaySampleCountScale = 1.0f;
    bool castShadowsOnClouds = false;
    // 대기(Renderer 53.6절)다: 불투명 그림자를 대기에 드리움(UE bCastShadowsOnAtmosphere), 불투명
    // 표면의 픽셀마다 대기 투과율(UE bPerPixelAtmosphereTransmittance — 끄면 지면 투과율 하나).
    // 대기 태양 광원일 때만 쓴다.
    bool castShadowsOnAtmosphere = false;
    bool perPixelAtmosphereTransmittance = false;
    // 광선 축(Renderer 40.5g절 LS1 — directional만 쓴다): 가림 켬·가림 0일 때 밝기·가림 깊이
    // 범위(cm, > 0), 광선 축 덮어쓰기 광원 쪽 단위 벡터(UE LightShaftOverrideDirection을 뒤집은
    // 것 — 0 벡터면 덮어쓰기 없음, 렌더러가 direction을 쓴다), bloom 켬·배율·문턱·최대 밝기·
    // tint(선형)다(UE 기본값).
    bool lightShaftOcclusion = false;
    float occlusionMaskDarkness = 0.05f;
    float occlusionDepthRange = 100000.0f;
    Vec3d lightShaftOverrideToLight;
    bool lightShaftBloom = false;
    float bloomScale = 0.2f;
    float bloomThreshold = 0.0f;
    float bloomMaxBrightness = 100.0f;
    Vec3d bloomTint{1.0, 1.0, 1.0};
    // 직접광을 라이트맵에 모두 구웠다(Renderer 30.6.6절 RS7e1 — directional만. 구운 local 광원은
    // 보내지 않는다). 표면·볼륨 조명과 그림자에서 빠지고, 대기·구름·안개의 태양과 광선 축으로는
    // 남는다(UE ShouldRenderLightViewIndependent).
    bool directLightingBaked = false;
    // 정적 그림자의 규칙(Renderer 30.6.6절 RS7e2)이 보는 값이다. Movable이면 나머지는 보지 않는다.
    // castStaticShadows는 UE CastShadows && CastStaticShadows다.
    RenderLightMobility mobility = RenderLightMobility::Movable;
    bool castStaticShadows = false;
    // 쓰는 구운 결과에 이 광원의 유효한 항목이 있다(UE IsPrecomputedLightingValid).
    bool precomputedValid = false;
    // 구운 그림자 mask의 채널(0–3)이다. 겹치는 광원이 넷을 넘어 받지 못했거나 굽지 않았으면 −1이다.
    int32 shadowMapChannel = RenderNoShadowMapChannel;
    // 게임 장면이다. 굽지 않은 광원의 미리 보기 그림자를 게임에서 끄는 설정이 본다.
    bool inGameScene = false;
};

struct RenderLightAdd {
    RenderLightId id;
    RenderLightDesc desc;
};

// 값 교체다(id 유지 — 색·세기·반경·원뿔 등, 24.3절).
struct RenderLightUpdate {
    RenderLightId id;
    RenderLightDesc desc;
};

// 위치·방향만 바꾼다(변환 — 프레임 끝 한 번).
struct RenderLightTransform {
    RenderLightId id;
    Vec3d position;
    Vec3d direction;
    Vec3d tangent;
};

// 볼륨 안개 변환 상수다(Renderer 40.5a절 VF1 — UE SceneCore.cpp:418·422–428): 위상 g 상한, 발광
// 배율(UE r.SupportExpFogMatchesVolumetricFog 0), 근접 fade가 없을 때의 역수다.
inline constexpr float RenderVolumetricFogMaxPhaseG = 0.99f;
inline constexpr double RenderVolumetricFogEmissiveScale = 1.0e-4;
inline constexpr float RenderVolumetricFogNoNearFadeInv = 1.0e8f;

// 장면 height fog 값이다(Renderer 28.2절 — UE FExponentialHeightFogSceneInfo 변환 뒤 값,
// SceneCore.cpp:399–407: 밀도·falloff는 표시 배율 ÷ 1000, 둘째 층 높이 = 높이 + offset). 층은
// 둘이다.
struct RenderHeightFogDesc {
    bool present = false;
    float density[2] = {};
    float heightFalloff[2] = {};
    // 층 높이(cm, 월드 Z)다.
    double height[2] = {};
    // 안개 inscattering 색(선형 휘도 — UE FogInscatteringLuminance)과 방향성 inscattering 색(UE
    // DirectionalInscatteringLuminance — 광원 휘도를 곱하기 전)이다.
    Vec3d inscatteringColor;
    Vec3d directionalInscatteringColor;
    // 대기 하늘 ambient 색 배율이다(UE SkyAtmosphereAmbientContributionColorScale —
    // Renderer 28.8절: 안개 색 += 배율 × 대기 heightFogContribution × 먼 하늘빛).
    Vec3d skyAtmosphereAmbientContributionColorScale{1.0, 1.0, 1.0};
    float directionalInscatteringExponent = 4.0f;
    float directionalInscatteringStartDistance = 10000.0f;
    float maxOpacity = 1.0f;
    float startDistance = 0.0f;
    float endDistance = 0.0f;
    float cutoffDistance = 0.0f;
    // 볼륨 안개 값이다(Renderer 40.5a절 VF1 — UE FExponentialHeightFogSceneInfo,
    // SceneCore.cpp:404–430): 위상 g([−0.99, 0.99]), albedo(선형), 발광(선형 × 1e-4), 소멸 배율,
    // 원평면(시작 + view 거리 — cm), 시작 거리, 근접 fade 거리 역수(0이면 1e8), 정적 조명 산란
    // 배율(볼륨 라이트맵의 구운 빛 — 30.7.3절), 광원 색을 안개 inscattering 색으로 바꾸는가다.
    float volumetricFogScatteringDistribution = 0.2f;
    Vec3d volumetricFogAlbedo{1.0, 1.0, 1.0};
    Vec3d volumetricFogEmissive;
    float volumetricFogExtinctionScale = 1.0f;
    float volumetricFogDistance = 6000.0f;
    float volumetricFogStartDistance = 0.0f;
    float volumetricFogNearFadeInDistanceInv = 1.0e8f;
    float volumetricFogStaticLightingScatteringIntensity = 1.0f;
    bool overrideLightColorsWithFogInscatteringColors = false;
    // 볼륨 안개를 켰는가다(UE bEnableVolumetricFog — 40.5b절 VF2: 렌더러 설정
    // render.volumetric_fog도 켜졌고 거리 > 0이면 froxel 격자를 그리고 height fog는 볼륨 원평면
    // 뒤만 그린다).
    bool volumetricFog = false;
    // 주 pass(반사 capture가 아닌 view)에 그리는가, 반사 capture에 보이는가, 실시간 sky capture에
    // 보이는가다(Renderer 44.5f절 VC6c1·개정 451 — UE
    // bRenderInMainPass·bVisibleInReflectionCaptures· bVisibleInRealTimeSkyCaptures). 주 pass에
    // 그리지 않으면 그 view의 해석 안개·볼륨 안개 조회가 (0, 1)이다(지역 안개 볼륨은 그대로). 반사
    // capture에 보이지 않으면 반사 capture view는 fog pass를 돌지 않는다(안개 상수는 그대로 —
    // 반투명·구름·볼륨 안개는 안개를 쓴다).
    bool renderInMainPass = true;
    bool visibleInReflectionCaptures = true;
    bool visibleInRealTimeSkyCaptures = true;
    // holdout이다(UE bHoldout — Renderer 46.6절 HO3). 출력 알파를 전파하고 primitive holdout을 켠
    // view에서 안개 색을 버리고(투과 그대로) 안개 자리를 뚫는다.
    bool holdout = false;
};

// 장면 sky atmosphere 값이다(Renderer 28.5절 RS5d — UE FAtmosphereSetup::InternalInit 변환 뒤 값,
// SkyAtmosphereCommonData.cpp:93–147). 거리는 km, 산란·흡수 계수는 1/km다.
struct RenderSkyAtmosphereDesc {
    bool present = false;
    float bottomRadiusKm = 6360.0f;
    // 바닥 + max(0.1, 대기 높이)다.
    float topRadiusKm = 6420.0f;
    // 선형 지면 albedo(sRGB 8비트 색을 바꾼 값)다.
    Vec3d groundAlbedo;
    // clamp [0, 100]이다.
    float multiScatteringFactor = 1.0f;
    Vec3d rayleighScattering;
    // −1/지수 분포(km)다.
    float rayleighDensityExpScale = -1.0f / 8.0f;
    Vec3d mieScattering;
    Vec3d mieAbsorption;
    // 산란 + 흡수다.
    Vec3d mieExtinction;
    float miePhaseG = 0.8f;
    float mieDensityExpScale = -1.0f / 1.2f;
    // 흡수(오존) 소광과 텐트 분포를 바꾼 두 직선(높이 < 층 폭이면 0번)이다.
    Vec3d absorptionExtinction;
    float absorptionDensity0LayerWidth = 0.0f;
    float absorptionDensity0ConstantTerm = 0.0f;
    float absorptionDensity0LinearTerm = 0.0f;
    float absorptionDensity1ConstantTerm = 0.0f;
    float absorptionDensity1LinearTerm = 0.0f;
    // 행성 중심(world km)이다.
    Vec3d planetCenterKm;
    Vec3d skyLuminanceFactor{1.0, 1.0, 1.0};
    Vec3d skyAndAerialPerspectiveLuminanceFactor{1.0, 1.0, 1.0};
    float aerialPerspectiveViewDistanceScale = 1.0f;
    // 대기가 height fog에 더하는 빛의 배율(≥ 0)이다(UE HeightFogContribution — Renderer 28.8절).
    float heightFogContribution = 1.0f;
    // AP 시작 깊이(km, ≥ 0)다.
    float aerialPerspectiveStartDepthKm = 0.1f;
    float traceSampleCountScale = 1.0f;
    // 지면 transmittance 계산의 최소 광원 고도각(도)이다.
    float transmittanceMinLightElevationAngle = -90.0f;
    // 거짓이면 하늘 pass를 그리지 않는다(LUT는 만든다 — UE bRenderInMainPass).
    bool renderInMainPass = true;
    // holdout이다(UE bHoldout — Renderer 46.6절 HO3). 출력 알파를 전파하는 view에서 하늘 자리를
    // 뚫고(holdout을 켠 view는 하늘·AP 빛도 버린다), AP 볼륨 내산란은 늘 0이다(UE와 같다).
    bool holdout = false;
};

// 볼륨 구름 추적 최대 거리 방식이다(UE EVolumetricCloudTracingMaxDistanceMode).
enum class RenderVolumetricCloudTracingMaxDistanceMode : uint8 {
    // 층 진입점부터 잰다.
    DistanceFromCloudLayerEntryPoint = 0,
    // 카메라부터 잰다.
    DistanceFromPointOfView = 1
};

// 장면 볼륨 구름 값이다(Renderer 44.5a절 VC1 — UE FVolumetricCloudSceneProxy, 장면에 하나). 거리는
// km(컴포넌트 값 그대로)다. 범위는 컴포넌트 setter가 지키고 렌더러가 다시 검사한다.
struct RenderVolumetricCloudDesc {
    bool present = false;
    float layerBottomAltitudeKm = 5.0f;
    float layerHeightKm = 10.0f;
    float tracingStartMaxDistanceKm = 350.0f;
    float tracingStartDistanceFromCameraKm = 0.0f;
    RenderVolumetricCloudTracingMaxDistanceMode tracingMaxDistanceMode =
        RenderVolumetricCloudTracingMaxDistanceMode::DistanceFromCloudLayerEntryPoint;
    float tracingMaxDistanceKm = 50.0f;
    // 장면에 대기가 있으면 대기 행성 반지름·중심을 쓴다(UE와 같다 — VolumetricCloudLayerOf).
    float planetRadiusKm = 6360.0f;
    // 선형 지면 albedo(sRGB 8비트 색을 바꾼 값)다.
    Vec3d groundAlbedo;
    // 구름 머티리얼(Volume 영역 — 없으면 null)이다. 게임 lane이 Ready이고 렌더러에 추가가 간
    // 뒤에만 싣는다.
    RenderMaterialId material;
    bool usePerSampleAtmosphericLightTransmittance = false;
    float skyLightCloudBottomOcclusion = 0.5f;
    float viewSampleCountScale = 1.0f;
    float reflectionViewSampleCountScale = 1.0f;
    float shadowViewSampleCountScale = 1.0f;
    float shadowReflectionViewSampleCountScale = 1.0f;
    float shadowTracingDistanceKm = 15.0f;
    float stopTracingTransmittanceThreshold = 0.005f;
    float aerialPerspectiveRayleighScatteringStartDistanceKm = 0.0f;
    float aerialPerspectiveRayleighScatteringFadeDistanceKm = 0.0f;
    float aerialPerspectiveMieScatteringStartDistanceKm = 0.0f;
    float aerialPerspectiveMieScatteringFadeDistanceKm = 0.0f;
    bool holdout = false;
    bool renderInMainPass = true;
    bool visibleInRealTimeSkyCaptures = true;
    // 머티리얼이 구름을 흘려보내는 속도(world cm/s)다. 구름 history 재투영만 쓴다(44.5g절 VC8c 11).
    Vec3d windVelocity;
};

// sky light의 확산을 표면에 어떻게 더하는가다(Docs/Design/Renderer 30.6.9절 RS7e1). 반사는 어느
// 값에서나 그대로 더한다.
enum class RenderSkyLightDiffuse : uint8 {
    // 모든 화소에 더한다(Movable이거나 굽지 않았다).
    Dynamic,
    // 어디에도 더하지 않는다(구운 Static — 라이트맵과 볼륨 라이트맵에 들어 있다).
    Baked,
    // 라이트맵을 쓰는 화소에만 더하지 않는다(저품질 라이트맵의 Stationary).
    BakedInLightmap,
    // 라이트맵을 쓰는 화소에는 base pass가 하늘 가림을 곱해 더한다(고품질 라이트맵의 Stationary —
    // RS7e2d). 나머지 화소는 Dynamic과 같다.
    OccludedInLightmap
};

// sky light 광원 출처다(UE ESkyLightSourceType).
enum class RenderSkyLightSource : uint8 {
    // 먼 장면(RS7a는 하늘·안개·아래 반구 — 장면 메시 몫은 RS7b)을 capture한다.
    CapturedScene = 0,
    // 지정 cube를 쓴다(RS7b와 함께 — RS7a는 sky light 없음과 같다).
    SpecifiedCubemap = 1
};

// sky light 기본 cube 크기(UE CubemapResolution 128)다.
inline constexpr uint32 DefaultSkyLightCubemapResolution = 128;
// sky light 기본 하늘 거리(cm — UE SkyDistanceThreshold 150000)다.
inline constexpr double DefaultSkyLightDistanceThreshold = 150000.0;
// 구름 sky AO 기본값과 하한(Renderer 44.5e절 VC5 — UE SkyLightComponent.cpp:332–336, ClampMin)이다.
inline constexpr float DefaultSkyLightCloudAoStrength = 1.0f;
inline constexpr float DefaultSkyLightCloudAoExtentKm = 150.0f;
inline constexpr float DefaultSkyLightCloudAoMapResolutionScale = 1.0f;
inline constexpr float DefaultSkyLightCloudAoApertureScale = 0.05f;
inline constexpr float MinSkyLightCloudAoExtentKm = 1.0f;
inline constexpr float MinSkyLightCloudAoMapResolutionScale = 0.25f;

// 장면 sky light 값이다(24.2절, 30.2절 RS7a — capture·SH·셰이딩).
struct RenderSkyLightDesc {
    bool present = false;
    // 색 × 세기(선형)다.
    Vec3d color;
    // 아래 반구를 단색으로 덮는가(UE bLowerHemisphereIsSolidColor)와 그 색·덮는 비율(UE
    // LowerHemisphereColor.rgb·a — 기본 검정 a 1)이다.
    bool lowerHemisphereIsBlack = true;
    Vec3d lowerHemisphereColor;
    double lowerHemisphereCoverage = 1.0;
    // capture 위치(world cm — 컴포넌트 위치, UE CapturePosition)다.
    Vec3d capturePosition;
    // 매 프레임 capture하는가(UE bRealTimeCaptureEnabled — mobility가 Static이 아닐 때만)다.
    bool realTimeCapture = false;
    // capture cube 크기(UE CubemapResolution — 렌더러가 2의 거듭제곱으로 올리고 [16, 1024]로
    // 자른다)다.
    uint32 cubemapResolution = DefaultSkyLightCubemapResolution;
    RenderSkyLightSource source = RenderSkyLightSource::CapturedScene;
    RenderSkyLightDiffuse diffuse = RenderSkyLightDiffuse::Dynamic;
    // 그림자를 드리우는가다(UE CastShadows). OccludedInLightmap일 때 라이트맵의 하늘 가림을 곱할지
    // 정한다. 끄면 가림 없이 더한다.
    bool castShadows = true;
    // 장면을 찍는 sky light를 다시 찍게 하는 번호다. 구운 조명이 바뀌면 게임 lane이
    // 올린다(30.6.10절 RS7e1). 실시간 capture와 지정 cube는 보지 않는다.
    uint32 captureRevision = 0;
    // 이보다 먼 장면은 하늘로 본다(cm, ≥ 0 — UE SkyDistanceThreshold). 반사 capture가 이 거리
    // 근처에서 알파를 0으로 줄여 sky light가 채우게 한다(30.3절 RS7b).
    double skyDistanceThreshold = DefaultSkyLightDistanceThreshold;
    // 지정 cube다(source가 SpecifiedCubemap일 때 — 30.3절 RS7b5a). 게임 lane은 Ready인
    // TextureCube만 보내고, 없거나 쓸 수 없으면 null이다(렌더러는 SpecifiedCubemap + null을 sky
    // light 없음으로 본다). 값은 렌더 lane 텍스처 handle이고 게임 lane이 이 desc를 바꾼 packet이
    // 끝날 때까지 텍스처를 잡는다.
    RenderTextureRef cubemap;
    // 지정 cube GPU 텍스처의 mip 수다(쿠킹 mip 수 − 건너뛴 선택 mip 수, 30.3절 RS7b5b). 바뀌면
    // 렌더러가 다시 찍는다. 렌더 그래프에는 이 값이 아니라 장치의 mip 수로 들인다. cubemap이
    // null이면 0이다.
    uint32 cubemapMips = 0;
    // 지정 cube가 render target이면 그 내용의 번호다. 바뀌면 렌더러가 다시 찍는다.
    uint64 cubemapContentRevision = 0;
    // 지정 cube의 Z축 회전(도 — UE SourceCubemapAngle, 범위를 자르지 않는다)이다.
    double sourceCubemapAngle = 0.0;
    // 볼륨 안개 sky 산란 배율(UE SkyLight VolumetricScatteringIntensity — ≥ 0, 40.5a절 VF1)이다.
    float volumetricScatteringIntensity = 1.0f;
    // 구름 sky AO(44.5e절 VC5 — UE bCloudAmbientOcclusion·CloudAmbientOcclusion*)다: 켬, 세기(≥ 0),
    // 맵 반지름(km, ≥ 1), 해상도 배율(≥ 0.25), 원뿔 크기([0, 1]). 장면 검사는 범위 밖을 거부한다.
    bool cloudAmbientOcclusion = false;
    float cloudAmbientOcclusionStrength = DefaultSkyLightCloudAoStrength;
    float cloudAmbientOcclusionExtentKm = DefaultSkyLightCloudAoExtentKm;
    float cloudAmbientOcclusionMapResolutionScale = DefaultSkyLightCloudAoMapResolutionScale;
    float cloudAmbientOcclusionApertureScale = DefaultSkyLightCloudAoApertureScale;
};

} // namespace rocks::render

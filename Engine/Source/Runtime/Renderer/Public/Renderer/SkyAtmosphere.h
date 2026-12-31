#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <Core/Result.h>
#include <RenderData/RenderLightDesc.h>
#include <RendererShaders/RendererShaderParameters.h>

// sky atmosphere의 CPU 참조다(Docs/Design/Renderer 28.5절 RS5d). UE SkyAtmosphere.usf·
// SkyAtmosphereCommon.ush의 기본 경로(LUT 넷, FASTSKY·FASTAERIALPERSPECTIVE 하늘 pass, 태양 원반)와
// SkyAtmosphereCommonData.cpp(지면 transmittance·view 값)를 double로 옮긴다. GPU 셰이더
// /Engine/Private/Sky/SkyAtmosphereCommon.rsh가 같은 식·같은 LUT 표본(Load bilinear)을 쓰고
// self-test가 둘을 비교한다. 거리는 km(대기)와 cm(translated world)를 함수 이름·인자 이름으로
// 구분한다.
//
// 사용 예(프레임마다):
//   render::SkyAtmosphereLuts luts(allocator);
//   render::BuildSkyTransmittanceLut(atmosphere, luts.transmittance);
//   render::BuildSkyMultiScatteringLut(atmosphere, luts.transmittance, luts.multiScattering);
//   const render::SkyAtmosphereViewData view = render::ComputeSkyAtmosphereViewData(
//       atmosphere, cameraLocation, viewForward, nearClipCm);
//   const render::SkyAtmosphereLight lights[render::RenderAtmosphereLightCount] = {
//       render::MakeSkyAtmosphereLight(sun), render::MakeSkyAtmosphereLight(moon)};
//   render::BuildSkyViewLut(atmosphere, view, lights, luts, luts.skyView);
namespace rocks::render {

// LUT 크기다(UE r.SkyAtmosphere.*LUT.Width·Height·DepthResolution 기본).
inline constexpr uint32 SkyTransmittanceLutWidth = 256;
inline constexpr uint32 SkyTransmittanceLutHeight = 64;
inline constexpr uint32 SkyMultiScatteringLutSize = 32;
inline constexpr uint32 SkyViewLutWidth = 192;
inline constexpr uint32 SkyViewLutHeight = 104;
inline constexpr uint32 SkyAerialPerspectiveLutSize = 32;
inline constexpr uint32 SkyAerialPerspectiveLutDepth = 16;
// LUT 텍셀의 float 수(RGBA)다.
inline constexpr uint32 SkyLutChannels = 4;
// AP 볼륨 깊이(km — UE r.SkyAtmosphere.AerialPerspectiveLUT.Depth)다.
inline constexpr double SkyAerialPerspectiveDepthKm = 96.0;
// 표본 수다(UE CVar 기본 — TransmittanceLUT.SampleCount, MultiScatteringLUT.SampleCount,
// SampleCountMin, FastSkyLUT.SampleCountMin, SkyAtmosphereBaseSampleCount·SampleCountMax 32,
// DistanceToSampleCountMax 150 km, AP 조각당 기본 1·최대 2).
inline constexpr double SkyTransmittanceSampleCount = 10.0;
inline constexpr double SkyMultiScatteringSampleCount = 15.0;
inline constexpr double SkySampleCountMin = 2.0;
inline constexpr double SkyViewSampleCountMin = 4.0;
inline constexpr double SkyBaseSampleCount = 32.0;
inline constexpr double SkyMaxSampleCount = 32.0;
inline constexpr double SkyDistanceToSampleCountMaxKm = 150.0;
inline constexpr double SkyAerialPerspectiveBaseSamplesPerSlice = 1.0;
inline constexpr double SkyAerialPerspectiveMaxSamplesPerSlice = 2.0;
// cm → km(UE CM_TO_SKY_UNIT)다.
inline constexpr double SkyKilometersPerCentimeter = 1.0e-5;
// 정밀도 offset(km — UE PLANET_RADIUS_OFFSET 1 m)과 하늘 카메라를 지면 위로 올리는 높이(km — UE
// ComputeViewData PlanetRadiusOffset 5 m)다.
inline constexpr double SkyPlanetRadiusOffsetKm = 0.001;
inline constexpr double SkyCameraAboveGroundKm = 0.005;
// sky view LUT를 쓰는 높이 상한 비율(UE PLANET_RADIUS_RATIO_SAFE_EDGE)이다.
inline constexpr double SkyPlanetRadiusRatioSafeEdge = 1.00000155763;
// ray march 표본 위치(구간 안 비율 — UE DEFAULT_SAMPLE_OFFSET, 픽셀 noise 끔)다.
inline constexpr double SkySampleOffset = 0.3;
// 기본 ray 끝 상한(km — UE IntegrateSingleScatteredLuminance tMaxMax 기본)이다.
inline constexpr double SkyDefaultMaxTraceKm = 9000000.0;

// 직접 ray march(EvaluateSkyAtmosphereRayMarch)의 선택 인자다(44.5f절 VC6h1 — 구름 위 고품질 공중
// 원근, UE SAMPLE_ATMOSPHERE_ON_CLOUDS). 기본은 하늘 픽셀 ray march와 같다.
struct SkyAtmosphereRayMarchOptions {
    // 대기 꼭대기로 옮긴 뒤 방향으로 더하는 시작 거리(km — 보통 view AP 시작 거리)다.
    double startKm = 0.0;
    // 옮긴 시작점부터 잰 적분 끝 상한(km — 구름 앞 깊이)이다.
    double maxDistanceKm = SkyDefaultMaxTraceKm;
    // 광학 깊이·산란 구간 배율(대기 aerialPerspectiveViewDistanceScale)이다.
    double viewDistanceScale = 1.0;
    // 휘도에 skyLuminanceFactor를 곱하는가다(UE 구름 위 AP는 LuminanceScale 1 — 거짓).
    bool applyLuminanceFactor = true;
    // 광선 시작 위치(행성 중심 기준 km)다. null이면 하늘 카메라다(직교 view는 화소마다
    // SkyAtmosphereRayStartKm 값을 준다).
    const Vec3d* startPlanetKm = nullptr;
};
// 태양 원반 휘도 상한(UE MaxLightLuminance)과 하늘 pass 출력 상한(UE Max10BitsFloat × 0.5)이다.
inline constexpr double SkyMaxLightDiskLuminance = 64000.0;
inline constexpr double SkyMaxOutputLuminance = 64512.0 * 0.5;
// 지면 transmittance의 관측 높이(km)와 표본 수(UE GetTransmittanceAtGroundLevel)다.
inline constexpr double SkyGroundTransmittanceHeightKm = 0.5;
inline constexpr double SkyGroundTransmittanceSampleCount = 15.0;
// AP 근거리 fade 폭의 역수(1/km — UE NearFadeOutRangeInvDepthKm, 1 cm)다.
inline constexpr double SkyAerialPerspectiveNearFadeInvKm = 1.0 / 0.00001;
// 먼 하늘빛 LUT(28.8절 RS5g — UE RenderDistantSkyLightLutCS): 관측 높이(km — UE
// r.SkyAtmosphere.DistantSkyLightLUT.Altitude 6), ray 표본 수(UE SampleCountIni 10), 표본 방향 한
// 변(group 8×8)·수, 방향 seed(UE FUniformSphereSamplesBuffer FRandomStream 0xDE4DC0DE)다.
inline constexpr double SkyDistantLightSampleAltitudeKm = 6.0;
inline constexpr double SkyDistantLightSampleCount = 10.0;
inline constexpr uint32 SkyDistantLightGroupSide = 8;
inline constexpr uint32 SkyDistantLightDirectionCount =
    SkyDistantLightGroupSide * SkyDistantLightGroupSide;
inline constexpr uint32 SkyDistantLightSeed = 0xDE4DC0DEu;

// 대기 광원 조도 상수 w의 "광원 있음" 값이다(28.9절 RS5g2 — 셰이더가 w > 0이면 광원 1을 적분한다).
inline constexpr double SkyAtmosphereLightPresent = 1.0;

// 대기 광원 하나의 셰이더 값이다(28.5절 — UE View.AtmosphereLight*).
struct SkyAtmosphereLight {
    bool present = false;
    // 광원 쪽 단위 벡터(world)다.
    Vec3d direction{0.0, 0.0, 1.0};
    // 우주 조도(광원 색 — transmittance 전)다.
    Vec3d illuminance;
    // 원반 cos 반각과 원반 휘도(UE GetLightDiskLuminance)다.
    double cosHalfApex = 1.0;
    Vec3d diskLuminance;
};

// view 하나의 대기 값이다(UE FAtmosphereSetup::ComputeViewData — SkyAtmosphereCommonData.cpp:271).
struct SkyAtmosphereViewData {
    // 하늘 카메라(지면 + 5 m 아래면 올린 카메라)와 행성 중심의 translated 위치(cm)다.
    Vec3d skyCameraTranslated;
    Vec3d planetCenterTranslated;
    // 행성 중심 → 하늘 카메라 거리(cm)다.
    double viewHeightCm = 0.0;
    // sky view LUT 기준 축(행 — Forward, Left, Up): local = (dot(f, d), dot(l, d), dot(u, d))다.
    Vec3d referential[3];
    // AP 시작 깊이(km — UE GetValidAerialPerspectiveStartDepthInCm × 1e-5)다.
    double aerialPerspectiveStartDepthKm = 0.0;
    // 직교 view 값이다(53.6절 — SetSkyAtmosphereOrthographicView가 채운다): 광선 방향(world 단위),
    // 하늘 카메라에서 근평면까지 그 방향 거리(km), clip → translated world 행렬이다.
    bool orthographic = false;
    Vec3d orthographicDirection;
    double orthographicNearOffsetKm = 0.0;
    Mat4d orthographicClipToTranslatedWorld;
};

// 대기 trace 표본 수다(UE FSkyAtmosphereInternalCommonParameters 몫 — trace 배율 반영).
struct SkySampleCounts {
    double sampleCountMax = SkyBaseSampleCount;
    double viewSampleCountMax = SkyBaseSampleCount;
    double aerialPerspectiveSamplesPerSlice = SkyAerialPerspectiveBaseSamplesPerSlice;
};

// 매질 한 점이다(UE MediumSampleRGB 가운데 쓰는 칸).
struct SkyMediumSample {
    Vec3d scattering;
    Vec3d extinction;
    Vec3d scatteringMie;
    Vec3d scatteringRay;
    // 소멸의 Mie·Rayleigh·오존 몫이다(합 = extinction — UE
    // ExtinctionMie·ExtinctionRay·ExtinctionOzo, 44.5f절 VC6a2 Mie·Rayleigh 분리 투과율이 쓴다).
    Vec3d extinctionMie;
    Vec3d extinctionRay;
    Vec3d extinctionOzone;
};

// CPU LUT 넷이다(RGBA float, 행 우선 — AP는 (z × 높이 + y) × 너비 + x). GPU 읽기 결과와 같은
// 배치다.
struct SkyAtmosphereLuts {
    explicit SkyAtmosphereLuts(Allocator& allocator) noexcept
        : transmittance(allocator), multiScattering(allocator), skyView(allocator),
          aerialPerspective(allocator) {
    }

    Array<float> transmittance;
    Array<float> multiScattering;
    Array<float> skyView;
    Array<float> aerialPerspective;
};

// 먼 하늘빛 LUT 표본 방향이다(28.8절 RS5g — UE FUniformSphereSamplesBuffer::Init: i 바깥·j 안
// 차례마다 분수 둘 u0 = (i + f)/8, u1 = (j + f)/8, a = 1 − 2u0, φ = 2πu1, (√(1 − a²)cosφ,
// √(1 − a²)sinφ, a)를 칸 j·8 + i에 둔다). index는 칸 번호(0..63 — 셰이더 스레드 y·8 + x)다.
// 범위 밖이면 +Z다.
ROCKS_RENDERER_API Vec3d ComputeSkyDistantLightDirection(uint32 index) noexcept;

// 구름 그림자 표본 콜백이다(44.5d절 VC4b5 — 셰이더 SkyLightShadow): 대기 광원 번호(0·1)와 적분
// 표본의 translated 위치(cm — view의 행성 translated 중심 + world 행성 위치(km) × 1e5, sky view
// LUT 표본은 기준 축 local을 world로 돌린 뒤)를 받아 그 광원의 행성 그림자 항(transmittance × 위상
// × 산란 — 다중 산란 항은 아니다)에 곱할 값을 돌려준다. 보통 saturate(lerp(1, T, 대기 강도))이고
// T는 Renderer/VolumetricCloudShadow.h SampleVolumetricCloudShadow다. context는
// SkyCloudShadowSampler::context다.
using SkyCloudShadowFunction = double (*)(uint32 light, const Vec3d& translatedCm,
                                          const void* context);

// 구름 sky AO 표본 콜백이다(44.5e절 VC5b — 셰이더 SkyCloudSkyAo): 적분 표본의 translated 위치(cm —
// SkyCloudShadowFunction과 같은 변환)를 받아 대기 광원 0의 다중 산란 항에 곱할 값을 돌려준다(세기
// lerp 없음 — 맵 값에 세기가 있다, 광원 1에는 곱하지 않는다). 보통 Renderer/VolumetricCloudShadow.h
// SampleVolumetricCloudShadow(sky AO 맵)다. context는 SkyCloudShadowSampler::context다.
using SkyCloudSkyAoFunction = double (*)(const Vec3d& translatedCm, const void* context);

// 구름 그림자·sky AO 표본 함수와 문맥이다(함수가 null이면 그 항에 곱하지 않는다 — 없음과 byte
// 같다).
struct SkyCloudShadowSampler {
    SkyCloudShadowFunction function = nullptr;
    const void* context = nullptr;
    SkyCloudSkyAoFunction skyAo = nullptr;
};

// 하늘 pass 한 픽셀의 결과다: 섞기는 dst = luminance + dst × transmittance다(UE 블렌드
// One·SrcAlpha).
struct SkyAtmospherePixel {
    Vec3d luminance;
    double transmittance = 1.0;
};

// 장면 대기 광원을 고른다(번호마다 색 휘도가 가장 큰 directional — 같으면 광원 표의 행이 작은 것,
// UE FScene::AddLightSceneInfo 4713행). lights는 장면 광원 기술 목록(행 순)이다.
ROCKS_RENDERER_API void
SelectSkyAtmosphereLights(Span<const RenderLightDesc* const> lights,
                          const RenderLightDesc* (&out)[RenderAtmosphereLightCount]) noexcept;

// 대기 광원의 셰이더 값이다(light가 null이면 없음). 원반 cos 반각 = √(1 − sourceRadius²), 원반 휘도
// = 원반 색 배율 × 색 / (2π(1 − cos 반각)).
ROCKS_RENDERER_API SkyAtmosphereLight MakeSkyAtmosphereLight(const RenderLightDesc* light) noexcept;

// 광원 쪽 방향(world 단위 벡터)의 지면 transmittance다(UE GetTransmittanceAtGroundLevel — 지면 +
// 0.5 km, 고도각 ≥ 최소 고도각, 15 표본).
ROCKS_RENDERER_API Vec3d ComputeSkyTransmittanceAtGround(const RenderSkyAtmosphereDesc& atmosphere,
                                                         const Vec3d& lightDirection) noexcept;

// 행성 중심 기준 위치(km)에서 방향(단위 벡터) 쪽 대기 투과율이다(44.5f절 VC6f — UE
// GetAtmosphereTransmittance: 행성 구와 만나면 0, 아니면 투과율 LUT(BuildSkyTransmittanceLut 결과)
// bilinear 해독 값). 셰이더 VolumetricCloudAtmosphereTransmittance와 같다.
//
// 예: 구름 CPU 참조의 표본마다 해 쪽 투과율.
ROCKS_RENDERER_API Vec3d ComputeSkyAtmosphereTransmittance(
    const RenderSkyAtmosphereDesc& atmosphere, Span<const float> transmittanceLut,
    const Vec3d& planetPositionKm, const Vec3d& direction) noexcept;

// 표본 수를 trace 배율로 정한다.
ROCKS_RENDERER_API SkySampleCounts
ResolveSkySampleCounts(const RenderSkyAtmosphereDesc& atmosphere) noexcept;

// view 값이다. cameraLocation은 world 카메라 위치(cm — translated 원점), viewForward는 world 단위
// 앞 방향, nearClipCm은 근평면 거리다.
ROCKS_RENDERER_API SkyAtmosphereViewData
ComputeSkyAtmosphereViewData(const RenderSkyAtmosphereDesc& atmosphere, const Vec3d& cameraLocation,
                             const Vec3d& viewForward, double nearClipCm) noexcept;

// view 값을 직교 view로 바꾼다(53.6절). 광선은 화소마다 근평면의 점에서 시작하고 방향은 모두 같다.
// clipToTranslatedWorld는 view 행렬이다. 직교 view는 ComputeSkyAtmosphereViewData의 nearClipCm에
// 0을 준다(거리를 근평면부터 재므로 근평면 거리를 더하지 않는다).
//
// 예:
//   SkyAtmosphereViewData view = ComputeSkyAtmosphereViewData(atmosphere, camera, forward, 0.0);
//   SetSkyAtmosphereOrthographicView(clipToTranslatedWorld, view);
ROCKS_RENDERER_API void SetSkyAtmosphereOrthographicView(const Mat4d& clipToTranslatedWorld,
                                                         SkyAtmosphereViewData& view) noexcept;
// 화면 점(NDC x, y)의 하늘 광선 시작 위치(행성 중심 기준 km)다. 원근 view는 하늘 카메라, 직교
// view는 근평면 위의 점이다(지면 + 5 m보다 낮으면 그 높이로 올린다). 셰이더 SkyPixelRayStart와
// 같다.
ROCKS_RENDERER_API Vec3d SkyAtmosphereRayStartKm(const RenderSkyAtmosphereDesc& atmosphere,
                                                 const SkyAtmosphereViewData& view, double ndcX,
                                                 double ndcY) noexcept;

// 행성 중심 기준 위치(km)의 매질이다(UE SampleAtmosphereMediumRGB).
ROCKS_RENDERER_API SkyMediumSample SampleSkyAtmosphereMedium(
    const RenderSkyAtmosphereDesc& atmosphere, const Vec3d& planetPositionKm) noexcept;

// sky view LUT 매개화다(UE UvToSkyViewLutParams·SkyViewLutParamsToUv — 서브 텍셀 범위 포함, 근사
// acos·atan2 대신 정확한 함수). 방향은 기준 축 local(Z 위)이고 높이는 행성 중심 기준 km다.
ROCKS_RENDERER_API Vec3d ComputeSkyViewLutDirection(double u, double v, double viewHeightKm,
                                                    double bottomRadiusKm) noexcept;
ROCKS_RENDERER_API Vec2d ComputeSkyViewLutUv(const Vec3d& localDirection, double viewHeightKm,
                                             double bottomRadiusKm) noexcept;

// view 하나의 SkyAtmosphere 상수다(28.5절 RS5d2 — RendererShaders SkyAtmosphereConstants 배치).
// lights는 대기 광원 둘이다(없는 광원은 방향 +Z, cos 반각 1, 조도·원반 0).
ROCKS_RENDERER_API SkyAtmosphereConstants ComputeSkyAtmosphereConstants(
    const RenderSkyAtmosphereDesc& atmosphere, const SkyAtmosphereViewData& view,
    const SkyAtmosphereLight (&lights)[RenderAtmosphereLightCount]) noexcept;

// view 앞 방향(world 단위 벡터 — view 공간 +Z)이다.
ROCKS_RENDERER_API Vec3d SkyAtmosphereViewForward(const Mat4d& viewToTranslatedWorld) noexcept;

// LUT를 만든다(out을 채운다). 오류: 할당 실패.
ROCKS_RENDERER_API Result<void> BuildSkyTransmittanceLut(const RenderSkyAtmosphereDesc& atmosphere,
                                                         Array<float>& out) noexcept;
ROCKS_RENDERER_API Result<void>
BuildSkyMultiScatteringLut(const RenderSkyAtmosphereDesc& atmosphere,
                           Span<const float> transmittance, Array<float>& out) noexcept;
// sky view LUT다(luts의 transmittance·multiScattering을 읽는다). lights는 대기 광원 둘이다(광원 1은
// 있을 때만 산란한다 — 28.9절 RS5g2, 이 함수들 모두 같다). cloudShadow는 선택 구름 그림자 표본이다
// (44.5d절 VC4b5 — null이면 곱하지 않는다, 이 함수들 모두 같다).
ROCKS_RENDERER_API Result<void>
BuildSkyViewLut(const RenderSkyAtmosphereDesc& atmosphere, const SkyAtmosphereViewData& view,
                const SkyAtmosphereLight (&lights)[RenderAtmosphereLightCount],
                const SkyAtmosphereLuts& luts, Array<float>& out,
                const SkyCloudShadowSampler* cloudShadow = nullptr) noexcept;
// sky view LUT(BuildSkyViewLut의 결과)에서 direction(world 단위 벡터) 쪽 하늘의 휘도를 읽는다. 태양
// 원반은 없고 skyLuminanceFactor를 곱한 값이다. 하늘 카메라가 대기 밖이면 LUT의 뜻이 없다(하늘
// pass는 그때 행진한다 — EvaluateSkyAtmospherePixel).
ROCKS_RENDERER_API Vec3d SampleSkyViewLut(const RenderSkyAtmosphereDesc& atmosphere,
                                          const SkyAtmosphereViewData& view,
                                          Span<const float> skyView,
                                          const Vec3d& direction) noexcept;
// 카메라 AP 볼륨이다. clipToTranslatedWorld는 view 행렬(화면 방향)이다.
// mieOnly·rayOnly를 주면 Mie만·Rayleigh만 볼륨도 같은 배치로 쓴다(44.5f절 VC6a2 — UE
// SEPARATE_MIE_RAYLEIGH_SCATTERING: 휘도는 산란·다중 산란을 Mie·Rayleigh로 나눈 source를 전체
// throughput·소멸로 적분해 합이 합친 휘도이고, 투과율은 각자 소멸 + 오존(양쪽에 다 든다)의 회색
// 평균이다).
ROCKS_RENDERER_API Result<void> BuildSkyAerialPerspectiveVolume(
    const RenderSkyAtmosphereDesc& atmosphere, const SkyAtmosphereViewData& view,
    const SkyAtmosphereLight (&lights)[RenderAtmosphereLightCount],
    const Mat4d& clipToTranslatedWorld, const SkyAtmosphereLuts& luts, Array<float>& out,
    const SkyCloudShadowSampler* cloudShadow = nullptr, Array<float>* mieOnly = nullptr,
    Array<float>* rayOnly = nullptr) noexcept;
// 360 방식 AP 볼륨이다(44.5f절 VC6d2 — 실시간 sky light capture 구름, UE
// RealTimeReflection360Mode): 셀 방향이 위도·경도(SkyAerialPerspective360Direction)이고 나머지는
// 카메라 AP 볼륨과 같다(크기· 형식·slice, Mie·Rayleigh 분리 없음). view는 capture 위치의 view
// 값이다. 오류: 할당 실패.
ROCKS_RENDERER_API Result<void> BuildSkyAerialPerspectiveVolume360(
    const RenderSkyAtmosphereDesc& atmosphere, const SkyAtmosphereViewData& view,
    const SkyAtmosphereLight (&lights)[RenderAtmosphereLightCount], const SkyAtmosphereLuts& luts,
    Array<float>& out, const SkyCloudShadowSampler* cloudShadow = nullptr) noexcept;

// 360 AP 볼륨 셀 uv(텍셀 중심 (i + 0.5) ÷ 크기)의 world 단위 방향이다(UE
// SkyAtmosphere.usf:1559–1571 — 셀 0과 끝 셀이 θ 0·2π, sin φ −1·1). 셰이더
// SkyAerialPerspective360Direction과 같은 식이다.
ROCKS_RENDERER_API Vec3d SkyAerialPerspective360Direction(double u, double v) noexcept;
// world 단위 방향의 360 AP 볼륨 uv다(UE SkyAtmosphereCommon.ush:84–99 — 위 사상의 역에
// FromUnitToSubUvs, 셀 방향은 그 셀 안으로 돌아온다). 셰이더 SkyAerialPerspective360Uv와 같다.
ROCKS_RENDERER_API Vec2d SkyAerialPerspective360Uv(const Vec3d& direction) noexcept;

// 먼 하늘빛 LUT 값(1×1의 rgb — 노출 전)이다(28.8절 RS5g): (0, 0, 바닥 + 6 km)에서 방향 64개의
// 단일 산란 휘도(균일 위상, 지면 끔, 표본 10, 다중 산란 LUT 포함 — UE
// MULTISCATTERING_APPROX_SAMPLING_ENABLED 1) × skyLuminanceFactor의 평균이다. 광원 조도는 우주
// 조도 × skyAndAerialPerspectiveLuminanceFactor다(광원이 없으면 0). luts의 transmittance·
// multiScattering을 읽는다(GPU LUT readback이면 GPU와 같은 입력이다).
ROCKS_RENDERER_API Vec3d
ComputeSkyDistantLight(const RenderSkyAtmosphereDesc& atmosphere,
                       const SkyAtmosphereLight (&lights)[RenderAtmosphereLightCount],
                       const SkyAtmosphereLuts& luts) noexcept;

// LUT bilinear·trilinear 표본이다(clamp, 텍셀 중심 (i + 0.5)/크기 — 셰이더 Load 넷·여덟과 같은 식).
ROCKS_RENDERER_API Vec4d SampleSkyLut2D(Span<const float> lut, uint32 width, uint32 height,
                                        double u, double v) noexcept;
ROCKS_RENDERER_API Vec4d SampleSkyLut3D(Span<const float> lut, uint32 width, uint32 height,
                                        uint32 depth, double u, double v, double w) noexcept;

// view 위치에서 world 단위 방향 direction으로 대기를 직접 ray march한다(44.5d절 VC4b5b — 대기 밖
// 하늘 픽셀과 sky light capture CS 공용: 대기 꼭대기로 옮긴 뒤 가변 표본 수, 원반 없음). 결과는
// 휘도 × skyLuminanceFactor(노출·출력 상한 전)와 회색 transmittance이고, 광선이 대기를 지나지
// 않으면 휘도 0·transmittance 1이다. cloudShadow는 선택 구름 그림자 표본이다(null이면 곱하지
// 않는다). options는 시작·끝 거리·거리 배율·휘도 배율 곱함이다(44.5f절 VC6h1 — 기본은 하늘 픽셀).
// 예(capture texel): min(EvaluateSkyAtmosphereRayMarch(…).luminance × 노출, half 최대).
// 예(구름 위 AP — 앞 깊이 tKm): options = {view.aerialPerspectiveStartDepthKm, tKm,
//    atmosphere.aerialPerspectiveViewDistanceScale, false}.
ROCKS_RENDERER_API SkyAtmospherePixel EvaluateSkyAtmosphereRayMarch(
    const RenderSkyAtmosphereDesc& atmosphere, const SkyAtmosphereViewData& view,
    const SkyAtmosphereLight (&lights)[RenderAtmosphereLightCount], const SkyAtmosphereLuts& luts,
    const Vec3d& direction, const SkyCloudShadowSampler* cloudShadow = nullptr,
    const SkyAtmosphereRayMarchOptions& options = {}) noexcept;

// 카메라에서 direction(world 단위 벡터)으로 distanceKm에 있는 표면을 덮는 공중 원근이다. 카메라 AP
// 볼륨과 같은 구간(시작 거리, 지평선 아래 보정, 대기 진입)을 격자 없이 적분한다. 결과는 휘도(노출과
// skyLuminanceFactor 전)와 회색 transmittance이고, 표면이 시작 거리 안이거나 구간이 대기를 지나지
// 않으면 휘도 0·transmittance 1이다. 굽기처럼 GPU 볼륨 없이 정확한 값이 필요한 곳이 쓴다.
// 예: const SkyAtmospherePixel air = EvaluateSkyAerialPerspective(sky, view, lights, luts,
// ray, 12.0);
//     const Vec3d seen = air.luminance + surface * air.transmittance;
ROCKS_RENDERER_API SkyAtmospherePixel EvaluateSkyAerialPerspective(
    const RenderSkyAtmosphereDesc& atmosphere, const SkyAtmosphereViewData& view,
    const SkyAtmosphereLight (&lights)[RenderAtmosphereLightCount], const SkyAtmosphereLuts& luts,
    const Vec3d& direction, double distanceKm,
    const SkyCloudShadowSampler* cloudShadow = nullptr) noexcept;

// 공중 원근의 한 성분(Mie나 Rayleigh)이 시작하는 거리(km)와 그 뒤로 짙어지는 fade의 역수(1/km)다.
struct SkyAerialComponentStart {
    double startKm = 0.0;
    double fadeInvKm = SkyAerialPerspectiveNearFadeInvKm;
};

// Mie와 Rayleigh가 따로 시작하는 공중 원근이다(셰이더의 분리 AP 볼륨 조회와 같은 식을 격자 없이
// 적분한다 — 볼륨 구름이 쓴다). 성분마다 깊이 t = max(0, distanceKm − max(view 시작, 성분 시작))을
// view 시작에서 t만큼 간 구간의 값으로 읽고 saturate(t × fade)를 곱한다. 휘도는 더하고 투과율은
// 곱한다. 나머지는 EvaluateSkyAerialPerspective와 같다.
// 예: EvaluateSkySeparatedAerialPerspective(sky, view, lights, luts, ray, 12.0,
//                                           {rayleighStartKm, rayleighFadeInvKm},
//                                           {mieStartKm, mieFadeInvKm});
ROCKS_RENDERER_API SkyAtmospherePixel EvaluateSkySeparatedAerialPerspective(
    const RenderSkyAtmosphereDesc& atmosphere, const SkyAtmosphereViewData& view,
    const SkyAtmosphereLight (&lights)[RenderAtmosphereLightCount], const SkyAtmosphereLuts& luts,
    const Vec3d& direction, double distanceKm, const SkyAerialComponentStart& rayleigh,
    const SkyAerialComponentStart& mie,
    const SkyCloudShadowSampler* cloudShadow = nullptr) noexcept;

// 카메라 AP 볼륨 조회다(UE GetAerialPerspectiveLuminanceTransmittance — 셰이더
// SkyAerialPerspectiveWithStart와 같은 식, 출력 상한 없음). volume은 AP 볼륨 texel(RGBA float —
// SkyAerialPerspectiveLutSize² × SkyAerialPerspectiveLutDepth), translatedPosition은 표본
// 위치(cm), ndc는 그 점의 (x, y)다. 직교 view의 거리는 근평면에서 광선 방향으로 잰 길이다(53.6절).
// startDepthKm은 깊이 slice를 재는 시작 거리(보통 view의
// aerialPerspectiveStartDepthKm), nearFadeInvKm은 근거리 fade(1/km — 보통
// SkyAerialPerspectiveNearFadeInvKm)다. 반환은 (휘도, 회색 transmittance)다(노출 전 배율 1).
// 예(구름 tAP 점 — 44.5f절 VC6a): SampleSkyAerialPerspective(view, ap, 방향 × tAP, x, y,
// view.aerialPerspectiveStartDepthKm, SkyAerialPerspectiveNearFadeInvKm).
ROCKS_RENDERER_API Vec4d SampleSkyAerialPerspective(const SkyAtmosphereViewData& view,
                                                    Span<const float> volume,
                                                    const Vec3d& translatedPosition, double ndcX,
                                                    double ndcY, double startDepthKm,
                                                    double nearFadeInvKm) noexcept;
// 360 방식 AP 볼륨 조회다(44.5f절 VC6d2 — 셰이더 SkyAerialPerspectiveSlices의 360 갈래): uv를 ndc
// 대신 view의 sky 카메라에서 translatedPosition으로 가는 방향의 SkyAerialPerspective360Uv로 구한다.
// 나머지(깊이 slice·근거리 fade)는 SampleSkyAerialPerspective와 같다.
ROCKS_RENDERER_API Vec4d SampleSkyAerialPerspective360(const SkyAtmosphereViewData& view,
                                                       Span<const float> volume,
                                                       const Vec3d& translatedPosition,
                                                       double startDepthKm,
                                                       double nearFadeInvKm) noexcept;

// 하늘 pass 한 픽셀이다. direction은 world 단위 시선 방향, deviceDepth가 0이면 하늘(원반·sky view
// LUT), 아니면 translatedPosition(cm)의 AP 볼륨 조회다. ndc는 그 픽셀의 (x, y)다. lights는 대기
// 광원 둘(원반)이다. cloudShadow는 대기 밖 카메라의 직접 ray march가 곱하는 선택 구름 그림자
// 표본이다(44.5d절 VC4b5 — LUT 경로는 LUT에 이미 들어 있다).
ROCKS_RENDERER_API SkyAtmospherePixel EvaluateSkyAtmospherePixel(
    const RenderSkyAtmosphereDesc& atmosphere, const SkyAtmosphereViewData& view,
    const SkyAtmosphereLight (&lights)[RenderAtmosphereLightCount], const SkyAtmosphereLuts& luts,
    const Vec3d& direction, double deviceDepth, const Vec3d& translatedPosition, double ndcX,
    double ndcY, const SkyCloudShadowSampler* cloudShadow = nullptr) noexcept;

} // namespace rocks::render

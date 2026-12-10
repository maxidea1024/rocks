#pragma once

#include <Core/Math/Color.h>
#include <MaterialSchema/SubsurfaceProfileSettings.h>

// Burley 정규화 확산 식과 subsurface profile 업그레이드다(Docs/Design/Renderer 32.6.1·32.6.5절).
// UE 5.8 SubsurfaceScattering::BurleyNormalized(EN/Classes/Engine/SubsurfaceScatteringMath.h),
// MapFallOffColor2SurfaceAlbedoAndDiffuseMeanFreePath(EN/Private/Rendering/BurleyNormalizedSSS.cpp:37)와
// 업그레이드 함수(EN/Private/Rendering/SubsurfaceProfile.cpp:93–154)를 옮긴다. 정밀도도 UE와 같다:
// UE가 FVector(double)를 거치는 곳(scaling factor 비율, MFP↔DMFP 나눗셈)과 double 상수 다항식은
// double로 계산해 float로 줄이고, 나머지는 float다. 렌더러 atlas(RS9b1b)와 가져오기가 함께 쓴다.
//
// 단위: 반지름·거리는 mm(UE와 같다 — profile 칸의 cm 값에 10을 곱해 넘긴다). 색 함수는 rgb만
// 계산하고 alpha는 1이다(profile 색의 alpha는 쓰지 않는다).
namespace rocks::material {

// UE Dmfp2MfpMagicNumber — BurleyNormalizedSSSCommon.ush와 맞춘 DMFP→MFP 배율이다.
inline constexpr float BurleyDiffuseToMeanFreePathScale = 0.6f;
// UE SUBSURFACE_KERNEL_SIZE — 옛 DMFP profile의 커널 크기(업그레이드 배율에 쓴다).
inline constexpr float SubsurfaceLegacyKernelSize = 3.0f;
// cm → mm 배율이다.
inline constexpr float SubsurfaceCentimetersToMillimeters = 10.0f;
// UE 기본 skin(행 0)이 옛 모양을 지키도록 곱하는 값이다(SubsurfaceProfile.cpp:161–168 —
// ExtinctionTransmissionMultiplierFix 이전 에셋과 같은 보정).
inline constexpr float DefaultSkinExtinctionScaleFactor = 3.1f;
inline constexpr float DefaultSkinDistanceScaleFactor = 10.0f;

// UE 5.8 이전 형식의 profile 값이다(UE FSubsurfaceProfileStruct 전체 — 옛 Separable 칸과 업그레이드
// 표지 포함). 기본값은 UE 생성자 기본값이다(SubsurfaceProfile.h:138–175). UE 에셋 가져오기가 읽은
// 값을 채워 UpgradeSubsurfaceProfile로 SubsurfaceProfileSettings를 얻는다. 저장하지 않는다.
struct SubsurfaceProfileLegacySettings {
    float scatterRadius = 1.2f;
    LinearColor subsurfaceColor{0.48f, 0.41f, 0.28f, 1.0f};
    LinearColor falloffColor{1.0f, 0.37f, 0.3f, 1.0f};
    LinearColor boundaryColorBleed{1.0f, 1.0f, 1.0f, 1.0f};
    float extinctionScale = 1.0f;
    float scatteringDistribution = 0.93f;
    float normalScale = 0.08f;
    float ior = 1.55f;
    float roughness0 = 0.75f;
    float roughness1 = 1.30f;
    float lobeMix = 0.85f;
    // UE bEnableBurley — 거짓이면 Separable 칸(falloffColor·scatterRadius·subsurfaceColor)이
    // 원본이다.
    bool burleyEnabled = false;
    LinearColor surfaceAlbedo{0.91058f, 0.338275f, 0.2718f, 1.0f};
    LinearColor meanFreePathColor{1.0f, 0.1983f / 2.229f, 0.1607f / 2.229f, 1.0f};
    float meanFreePathDistance = 1.2f * 2.229f;
    float worldUnitScale = 0.1f;
    LinearColor transmissionTintColor{1.0f, 1.0f, 1.0f, 1.0f};
    LinearColor tint{1.0f, 1.0f, 1.0f, 1.0f};
    SubsurfaceImplementation implementation = SubsurfaceImplementation::Burley;
    // UE bEnableMeanFreePath — 거짓이면 meanFreePathColor·Distance가 확산 평균 자유 경로(DMFP)다.
    bool meanFreePathEnabled = false;
    float distanceScale = 1.0f;
};

// Separable falloff 색 한 채널을 Burley 표면 albedo와 DMFP로 바꾼 값이다.
struct SubsurfaceFalloffMapping {
    float surfaceAlbedo = 0.0f;
    float diffuseMeanFreePath = 0.0f;
};

// 반지름 radiusMm에서의 확산 profile R(r)·r이다(UE BurleyNormalized::DiffusionProfile). albedo는
// 표면 albedo, scaling은 scaling factor, dmfpMm은 DMFP(mm)다. dmfpMm <= 0이면 0이다.
ROCKS_MATERIALSCHEMA_API float BurleyDiffusionProfile(float radiusMm, float albedo, float scaling,
                                                      float dmfpMm) noexcept;
// radiusMm부터 무한까지 적분한 투과 profile이다(UE BurleyNormalized::TransmissionProfile).
ROCKS_MATERIALSCHEMA_API float BurleyTransmissionProfile(float radiusMm, float albedo,
                                                         float scaling, float dmfpMm) noexcept;
// 빛이 표면에 수직으로 들어가는 경우의 scaling factor다(UE GetPerpendicularScalingFactor).
ROCKS_MATERIALSCHEMA_API float BurleyPerpendicularScalingFactor(float surfaceAlbedo) noexcept;
// 표면에서 이상 확산 투과하는 경우의 scaling factor다(UE GetDiffuseSurfaceScalingFactor).
ROCKS_MATERIALSCHEMA_API float BurleyDiffuseSurfaceScalingFactor(float surfaceAlbedo) noexcept;
// 표면 DMFP 분광의 scaling factor다(UE GetSearchLightDiffuseScalingFactor — atlas 커널이 쓴다).
ROCKS_MATERIALSCHEMA_API float BurleySearchLightScalingFactor(float surfaceAlbedo) noexcept;
// DMFP를 평균 자유 경로(MFP)로 바꾼다(UE GetMeanFreePathFromDiffuseMeanFreePath, 배율 0.6).
ROCKS_MATERIALSCHEMA_API LinearColor BurleyMeanFreePathFromDiffuse(
    const LinearColor& surfaceAlbedo, const LinearColor& diffuseMeanFreePath) noexcept;
// MFP를 DMFP로 바꾼다(UE GetDiffuseMeanFreePathFromMeanFreePath, 배율 0.6).
ROCKS_MATERIALSCHEMA_API LinearColor BurleyDiffuseFromMeanFreePath(
    const LinearColor& surfaceAlbedo, const LinearColor& meanFreePath) noexcept;
// Separable falloff 색 한 채널을 바꾼다(UE MapFallOffColor2SurfaceAlbedoAndDiffuseMeanFreePath —
// 4차 근사).
ROCKS_MATERIALSCHEMA_API SubsurfaceFalloffMapping
MapSubsurfaceFalloffColor(float falloffColor) noexcept;

// Separable 값을 Burley 값으로 바꾼다(UE UpgradeSeparableToBurley). burleyEnabled를 참으로 둔다.
// 이미 참이어도 바꾼다(UE처럼 부르는 쪽이 표지를 본다).
ROCKS_MATERIALSCHEMA_API void
UpgradeSeparableToBurley(SubsurfaceProfileLegacySettings& settings) noexcept;
// DMFP 값을 MFP 값으로 바꾸고 worldUnitScale을 맞춘다(UE UpgradeDiffuseMeanFreePathToMeanFreePath).
// meanFreePathEnabled를 참으로 둔다.
ROCKS_MATERIALSCHEMA_API void
UpgradeDiffuseMeanFreePathToMeanFreePath(SubsurfaceProfileLegacySettings& settings) noexcept;
// 표지가 거짓인 업그레이드를 차례로 적용하고 저장 형식 값으로 옮긴다(UE
// UpgradeSubsurfaceProfileParameters).
ROCKS_MATERIALSCHEMA_API SubsurfaceProfileSettings
UpgradeSubsurfaceProfile(const SubsurfaceProfileLegacySettings& legacy) noexcept;
// 렌더러 profile 표 행 0(머티리얼에 profile이 없을 때)의 값이다(UE FSubsurfaceProfileTexture 생성자
// — 생성자 기본값을 업그레이드하고 extinctionScale × 3.1, distanceScale × 10, transmissionTintColor
// × surfaceAlbedo).
ROCKS_MATERIALSCHEMA_API SubsurfaceProfileSettings DefaultSkinSubsurfaceProfile() noexcept;

} // namespace rocks::material

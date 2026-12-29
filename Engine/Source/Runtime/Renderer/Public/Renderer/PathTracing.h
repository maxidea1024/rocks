#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>
#include <RenderData/PostSettings.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/PathTracingSystemSettings.h>

// PathTracing 렌더 모드의 누적 상태와 리셋 규칙이다(Docs/Design/Renderer 35.2절 RS11b — UE
// FSceneViewState::PathTracingInvalidate(R/PathTracing.cpp:3960–3985), 대화형 리셋
// (R/SceneVisibility.cpp:5505–5535), FPathTracingConfig::IsDifferent(R/PathTracing.cpp:808–848)).
// 그림을 그리는 쪽은 PathTracingGpu.h다(Docs/Design/RayScene 10장).
//
// 사용 예(view마다 프레임 하나):
//   render::PathTracingFrame frame = ...;  // 장면 무효화 값·카메라·투영·사각형·설정
//   const uint32 sample = render::AdvancePathTracingAccumulation(accumulation, frame);
//   if (sample < frame.settings.samplesPerPixel) { /* 표본 sample을 누적한다 */ }
namespace rocks::render {

struct RenderView;

// 대화형 리셋의 카메라 문턱(UE IsLargeCameraMovement 0.18° — 수치 정밀도로 늘 리셋되지 않는 최소
// 각, 0.001 cm — 카메라 감속 꼬리를 무시)이다.
inline constexpr double PathTracingCameraRotationDegrees = 0.18;
inline constexpr double PathTracingCameraTranslation = 0.001;

// 카메라 광선을 쏘는 얇은 렌즈다(RayScene 11.3절 — UE CreatePathState). 길이는 cm다. 반지름이 0이면
// 한 점에서 쏜다.
struct PathTracingLens {
    // 가로와 세로 반지름이다.
    float radius[2] = {};
    float focusDistance = 0.0f;
    // Petzval의 변형이다(DepthOfFieldPetzvalModel의 같은 이름).
    float petzvalStrength = 0.0f;
    float petzvalFalloff = 1.0f;
    float petzvalBoxExtents[2] = {};
    float petzvalBoxRadius = 0.0f;

    bool operator==(const PathTracingLens&) const noexcept = default;
};

// 카메라에서 곧게 온 경로가 출력 알파에 남기는 구멍이다(RayScene 13.12절). 볼륨은 켜진 것만 빛을
// 내지 않고 가리기만 한다.
struct PathTracingHoldoutSettings {
    // 가린 비율을 모은다(view가 출력 알파를 전파한다).
    bool active = false;
    bool fog = false;
    bool atmosphere = false;
    bool heterogeneous = false;
    bool clouds = false;

    bool operator==(const PathTracingHoldoutSettings&) const noexcept = default;
};

// view 하나가 쓰는 설정이고, 바뀌면 누적을 다시 시작한다(UE FPathTracingConfig).
struct PathTracingSettings {
    uint32 samplesPerPixel = PostPathTracingSettings{}.samplesPerPixel;
    uint32 maxBounces = PostPathTracingSettings{}.maxBounces;
    float maxPathIntensity = PostPathTracingSettings{}.maxPathIntensity;
    bool emissiveMaterials = PostPathTracingSettings{}.emissiveMaterials;
    PostPathTracingParts parts;
    PathTracingLens lens;
    PathTracingHoldoutSettings holdout;
    // PathTracingSystemSettings의 같은 이름이다.
    float filterWidth = PathTracingSystemSettings{}.filterWidth;
    bool approximateCaustics = PathTracingSystemSettings{}.approximateCaustics;
    uint32 maxTransparentLayers =
        static_cast<uint32>(PathTracingSystemSettings{}.maxTransparentLayers);
    uint32 maxSubsurfaceBounces =
        static_cast<uint32>(PathTracingSystemSettings{}.maxSubsurfaceBounces);
    float subsurfaceGuidingRatio = PathTracingSystemSettings{}.subsurfaceGuidingRatio;
    bool energyConservation = PathTracingSystemSettings{}.energyConservation;
    float decalRoughnessCutoff = PathTracingSystemSettings{}.decalRoughnessCutoff;
    bool skyLightSampling = PathTracingSystemSettings{}.skyLightSampling;
    // 대기를 경로 안에서 적분한다(RayScene 13.1절).
    bool referenceAtmosphere = PostPathTracingSettings{}.referenceAtmosphere;
    bool atmosphereGround = PathTracingSystemSettings{}.atmosphereGround;
    bool analyticTransmittance = PathTracingSystemSettings{}.analyticTransmittance;
    uint32 maxVolumeSteps = static_cast<uint32>(PathTracingSystemSettings{}.maxVolumeSteps);
    float fogDensityClamp = PathTracingSystemSettings{}.fogDensityClamp;
    bool volumeLightSampling = PathTracingSystemSettings{}.volumeLightSampling;
    float heterogeneousVoxelSize = PathTracingSystemSettings{}.heterogeneousVoxelSize;
    bool referenceClouds = PathTracingSystemSettings{}.referenceClouds;
    uint32 cloudMapResolution = static_cast<uint32>(PathTracingSystemSettings{}.cloudMapResolution);
    uint32 cloudMapSamples = static_cast<uint32>(PathTracingSystemSettings{}.cloudMapSamples);
    // 구름 머티리얼의 다중 산란 옥타브를 쓴다(cloudMultipleScattering이 1이다).
    bool cloudOctaves = PathTracingSystemSettings{}.cloudMultipleScattering == 1;
    // cloudMultipleScattering이 2면 1이다.
    float cloudRoughnessCutoff = PathTracingSystemSettings{}.cloudRoughnessCutoff;
    // 적응 표본의 오차 문턱이다. 0이면 모든 픽셀을 고르게 쏜다(adaptiveSampling이 거짓이다).
    float adaptiveErrorThreshold = 0.0f;

    bool operator==(const PathTracingSettings&) const noexcept = default;
};

// view의 후처리 설정에 시스템 설정을 얹는다. 시스템의 값 가운데 음수인 것은 view의 것을 쓴다.
// 렌즈와 holdout은 비워 둔다(PathTracingLensOf, PathTracingHoldoutOf).
ROCKS_RENDERER_API PathTracingSettings PathTracingSettingsOf(
    const PostSettings& post, const PathTracingSystemSettings& system = {}) noexcept;

// 다 쌓은 그림의 잡음을 없애는가다(RayScene 11.5절). 바꿔도 누적은 이어진다.
ROCKS_RENDERER_API bool
PathTracingDenoiserEnabled(const PostSettings& post,
                           const PathTracingSystemSettings& system = {}) noexcept;

// 경로 추적 view의 렌즈다. ReferenceDepthOfFieldEnabled(PostDepthOfField.h)가 거짓이면 기본값이다.
ROCKS_RENDERER_API PathTracingLens PathTracingLensOf(const RenderView& view) noexcept;

// view 상수의 viewFlags(ViewFlagPropagateAlpha 등)에서 정한다. 이질 볼륨은 격자 하나에 섞이므로
// 하나라도 holdout이면 모두 holdout이다(UE와 같다).
ROCKS_RENDERER_API PathTracingHoldoutSettings
PathTracingHoldoutOf(uint32 viewFlags, bool heterogeneousVolumeHoldout) noexcept;

// 경로 추적 view를 나머지 pass가 볼 모양으로 바꾼다(RayScene 10.1절): 화면에서 어림하는 간접광,
// 반사, AO, anti-aliasing, motion blur, 표면 산란을 끄고 보기 모드를 Lit으로 한다. 렌즈에서 쏘는
// 피사계 심도와 참조 대기의 켬과 끔은 시스템 설정까지 본 값으로 정한다. renderMode와 크기, 경로는
// 그대로다.
ROCKS_RENDERER_API ViewDesc
PathTracingViewOf(const ViewDesc& view, const PathTracingSystemSettings& system = {}) noexcept;

// 한 프레임의 입력이다: 장면 무효화 값(Renderer::PathTracingInvalidation), 카메라
// 위치·회전(translated world → view — 이동 없는 회전 행렬), jitter 없는 투영, view 사각형, 설정,
// cut·강제 리셋.
struct PathTracingFrame {
    uint64 sceneInvalidation = 0;
    Vec3d cameraLocation;
    Mat4d translatedWorldToView = Mat4d::Identity();
    Mat4d viewToClipNoJitter = Mat4d::Identity();
    IntVec2 viewRectMin;
    IntVec2 renderSize;
    PathTracingSettings settings;
    // 광선이 보는 것의 지문이다(RayScene 10.7절). 요청보다 늦게 준비되는 BLAS와 머티리얼이 들어오면
    // 바뀐다.
    uint64 contents = 0;
    bool cut = false;
    bool forceReset = false;
};

// view 하나의 누적 상태(표본 수와 마지막 프레임 입력)다. valid가 거짓이면 처음이다.
struct PathTracingAccumulation {
    bool valid = false;
    uint32 sampleIndex = 0;
    PathTracingFrame last;
};

// 누적을 버려야 하는가다: 처음, 장면 무효화 값이나 지문이 다름, 큰 카메라 이동(각 0.18° 또는
// 0.001 cm 넘음), 투영 다름, view 사각형 다름, 설정 다름, cut, 강제 리셋.
ROCKS_RENDERER_API bool PathTracingShouldReset(const PathTracingAccumulation& accumulation,
                                               const PathTracingFrame& frame) noexcept;

// 프레임 하나를 진행한다: 리셋이면 표본 수를 0으로 두고, 이번 프레임이 누적할 표본 번호를 돌려준 뒤
// 표본 수를 하나 올린다(표본 수 상한이면 상한을 돌려주고 더 올리지 않는다 — 누적 끝).
ROCKS_RENDERER_API uint32 AdvancePathTracingAccumulation(PathTracingAccumulation& accumulation,
                                                         const PathTracingFrame& frame) noexcept;

} // namespace rocks::render

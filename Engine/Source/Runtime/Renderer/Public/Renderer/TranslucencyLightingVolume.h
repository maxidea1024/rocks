#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <RendererShaders/RendererShaderParameters.h>

// 반투명 조명 볼륨의 CPU 몫이다(Docs/Design/Renderer 52.5절 TLV1 — UE TranslucentLighting.cpp
// CalcTranslucencyLightingVolumeBounds·SceneRendering.cpp:1938–1955 view 상수·
// TranslucencyVolumeCommon.ush). 볼륨은 view를 따라가는 cascade 둘(inner 0·outer 1)의 Dim³ 3D
// 텍스처이고, 경계는 world(cm, double)·셰이더 상수는 translated world(world − 카메라 위치)다.
// 셰이더 몫은 /Engine/Private/Lighting/TranslucencyVolumeCommon.rsh이고 아래 표본 식은 그 CPU
// 참조다(시험).
//
// 사용 예(렌더 lane — view마다):
//   const TranslucencyLightingVolumeSettings settings =
//   TranslucencyLightingVolumeSettingsFromCVars(); TranslucencyLightingVolumeBounds bounds;
//   ComputeTranslucencyLightingVolumeBounds(view, settings, &history, bounds);
//   TranslucencyLightingVolumeConstants constants;
//   FillTranslucencyLightingVolumeConstants(view, bounds, settings, constants);
//   UpdateTranslucencyLightingVolumeHistory(bounds, history);   // 볼륨을 만든 프레임
namespace rocks::render {

struct RenderView;

// cascade 수(UE TVC_MAX — inner·outer)다.
inline constexpr uint32 TranslucencyLightingVolumeCascadeCount = 2;
// 설정 기본값·범위(UE r.TranslucencyLightingVolume.* — TranslucentLighting.cpp:76–268)다. Dim의
// UE clamp [4, 2048]은 CVar 범위가 거부한다.
inline constexpr int32 TranslucencyLightingVolumeDefaultDim = 64;
inline constexpr int32 TranslucencyLightingVolumeMinDim = 4;
inline constexpr int32 TranslucencyLightingVolumeMaxDim = 2048;
inline constexpr float TranslucencyLightingVolumeDefaultInnerDistance = 1500.0f;
inline constexpr float TranslucencyLightingVolumeDefaultOuterDistance = 5000.0f;
inline constexpr float TranslucencyLightingVolumeDefaultMinFov = 45.0f;
inline constexpr float TranslucencyLightingVolumeDefaultFovSnapFactor = 10.0f;
// 거리·반경 CVar 상한(cm — 범위 검사용, UE는 상한 없음)이다.
inline constexpr float TranslucencyLightingVolumeMaxDistance = 1.0e9f;
// 경계 구 중심의 먼 꼭짓점 가중 배율(UE FarVertexWeightScale)이다.
inline constexpr double TranslucencyLightingVolumeFarVertexWeightScale = 10.0;
// FOV 적응이 꺼졌을 때의 FOV(π/4)와 종횡비(UE 기본)다.
inline constexpr double TranslucencyLightingVolumeDefaultFieldOfView = 0.78539816339744830962;
// UE FMath::Fmod가 0을 돌려주는 나눗수 크기(|y| ≤ 1e-8)다.
inline constexpr double TranslucencyLightingVolumeFmodMinDivisor = 1.0e-8;
// cascade 경계 lerp 기울기(UE ComputeVolumeUVs TransitionScale)와 정규화 ambient 분모 하한(UE
// ReconstructSHCoefficients)이다.
inline constexpr double TranslucencyVolumeTransitionScale = 6.0;
inline constexpr double TranslucencyVolumeLuminanceEpsilon = 0.00001;
// UE SHCommon.ush 기저 상수(여섯 자리)다.
inline constexpr double TranslucencyVolumeSHBand0 = 0.282095;
inline constexpr double TranslucencyVolumeSHBand1 = 0.488603;

// 설정(render.translucency_lighting_volume.* — 렌더 lane에서 읽는다)이다.
struct TranslucencyLightingVolumeSettings {
    bool enabled = true;
    int32 dim = TranslucencyLightingVolumeDefaultDim;
    float innerDistance = TranslucencyLightingVolumeDefaultInnerDistance;
    float outerDistance = TranslucencyLightingVolumeDefaultOuterDistance;
    // 도 단위다.
    float minFov = TranslucencyLightingVolumeDefaultMinFov;
    float fovSnapFactor = TranslucencyLightingVolumeDefaultFovSnapFactor;
    bool adaptToPerspective = false;
    // 직전 history 경계를 그대로 쓴다(UE r.TranslucencyLightingVolume.Debug.FreezePosition).
    bool freezePosition = false;
    // 표본 위치 offset 반경(cm — 소비는 TLV6)이다.
    float positionOffsetRadius = 0.0f;
};

// cascade 하나의 world 경계(min·크기 — 축마다 같은 크기, cm)다.
struct TranslucencyLightingVolumeCascade {
    Vec3d min;
    Vec3d size;
};

struct TranslucencyLightingVolumeBounds {
    TranslucencyLightingVolumeCascade cascades[TranslucencyLightingVolumeCascadeCount];
};

// view state의 history 경계다(UE FTranslucencyLightingViewState HistoryVolumeMin·Size·VoxelSize).
// 처음은 0(UE view state와 같다 — 위치 고정 debug가 처음부터 켜져 있으면 원점 크기 0)이다.
struct TranslucencyLightingVolumeHistory {
    Vec3d min[TranslucencyLightingVolumeCascadeCount];
    Vec3d size[TranslucencyLightingVolumeCascadeCount];
    double voxelSize[TranslucencyLightingVolumeCascadeCount] = {};
};

// view의 cascade 경계를 만든다(UE CalcTranslucencyLightingVolumeBounds — double).
// freezePosition이고 history가 있으면 history 경계 그대로다(UE ViewState가 있을 때).
ROCKS_RENDERER_API void
ComputeTranslucencyLightingVolumeBounds(const RenderView& view,
                                        const TranslucencyLightingVolumeSettings& settings,
                                        const TranslucencyLightingVolumeHistory* history,
                                        TranslucencyLightingVolumeBounds& out) noexcept;

// cascade의 voxel 크기다(UE (max.x − min.x) ÷ Dim, float).
ROCKS_RENDERER_API float
TranslucencyLightingVolumeVoxelSize(const TranslucencyLightingVolumeCascade& cascade,
                                    int32 dim) noexcept;

// 상수 slot TranslucencyLightingVolume 값을 채운다(UE SceneRendering.cpp:1946–1954 — min =
// (translated min, 1 ÷ Dim), invSize = (1 ÷ 크기, voxel 크기), parameters = (위치 offset 반경, 0,
// 0, 0)). 크기 0 축의 1 ÷ 크기는 UE처럼 무한이다(경계가 한 점 — 거리 CVar 0).
ROCKS_RENDERER_API void
FillTranslucencyLightingVolumeConstants(const RenderView& view,
                                        const TranslucencyLightingVolumeBounds& bounds,
                                        const TranslucencyLightingVolumeSettings& settings,
                                        TranslucencyLightingVolumeConstants& out) noexcept;

// history를 이번 경계로 바꾼다(UE TranslucentLighting.cpp:2826–2841 — 볼륨을 갱신한 프레임).
ROCKS_RENDERER_API void
UpdateTranslucencyLightingVolumeHistory(const TranslucencyLightingVolumeBounds& bounds, int32 dim,
                                        TranslucencyLightingVolumeHistory& history) noexcept;

// --- 표본 식 CPU 참조(TranslucencyVolumeCommon.rsh와 같은 식 — double) ---

// 볼륨 공간 상수(slot 값과 같은 다섯 칸)에서 UV·lerp다(UE ComputeVolumeUVs). offset은 voxel
// 단위다.
struct TranslucencyVolumeUvs {
    Vec3d inner;
    Vec3d outer;
    double lerpFactor = 0.0;
};

ROCKS_RENDERER_API TranslucencyVolumeUvs
ComputeTranslucencyVolumeUvs(const TranslucencyLightingVolumeConstants& space,
                             const Vec3d& translatedPosition, const Vec3d& offset) noexcept;

// UE SHBasisFunction(두 band — 0.282095, −0.488603·y, 0.488603·z, −0.488603·x)다.
ROCKS_RENDERER_API Vec4d TranslucencyVolumeSHBasis(const Vec3d& direction) noexcept;

// UE GetVolumeLightingNonDirectional(확산색 1)다: (ambient.rgb × SH1 확산 전달, ambient.a).
ROCKS_RENDERER_API Vec4d TranslucencyVolumeLightingNonDirectional(const Vec4d& ambient) noexcept;

// UE GetVolumeLightingDirectional(확산색 1)다: 채널마다 (ambient, directional × 정규화 ambient
// 색)과 SH2 확산 전달(법선 × 방향 세기)의 내적을 0 아래로 자르고, a = ambient.a다. 정규화 ambient
// 색의 휘도는 Rec.709 가중이다(UE Luminance).
ROCKS_RENDERER_API Vec4d
TranslucencyVolumeLightingDirectional(const Vec4d& ambient, const Vec3d& directional,
                                      const Vec3d& normal, double directionalIntensity) noexcept;

} // namespace rocks::render

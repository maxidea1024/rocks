#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderBase/ComputeDispatch.h>
#include <Renderer/VolumetricCloudShadow.h>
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
//   UpdateTranslucencyLightingVolumeHistory(bounds, settings.dim, history);  // 볼륨을 만든 프레임
//   TranslucencyLightingVolumeInjection injection(allocator);                  // 광원 주입(TLV2)
//   BuildTranslucencyLightingVolumeInjection(bounds, settings, viewResult.translucencyLights,
//                                            lightGrid.forwardLightData.View(), injection);
namespace rocks::render {

class RenderLightTable;
struct RenderView;
struct ViewLightGrid;
struct ViewLights;

// cascade 수(UE TVC_MAX — inner·outer)다.
inline constexpr uint32 TranslucencyLightingVolumeCascadeCount = 2;
// 설정 기본값·범위(UE r.TranslucencyLightingVolume.* — TranslucentLighting.cpp:76–268)다. Dim의
// UE clamp [4, 2048]은 CVar 범위가 거부하고, 상한은 256이다(이름 있는 차이 — GLES 3.1
// GL_MAX_3D_TEXTURE_SIZE·Vulkan maxImageDimension3D가 보장하는 값, Rocks에 장치 3D 한계 질의가
// 없다).
inline constexpr int32 TranslucencyLightingVolumeDefaultDim = 64;
inline constexpr int32 TranslucencyLightingVolumeMinDim = 4;
inline constexpr int32 TranslucencyLightingVolumeMaxDim = 256;
// min FOV·FOV snap 상한(도 — 반각과 비교하므로 90° 이상이면 tan이 음수·무한이라 상자가 폭주한다,
// UE는 clamp 없음 — 이름 있는 차이)이다.
inline constexpr float TranslucencyLightingVolumeMaxFov = 89.0f;
inline constexpr float TranslucencyLightingVolumeDefaultInnerDistance = 1500.0f;
inline constexpr float TranslucencyLightingVolumeDefaultOuterDistance = 5000.0f;
inline constexpr float TranslucencyLightingVolumeDefaultMinFov = 45.0f;
inline constexpr float TranslucencyLightingVolumeDefaultFovSnapFactor = 10.0f;
// temporal history 가중 기본값(UE r.TranslucencyLightingVolume.Temporal.HistoryWeight — 52.10절
// TLV5a)이다. 범위는 [0, 1]이다.
inline constexpr float TranslucencyLightingVolumeDefaultHistoryWeight = 0.9f;
// voxel 구 시각화(52.12절 TLV7a)의 반지름 배율 기본값(UE
// r.TranslucencyLightingVolume.Visualize.RadiusScale)과 "두 cascade 모두"를 뜻하는 번호다(UE
// r.TranslucencyLightingVolume.VisualizeCascadeIndex 기본값).
inline constexpr float TranslucencyLightingVolumeDefaultVisualizeRadiusScale = 2.0f;
inline constexpr int32 TranslucencyLightingVolumeVisualizeAllCascades = -1;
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

// 설정(render.translucency_lighting_volume.* — 호스트가 게임 lane에서 읽어 RendererDesc로
// 넘긴다)이다.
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
    // 광원 주입(52.6절 TLV2): batch 가능한 지역 광원을 dispatch 하나로 묶는가(UE
    // r.TranslucencyLightingVolume.Batch)와 rect를 정확히 적분하는가(끄면 spot 근사 — UE
    // r.TranslucencyLightingVolume.AccurateRectLights)다.
    bool batch = true;
    bool accurateRectLights = true;
    // directional 단 항목이 CSM을 표본하는가(52.7절 TLV3a — UE
    // r.TranslucencyLightingVolume.InjectDirectionalLightCSM, 끄면 단 clip·masking만 남는다)다.
    bool injectDirectionalLightCsm = true;
    // 공간 blur(52.9절 TLV4a — UE r.TranslucencyLightingVolume.Blur)다.
    bool blur = true;
    // temporal 누적(52.10절 TLV5a — UE r.TranslucencyLightingVolume.Temporal·
    // Temporal.HistoryWeight)이다.
    bool temporal = false;
    float historyWeight = TranslucencyLightingVolumeDefaultHistoryWeight;
    // voxel 표지(52.11절 TLV5b2 — UE r.TranslucencyLightingVolume.MarkVoxels): 반투명 표면이 덮는
    // voxel을 표지 텍스처에 적는다(소비는 TLV5b3).
    bool markVoxels = false;
    // voxel 구 시각화(52.12절 TLV7a — UE r.TranslucencyLightingVolume.Visualize·
    // Visualize.RadiusScale·VisualizeCascadeIndex): voxel마다 볼륨 조명으로 칠한 구를 장면에
    // 그린다. 반지름은 배율 × (cascade + 1) cm다.
    bool visualize = false;
    float visualizeRadiusScale = TranslucencyLightingVolumeDefaultVisualizeRadiusScale;
    int32 visualizeCascadeIndex = TranslucencyLightingVolumeVisualizeAllCascades;
    // debug 출력(52.12절 TLV7b2 — UE r.TranslucencyLightingVolume.Debug): 볼륨 상자·크기·보이는
    // voxel 수·표지된 voxel을 셰이더 print로 그린다.
    bool debug = false;
};

// 설정을 CVar 범위(Dim [4, 256], 거리·반경 [0, 1e9], FOV [0, 89], history 가중 [0, 1], 시각화
// 반지름 배율 [0, 1e9]·cascade 번호 [−1, 1] — NaN은 하한)로 자른다. 바꾼
// 값이 있으면 참이다(RendererDesc 값은 CVar 범위를 거치지 않는다 — Renderer가 Warning을 남긴다,
// 52.6절 개정 562).
ROCKS_RENDERER_API bool
ClampTranslucencyLightingVolumeSettings(TranslucencyLightingVolumeSettings& settings) noexcept;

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

// history를 이번 경계로 바꾸는 프레임인가다(52.9절 TLV4a — UE FilterTranslucencyLightingVolume이
// Blur·Temporal 둘 다 꺼지면 먼저 돌아가 history를 갱신하지 않는다,
// TranslucentLighting.cpp:2473–2491). 볼륨이 있고 직접광을 그리는 view에서만 부른다(temporal은
// TLV5).
ROCKS_RENDERER_API bool TranslucencyLightingVolumeUpdatesHistory(
    const TranslucencyLightingVolumeSettings& settings) noexcept;

// temporal 누적의 공간이다(52.10절 TLV5a — UE SetReprojectionParameters): cascade마다 이번·직전
// translated min(직전 world min을 이번 view의 translated 원점으로 옮긴 값)과 voxel 크기, history
// 가중이다.
struct TranslucencyLightingVolumeTemporalSpace {
    Vec3d currentMin[TranslucencyLightingVolumeCascadeCount];
    double currentVoxelSize[TranslucencyLightingVolumeCascadeCount] = {};
    Vec3d previousMin[TranslucencyLightingVolumeCascadeCount];
    double previousVoxelSize[TranslucencyLightingVolumeCascadeCount] = {};
    double historyWeight = TranslucencyLightingVolumeDefaultHistoryWeight;
};

// 이번 경계(bounds)와 직전 history 경계(previous — 이번 갱신 전 값)로 temporal 공간을 채운다.
ROCKS_RENDERER_API void FillTranslucencyLightingVolumeTemporalSpace(
    const RenderView& view, const TranslucencyLightingVolumeBounds& bounds,
    const TranslucencyLightingVolumeHistory& previous, int32 dim, float historyWeight,
    TranslucencyLightingVolumeTemporalSpace& out) noexcept;

// voxel 하나의 history 읽기 자리다(CPU 참조 — TranslucencyLightingVolumeTemporal.rsf와 같은 식,
// double): historyCoord = int3((P − 직전 min) ÷ 직전 voxel 크기)(0 쪽 자르기)를 [0, Dim − 1]로 자른
// 좌표, blend = 가중 × alpha(범위 밖 0, cascade 1은 경계 fade를 곱한다)다. 결과 = lerp(이번,
// history[historyCoord], blend)다. 직전 voxel 크기가 0 이하·비유한이면 blend 0(좌표 0)이다.
struct TranslucencyVolumeTemporalTap {
    IntVec3 historyCoord;
    double blend = 0.0;
};

ROCKS_RENDERER_API TranslucencyVolumeTemporalTap
TranslucencyVolumeTemporalReproject(const TranslucencyLightingVolumeTemporalSpace& space,
                                    uint32 cascade, const IntVec3& coord, int32 dim) noexcept;

// outer 볼륨 가장자리 fade(UE GetBorderLerpFactorFromVolumeUVs — uv = (coord + 0.5) × invDim)다.
ROCKS_RENDERER_API double TranslucencyVolumeBorderLerpFactor(const IntVec3& coord,
                                                             double invDim) noexcept;

// history를 이번 경계로 바꾼다(UE TranslucentLighting.cpp:2826–2841 — 볼륨을 갱신한 프레임).
ROCKS_RENDERER_API void
UpdateTranslucencyLightingVolumeHistory(const TranslucencyLightingVolumeBounds& bounds, int32 dim,
                                        TranslucencyLightingVolumeHistory& history) noexcept;

// --- voxel 구 시각화(52.12절 TLV7a — TranslucencyLightingVolumeVisualize.rsf와 같은 식) ---

// 이 cascade를 그리는가다(번호 −1이면 둘 다).
ROCKS_RENDERER_API bool
TranslucencyVolumeVisualizesCascade(const TranslucencyLightingVolumeSettings& settings,
                                    uint32 cascade) noexcept;

// 구 반지름(cm — UE ProbeRadius = 배율 × (cascade + 1))이다.
ROCKS_RENDERER_API float
TranslucencyVolumeProbeRadius(const TranslucencyLightingVolumeSettings& settings,
                              uint32 cascade) noexcept;

// voxel coord의 구 중심(translated world cm)이다: cascade min + (coord + ½) × voxel 크기.
ROCKS_RENDERER_API Vec3d
TranslucencyVolumeProbeCenter(const TranslucencyLightingVolumeConstants& space, uint32 cascade,
                              const IntVec3& coord) noexcept;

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

// --- 광원 주입(52.6절 TLV2 — UE TranslucentLighting.cpp CalculateLightVolumeBounds·
// FTranslucentLightInjectionCollector, TranslucentLightInjectionShaders.usf) ---

// 항목 하나의 uint 수(광원 데이터 번호, min xyz, max xyz 미포함, 선택)와 root 상수 표지
// bit다(TranslucencyLightingVolumeInject.rsf와 같다). 선택의 아래 16 bit는 그림자 선택(0 = 그림자
// 없음, k + 1 = 광원의 그림자 view k — directional은 단 k, local은 0, 52.7절 TLV3a)이고 bit 16은
// batch 항목 표지(UE InjectBatchMainCS 식 — 광원 함수를 voxel 중심에서 fade와 함께 곱한다, 52.8절
// TLV3b)다. bit 17은 가상 그림자를 읽는 항목이다(Docs/Design/VirtualShadows 8.8절 — 광원마다 항목
// 하나, 그림자 선택은 0).
inline constexpr uint32 TranslucencyLightingVolumeInjectEntryUints = 8;
inline constexpr uint32 TranslucencyLightingVolumeInjectEntryShadowMask = 0xFFFFu;
inline constexpr uint32 TranslucencyLightingVolumeInjectEntryBatched = 1u << 16;
inline constexpr uint32 TranslucencyLightingVolumeInjectEntryVirtualShadow = 1u << 17;
inline constexpr uint32 TranslucencyLightingVolumeInjectFlagAccurateRect = 1;
inline constexpr uint32 TranslucencyLightingVolumeInjectFlagDirectionalCsm = 2;
// cube 그림자 수신 쪽 bias 배율(UE VolumeLightingCommonSampling.ush — 0.03 × 512 × 1 ÷ 해상도)과
// 단 far fade 길이 0의 대체(UE 0.0001)다.
inline constexpr double TranslucencyVolumeCubeShadowDepthBiasScale = 0.03 * 512.0;
inline constexpr double TranslucencyVolumeCascadeMinFarFadeRegion = 0.0001;
// 경계 voxel fade 기울기(UE GetBorderLerpFactorFromVolumeUVs TransitionScale)다.
inline constexpr double TranslucencyVolumeBorderTransitionScale = 10.0;
// rect를 spot으로 읽을 때의 값(UE RectAsSpotLight — 지수 8, cos(89.001°)·1 ÷ (cos 70° −
// cos 89.001°), float)이다.
inline constexpr double TranslucencyVolumeRectAsSpotFalloffExponent = 8.0;
inline constexpr float TranslucencyVolumeRectAsSpotCosOuterCone = 0.01743496f;
inline constexpr float TranslucencyVolumeRectAsSpotInvCosConeDifference = 3.080855f;

// view의 주입 후보 광원이다(광원 데이터 순서 — directional 다음 light grid에 남은 local,
// affectTranslucentLighting만). 경계 구는 UE GetBoundingSphere(world cm — directional은 쓰지
// 않는다)다.
struct TranslucencyLightingVolumeLight {
    uint32 lightIndex = 0;
    bool directional = false;
    bool rect = false;
    Vec3d center;
    double radius = 0.0;
};

// view의 주입 후보를 모은다(광원 데이터 순서 — directional 전부, light grid에 남은 local
// grid.localCount개 가운데 affectTranslucentLighting 광원). out을 비우고 채운다. 오류: 할당 실패.
ROCKS_RENDERER_API Result<void>
GatherTranslucencyLightingVolumeLights(const ViewLights& lights, const ViewLightGrid& grid,
                                       const RenderLightTable& table,
                                       Array<TranslucencyLightingVolumeLight>& out) noexcept;

// 광원의 cascade voxel 범위(min 포함·max 미포함)다(UE CalculateLightVolumeBounds — directional은
// [0, Dim)³). 유효하지 않으면(세 축 중 max ≤ min, voxel 크기 ≤ 0·유한 아님) 거짓이다.
ROCKS_RENDERER_API bool
TranslucencyLightingVolumeLightVoxelRange(const TranslucencyLightingVolumeCascade& cascade,
                                          int32 dim, const TranslucencyLightingVolumeLight& light,
                                          IntVec3& outMin, IntVec3& outMax) noexcept;

// 주입 dispatch 하나(cascade, 항목 범위)다. batch 묶음 하나 또는 따로 광원 하나다. batched는 batch
// 묶음이다(52.11절 TLV5b3 — 표지가 있으면 batch 묶음만 표지된 voxel 목록을 간접 dispatch로 돈다).
struct TranslucencyLightingVolumeInjectDispatch {
    uint32 cascade = 0;
    uint32 firstEntry = 0;
    uint32 entryCount = 0;
    bool batched = false;
};

struct TranslucencyLightingVolumeInjection {
    explicit TranslucencyLightingVolumeInjection(Allocator& allocator) noexcept
        : entries(allocator), dispatches(allocator) {
    }

    // 항목(TranslucencyLightingVolumeInjectEntryUints개씩)과 dispatch(cascade 0 먼저 — cascade마다
    // batch 묶음, 그 뒤 따로 광원)다.
    Array<uint32> entries;
    Array<TranslucencyLightingVolumeInjectDispatch> dispatches;
};

// 후보에서 cascade마다 항목·dispatch를 만든다(52.6절 — batch 가능: settings.batch ∧ local ∧ (rect
// 아님 ∨ 정확한 rect) ∧ 그림자 광원 아님 ∧ HV 그림자 기록 없음(광원 칸 10.y < 0 — 52.8절)).
// batch 항목은 선택에 TranslucencyLightingVolumeInjectEntryBatched를 켠다. lightData는 그 view의
// 광원 데이터(그림자 view 포함 — 배치 표지를 읽는다)다. 그림자 광원(배치된 그림자 view가 있는 광원
// — 52.7절)은 따로 광원이고 directional은 배치된 단마다, local은 하나의 항목이다. 가상 그림자를
// 읽는 광원(ForwardLightShadowRow의 y가 음수)도 따로 광원이고, directional이라도 항목은 하나다.
// out을 비우고 채운다. 오류: 할당 실패.
ROCKS_RENDERER_API Result<void>
BuildTranslucencyLightingVolumeInjection(const TranslucencyLightingVolumeBounds& bounds,
                                         const TranslucencyLightingVolumeSettings& settings,
                                         Span<const TranslucencyLightingVolumeLight> lights,
                                         Span<const shader::ShaderFloat4> lightData,
                                         TranslucencyLightingVolumeInjection& out) noexcept;

// 한 voxel에 dispatch 하나가 더하는 값이다(CPU 참조 — TranslucencyLightingVolumeInject.rsf와 같은
// 식, double). lightData는 광원 데이터 float4 배열(LightGrid.h 배치), space는 상수 slot 값이다.
struct TranslucencyVolumeInjectSample {
    Vec4d ambient;
    Vec4d directional;
};

// 주입 식의 나머지 입력이다: 정확한 rect·CSM 표지(root 표지), view 앞 방향(translated — 단
// clip 깊이), 그림자 atlas 깊이(atlasSize² float, 행 우선 — atlasSize가 0이거나 깊이가
// atlasSize²개보다 적으면 그림자 항목의 그림자 항은 1이다: 시험이 atlas 없이 위 한계를 낼 때 쓴다).
//
// 광원 함수·구름·HV 그림자(52.8절 TLV3b)는 atlas·맵 대신 표본 콜백을 부른다(null이면 그 표본은 1 —
// 시험용 규칙): 광원 함수는 atlas 표본²(fade 앞 — 광원 데이터 번호, 위치), 구름은 대기 광원
// 0·1 맵의 투과율, HV는 기록(광원 칸 10.y)의 투과율이다. 구름 상수는 대기 광원 0·1의 광원 데이터
// 번호(음수면 없음)와 표면 강도(셰이더 cloudShadowLights·cloudShadowSampling0/1.y), 카메라
// 위치(translated)는 광원 함수 fade 거리다.
struct TranslucencyVolumeInjectSamplers {
    const void* context = nullptr;
    double (*lightFunction)(const void* context, uint32 lightIndex,
                            const Vec3d& position) noexcept = nullptr;
    double (*cloudTransmittance)(const void* context, uint32 atmosphereLight,
                                 const Vec3d& position) noexcept = nullptr;
    double (*heterogeneousVolume)(const void* context, uint32 record,
                                  const Vec3d& position) noexcept = nullptr;
    // 볼륨 라이트맵에 구운 채널 0 directional의 가림이다(30.7.4절 RS7e5b — 볼륨이 없으면 null).
    double (*sunVisibility)(const void* context, const Vec3d& position) noexcept = nullptr;
    // 가상 그림자의 가시도(0–1)다. TranslucencyLightingVolumeInjectEntryVirtualShadow 항목에서만
    // 부른다(directional은 directionalCsm일 때만).
    double (*virtualShadow)(const void* context, uint32 lightIndex,
                            const Vec3d& position) noexcept = nullptr;
};

struct TranslucencyVolumeInjectOptions {
    bool accurateRect = true;
    bool directionalCsm = true;
    Vec3d viewForward = Vec3d(1.0, 0.0, 0.0);
    Span<const float> atlasDepths;
    uint32 atlasSize = 0;
    TranslucencyVolumeInjectSamplers samplers;
    int32 cloudShadowLights[VolumetricCloudShadowMaxLights] = {-1, -1};
    double cloudShadowStrength[VolumetricCloudShadowMaxLights] = {0.0, 0.0};
    Vec3d cameraPosition;
};

ROCKS_RENDERER_API TranslucencyVolumeInjectSample TranslucencyLightingVolumeInjectVoxel(
    Span<const shader::ShaderFloat4> lightData, Span<const uint32> entries,
    const TranslucencyLightingVolumeInjectDispatch& dispatch,
    const TranslucencyLightingVolumeConstants& space, const IntVec3& coord,
    const TranslucencyVolumeInjectOptions& options) noexcept;

// --- 공간 필터(52.9절 TLV4a — UE FilterTranslucentVolumeCS USE_SPATIAL_FILTER) ---

// 한 voxel의 필터 값이다(CPU 참조 — TranslucencyLightingVolumeFilter.rsf와 같은 식, double):
// UV (coord + 0.5) ÷ Dim에서 ±0.5 ÷ Dim 떨어진 여덟 자리의 trilinear(texel 중심 (i + 0.5) ÷ Dim,
// clamp) 표본 평균이다. values는 Dim³ 값(x 우선 — index = x + Dim × (y + Dim × z))이고 크기가 맞지
// 않거나 coord가 볼륨 밖이면 0이다.
ROCKS_RENDERER_API Vec4d TranslucencyVolumeSpatialFilterVoxel(Span<const Vec4d> values, int32 dim,
                                                              const IntVec3& coord) noexcept;

// --- voxel 표지(52.11절 TLV5b2 — UE LumenTranslucencyRadianceCache.cpp
// LumenTranslucencyReflectionsMarkUsedProbes·LumenTranslucencyRadianceCacheMarkShaders.usf) ---

// 표지 pass 축소 배율과 HZB 시험 켬이다. UE에서는 Lumen 반투명 반사 CVar
// r.Lumen.TranslucencyReflections.MarkDownsampleFactor(4)·HZBOcclusionTest(참)이고 Radia가 radiance
// cache 표지를 들일 때 그 CVar를 들인다(이름 있는 의존).
inline constexpr uint32 TranslucencyVolumeMarkDownsampleFactor = 4;
inline constexpr bool TranslucencyVolumeMarkHzbTest = true;
// 표지 값(UE 255 — 표지 텍스처는 R32Uint, UE PF_R8_UINT와 결과 같은 이름 있는 차이)과 trilinear
// 표지 모서리 수다.
inline constexpr uint32 TranslucencyVolumeMarkValue = 255;
inline constexpr uint32 TranslucencyVolumeMarkCorners = 8;

// 표지 pass의 축소 view 사각형이다(UE GetScaledRect(ViewRect, 1 ÷ 배율): min은 0 쪽 자르기, max는
// 0 쪽 자르기의 1 이상).
struct TranslucencyVolumeMarkRect {
    IntVec2 min;
    IntVec2 size;
};

ROCKS_RENDERER_API TranslucencyVolumeMarkRect TranslucencyVolumeMarkScaledRect(
    const IntVec2& viewRectMin, const IntVec2& renderSize, uint32 downsampleFactor) noexcept;

// 표지 HZB 시험 mip이다(UE max(⌊log₂ 배율⌋ − 1, 0)을 HZB mip 수 − 1로 자른다 — UE 표본기는 마지막
// mip으로 자른다).
ROCKS_RENDERER_API uint32 TranslucencyVolumeMarkHzbMip(uint32 downsampleFactor,
                                                       uint32 hzbMipCount) noexcept;

// 상수 slot TranslucencyVolumeMark 값을 채운다: HZB UV 배율 = renderSize ÷ (2 × HZB mip 0 크기)(UE
// ViewportUVToHZBBufferUV), 시험 mip 크기 = max(HZB 크기 ≫ mip, 1), (시험 켬, mip, Dim, 0)이다.
// hzbMipCount가 0이면(HZB 없음 — capture face view) 시험 끔·mip 0·크기 1이다.
ROCKS_RENDERER_API void
FillTranslucencyVolumeMarkConstants(const IntVec2& renderSize, const IntVec2& hzbSize,
                                    uint32 hzbMipCount, int32 dim,
                                    TranslucencyVolumeMarkConstants& out) noexcept;

// 표지 pass의 View 상수다(UE SetupViewRectUniformBufferParameters(축소 rect) — scene 값에서 render
// 크기·그 역수·view rect min을 축소 사각형으로, 표본 수를 1로 바꾼다. 버퍼 크기는 UE처럼 장면
// 그대로).
ROCKS_RENDERER_API void
MakeTranslucencyVolumeMarkViewConstants(const ViewConstants& scene,
                                        const TranslucencyVolumeMarkRect& rect,
                                        ViewConstants& out) noexcept;

// 위치 하나가 표지하는 voxel이다(cascade마다 볼륨 안 모서리 — 순서는 셰이더의 모서리 순서).
struct TranslucencyVolumeMarkVoxels {
    IntVec3 corners[TranslucencyLightingVolumeCascadeCount][TranslucencyVolumeMarkCorners];
    uint32 counts[TranslucencyLightingVolumeCascadeCount] = {};
};

// translated 위치 하나의 표지다(CPU 참조 — TranslucencyVolumeMark.rsf와 같은 식, double): UE
// ComputeVolumeUVs(offset 0)의 lerp 계수 > 0이면 inner, < 1이면 outer에 coord = UV ÷ (1 ÷ Dim),
// 바닥 = ⌊coord − 0.5⌋의 여덟 모서리 가운데 [0, Dim)³ 안이다.
ROCKS_RENDERER_API void
TranslucencyVolumeMarkPosition(const TranslucencyLightingVolumeConstants& space,
                               const Vec3d& translatedPosition, int32 dim,
                               TranslucencyVolumeMarkVoxels& out) noexcept;

// --- 표지 소비(52.11절 TLV5b3 — UE TranslucentLighting.cpp GatherMarkedVoxels·
// DilateMarkedVoxelsCS·InitIndirectArgsCS) ---

// 표지된 voxel 목록의 좌표 묶기 bit 폭(UE 10 — Dim 최대 1024)과 주입 indirect 그룹 스레드
// 수(주입 CS 4³)다.
inline constexpr uint32 TranslucencyVolumeMarkCoordBits = 10;
inline constexpr uint32 TranslucencyVolumeMarkIndirectThreads = 64;

// 좌표 묶기·풀기다(x | y << 10 | z << 20 — 각 축 [0, 1024)).
ROCKS_RENDERER_API uint32 TranslucencyVolumeMarkPackVoxel(const IntVec3& coord) noexcept;
ROCKS_RENDERER_API IntVec3 TranslucencyVolumeMarkUnpackVoxel(uint32 packed) noexcept;

// 목록 count개를 도는 간접 dispatch 그룹 수다(WrapGroupCount(GroupsFor(count, 64)) — Rocks 감기
// 규칙, 결정 SLD26).
ROCKS_RENDERER_API ComputeGroupCount TranslucencyVolumeMarkDispatchGroups(uint32 count) noexcept;

// 표지 dilate다(CPU 참조 — TranslucencyVolumeMarkDilate.rsf와 같은 식): 표지 0이
// 아닌 voxel마다 자기와 대각 여덟 (±1, ±1, ±1) 가운데 볼륨 안에 255를 쓴다. marks·out은 Dim³(x
// 우선)이고 out을 0으로 채운 뒤 쓴다. 크기가 맞지 않으면 거짓이다.
ROCKS_RENDERER_API bool TranslucencyVolumeMarkDilate(Span<const uint32> marks, int32 dim,
                                                     Span<uint32> out) noexcept;

} // namespace rocks::render

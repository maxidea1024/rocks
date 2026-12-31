#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderData/RenderHeterogeneousVolumeDesc.h>
#include <RenderData/RenderLightDesc.h>
#include <Renderer/HeterogeneousVolume.h>
#include <Renderer/RenderView.h>
#include <Renderer/ShadowSetup.h>
#include <ShaderCore/ShaderParameterTypes.h>

// 이종 볼륨이 드리우는 그림자의 CPU 쪽이다(Docs/Design/Renderer 47.5e절 HV6a — UE
// HeterogeneousVolumesLiveShadingPipeline.cpp RenderVolumetricShadowMapForLightWithLiveShading의
// 행렬 식, HeterogeneousVolumesAdaptiveVolumetricShadowMapSampling.ush의 Beer 표본 식): 광원·시전
// 볼륨 고르기, 광원별 그림자 맵 설정(면 행렬·원점·평면·cascade 분할 — Beer·AVSM 공통), 광원
// 데이터 뒤 기록, 시험용 CPU 참조 표본(AVSM 참조는 Renderer/HeterogeneousVolumeAvsm.h — HV6b).
//
// 사용 예(렌더러 — BuildShadows 뒤 view마다):
//   HeterogeneousVolumeShadowView maps(allocator);
//   BuildHeterogeneousVolumeShadowView(scene.HeterogeneousVolumes(), scene.Lights(), result.lights,
//                                      result.lightGrid, shadowViews, viewIndex, settings,
//                                      result.view, wanted, maps);
//   AppendHeterogeneousVolumeShadowRecords(maps, maxEntries, result.lightGrid.forwardLightData,
//                                          dropped);

namespace rocks::render {

class RenderHeterogeneousVolumeTable;
class RenderLightTable;
struct ViewLights;
struct ViewLightGrid;
struct HeterogeneousVolumeVoxelGrid;

// 한 맵의 면 상한(point·rect 6면, directional cascade 상한 — UE 배열 6)이다.
inline constexpr uint32 HeterogeneousVolumeShadowMaxFaces = 6;
// 해상도 상한(UE GetShadowMapResolution clamp [1, 2048])이다.
inline constexpr int32 HeterogeneousVolumeShadowMaxResolution = 2048;
// GPU 기록의 float4 수다: 머리 2((해상도, 면 수, 플래그, 맵 배열 층)와 (AVSM 표본 수 상한 M, AVSM
// 면 칸 시작, 0, 0) — Beer는 둘째가 0) + 면마다 11(W 행 넷, W⁻¹ 행 넷, (translated 원점, 0),
// 평면, 분할) — 47.5e절 HV6a·HV6b.
inline constexpr uint32 HeterogeneousVolumeShadowHeaderFloat4Count = 2;
inline constexpr uint32 HeterogeneousVolumeShadowFaceFloat4Count = 11;
// 머리 플래그 bit다(directional, AVSM 기록, 카메라 기록 — 47.5e절 HV6c1).
inline constexpr uint32 HeterogeneousVolumeShadowFlagDirectional = 1;
inline constexpr uint32 HeterogeneousVolumeShadowFlagAvsm = 2;
inline constexpr uint32 HeterogeneousVolumeShadowFlagCamera = 4;
// 카메라 기록의 float4 수(머리 2 + 면 하나 11)와 Beer 카메라 맵의 픽셀당 표본 수(UE Beer→AVSM
// 변환 MaxSampleCount 2 — 표본 자리 S = 8)다.
inline constexpr uint32 HeterogeneousVolumeCameraRecordFloat4Count =
    HeterogeneousVolumeShadowHeaderFloat4Count + HeterogeneousVolumeShadowFaceFloat4Count;
inline constexpr uint32 HeterogeneousVolumeBeerCameraSampleCount = 2;
// AVSM 표본 수 상한 범위(UE GetShadowMaxSampleCount clamp [2, 64])와 맵 하나의 표본 자리 한도
// (PixelOffset 26 bit — n·r²·S가 이것을 넘으면 그 맵을 만들지 않는다)다.
inline constexpr uint32 HeterogeneousVolumeAvsmMinSampleCount = 2;
inline constexpr uint32 HeterogeneousVolumeAvsmMaxSampleCount = 64;
inline constexpr uint64 HeterogeneousVolumeAvsmMaxMapSamples = uint64{1} << 26;

// directional cascade 방식이다(UE ECascadeShadowMode — Shadows.Cascades 값).
enum class HeterogeneousVolumeCascadeMode : uint8 {
    Disabled = 0,
    Frustums = 1,
    Clipmaps = 2,
    Autofit = 3
};

// 광원 종류가 HV 그림자를 만드는가다(UE SupportsShadowForLightType — HV 광원 종류 설정 ∧ 그림자
// 종류 설정).
ROCKS_RENDERER_API bool
HeterogeneousVolumeShadowsForLightType(const HeterogeneousVolumeSettings& settings,
                                       RenderLightKind kind) noexcept;

// directional cascade 방식이다(UE SupportsCascadeShadowsForDirectionalLight·GetCascadeShadowMode
// — directional 그림자가 허용되고 값 ≠ 0이면 clamp(값, 0, 3), 아니면 Disabled).
ROCKS_RENDERER_API HeterogeneousVolumeCascadeMode
HeterogeneousVolumeShadowCascadeMode(const HeterogeneousVolumeSettings& settings) noexcept;

// cascade pixel snapping 단위다(UE GetCascadeShadowsQuantizationUnit — cascade를 쓰면 설정 값,
// 아니면 0).
ROCKS_RENDERER_API int32
HeterogeneousVolumeShadowPixelSnapping(const HeterogeneousVolumeSettings& settings) noexcept;

// AVSM 픽셀당 표본 수 상한 M이다(clamp(설정, 2, 64)).
ROCKS_RENDERER_API uint32
HeterogeneousVolumeAvsmSampleCount(const HeterogeneousVolumeSettings& settings) noexcept;

// 반투명 뒤에 합성하는가다(47.5e절 HV6c1 — UE GetHeterogeneousVolumesComposition: 합성 설정이
// 꺼져 있으면 composition을 무시하고 뒤, 켜져 있으면 composition 1이 뒤).
ROCKS_RENDERER_API bool
HeterogeneousVolumeCompositeAfterTranslucency(const HeterogeneousVolumeSettings& settings) noexcept;

// Beer 카메라 맵을 만드는가다(합성 켬 ∧ clamp(종류, 0, 1) = 1 — UE bCreateBeerShadowMap).
ROCKS_RENDERER_API bool
HeterogeneousVolumeBeerCameraMap(const HeterogeneousVolumeSettings& settings) noexcept;

// AVSM 카메라 맵을 만드는가다(47.5e절 HV6c2 — 합성 켬 ∧ clamp(종류, 0, 1) = 0, UE
// GetTranslucencyCompositingMode() == AdaptiveVolumetricShadowMap).
ROCKS_RENDERER_API bool
HeterogeneousVolumeAvsmCameraMap(const HeterogeneousVolumeSettings& settings) noexcept;

// 단일 산란이 카메라 맵 투과율을 읽는가다(UE SupportsOverlappingVolumes — AVSM 카메라 맵 ∧
// supportOverlappingVolumes).
ROCKS_RENDERER_API bool
HeterogeneousVolumeOverlappingVolumes(const HeterogeneousVolumeSettings& settings) noexcept;

// AVSM 카메라 맵 축소 배율이다(max(설정, 1) — UE GetCameraDownsampleFactor).
ROCKS_RENDERER_API int32 HeterogeneousVolumeShadowCameraDownsampleFactor(
    const HeterogeneousVolumeSettings& settings) noexcept;

// 맵 해상도다(clamp(설정, 1, 2048)).
ROCKS_RENDERER_API int32
HeterogeneousVolumeShadowResolution(const HeterogeneousVolumeSettings& settings) noexcept;

// 두 bounds의 합이다(UE FBoxSphereBounds operator+ — 상자는 감싸는 상자, 구 반경은 min(|새
// extent|, max(각 중심 거리 + 반경))).
ROCKS_RENDERER_API HeterogeneousVolumeBounds UnionHeterogeneousVolumeBounds(
    const HeterogeneousVolumeBounds& a, const HeterogeneousVolumeBounds& b) noexcept;

// 맵의 면 하나다. 행렬은 행 벡터(p·M), translated world는 카메라 기준(world − 카메라 위치)이다.
struct HeterogeneousVolumeShadowFace {
    // translated world → shadow(uv xy ∈ [0, 1], 광원 쪽 깊이 1·먼 쪽 0)와 그 역행렬이다.
    Mat4d translatedWorldToShadow;
    Mat4d shadowToTranslatedWorld;
    // 광선 시작 쪽 원점(translated — UE TranslatedWorldOrigin)과 평면 (L, −원점·L)이다.
    Vec3d translatedOrigin;
    Vector4<double> plane;
    // directional cascade 분할 (near, far, near fade, far fade — view 깊이 cm)이다.
    Vector4<double> splitDepths;
};

// 광원 하나의 맵 설정이다.
struct HeterogeneousVolumeShadowMapSetup {
    uint32 faceCount = 0;
    bool directional = false;
    // directional cascade 맵인가다(볼륨 LOD 계수를 곱하지 않는다 — UE :2393–2397).
    bool cascaded = false;
    int32 resolution = 1;
    // 그림자 광선 길이(cm — cascade면 마지막 단 2·M, 아니면 설정 maxShadowTraceDistance)다.
    double maxTraceDistance = 0.0;
    HeterogeneousVolumeShadowFace faces[HeterogeneousVolumeShadowMaxFaces];
};

// 맵 설정 입력이다. lightViews는 이 view에서 그 광원의 그림자 view(directional은 이 view의
// cascade를 먼 단부터 — UE ShadowsToProject, local은 그 광원 view)다. cascadeBounds는 autofit
// 방식에서 단마다 그 단과 겹치는 시전 볼륨 bounds의 합(없으면 globalBounds)이다. voxelGrid는 격자
// 맵(47.5f절 HV7b1 — UE :3990–4093)이다: directional은 cascade 없이 globalBounds(격자 box — 구 반경
// |반 크기|) 면 하나, point·rect는 near 1과 면 0만 평면, spot은 같다.
struct HeterogeneousVolumeShadowSetupInput {
    const RenderView* view = nullptr;
    const RenderLightDesc* light = nullptr;
    Span<const ShadowViewSetup* const> lightViews;
    HeterogeneousVolumeBounds globalBounds;
    Span<const HeterogeneousVolumeBounds> cascadeBounds;
    bool voxelGrid = false;
};

// 맵 설정을 만든다(47.5e절 — UE :2435–2860 식 그대로). 오류: InvalidArgument(view·광원 없음,
// directional cascade인데 단이 없음, spot인데 그림자 view가 없음, 투영 행렬을 만들 수 없음 —
// 반화각·near·far가 맞지 않음, 역행렬 없음).
ROCKS_RENDERER_API Result<HeterogeneousVolumeShadowMapSetup>
SetupHeterogeneousVolumeShadowMap(const HeterogeneousVolumeSettings& settings,
                                  const HeterogeneousVolumeShadowSetupInput& input) noexcept;

// 시전 볼륨 하나의 그림자 step 계수 배수다(UE CalcLODFactor(LODInfo) — cascade 맵이면 1, spot은
// 원근 식(광원 위치, 가로 FOV π/4, 폭 = 해상도, near = 설정), 나머지는 직교 식
// log2(|globalBounds 반 크기 ÷ 볼륨 반 크기|) + mipBias + CLOD bias). CLOD가 꺼졌으면 1이다.
// spotView는 spot 맵의 그림자 view(겹침 판정 — 없으면 겹친다고 본다)다.
ROCKS_RENDERER_API float HeterogeneousVolumeShadowLodFactor(
    const HeterogeneousVolumeSettings& settings, const HeterogeneousVolumeShadowMapSetup& setup,
    const RenderLightDesc& light, const ShadowViewSetup* spotView,
    const RenderHeterogeneousVolumeDesc& volume, const HeterogeneousVolumeBounds& worldBounds,
    const HeterogeneousVolumeBounds& globalBounds) noexcept;

// 반투명 합성 카메라 맵이다(47.5e절 HV6c1·HV6c2): 종류(AVSM이면 그림자 CS가 만들고, 아니면
// Beer 변환), 해상도(ceil(render 크기 ÷ f) — UE GetDownsampledResolution(ViewRect, f)), 축소
// 배율 f(Beer는 HV 축소 배율, AVSM은 카메라 축소 배율), 픽셀당 표본 수(Beer 2, AVSM M)와 면(카메라
// 원근 — 원점 카메라, 평면·분할 0)이다.
struct HeterogeneousVolumeCameraMapSetup {
    bool avsm = false;
    int32 width = 0;
    int32 height = 0;
    int32 downsampleFactor = 1;
    uint32 maxSampleCount = HeterogeneousVolumeBeerCameraSampleCount;
    HeterogeneousVolumeShadowFace face;
};

// 카메라 맵 설정을 만든다: 종류는 HeterogeneousVolumeAvsmCameraMap, W = translatedWorldToView · UE
// FPerspectiveMatrix(atan(1 ÷ P₀₀), w, h, 1, 최대 추적 거리) · Screen이다(P = view.viewToClip).
// 예: render 1280 × 720, AVSM(카메라 배율 2)이면 640 × 360, M = 표본 수 상한이다. 오류:
// InvalidArgument(직교 view — viewToClip (2, 3) = 0, 크기 0, 투영 행렬·역행렬을 만들 수 없음).
ROCKS_RENDERER_API Result<HeterogeneousVolumeCameraMapSetup>
SetupHeterogeneousVolumeCameraMap(const HeterogeneousVolumeSettings& settings,
                                  const RenderView& view) noexcept;

// 시전 볼륨 하나의 AVSM 카메라 맵 그림자 step 계수 배수다(47.5e절 HV6c2 — UE CalcLOD(LODInfo)
// 원근 갈래, 값은 UE 식 그대로): CLOD가 꺼졌으면 1, 아니면 2^(LOD + bias)이고 덮는 픽셀은
// 2·max(world 반 크기) ÷ (max(|중심 − 카메라| − 구 반경, 그림자 near) × tan(atan(1 ÷ P₀₀) ÷ 2) ÷
// (w × 0.5 ÷ f))다(view 목록 볼륨이라 frustum과 늘 겹친다고 본다).
ROCKS_RENDERER_API float HeterogeneousVolumeCameraLodFactor(
    const HeterogeneousVolumeSettings& settings, const HeterogeneousVolumeCameraMapSetup& camera,
    const RenderView& view, const RenderHeterogeneousVolumeDesc& volume,
    const HeterogeneousVolumeBounds& worldBounds) noexcept;

// 카메라 기록을 out(HeterogeneousVolumeCameraRecordFloat4Count개)에 묶는다: 머리 (w, 1,
// AVSM | 카메라, h)와 (M_cam, r, Σn, M) — M_cam은 카메라 맵 표본 수(Beer 2), r·Σn·M은 광원 AVSM
// 구역(카메라 구역 시작 r²·Σn·(4 + S(M)), 광원 맵이 Beer면 Σn = 0) — 와 면 하나(광원 기록과 같은
// 11 float4)다.
ROCKS_RENDERER_API void
PackHeterogeneousVolumeCameraRecord(const HeterogeneousVolumeCameraMapSetup& camera,
                                    uint32 lightResolution, uint32 lightFaceSlots,
                                    uint32 lightSampleCount, shader::ShaderFloat4* out) noexcept;

// 맵 기록의 float4 수(머리 + 면 수 × 11)다.
ROCKS_RENDERER_API uint32
HeterogeneousVolumeShadowRecordFloat4Count(const HeterogeneousVolumeShadowMapSetup& setup) noexcept;

// 기록의 맵 자리다: Beer 배열 층, 또는 AVSM(표본 수 상한 M, view의 면 칸 시작)이다.
struct HeterogeneousVolumeShadowRecordPlace {
    uint32 layer = 0;
    bool avsm = false;
    uint32 maxSampleCount = 0;
    uint32 faceSlot = 0;
};

// 맵 기록을 out(HeterogeneousVolumeShadowRecordFloat4Count개)에 묶는다(47.5e절 배치).
ROCKS_RENDERER_API void
PackHeterogeneousVolumeShadowRecord(const HeterogeneousVolumeShadowMapSetup& setup,
                                    const HeterogeneousVolumeShadowRecordPlace& place,
                                    shader::ShaderFloat4* out) noexcept;

// view의 시전 볼륨 하나다.
struct HeterogeneousVolumeShadowCaster {
    uint32 row = 0;
    RenderMaterialId material;
    RenderHeterogeneousVolumeDesc desc;
    HeterogeneousVolumeBounds worldBounds;
    // 그림자 step 계수 배수(HeterogeneousVolumeShadowLodFactor)다.
    float lodFactor = 1.0f;
};

// view의 광원 맵 하나다.
struct HeterogeneousVolumeShadowMap {
    // 광원 데이터 번호(directional, 실린 local 순서)와 장면 광원 표 행이다.
    uint32 lightIndex = 0;
    uint32 lightRow = 0;
    // 맵 배열 층(Beer), view의 면 칸 시작(AVSM — 앞 맵들의 면 수 합), 기록의 float4 위치
    // (AppendHeterogeneousVolumeShadowRecords가 채운다 — 붙이지 못했으면 recorded 거짓)다.
    uint32 layer = 0;
    uint32 faceSlot = 0;
    uint32 recordOffset = 0;
    bool recorded = false;
    HeterogeneousVolumeShadowMapSetup setup;
    // casters의 (시작, 수)다.
    uint32 casterOffset = 0;
    uint32 casterCount = 0;
};

// view의 맵 목록이다(47.5e절 HV6a).
struct HeterogeneousVolumeShadowView {
    explicit HeterogeneousVolumeShadowView(Allocator& allocator) noexcept
        : maps(allocator), casters(allocator) {
    }

    Array<HeterogeneousVolumeShadowMap> maps;
    Array<HeterogeneousVolumeShadowCaster> casters;
    // 맵 해상도, 맵들의 최대 면 수(Beer 배열 폭 = 해상도 × 이 값), 32-bit 정밀도 요청이다.
    int32 resolution = 1;
    uint32 maxFaces = 0;
    bool precision32 = false;
    // AVSM 맵인가(설정 shadowType 0 — 47.5e절 HV6b), 표본 수 상한 M, 붙인 맵들의 면 수 합(면
    // 칸 수), 표본 자리 한도를 넘어 뺀 맵 수(Warning 판단용)다.
    bool avsm = false;
    uint32 maxSampleCount = 0;
    uint32 faceSlotCount = 0;
    uint32 avsmTooLarge = 0;
    // 맵 설정을 만들지 못한 광원 수다(Warning 판단용).
    uint32 setupFailures = 0;
    // voxel 격자 맵인가다(47.5f절 HV7b1 — 시전 볼륨 없이 장면 렌더 격자를 행진한다, 늘 AVSM).
    // cameraGrid는 AVSM 카메라 맵도 격자로 만드는가다.
    bool voxelGrid = false;
    bool cameraGrid = false;
    // 반투명 합성 카메라 맵(47.5e절 HV6c1·HV6c2 — BuildHeterogeneousVolumeCameraMap): 만드는가,
    // 설정, forward light data 안 기록 위치(없으면 −1 — AppendHeterogeneousVolumeShadowRecords가
    // 채운다), AVSM 카메라 맵 시전 볼륨(casters 끝의 (시작, 수) — Beer는 0), 설정 실패(직교 view
    // 등), 한도 넘침이다(Warning 판단용 — 0 또는 1).
    bool cameraWanted = false;
    HeterogeneousVolumeCameraMapSetup camera;
    int32 cameraRecordOffset = -1;
    uint32 cameraCasterOffset = 0;
    uint32 cameraCasterCount = 0;
    uint32 cameraSetupFailures = 0;
    uint32 cameraTooLarge = 0;
};

// view의 맵 목록을 만든다(47.5e절 광원 고르기·시전 볼륨·맵 설정): wanted(Deferred view ∧ HV view
// 목록이 비지 않음)와 설정 shadows가 참일 때(종류 0 AVSM·1 Beer) 광원 데이터 순서로 종류 허용 ∧
// castVolumetricShadow ∧ 동적 그림자(광원 칸 6.y가 0이 아님) ∧ 시전 볼륨이 있는 광원마다 맵
// 하나다. shadowViews는 이 view가 쓰는 그림자 묶음(ShadowFrame::GroupViews)이고, 가상 그림자를 읽는
// 광원은 atlas에 view가 없으므로 같은 모양의 view(MakeCascadeShadow 등)를 함께 넘긴다.
// voxelGrid(격자 pipeline이면 장면 렌더 격자 — 47.5f절 HV7b1)가 있으면 늘 AVSM이고 시전 볼륨 대신
// 격자가 비지 않았으면 맵을 만든다(UE bShouldRenderShadowMaps — 시전 볼륨·LOD 계수 없음). 오류:
// 할당 실패.
ROCKS_RENDERER_API Result<void> BuildHeterogeneousVolumeShadowView(
    const RenderHeterogeneousVolumeTable& table, const RenderLightTable& lightTable,
    const ViewLights& lights, const ViewLightGrid& grid, Span<const ShadowViewSetup> shadowViews,
    uint32 viewIndex, const HeterogeneousVolumeSettings& settings, const RenderView& view,
    bool wanted, HeterogeneousVolumeShadowView& out,
    const HeterogeneousVolumeVoxelGrid* voxelGrid = nullptr) noexcept;

// view의 카메라 맵을 정한다(47.5e절 HV6c1·HV6c2): wanted(HV를 그리는 view — 목록이 비지 않음)이고
// 합성이 켜져 있으면 설정을 만든다(실패면 cameraSetupFailures). AVSM 카메라 맵이면 view 목록
// volumes의 볼륨 전체(castShadow와 무관 — UE bCollectForShadowCasting false)를 목록 순서로 casters
// 끝에 붙이고 카메라 LOD 계수를 채운다(다시 부르면 앞 호출이 붙인 것을 뗀다). voxelGrid가 있으면
// AVSM 카메라 맵은 시전 볼륨 없이 격자로 만든다(cameraGrid — 격자가 비지 않았을 때, UE
// RenderAdaptiveVolumetricCameraMapWithVoxelGrid). BuildHeterogeneousVolumeShadowView 뒤·Append
// 앞에 부른다. 오류: 할당 실패.
ROCKS_RENDERER_API Result<void>
BuildHeterogeneousVolumeCameraMap(const HeterogeneousVolumeSettings& settings,
                                  const RenderView& view, const HeterogeneousVolumeView& volumes,
                                  bool wanted, HeterogeneousVolumeShadowView& out,
                                  const HeterogeneousVolumeVoxelGrid* voxelGrid = nullptr) noexcept;

// 반투명·굴절 pass의 이종 볼륨 칸(Fog 상수 heterogeneousVolumeOnTranslucent — 47.5e절 HV6c1)이다:
// 카메라 기록이 붙었으면(maps.cameraRecordOffset ≥ 0) (기록 위치, 1/(f·타깃 폭), 1/(f·타깃 높이),
// 굴절 문턱 — 굴절 AVSM이 꺼져 있으면 0), 아니면 0이다. 타깃은 휘도 타깃 ceil((render 크기 +
// view min) ÷ f)이라 픽셀 위치 × 배율이 휘도 UV다. 예: render 1280 × 720, min 0, f 2이면 배율
// (1/1280, 1/720)이다.
ROCKS_RENDERER_API shader::ShaderFloat4
HeterogeneousVolumeOnTranslucentConstants(const HeterogeneousVolumeSettings& settings,
                                          const RenderView& view,
                                          const HeterogeneousVolumeShadowView& maps) noexcept;

// view AVSM 버퍼의 광원 구역 원소 수(카메라 구역 시작 — AVSM 광원 맵이면 r²·Σn·(4 + S(M)),
// 아니면 0)와 전체 원소 수(+ 카메라 기록이 있으면 w·h·(4 + S(M_cam)) — Beer는 S(2) = 8)다.
ROCKS_RENDERER_API uint64
HeterogeneousVolumeAvsmLightRegionElements(const HeterogeneousVolumeShadowView& maps) noexcept;
ROCKS_RENDERER_API uint64
HeterogeneousVolumeAvsmViewElements(const HeterogeneousVolumeShadowView& maps) noexcept;

// 맵 기록을 광원 데이터 뒤에 붙이고 광원 칸 10.y에 그 위치를 적는다. maxEntries(장치 typed buffer
// 원소 상한)를 넘는 맵은 붙이지 않고 dropped를 늘린다(그 광원은 HV 그림자 없이 그린다). 붙인
// 맵만 layer(Beer)나 면 칸 시작(AVSM)을 0부터 차례로 받는다. AVSM 맵의 표본 자리(n·r²·S)가
// HeterogeneousVolumeAvsmMaxMapSamples를 넘거나 view AVSM 버퍼((Σn + n)·r²·(4 + S))·시전 볼륨
// list(2·r²·n·M)가 maxEntries를 넘으면 붙이지 않고 maps.avsmTooLarge를 늘린다. 다 붙인 뒤 AVSM
// 기록의 둘째 머리 z에 Σn(maps.faceSlotCount)을 적는다. cameraWanted면 그 뒤에 카메라 기록을
// 붙인다(표본 자리 w·h·S(M_cam) > 2²⁶, view 버퍼 전체·기록·AVSM 카메라 맵 시전 볼륨 list
// 2·w·h·M_cam이 maxEntries를 넘으면 붙이지 않고 cameraTooLarge). 오류: 할당 실패.
ROCKS_RENDERER_API Result<void>
AppendHeterogeneousVolumeShadowRecords(HeterogeneousVolumeShadowView& maps, usize maxEntries,
                                       Array<shader::ShaderFloat4>& forwardLightData,
                                       uint32& dropped) noexcept;

// 표본 점의 면 둘과 섞기 비다(47.5e절 표본 — directional은 카메라 거리로 단 고르기·fade,
// point·rect는 원점에서 최대 축 면, spot은 0): 투과율 = (1 − alpha)·T(faces[0]) +
// alpha·T(faces[1])다.
struct HeterogeneousVolumeShadowFaceChoice {
    uint32 faces[2] = {0, 0};
    double alpha = 1.0;
};

ROCKS_RENDERER_API HeterogeneousVolumeShadowFaceChoice ChooseHeterogeneousVolumeShadowFaces(
    const HeterogeneousVolumeShadowMapSetup& setup, const Vec3d& translated) noexcept;

// ---- CPU 참조(시험 — 셰이더 식 그대로) ----

// Beer 맵 텍셀이다(UE FBeerShadowMapData — (T₀, T₁, τ₀, τ₁)).
struct HeterogeneousVolumeBeerTexel {
    float t0 = 0.0f;
    float t1 = 0.0f;
    float tau0 = 0.0f;
    float tau1 = 0.0f;
};

// T₁ > T₀인가다(UE IsValid).
ROCKS_RENDERER_API bool
HeterogeneousVolumeBeerValid(const HeterogeneousVolumeBeerTexel& texel) noexcept;

// EXPAND 합치기다(한쪽이 무효면 다른 쪽, 둘 다 유효면 (min T₀, max T₁, max τ₀, min τ₁) —
// 47.5e절 결정: UE τ₀ 오타 바로잡음).
ROCKS_RENDERER_API HeterogeneousVolumeBeerTexel
HeterogeneousVolumeBeerCombine(const HeterogeneousVolumeBeerTexel& stored,
                               const HeterogeneousVolumeBeerTexel& incoming) noexcept;

// 지수 맞춤 보간이다(UE Interpolate EXPONENTIAL_FIT — ShadowZ ≤ T₀이면 1, NaN 경우는 47.5e절 결정).
ROCKS_RENDERER_API float
HeterogeneousVolumeBeerInterpolate(const HeterogeneousVolumeBeerTexel& texel,
                                   float shadowZ) noexcept;

// 맵 표본 참조다(UE BeerShadowMap_SampleTransmittance): texels는 폭 width × 높이 해상도(행 우선)
// 배열 한 층, translated는 표본 점(translated world)이다. 하드웨어 bilinear 텍셀 모서리 읽기를 네
// 텍셀 가중 평균으로 흉내 낸다.
ROCKS_RENDERER_API float
SampleHeterogeneousVolumeShadowReference(const HeterogeneousVolumeShadowMapSetup& setup,
                                         Span<const HeterogeneousVolumeBeerTexel> texels,
                                         int32 width, const Vec3d& translated) noexcept;

} // namespace rocks::render

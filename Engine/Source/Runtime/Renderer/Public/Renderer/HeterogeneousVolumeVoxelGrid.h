#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <Renderer/HeterogeneousVolume.h>
#include <Renderer/HeterogeneousVolumeAvsm.h>

// 이종 볼륨 voxel 격자 그림자 pipeline의 CPU 몫이다(Docs/Design/Renderer 47.5f절 HV7b1 — UE
// HeterogeneousVolumesVoxelGridPipeline.cpp
// BuildOrthoVoxelGrid·CalcGlobalBoundsAndMinimumVoxelSize· CalculateTopLevelGridResolution,
// HeterogeneousVolumesVoxelGridPipeline.usf· HeterogeneousVolumesMaterialBakingPipeline.usf
// RasterizeBottomLevelOrthoGridCS· HeterogeneousVolumesVoxelGridShadows.usf
// RenderVolumetricShadowMapForLightWithVoxelGridCS). 장면 렌더마다 격자 하나(castShadow 볼륨의
// world bounds 합)를 정하고, GPU가 top·indirection· bottom 단계 격자를 만들어 광원·카메라 AVSM 맵을
// 그 격자로 행진한다. 셰이더와 같은 식의 CPU 참조(만들기·표본·행진)는 시험이 GPU 결과의 기준으로
// 쓴다.
//
// 사용 예(프레임 CPU 단계 — view들의 HV 목록이 정해진 뒤):
//   HeterogeneousVolumeVoxelGridSource sources[] = {{&view, &viewVolumes}};
//   HeterogeneousVolumeVoxelGrid grid(allocator);
//   if (auto built = SetupHeterogeneousVolumeVoxelGrid(settings, sources, grid); !built) { ... }
//   if (!grid.IsEmpty()) { /* GPU 격자 만들기 */ }
namespace rocks::render {

struct RenderView;
class RenderHeterogeneousVolumeTable;

// 빈 칸 번호(UE EMPTY_VOXEL_INDEX)와 top·indirection buffer 지우기 값((빈 칸 << 3) | 0)이다.
inline constexpr uint32 HeterogeneousVolumeVoxelGridEmptyIndex = 0x1FFFFFFFu;
inline constexpr uint32 HeterogeneousVolumeVoxelGridClearValue = 0xFFFFFFF8u;
// top 해상도 상한(UE CalculateTopLevelGridResolution clamp (128, 128, 256))이다.
inline constexpr int32 HeterogeneousVolumeVoxelGridMaxTopXY = 128;
inline constexpr int32 HeterogeneousVolumeVoxelGridMaxTopZ = 256;
// top 칸 하나의 indirection 칸 상한(4³ — UE clamp(·, 1, 4))과 bottom·indirection 해상도 상한이다.
inline constexpr uint32 HeterogeneousVolumeVoxelGridIndirectionCells = 64;
inline constexpr int32 HeterogeneousVolumeVoxelGridMaxCellResolution = 4;
// CS 묶음 한 변(UE THREADGROUP_SIZE_3D 4 — 래스터 tile 하나가 4³ voxel)이다.
inline constexpr uint32 HeterogeneousVolumeVoxelGridGroupSize = 4;
// 간접 인자를 감는 폭(UE GetGroupCountWrapped WrappedGroupStride)이다.
inline constexpr uint32 HeterogeneousVolumeVoxelGridDispatchWrap = 128;
// 할당 판정(UE GetZeroThreshold)·빈 voxel 판정(UE CalcZeroCrossing)·균질 합치기의 빈 voxel 수
// 상한(그보다 작아야 합친다)이다.
inline constexpr float HeterogeneousVolumeVoxelGridZeroThreshold = 1.0e-6f;
inline constexpr float HeterogeneousVolumeVoxelGridEmptyVoxelThreshold = 1.0e-5f;
inline constexpr uint32 HeterogeneousVolumeVoxelGridMaxEmptyVoxels = 4;
// bottom voxel 하나의 byte 수(UE sizeof(FVectorGridData) — uint 둘)다.
inline constexpr uint32 HeterogeneousVolumeVoxelGridBytesPerVoxel = 8;
// 만들기 CS가 읽는 테이블(float4 typed buffer)의 view 하나·볼륨 하나 float4 수다: view는 frustum
// 평면 다섯, (카메라 위치 xyz, 픽셀 폭 p), (앞 방향 xyz, 0), 볼륨은 (min xyz, in-frustum 최소
// voxel 크기), (max xyz, 0)이다. 위치는 격자 공간(world − 격자 원점)이다.
inline constexpr uint32 HeterogeneousVolumeVoxelGridViewFloat4Count = 7;
inline constexpr uint32 HeterogeneousVolumeVoxelGridVolumeFloat4Count = 2;
inline constexpr uint32 HeterogeneousVolumeVoxelGridFrustumPlaneCount = 5;
// 디버그 보기 방식 수(UE FRenderTransmittanceWithVoxelGridCS FDebugMode 0–8)와 표본 step의 bottom
// 나눔(UE CalcStepSizeLocal — top 칸 × 16), DDA 경계 보정·멈춤 문턱(UE 1e−4)이다.
inline constexpr int32 HeterogeneousVolumeVoxelGridDebugModeCount = 9;
inline constexpr float HeterogeneousVolumeVoxelGridDebugStepDivisions = 16.0f;
inline constexpr float HeterogeneousVolumeVoxelGridDdaEpsilon = 1.0e-4f;

// 격자 설정이다(UE getter의 clamp를 건 값 — HeterogeneousVolumeVoxelGridOptionsOf가 채운다).
struct HeterogeneousVolumeVoxelGridOptions {
    // ortho 격자를 만드는가다(UE OrthoGrid 1).
    bool orthoGrid = true;
    // frustum 안·밖 shading rate(UE Shadows.ShadingRate 1 — ≥ 0.1, OutOfFrustumShadingRate 2 —
    // int, ≥ 0.1)와 래스터 jitter(UE Shadows.Jitter 0)다.
    float shadingRateInFrustum = 1.0f;
    float shadingRateOutOfFrustum = 2.0f;
    bool jitter = false;
    // bottom voxel 수 V = ⌊MB·10⁶ ÷ 8⌋(UE OrthoGrid.MaxBottomLevelMemoryInMegabytes 128 — ≥ 1)다.
    uint64 bottomVoxelCount = 0;
    // bottom 해상도(UE Tessellation.BottomLevelGrid.Resolution 4 — clamp 1–4), 균질 합치기와 그
    // 문턱(UE …HomogeneousAggregation 1·…HomogeneousAggregationThreshold 1e−3)이다.
    int32 bottomLevelResolution = 4;
    bool homogeneousAggregation = true;
    float homogeneousThreshold = 1.0e-3f;
    // indirection 격자와 그 해상도(UE Tessellation.IndirectionGrid 1·…Resolution 4 — clamp 1–4)다.
    bool indirection = true;
    int32 indirectionResolution = 4;
    // frustum 안·밖 최소 voxel 크기(UE Tessellation.MinimumVoxelSizeInFrustum 0.1·
    // …OutsideFrustum 100 — ≥ 0.01)다.
    float minVoxelSizeInFrustum = 0.1f;
    float minVoxelSizeOutsideFrustum = 100.0f;
    // 격자 광원·카메라 맵 행진 step(world 단위 — UE Shadows.StepSize 2 — ≥ 0.01)이다.
    float stepSize = 2.0f;
    // majorant 격자와 최대 majorant 줄이기(UE Tessellation.MajorantGrid 1·…Max 0 — 47.5f절
    // HV7b2)다.
    bool majorant = true;
    bool majorantMax = false;
};

// 설정에서 격자 설정을 만든다(위 clamp).
ROCKS_RENDERER_API HeterogeneousVolumeVoxelGridOptions
HeterogeneousVolumeVoxelGridOptionsOf(const HeterogeneousVolumeSettings& settings) noexcept;

// 그림자 pipeline이 voxel 격자인가다(UE .Shadows.Pipeline — clamp(shadowPipeline, 0, 1) = 1).
ROCKS_RENDERER_API bool
HeterogeneousVolumeShadowPipelineGrid(const HeterogeneousVolumeSettings& settings) noexcept;

// 디버그 보기 방식이다(47.5f절 HV7b2 — UE r.HeterogeneousVolumes.Debug): 0이면 −1(끔), 아니면
// clamp(값 − 1, 0, 8)(UE는 범위가 없다 — 음수도 방식 0)이다.
ROCKS_RENDERER_API int32
HeterogeneousVolumeVoxelGridDebugMode(const HeterogeneousVolumeSettings& settings) noexcept;

// view 하나의 픽셀 폭이다(UE CalcGlobalBounds — tan(가로 FOV ÷ 2) ÷ (render 폭 × 0.5 ÷ HV 축소
// 배율)). 직교 view는 0이다(47.5f절 결정 — 거리 배율 없이 최소 크기만 쓴다).
ROCKS_RENDERER_API double
HeterogeneousVolumeVoxelGridPixelWidth(const HeterogeneousVolumeSettings& settings,
                                       const RenderView& view) noexcept;

// view frustum 다섯 평면(near·옆 넷 — far 없음, UE BoxIntersectsViewFrustum)이다. translated
// world(그 view 카메라 기준)의 (n, d)이고 n·P + d > 투영 반 크기면 밖이다. 꼭짓점은 jitter 포함
// clipToTranslatedWorld로 NDC (±1, ±1)·깊이 1(near)과 10⁻⁶을 보낸 점이다.
ROCKS_RENDERER_API void
HeterogeneousVolumeVoxelGridFrustumPlanes(const RenderView& view,
                                          Vector4<double> (&out)[5]) noexcept;

// box(중심·반 크기 — 평면과 같은 공간)가 평면 다섯 안쪽과 겹치는가다(UE BoxIntersectsFrustum).
ROCKS_RENDERER_API bool HeterogeneousVolumeVoxelGridBoxInFrustum(const Vector4<double> (&planes)[5],
                                                                 const Vec3d& center,
                                                                 const Vec3d& extent) noexcept;

// 격자 만들기(voxel 크기 단계)의 view 하나다(47.5f절 HV7b1 만들기 테이블): 격자 공간(world − 격자
// 원점 O)의 frustum 평면 다섯(d_g = d + n·(O − 카메라)), 카메라 위치, 앞 방향(단위), 픽셀 폭 p다.
struct HeterogeneousVolumeGridReferenceView {
    Vector4<double> planes[HeterogeneousVolumeVoxelGridFrustumPlaneCount];
    Vec3d cameraPosition;
    Vec3d forward;
    double pixelWidth = 0.0;
};

// view 하나의 만들기 값을 격자 원점 origin 기준으로 만든다(평면은
// HeterogeneousVolumeVoxelGridFrustumPlanes, 앞 방향은 view +z, p는
// HeterogeneousVolumeVoxelGridPixelWidth).
ROCKS_RENDERER_API HeterogeneousVolumeGridReferenceView
MakeHeterogeneousVolumeGridView(const HeterogeneousVolumeSettings& settings, const RenderView& view,
                                const Vec3d& origin) noexcept;

// 격자를 만드는 view 하나다(그 view의 HV 목록 — HV2).
struct HeterogeneousVolumeVoxelGridSource {
    const RenderView* view = nullptr;
    const HeterogeneousVolumeView* volumes = nullptr;
};

// 장면 렌더 하나의 격자다(SetupHeterogeneousVolumeVoxelGrid가 채운다).
struct HeterogeneousVolumeVoxelGrid {
    explicit HeterogeneousVolumeVoxelGrid(Allocator& allocator) noexcept
        : volumes(allocator), views(allocator) {
    }

    // 격자 볼륨(view 순서·목록 순서의 첫 등장, castShadow)이다.
    Array<HeterogeneousVolumeViewItem> volumes;
    // world bounds box(min·max)와 최소 voxel 크기 g, top 해상도(빈 격자면 0)다.
    Vec3d boundsMin;
    Vec3d boundsMax;
    float minimumVoxelSize = 0.0f;
    IntVec3 topResolution{0, 0, 0};
    HeterogeneousVolumeVoxelGridOptions options;
    // 격자 공간 원점 O(첫 view 카메라 — world)와 만들기 view(source 순서, view가 있는 것만)다.
    Vec3d origin;
    Array<HeterogeneousVolumeGridReferenceView> views;

    bool IsEmpty() const noexcept {
        return topResolution.x <= 0 || topResolution.y <= 0 || topResolution.z <= 0;
    }

    // 볼륨과 만들기 view가 없는 빈 격자로 되돌린다. 설정(options)과 잡아 둔 메모리는 그대로다.
    // view 결과는 프레임마다 다시 쓰므로, 격자를 만들지 않는 프레임에도 부른다.
    void Clear() noexcept {
        volumes.Clear();
        views.Clear();
        origin = Vec3d(0.0, 0.0, 0.0);
        boundsMin = Vec3d(0.0, 0.0, 0.0);
        boundsMax = Vec3d(0.0, 0.0, 0.0);
        minimumVoxelSize = 0.0f;
        topResolution = IntVec3(0, 0, 0);
    }

    // top 칸 수 N이다(빈 격자 0).
    uint64 TopCellCount() const noexcept {
        return IsEmpty()
                   ? 0u
                   : static_cast<uint64>(topResolution.x) * static_cast<uint64>(topResolution.y) *
                         static_cast<uint64>(topResolution.z);
    }

    // indirection 칸 수(N·64 — 47.5f절 결정, indirection 끔이면 0)와 raster tile 상한(indirection
    // 켬 N·64, 끔 N)이다.
    uint64 IndirectionCellCount() const noexcept {
        return options.indirection ? TopCellCount() * HeterogeneousVolumeVoxelGridIndirectionCells
                                   : 0u;
    }

    uint64 MaxRasterTiles() const noexcept {
        return options.indirection ? TopCellCount() * HeterogeneousVolumeVoxelGridIndirectionCells
                                   : TopCellCount();
    }

    // majorant 칸 수다(47.5f절 HV7b2 — majorant 켬이면 N, 끔이면 0 칸 하나).
    uint64 MajorantCellCount() const noexcept {
        return options.majorant && !IsEmpty() ? TopCellCount() : 1u;
    }
};

// 격자를 정한다(47.5f절 HV7b1 — UE CollectHeterogeneousVolumeMeshBatches Shadows·
// CalcGlobalBoundsAndMinimumVoxelSize·CalculateTopLevelGridResolution): view마다 목록의 castShadow
// 볼륨을 첫 등장 순서로 모으고, g = 밖 최소 크기에서 view마다 (rate × max(|중심 − 카메라| − 구
// 반경, 0) × p와 볼륨 최소 voxel의 max)의 min — 그 view 볼륨 bounds 합이 frustum과 겹치면 안 최소
// 크기 하한 — 의 min, bounds = world box 합, R_top = clamp(ceil(2E ÷ (c·g)), 1, (128, 128, 256))
// (c = bottom 해상도 × indirection 해상도 — indirection 끔이면 bottom 해상도)이다. 볼륨이 없거나
// ortho 격자가 꺼졌으면 빈 격자다. 오류: 할당 실패.
ROCKS_RENDERER_API Result<void>
SetupHeterogeneousVolumeVoxelGrid(const HeterogeneousVolumeSettings& settings,
                                  Span<const HeterogeneousVolumeVoxelGridSource> sources,
                                  HeterogeneousVolumeVoxelGrid& out) noexcept;

// 경로 추적 view의 격자다(Docs/Design/RayScene 13.8절 — UE BuildOrthoVoxelGrid의 PathTracing 방식).
// 보이고 머티리얼이 있는 볼륨을 화면 밖의 것과 castShadow를 끈 것까지 모두 담는다. 가장 작은 칸은
// 볼륨마다 max(voxelSize(cm), 볼륨의 최소 voxel)의 min이고 밖 최소 크기를 넘지 않는다. 거리로 칸을
// 키우지 않도록 만들기 view의 픽셀 폭은 0이다. majorant를 언제나 만들고 jitter는 settings.jitter를
// 따른다. settings.orthoGrid는 그림자의 설정이라 보지 않는다. 볼륨이 없으면 빈 격자다. 오류: 할당
// 실패.
ROCKS_RENDERER_API Result<void> SetupHeterogeneousVolumePathTracingGrid(
    const HeterogeneousVolumeSettings& settings, const RenderHeterogeneousVolumeTable& table,
    const RenderView& view, float voxelSize, HeterogeneousVolumeVoxelGrid& out) noexcept;

// 격자의 모양과 칸을 나누는 설정의 지문이다. 이것이 같고 볼륨과 카메라가 그대로면 격자의 내용도
// 같다.
ROCKS_RENDERER_API uint64
HeterogeneousVolumeVoxelGridContents(const HeterogeneousVolumeVoxelGrid& grid) noexcept;

// top·indirection 칸 값이다(UE FTopLevelGridData): (번호 << 3) | 해상도(3 bit). 번호가
// HeterogeneousVolumeVoxelGridEmptyIndex면 할당되지 않았고, 해상도 0이면 빈 칸이다.
inline uint32 PackHeterogeneousVolumeGridCell(uint32 index, uint32 resolution) noexcept {
    return (index << 3) | (resolution & 0x7u);
}

inline uint32 HeterogeneousVolumeGridCellIndex(uint32 cell) noexcept {
    return cell >> 3;
}

inline uint32 HeterogeneousVolumeGridCellResolution(uint32 cell) noexcept {
    return cell & 0x7u;
}

inline bool HeterogeneousVolumeGridCellAllocated(uint32 cell) noexcept {
    return HeterogeneousVolumeGridCellIndex(cell) != HeterogeneousVolumeVoxelGridEmptyIndex;
}

// Morton 부호(UE MortonEncode3·MortonDecode3 — 축마다 10 bit)다.
ROCKS_RENDERER_API uint32 HeterogeneousVolumeMortonEncode3(const IntVec3& voxel) noexcept;
ROCKS_RENDERER_API IntVec3 HeterogeneousVolumeMortonDecode3(uint32 code) noexcept;

// bottom voxel 값(소멸·발광·산란)의 half 셋 pack이다(UE SetExtinction: [0] = x | y << 16, [1] =
// z)과 그 반대다.
ROCKS_RENDERER_API void PackHeterogeneousVolumeGridHalf3(const Vec3& value,
                                                         uint32 (&out)[2]) noexcept;
ROCKS_RENDERER_API Vec3 UnpackHeterogeneousVolumeGridHalf3(uint32 first, uint32 second) noexcept;

// 참조 래스터의 매질 평가 함수다: instance(local bounds) 공간 위치에서 매질을 돌려준다(셰이더
// HeterogeneousVolumeSample — 자르기는 참조가 HeterogeneousVolumeClampSample로 건다).
using HeterogeneousVolumeGridMediumFunction =
    HeterogeneousVolumeReferenceMedium (*)(const Vec3& localPosition, const void* context) noexcept;

// 참조 격자의 볼륨 하나다(world bounds·변환은 item, 매질은 함수).
struct HeterogeneousVolumeGridReferenceVolume {
    const HeterogeneousVolumeViewItem* item = nullptr;
    HeterogeneousVolumeGridMediumFunction medium = nullptr;
    const void* context = nullptr;
};

// CPU 참조 격자다(GPU buffer와 같은 배치 — 시험이 GPU 결과·표본의 기준으로 쓴다).
struct HeterogeneousVolumeGridReference {
    explicit HeterogeneousVolumeGridReference(Allocator& allocator) noexcept
        : top(allocator), indirection(allocator), extinction(allocator), emission(allocator),
          scattering(allocator) {
    }

    // top N, indirection N·64(끔이면 0), bottom 셋(voxel마다 uint 둘 — 원소 2·V)이다.
    Array<uint32> top;
    Array<uint32> indirection;
    Array<uint32> extinction;
    Array<uint32> emission;
    Array<uint32> scattering;
    // 할당자 값(indirection·raster tile·bottom — GPU 할당자 원소 0)이다.
    uint64 indirectionAllocated = 0;
    uint64 rasterTiles = 0;
    uint64 bottomAllocated = 0;
};

// GPU와 같은 단계로 참조 격자를 만든다(47.5f절 HV7b1): voxel 크기(view·볼륨 차례 min) → 할당(칸
// 번호 순) → raster tile(칸 번호 순) → 래스터(볼륨 순, tile 순 — 묶음 합·균질
// 합치기·할당·더하기)이다. origin은 격자 공간 원점(world)이다. bottom buffer는 원소 2·V라 시험은
// 메모리 설정을 작게 둔다. 오류: 빈 격자·jitter 켬(파란 잡음 텍스처는 GPU만 읽는다)
// InvalidArgument, 할당 실패.
ROCKS_RENDERER_API Result<void>
BuildHeterogeneousVolumeGridReference(const HeterogeneousVolumeVoxelGrid& grid, const Vec3d& origin,
                                      Span<const HeterogeneousVolumeGridReferenceView> views,
                                      Span<const HeterogeneousVolumeGridReferenceVolume> volumes,
                                      HeterogeneousVolumeGridReference& out) noexcept;

// 참조 격자의 world 점 소멸이다(셰이더 HeterogeneousVolumeGridExtinction — UE
// EvalExtinctionOutOfFrustum, 상수 보간): u = (P − min) ÷ 2E가 [0, 1] 밖이면 0, top 칸 =
// min(trunc(u·R), R − 1)이고 할당되지 않은 칸은 0이다.
ROCKS_RENDERER_API Vec3 SampleHeterogeneousVolumeGridReference(
    const HeterogeneousVolumeVoxelGrid& grid, const HeterogeneousVolumeGridReference& reference,
    const Vec3d& worldPosition) noexcept;

// 격자 광원·카메라 맵 행진 결과다: 압축 전 list(HeterogeneousVolumeAvsm.h — X world 거리, τ =
// T.x), 마지막 투과율, 행진한 step 수다.
struct HeterogeneousVolumeGridMarch {
    HeterogeneousVolumeAvsmList list;
    Vec3 transmittance{1.0f, 1.0f, 1.0f};
    uint32 steps = 0;
};

// 행진 설정이다(UE CalcShadowStepSize·RecalculateStepSize·AVSM 오차 문턱).
struct HeterogeneousVolumeGridMarchOptions {
    float stepSize = 2.0f;
    int32 maxStepCount = HeterogeneousVolumeDefaultMaxStepCount;
    float jitter = 0.0f;
    uint32 maxSampleCount = 8;
    bool compression = true;
    float absoluteErrorThreshold = 0.0f;
    float relativeErrorThreshold = 0.05f;
};

// world 광선(start, 단위 direction, 길이)의 격자 행진 참조다(셰이더
// HeterogeneousVolumeVoxelGridShadowMapCompute와 같은 식 — 47.5f절 HV7b1): 격자 box와 [0, 길이]
// 교차가 없으면 노드 하나 (0, 1)이다. 있으면 step Δ = max(stepSize, 0.01)(대각선 ÷ Δ > 최대 수면
// 대각선 ÷ 최대 수), 수 = max(ceil((t₁ − t₀) ÷ Δ), 1), 표본 t = min(t₀ + Δ(j + i), t₁)마다 T ×=
// exp(−σΔ), 첫 표본은 늘 넣고 다음부터 오차 문턱 둘을 넘으면 넣거나
// 바꾸고(HeterogeneousVolumeAvsm.h 규칙), 끝 노드는 (마지막 t, T.x)다.
ROCKS_RENDERER_API HeterogeneousVolumeGridMarch MarchHeterogeneousVolumeGridReference(
    const HeterogeneousVolumeVoxelGrid& grid, const HeterogeneousVolumeGridReference& reference,
    const Vec3d& start, const Vec3d& direction, double length,
    const HeterogeneousVolumeGridMarchOptions& options) noexcept;

// majorant 격자 참조다(47.5f절 HV7b2 — UE BuildMajorantVoxelGrid, 셰이더
// HeterogeneousVolumeVoxelGridMajorantCompute·…DownsampleCompute·…CopyCompute와 같은 식): out은
// MajorantCellCount()개다. majorant 켬이면 top 칸마다 그 칸 bottom voxel(indirection이면 할당된
// indirection 칸의 voxel 전부) 소멸 max축의 max(할당되지 않은 칸 0)이고, majorantMax면 4³ 묶음
// max 줄이기를 축 하나라도 > 1인 동안 반복해 마지막 값을 칸 0에 쓴다. 끔이면 0 하나다. 오류:
// 할당 실패.
ROCKS_RENDERER_API Result<void>
BuildHeterogeneousVolumeGridMajorantReference(const HeterogeneousVolumeVoxelGrid& grid,
                                              const HeterogeneousVolumeGridReference& reference,
                                              Array<float>& out) noexcept;

// 격자 계층 DDA 투과율 참조다(47.5f절 HV7b2 디버그 방식 0 — UE TraceOrthoVoxelGrid, 셰이더와 같은
// 식): world 광선(start, 단위 direction)의 [tMin, tMax]를 격자 box로 자르고 top 칸 → indirection
// 칸 → bottom voxel을 DDA로 걷는다(경계 보정 1e−4, 구간 가운데 칸, 방향 성분 0인 축은 경계 t =
// ∞). 구간 world 길이 = 비율 × world 길이, T ×= saturate(exp(−σ·길이))이고 어느 성분이든 T ≤
// 1e−4면 멈춘다. 교차가 없거나 빈 격자면 1이다.
ROCKS_RENDERER_API Vec3 TraceHeterogeneousVolumeGridReference(
    const HeterogeneousVolumeVoxelGrid& grid, const HeterogeneousVolumeGridReference& reference,
    const Vec3d& start, const Vec3d& direction, double tMin, double tMax) noexcept;

// 디버그 표본 행진 step이다(UE CalcStepSizeLocal): min축((2E ÷ (R_top·16)) ÷ |방향|).
ROCKS_RENDERER_API float
HeterogeneousVolumeVoxelGridDebugStepSize(const HeterogeneousVolumeVoxelGrid& grid,
                                          const Vec3d& direction) noexcept;

// 표본 행진 투과율 참조다(47.5f절 HV7b2 디버그 방식 1 — UE SampleBasedMarch): t = tMin부터 t <
// tMax이고 어느 성분이든 T > 1e−4인 동안 T ×= exp(−σ(start + direction·t)·step), t += step이다.
ROCKS_RENDERER_API Vec3 MarchHeterogeneousVolumeGridSamplesReference(
    const HeterogeneousVolumeVoxelGrid& grid, const HeterogeneousVolumeGridReference& reference,
    const Vec3d& start, const Vec3d& direction, double tMin, double tMax, float step) noexcept;

} // namespace rocks::render

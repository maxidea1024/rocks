#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Containers/Span.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/RenderReflectionCaptureDesc.h>
#include <Renderer/LightShadowRule.h>
#include <Renderer/ReflectionCaptureSlot.h>
#include <Renderer/ReflectionMixing.h>
#include <Renderer/RenderView.h>
#include <ShaderCore/ShaderParameterTypes.h>

// Forward+ light grid의 CPU 쪽이다(Docs/Design/Renderer 24.4절 RS1c1 — UE LightGridInjection.cpp·
// LightGridInjection.usf와 같은 식): Z 분포, 셀 크기와 bounds, 셀·광원 판정, GPU 광원 데이터 묶기,
// CPU 참조 grid(시험·self-test 대조).
//
// 사용 예(렌더러 — view마다):
//   ViewLightGrid grid(allocator);
//   BuildViewLightGrid(view, lights, table, settings, texelBufferElements, grid);
//   // grid.forwardLightData·grid.localCulling을 GPU에 올리고 grid.layout으로 CS를 돌린다.
namespace rocks::render {

class RenderLightTable;
struct ViewLights;

// GPU 광원 데이터의 광원당 float4 수다(24.4절 표, 26.7절 — 6: 그림자 칸 (첫 그림자 view 데이터의
// float4 위치 — 광원들 뒤에 붙는다, 그림자 view 수(0이면 그림자 없음, 음수면 가상 그림자), 해상도
// fade alpha, sharpen 배율), 32.14절 RS9e — 7: (rect barn door cos, 길이, IES slice(없으면 −1),
// 광원 함수 번호(없으면 0)), 8: rect source texture atlas (UV offset, UV scale) — directional은
// (물체별 그림자 수(53.3절), 화소별 대기 투과율 기록의 float4 위치(53.6절 — 없으면 0), 0,
// 0)), 34.2절 RS10e1 — 9: contact shadow (길이 — WS면 음수, 시전 세기, 비시전 세기, 평가 대상 1·0 +
// 2 × (광선 추적 그림자 마스크의 층 + 1) — RayShadowLights.h PackRayShadowCell)), 40.5a절 VF1 — 10:
// 볼륨 안개 (산란 배율, HV 그림자 기록의 float4 위치(47.5e절 HV6a — 없으면 −1), 0, 0).
inline constexpr uint32 ForwardLightFloat4Count = 11;
// 광원 데이터 칸 10.y의 HV 그림자 없음 표지다(47.5e절 HV6a).
inline constexpr float ForwardLightNoHeterogeneousVolumeShadow = -1.0f;
// 광원 데이터 칸 7의 IES slice 없음 표지(UE IESAtlasIndex INDEX_NONE)다.
inline constexpr float ForwardLightNoIesSlice = -1.0f;
// 판정 데이터 칸 1의 w가 이 값이면 rect light다(32.14절 RS9e2b — 축은 비추는 방향, 셀이 광원 면
// 뒤 반공간이면 뺀다 — UE LightGridInjection REFINE_RECTLIGHT_BOUNDS).
inline constexpr double LightGridRectLightMarker = -1.0;
// grid 버퍼(R32Uint)의 셀 머리 uint 수(시작, 개수 | 넘침 bit)와 넘침 bit다(24.4절 RS1c2 — 머리
// 2·셀 수 뒤에 index 목록).
inline constexpr uint32 LightGridHeaderUints = 2;
inline constexpr uint32 LightGridOverflowBit = 1u << 31;
// 판정용 local 광원 데이터의 광원당 float4 수다((view 위치, 반경), (원뿔 축, tan)).
inline constexpr uint32 LightCullingFloat4Count = 2;
// GPU 광원 데이터 칸 2의 w는 정수 값 float(종류 + 이 배수 × lighting channel 비트)다 — 셰이더가
// uint로 바꿔 bit 0–1 종류, bit 2–4 channel로 읽는다(denormal asfloat 회피 — 24.4절).
inline constexpr uint32 ForwardLightChannelScale = 4;
// GPU 광원 데이터 칸 5의 z는 정수 값 float 표지다(Renderer 32.6.19절): bit 0 동적 그림자(UE
// ShadowedBits), bit 1 투과(UE Transmission() — 그림자 광원만).
inline constexpr uint32 ForwardLightFlagShadows = 1u << 0;
inline constexpr uint32 ForwardLightFlagTransmission = 1u << 1;
// 볼륨 안개 그림자(UE bCastVolumetricShadow — 40.5a절 VF1)다.
inline constexpr uint32 ForwardLightFlagVolumetricShadow = 1u << 2;
// 구운 그림자 mask를 쓰는 광원의 채널 표지 넷(bit 3–6)의 첫 bit다(30.6.6절 RS7e2b). mask를 쓰지
// 않으면 모두 0이다.
inline constexpr uint32 ForwardLightStaticShadowShift = 3;
// 구운 물체만 그린 그림자 view가 동적 그림자 view 바로 뒤에 같은 수만큼 있다(local만 — 30.6.6절
// RS7e2c). 구운 mask가 없는 화소가 읽는다. 렌더러가 그림자 view를 붙일 때 켠다.
inline constexpr uint32 ForwardLightFlagStaticCasters = 1u << 7;
// 그림자가 구운 mask뿐이다(동적 그림자 없음 — UE ShadowedBits 1). contact shadow와 광선 추적
// 그림자를 추적하지 않는다. light grid를 만들 때 켠다.
inline constexpr uint32 ForwardLightFlagMaskOnly = 1u << 8;
// 광원 데이터에서 위 표지들이 있는 칸이다(z 성분).
inline constexpr uint32 ForwardLightFlagsRow = 5;
// 광원 데이터에서 그림자 자료가 있는 칸이다. y가 0 이상이면 그림자 view의 수이고, 음수면 −(가상
// 그림자의 첫 맵 번호 + 1)이다(Docs/Design/VirtualShadows 2.4절). 한 광원이 둘을 함께 쓰지 않는다.
inline constexpr uint32 ForwardLightShadowRow = 6;
// 광원 데이터에서 contact shadow 자료가 있는 칸이다. w의 bit 0은 contact shadow를 평가하는가이고,
// 그 위는 광선 추적 그림자 마스크의 층 + 1이다(0이면 없음 — Docs/Design/RayScene 7.2절).
inline constexpr uint32 ForwardLightContactRow = 9;

// 가상 그림자를 쓰는 광원의 ForwardLightShadowRow의 y다. float가 정확히 담는 2^24보다 작은 번호여야
// 한다.
//
// 사용 예:
//   cells[ForwardLightShadowRow].y = ForwardLightVirtualShadowValue(maps.FirstReadMap(light));
constexpr float ForwardLightVirtualShadowValue(uint32 firstMap) noexcept {
    return -static_cast<float>(firstMap + 1);
}
// CPU 참조 판정의 상대 여유다(GPU float 경계 차이 — 24.4절).
inline constexpr double LightGridReferenceMargin = 1.0 / 65536.0;
// 역반경의 반경 하한이다(UE 1/max(1e-5, R)).
inline constexpr double ForwardLightMinRadius = 1e-5;

// light grid 기본값과 UE 상수다(UE LightGridInjection.cpp·RenderUtils.h).
inline constexpr uint32 LightGridDefaultPixelSize = 64;
inline constexpr uint32 LightGridDefaultSizeZ = 32;
inline constexpr uint32 LightGridDefaultMaxLightsPerCell = 32;
inline constexpr uint32 LightGridDefaultMaxReflectionCapturesPerCell = 8;
// 반사 capture 셰이딩 데이터 float4 수(30.3절 RS7b3 — UE FReflectionCaptureShaderData)다.
inline constexpr uint32 ReflectionCaptureDataFloat4Count = 7;
// capture slot 평균 밝기 한 행의 slot 수와, 내용이 없는 slot의 값이다(30.6.8절 RS7e3 — 셰이더
// Lighting/ReflectionCaptures.rsh는 음수 slot을 평균에 넣지 않는다).
inline constexpr uint32 ReflectionCaptureBrightnessPerRow = 4;
inline constexpr float ReflectionCaptureEmptyBrightness = -1.0f;
// UE UE_OLD_HALF_WORLD_MAX / 5(cm)다. CVar가 float이라 float로 정확한 값을 둔다.
inline constexpr double LightCullingDefaultMaxDistance = 1048576.0f / 5.0f;
// near 앞 여유(cm — UE NearOffset .095·100)와 분포 배율(UE DepthDistributionScale)이다.
inline constexpr double LightGridNearOffset = 9.5;
inline constexpr double LightGridDepthDistributionScale = 4.05;
// 가장 먼 광원 거리의 하한(cm)과 먼 평면 여유(cm)다(UE FurthestLight = 1000, FarPlane + 10).
inline constexpr double LightGridFurthestLightMinimum = 1000.0;
inline constexpr double LightGridFarPadding = 10.0;
// 마지막 단의 먼 깊이(cm — UE ComputeCellNearViewDepthFromZSlice)다.
inline constexpr double LightGridLastSliceDepth = 2000000.0;
// spot 원뿔 판정을 하는 각 상한이다(UE GetTanRadAngleOrZero — π/2.001 이상이면 판정 없음).
inline constexpr double LightGridAcuteConeLimitDivisor = 2.001;

// light grid 설정이다(render.light_grid.* — RendererSettings가 읽는다).
struct LightGridSettings {
    uint32 pixelSize = LightGridDefaultPixelSize;
    uint32 sizeZ = LightGridDefaultSizeZ;
    uint32 maxLightsPerCell = LightGridDefaultMaxLightsPerCell;
    // 셀당 반사 capture 목록 용량(30.3절 RS7b3 — UE MaxCulledLightsPerCell와 같은 몫)이다.
    uint32 maxReflectionCapturesPerCell = LightGridDefaultMaxReflectionCapturesPerCell;
    double maxCullingDistance = LightCullingDefaultMaxDistance;
    // contact shadow 설정(34.2절 RS10e1 — UE r.ContactShadows 기본 1)이다. 끄면 광원 데이터 칸 9가
    // 길이 0·세기 1·0이다(평가 대상 표지는 그대로 — UE도 원본 길이로 묶음을 정한다).
    bool contactShadows = true;
    // 굽지 않은 정적 광원의 미리 보기 그림자(30.6.6절 RS7e2 — ShadowSettings::unbuilt와 같은 값)다.
    // 광원의 그림자 표지를 정한다.
    UnbuiltShadowSettings unbuiltShadows{};
    // 이 view가 구운 그림자 mask를 읽는가다(StaticShadowCaps.h ReadsStaticShadows — 렌더러가
    // view마다 채운다).
    bool readsStaticShadows = false;
    // 반사 capture와 구운 조명을 섞는 계수(30.6.8절 RS7e3)다. 광원 데이터의 capture 행 바로 뒤에 한
    // 행으로 둔다. 렌더러가 view마다 채운다.
    ReflectionMixing reflectionMixing{};
    // 평균 밝기 행을 둘 capture slot 수다. 구운 조명이 없는 view는 0이고 행을 두지 않는다.
    uint32 reflectionCaptureSlots = 0;
};

// slice = log2(z·b + o)·s다(UE CalculateGridZParams).
struct LightGridZParams {
    double b = 0.0;
    double o = 1.0;
    double s = LightGridDepthDistributionScale;
};

// UE GetLightGridZParams(near, far)다(단 수 인자 = sizeZ − 1 — 마지막 단은 먼 곳 전부).
ROCKS_RENDERER_API LightGridZParams CalculateLightGridZParams(double nearPlane, double farPlane,
                                                              uint32 sizeZ) noexcept;

// 셀 격자 모양이다.
struct LightGridLayout {
    uint32 sizeX = 1;
    uint32 sizeY = 1;
    uint32 sizeZ = 1;
    uint32 pixelSize = LightGridDefaultPixelSize;
    LightGridZParams zParams;
    double nearPlane = 0.0;
    // 목록 용량(셀 index 총 수 — grid 버퍼에서 머리 뒤)이다.
    uint32 listCapacity = 0;
    // 셀 머리 벌 수(1 = 광원만, 2 = 반사 capture 머리가 뒤에 한 벌 더 — 30.3절 RS7b3, UE
    // GetCulledReflectionCapturesGridHeader)다.
    uint32 headerSets = 1;

    // grid 버퍼 원소 수(머리 + 목록)다.
    uint32 GridElements() const noexcept {
        return VirtualCellCount() * LightGridHeaderUints + listCapacity;
    }

    uint32 CellCount() const noexcept {
        return sizeX * sizeY * sizeZ;
    }

    // 머리 수(셀 × headerSets — 가상 셀 c ≥ 셀 수는 셀 c − 셀 수의 반사 capture 목록)다.
    uint32 VirtualCellCount() const noexcept {
        return CellCount() * headerSets;
    }

    // UE ComputeLightGridCellIndex다.
    uint32 CellIndex(uint32 x, uint32 y, uint32 z) const noexcept {
        return (z * sizeY + y) * sizeX + x;
    }
};

// 단 slice의 가까운 깊이(cm)다(UE ComputeCellNearViewDepthFromZSlice — 0단은 near, sizeZ는
// LightGridLastSliceDepth).
ROCKS_RENDERER_API double LightGridSliceDepth(const LightGridLayout& layout, uint32 slice) noexcept;

// 깊이의 단이다(UE ComputeLightGridCellCoordinate의 z — [0, sizeZ − 1]).
ROCKS_RENDERER_API uint32 LightGridSliceFromDepth(const LightGridLayout& layout,
                                                  double depth) noexcept;

// view 공간 셀 AABB다(UE FCellBounds의 중심·반 크기).
struct LightGridCellBounds {
    Vec3d center;
    Vec3d extent;
};

// 셀 (x, y, z)의 view 공간 bounds다(UE ComputeCellBounds — 타일 네 모서리를 가까운·먼 깊이에서
// clipToView로 되돌린 xy 범위와 z 범위).
ROCKS_RENDERER_API LightGridCellBounds ComputeLightGridCellBounds(const RenderView& view,
                                                                  const LightGridLayout& layout,
                                                                  uint32 x, uint32 y,
                                                                  uint32 z) noexcept;

// 판정용 local 광원이다(view 공간).
struct LightGridLight {
    Vec3d viewPosition;
    double radius = 0.0;
    // spot·rect가 비추는 방향(view 공간 단위)과 tan(outer) — 0이면 원뿔 판정 없음(point·둔각),
    // LightGridRectLightMarker면 rect 면 뒤 반공간 판정이다.
    Vec3d viewAxis{0.0, 0.0, 1.0};
    double tanConeAngle = 0.0;
};

// 셀과 광원이 겹치는가다(UE OverlapsLight — 구 vs AABB 거리² < R², spot은 원뿔 분리 평면 근사).
// relativeMargin > 0이면 ε = relativeMargin·max(|광원 위치|, 반경, |셀 중심| + |셀 반 크기|)만큼
// 엄격하게 본다(구 반경 − ε, 원뿔 분리 거리 > 반 크기 투영 − ε — CPU 참조, 24.4절).
ROCKS_RENDERER_API bool LightGridOverlapsLight(const LightGridCellBounds& cell,
                                               const LightGridLight& light,
                                               double relativeMargin = 0.0) noexcept;

// view 하나의 light grid 입력이다(렌더러가 view마다 채운다 — RenderViewResult::lightGrid).
struct ViewLightGrid {
    explicit ViewLightGrid(Allocator& allocator) noexcept
        : forwardLightData(allocator), localCulling(allocator), localLights(allocator),
          captureLights(allocator) {
    }

    LightGridLayout layout;
    // directional 다음 local 순의 GPU 광원 데이터(광원당 ForwardLightFloat4Count)다.
    Array<shader::ShaderFloat4> forwardLightData;
    // local 광원의 판정 데이터(광원당 LightCullingFloat4Count)다.
    Array<shader::ShaderFloat4> localCulling;
    // 같은 판정 데이터의 double 값이다(CPU 참조).
    Array<LightGridLight> localLights;
    uint32 directionalCount = 0;
    uint32 localCount = 0;
    // 장치 상한에 맞추려 pixel size를 올렸는가다(렌더러가 Warning 한 번).
    bool pixelSizeRaised = false;
    // 장치 typed buffer·셀 목록 2³² 상한으로 잘라낸 local 광원 수다(렌더러가 Warning 한 번
    // — 24.4절).
    uint32 droppedLocal = 0;
    // 가장 먼 광원 view 깊이(cm — z + 반경의 최대, 하한 LightGridFurthestLightMinimum)다.
    double furthestLight = LightGridFurthestLightMinimum;
    // 반사 capture(30.3절 RS7b3): grid 판정 구(view 위치·영향 반경 — culling 항목은 local 뒤), 수,
    // 셰이딩 데이터의 forwardLightData 시작(float4 번호), 한도로 뺀 수다.
    Array<LightGridLight> captureLights;
    uint32 captureCount = 0;
    uint32 captureDataStart = 0;
    uint32 droppedCaptures = 0;
    // capture slot마다의 평균 밝기 행의 시작(float4 번호)과 행 수다(한 행에 slot 넷 — 30.6.8절
    // RS7e3). CPU는 "빈 slot"(ReflectionCaptureEmptyBrightness)으로 채우고, 렌더러 GPU가 장면의
    // 평균 버퍼를 이 자리에 복사한다. 구운 조명이나 capture가 없는 view는 0행이다.
    uint32 reflectionBrightnessStart = 0;
    uint32 reflectionBrightnessRows = 0;
    // sky light 조도 여덟 행의 시작(float4 번호 — captureDataStart 바로 앞, 30.6.12절)이다. CPU는
    // 0으로 채우고, 구운 조명이 있는 view는 렌더러 GPU가 조도 텍스처의 값을 이 자리에
    // 복사한다(AddSkyIrradianceUploadPass).
    uint32 skyIrradianceStart = 0;
};

// view의 light grid 입력을 만든다(24.4절): 광원 데이터 묶기(directional 먼저), 판정 데이터, 먼
// 평면과 Z 분포, 셀 크기, 목록 용량 = min(셀 수 × maxLightsPerCell, texelBufferElements − 2·셀 수).
// 3·셀 수가 상한을 넘으면 pixel size를 두 배씩 올린다(pixelSizeRaised). out을 비우고 채운다. 오류:
// 할당 실패.
ROCKS_RENDERER_API Result<void> BuildViewLightGrid(const RenderView& view, const ViewLights& lights,
                                                   const RenderLightTable& table,
                                                   const LightGridSettings& settings,
                                                   uint32 texelBufferElements,
                                                   ViewLightGrid& out) noexcept;

// 반사 capture를 함께 담는다(30.3절 RS7b3): captures·captureSlots(slot과 fade — 53.9절)는 셰이딩
// 순서(정렬 — 먼저가 위, 같은 길이)다. capture 데이터(7 float4 — PackReflectionCaptureData)를 local
// 광원 데이터 뒤에 붙이고, 판정 구를 local 판정 뒤에 붙이며, capture가 있으면 머리를 두 벌로 하고
// grid 먼 평면에 capture 거리(UE FurthestReflectionCaptureDistance)를 넣는다. 장치 typed buffer
// 한도를 넘는 capture는 뒤에서 뺀다.
ROCKS_RENDERER_API Result<void>
BuildViewLightGrid(const RenderView& view, const ViewLights& lights, const RenderLightTable& table,
                   Span<const RenderReflectionCaptureDesc> captures,
                   Span<const ReflectionCaptureSlotUse> captureSlots,
                   const LightGridSettings& settings, uint32 texelBufferElements,
                   ViewLightGrid& out) noexcept;

// capture 셰이딩 데이터 7 float4다(30.3절): (카메라 상대 위치, 반경), (밝기, slot, shape, fade),
// worldToBox 세 행(xyz, 0), (boxScales, 전환 거리), (captureOffset, 섞기). 섞기는 0 = 없음, 아니면
// (옛 slot + 1) + 새 내용 비율이다(53.9절).
ROCKS_RENDERER_API void PackReflectionCaptureData(const RenderReflectionCaptureDesc& desc,
                                                  const ReflectionCaptureSlotUse& use,
                                                  const Vec3d& cameraLocation,
                                                  shader::ShaderFloat4* out) noexcept;

// GPU 셀 bounds 투영 계수다(24.4절 — 축마다 view = ndc·(z·a + b) + (z·c + d), 행 벡터 viewToClip
// P에서 a = P23/P00, b = P33/P00, c = −P20/P00, d = −P30/P00, y는 P11·P21·P31).
// off-center·jitter·직교 이동 항을 담는다(x·y 섞임 항이 없다는 전제).
struct LightGridAxisProjection {
    double a = 0.0;
    double b = 0.0;
    double c = 0.0;
    double d = 0.0;
};

struct LightGridProjection {
    LightGridAxisProjection x;
    LightGridAxisProjection y;
};

ROCKS_RENDERER_API LightGridProjection LightGridProjectionOf(const RenderView& view) noexcept;

// GPU 광원 데이터 한 광원(ForwardLightFloat4Count개)을 묶는다(24.4절 표 — 위치는 카메라 상대).
// contactShadows는 LightGridSettings::contactShadows다.
ROCKS_RENDERER_API void PackForwardLightData(const RenderLightDesc& desc,
                                             const Vec3d& cameraLocation, shader::ShaderFloat4* out,
                                             bool contactShadows = true) noexcept;

// contact shadow 평가 대상 광원인가다(34.2절 RS10e1 — UE가 clustered 묶음에서 빼는 광원,
// LightRendering.cpp:1492–1499: directional, 동적 그림자, 원본 길이 > 0). Rocks 광원 함수는 모두
// atlas라 그 조건은 없다.
ROCKS_RENDERER_API bool ContactShadowEligible(const RenderLightDesc& desc) noexcept;

// CPU 참조 grid다(셀마다 개수와 시작, local index 목록 — 셀 순·광원 순). 넘침 처리는 하지 않는다
// (용량과 무관한 전체 목록). 오류: 할당 실패.
struct LightGridReference {
    explicit LightGridReference(Allocator& allocator) noexcept
        : counts(allocator), starts(allocator), indices(allocator) {
    }

    Array<uint32> counts;
    Array<uint32> starts;
    Array<uint32> indices;
};

ROCKS_RENDERER_API Result<void> BuildLightGridReference(const RenderView& view,
                                                        const ViewLightGrid& grid,
                                                        double relativeMargin,
                                                        LightGridReference& out) noexcept;

} // namespace rocks::render

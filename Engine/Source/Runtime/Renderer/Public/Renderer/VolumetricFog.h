#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <RenderData/RenderLightDesc.h>
#include <Renderer/VolumetricFogGrid.h>
#include <RendererShaders/RendererShaderParameters.h>

// 볼륨 안개 view 값·상수·CPU 참조다(Docs/Design/Renderer 40.5b절 VF2 — UE VolumetricFog.cpp·
// VolumetricFog.usf). 셰이더(/Engine/Private/Fog/VolumetricFog.rsf)와 같은 식이다.
//
// 사용 예(렌더러 — view마다):
//   view.volumetricFog = ComputeVolumetricFogView(fog, settings, renderView);
//   ApplyVolumetricFogConstants(fog, settings, view.volumetricFog, skyIntensity,
//   view.fogConstants);
namespace rocks::render {

struct RenderView;

// view의 볼륨 안개다. enabled가 거짓이면 다른 값은 읽지 않는다.
struct VolumetricFogView {
    bool enabled = false;
    IntVec3 grid;
    uint32 pixelSize = 0;
    // Z 분포 (B, O, S)와 근·원평면(cm)이다.
    Vec3d zParams;
    double nearPlane = 0.0;
    double farPlane = 0.0;
};

// 볼륨 안개를 그리는가와 격자다(UE ShouldRenderVolumetricFog — 안개 있음 ∧ 볼륨 켬 ∧ 거리 > 0 ∧
// 설정 켬, 격자는 render 크기 기준). 근평면은 max(view 근평면, 시작 거리)다.
ROCKS_RENDERER_API VolumetricFogView ComputeVolumetricFogView(const RenderHeightFogDesc& fog,
                                                              const VolumetricFogSettings& settings,
                                                              const RenderView& view) noexcept;

// 안개 상수의 볼륨 안개 칸을 채운다(꺼졌으면 적용 표지 0).
ROCKS_RENDERER_API void ApplyVolumetricFogConstants(const RenderHeightFogDesc& fog,
                                                    const VolumetricFogSettings& settings,
                                                    const VolumetricFogView& volume,
                                                    float skyVolumetricScatteringIntensity,
                                                    HeightFogConstants& constants) noexcept;

// 시간 재투영 상수(40.5c절 VF3)다: 깊이 제약 offset·문턱(slice — UE
// r.VolumetricFog.GridCenterOffsetFromDepthBuffer 0.5·OffsetThresholdToAcceptDepthBufferOffset 1)과
// jitter frame 순환(UE FrameNumber & 1023), Halton 밑이다.
inline constexpr float VolumetricFogGridCenterOffsetFromDepth = 0.5f;
inline constexpr float VolumetricFogDepthOffsetThreshold = 1.0f;
inline constexpr uint32 VolumetricFogJitterFrameMask = 1023;
inline constexpr uint32 VolumetricFogJitterBaseX = 2;
inline constexpr uint32 VolumetricFogJitterBaseY = 3;
inline constexpr uint32 VolumetricFogJitterBaseZ = 5;

// 표본 sampleIndex의 셀 안 위치(0–1)다(UE VolumetricFogTemporalRandom): jitter면
// Halton((frame − sampleIndex) & 1023, 2·3·5), 아니면 (0.5, 0.5, 0.5)다.
// 예: VolumetricFogJitterOffset(1, 0, true) = (0.5, 1/3, 0.2).
ROCKS_RENDERER_API Vec3d VolumetricFogJitterOffset(uint32 frame, uint32 sampleIndex,
                                                   bool jitter) noexcept;

// view 하나의 지난 프레임 볼륨 안개 history 값이다(없으면 present 거짓).
struct VolumetricFogHistoryState {
    bool present = false;
    IntVec3 grid;
    Vec3d zParams;
    float preExposure = 1.0f;
};

// history를 이어 쓰는가다(40.5c절 — UE bTemporalHistoryIsValid): 시간 재투영 켬 ∧ 이번 볼륨 켬 ∧
// view history reset 아님 ∧ history 있음 ∧ 격자·Z 분포가 같음.
ROCKS_RENDERER_API bool
VolumetricFogHistoryUsable(const VolumetricFogSettings& settings, const VolumetricFogView& volume,
                           bool historyReset, const VolumetricFogHistoryState& history) noexcept;

// 안개 상수의 시간 칸을 채운다(볼륨이 켜졌을 때만 부른다): jitter 없는 clip → translated world
// 행렬, (view frameIndex, supersample 수 — 시간 재투영 켬이면 설정 snap 값, 아니면 1, 표지),
// (history 가중치 — 쓰지 않으면 0, 노출 비, 깊이 제약 offset·문턱), 화면 덮음 UV 비다. 이전 프레임
// clip은 셰이더가 View 상수(이전 jitter 없는 행렬·카메라 위치)로 만든다.
ROCKS_RENDERER_API void ApplyVolumetricFogTemporalConstants(
    const VolumetricFogSettings& settings, const VolumetricFogView& volume, const RenderView& view,
    bool historyUsable, float historyPreExposure, bool prevConservativeDepth,
    HeightFogConstants& constants) noexcept;

// Henyey–Greenstein 위상이다(UE HenyeyGreensteinPhase: (1 − g²)/(4π(1 + g² + 2g·cosθ)^1.5)).
ROCKS_RENDERER_API double VolumetricFogPhase(double g, double cosTheta) noexcept;

// height fog 매질의 소멸 계수(1/cm)다(UE MaterialSetupCS: Σ 밀도ᵢ·2^(−falloffᵢ·(z − 높이ᵢ)) × 0.5 ×
// 소멸 배율).
ROCKS_RENDERER_API double VolumetricFogExtinction(const RenderHeightFogDesc& fog,
                                                  double worldZ) noexcept;

// CPU 참조 한 화면 열 입력이다: 카메라 위치, 열 방향(단위), view 전방과의 cos, directional 광원
// 하나(색 × volumetric 배율, 광원 쪽 단위 벡터 — 그림자 없음), 발광 포함 여부.
struct VolumetricFogColumnInputs {
    Vec3d cameraLocation;
    Vec3d rayDirection;
    double cosToForward = 1.0;
    Vec3d lightColor;
    Vec3d toLight;
    bool emissive = true;
};

// 한 열의 (내산란 rgb, 투과율)을 원평면까지 적분한다(UE FinalIntegrationCS — froxel 중심 표본, 노출
// 전 배율 없음).
ROCKS_RENDERER_API Vec4d
EvaluateVolumetricFogColumn(const RenderHeightFogDesc& fog, const VolumetricFogView& volume,
                            const VolumetricFogColumnInputs& inputs) noexcept;

// 한 열의 적분 값을 view 깊이 viewDepth(cm — 수신점의 view 전방 성분)에서 읽는다. 적용 셰이더
// (CombineVolumetricFog)처럼 slice 좌표 − 0.5에서 이웃 두 slice 누적 값을 선형 보간하고 양 끝은
// 자른다(원평면 너머는 마지막 slice — EvaluateVolumetricFogColumn과 같다).
// 예: 투명 판(view 깊이 600 cm)이 받는 볼륨 안개 — EvaluateVolumetricFogColumnAtDepth(fog, volume,
// inputs, 600.0).
ROCKS_RENDERER_API Vec4d EvaluateVolumetricFogColumnAtDepth(const RenderHeightFogDesc& fog,
                                                            const VolumetricFogView& volume,
                                                            const VolumetricFogColumnInputs& inputs,
                                                            double viewDepth) noexcept;

} // namespace rocks::render

#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>

// 볼륨 안개 froxel 격자다(Docs/Design/Renderer 40.5a절 VF1 — UE FroxelGridUtils.cpp:20–31,
// RenderUtils.h:721–740, Common.ush:2427–2441). XY는 화면을 grid pixel 크기로 나누고, Z는 로그
// 분포(slice = log2(z·B + O)·S)다.
//
// 사용 예(렌더러 — view마다):
//   const IntVec3 grid = VolumetricFogGridSize(renderSize, settings.gridPixelSize,
//                                                 settings.gridSizeZ,
//                                                 VolumetricFogMaxGridDimension);
//   const Vec3d zParams = VolumetricFogGridZParams(near, fog.volumetricFogDistance, grid.z,
//                                                  settings.depthDistributionScale);
//   const double slice = VolumetricFogZSliceFromDepth(depth, zParams);
namespace rocks::render {

// 기본값·상한(UE r.VolumetricFog.* 기본 — VolumetricFog.cpp:110–165)이다. 격자는 품질 묶음
// quality.shadow의 기본 등급이다(UE ShadowQuality@3 — VirtualShadows 13.5절).
inline constexpr uint32 VolumetricFogDefaultGridPixelSize = 8;
inline constexpr uint32 VolumetricFogDefaultGridSizeZ = 128;
inline constexpr uint32 VolumetricFogMaxGridSizeZ = 256;
inline constexpr float VolumetricFogDefaultDepthDistributionScale = 32.0f;
inline constexpr float VolumetricFogDefaultHistoryWeight = 0.9f;
inline constexpr uint32 VolumetricFogDefaultHistoryMissSupersampleCount = 4;
// 3D 텍스처 한 변 상한(UE GMaxVolumeTextureDimensions 2048)이다.
inline constexpr int32 VolumetricFogMaxGridDimension = 2048;
// Z 분포 근평면 offset(cm — UE NearOffset .095 × 100)이다.
inline constexpr double VolumetricFogNearOffset = 9.5;
// 깊이 제약 기본값(slice — UE r.VolumetricFog.GridCenterOffsetFromDepthBuffer 0.5·
// OffsetThresholdToAcceptDepthBufferOffset 1)과 적분 결과 필터 품질 상한(UE
// r.VolumetricFog.Filtering.Quality — 0 삼선형·1 bicubic·2 tricubic)이다(Renderer 43.5g절 BW6a).
inline constexpr float VolumetricFogGridCenterOffsetFromDepth = 0.5f;
inline constexpr float VolumetricFogDepthOffsetThreshold = 1.0f;
inline constexpr uint32 VolumetricFogMaxFilteringQuality = 2;

// 볼륨 안개 설정(render.volumetric_fog.*)이다.
struct VolumetricFogSettings {
    bool enabled = true;
    uint32 gridPixelSize = VolumetricFogDefaultGridPixelSize;
    uint32 gridSizeZ = VolumetricFogDefaultGridSizeZ;
    float depthDistributionScale = VolumetricFogDefaultDepthDistributionScale;
    bool temporalReprojection = true;
    bool jitter = true;
    float historyWeight = VolumetricFogDefaultHistoryWeight;
    uint32 historyMissSupersampleCount = VolumetricFogDefaultHistoryMissSupersampleCount;
    float inverseSquaredLightDistanceBiasScale = 1.0f;
    bool emissive = true;
    bool conservativeDepth = true;
    // 표본을 장면 깊이 slice − 이 값 앞으로 당기는 offset(slice — 음수면 깊이 제약 끔)과 당김을
    // 받아들이는 slice 차 상한이다(43.5g절 BW6a — UE 첫 층만).
    float gridCenterOffsetFromDepth = VolumetricFogGridCenterOffsetFromDepth;
    float offsetThresholdToAcceptDepthOffset = VolumetricFogDepthOffsetThreshold;
    // 높이 안개 pass의 적분 결과 필터(0 삼선형·1 bicubic·2 tricubic — 반사·sky capture view는 0)다.
    uint32 filteringQuality = 0;
};

// history miss supersample 수를 1·4·8·16으로 맞춘다(UE VolumetricFog.cpp:289–305 — 넘으면 16).
ROCKS_RENDERER_API uint32 SnapVolumetricFogSupersampleCount(uint32 count) noexcept;

// froxel 격자 크기다. XY는 ceil(크기 / pixel)이고, maxDimension을 넘으면 pixel 크기를 1씩
// 키운다(UE). pixel 크기·Z가 0이면 0 크기다.
ROCKS_RENDERER_API IntVec3 VolumetricFogGridSize(IntVec2 renderSize, uint32 pixelSize, uint32 sizeZ,
                                                 int32 maxDimension) noexcept;

// 실제로 쓴 grid pixel 크기다(VolumetricFogGridSize가 키운 값).
ROCKS_RENDERER_API uint32 VolumetricFogEffectivePixelSize(IntVec2 renderSize, uint32 pixelSize,
                                                          int32 maxDimension) noexcept;

// Z 분포 (B, O, S)다: N = near + 9.5, O = (F − N·2^(Z/S))/(F − N), B = (1 − O)/N(UE
// GetVolumetricFogGridZParams). far ≤ N이면 far = N + 1로 본다.
ROCKS_RENDERER_API Vec3d VolumetricFogGridZParams(double nearPlane, double farPlane, uint32 sizeZ,
                                                  double scale) noexcept;

// view 깊이(cm) → slice(실수)다: log2(z·B + O)·S(UE ComputeZSliceFromDepth).
ROCKS_RENDERER_API double VolumetricFogZSliceFromDepth(double depth, const Vec3d& zParams) noexcept;

// slice → view 깊이다: (2^(slice/S) − O)/B(UE ComputeDepthFromZSlice).
ROCKS_RENDERER_API double VolumetricFogDepthFromZSlice(double slice, const Vec3d& zParams) noexcept;

} // namespace rocks::render

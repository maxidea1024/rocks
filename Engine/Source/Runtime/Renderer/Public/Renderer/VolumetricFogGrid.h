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

// 기본값·상한(UE r.VolumetricFog.* 기본 — VolumetricFog.cpp:110–165)이다.
inline constexpr uint32 VolumetricFogDefaultGridPixelSize = 16;
inline constexpr uint32 VolumetricFogDefaultGridSizeZ = 64;
inline constexpr uint32 VolumetricFogMaxGridSizeZ = 256;
inline constexpr float VolumetricFogDefaultDepthDistributionScale = 32.0f;
inline constexpr float VolumetricFogDefaultHistoryWeight = 0.9f;
inline constexpr uint32 VolumetricFogDefaultHistoryMissSupersampleCount = 4;
// 3D 텍스처 한 변 상한(UE GMaxVolumeTextureDimensions 2048)이다.
inline constexpr int32 VolumetricFogMaxGridDimension = 2048;
// Z 분포 근평면 offset(cm — UE NearOffset .095 × 100)이다.
inline constexpr double VolumetricFogNearOffset = 9.5;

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

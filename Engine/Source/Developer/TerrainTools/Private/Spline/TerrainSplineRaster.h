#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>
#include <Terrain/Splines/TerrainSplineCurvePoint.h>
#include <TerrainTools/Edit/TerrainVertexRect.h>

namespace rocks {

struct TerrainSplineModulation;

// 땅을 바꾸는 점의 단면 수의 하한이다(UE). 하나면 이어진 segment가 모두 덮는다.
inline constexpr usize TerrainSplineMinPointSides = 2;

// spline layer의 높이 평면 셋이다. 모두 사각형의 정점 수만큼, 행 우선이다.
struct TerrainSplineHeightPlanes {
    // spline만의 높이다. 비운 값은 32768이다.
    Span<uint16> heights;
    // 아래 결과가 남는 비율이다(상위 14 bit). 비운 값은 0xFFFC다.
    Span<uint16> remaining;
    // 섞기 마커다(TerrainAlphaCodec::FlagMin이 내림, FlagMax가 올림). 비운 값은 0이다.
    Span<uint8> flags;
};

// spline component 좌표의 점들을 지형 정점 좌표로 옮긴다(UE ApplySplinesInternal). x와 y는 정점
// 단위, z는 16 bit 높이 단위다(로컬 높이 × 128 + 32768, 자르지 않는다). 가운데의 z도 그렇다.
ROCKS_TERRAINTOOLS_API void MoveTerrainSplinePoints(Span<TerrainSplineCurvePoint> points,
                                                    const Mat4d& toTerrain) noexcept;

// 자리 하나를 같은 규칙으로 옮긴 것이다.
Vec3d MoveTerrainSplineLocation(const Vec3d& location, const Mat4d& toTerrain) noexcept;

// segment 하나의 높이를 rect의 평면에 섞는다(UE RasterizeSegmentHeight, spline 전용 layer 갈래).
// points는 MoveTerrainSplinePoints를 거친 것이다. raises와 lowers가 모두 거짓이면 아무것도 하지
// 않는다.
ROCKS_TERRAINTOOLS_API void
RasterizeTerrainSplineHeights(Span<const TerrainSplineCurvePoint> points, bool raises, bool lowers,
                              const TerrainVertexRect& rect,
                              const TerrainSplineHeightPlanes& planes) noexcept;

// 점 하나의 높이를 rect의 평면에 섞는다(8.13.2절 — UE RasterizeControlPointHeights). sides는 점의
// 단면들(TerrainSplineShape::PointSides)이고 center는 점의 자리다. 둘 다 지형 정점 좌표로 옮긴
// 것이다. 단면이 둘보다 적거나 raises와 lowers가 모두 거짓이면 아무것도 하지 않는다.
ROCKS_TERRAINTOOLS_API void
RasterizeTerrainSplinePointHeights(const Vec3d& center, Span<const TerrainSplineCurvePoint> sides,
                                   bool raises, bool lowers, const TerrainVertexRect& rect,
                                   const TerrainSplineHeightPlanes& planes) noexcept;

// 나눈 점들의 높이를 heights(rect의 정점, 행 우선)에 바로 섞는다(UE RasterizeSegmentHeight, spline
// 전용이 아닌 layer 갈래). 정점의 지금 값에서 곡선 높이로 감쇠만큼 옮긴 값이, raises면 더 클 때만,
// lowers면 더 작을 때만 들어간다. points는 MoveTerrainSplinePoints를 거친 것이다.
ROCKS_TERRAINTOOLS_API void BlendTerrainSplineHeights(Span<const TerrainSplineCurvePoint> points,
                                                      bool raises, bool lowers,
                                                      const TerrainVertexRect& rect,
                                                      Span<uint16> heights) noexcept;

// segment 하나의 칠을 rect의 weight 평면에 섞는다(UE RasterizeSegmentAlpha). modulation이 null이면
// 코사인 감쇠다. terrainMinimum은 지형의 최소 정점이다(변조의 원점).
ROCKS_TERRAINTOOLS_API void
RasterizeTerrainSplineWeights(Span<const TerrainSplineCurvePoint> points,
                              const TerrainSplineModulation* modulation, IntVec2 terrainMinimum,
                              const TerrainVertexRect& rect, Span<uint8> weights) noexcept;

// 점 하나의 칠을 rect의 weight 평면에 섞는다(UE RasterizeControlPointAlpha). sides와 center는
// RasterizeTerrainSplinePointHeights와, modulation과 terrainMinimum은
// RasterizeTerrainSplineWeights와 같다.
ROCKS_TERRAINTOOLS_API void
RasterizeTerrainSplinePointWeights(const Vec3d& center, Span<const TerrainSplineCurvePoint> sides,
                                   const TerrainSplineModulation* modulation,
                                   IntVec2 terrainMinimum, const TerrainVertexRect& rect,
                                   Span<uint8> weights) noexcept;

} // namespace rocks

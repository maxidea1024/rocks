#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/InterpCurve.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Terrain/Splines/TerrainSplineCurvePoint.h>
#include <Terrain/Splines/TerrainSplineNetwork.h>
#include <Terrain/Splines/TerrainSplinePlace.h>
#include <Terrain/Splines/TerrainSplineProfile.h>

// 지형 spline의 곡선과 폭의 계산이다(Docs/Design/Terrain 8.12.2절 — UE LandscapeSplines.cpp와
// LandscapeSplineRaster.cpp). 값만 읽는 순수 함수라 어느 스레드에서나 부른다. 모두 spline
// component의 좌표다.
namespace rocks {

// segment의 곡선을 나누는 간격이다(UE ULandscapeSplinesComponent::SplineResolution).
inline constexpr float TerrainSplineResolution = 512.0f;

// segment 하나를 나누는 수의 상한이다(UE UpdateSplinePoints).
inline constexpr int32 MaxTerrainSplineSubdivisions = 1000;

// point에 socket으로 이어진 끝의 자리다(8.13.2절 — UE GetConnectionLocationAndRotation). 점에
// 메시가 없거나 socket의 이름이 비면 점의 자리와 회전이다. 자리에는 점 메시의 배율을 곱한다.
ROCKS_TERRAIN_API TerrainSplinePlace TerrainSplineConnectionPlace(
    const TerrainSplinePointValues& point, const TerrainSplineSocket& socket) noexcept;

// 점 하나의 자리와 좌우다. 끝 감쇠 값은 1이다.
ROCKS_TERRAIN_API TerrainSplineCurvePoint
TerrainSplinePointShape(const TerrainSplinePointValues& point) noexcept;

// point에 이어진 끝 하나의 단면이다: 자리와 방향은 place고 폭과 감쇠는 점의 것이다. 끝 감쇠 값은
// 1이다.
ROCKS_TERRAIN_API TerrainSplineCurvePoint TerrainSplineConnectionShape(
    const TerrainSplinePointValues& point, const TerrainSplinePlace& place) noexcept;

// 두 자리를 잇는 곡선을 curve에 채운다(key 0이 시작, 1이 끝). 접선은 자리의 앞쪽 × 길이고, 끝
// 쪽은 부호가 반대다. 오류: InvalidArgument(유한하지 않은 자리, 회전, 길이), 할당 실패.
ROCKS_TERRAIN_API Result<void> BuildTerrainSplineCurve(const TerrainSplinePlace& start,
                                                       const TerrainSplinePlace& end,
                                                       float startTangentLength,
                                                       float endTangentLength,
                                                       InterpCurve<Vec3d>& curve) noexcept;

// key start–end 사이 곡선의 길이다. 네 토막의 곧은 거리를 더한 어림값이다(UE ApproxLength).
ROCKS_TERRAIN_API float ApproximateTerrainSplineLength(const InterpCurve<Vec3d>& curve,
                                                       float start = 0.0f,
                                                       float end = 1.0f) noexcept;

// segment의 한쪽 끝에서 곡선의 진행 방향으로 본 roll(도)이다. 곡선이 자리의 뒤쪽으로 나가면 부호가
// 반대고, 끝 점(isEnd)에서는 들어오는 방향이라 거꾸로다. 접선 길이 0은 음수와 같다(UE).
ROCKS_TERRAIN_API float TerrainSplineCurveRollDegrees(const TerrainSplinePlace& place,
                                                      float tangentLength, bool isEnd) noexcept;

// curve를 key 1마다 subdivisions개로 나눠 점과 좌우 자리를 points에 채운다(UE Pointify, 겹침 고치기
// 포함). 폭의 보간은 key 값의 코사인이라 key가 0–1일 때 두 끝 값이 맞는다. 오류: InvalidArgument
// (subdivisions < 1), 할당 실패.
ROCKS_TERRAIN_API Result<void>
SampleTerrainSplineCurve(const InterpCurve<Vec3d>& curve, int32 subdivisions,
                         const TerrainSplineProfile& profile,
                         Array<TerrainSplineCurvePoint>& points) noexcept;

// 굽은 안쪽에서 거꾸로 가는 옆선 side를 한 점으로 모은다(UE FixSelfIntersection). x와 y만 바꾼다.
// 처음과 끝이 함께 겹쳐 고칠 수 없으면 거짓이다. 예:
//   FixTerrainSplineSelfIntersection(points.View(), &TerrainSplineCurvePoint::left);
ROCKS_TERRAIN_API bool
FixTerrainSplineSelfIntersection(Span<TerrainSplineCurvePoint> points,
                                 Vec3d TerrainSplineCurvePoint::* side) noexcept;

// network의 segment 하나를 나눈 점들이다. 다른 segment가 이어지지 않은 끝에는 그 점의 endFalloff를
// 쓴다. 오류: InvalidArgument(범위 밖 번호, 없는 점, 유한하지 않은 값), 할당 실패.
ROCKS_TERRAIN_API Result<void>
BuildTerrainSplineSegmentPoints(const TerrainSplineNetwork& network, usize segment,
                                Array<TerrainSplineCurvePoint>& points) noexcept;

} // namespace rocks

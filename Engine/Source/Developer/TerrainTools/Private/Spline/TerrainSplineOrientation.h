#pragma once

#include <Base/Types.h>

namespace rocks {

struct TerrainSplineNetwork;

// spline 점의 자동 회전과 접선 부호다(Docs/Design/Terrain 8.12.4절). 값만 바꾼다. 범위 밖 번호와
// 이웃이 없는 segment는 건너뛴다.

// point를 이웃들을 향하게 돌린다(UE ULandscapeSplineControlPoint::AutoCalcRotation). isForward이고
// 이어진 끝이 정확히 둘이면 두 방향의 가운데로 맞춘 뒤 이어진 segment의 접선 부호를 다시 고른다.
void AutoRotateTerrainSplinePoint(TerrainSplineNetwork& network, uint32 point,
                                  bool isForward) noexcept;

// 이웃의 반대로 나가는 접선 길이의 부호를 바꾼다(UE ULandscapeSplineSegment::AutoFlipTangents).
void AutoFlipTerrainSplineTangents(TerrainSplineNetwork& network, uint32 segment) noexcept;

} // namespace rocks

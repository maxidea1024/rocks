#pragma once

#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>

namespace rocks {

// TerrainHeightQuery::RayCast가 맞힌 자리다(Docs/Design/Terrain 4.4절 TN1f 세부).
//
// - distance: ray 매개변수 t(origin + t · direction, 지형 로컬 공간). direction이 단위 벡터가
//   아니면 거리가 아니라 매개변수다.
// - position: 맞힌 점(지형 로컬 공간 — x·y는 정점 좌표, z는 로컬 높이 cm).
// - normal: scale을 적용한 공간의 단위 법선. ray가 온 쪽을 향한다(UE Chaos heightfield raycast와
//   같다).
// - component: TerrainHeightQuery::Create에 넘긴 component 입력 번호.
// - quad: 맞힌 칸의 지형 quad 좌표(칸 왼쪽 위 정점).
//
// 사용 예:
//   if (auto hit = query.RayCast(origin, direction, maxDistance, scale)) {
//       brush.Move(hit->position);
//   }
struct TerrainRayHit {
    double distance = 0.0;
    Vec3d position;
    Vec3d normal;
    int32 component = -1;
    IntVec2 quad;
};

} // namespace rocks

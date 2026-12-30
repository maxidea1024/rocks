#pragma once

#include <Core/Math/IntVector.h>
#include <Core/Math/Vector2.h>

namespace rocks {

// 높이 질의가 지형 로컬 점 (x, y)에 고른 component와 그 안 칸이다(Docs/Design/Terrain 4.4절 TN1f
// 세부 — TerrainHeightQuery::Locate). 칠 weight 질의(2.7절 TN2c2b)처럼 component 데이터를 직접 읽는
// 쪽이 질의와 같은 component 찾기 규칙을 쓰게 한다.
//
// - component: TerrainHeightQuery::Create에 넘긴 component 입력 번호.
// - quad: component 안 칸(왼쪽 위 정점 — 0 – CSQ − 1로 clamp. 오른쪽·아래 끝 선 위 점은 마지막 칸).
// - fraction: 칸 안 분수(0–1). 끝 선 위 점은 1이다.
//
// 사용 예:
//   if (auto location = query.Locate(10.25, 3.5)) {
//       const int32 vertex = location->quad.y * (csq + 1) + location->quad.x;   // 칸 왼쪽 위 정점
//   }
struct TerrainQueryLocation {
    int32 component = -1;
    IntVec2 quad;
    Vec2d fraction;
};

} // namespace rocks

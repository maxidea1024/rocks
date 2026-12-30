#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <TerrainTools/Merge/TerrainWeightMergePlane.h>

namespace rocks {

// weight 병합에 드는 edit layer 하나의 입력이다(Docs/Design/Terrain 5.3절 3).
//
// - planes: 칠 layer 목록과 같은 순서·같은 수의 평면(칠 layer 하나에 하나).
// - alpha: edit layer weight alpha(UE weightmap alpha, 0–1 — 밖이면 병합이 거부한다).
//   0이면 구멍 아닌 칠 layer는 이 layer를 건너뛴다
//   (UE GetEnabledTargetTypeMask).
// - visible: 거짓이면 이 layer를 모두 건너뛴다(평면도 보지 않는다).
//
// planes가 가리키는 배열과 평면은 병합 함수가 부르는 동안 살아 있어야 한다(빌려 쓴다).
struct TerrainWeightMergeLayer {
    Span<const TerrainWeightMergePlane> planes;
    float alpha = 1.0f;
    bool visible = true;
};

} // namespace rocks

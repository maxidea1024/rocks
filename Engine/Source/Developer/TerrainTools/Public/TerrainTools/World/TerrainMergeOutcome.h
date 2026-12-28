#pragma once

#include <Base/Types.h>

namespace rocks {

// World 병합 처리 한 번(TerrainWorldMerge::Process)의 결과 수다(Docs/Design/Terrain 2.7절 TN2d1
// 세부). 예약이 없으면 모두 0이다.
//
// - heightComponents: 높이를 병합한 component 수.
// - normalComponents: 법선이 바뀐 component 수(높이를 바꾼 component의 이웃 첫 줄 포함).
// - weightComponents: weight를 병합한 component 수.
// - allocationComponents: weightmap 배치 필드(weightmapLayerAllocations)를 쓴 component 수.
// - deferredComponents: 필드 쓰기를 미뤄(TerrainWorldMergeOptions::deferFieldWrites) 예약을
//   되돌린 component 수(경계 값이 바뀌었거나 칠 layer 집합이 배치와 달라졌다).
// - blockedComponents: 닿는 지형 패치의 텍스처를 읽지 못해 병합하지 않고 예약을 되돌린 component
//   수(15.7절). 오류가 아니다: 텍스처마다 한 번 Warning을 남겼고, 저장하면 남은 병합이 적혀 쿠킹이
//   거절한다.
// - collisionComponents: 충돌 데이터를 다시 만들어 짝에 넣은 component 수(같은 데이터는 넣지
//   않아 세지 않는다 — 4.6절 5).
// - groupNeighbors: 새 높이에 경계를 맞추도록 병합을 예약한 다른 지형 component 수(같은 LOD
//   그룹 — 9.3.1절, 방향마다 센다). 0이 아니면 그 지형들을 이어서 처리한다.
struct TerrainMergeOutcome {
    uint32 heightComponents = 0;
    uint32 normalComponents = 0;
    uint32 weightComponents = 0;
    uint32 allocationComponents = 0;
    uint32 deferredComponents = 0;
    uint32 blockedComponents = 0;
    uint32 collisionComponents = 0;
    uint32 groupNeighbors = 0;
};

} // namespace rocks

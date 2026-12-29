#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Terrain/Edit/TerrainAppliedPatch.h>
#include <Terrain/Edit/TerrainBrushStageData.h>
#include <Terrain/Edit/TerrainMergedWeights.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainMergeKind.h>

namespace rocks {

// component 하나의 병합 결과다(Docs/Design/Terrain 2.3절 `merged`·5.3절). 편집 소스와 함께 저장해
// 열 때 다시 병합하지 않는다(UE도 최종 텍스처를 저장한다). 평면은 component 정점 (CSQ + 1)²개를 행
// 우선으로 둔다.
//
// - heights: 최종 16 bit 높이(TerrainHeightCodec으로 로컬 cm).
// - normalX·normalY: 법선 X·Y byte(heightmap texel B·A — TerrainHeightCodec::UnpackNormal).
// - weights: 칠 layer마다 최종 8 bit weight(layerInfo가 겹치지 않는다).
// - patches: 위 값에 들어간 패치다(15.7절). TerrainAppliedPatch::Less의 순서이고 겹치지 않는다.
// - brushStages: 스크립트 brush가 있는 edit layer마다의 결과다(18.5절).
// TerrainBrushStageData::Less의
//   순서이고 겹치지 않는다. 위 값에 이미 들어 있다.
//
// - pending: 저장할 때 끝나지 않은 병합이다(5.4절 "남은 병합의 저장"). None이 아니면 위 값이 편집
//   소스보다 낡았다. 색인에 등록한 component에서는 늘 None이다 — 그때는 예약 테이블이 안다.
//
// 에디터 데이터 빌드에만 있다.
struct TerrainMergedData {
    Array<uint16> heights{TerrainAllocator()};
    Array<uint8> normalX{TerrainAllocator()};
    Array<uint8> normalY{TerrainAllocator()};
    Array<TerrainMergedWeights> weights{TerrainAllocator()};
    Array<TerrainAppliedPatch> patches{TerrainAllocator()};
    Array<TerrainBrushStageData> brushStages{TerrainAllocator()};
    TerrainMergeKind pending = TerrainMergeKind::None;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

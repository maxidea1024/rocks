#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Terrain/Edit/TerrainMergedWeights.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

// component 하나의 병합 결과다(Docs/Design/Terrain 2.3절 `merged`·5.3절). 편집 원천과 함께 저장해
// 열 때 다시 병합하지 않는다(UE도 최종 텍스처를 저장한다). 평면은 component 정점 (CSQ + 1)²개를 행
// 우선으로 둔다.
//
// - heights: 최종 16 bit 높이(TerrainHeightCodec으로 로컬 cm).
// - normalX·normalY: 법선 X·Y byte(heightmap texel B·A — TerrainHeightCodec::UnpackNormal).
// - weights: 칠 layer마다 최종 8 bit weight(layerInfo가 겹치지 않는다).
//
// 에디터 데이터 빌드에만 있다.
struct TerrainMergedData {
    Array<uint16> heights{TerrainAllocator()};
    Array<uint8> normalX{TerrainAllocator()};
    Array<uint8> normalY{TerrainAllocator()};
    Array<TerrainMergedWeights> weights{TerrainAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

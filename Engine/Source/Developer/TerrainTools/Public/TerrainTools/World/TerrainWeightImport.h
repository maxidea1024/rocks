#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Guid.h>
#include <Core/Math/Rect.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <TerrainTools/Files/TerrainSampleImage.h>
#include <TerrainTools/World/TerrainImportPlacement.h>

namespace rocks {

class TerrainChangeSink;
class World;

// weight 한 장을 World에 놓인 지형의 edit layer 하나에 칠 layer 하나로 넣는다(Docs/Design/Terrain
// 8.10.6절 — UE FEdModeLandscape::ImportData). 자리를 정하는 식과 묶음, 병합 예약, 오류는
// ImportTerrainHeights와 같고, 다른 것은 아래다.
//
// - 그 칠 layer의 weight만 바뀐다. 다른 칠 layer와 weight alpha는 그대로이고 합은 병합이 맞춘다.
// - 칠 제한을 보지 않는다. 칠한 적이 없는 component에는 0이 아닌 값이 있을 때만 자료가 생긴다.
// - Subregion에서 파일이 덮지 않는 정점은 0이 된다.
// - 구멍은 layerInfo가 EngineTerrainHoleLayerId다.
// - 지형의 칠 layer 목록은 보지 않는다. 목록에 없는 layerInfo도
//   병합에 들고, 읽을 수 없는 layer info면 그 component의 weight 병합이 실패한다. 부르는 쪽이
//   목록에 있는 것만 넘긴다.
//
// 사용 예:
//   auto changed = ImportTerrainWeights(world, terrainGuid, layerGuid, grassInfo, image,
//                                       placement, sink);
//
// 더하는 오류: null layerInfo InvalidArgument. 게임 스레드 전용이다.
ROCKS_TERRAINTOOLS_API Result<IntRect>
ImportTerrainWeights(World& world, const Guid& terrainGuid, const Guid& layerGuid,
                     const AssetId& layerInfo, const TerrainWeightImage& image,
                     const TerrainImportPlacement& placement, TerrainChangeSink& sink) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

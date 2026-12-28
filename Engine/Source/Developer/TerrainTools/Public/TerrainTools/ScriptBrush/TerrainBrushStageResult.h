#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Result.h>
#include <Terrain/Edit/TerrainBrushStageData.h>
#include <TerrainTools/ScriptBrush/TerrainBrushStagePaintResult.h>

namespace rocks {

// 단의 입력 평면의 해시다. TerrainBrushStageData의 heightInput과 TerrainBrushStageWeights의 input이
// 이 값이다.
ROCKS_TERRAINTOOLS_API ContentHash TerrainBrushPlaneHash(Span<const uint16> heights) noexcept;
ROCKS_TERRAINTOOLS_API ContentHash TerrainBrushPlaneHash(Span<const uint8> weights) noexcept;

// component 하나의 rows(TerrainMergedData::brushStages)에 layer의 단이 낸 높이를 적는다. state는
// 결과를 만든 brush들의 상태 해시다. 그 종류의 낡음을 지운다: 그 사이에 입력이 바뀌었으면 다음
// 병합이 다시 적는다. 참이면 병합이 쓰는 값이 달라졌으니 그 component의 Heightmap 병합을 예약한다.
//
// 오류: state가 0이거나 두 평면의 길이가 다르거나 비었으면 InvalidArgument, 할당 실패. 실패하면
// rows는 그대로다. 예:
//   auto changed = StoreTerrainBrushHeights(merged.brushStages, layer, state, Move(input),
//                                           Move(output));
//   if (changed && changed.Value()) { (void)subsystem->RequestMerge(...); }
ROCKS_TERRAINTOOLS_API Result<bool> StoreTerrainBrushHeights(Array<TerrainBrushStageData>& rows,
                                                             const Guid& layer,
                                                             const ContentHash& state,
                                                             Array<uint16>&& input,
                                                             Array<uint16>&& output) noexcept;

// 칠 layer의 weight를 적는다. results에 없는 칠 layer의 앞 결과는 지운다. 나머지는 위와 같다(병합은
// Weightmap이다). null이거나 겹치는 layerInfo도 InvalidArgument다.
ROCKS_TERRAINTOOLS_API Result<bool>
StoreTerrainBrushWeights(Array<TerrainBrushStageData>& rows, const Guid& layer,
                         const ContentHash& state,
                         Array<TerrainBrushStagePaintResult>&& results) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

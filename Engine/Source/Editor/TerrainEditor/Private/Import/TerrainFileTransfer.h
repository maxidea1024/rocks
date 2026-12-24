#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Span.h>
#include <Core/Math/Rect.h>
#include <Core/Result.h>
#include <TerrainTools/Files/TerrainSampleImage.h>

namespace rocks {

class TerrainToolTarget;
struct TerrainImportPlacement;
struct TerrainWeightImport;

// 높이와 weight 파일의 값을 지형에 넣는다(Docs/Design/Terrain 8.9.8절, 8.10.6절). Import/Export
// 도구와 terrain-import 명령이 함께 쓴다.
//
// heights(null이면 없음)와 weights를 target의 edit layer에 차례로 넣고 한 번 병합한다. undo 하나가
// 되고, 하나라도 실패하면 모두 되돌린다. 결과는 달라진 정점을 모두 덮는 사각형(max는 들지
// 않는다)이고, 값이 모두 같으면 비어 있다. 병합하지 못한 것은 예약으로 남는다
// (TerrainWorldSubsystem::HasMergeRequests). 오류는 ImportTerrainHeights, ImportTerrainWeights,
// TerrainToolTransaction::Open의 것이고 로그를 남긴다. 넣을 것이 없으면 InvalidArgument다.
//
// 사용 예:
//   const TerrainWeightImport weights[] = {{grassInfo, &grass}};
//   auto changed = ApplyTerrainImport(target, &reading.image, weights, placement);
//   if (changed && changed.Value().IsEmpty()) { ... 파일과 지형이 같다 ... }
Result<IntRect> ApplyTerrainImport(TerrainToolTarget& target, const TerrainHeightImage* heights,
                                   Span<const TerrainWeightImport> weights,
                                   const TerrainImportPlacement& placement) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

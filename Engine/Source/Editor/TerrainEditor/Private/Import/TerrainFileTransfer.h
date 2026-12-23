#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Span.h>
#include <Core/Math/Rect.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <TerrainTools/Files/TerrainSampleImage.h>

namespace rocks {

class TerrainToolTarget;
struct TerrainImportPlacement;
struct TerrainWeightImport;

// 높이와 weight 파일의 값을 지형과 주고받는다(Docs/Design/Terrain 8.9.8절, 8.10.6절). Import/Export
// 도구와 terrain-import, terrain-export 명령이 함께 쓴다.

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

// 내보낼 높이를 읽는다. usesLayer면 target의 edit layer 하나의 값이고, 아니면 모든 layer를 병합한
// 값이다. 병합한 값은 남은 병합을 끝내고 읽는다. 오류: 끝내지 못한 병합이 있으면 NotReady,
// ReadTerrainLayerHeights와 ReadTerrainMergedHeights의 오류.
Result<void> ReadTerrainExportHeights(TerrainToolTarget& target, bool usesLayer,
                                      TerrainHeightImage& image) noexcept;
// 내보낼 칠 layer 하나의 weight를 읽는다. 규칙은 높이와 같다. 오류: NotReady,
// ReadTerrainLayerWeights와 ReadTerrainMergedWeights의 오류.
Result<void> ReadTerrainExportWeights(TerrainToolTarget& target, bool usesLayer,
                                      const AssetId& layerInfo, TerrainWeightImage& image) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

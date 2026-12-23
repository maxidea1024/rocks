#pragma once

#include <Base/Compiler.h>
#include <TerrainTools/Files/TerrainSampleImage.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Math/Rect.h>
#include <Core/Result.h>

namespace rocks {

class TerrainToolTarget;
struct TerrainImportPlacement;

// 높이 파일의 값을 지형과 주고받는다(Docs/Design/Terrain 8.9.8절). Import/Export 도구와
// terrain-import, terrain-export 명령이 함께 쓴다.

// image를 target의 edit layer에 넣고 병합한다. undo 하나가 되고, 실패하면 되돌린다. 결과는 달라진
// 정점의 사각형(max는 들지 않는다)이고, 값이 모두 같으면 비어 있다. 병합하지 못한 것은 예약으로
// 남는다(TerrainWorldSubsystem::HasMergeRequests). 오류는 ImportTerrainHeights와
// TerrainToolTransaction::Open의 것이고 로그를 남긴다.
//
// 사용 예:
//   TerrainImportPlacement placement;
//   auto changed = ApplyTerrainHeights(target, reading.image, placement);
//   if (changed && changed.Value().IsEmpty()) { ... 파일과 지형이 같다 ... }
Result<IntRect> ApplyTerrainHeights(TerrainToolTarget& target, const TerrainHeightImage& image,
                                    const TerrainImportPlacement& placement) noexcept;

// 내보낼 높이를 읽는다. usesLayer면 target의 edit layer 하나의 값이고, 아니면 모든 layer를 병합한
// 값이다. 병합한 값은 남은 병합을 끝내고 읽는다. 오류: 끝내지 못한 병합이 있으면 NotReady,
// ReadTerrainLayerHeights와 ReadTerrainMergedHeights의 오류.
Result<void> ReadTerrainExportHeights(TerrainToolTarget& target, bool usesLayer,
                                      TerrainHeightImage& image) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

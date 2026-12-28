#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Rect.h>
#include <Core/Result.h>

namespace rocks {

class TerrainLayerHardnessSource;
class TerrainWorldEdit;

// 칠 layer의 단단함에서 정점마다의 무름을 구한다(Docs/Design/Terrain 8.9.5절). 무름은 1에서
// weight(0–1) × 단단함의 합을 뺀 것이고 0 이하면 깎이지 않는다. out은 rect의 정점을 행 우선으로
// 담는다. isMerged면 모든 edit layer를 병합한 weight, 아니면 layerGuid의 weight를 본다. 칠이 없는
// 정점은 1이다. 오류: hardness의 오류, 할당 실패, TerrainEditData 읽기의 오류.
Result<void> ReadTerrainLayerSoftness(const TerrainWorldEdit& edit, const Guid& layerGuid,
                                      bool isMerged, const IntRect& rect,
                                      TerrainLayerHardnessSource& hardness,
                                      Array<float>& out) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

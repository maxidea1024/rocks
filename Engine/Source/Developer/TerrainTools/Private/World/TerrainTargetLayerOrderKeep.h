#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

// 지형에 저장한 보이는 차례(Terrain::targetLayerCustomOrder)에서 from을 to로 바꾼다. to가 빈
// 이름이면 뺀다. from이 없으면 아무 일도 없다. 칠 layer의 이름 바꾸기와 지우기가 부른다. 오류:
// SetTerrainTargetLayerOrdering과 같다.
Result<void> ReplaceTerrainTargetLayerOrdered(World& world, ObjectHandle terrain, Name from,
                                              Name to) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Result.h>

namespace rocks {

class TerrainToolTarget;

// target 지형에 남은 edit layer 병합을 지금 끝낸다. 병합한 값을 밖으로 내보내기 전에 부른다
// (Docs/Design/Terrain 8.9.8절, 17.5절). 끝내지 못한 것이 있으면 NotReady다: 병합한 값이 낡았으니
// 쓰지 않는다.
//
// 사용 예:
//   if (auto merged = FinishTerrainMerge(target); !merged) { return merged; }
//   auto reader = TerrainImageReader::Open(world, terrainGuid, nullptr);
Result<void> FinishTerrainMerge(TerrainToolTarget& target) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

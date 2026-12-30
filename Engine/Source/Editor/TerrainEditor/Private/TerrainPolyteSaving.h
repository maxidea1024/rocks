#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Object/AssetId.h>

namespace rocks {

class World;

// 레벨 level을 쓰기 직전에 그 레벨의 지형 Actor마다 Polyte 메시 묶음을 지금 지형에 맞춘다
// (Docs/Design/Terrain 16.7절): enablePolyte가 꺼졌으면 비우고, 바뀐 것이 없으면 쓰지 않는다.
// 메시는 저장된 레벨에서 만들어지므로 병합을 모두 처리한 뒤에 부른다. 저장하는 레벨만 고치므로 undo
// 기록도 저장할 것이라는 표시도 남기지 않는다.
//
// 묶음을 구하지 못한 Actor는 앞의 것을 두고 Warning을 남긴다. 그 레벨은 다시 저장할 때까지 쿠킹할
// 수 없다. 고친 Actor 수를 돌려준다.
//
// 사용 예(저장 전 처리):
//   merge->ProcessBeforeSave();
//   (void)SaveTerrainPolyteGroups(world, level);
uint32 SaveTerrainPolyteGroups(World& world, AssetId level) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

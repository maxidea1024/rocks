#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks {

class World;

namespace editor {
class TransactionHistory;
} // namespace editor

// 기록 없이 바뀐 지형 proxy의 패키지를 저장할 것으로 표시하고 재저장 목록을 비운다(Docs/Design/
// Terrain 5.7절). 패키지를 추적하지 않는 기록부이거나 Transaction이 열려 있으면 아무것도 하지 않고
// 목록이 남는다.
//
// 사용 예(기록 없는 구간에서 지형을 바꾼 뒤):
//   MarkModifiedTerrainProxies(world, history);
//
// 스레드: World의 게임 스레드 전용이다.
void MarkModifiedTerrainProxies(World& world, editor::TransactionHistory& history) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

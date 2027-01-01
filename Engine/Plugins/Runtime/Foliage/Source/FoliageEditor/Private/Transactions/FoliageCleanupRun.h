#pragma once

#include "../Selection/FoliageSelectionState.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <FoliageTools/Edit/FoliageCleanup.h>

namespace rocks {

class World;

namespace editor {

class TransactionHistory;

} // namespace editor

// cleanup(PlanFoliageCleanup)을 title의 되돌리기 하나로 한다(Docs/Design/Foliage 11.6절): 칸의
// 자료를 맞바꾸고, 빈 칸 Actor를 지우고, 고른 것을 비운다. 식생의 묶음 번호가 바뀌므로 옛 번호로
// 고른 것은 남길 수 없다. 할 것이 없으면 아무것도 하지 않는다. 오류(모두 되돌린다): 열린
// Transaction이 있음 Busy, 지금 World를 바꿀 수 없음(World::CheckSettle), 칸이 없음, 할당 실패,
// DestroyActorsRecorded의 오류.
//
// 사용 예:
//   auto planned = PlanFoliageCleanup(world, sink);
//   // planned.Value().ByteSize()가 기록부의 한도보다 크면 되돌릴 수 없다고 먼저 묻는다.
//   auto cleaned = RunFoliageCleanup(history, world, state, "Clean Up Foliage",
//                                    Move(planned.Value()));
Result<void> RunFoliageCleanup(editor::TransactionHistory& history, World& world,
                               const SharedPtr<FoliageSelectionState>& state, StringView title,
                               FoliageCleanup&& cleanup) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks {

class World;

} // namespace rocks

// 레벨에 놓은 prefab 인스턴스의 이름과 레벨 폴더다(Docs/Design/Prefab/37-Pf10LevelEditing.ko.md
// E10). 둘은 Actor가 아니라 배치가 갖는다. 그래서 바꿔도 override가 생기지 않고 원형의 이름 변경이
// 그대로 따라온다. 지금 폴더는 PlacedPrefab::folder로 읽는다. 게임 스레드 전용이다.
//
// 기록하는 함수의 공통 오류: 빈 열쇠·겹친 열쇠 InvalidArgument, 없는 열쇠 NotFound, 서비스가
// 없음·읽기 전용 레벨 Unsupported, Tick이나 hook 안·다른 편집 진행 중 Busy, 할당 실패. 실패하면
// 아무것도 바뀌지 않는다. 펼치지 못한 배치도 바꾼다. 지금과 같으면 기록하지 않는다. 열린
// Transaction이 없으면 기록 없이 바꾼다(Warning).
//
// 사용 예:
//   TransactionScope transaction(history, title);
//   auto named = SetPlacedPrefabLabelRecorded(history, world, placed.key, "North gate");
namespace rocks::editor {

class TransactionHistory;

// key 인스턴스의 이름을 바꾼다. 비우면 에셋 이름으로 보인다. 오류: 공통 오류,
// Actor::MaxLabelBytes를 넘는 이름 InvalidArgument.
ROCKS_EDITORBACKEND_API Result<void> SetPlacedPrefabLabelRecorded(TransactionHistory& history,
                                                                  World& world, const Guid& key,
                                                                  StringView label) noexcept;

// 인스턴스마다 folders의 같은 자리에 있는 레벨 폴더로 옮긴다(영이면 맨 위). 기록은 하나다. 폴더가
// 레벨에 있는지는 보지 않는다. 화면의 명령은 ActorFolders::MoveTo를 쓴다. 오류: 공통 오류, 빈
// 목록·크기가 다름 InvalidArgument.
ROCKS_EDITORBACKEND_API Result<void>
SetPlacedPrefabFolderRecorded(TransactionHistory& history, World& world, Span<const Guid> keys,
                              Span<const Guid> folders) noexcept;

// key 인스턴스의 이름을 out에 쓴다(정하지 않았으면 빈 글). 오류: 없는 열쇠 NotFound, 빈 열쇠
// InvalidArgument, 서비스가 없음 Unsupported, 할당 실패.
ROCKS_EDITORBACKEND_API Result<void> ReadPlacedPrefabLabel(World& world, const Guid& key,
                                                           String& out) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA

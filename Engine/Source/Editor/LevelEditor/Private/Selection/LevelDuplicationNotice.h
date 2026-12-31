#pragma once

#include <Core/Containers/Span.h>
#include <EditorBackend/Commands/CommandTypes.h>
#include <EditorBackend/WorldEditing/ActorDuplicatePlan.h>
#include <Localization/Text.h>

namespace rocks {

class Allocator;
class World;

} // namespace rocks

namespace rocks::editor {

class EditorNotifications;

// refused를 알리는 글이다(Docs/Design/RocksStrata/61-DuplicateCommand.ko.md 61.4절). 하나면 그
// 이름과 까닭이고, 여럿이면 수다. 비면 빈 글이다. 이름을 읽지 못한 Actor는 빈 이름으로 적는다.
Text DuplicationRefusedText(Allocator& allocator, World& world,
                            Span<const ActorDuplicateRefused> refused) noexcept;

// 복제하지 못한 것을 알림 하나로 알리고 하나마다 Warning을 남긴다. 모두 복제했으면 아무것도 하지
// 않는다. 복제 자체가 실패했으면 그 글을 보인다. notifications가 null이면 로그만 남긴다.
//
// 사용 예:
//   const CommandResult made = LevelDuplication::Run(target, actors.View(), offset, outcome);
//   NotifyDuplication(notifications, allocator, world, made, outcome.refused.View());
void NotifyDuplication(EditorNotifications* notifications, Allocator& allocator, World& world,
                       const CommandResult& result,
                       Span<const ActorDuplicateRefused> refused) noexcept;

} // namespace rocks::editor

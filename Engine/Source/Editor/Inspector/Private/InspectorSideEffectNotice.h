#pragma once

#include <Core/Memory/Allocator.h>

namespace rocks::editor {

class EditDocument;
class EditorNotifications;
struct CommandResult;

// 값 쓰기가 대상 말고 함께 바꾼 것(CommandResult::sideEffects)을 셸 알림으로 보인다(UE
// UpdateAttachedMobility의 알림). 함께 바꾼 것이 없거나 명령이 실패했거나 notifications가 없으면
// 아무것도 하지 않는다.
//
// 사용 예:
//   const CommandResult result = commands.SetProperty(...);
//   NotifySideEffects(allocator, notifications, document, result);
void NotifySideEffects(Allocator& allocator, EditorNotifications* notifications,
                       EditDocument& document, const CommandResult& result) noexcept;

} // namespace rocks::editor

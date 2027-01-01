#pragma once

#include <Core/Memory/Allocator.h>
#include <Localization/Text.h>

namespace rocks::editor {

class EditorNotifications;
struct CommandResult;

// 기본값 되돌리기가 실패하거나 거부된 것을 셸 알림으로 보인다(Docs/Design/WholeValueRevert.ko.md
// 3.9절). name은 화면의 행 이름, targetCount는 되돌리려던 객체 수다. 일부 객체만 되돌아갔으면 그
// 수를 적는다. notifications가 없거나 결과가 성공·충돌이면 아무것도 하지 않는다(충돌은 부른 쪽이
// 새 값을 다시 읽어 보인다). 로그는 부른 쪽이 남긴다.
//
// 사용 예:
//   NotifyFailedReset(allocator, notifications, node.nameText, result, targets.Size());
void NotifyFailedReset(Allocator& allocator, EditorNotifications* notifications, const Text& name,
                       const CommandResult& result, usize targetCount) noexcept;

} // namespace rocks::editor

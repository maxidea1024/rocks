#pragma once

#include <UiFramework/Application/Commands.h>
#include <UiFramework/Menus/CommandDelegates.h>

namespace rocks::ui {

// 명령 목록의 명령 id를 실행·실행 가능·체크·보이기 delegate로 바꾼다(Docs/Design/UiToolkit 32.3절 —
// MenuBuilder::AddCommand와 툴바 빌더가 같이 쓴다). delegate는 commands를 가리키므로 commands가
// 그것을 쓰는 메뉴·툴바보다 오래 살아야 한다. 매핑되지 않은 id도 실패하지 않는다 — 질의가 실행
// 불가·체크 해제·숨김을 돌려준다(CommandList::IsEnabled·IsChecked·IsVisible과 같다).
//
// 사용 예:
//   CommandDelegates actions = MakeCommandAction(commands, SaveId);
//   (void)button->BindEnabled(Move(actions.canExecute));
ROCKS_UIFRAMEWORK_API CommandDelegates MakeCommandAction(const CommandList& commands,
                                                         Guid id) noexcept;

} // namespace rocks::ui

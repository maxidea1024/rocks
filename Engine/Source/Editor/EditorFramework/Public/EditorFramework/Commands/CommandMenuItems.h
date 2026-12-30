#pragma once

#include <Localization/Text.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Menus/MakeCommandAction.h>
#include <UiFramework/Menus/MenuAction.h>

namespace rocks::editor {

// 명령의 메뉴 표시 단축키다(Docs/Design/RocksStrata 26장 STD89 — 주 chord가 없으면 보조, 정의가
// 없으면 빈 chord). 동적 메뉴 항목(기록 제목이 든 Undo·뷰 상태로 켜지는 패널 항목)이 재지정을
// 따르게 바인딩에서 그때그때 읽는다 — 메뉴는 열 때마다 채운다.
//
// 사용 예:
//   menu.AddEntry(label, action, CommandShortcut(*commands_, GenericRenameCommand));
inline ui::KeyChord CommandShortcut(const ui::CommandList& commands, Guid id) noexcept {
    const ui::CommandInfo* info = commands.Definitions().Find(id);
    return info != nullptr ? ui::FirstValidChord(commands.Bindings().Chords(*info))
                           : ui::KeyChord{};
}

// 명령을 부르는 메뉴 동작이다(실행·켜짐을 commands에 묻는다 — 매핑되지 않은 id는 꺼진 항목).
// commands는 그 메뉴보다 오래 살아야 한다. toolTip은 복사한다.
inline ui::MenuAction CommandMenuAction(const ui::CommandList& commands, Guid id,
                                        const Text& toolTip = Text()) noexcept {
    ui::CommandDelegates delegates = ui::MakeCommandAction(commands, id);
    return ui::MenuAction{.execute = Move(delegates.execute),
                          .canExecute = Move(delegates.canExecute),
                          .toolTip = toolTip.Clone()};
}

} // namespace rocks::editor

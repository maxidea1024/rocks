#pragma once

#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Menus/MenuInsert.h>

#include <Core/Delegate.h>
#include <Core/Guid.h>
#include <Core/Optional.h>
#include <Localization/Text.h>
#include <ToolElements/ToolBars/ToolBarOverlay.h>
#include <UiCore/KeyChord.h>
#include <UiFramework/Menus/MenuAction.h>

namespace rocks::editor {

// 항목 종류다(Docs/Design/RocksStrata 25장 STD76 — UE FToolMenuEntry).
enum class MenuEntryKind : uint8 {
    // 글자 + 동작(label·action·shortcut — 단축키는 표시만 한다).
    Action,
    // 명령(command — 채울 때 문맥의 명령 목록에서 찾는다, action.check·action.icon을 쓴다).
    Command,
    // 하위 메뉴(label·subMenu — 열 때 그 메뉴를 채운다, 툴바에서는 콤보 버튼).
    SubMenu,
    // 구분선.
    Separator
};

// 항목 서술이다. name은 비어도 되고(이름 없는 항목 — 자리 대상·같은 이름 검사가 없다) 등록부가
// name·subMenu를 복사한다. 같은 묶음 같은 이름은 같은 소유자면 바꾸고 다른 소유자면
// AlreadyExists다.
//
// 사용 예:
//   registry.AddEntry(owner, "Shell.MainMenu.File", "Exit",
//                     {.kind = MenuEntryKind::Action, .name = "Exit",
//                      .label = Loc("Shell.Menu.File.Exit", "Exit"),
//                      .action = {.execute = Delegate<void()>::CreateLambda(...)},
//                      .shortcut = {.key = input::Key::F4, .alt = true}});
struct MenuEntryDesc {
    MenuEntryKind kind = MenuEntryKind::Action;
    StringView name{};
    // Action·SubMenu의 글자다(빈 Text면 InvalidArgument). Command는 비지 않았으면 명령 글
    // 대신이다(Docs/Design/RocksStrata 25장 STD76 — UE LabelOverride, 툴팁·단축키는 명령).
    Text label{};
    // Action의 동작(execute·canExecute·isChecked·check·icon·toolTip·keepsMenuOpen), Command의
    // check·icon·keepsMenuOpen, SubMenu의 icon·toolTip(툴바 콤보)이다.
    ui::MenuAction action{};
    // Action의 단축키 표시다(실행은 명령 목록의 몫 — ST5d).
    ui::KeyChord shortcut{};
    // Command의 명령 id다(빈 Guid면 InvalidArgument).
    Guid command{};
    // SubMenu가 채울 메뉴 이름이다(비면 InvalidArgument).
    StringView subMenu{};
    // 툴바 칸 스타일 이름이다(Docs/Design/RocksStrata 44.4.1 1 — UE FToolMenuEntry::
    // StyleNameOverride). 비면 툴바 스타일이고 메뉴 채우기는 무시한다. 등록부가 복제해 쥔다.
    StringView styleName{};
    // 툴바에서 이 칸만의 글자 보이기다(비면 툴바의 값 —
    // ToolBarBuilder::SetNextBlockLabelVisibility). 메뉴 채우기는 무시한다.
    Optional<bool> showLabel{};
    // Action의 툴바 단추에 겹쳐 그릴 배지가 상태에 따라 바뀔 때 준다(action.overlayIcon 대신이다).
    // 항목을 다시 등록해 배지를 바꾸면 에디터의 모든 툴바가 다시 지어지고 열린 메뉴가 닫힌다. 메뉴
    // 채우기는 무시한다.
    //
    // 사용 예:
    //   .liveOverlay = Delegate<ui::ToolBarOverlay()>::CreateLambda(
    //       [this]() noexcept { return Badge(state_); })
    Delegate<ui::ToolBarOverlay()> liveOverlay{};
    // SubMenu의 툴바 콤보가 아래 화살표를 보이는가다(Docs/Design/RocksStrata 44.4.5절).
    bool downArrow = true;
    // SubMenu를 툴바에서 바로 앞 단추의 선택지 콤보로 그린다(Docs/Design/RocksStrata 44.4.1 1 — UE
    // InitComboButton의 bSimpleComboBox). 툴바에는 앞 단추에 맞닿은 세로 말줄임만 보이고, label은
    // 접근 이름과 넘침 메뉴의 하위 메뉴 이름이다. icon은 쓰지 않는다. Slim 툴바 전용이고, 메뉴
    // 채우기는 무시한다. SubMenu가 아니면 InvalidArgument다.
    //
    // 사용 예(단추 옆에 그 단추의 다른 방식을 고르는 메뉴를 둔다):
    //   registry.AddEntry(owner, toolBar, section, {.kind = MenuEntryKind::SubMenu,
    //                                               .name = "ReimportOptions",
    //                                               .label = Text(ReimportOptionsText),
    //                                               .subMenu = reimportMenu,
    //                                               .settingsCombo = true});
    bool settingsCombo = false;
    // 이 문맥의 메뉴나 툴바에 항목을 넣을지다(UE FToolMenuEntry::Visibility). 채울 때마다 부르고,
    // 묶지 않으면 늘 넣는다. 한 편집기의 툴바를 여러 종류의 에셋이 함께 쓸 때 준다. 메뉴 막대의
    // 항목에는 뜻이 없다.
    //
    // 사용 예(함수 창에는 없는 단추):
    //   .isShown = Delegate<bool(const MenuFillContext&)>::CreateLambda(
    //       [this](const MenuFillContext& context) noexcept { return !IsFunction(context); })
    Delegate<bool(const MenuFillContext&)> isShown{};
    MenuInsert insert{};
};

} // namespace rocks::editor

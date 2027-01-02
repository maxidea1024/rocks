#pragma once

#include <UiFramework/Application/Commands.h>
#include <UiFramework/Menus/MenuAction.h>
#include <UiFramework/Menus/MenuPanel.h>

namespace rocks::ui {

class MenuBuilder;

// 하위 메뉴를 채우는 delegate다(UE FNewMenuDelegate). 열 때마다 새로 부른다.
using MenuFill = Delegate<Result<void>(MenuBuilder&)>;

// 메뉴를 짓는다(UE FMenuBuilder — Docs/Design/UiToolkit 9.1절 UW7c). 항목·명령·구분선·묶음 제목·
// 하위 메뉴를 차례로 더하고 MakePanel로 펼친 메뉴를 만든다. 글자는 문맥의 레이블 factory로
// 묶는다(언어가 바뀌면 레이블이 다시 푼다 — Docs/Design/Localization 9.2b절 LZ2b3). 묶음 사이에는
// 구분선을 한 번만 넣는다(이어진 구분선·맨 앞 구분선은 넣지 않는다). 첫 실패를 보존하고 그 뒤
// 호출은 아무것도 하지 않는다 — MakePanel이 그 오류를 돌려준다.
//
// 사용 예(MenuAnchor 메뉴 factory 안에서):
//   MenuBuilder menu(context, anchor);
//   menu.AddCommand(SaveId, commands);
//   menu.AddSeparator();
//   menu.AddSubMenu(Loc("File.Recent", "Recent Files"), MenuFill::CreateLambda(...));
//   return menu.MakePanel();
class ROCKS_UIFRAMEWORK_API MenuBuilder final {
public:
    // owner는 이 메뉴를 여는 anchor다(루트면 막대 버튼, 하위면 항목).
    MenuBuilder(const SharedPtr<MenuContext>& context, MenuAnchor* owner) noexcept;

    // 글자 항목이다. shortcut은 표시만 한다(실행은 명령 목록의 몫). label이 빈 Text(기본 생성)면
    // 빌더 상태가 InvalidArgument다(AddSubMenu도 같다 — 레이블 factory의 BindText 오류).
    void AddEntry(const Text& label, MenuAction action, KeyChord shortcut = {}) noexcept;
    // 명령 항목이다(UE FMenuBuilder::AddMenuEntry(FUICommandInfo)). 이름·설명(항목 툴팁)·단축키는
    // commands의 정의·바인딩에서 찾고(단축키는 FirstValidChord — 주 chord가 없으면 보조), 실행·사용
    // 가능·체크는 MakeCommandAction으로 그때그때 묻는다. labelOverride가 비지 않았으면 명령 이름
    // 대신 보인다(UE LabelOverride — 툴팁·단축키는 명령 그대로, UiToolkit 32.6절).
    // keepsMenuOpen이면 고른 뒤에도 메뉴를 열어 둔다(MenuAction::keepsMenuOpen). 명령 목록은
    // 메뉴보다 오래 살아야 한다. id가 정의에 없으면 빌더 상태가 NotFound다.
    void AddCommand(Guid id, const CommandList& commands, MenuCheckKind check = MenuCheckKind::None,
                    VectorImageKey icon = {}, const Text& labelOverride = {},
                    bool keepsMenuOpen = false) noexcept;
    void AddSeparator() noexcept;
    // 묶음을 시작한다. heading이 비어 있지 않으면(Text::IsEmpty) 묶음 제목을 둔다. 제목이 없으면 앞
    // 묶음과 나뉘어 보이지 않으므로, 선이 필요하면 AddSeparator를 함께 부른다. 제목은 화면 언어의
    // 규칙으로 대문자가 된다(UE SHeadingBlock ToUpper — 레이블의 TextTransformPolicy::ToUpper라
    // 언어가 바뀌어도 유지된다). 제목은 묶음의 첫 항목이 올 때 넣는다 — 항목 없이 끝난 묶음(예:
    // 채울 것이 없는 동적 묶음)은 아무것도 남기지 않는다.
    void BeginSection(const Text& heading = Text()) noexcept;
    // 하위 메뉴 항목이다(UE FMenuBuilder::AddSubMenu). action은 행 모양만 정한다 — check·isChecked
    // (라디오·체크 표시)·canExecute(꺼짐)·icon·toolTip을 쓴다. execute가 비면 누를 때 하위 메뉴가
    // 열린다. execute를 주면 누를 때 메뉴를 모두 닫고 그것을 부르며, 하위 메뉴는 머물거나 오른쪽
    // 방향키로 연다(UE AddSubMenu(…, FUIAction, EUserInterfaceActionType)와 같다).
    //
    // 사용 예(지금 값이 있으면 체크된 라디오 하위 메뉴):
    //   menu.AddSubMenu(label, Move(fill), {.isChecked = isSet, .check = MenuCheckKind::Radio,
    //                                       .toolTip = toolTip});
    void AddSubMenu(const Text& label, MenuFill fill, MenuAction action = {}) noexcept;
    // 누르면 명령을 부르고, 머물면 그 선택지를 여는 하위 메뉴 항목이다(켜고 끄는 격자 맞춤과 격자
    // 크기처럼). 이름·설명·사용 가능·체크는 AddCommand와 같고 단축키는 대문자로 보인다(UE
    // ToolMenus와 같다). labelOverride가 비지 않았으면 명령 이름 대신 보인다. id가 정의에 없으면
    // 빌더 상태가 NotFound다.
    //
    // 사용 예:
    //   menu.AddCommandSubMenu(GridSnapId, commands, Move(fillSizes), MenuCheckKind::Check, icon);
    void AddCommandSubMenu(Guid id, const CommandList& commands, MenuFill fill,
                           MenuCheckKind check = MenuCheckKind::None, VectorImageKey icon = {},
                           const Text& labelOverride = {}) noexcept;
    // 위젯 항목이다(UE FMenuBuilder::AddWidget — Docs/Design/UiToolkit 32.4절, 툴바 넘침 메뉴의
    // 위젯 칸). [라벨(Text::IsEmpty면 없음)][위젯(남은 폭)]을 항목 여백(rowPadding) 안에 둔다. 항목
    // 판정(글자 점프·끌어 놓기)에는 들지 않는다 — 위젯이 자기 입력을 받는다. widget이 null이면 빌더
    // 상태가 InvalidArgument다. icon을 주면 항목 아이콘과 같은 자리에 보인다.
    void AddWidget(const Text& label, const SharedPtr<Element>& widget,
                   VectorImageKey icon = {}) noexcept;
    // 메뉴 여럿을 나란한 열로 둔다(폭은 모두 같다). 왼쪽·오른쪽 키가 열 사이를 오간다. 열의 항목은
    // 보통 항목과 같고, 누르면 메뉴 전체가 닫힌다. columns는 이 호출 안에서만 부른다.
    //
    // 사용 예(흔한 각도와 한 바퀴를 나눈 각도를 나란히):
    //   const MenuFill columns[] = {MakeCommonAngles(), MakeDivisionAngles()};
    //   menu.AddColumns(columns);
    void AddColumns(Span<const MenuFill> columns) noexcept;

    Result<SharedPtr<MenuPanel>> MakePanel() noexcept;

private:
    Result<void> AddRow(const Text& label, MenuAction&& action, KeyChord shortcut,
                        MenuAnchor::MenuFactory&& subMenu) noexcept;
    void FlushPending() noexcept;
    void AddSeparatorItem() noexcept;
    void AddHeading(const Text& heading) noexcept;

    SharedPtr<MenuContext> context_;
    SharedPtr<MenuPanel> panel_;
    Result<void> status_ = Result<void>::Success();
    Text pendingHeading_{};
    bool pendingSeparator_ = false;
    bool separatorAfterHeading_ = false;
    bool hasItems_ = false;
};

} // namespace rocks::ui

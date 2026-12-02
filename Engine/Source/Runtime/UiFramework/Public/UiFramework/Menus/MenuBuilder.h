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
// shaping한다. 묶음 사이에는 구분선을 한 번만 넣는다(이어진 구분선·맨 앞 구분선은 넣지 않는다). 첫
// 실패를 보존하고 그 뒤 호출은 아무것도 하지 않는다 — MakePanel이 그 오류를 돌려준다.
//
// 사용 예(MenuAnchor 메뉴 factory 안에서):
//   MenuBuilder menu(context, anchor);
//   menu.AddCommand(SaveId, commands);
//   menu.AddSeparator();
//   menu.AddSubMenu("Recent Files", MenuFill::CreateLambda(...));
//   return menu.MakePanel();
class ROCKS_UIFRAMEWORK_API MenuBuilder final {
public:
    // owner는 이 메뉴를 여는 anchor다(루트면 막대 버튼, 하위면 항목).
    MenuBuilder(const SharedPtr<MenuContext>& context, MenuAnchor* owner) noexcept;

    // 글자 항목이다. shortcut은 표시만 한다(실행은 명령 목록의 몫).
    void AddEntry(StringView label, MenuAction action, KeyChord shortcut = {}) noexcept;
    // 명령 항목이다(UE FMenuBuilder::AddMenuEntry(FUICommandInfo)). 이름·설명(항목 툴팁)·단축키는
    // commands의 정의·바인딩에서 찾고(단축키는 FirstValidChord — 주 chord가 없으면 보조), 실행·사용
    // 가능·체크는 MakeCommandAction으로 그때그때 묻는다. 명령 목록은 메뉴보다 오래 살아야 한다.
    // id가 정의에 없으면 빌더 상태가 NotFound다.
    void AddCommand(Guid id, const CommandList& commands, MenuCheckKind check = MenuCheckKind::None,
                    VectorImageKey icon = {}) noexcept;
    void AddSeparator() noexcept;
    // 묶음을 시작한다. heading이 비어 있지 않으면 묶음 제목을 둔다(앞 묶음과는 구분선으로 나눈다).
    // 제목의 ASCII 글자는 대문자로 보인다(UE SHeadingBlock ToUpper).
    void BeginSection(StringView heading = {}) noexcept;
    void AddSubMenu(StringView label, MenuFill fill) noexcept;
    // 위젯 항목이다(UE FMenuBuilder::AddWidget — Docs/Design/UiToolkit 32.4절, 툴바 넘침 메뉴의
    // 위젯 칸). [라벨(비어 있으면 없음)][위젯(남은 폭)]을 항목 여백(rowPadding) 안에 둔다. 항목
    // 판정(글자 점프·끌어 놓기)에는 들지 않는다 — 위젯이 자기 입력을 받는다. widget이 null이면 빌더
    // 상태가 InvalidArgument다.
    void AddWidget(StringView label, const SharedPtr<Element>& widget) noexcept;

    Result<SharedPtr<MenuPanel>> MakePanel() noexcept;

private:
    Result<void> AddRow(StringView label, MenuAction&& action, KeyChord shortcut,
                        MenuAnchor::MenuFactory&& subMenu) noexcept;
    void FlushSeparator() noexcept;

    SharedPtr<MenuContext> context_;
    SharedPtr<MenuPanel> panel_;
    Result<void> status_ = Result<void>::Success();
    bool pendingSeparator_ = false;
    bool hasItems_ = false;
};

} // namespace rocks::ui

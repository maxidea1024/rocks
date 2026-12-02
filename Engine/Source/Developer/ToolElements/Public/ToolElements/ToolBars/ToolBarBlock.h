#pragma once

#include <Base/Guid.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <ToolElements/ToolBars/ToolBarBlockKind.h>
#include <UiFramework/Menus/MenuAction.h>
#include <UiFramework/Menus/MenuBuilder.h>

namespace rocks::ui {

// 위젯 칸을 만드는 factory다(Docs/Design/UiToolkit 32.4절). 툴바용·넘침 메뉴용으로 두 번 부른다 —
// 한 요소는 두 부모에 붙을 수 없다(UE는 같은 인스턴스를 메뉴로 옮긴다).
using ToolBarWidgetFactory = Delegate<Result<SharedPtr<Element>>(Allocator&)>;

// 툴바 블록 하나의 자료다(ToolBarBuilder가 만들고 ToolBar가 소유한다). 툴바 버튼과 넘침 메뉴 항목이
// 같은 블록을 가리켜 같은 동작을 부른다. delegate는 블록이 사는 동안(툴바 수명) 유효해야 한다.
struct ToolBarBlock {
    explicit ToolBarBlock(Allocator& allocator) noexcept : label(allocator), toolTip(allocator) {
    }

    ToolBarBlockKind kind = ToolBarBlockKind::Button;
    String label;
    String toolTip;
    VectorImageKey icon{};
    // 명령 블록이면 명령 id다(툴팁 단축키를 바인딩에서 그때그때 찾는다).
    Optional<Guid> command{};
    // 명령 블록의 체크 표시 종류다(Toggle 블록은 Check).
    MenuCheckKind check = MenuCheckKind::None;
    Delegate<void()> execute{};
    Delegate<bool()> canExecute{};
    Delegate<bool()> isChecked{};
    Delegate<bool()> isVisible{};
    // Toggle 블록(AddToggle)의 바뀜 알림이다(새 체크 값). 명령 토글은 execute를 부른다.
    Delegate<void(bool)> onToggled{};
    // ComboButton 블록의 메뉴 채우기다(넘침 메뉴의 하위 메뉴와 나눠 쓴다).
    SharedPtr<MenuFill> fill{};
    // Widget 블록의 factory다.
    SharedPtr<ToolBarWidgetFactory> widget{};
};

} // namespace rocks::ui

#pragma once

#include <Base/Guid.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Localization/Text.h>
#include <ToolElements/ToolBars/ToolBarBlockKind.h>
#include <ToolElements/ToolBars/ToolBarOverlay.h>
#include <UiFramework/Layout/ClippingRowRule.h>
#include <UiFramework/Menus/MenuAction.h>
#include <UiFramework/Menus/MenuBuilder.h>

namespace rocks::ui {

// 위젯 칸을 만드는 factory다(Docs/Design/UiToolkit 32.4절). 툴바용·넘침 메뉴용으로 두 번 부른다 —
// 한 요소는 두 부모에 붙을 수 없다(UE는 같은 인스턴스를 메뉴로 옮긴다).
using ToolBarWidgetFactory = Delegate<Result<SharedPtr<Element>>(Allocator&)>;

// 툴바 블록 하나의 자료다(ToolBarBuilder가 만들고 ToolBar가 소유한다). 툴바 버튼과 넘침 메뉴 항목이
// 같은 블록을 가리켜 같은 동작을 부른다. delegate는 블록이 사는 동안(툴바 수명) 유효해야 한다.
struct ToolBarBlock {
    ToolBarBlockKind kind = ToolBarBlockKind::Button;
    // 칸 글자와 툴팁 설명이다(빌더가 복제해 쥔다 — 칸·넘침 메뉴가 묶어 언어 전환을 따른다).
    Text label;
    Text toolTip;
    // 칸 글자가 없는 콤보가 넘침 메뉴에서 보일 이름이다(AddIconComboButton — label이 비었을 때만).
    Text menuLabel;
    VectorImageKey icon{};
    // 아이콘 위에 같은 크기로 겹쳐 그리는 아이콘과 그 색이다(UE FSlateIcon overlay — Docs/Design/
    // RocksStrata 44.4.1 5, 비면 겹침 없음).
    VectorImageKey overlayIcon{};
    ColorRef overlayColor{ColorSource::Foreground};
    // 이 칸만의 글자 보이기다(비면 툴바의 값, 그것도 비면 칸 스타일 showLabels).
    Optional<bool> labelVisibility{};
    // 명령 블록이면 명령 id다(툴팁 단축키를 바인딩에서 그때그때 찾는다).
    Optional<Guid> command{};
    // 명령 블록의 체크 표시 종류다(Toggle 블록은 Check).
    MenuCheckKind check = MenuCheckKind::None;
    Delegate<void()> execute{};
    Delegate<bool()> canExecute{};
    Delegate<bool()> isChecked{};
    Delegate<bool()> isVisible{};
    // 툴팁을 열 때의 상태 글이다(CommandAction::describe — 빈 Text면 toolTip).
    Delegate<Text()> describe{};
    // 상태에 따라 바뀌는 칸 글자다(CommandAction::label). 묶이면 단추가 프레임마다 묻고 label은
    // 처음 글이다.
    Delegate<Text()> liveLabel{};
    // 상태에 따라 바뀌는 아이콘이다(CommandAction::icon). 묶이면 단추가 프레임마다 묻고 icon은 처음
    // 아이콘이다.
    Delegate<VectorImageKey()> liveIcon{};

    // 상태에 따라 바뀌는 겹침 그림이다. 묶이면 단추가 프레임마다 묻고 overlayIcon은 쓰지 않는다.
    Delegate<ToolBarOverlay()> liveOverlay{};

    // 지금 보일 겹침 그림이다.
    ToolBarOverlay ShownOverlay() const noexcept {
        return liveOverlay.IsBound() ? liveOverlay.Execute()
                                     : ToolBarOverlay{.icon = overlayIcon, .color = overlayColor};
    }

    // 지금 보일 아이콘이다(liveIcon이 빈 키면 icon).
    VectorImageKey ShownIcon() const noexcept {
        const VectorImageKey live = liveIcon.IsBound() ? liveIcon.Execute() : VectorImageKey{};
        return live == VectorImageKey{} ? icon : live;
    }

    // 지금 보일 칸 글자다(liveLabel이 빈 글이면 label).
    Text ShownLabel() const noexcept {
        if (liveLabel.IsBound()) {
            if (Text live = liveLabel.Execute(); !live.IsEmpty()) {
                return live;
            }
        }

        return label.Clone();
    }

    // 넘침 메뉴에서 보일 이름이다. 값을 보이는 콤보(살아 있는 글)와 칸 글자가 없는 콤보는
    // menuLabel이다.
    const Text& OverflowLabel() const noexcept {
        const bool showsValue = liveLabel.IsBound() && !menuLabel.IsEmpty();
        return label.IsEmpty() || showsValue ? menuLabel : label;
    }

    // Toggle 블록(AddToggle)의 바뀜 알림이다(새 체크 값). 명령 토글은 execute를 부른다.
    Delegate<void(bool)> onToggled{};
    // ComboButton 블록의 메뉴 채우기다(넘침 메뉴의 하위 메뉴와 나눠 쓴다).
    SharedPtr<MenuFill> fill{};
    // ComboButton 블록이 앞 단추의 선택지 콤보다(AddSettingsComboButton — 툴바에서는 세로 말줄임만,
    // 넘침 메뉴에서는 label 하위 메뉴).
    bool settings = false;
    // ComboButton 블록이 분할 콤보다(AddSplitComboButton — 왼쪽은 execute를 부르는 단추, 오른쪽은
    // fill 메뉴를 여는 콤보).
    bool split = false;
    // 툴바가 좁을 때 이 칸이 잘리는 차례와 넘침 메뉴에 나올지다(SetBlockResize).
    ClippingRowRule resize{};
    // ComboButton 블록이 아래 화살표를 보이는가다(SetNextBlockDownArrow).
    bool downArrow = true;
    // Widget 블록의 factory다.
    SharedPtr<ToolBarWidgetFactory> widget{};
};

} // namespace rocks::ui

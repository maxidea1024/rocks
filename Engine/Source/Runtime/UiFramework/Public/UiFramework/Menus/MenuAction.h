#pragma once

#include <Core/Delegate.h>
#include <Localization/Text.h>
#include <UiCore/ColorRef.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::ui {

// 메뉴 항목의 체크 표시 종류다(UE EUserInterfaceActionType ToggleButton·RadioButton·Check).
enum class MenuCheckKind : uint8 {
    None,
    // 켜고 끄는 항목이다. 꺼져 있어도 빈 체크 상자를 보인다.
    Check,
    Radio,
    // 상자 없이, 켜진 동안에만 체크 표시를 보인다. 탭 목록처럼 "지금 그렇다"만 알리는 항목에 쓴다.
    Mark
};

// 메뉴 항목 하나의 동작이다(UE FUIAction + 항목 표시 정보 — Docs/Design/UiToolkit 9.1절 UW7c).
// 체크·라디오 항목은 isChecked로 표시를 정한다. icon은 아이콘 칸(체크 표시가 있으면 그 옆 칸)에
// 그리고, toolTip은 항목에 머무르면 보이는 설명이다(UE 명령 설명 툴팁). 둘 다 비워도 된다. 항목이
// toolTip 문구를 쥐고 툴팁을 열 때 그 창의 언어로 묶는다(Docs/Design/Localization 9.2b절 LZ2b3).
struct MenuAction {
    Delegate<void()> execute{};
    Delegate<bool()> canExecute{};
    Delegate<bool()> isChecked{};
    // 여럿 가운데 일부만 켜졌는지다(UE ECheckBoxState::Undetermined). 참이면 Check 항목이 체크 대신
    // 미정 표시(가로줄)를 그린다. 비우면 미정이 없다. isChecked가 참인 동안에는 묻지 않는다.
    Delegate<bool()> isUndetermined{};
    MenuCheckKind check = MenuCheckKind::None;
    VectorImageKey icon{};
    Text toolTip{};
    // 지금 상태를 말하는 툴팁 글이다. 툴팁을 열 때마다 부르고, 빈 Text를 돌려주면 toolTip을 보인다.
    // toolTip이 비면 툴팁이 없으므로 부르지 않는다.
    Delegate<Text()> describe{};
    // 아이콘 위에 같은 크기·같은 자리로 겹쳐 그리는 아이콘과 그 색이다(UE FSlateIcon overlay —
    // Docs/Design/RocksStrata 44.4.1 5). 툴바 단추·콤보와 메뉴 항목(넘침 메뉴 포함)이 그린다.
    // 아이콘이 없으면 겹침도 그리지 않는다.
    VectorImageKey overlayIcon{};
    ColorRef overlayColor{ColorSource::Foreground};
    // 단축키 칸에 보일 글이다(UE FMenuEntryParams::InputBindingOverride). 키가 아닌
    // 조작("Dbl-Click" 등)을 알릴 때 쓴다. 비어 있으면 AddEntry의 shortcut을 보인다. 툴바에는
    // 보이지 않는다.
    Text keybinding{};
    // 항목 이름 아래에 작고 흐리게 보일 한 줄이다. 고르기 전에 뜻을 알아야 하는 선택에 쓴다. 비면
    // 항목은 한 줄이다. 낭독기에는 요약으로 읽힌다.
    Text description{};
    // 고른 뒤에도 메뉴를 열어 둔다. 한 번에 여러 개를 켜고 끄는 메뉴에 쓴다(UE
    // bShouldCloseWindowAfterMenuSelection의 반대). 하위 메뉴 항목에는 뜻이 없다.
    bool keepsMenuOpen = false;
    // 고를 수는 있지만 지금 바로 쓰지 못하는 항목이다(설치하지 않은 프로그램 등). 이름과 아이콘을
    // 흐리게 그린다. 흐림은 낭독기에 닿지 않으므로 까닭을 toolTip에 적는다.
    bool isDimmed = false;
};

} // namespace rocks::ui

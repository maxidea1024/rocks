#pragma once

#include <Core/Math/Vector4.h>
#include <Core/Optional.h>
#include <UiCore/Styles/ButtonStyle.h>
#include <UiCore/Styles/GlassStyle.h>
#include <UiCore/Styles/TextStyle.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::ui {

// 펼친 메뉴 스타일이다(UE 핵심 스타일 "Menu.*" — Docs/Design/UiToolkit 9.1절 UW7c). 항목 한 줄은
// [체크 칸][아이콘][라벨][단축키][하위 메뉴 표시]이고 rowPadding 안에 놓인다(UE SMenuEntryBlock
// 배치). 체크 칸의 폭은 메뉴 안에서 가장 넓은 체크 표시에 맞춘다. 아이콘 칸은 아이콘이 있는 항목만
// 둔다. 항목 강조는 각지고 패널의 좌우 끝까지 닿는다.
struct MenuStyle {
    StyleBrush background{};
    // 있으면 background를 유리로 그린다(Docs/Design/UiToolkit 43.11절).
    Optional<GlassStyle> glass{};
    StyleBrush outline{};
    Vec4 panelPadding{};
    ButtonStyle row{};
    Vec4 rowPadding{};
    float iconSize = 0.0f;
    Vec4 iconPadding{};
    // 체크 칸의 둘레다. 체크 표시가 없는 메뉴에서도 이 둘레만큼 들여 쓴다.
    Vec4 checkPadding{};
    Vec4 labelPadding{};
    float keybindingGap = 0.0f;
    Vec4 keybindingPadding{};
    float subMenuGap = 0.0f;
    float subMenuIconSize = 0.0f;
    StyleBrush separator{};
    float separatorThickness = 0.0f;
    Vec4 separatorPadding{};
    TextStyle label{};
    // 항목 이름 아래의 둘째 줄이다. 그 줄이 있는 항목은 위아래로 descriptionPadding만큼 더 높다.
    TextStyle description{};
    float descriptionPadding = 0.0f;
    TextStyle keybinding{};
    TextStyle heading{};
    Vec4 headingPadding{};
    VectorImageKey checkIcon{};
    float checkSize = 0.0f;
    // 켜고 끄는 항목(MenuCheckKind::Check)의 체크 상자와 그 안의 표시다. 상자가 없으면
    // (BrushMode::None) 켜졌을 때 checkIcon만 그린다.
    StyleBrush checkBox{};
    float checkBoxSize = 0.0f;
    VectorImageKey checkBoxIcon{};
    // 체크 상자와 라디오의 오른쪽에 붙는 틈이다(UE FCheckBoxStyle 기본 여백).
    float checkGap = 0.0f;
    // 켜면 체크 표시를 아이콘 칸에 그리고, 아이콘이 없는 항목에도 그 칸을 둔다.
    bool sharesIconColumn = false;
    // 켜면 체크 표시를 아이콘 앞이 아니라 항목의 오른쪽 끝에 그린다.
    bool checksAtEnd = false;
    VectorImageKey subMenuIcon{};
    StyleBrush radioOff{};
    StyleBrush radioPressed{};
    StyleBrush radioOn{};
    float radioSize = 0.0f;
    // 긴 메뉴(허용 높이를 넘는 패널)의 스크롤 위치 표시다 — 오른쪽 안쪽의 얇은 둥근 막대.
    StyleBrush scrollThumb{};
    float scrollThumbWidth = 0.0f;
    bool operator==(const MenuStyle&) const noexcept = default;
};

} // namespace rocks::ui

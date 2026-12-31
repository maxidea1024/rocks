#pragma once

#include <Core/Math/Vector4.h>
#include <Core/Optional.h>
#include <UiCore/Styles/ButtonStyle.h>
#include <UiCore/Styles/GlassStyle.h>
#include <UiCore/Styles/TextStyle.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::ui {

// 펼친 메뉴 스타일이다(UE 핵심 스타일 "Menu.*" — Docs/Design/UiToolkit 9.1절 UW7c). 항목 한 줄은
// [아이콘·체크 칸][라벨][단축키][하위 메뉴 표시]이고 rowPadding 안에 놓인다(UE SMenuEntryBlock
// 배치). 항목 강조와 패널은 둥근 상자이고 항목은 패널 안쪽 panelPadding만큼 들여 놓는다(UE는 각진
// 강조가 패널 끝까지 닿는다 — 강조 경계가 또렷한 VS Code식으로 개선).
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
    // 켜면 체크 표시를 아이콘 앞이 아니라 항목의 오른쪽 끝에 그린다.
    bool checksAtEnd = false;
    VectorImageKey subMenuIcon{};
    StyleBrush radioOff{};
    StyleBrush radioOn{};
    float radioSize = 0.0f;
    // 긴 메뉴(허용 높이를 넘는 패널)의 스크롤 위치 표시다 — 오른쪽 안쪽의 얇은 둥근 막대.
    StyleBrush scrollThumb{};
    float scrollThumbWidth = 0.0f;
    bool operator==(const MenuStyle&) const noexcept = default;
};

} // namespace rocks::ui

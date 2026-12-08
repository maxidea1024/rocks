#pragma once

#include <Core/Optional.h>
#include <UiCore/StackLayout.h>
#include <UiCore/Styles/ActionButtonKind.h>
#include <UiCore/Styles/ButtonStyle.h>
#include <UiCore/Styles/ComboButtonStyle.h>
#include <UiCore/Styles/TextStyle.h>
#include <UiCore/ThemeColors.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::ui {

// 동작 버튼 내용 값이다(UE FToolWidgetsStylePrivate::FActionButton — ToolWidgetsStylePrivate.h
// 21–25행: 버튼 높이 22, 아이콘 높이 16, 아이콘·글자 간격 3, 세로 여백 (22 − 16) / 2 = 3, 가로 여백
// 2).
inline constexpr float ActionButtonIconHeight = 16;
inline constexpr float ActionButtonIconLabelSpacing = 3;
inline constexpr float ActionButtonHorizontalPadding = 2;
inline constexpr float ActionButtonVerticalPadding = 3;

// 동작 버튼 등록 이름이다(UE FToolWidgetsStyle — ToolWidgetsStyle.cpp 68·78·89·97행. Simple 콤보·
// Simple·Primary는 "SimpleComboButton"·"SimpleButton"·"PrimaryButton" — 113·128·145행, 단추·콤보
// 스타일과 이름이 같아도 형식이 달라 다른 항목이다). 항목은 EditorStyle 집합에 있다(Docs/Design/
// UiToolkit 42.7절 UWS3c3a).
inline constexpr StringView ActionButtonStyleName = "ActionButton";
inline constexpr StringView PositiveActionButtonStyleName = "PositiveActionButton";
inline constexpr StringView NegativeActionButtonWarningStyleName = "NegativeActionButton.Warning";
inline constexpr StringView NegativeActionButtonErrorStyleName = "NegativeActionButton.Error";

// 동작 버튼 종류별 스타일이다(UE FActionButtonStyle — ToolWidgetsStyle.cpp 45–147행).
// contentPadding·comboContentPadding은 UE ModifyContentPadding처럼 기본 (2, 3)의 위·아래를 버튼
// 스타일 NormalPadding 위 값으로 바꾼 것이다(16–21행 — 빼지 않는다). iconButton은 아이콘이 있을
// 때의 버튼 스타일(Primary만 다르다)이다. 안에 든 단추·콤보 스타일은 집합을 지을 때 복사한 값이다
// (UE와 같다 — 실행 중 "SimpleButton" 단추 항목만 바꿔도 따르지 않는다).
struct ActionButtonStyle {
    ButtonStyle button{};
    ButtonStyle iconButton{};
    // 글자가 없을 때의 단추다(비우면 글자 있을 때와 같다 — "SimpleButton" 항목만 아이콘 전용
    // SimpleButton, UE SSimpleButton 34행). 있으면 내용 여백 세로는 이 단추의 보통 위 여백이다.
    Optional<ButtonStyle> textlessButton{};
    // 콤보 스타일이다(UE ComboButtonStyle — 내림 화살표 brush).
    ComboButtonStyle comboButton{};
    // 콤보일 때 내용 여백이다(UE ComboButtonContentPadding).
    Vec4 comboContentPadding{};
    Optional<VectorImageKey> icon{};
    // 비우면 전경색(UE FSlateColor::UseForeground)이다.
    Optional<ThemeSlot> iconTint{};
    TextStyle text{};
    Vec4 contentPadding{};
    StackAlignment horizontalAlignment = StackAlignment::Center;
    bool operator==(const ActionButtonStyle&) const noexcept = default;
};

// 종류의 기본 스타일이다(기본 단계로 지은 값). combo는 메뉴를 여는 콤보 버튼인지다(Simple만
// "SimpleComboButton" 항목이 따로 있다).
ROCKS_UICORE_API const ActionButtonStyle& DefaultActionButtonStyle(ActionButtonKind kind,
                                                                   bool combo = false) noexcept;
// 종류의 등록 이름이다(위 상수 — Simple 콤보는 "SimpleComboButton", Simple은 "SimpleButton",
// Primary는 "PrimaryButton").
ROCKS_UICORE_API StringView ActionButtonStyleKey(ActionButtonKind kind,
                                                 bool combo = false) noexcept;

} // namespace rocks::ui

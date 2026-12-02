#pragma once

#include <Core/Optional.h>
#include <UiCore/StackLayout.h>
#include <UiCore/Styles/ActionButtonKind.h>
#include <UiCore/Styles/ButtonStyle.h>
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

// 동작 버튼 종류별 스타일이다(UE FActionButtonStyle — ToolWidgetsStyle.cpp 45–147행).
// contentPadding은 UE ModifyContentPadding처럼 기본 (2, 3)의 위·아래를 버튼 스타일 NormalPadding
// 위 값으로 바꾼 것이다(16–21행 — 빼지 않는다). iconButton은 아이콘이 있을 때의 버튼
// 스타일(Primary만 다르다)이다. Simple은 글자가 없으면 아이콘 전용 SimpleButtonStyle을 쓴다(UE
// SSimpleButton 34행 — ActionButton이 고른다).
struct ActionButtonStyle {
    ButtonStyle button{};
    ButtonStyle iconButton{};
    Optional<VectorImageKey> icon{};
    // 비우면 전경색(UE FSlateColor::UseForeground)이다.
    Optional<ThemeSlot> iconTint{};
    TextStyle text{};
    Vec4 contentPadding{};
    StackAlignment horizontalAlignment = StackAlignment::Center;
    bool operator==(const ActionButtonStyle&) const noexcept = default;
};

// 종류의 기본 스타일이다.
ROCKS_UICORE_API const ActionButtonStyle& DefaultActionButtonStyle(ActionButtonKind kind) noexcept;

} // namespace rocks::ui

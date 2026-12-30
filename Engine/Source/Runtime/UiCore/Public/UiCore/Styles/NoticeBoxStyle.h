#pragma once

#include <UiCore/ThemeColors.h>

namespace rocks::ui {

// 알림 상자 스타일이다(Docs/Design/UiToolkit 31.10절 — Rocks 키 "NoticeBox", UE SWarningOrErrorBox
// 고정값과 RoundedWarning·RoundedError 브러시): 여백 16, 아이콘 24, 아이콘 뒤 16, 둥근 4 외곽선 1,
// 종류 색 (경고 Warning·오류 Error·정보 Primary — 정보는 Rocks 추가). 기본값(UE SWarningOrErrorBox
// Padding 16·아이콘 뒤 16, RoundedWarning·RoundedError 반경 4· 외곽선 1)이다.
inline constexpr float NoticeBoxPadding = 16.0f;
inline constexpr float NoticeBoxIconSize = 24.0f;
inline constexpr float NoticeBoxIconGap = 16.0f;
inline constexpr float NoticeBoxCornerRadius = 4.0f;
inline constexpr float NoticeBoxOutline = 1.0f;

// 멤버 기본값이 곧 기본 스타일이다(DefaultNoticeBoxStyle과 같다).
struct NoticeBoxStyle {
    float padding = NoticeBoxPadding;
    // 아이콘 앞에 padding 말고 더 두는 여백이다(UE 새 프로젝트 창의 (8,4,4,4) 같은 상자).
    float leadingInset = 0.0f;
    // 글(내용이 있으면 내용) 뒤에 padding 말고 더 두는 여백이다.
    float trailingInset = 0.0f;
    float iconSize = NoticeBoxIconSize;
    float iconGap = NoticeBoxIconGap;
    float cornerRadius = NoticeBoxCornerRadius;
    float outline = NoticeBoxOutline;
    ThemeSlot warning = ThemeSlot::Warning;
    ThemeSlot error = ThemeSlot::Error;
    ThemeSlot info = ThemeSlot::Primary;
    bool operator==(const NoticeBoxStyle&) const noexcept = default;
};

} // namespace rocks::ui

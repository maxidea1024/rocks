#pragma once

#include <UiCore/Styles/StyleBrush.h>
#include <UiCore/Styles/TextStyle.h>
#include <UiCore/ThemeColors.h>

namespace rocks::ui {

// Output Log 글자 크기다(UE "Log.Normal" DEFAULT_FONT("Mono", 9) — StarshipCoreStyle.cpp
// 900–901행).
inline constexpr float OutputLogFontSize = 9.0f;
// 목록 바탕 모서리 반경이다(UE "Log.TextBox" Common/WhiteGroupBorder 9분할 여백 4).
inline constexpr float OutputLogBackgroundRadius = 4.0f;

// Output Log 스타일이다(Docs/Design/UiToolkit 37.3절 — 앱 스타일 키 "OutputLog", UE "Log.Normal"·
// "Log.Warning"·"Log.Error"·"Log.TextBox" 900–924행): 줄 글자(Mono 9 Foreground), 경고·오류 줄
// 색(Warning·Error), 목록 바탕(Recessed). 멤버 기본값이 곧 기본 스타일이다(DefaultOutputLogStyle과
// 같다).
//
// 여백(42.7절 UWS3b1 — 기본 단계 값): 길이는 논리 단위(배율 1의 px)다.
// - outerPadding: 부품 네 변 바깥 여백 3(xSmall — UE SOutputLog ChildSlot Padding(3) 1329행).
// - barGap: 검색 상자와 Filters 단추 사이 4(small — UE 1341행 Padding(0, 0, 4, 0)), 위 줄과 목록
//   사이 4(UE 1336행 위 줄 칸 (0, 4, 0, 4)의 아래 — 위쪽 4는 두지 않는다(Rocks), UE는 바깥 3에
//   더해 위 줄 위가 7), 목록과 입력 줄
//   사이 4(Rocks 값 — UE 입력 줄 칸은 여백 없음).
// - textInset: 목록 글자 왼쪽 안 여백 4(small — Rocks 값. UE "Log.TextBox"는
//   NormalEditableTextBox 안 여백 (8, 3, 8, 4)이고 4는 9분할 이미지 여백이다 — 목록 바탕 반경 안에
//   글자를 붙여 한 줄을 더 넓게 쓴다).
// - filterLabelGap: Filters 단추 아이콘과 글자 사이 2(xxSmall — UE 1369행 Padding(2, 0, 0, 0)).
struct OutputLogStyle {
    TextStyle text{{Typeface::Mono, OutputLogFontSize}, {ColorSource::Foreground}};
    ThemeSlot warning = ThemeSlot::Warning;
    ThemeSlot error = ThemeSlot::Error;
    StyleBrush background = StyleBrush::RoundedBox(ThemeSlot::Recessed, OutputLogBackgroundRadius);
    float outerPadding = 3.0f;
    float barGap = 4.0f;
    float textInset = 4.0f;
    float filterLabelGap = 2.0f;
    bool operator==(const OutputLogStyle&) const noexcept = default;
};

} // namespace rocks::ui

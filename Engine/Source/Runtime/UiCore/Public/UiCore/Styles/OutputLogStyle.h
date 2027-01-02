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
// - barGap: 위 줄의 위와 아래 4, 검색 상자와 Filters 단추 사이 4(small — UE 1336행 (0, 4, 0, 4),
//   1341행 (0, 0, 4, 0)). 목록과 입력 줄은 붙는다(UE 1438행).
// - listPadding: 목록 바탕과 글자 사이다(왼쪽, 위, 오른쪽, 아래 — UE "Log.TextBox"가 물려받는
//   NormalEditableTextBox 안 여백 (8, 3, 8, 4)). 오른쪽 8은 스크롤 막대가 바탕 끝에 붙게 0이다
//   (UE도 막대는 안 여백 밖이다).
// - filterLabelGap: Filters와 Settings 단추의 아이콘과 글자 사이 2(xxSmall — UE 1369행
//   Padding(2, 0, 0, 0)).
struct OutputLogStyle {
    TextStyle text{{Typeface::Mono, OutputLogFontSize}, {ColorSource::Foreground}};
    ThemeSlot warning = ThemeSlot::Warning;
    ThemeSlot error = ThemeSlot::Error;
    StyleBrush background = StyleBrush::RoundedBox(ThemeSlot::Recessed, OutputLogBackgroundRadius);
    float outerPadding = 3.0f;
    float barGap = 4.0f;
    Vec4 listPadding{8, 3, 0, 4};
    float filterLabelGap = 2.0f;
    bool operator==(const OutputLogStyle&) const noexcept = default;
};

} // namespace rocks::ui

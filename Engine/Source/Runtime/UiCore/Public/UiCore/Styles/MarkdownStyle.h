#pragma once

#include <Core/Math/Vector4.h>
#include <Core/Optional.h>
#include <UiCore/ColorRef.h>

namespace rocks::ui {

// 마크다운 뷰 스타일이다(Docs/Design/UiToolkit 28.3절 — UE에 없음, 값은 GitHub 기본 모양). 앱
// 스타일 키 "Markdown"으로 찾는다(20.11절). 길이는 논리 단위(배율 1의 px)다.
//
// - lineHeightScale: 글줄 간격의 배수. 1은 글꼴의 줄 높이다.
// - blockSpacing·headingSpacing·itemSpacing: 블록 사이, 제목 위, 목록 항목 사이 간격.
// - headingScale: 제목 수준 1–6의 글꼴 크기 비율(기본 글꼴 대비, 굵게).
// - headingRule: H1·H2 아래 선과 글 사이 간격.
// - codePadding·codeBackground: 코드 블록 안쪽 여백·바탕.
// - quoteIndent·quoteBarWidth·quoteBar·quoteText: 인용 들여쓰기·막대 폭·막대 색·글자색.
// - listMinMarkerWidth·listMarkerGap·bulletSize·taskBoxSize: 목록 표지 열 최소 폭, 표지와 글 사이,
//   순서 없는 표지 도형 지름, 작업 항목 체크 상자 한 변.
// - rule·ruleThickness: 구분선·제목 선·표 선 색과 두께.
// - codeRadius: 코드 블록 바탕의 모서리 반경.
// - inlineCode·inlineCodeRadius: 문장 안 코드의 바탕과 모서리 반경. 반경이 0이면 줄 높이를 채운다.
// - inlineCodeText: 문장 안 코드의 글자색. 없으면 둘레 글의 색이다.
// - cellPadding·tableHeader: 표 셀 안쪽 여백(왼쪽·위·오른쪽·아래), 머리 줄 바탕.
// - tableHeaderBold·tableHeaderText: 머리 줄의 굵기와 글자색. 색이 없으면 본문의 색이다.
// - tableText: 나머지 칸의 글자색. 없으면 본문의 색이다.
// - tableRows: 켜면 칸의 선 대신 줄마다 바탕(tableRow)을 그리고 표를 줄 끝까지 넓힌다. 줄들이 한
//   덩어리로 보이게 첫 줄의 위와 마지막 줄의 아래 모서리만 둥글다(tableRowRadius). 머리 줄은 바탕이
//   없다. tableRowGap은 줄 사이 간격이다.
struct MarkdownStyle {
    // 제목 수준 수다(H1–H6).
    static constexpr usize HeadingLevels = 6;

    float lineHeightScale = 1.0f;
    float blockSpacing = 8.0f;
    float headingSpacing = 12.0f;
    float itemSpacing = 4.0f;
    float headingScale[HeadingLevels] = {2.0f, 1.5f, 1.25f, 1.0f, 0.875f, 0.85f};
    float headingRule = 4.0f;
    float codePadding = 8.0f;
    ColorRef codeBackground = ColorRef::FromTheme(ThemeSlot::Input);
    float codeRadius = 0.0f;
    ColorRef inlineCode = ColorRef::FromTheme(ThemeSlot::Input);
    float inlineCodeRadius = 3.0f;
    Optional<ColorRef> inlineCodeText{};
    float quoteIndent = 12.0f;
    float quoteBarWidth = 3.0f;
    ColorRef quoteBar = ColorRef::FromTheme(ThemeSlot::White25);
    ColorRef quoteText = ColorRef::FromTheme(ThemeSlot::Foreground);
    float listMinMarkerWidth = 16.0f;
    float listMarkerGap = 6.0f;
    float bulletSize = 5.0f;
    float taskBoxSize = 12.0f;
    ColorRef rule = ColorRef::FromTheme(ThemeSlot::White25);
    float ruleThickness = 1.0f;
    Vec4 cellPadding{6.0f, 4.0f, 6.0f, 4.0f};
    ColorRef tableHeader = ColorRef::FromTheme(ThemeSlot::Header);
    bool tableHeaderBold = true;
    Optional<ColorRef> tableHeaderText{};
    Optional<ColorRef> tableText{};
    bool tableRows = false;
    ColorRef tableRow = ColorRef::FromTheme(ThemeSlot::Panel);
    float tableRowRadius = 0.0f;
    float tableRowGap = 0.0f;
    bool operator==(const MarkdownStyle&) const noexcept = default;
};

} // namespace rocks::ui

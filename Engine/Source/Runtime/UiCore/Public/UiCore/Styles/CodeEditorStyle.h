#pragma once

#include <Core/Text/StringView.h>
#include <UiCore/ColorRef.h>

namespace rocks::ui {

// 코드 편집기 스타일의 등록 이름이다.
inline constexpr StringView CodeEditorStyleName = "CodeEditor";

// 구문 조각의 글자색이다(UE SyntaxHighlight.SourceCode.*).
struct CodeSyntaxColors {
    // 이름처럼 아래에 들지 않는 글자다.
    ColorRef text{};
    ColorRef operators{};
    ColorRef keyword{};
    ColorRef type{};
    // 자료의 키 이름이다(JSON·YAML).
    ColorRef property{};
    ColorRef string{};
    ColorRef number{};
    ColorRef comment{};
    ColorRef preprocessor{};
    ColorRef error{};
    bool operator==(const CodeSyntaxColors&) const noexcept = default;
};

// 코드 편집기의 색과 여백이다(Docs/Design/UiToolkit 53.13.4·53.13.7절). 기본값은
// DefaultCodeEditorStyle이다.
//
// 사용 예:
//   CodeEditorStyle style = DefaultCodeEditorStyle();
//   style.syntax.keyword = ColorRef::FromTheme(ThemeSlot::AccentPurple);
//   (void)view->SetStyle(style);
struct CodeEditorStyle {
    ColorRef background{};
    // caret이 있는 줄의 띠다. 색에 불투명도를 곱한다.
    ColorRef currentLine{};
    float currentLineOpacity = 0.0f;
    ColorRef selection{};
    // 초점이 없을 때의 선택이다.
    ColorRef inactiveSelection{};
    // 찾은 자리다. 색에 불투명도를 곱한다.
    ColorRef searchMatch{};
    float searchMatchOpacity = 0.0f;
    ColorRef caret{};
    // IME 조합 중인 글자의 점선 밑줄이다.
    ColorRef composition{};
    ColorRef lineNumber{};
    ColorRef currentLineNumber{};
    CodeSyntaxColors syntax{};
    // 진단의 물결 밑줄과 표지다.
    ColorRef diagnosticError{};
    ColorRef diagnosticWarning{};
    ColorRef diagnosticInfo{};
    // 줄 번호의 양옆과, 줄 번호 칸과 글자 사이다.
    float gutterGap = 0.0f;
    float textGap = 0.0f;
    // 찾기 칸의 바탕과, 칸 둘레와 부품 사이다.
    ColorRef findBar{};
    float findBarGap = 0.0f;
    bool operator==(const CodeEditorStyle&) const noexcept = default;
};

// 모든 색을 그릴 수 있고, 불투명도가 0–1이며, 여백이 0 이상 유한수인지다.
ROCKS_UICORE_API bool IsValidCodeEditorStyle(const CodeEditorStyle& style) noexcept;

} // namespace rocks::ui

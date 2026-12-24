#include "CoreStyleBuilders.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <UiCore/Styles/CoreStyles.h>

namespace rocks::ui {

namespace {

constexpr float CodeCurrentLineOpacity = 0.05f;
constexpr float CodeSearchMatchOpacity = 0.35f;

ColorRef SyntaxColor(uint8 red, uint8 green, uint8 blue) noexcept {
    return ColorRef::Specified(LinearColor::FromSRGB({red, green, blue, 255}));
}

} // namespace

bool IsValidCodeEditorStyle(const CodeEditorStyle& style) noexcept {
    const CodeSyntaxColors& syntax = style.syntax;
    for (const ColorRef* color : {&style.background,
                                  &style.currentLine,
                                  &style.selection,
                                  &style.inactiveSelection,
                                  &style.searchMatch,
                                  &style.findBar,
                                  &style.caret,
                                  &style.composition,
                                  &style.lineNumber,
                                  &style.currentLineNumber,
                                  &syntax.text,
                                  &syntax.operators,
                                  &syntax.keyword,
                                  &syntax.type,
                                  &syntax.string,
                                  &syntax.number,
                                  &syntax.comment,
                                  &syntax.preprocessor,
                                  &syntax.error,
                                  &style.diagnosticError,
                                  &style.diagnosticWarning,
                                  &style.diagnosticInfo}) {
        if (!color->IsValid()) {
            return false;
        }
    }

    return style.currentLineOpacity >= 0 && style.currentLineOpacity <= 1 &&
           style.searchMatchOpacity >= 0 && style.searchMatchOpacity <= 1 &&
           math::IsFinite(style.gutterGap) && style.gutterGap >= 0 &&
           math::IsFinite(style.textGap) && style.textGap >= 0 &&
           math::IsFinite(style.findBarGap) && style.findBarGap >= 0;
}

const CodeEditorStyle& DefaultCodeEditorStyle() noexcept {
    static const CodeEditorStyle style = detail::MakeCodeEditorStyle(DefaultStyleMetrics());
    return style;
}

const CodeSyntaxColors& LightCodeSyntaxColors() noexcept {
    // Visual Studio 밝은 테마의 색조를 명암비에 맞춰 조금 어둡게 한 값이다.
    static const CodeSyntaxColors colors{.text = SyntaxColor(31, 31, 31),
                                         .operators = SyntaxColor(0, 0, 0),
                                         .keyword = SyntaxColor(0, 0, 255),
                                         .type = SyntaxColor(31, 100, 125),
                                         .string = SyntaxColor(163, 21, 21),
                                         .number = SyntaxColor(6, 105, 70),
                                         .comment = SyntaxColor(0, 110, 0),
                                         .preprocessor = SyntaxColor(150, 0, 190),
                                         .error = SyntaxColor(200, 0, 0)};
    return colors;
}

namespace detail {

CodeEditorStyle MakeCodeEditorStyle(const StyleMetrics& metrics) noexcept {
    const EditableTextStyle& edit = DefaultEditableTextStyle();
    CodeEditorStyle code;
    code.background = ColorRef::FromTheme(ThemeSlot::Input);
    code.currentLine = ColorRef::FromTheme(ThemeSlot::Foreground);
    code.currentLineOpacity = CodeCurrentLineOpacity;
    code.selection = edit.selection;
    code.inactiveSelection = ColorRef::FromTheme(ThemeSlot::SelectInactive);
    code.searchMatch = ColorRef::FromTheme(ThemeSlot::AccentYellow);
    code.searchMatchOpacity = CodeSearchMatchOpacity;
    code.caret = edit.caret;
    code.composition = edit.composition;
    code.lineNumber = ColorRef::FromTheme(ThemeSlot::Hover2);
    code.currentLineNumber = ColorRef::FromTheme(ThemeSlot::ForegroundHover);
    const NoticeBoxStyle notice;
    code.diagnosticError = ColorRef::FromTheme(notice.error);
    code.diagnosticWarning = ColorRef::FromTheme(notice.warning);
    code.diagnosticInfo = ColorRef::FromTheme(notice.info);
    code.gutterGap = metrics.spacing.medium;
    code.textGap = metrics.spacing.small;
    code.findBar = ColorRef::FromTheme(ThemeSlot::Panel);
    code.findBarGap = metrics.spacing.small;
    // UE StarshipStyle.cpp 8853–8861행이다. 타입 이름은 UE에 없어 Visual Studio의 색을 쓴다.
    code.syntax.text = SyntaxColor(189, 183, 107);
    code.syntax.operators = SyntaxColor(220, 220, 220);
    code.syntax.keyword = SyntaxColor(86, 156, 214);
    code.syntax.type = SyntaxColor(78, 201, 176);
    code.syntax.string = SyntaxColor(214, 157, 133);
    code.syntax.number = SyntaxColor(181, 206, 168);
    code.syntax.comment = SyntaxColor(87, 166, 74);
    code.syntax.preprocessor = SyntaxColor(188, 98, 171);
    code.syntax.error = ColorRef::FromTheme(ThemeSlot::Error);
    return code;
}

} // namespace detail

} // namespace rocks::ui

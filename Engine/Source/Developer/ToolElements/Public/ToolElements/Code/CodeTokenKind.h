#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 구문 조각의 종류다(Docs/Design/UiToolkit 53.13.3절 — UE SyntaxHighlight.SourceCode.*에 타입
// 이름을 더했다). 색은 CodeEditorStyle이 정한다.
enum class CodeTokenKind : uint8 {
    // 이름·공백 등 나머지다.
    Text,
    Operator,
    Keyword,
    Type,
    // 자료의 키 이름이다(JSON·YAML). 값인 글과 가른다.
    Property,
    String,
    Number,
    Comment,
    Preprocessor,
    Error
};

} // namespace rocks::ui

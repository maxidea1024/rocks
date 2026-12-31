#include "CodeSyntaxColor.h"

namespace rocks::ui {

const ColorRef& SyntaxColorOf(const CodeSyntaxColors& colors, CodeTokenKind kind) noexcept {
    switch (kind) {
    case CodeTokenKind::Text:
        break;
    case CodeTokenKind::Operator:
        return colors.operators;
    case CodeTokenKind::Keyword:
        return colors.keyword;
    case CodeTokenKind::Type:
        return colors.type;
    case CodeTokenKind::Property:
        return colors.property;
    case CodeTokenKind::String:
        return colors.string;
    case CodeTokenKind::Number:
        return colors.number;
    case CodeTokenKind::Comment:
        return colors.comment;
    case CodeTokenKind::Preprocessor:
        return colors.preprocessor;
    case CodeTokenKind::Error:
        return colors.error;
    }

    return colors.text;
}

} // namespace rocks::ui

#include <PlumeCompiler/PlumeCodeOperator.h>

// Plume 코드 연산자 기호다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.9-OptimizeAndCode.ko.md
// PU4d3).
namespace rocks {

StringView PlumeCodeOperatorText(PlumeCodeOperator operation) noexcept {
    switch (operation) {
    case PlumeCodeOperator::None:
        return StringView();
    case PlumeCodeOperator::Assign:
        return "=";
    case PlumeCodeOperator::AddAssign:
        return "+=";
    case PlumeCodeOperator::SubtractAssign:
        return "-=";
    case PlumeCodeOperator::MultiplyAssign:
        return "*=";
    case PlumeCodeOperator::DivideAssign:
        return "/=";
    case PlumeCodeOperator::RemainderAssign:
        return "%=";
    case PlumeCodeOperator::BitAndAssign:
        return "&=";
    case PlumeCodeOperator::BitOrAssign:
        return "|=";
    case PlumeCodeOperator::BitXorAssign:
        return "^=";
    case PlumeCodeOperator::ShiftLeftAssign:
        return "<<=";
    case PlumeCodeOperator::ShiftRightAssign:
        return ">>=";
    case PlumeCodeOperator::Increment:
        return "++";
    case PlumeCodeOperator::Decrement:
        return "--";
    case PlumeCodeOperator::Negate:
    case PlumeCodeOperator::Subtract:
        return "-";
    case PlumeCodeOperator::Plus:
    case PlumeCodeOperator::Add:
        return "+";
    case PlumeCodeOperator::LogicalNot:
        return "!";
    case PlumeCodeOperator::BitNot:
        return "~";
    case PlumeCodeOperator::Multiply:
        return "*";
    case PlumeCodeOperator::Divide:
        return "/";
    case PlumeCodeOperator::Remainder:
        return "%";
    case PlumeCodeOperator::ShiftLeft:
        return "<<";
    case PlumeCodeOperator::ShiftRight:
        return ">>";
    case PlumeCodeOperator::Less:
        return "<";
    case PlumeCodeOperator::LessEqual:
        return "<=";
    case PlumeCodeOperator::Greater:
        return ">";
    case PlumeCodeOperator::GreaterEqual:
        return ">=";
    case PlumeCodeOperator::Equal:
        return "==";
    case PlumeCodeOperator::NotEqual:
        return "!=";
    case PlumeCodeOperator::BitAnd:
        return "&";
    case PlumeCodeOperator::BitXor:
        return "^";
    case PlumeCodeOperator::BitOr:
        return "|";
    case PlumeCodeOperator::LogicalAnd:
        return "&&";
    case PlumeCodeOperator::LogicalOr:
        return "||";
    }

    return StringView();
}

} // namespace rocks

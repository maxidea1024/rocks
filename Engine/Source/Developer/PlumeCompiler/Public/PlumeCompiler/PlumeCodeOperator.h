#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

// Plume 코드 연산자다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.9-OptimizeAndCode.ko.md
// PU4d3). Assign 마디는 대입 종류, Step은 Increment·Decrement, Unary·Binary는 연산이다. 그 밖
// 마디는 None이다. 뜻은 HLSL(C)과 같다.
//
// 사용 예:
//   const StringView symbol = PlumeCodeOperatorText(PlumeCodeOperator::ShiftLeftAssign); // "<<="
namespace rocks {

enum class PlumeCodeOperator : uint8 {
    None,
    // 대입.
    Assign,
    AddAssign,
    SubtractAssign,
    MultiplyAssign,
    DivideAssign,
    RemainderAssign,
    BitAndAssign,
    BitOrAssign,
    BitXorAssign,
    ShiftLeftAssign,
    ShiftRightAssign,
    // 증감 문장.
    Increment,
    Decrement,
    // 단항.
    Negate,
    Plus,
    LogicalNot,
    BitNot,
    // 이항.
    Add,
    Subtract,
    Multiply,
    Divide,
    Remainder,
    ShiftLeft,
    ShiftRight,
    Less,
    LessEqual,
    Greater,
    GreaterEqual,
    Equal,
    NotEqual,
    BitAnd,
    BitXor,
    BitOr,
    LogicalAnd,
    LogicalOr
};

// 연산자의 원문 기호다(None은 빈 문자열). 나무 글과 편집기 진단이 쓴다.
ROCKS_PLUMECOMPILER_API StringView PlumeCodeOperatorText(PlumeCodeOperator operation) noexcept;

} // namespace rocks

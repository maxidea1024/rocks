#pragma once

#include <Base/Types.h>

// Plume 코드 낱말 종류다(PlumeCodeLexer — 6.12.9절 PU4d3 어휘). 모듈 밖에 보이지 않는다.
namespace rocks::plume_compiler_detail {

enum class PlumeCodeTokenKind : uint8 {
    End,
    // 식별자 갈래.
    Name,
    TypeWord,
    ConstWord,
    IfWord,
    ElseWord,
    ForWord,
    TrueWord,
    FalseWord,
    UnsupportedWord,
    // 수: IntNegativeOnly는 십진 2147483648(단항 '-' 바로 뒤에서만 INT32_MIN).
    Int,
    IntNegativeOnly,
    Float,
    // 기호(연산자는 Operator + operation).
    Operator,
    LeftParen,
    RightParen,
    LeftBrace,
    RightBrace,
    LeftBracket,
    RightBracket,
    Semicolon,
    Comma,
    Dot,
    Question,
    Colon,
    // 어휘 결함(code에 메시지 code — 파서가 닿을 때 알린다).
    Error
};

} // namespace rocks::plume_compiler_detail

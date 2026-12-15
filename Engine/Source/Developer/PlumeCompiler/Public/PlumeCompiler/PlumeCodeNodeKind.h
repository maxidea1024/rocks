#pragma once

#include <Base/Types.h>

// Plume 코드 구문 나무 마디 종류다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.9-OptimizeAndCode.ko.md PU4d3 구현 세부). 자식 순서는 종류마다 정해져 있다(아래 주석).
//
// 사용 예:
//   if (node.kind == PlumeCodeNodeKind::Binary && node.operation == PlumeCodeOperator::Add) { }
namespace rocks {

enum class PlumeCodeNodeKind : uint8 {
    // 뿌리: 문장 몸(자식 문장들)·식 꼴(자식 식 하나).
    Body,
    Expression,
    // 문장.
    Empty,            // ';' 또는 for의 빈 칸
    Block,            // 자식 문장들
    Declaration,      // text 타입 낱말, 자식 Declarator들
    ConstDeclaration, // 'const' 선언(Declaration과 같은 꼴)
    Declarator,       // text 이름, 자식 초기 식 0·1개
    Assign,           // operation 대입 종류, 자식 대상·값
    Step,             // operation Increment·Decrement, 자식 대상(앞·뒤 꼴은 같다)
    If,               // 자식 조건·then·else(0·1개)
    For,              // 자식 초기·조건·갱신·몸(없는 칸은 Empty)
    // 식.
    IntLiteral,   // literal은 int32 bit(2의 보수)
    FloatLiteral, // literal은 float bit
    BoolLiteral,  // literal 0·1
    Name,         // text 이름
    Member,       // text 이름(필드·swizzle), 자식 대상
    Index,        // 자식 대상·index
    Call,         // text 함수 이름, 자식 인자들
    Construct,    // text 타입 낱말, 자식 인자들(float3(a, b, c))
    Cast,         // text 타입 낱말, 자식 하나((float3)x)
    Unary,        // operation, 자식 하나
    Binary,       // operation, 자식 왼쪽·오른쪽
    Conditional   // 자식 조건·참·거짓
};

} // namespace rocks

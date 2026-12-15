#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>
#include <PlumeCompiler/PlumeCodeNodeKind.h>
#include <PlumeCompiler/PlumeCodeOperator.h>

// Plume 코드 구문 나무의 마디 하나다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.9-OptimizeAndCode.ko.md PU4d3).
// - line·column: 마디 첫 낱말 자리(1부터, 열은 코드 포인트 수 — 탭은 한 열).
// - symbolLine·symbolColumn: 연산 기호 자리다(Binary·Assign·Step 연산자, Member 멤버 이름,
//   Index '[', Conditional '?'). 기호가 없는 마디는 0이다 — 연산 결함은 이 자리에 낸다.
// - text: 이름·타입 낱말·수 원문이다(원문 code를 빌린다 — 나무 수명 ≤ 원문). 연산 마디는 연산자
//   기호다.
// - literal: 수 마디의 32 bit(IntLiteral 2의 보수, FloatLiteral float bit, BoolLiteral 0·1).
// - firstChild·childCount: PlumeCodeTree::children 안 자식 번호 구간이다.
//
// 사용 예:
//   for (uint32 index = 0; index < node.childCount; ++index) {
//       const PlumeCodeNode& child = tree.nodes[tree.children[node.firstChild + index]];
//   }
namespace rocks {

struct PlumeCodeNode {
    PlumeCodeNodeKind kind = PlumeCodeNodeKind::Empty;
    PlumeCodeOperator operation = PlumeCodeOperator::None;
    uint32 line = 0;
    uint32 column = 0;
    uint32 symbolLine = 0;
    uint32 symbolColumn = 0;
    StringView text;
    uint32 literal = 0;
    uint32 firstChild = 0;
    uint32 childCount = 0;
};

} // namespace rocks

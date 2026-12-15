#pragma once

#include <Base/Types.h>

// Plume 코드 원문의 꼴이다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.9-OptimizeAndCode.ko.md
// PU4d3). Plume.CustomCode 노드는 `expression` 표지로 Body·Expression을 고르고(PU4d4), 표지가 없는
// 편집기 미리 보기만 Auto를 쓴다.
// - Body: 문장 몸(뿌리 Body). 식 하나는 식 문장 결함이거나 ';' 없음이다.
// - Expression: 식 하나(뿌리 Expression). ';'·문장은 문법 결함이다.
// - Auto: 낱말이 있고 ';'·'{' 낱말이 없으면 Expression, 아니면 Body.
//
// 사용 예:
//   auto tree = ParsePlumeCode(code, PlumeCodeForm::Expression, allocator);
namespace rocks {

enum class PlumeCodeForm : uint8 {
    Auto,
    Body,
    Expression
};

} // namespace rocks

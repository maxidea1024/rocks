#pragma once

#include <Base/Types.h>

// 단계 스크립트 번역기(PlumeScriptTranslator) 내부 자료다. 모듈 밖에 보이지 않는다.
namespace rocks::plume_compiler_detail {

// static 접기 종류다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.5절 낮추기 표의 접기
// 칸 — UE StaticVariableResolveFunction). None이 아닌 연산은 연산 표의 supportsStaticResolution과
// 같다(시험 PlumeCompiler_OpLoweringCoversTable). 정수는 2의 보수로 감기고 나누기는 divi 규칙,
// 비교·논리 결과는 0·1이다.
enum class PlumeOpFold : uint8 {
    // 접지 않는다.
    None,
    // 왼쪽부터 합·차·곱·몫(입력이 없으면 0, 하나면 그 값).
    Add,
    Subtract,
    Multiply,
    Divide,
    // 입력 하나: 1 − a, −a, a == 0(그 밖의 입력 수는 0).
    OneMinus,
    Negate,
    Not,
    // 입력 둘의 비교(그 밖의 입력 수는 0).
    Less,
    LessEqual,
    Greater,
    GreaterEqual,
    Equal,
    NotEqual,
    // 왼쪽부터 논리곱·논리합.
    And,
    Or,
    // 입력 셋: A ≠ 0 ? B : C(그 밖의 입력 수는 0).
    Select
};

} // namespace rocks::plume_compiler_detail

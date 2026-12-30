#pragma once

#include "PlumeCodeTokenKind.h"

#include <Core/Text/StringView.h>
#include <PlumeCompiler/PlumeCodeOperator.h>
#include <PlumeCompiler/PlumeCompileMessageCode.h>

// Plume 코드 낱말 하나다(PlumeCodeLexer — 6.12.9절 PU4d3). text는 원문 조각, line·column은 첫
// byte 자리(1부터, 열은 코드 포인트 수)다. Operator는 operation, 수는 literal(int 2의 보수·
// float bit), Error는 code다. 모듈 밖에 보이지 않는다.
namespace rocks::plume_compiler_detail {

struct PlumeCodeToken {
    PlumeCodeTokenKind kind = PlumeCodeTokenKind::End;
    PlumeCodeOperator operation = PlumeCodeOperator::None;
    PlumeCompileMessageCode code = PlumeCompileMessageCode::CodeSyntax;
    StringView text;
    uint32 line = 0;
    uint32 column = 0;
    uint32 literal = 0;
};

} // namespace rocks::plume_compiler_detail

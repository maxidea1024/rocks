#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>
#include <PlumeCompiler/PlumeCompileMessageCode.h>

// Plume 코드 구문 결함 하나다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.9-OptimizeAndCode.ko.md PU4d3). subject는 문구 틀 {Name}에 들어갈 원문 조각(결함 낱말)이고
// 원문 code를 빌린다. line·column은 그 낱말 자리(1부터, 열은 코드 포인트 수)다.
//
// 사용 예:
//   if (!tree.diagnostics.IsEmpty()) {
//       const PlumeCodeDiagnostic& first = tree.diagnostics[0];
//       ShowError(first.line, first.column, PlumeCompileMessageText(first.code), first.subject);
//   }
namespace rocks {

struct PlumeCodeDiagnostic {
    PlumeCompileMessageCode code = PlumeCompileMessageCode::InternalError;
    StringView subject;
    uint32 line = 0;
    uint32 column = 0;
};

} // namespace rocks

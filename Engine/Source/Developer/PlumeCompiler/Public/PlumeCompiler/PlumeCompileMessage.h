#pragma once

#include <Base/Guid.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <PlumeCompiler/PlumeCompileMessageCode.h>
#include <PlumeSchema/PlumeCompileSeverity.h>

// 컴파일 메시지 하나다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.4절). subject는 문구
// 틀의 {Name}에 들어갈 이름(변수·타입·노드 종류·연산 이름)이다. node·pin은 결함 자리(없으면
// 0·None)다. line·column은 Plume 코드 노드 원문 위치(1부터 — 줄, 코드 포인트 열, 6.12.9절
// PU4d4)이고 그래프 메시지는 0이다. 같은 (code, node, pin, subject, line, column)은 결과에 한 번만
// 있다.
//
// 사용 예:
//   for (const PlumeCompileMessage& message : compiled.messages) {
//       if (message.severity == PlumeCompileSeverity::Error) { /* message.node를 강조 */ }
//   }
namespace rocks {

struct PlumeCompileMessage {
    explicit PlumeCompileMessage(Allocator& allocator) noexcept : subject(allocator) {
    }

    PlumeCompileSeverity severity = PlumeCompileSeverity::Error;
    PlumeCompileMessageCode code = PlumeCompileMessageCode::InternalError;
    String subject;
    Guid node;
    Name pin;
    uint32 line = 0;
    uint32 column = 0;
};

} // namespace rocks

#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Plume/PlumeScriptRole.h>
#include <PlumeCompiler/PlumeCompileMessageCode.h>
#include <PlumeSchema/PlumeCompileSeverity.h>

// 컴파일 메시지 하나다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.4절, 위치는
// 06.12.11-Composition.ko.md PU4e5 — UE FNiagaraCompileEvent의 NodeGuid·PinGuid·StackGuids).
// - subject: 문구 틀의 {Name}에 들어갈 이름(변수·타입·노드 종류·연산 이름)이다.
// - detail·suggestion: 문구 틀의 {Detail}·{Suggestion}에 들어갈 글이다(대부분 비어 있다 — 폐기
//   호출 ScriptDeprecated의 폐기 이유와 추천 스크립트 경로, 09.21.14절 PUD393·PUD397).
// - node·pin: 결함 자리(없으면 0·None)다. node는 callPath 끝 틀의 그래프 노드다.
// - line·column: Plume 코드 노드 원문 위치(1부터 — 줄, 코드 포인트 열, 6.12.9절 PU4d4)이고 그래프
//   메시지는 0이다.
// - emitter: 메시지가 난 이미터 id(이미터 틀·입자 단계)이고 시스템 틀이면 0이다.
// - role: 메시지가 난 단계다(이미터 틀은 EmitterSpawn·EmitterUpdate).
// - callPath: 단계 그래프에서 메시지 노드 틀까지 연 노드(Plume.EmitterRef·Plume.Call·
//   Plume.Assignment) id를 바깥부터. 단계 틀의 노드면 비어 있다. 스택 편집기가 이 경로로 모듈
//   항목을 찾는다.
// 같은 (code, node, pin, subject, line, column, emitter, role, callPath, detail, suggestion)은
// 결과에 한 번만 있다(같은 모듈을 두 곳에서 부르면 메시지가 둘이다).
//
// 사용 예:
//   for (const PlumeCompileMessage& message : compiled.messages) {
//       if (message.severity == PlumeCompileSeverity::Error) { /* message.callPath로 항목 강조 */ }
//   }
namespace rocks {

struct PlumeCompileMessage {
    explicit PlumeCompileMessage(Allocator& allocator) noexcept
        : subject(allocator), callPath(allocator), detail(allocator), suggestion(allocator) {
    }

    PlumeCompileSeverity severity = PlumeCompileSeverity::Error;
    PlumeCompileMessageCode code = PlumeCompileMessageCode::InternalError;
    String subject;
    Guid node;
    Name pin;
    uint32 line = 0;
    uint32 column = 0;
    Guid emitter;
    PlumeScriptRole role = PlumeScriptRole::Function;
    Array<Guid> callPath;
    String detail;
    String suggestion;
};

} // namespace rocks

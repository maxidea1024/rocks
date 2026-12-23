#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <PlumeCompiler/PlumeScriptAttribute.h>

// 단계 스크립트 하나가 쓰거나 읽는 이벤트다(Docs/Design/Plume/08-Simulation/
// 08.21-Pu5gEvents.ko.md 8.21.3절 — Plume.WriteEvent·Plume.ReadEvent 노드 하나).
// - name: 이벤트 이름(노드 eventType — 요청 등록표 NamePool의 이름)이다.
// - node: 그 노드 id(단계 그래프 — 합성 메시지 자리)다.
// - dataSet: 스크립트 프로그램의 데이터셋 번호다(쓰기는 1부터 처음 나온 차례, 읽기는 1). 보간
//   생성 link 결과는 link가 다시 매긴 번호다.
// - variables: payload 변수(노드 variables 차례 — 이름·타입)다. storageType은 쓰지 않는다
//   (payload는 선언 타입 그대로).
//
// 사용 예:
//   for (const PlumeCompiledScriptEvent& event : compiled.eventsWritten) {
//       // event.dataSet 출력 열이 event.variables로 만든 PlumeDataSetLayout 배치다.
//   }
//
// 수명: 값 타입이다(옮길 수 있고 복사할 수 없다 — 배열은 만든 allocator의 것이다).
namespace rocks {

struct PlumeCompiledScriptEvent {
    explicit PlumeCompiledScriptEvent(Allocator& allocator) noexcept : variables(allocator) {
    }

    Name name;
    Guid node;
    uint16 dataSet = 0;
    Array<PlumeScriptAttribute> variables;
};

} // namespace rocks

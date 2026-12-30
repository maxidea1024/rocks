#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Plume/PlumeScriptExecutionMode.h>

// 시스템 합성 결과 이미터의 이벤트 처리기 하나다(Docs/Design/Plume/08-Simulation/
// 08.21-Pu5gEvents.ko.md 8.21.3절 — 결과 형식 6의 EventHandlers 칸). 요청 처리기(
// PlumeSystemCompileEventHandler)의 런타임 값과 컴파일이 푼 원천이다.
// - id·mode·spawnNumber·maxEventsPerFrame·minSpawnNumber·randomSpawnNumber·updateInitialValues:
//   요청 값 그대로다(생성 수 필드는 컴파일하지 않는다 — PUD154).
// - sourceEmitter: 원천 이미터 slot이다(빈 원천 = 자기 slot, 비활성 원천 = -1 — 이벤트 없음).
// - sourceGenerator: 원천 이미터 eventGenerators의 번호다(sourceEmitter가 -1이거나 원천 컴파일이
//   실패했으면 -1).
//
// 사용 예:
//   const PlumeCompiledEventHandler& handler = slot.eventHandlers[index];
//   // slot.eventHandlerScripts[index]가 이 처리기의 스크립트다.
//
// 수명: 값 타입이다(복사할 수 있다).
namespace rocks {

struct PlumeCompiledEventHandler {
    Guid id;
    PlumeScriptExecutionMode mode = PlumeScriptExecutionMode::EveryParticle;
    int32 spawnNumber = 0;
    int32 maxEventsPerFrame = 0;
    int32 minSpawnNumber = 0;
    bool randomSpawnNumber = false;
    bool updateInitialValues = true;
    int32 sourceEmitter = -1;
    int32 sourceGenerator = -1;
};

} // namespace rocks

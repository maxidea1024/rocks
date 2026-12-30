#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Plume/PlumeScriptExecutionMode.h>

// 읽은 컴파일 결과의 이벤트 처리기 하나다(Docs/Design/Plume/08-Simulation/08.21-Pu5gEvents.ko.md
// 8.21.4절 EventHandlers 구역). 이미터마다 처리기 차례이고 같은 차례의 처리기 스크립트
// (PlumeCompiledEmitterData::eventHandlerScripts)와 짝이다.
// - id: 처리기 id(그래프 ParticleEvent 출력 stageId)다.
// - mode: EveryParticle·SpawnedParticles다(SingleParticle은 컴파일이 막는다).
// - spawnNumber·maxEventsPerFrame·minSpawnNumber·randomSpawnNumber: SpawnedParticles 생성 수와
//   프레임당 이벤트 상한(0 = 없음)이다. 음수가 아니다.
// - updateInitialValues: SpawnedParticles가 Particles.Initial. 열을 덮어쓰는지다(컴파일에 이미
//   반영 — 런타임 참고용).
// - sourceEmitter: 원천 이미터 slot이다(-1 = 비활성 원천 — 이벤트 0개). 활성 이미터만 가리킨다.
// - sourceGenerator: 원천 이미터 eventGenerators 번호다(sourceEmitter가 -1이면 -1).
//
// 사용 예:
//   const PlumeCompiledEventHandlerData& handler = emitter.eventHandlers[index];
//   if (handler.sourceEmitter >= 0) { Run(handler, emitters[handler.sourceEmitter]); }
//
// 수명: 값 타입이다.
namespace rocks {

struct PlumeCompiledEventHandlerData {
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

#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Text/Name.h>
#include <Plume/PlumeScriptExecutionMode.h>

// 시스템 합성 요청의 이벤트 처리기 하나다(Docs/Design/Plume/08-Simulation/08.21-Pu5gEvents.ko.md
// 8.21.2절, UE FNiagaraEventScriptProperties). 이미터 버전 eventHandlers의 PlumeEventHandler를
// 쿠킹·편집기가 그대로 옮기고, 그래프의 처리기 출력 노드 id를 더한다.
//
// 사용 예:
//   PlumeSystemCompileEventHandler handler;
//   handler.id = handlerId;                     // 출력 노드 stageId와 같다
//   handler.output = eventOutputNodeId;         // ParticleEvent 역할 Plume.Output
//   handler.mode = PlumeScriptExecutionMode::SpawnedParticles;
//   handler.sourceEventName = registry.Names().TryIntern("LocationEvent").Value();
//   handler.spawnNumber = 4;
//
// 오류: 요청 검사가 빈·겹친 id·음수 수·enum 밖 mode·손상된 출력 노드(InvalidNodeProperties), 없는·
// 꺼진·역할이 다른·stageId가 다른 출력(OutputNodeMissing), SingleParticle(UnsupportedFeature), 없는
// 원천 이미터(EmitterNotFound)를 막는다. 비활성 원천은 Warning EventSourceDisabled다.
//
// 수명: sourceEventName은 요청 등록표의 이름 pool 이름이다.
namespace rocks {

struct PlumeSystemCompileEventHandler {
    // 처리기 스크립트 id다(UE UsageId).
    Guid id;
    // 이미터 그래프의 ParticleEvent 역할 출력 노드 id다. 그 노드의 stageId가 id와 같아야 한다.
    Guid output;
    PlumeScriptExecutionMode mode = PlumeScriptExecutionMode::EveryParticle;
    // SpawnedParticles 처리기 끝에 Particles.Initial.* 열을 지금 값으로 덮어쓴다(컴파일 옵션).
    bool updateInitialValues = true;
    // 원천 이미터 자리 id다(빈 값 = 자기 이미터).
    Guid sourceEmitterId;
    Name sourceEventName;
    // 아래 넷은 컴파일에 쓰지 않고 결과 형식에 그대로 싣는다(런타임 생성 수).
    int32 spawnNumber = 0;
    int32 maxEventsPerFrame = 0;
    bool randomSpawnNumber = false;
    int32 minSpawnNumber = 0;
};

} // namespace rocks

#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Plume/PlumeScriptExecutionMode.h>

namespace rocks {

// 이미터 버전의 이벤트 처리기 하나다(UE FNiagaraEventScriptProperties —
// Docs/Design/Plume/08-Simulation/08.21-Pu5gEvents.ko.md 8.21.2절). 처리기 스크립트는 이미터
// 그래프에서 ParticleEvent 역할 Plume.Output 노드 가운데 stageId가 id와 같은 것이다.
//
// 사용 예:
//   PlumeEventHandler handler;
//   handler.id = outputNodeStageId;                   // 그래프 출력 노드 stageId와 같게
//   handler.mode = PlumeScriptExecutionMode::SpawnedParticles;
//   handler.spawnNumber = 4;
//   handler.sourceEventName = names.TryIntern("LocationEvent").Value();
//
// 오류: 컴파일 요청 검사가 빈·겹친 id, 음수 수, SingleParticle, 없는 원천 이미터·이벤트를 막는다
// (8.21.2절 — InvalidNodeProperties·UnsupportedFeature·EmitterNotFound·EventNotFound).
//
// 수명: 이미터 버전 필드로 산다. sourceEventName은 자산 Registry 이름 pool의 이름이다(컴파일
// 요청은 같은 pool을 쓰는 등록표로 만든다).
ROCKS_STRUCT()
struct PlumeEventHandler {
    ROCKS_GENERATED_BODY()

    // 처리기 스크립트 id다(UE UsageId). 그래프 ParticleEvent 출력 노드의 stageId와 짝이다.
    ROCKS_PROPERTY() Guid id;
    // 처리기 스크립트를 돌릴 입자다(모든 입자·새로 만든 입자).
    ROCKS_PROPERTY() PlumeScriptExecutionMode mode = PlumeScriptExecutionMode::EveryParticle;
    // 이벤트 행마다 만들 입자 수다(SpawnedParticles만 — 음수는 컴파일 오류).
    ROCKS_PROPERTY() int32 spawnNumber = 0;
    // 한 tick에 받을 이벤트 행 상한이다(0 = 제한 없음, EveryParticle은 무시 — UE와 같다).
    ROCKS_PROPERTY() int32 maxEventsPerFrame = 0;
    // 이벤트를 보내는 이미터 자리 id다(빈 값 = 자기 이미터).
    ROCKS_PROPERTY() Guid sourceEmitterId;
    // 받을 이벤트 이름이다(원천 WriteEvent의 eventType).
    ROCKS_PROPERTY() Name sourceEventName;
    // 참이고 minSpawnNumber < spawnNumber면 행마다 [minSpawnNumber, spawnNumber]에서 결정적으로
    // 고른다.
    ROCKS_PROPERTY() bool randomSpawnNumber = false;
    // randomSpawnNumber의 아래 끝이다(음수는 컴파일 오류).
    ROCKS_PROPERTY() int32 minSpawnNumber = 0;
    // SpawnedParticles 처리기 끝에 Particles.Initial.* 열을 지금 값으로 덮어쓴다.
    ROCKS_PROPERTY() bool updateInitialValues = true;
};

} // namespace rocks

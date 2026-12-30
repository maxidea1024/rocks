#pragma once

#include <Base/Guid.h>
#include <Core/Text/StringView.h>
#include <NodeGraph/GraphDocument.h>

// 시스템 단계(SystemSpawn·SystemUpdate)가 펼치는 이미터 하나다(Docs/Design/Plume/
// 06-ScriptGraphAndCompile/06.12.11-Composition.ko.md PU4e1). 시스템 그래프의 Plume.EmitterRef가
// id로 이 이미터를 찾아 그 이미터 그래프의 이미터 단계 사슬을 그 자리에 펼친다(UE
// UNiagaraNodeEmitter).
//
// 사용 예:
//   const PlumeStageEmitter emitters[] = {{emitterId, "Sparks", true, &emitterGraph, spawnOut,
//                                          updateOut}};
//   request.emitters = emitters;
//
// 수명: name·document는 CompilePlumeScript 호출 동안 살아 있고 바뀌지 않는다. document는 정규
// 순서이고 요청 등록표의 이름 pool을 쓴다. 비활성 이미터는 document가 null이어도 된다.
namespace rocks {

struct PlumeStageEmitter {
    Guid id;
    // 이미터 고유 이름이다(`Emitter.` 이름공간이 이 이름으로 바뀐다).
    StringView name;
    bool enabled = true;
    const nodegraph::GraphDocument* document = nullptr;
    // 이미터 그래프의 EmitterSpawn·EmitterUpdate 역할 Plume.Output 노드 id다.
    Guid spawnOutput;
    Guid updateOutput;
    // 이미터 표지다(이미터 틀의 컴파일 상수 Emitter.LocalSpace·Emitter.Determinism·
    // Emitter.InterpolatedSpawn).
    bool localSpace = false;
    bool determinism = false;
    bool interpolatedSpawn = false;
};

} // namespace rocks

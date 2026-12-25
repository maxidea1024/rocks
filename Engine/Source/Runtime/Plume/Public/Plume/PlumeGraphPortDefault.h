#pragma once

#include <Base/Guid.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <Plume/PlumeDataPort.h>

namespace rocks {

// 그래프 입력 노드 하나의 기본 포트 객체다(Docs/Design/Plume/09-DataPorts/
// 09.7-Pu8aPortFoundation.ko.md 9.7.4절 — PUD246, UE UNiagaraNodeInput::DataInterface). 노드
// 속성은 Record라 객체를 담지 못하므로 그래프 주인(PlumeScriptVersion·PlumeEmitterVersion·
// PlumeSystem)의 portDefaults 표가 노드 id로 가진다.
// - node: Plume.Input 노드 id(문서 전체에서 고유 — 하위 그래프 포함).
// - port: 그래프 주인의 기본값 holder(PlumePortDefaultObjects, 이름 "PortDefaults" — 09.9-
//   Pu8cPortCook.ko.md 9.9.5절) 아래 객체이고, class가 노드 타입의 포트 class와 같아야 한다.
// 만들기는 PlumeNewPortDefault, 규칙 검사는 PlumeCheckPortDefaults(둘 다 PlumeSchema)다.
ROCKS_STRUCT()
struct PlumeGraphPortDefault {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() Guid node;
    ROCKS_PROPERTY() ObjectRef<PlumeDataPort> port;
};

} // namespace rocks

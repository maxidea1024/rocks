#pragma once

#include <Base/Guid.h>
#include <Meta/Annotations.h>
#include <Plume/PlumeScriptRole.h>

namespace rocks {

// 시스템 그래프 안 이미터 단계 자리 노드(Plume.EmitterRef)의 속성이다(6.11.3절 —
// Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md, UE UNiagaraNodeEmitter).
ROCKS_STRUCT()
struct PlumeEmitterRefNodeProperties {
    ROCKS_GENERATED_BODY()

    // 이미터 자리 id다(PlumeEmitterSlot::id).
    ROCKS_PROPERTY() Guid emitterId;
    ROCKS_PROPERTY() PlumeScriptRole role = PlumeScriptRole::Function;
};

} // namespace rocks

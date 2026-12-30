#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <PlumeSchema/PlumeAssignmentDefault.h>
#include <PlumeSchema/PlumeGraphPin.h>

namespace rocks {

// 매개변수 설정 노드(Plume.Assignment)의 속성이다(6.11.3절 —
// Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md, UE UNiagaraNodeAssignment). targets가 입력
// 핀이고 defaults는 같은 순서의 기본값이다(수가 targets와 같아야 한다 — PUD64).
ROCKS_STRUCT()
struct PlumeAssignmentNodeProperties {
    ROCKS_GENERATED_BODY()

    explicit PlumeAssignmentNodeProperties(Allocator& allocator) noexcept
        : targets(allocator), defaults(allocator) {
    }

    // 호출 이름이다(UE "SetVariables_" 접두 이름 — 그래프 안 고유, 편집기가 정한다). 대상 값의
    // 즉시 상수·override 이름이 "<name>.<대상>"이다(6.12.7절).
    ROCKS_PROPERTY() Name name;
    ROCKS_PROPERTY() Array<PlumeGraphPin> targets;
    ROCKS_PROPERTY() Array<PlumeAssignmentDefault> defaults;
};

} // namespace rocks

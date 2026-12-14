#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Plume/PlumeStoredParameter.h>
#include <PlumeSchema/PlumeGraphPin.h>

namespace rocks {

// 매개변수 설정 노드(Plume.Assignment)의 속성이다(6.11.3절 —
// Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md, UE UNiagaraNodeAssignment). targets가 입력
// 핀이고 defaults는 같은 순서의 기본값이다.
ROCKS_STRUCT()
struct PlumeAssignmentNodeProperties {
    ROCKS_GENERATED_BODY()

    explicit PlumeAssignmentNodeProperties(Allocator& allocator) noexcept
        : targets(allocator), defaults(allocator) {
    }

    ROCKS_PROPERTY() Array<PlumeGraphPin> targets;
    ROCKS_PROPERTY() Array<PlumeStoredParameter> defaults;
};

} // namespace rocks

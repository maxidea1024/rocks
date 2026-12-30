#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <PlumeSchema/PlumeGraphPin.h>

namespace rocks {

// 실행 시 선택 노드(Plume.Select)의 속성이다(6.11.3절 —
// Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md, UE UNiagaraNodeSelect). selectorType은
// bool·int·enum 타입 이름이고 None이면 int다. 정수는 caseCount(2–32)개다.
ROCKS_STRUCT()
struct PlumeSelectNodeProperties {
    ROCKS_GENERATED_BODY()

    explicit PlumeSelectNodeProperties(Allocator& allocator) noexcept : outputs(allocator) {
    }

    ROCKS_PROPERTY() Name selectorType;
    ROCKS_PROPERTY() int32 caseCount = 2;
    ROCKS_PROPERTY() Array<PlumeGraphPin> outputs;
};

} // namespace rocks

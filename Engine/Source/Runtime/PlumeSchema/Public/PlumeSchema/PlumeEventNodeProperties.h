#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <PlumeSchema/PlumeGraphPin.h>

namespace rocks {

// 이벤트 읽기·쓰기 노드(Plume.ReadEvent·Plume.WriteEvent)의 속성이다(6.11.3절 —
// Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md, UE UNiagaraNodeReadDataSet·WriteDataSet).
// variables는 payload 변수다(읽기는 출력, 쓰기는 입력).
ROCKS_STRUCT()
struct PlumeEventNodeProperties {
    ROCKS_GENERATED_BODY()

    explicit PlumeEventNodeProperties(Allocator& allocator) noexcept : variables(allocator) {
    }

    ROCKS_PROPERTY() Name eventType;
    ROCKS_PROPERTY() Array<PlumeGraphPin> variables;
};

} // namespace rocks

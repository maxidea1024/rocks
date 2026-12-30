#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <PlumeSchema/PlumeConvertConnection.h>
#include <PlumeSchema/PlumeGraphPin.h>

namespace rocks {

// 만들기·나누기·성분 재배치 노드(Plume.Convert)의 속성이다(6.11.3절 —
// Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md, UE UNiagaraNodeConvert).
ROCKS_STRUCT()
struct PlumeConvertNodeProperties {
    ROCKS_GENERATED_BODY()

    explicit PlumeConvertNodeProperties(Allocator& allocator) noexcept
        : inputs(allocator), outputs(allocator), connections(allocator) {
    }

    ROCKS_PROPERTY() Array<PlumeGraphPin> inputs;
    ROCKS_PROPERTY() Array<PlumeGraphPin> outputs;
    ROCKS_PROPERTY() Array<PlumeConvertConnection> connections;
};

} // namespace rocks

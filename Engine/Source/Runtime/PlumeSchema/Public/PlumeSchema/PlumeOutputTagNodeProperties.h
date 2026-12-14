#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <PlumeSchema/PlumeCompileSeverity.h>
#include <PlumeSchema/PlumeGraphPin.h>

namespace rocks {

// 컴파일러 태그 노드(Plume.OutputTag)의 속성이다(6.11.3절 —
// Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md, UE UNiagaraNodeOutputTag 기본값).
ROCKS_STRUCT()
struct PlumeOutputTagNodeProperties {
    ROCKS_GENERATED_BODY()

    explicit PlumeOutputTagNodeProperties(Allocator& allocator) noexcept : inputs(allocator) {
    }

    ROCKS_PROPERTY() bool editorOnly = false;
    ROCKS_PROPERTY() bool emitMessageOnFailure = true;
    ROCKS_PROPERTY() PlumeCompileSeverity failureSeverity = PlumeCompileSeverity::Display;
    ROCKS_PROPERTY() Array<PlumeGraphPin> inputs;
};

} // namespace rocks

#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <PlumeSchema/PlumeGraphPin.h>

namespace rocks {

// 내장 연산 노드(Plume.Op)의 속성이다(6.11.3절 — Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md,
// UE UNiagaraNodeOp). op는 연산 표 이름("Numeric::Add" 꼴 — 6.11.4절)이고 addedInputs는 연산이
// 허용할 때 더한 입력이다(UE AddedPins — 이름·타입은 편집기가 정한다).
ROCKS_STRUCT()
struct PlumeOpNodeProperties {
    ROCKS_GENERATED_BODY()

    explicit PlumeOpNodeProperties(Allocator& allocator) noexcept : addedInputs(allocator) {
    }

    ROCKS_PROPERTY() Name op;
    ROCKS_PROPERTY() Array<PlumeGraphPin> addedInputs;
};

} // namespace rocks

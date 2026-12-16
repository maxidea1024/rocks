#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <PlumeSchema/PlumeGraphPin.h>

namespace rocks {

// 내장 연산 노드(Plume.Op)의 속성이다(6.11.3절 — Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md,
// UE UNiagaraNodeOp). op는 연산 표 이름("Numeric::Add" 꼴 — 6.11.4절)이고 addedInputs는 연산이
// 허용할 때 더한 입력이다(UE AddedPins — 이름·타입은 편집기가 정한다). pinTypes는 연산 표의
// genericNumeric 핀에 둘 구체 수치 타입이다(UE 핀마다 저장한 타입 — 예: Add의 B 핀 int 리터럴 1).
// 원소 이름은 표 핀 이름이고 static이 아니다.
ROCKS_STRUCT()
struct PlumeOpNodeProperties {
    ROCKS_GENERATED_BODY()

    explicit PlumeOpNodeProperties(Allocator& allocator) noexcept
        : addedInputs(allocator), pinTypes(allocator) {
    }

    ROCKS_PROPERTY() Name op;
    ROCKS_PROPERTY() Array<PlumeGraphPin> addedInputs;
    ROCKS_PROPERTY() Array<PlumeGraphPin> pinTypes;
};

} // namespace rocks

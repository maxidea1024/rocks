#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <PlumeSchema/PlumeGraphPin.h>
#include <PlumeSchema/PlumeStaticSwitchType.h>

namespace rocks {

// 정적 분기 노드(Plume.StaticSwitch)의 속성이다(6.11.3절 —
// Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md, UE UNiagaraNodeStaticSwitch). 정수는
// caseCount(2–32)개, enum은 값마다 한 경우다.
ROCKS_STRUCT()
struct PlumeStaticSwitchNodeProperties {
    ROCKS_GENERATED_BODY()

    explicit PlumeStaticSwitchNodeProperties(Allocator& allocator) noexcept : outputs(allocator) {
    }

    ROCKS_PROPERTY() PlumeStaticSwitchType switchType = PlumeStaticSwitchType::Bool;
    // enum이면 그 타입 이름이다.
    ROCKS_PROPERTY() Name enumType;
    ROCKS_PROPERTY() int32 caseCount = 2;
    // 값을 정하는 정적 입력 매개변수 이름이다.
    ROCKS_PROPERTY() Name inputParameter;
    // 참이면 Selector 정적 입력 핀을 둔다.
    ROCKS_PROPERTY() bool exposeAsPin = false;
    // 비어 있지 않으면 컴파일러가 이 이름의 컴파일 상수 값으로 고른다(UE SwitchConstant —
    // 06.12.11절, 예: "Script.Usage"). exposeAsPin·inputParameter보다 먼저이고 Selector 핀이
    // 없다.
    ROCKS_PROPERTY() Name switchConstant;
    ROCKS_PROPERTY() Array<PlumeGraphPin> outputs;
};

} // namespace rocks

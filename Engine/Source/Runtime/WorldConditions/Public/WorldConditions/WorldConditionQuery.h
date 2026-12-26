#pragma once

#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefArray.h>
#include <WorldConditions/WorldCondition.h>

namespace rocks {

// 조건 식 하나의 저장 값이다(UE FWorldConditionQueryDefinition — Docs/Design/SmartObject 2.1절).
// 에셋이나 그 하위 객체의 필드로 두고, 실행에는 BuildWorldConditionTemplate으로 만든 사본을 쓴다.
// 비면 늘 참이다.
//
// 참조 배열을 든 struct라 StructRefArray의 원소에는 넣지 못한다(RMC2304). 식을 여럿 두는 에셋은
// 식마다 하위 객체를 둔다.
ROCKS_STRUCT()
struct WorldConditionQuery {
    ROCKS_GENERATED_BODY()

    explicit WorldConditionQuery(Allocator& allocator) noexcept : conditions(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Conditions") ObjectRefArray<WorldCondition> conditions;
};

} // namespace rocks

#pragma once

#include <Meta/Annotations.h>
#include <StateTree/Conditions/StateTreeObjectIsValidConditionInstanceData.h>
#include <StateTree/StateTreeCondition.h>
#include <StateTree/StateTreeInstanceDefaults.h>

namespace rocks {

// 객체가 살아 있는지다(UE FStateTreeObjectIsValidCondition).
// 실행 문맥에 객체 접근이 있어야 한다(StateTreeExecutionContext::SetObjectAccess — 없으면 시작하지
// 못한다).
//
// 사용 예: 쫓던 목표가 사라지면 순찰로 돌아간다: object에 목표를 묶고 invert = true.
ROCKS_CLASS()
class ROCKS_STATETREE_API StateTreeObjectIsValidCondition final : public StateTreeCondition {
    ROCKS_GENERATED_BODY()

public:
    explicit StateTreeObjectIsValidCondition(Allocator& allocator) noexcept
        : StateTreeCondition(allocator) {
    }

    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override;

    StateTreeInstanceDefaults InstanceDefaults() const noexcept override;

    // 묶지 않은 입력의 값이다.
    ROCKS_PROPERTY(Edit, Category = "Parameter")
    StateTreeObjectIsValidConditionInstanceData instance;
    // 참이면 결과를 뒤집는다.
    ROCKS_PROPERTY(Edit, Category = "Condition") bool invert = false;
};

} // namespace rocks

#pragma once

#include <Meta/Annotations.h>
#include <StateTree/Conditions/StateTreeCompareFloatConditionInstanceData.h>
#include <StateTree/StateTreeCondition.h>
#include <StateTree/StateTreeInstanceDefaults.h>
#include <StateTree/StateTreeTypes.h>

namespace rocks {

// 두 실수를 견준다(UE FStateTreeCompareFloatCondition). 허용 오차 없이 견주고, NaN은 NotEqual만
// 참이다.
//
// 사용 예: 체력 비율이 0.3보다 작으면 도망: left에 비율을 묶고 comparison = Less, right = 0.3.
ROCKS_CLASS()
class ROCKS_STATETREE_API StateTreeCompareFloatCondition final : public StateTreeCondition {
    ROCKS_GENERATED_BODY()

public:
    explicit StateTreeCompareFloatCondition(Allocator& allocator) noexcept
        : StateTreeCondition(allocator) {
    }

    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override;

    StateTreeInstanceDefaults InstanceDefaults() const noexcept override;

    // 묶지 않은 입력의 값이다.
    ROCKS_PROPERTY(Edit, Category = "Parameter")
    StateTreeCompareFloatConditionInstanceData instance;
    // 참이면 결과를 뒤집는다.
    ROCKS_PROPERTY(Edit, Category = "Condition") bool invert = false;
    ROCKS_PROPERTY(Edit, Category = "Condition")
    StateTreeComparisonOperator comparison = StateTreeComparisonOperator::Equal;
};

} // namespace rocks

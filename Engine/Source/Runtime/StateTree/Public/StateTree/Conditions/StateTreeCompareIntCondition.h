#pragma once

#include <Meta/Annotations.h>
#include <StateTree/Conditions/StateTreeCompareIntConditionInstanceData.h>
#include <StateTree/StateTreeCondition.h>
#include <StateTree/StateTreeInstanceDefaults.h>
#include <StateTree/StateTreeTypes.h>

namespace rocks {

// 두 정수를 견준다(UE FStateTreeCompareIntCondition).
//
// 사용 예: 탄약이 한 발도 없으면 재장전 상태로: left에 탄약 수를 묶고 comparison = Equal, right =
// 0.
ROCKS_CLASS()
class ROCKS_STATETREE_API StateTreeCompareIntCondition final : public StateTreeCondition {
    ROCKS_GENERATED_BODY()

public:
    explicit StateTreeCompareIntCondition(Allocator& allocator) noexcept
        : StateTreeCondition(allocator) {
    }

    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override;

    StateTreeInstanceDefaults InstanceDefaults() const noexcept override;

    // 묶지 않은 입력의 값이다.
    ROCKS_PROPERTY(Edit, Category = "Parameter") StateTreeCompareIntConditionInstanceData instance;
    // 참이면 결과를 뒤집는다.
    ROCKS_PROPERTY(Edit, Category = "Condition") bool invert = false;
    ROCKS_PROPERTY(Edit, Category = "Condition")
    StateTreeComparisonOperator comparison = StateTreeComparisonOperator::Equal;
};

} // namespace rocks

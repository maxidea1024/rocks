#pragma once

#include <Meta/Annotations.h>
#include <StateTree/Conditions/StateTreeCompareDistanceConditionInstanceData.h>
#include <StateTree/StateTreeCondition.h>
#include <StateTree/StateTreeInstanceDefaults.h>
#include <StateTree/StateTreeTypes.h>

namespace rocks {

// 두 점의 거리를 distance와 견준다(UE FStateTreeCompareDistanceCondition).
//
// 사용 예: 적이 2m 안이면 근접 공격: source·target에 두 위치를 묶고 comparison = LessOrEqual,
// distance = 200.
ROCKS_CLASS()
class ROCKS_STATETREE_API StateTreeCompareDistanceCondition final : public StateTreeCondition {
    ROCKS_GENERATED_BODY()

public:
    explicit StateTreeCompareDistanceCondition(Allocator& allocator) noexcept
        : StateTreeCondition(allocator) {
    }

    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override;

    StateTreeInstanceDefaults InstanceDefaults() const noexcept override;

    // 묶지 않은 입력의 값이다.
    ROCKS_PROPERTY(Edit, Category = "Parameter")
    StateTreeCompareDistanceConditionInstanceData instance;
    // 참이면 결과를 뒤집는다.
    ROCKS_PROPERTY(Edit, Category = "Condition") bool invert = false;
    ROCKS_PROPERTY(Edit, Category = "Condition")
    StateTreeComparisonOperator comparison = StateTreeComparisonOperator::Equal;
};

} // namespace rocks

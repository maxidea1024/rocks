#pragma once

#include <Meta/Annotations.h>
#include <StateTree/Conditions/StateTreeCompareBoolConditionInstanceData.h>
#include <StateTree/StateTreeCondition.h>
#include <StateTree/StateTreeInstanceDefaults.h>

namespace rocks {

// 두 bool이 같은지다(UE FStateTreeCompareBoolCondition).
//
// 사용 예: 문이 열려 있으면: left에 열림을 묶고 right = true.
ROCKS_CLASS()
class ROCKS_STATETREE_API StateTreeCompareBoolCondition final : public StateTreeCondition {
    ROCKS_GENERATED_BODY()

public:
    explicit StateTreeCompareBoolCondition(Allocator& allocator) noexcept
        : StateTreeCondition(allocator) {
    }

    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override;

    StateTreeInstanceDefaults InstanceDefaults() const noexcept override;

    // 묶지 않은 입력의 값이다.
    ROCKS_PROPERTY(Edit, Category = "Parameter") StateTreeCompareBoolConditionInstanceData instance;
    // 참이면 결과를 뒤집는다.
    ROCKS_PROPERTY(Edit, Category = "Condition") bool invert = false;
};

} // namespace rocks

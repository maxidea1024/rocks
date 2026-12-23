#pragma once

#include <Meta/Annotations.h>
#include <StateTree/Conditions/StateTreeCompareNameConditionInstanceData.h>
#include <StateTree/StateTreeCondition.h>
#include <StateTree/StateTreeInstanceDefaults.h>

namespace rocks {

// 두 이름이 같은지다(UE FStateTreeCompareNameCondition). ASCII 대소문자는 가리지 않는다.
//
// 사용 예: 든 무기가 활이면: left에 무기 이름을 묶고 right = "Bow".
ROCKS_CLASS()
class ROCKS_STATETREE_API StateTreeCompareNameCondition final : public StateTreeCondition {
    ROCKS_GENERATED_BODY()

public:
    explicit StateTreeCompareNameCondition(Allocator& allocator) noexcept
        : StateTreeCondition(allocator) {
    }

    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override;

    StateTreeInstanceDefaults InstanceDefaults() const noexcept override;

    // 묶지 않은 입력의 값이다.
    ROCKS_PROPERTY(Edit, Category = "Parameter") StateTreeCompareNameConditionInstanceData instance;
    // 참이면 결과를 뒤집는다.
    ROCKS_PROPERTY(Edit, Category = "Condition") bool invert = false;
};

} // namespace rocks

#pragma once

#include <Meta/Annotations.h>
#include <StateTree/Conditions/StateTreeCompareEnumConditionInstanceData.h>
#include <StateTree/StateTreeCondition.h>
#include <StateTree/StateTreeInstanceDefaults.h>

namespace rocks {

// 두 enum 값이 같은지다(UE FStateTreeCompareEnumCondition). left와 right의 enum이 같아야
// 한다(아니면 컴파일 Error).
//
// 사용 예: 기분이 화남이면 공격 상태로: left에 기분을 묶고 right =
// StateTreeAnyEnum::Of(Mood::Angry).
ROCKS_CLASS()
class ROCKS_STATETREE_API StateTreeCompareEnumCondition final : public StateTreeCondition {
    ROCKS_GENERATED_BODY()

public:
    explicit StateTreeCompareEnumCondition(Allocator& allocator) noexcept
        : StateTreeCondition(allocator) {
    }

    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override;

    StateTreeInstanceDefaults InstanceDefaults() const noexcept override;

    // 묶지 않은 입력의 값이다.
    ROCKS_PROPERTY(Edit, Category = "Parameter") StateTreeCompareEnumConditionInstanceData instance;
    // 참이면 결과를 뒤집는다.
    ROCKS_PROPERTY(Edit, Category = "Condition") bool invert = false;
};

} // namespace rocks

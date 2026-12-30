#pragma once

#include <Meta/Annotations.h>
#include <StateTree/Conditions/StateTreeTagSingleMatchConditionInstanceData.h>
#include <StateTree/StateTreeCondition.h>
#include <StateTree/StateTreeInstanceDefaults.h>

namespace rocks {

// left가 right이거나 그 하위 태그인지다(UE FGameplayTagSingleMatchCondition). 한쪽이 비었거나
// 사전에 없으면 거짓이다. 실행 문맥에 태그 사전이 있어야 한다(없으면 시작하지 못한다).
//
// 사용 예: 맞은 피해가 불 종류면 반응한다: left에 피해 태그를 묶고 right = Damage.Fire.
ROCKS_CLASS()
class ROCKS_STATETREE_API StateTreeTagSingleMatchCondition final : public StateTreeCondition {
    ROCKS_GENERATED_BODY()

public:
    explicit StateTreeTagSingleMatchCondition(Allocator& allocator) noexcept
        : StateTreeCondition(allocator) {
    }

    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override;

    StateTreeInstanceDefaults InstanceDefaults() const noexcept override;

    // 묶지 않은 입력의 값이다.
    ROCKS_PROPERTY(Edit, Category = "Parameter")
    StateTreeTagSingleMatchConditionInstanceData instance;
    // 참이면 하위 태그를 세지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Condition") bool exactMatch = false;
    // 참이면 결과를 뒤집는다.
    ROCKS_PROPERTY(Edit, Category = "Condition") bool invert = false;
};

} // namespace rocks

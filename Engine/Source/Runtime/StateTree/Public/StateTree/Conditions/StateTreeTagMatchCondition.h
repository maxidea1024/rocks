#pragma once

#include <Meta/Annotations.h>
#include <StateTree/Conditions/StateTreeTagMatchConditionInstanceData.h>
#include <StateTree/StateTreeCondition.h>
#include <StateTree/StateTreeInstanceDefaults.h>

namespace rocks {

// tags에 tag나 그 하위 태그가 있는지다(UE FGameplayTagMatchCondition). tag가 비었거나 사전에 없으면
// 거짓이다.
// 실행 문맥에 태그 사전이 있어야 한다(없으면 시작하지 못한다).
//
// 사용 예: 기절 상태면 멈춘다: tags에 캐릭터의 태그를 묶고 tag = Status.Stunned.
ROCKS_CLASS()
class ROCKS_STATETREE_API StateTreeTagMatchCondition final : public StateTreeCondition {
    ROCKS_GENERATED_BODY()

public:
    explicit StateTreeTagMatchCondition(Allocator& allocator) noexcept
        : StateTreeCondition(allocator), instance(allocator) {
    }

    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override;

    StateTreeInstanceDefaults InstanceDefaults() const noexcept override;

    // 묶지 않은 입력의 값이다.
    ROCKS_PROPERTY(Edit, Category = "Parameter") StateTreeTagMatchConditionInstanceData instance;
    // 참이면 하위 태그를 세지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Condition") bool exactMatch = false;
    // 참이면 결과를 뒤집는다.
    ROCKS_PROPERTY(Edit, Category = "Condition") bool invert = false;
};

} // namespace rocks

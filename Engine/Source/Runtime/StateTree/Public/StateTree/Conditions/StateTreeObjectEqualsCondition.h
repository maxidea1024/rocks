#pragma once

#include <Meta/Annotations.h>
#include <StateTree/Conditions/StateTreeObjectEqualsConditionInstanceData.h>
#include <StateTree/StateTreeCondition.h>
#include <StateTree/StateTreeInstanceDefaults.h>

namespace rocks {

// 두 참조가 같은 객체인지다(UE FStateTreeObjectEqualsCondition). 둘 다 비었거나 살아 있지 않아도
// 참이다.
// 실행 문맥에 객체 접근이 있어야 한다(StateTreeExecutionContext::SetObjectAccess — 없으면 시작하지
// 못한다).
//
// 사용 예: 새로 본 적이 지금 목표와 같으면 상태를 유지한다.
ROCKS_CLASS()
class ROCKS_STATETREE_API StateTreeObjectEqualsCondition final : public StateTreeCondition {
    ROCKS_GENERATED_BODY()

public:
    explicit StateTreeObjectEqualsCondition(Allocator& allocator) noexcept
        : StateTreeCondition(allocator) {
    }

    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override;

    StateTreeInstanceDefaults InstanceDefaults() const noexcept override;

    // 묶지 않은 입력의 값이다.
    ROCKS_PROPERTY(Edit, Category = "Parameter")
    StateTreeObjectEqualsConditionInstanceData instance;
    // 참이면 결과를 뒤집는다.
    ROCKS_PROPERTY(Edit, Category = "Condition") bool invert = false;
};

} // namespace rocks

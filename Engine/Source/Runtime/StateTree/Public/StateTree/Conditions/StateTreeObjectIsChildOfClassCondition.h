#pragma once

#include <Meta/Annotations.h>
#include <StateTree/Conditions/StateTreeObjectIsChildOfClassConditionInstanceData.h>
#include <StateTree/StateTreeCondition.h>
#include <StateTree/StateTreeInstanceDefaults.h>

namespace rocks {

// 객체가 살아 있고 클래스가 classType이거나 그 파생인지다(UE
// FStateTreeObjectIsChildOfClassCondition).
// 실행 문맥에 객체 접근이 있어야 한다(StateTreeExecutionContext::SetObjectAccess — 없으면 시작하지
// 못한다).
//
// 사용 예: 목표가 차량이면 로켓을 쓴다: object에 목표를 묶고 classType = TypeIdOf<Vehicle>().
ROCKS_CLASS()
class ROCKS_STATETREE_API StateTreeObjectIsChildOfClassCondition final : public StateTreeCondition {
    ROCKS_GENERATED_BODY()

public:
    explicit StateTreeObjectIsChildOfClassCondition(Allocator& allocator) noexcept
        : StateTreeCondition(allocator) {
    }

    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override;

    StateTreeInstanceDefaults InstanceDefaults() const noexcept override;

    // 묶지 않은 입력의 값이다.
    ROCKS_PROPERTY(Edit, Category = "Parameter")
    StateTreeObjectIsChildOfClassConditionInstanceData instance;
    // 참이면 결과를 뒤집는다.
    ROCKS_PROPERTY(Edit, Category = "Condition") bool invert = false;
};

} // namespace rocks

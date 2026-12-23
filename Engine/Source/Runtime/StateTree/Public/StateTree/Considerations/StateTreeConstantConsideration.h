#pragma once

#include <Meta/Annotations.h>
#include <StateTree/Considerations/StateTreeConstantConsiderationInstanceData.h>
#include <StateTree/StateTreeConsideration.h>
#include <StateTree/StateTreeInstanceDefaults.h>

namespace rocks {

// 점수가 정해진 값이다(UE FStateTreeConstantConsideration).
//
// 사용 예: 다른 자식의 점수가 모두 0.2보다 낮을 때 고를 기본 상태: constant = 0.2.
ROCKS_CLASS()
class ROCKS_STATETREE_API StateTreeConstantConsideration final : public StateTreeConsideration {
    ROCKS_GENERATED_BODY()

public:
    explicit StateTreeConstantConsideration(Allocator& allocator) noexcept
        : StateTreeConsideration(allocator) {
    }

    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override;

    StateTreeInstanceDefaults InstanceDefaults() const noexcept override;

    // 묶지 않은 입력의 값이다.
    ROCKS_PROPERTY(Edit, Category = "Parameter")
    StateTreeConstantConsiderationInstanceData instance;
};

} // namespace rocks

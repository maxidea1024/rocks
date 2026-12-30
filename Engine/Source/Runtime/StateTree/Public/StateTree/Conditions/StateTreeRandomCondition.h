#pragma once

#include <Meta/Annotations.h>
#include <StateTree/Conditions/StateTreeRandomConditionInstanceData.h>
#include <StateTree/StateTreeCondition.h>
#include <StateTree/StateTreeInstanceDefaults.h>

namespace rocks {

// threshold의 확률로 참이다(UE FStateTreeRandomCondition). 이 실행의 난수에서 뽑으므로 seed가
// 같으면 결과도 같다(Docs/Design/StateTree 11.6절 SRD96). 평가할 때마다 새로 뽑는다.
//
// seed를 주지 않고 시작하면(StateTreeStartParameters::randomSeed) 모든 instance가 같은 순서로
// 뽑는다. NPC마다 다르게 하려면 시작할 때 저마다 다른 seed를 준다.
//
// 사용 예: 30%로만 도발 상태에 들어간다: threshold = 0.3.
ROCKS_CLASS()
class ROCKS_STATETREE_API StateTreeRandomCondition final : public StateTreeCondition {
    ROCKS_GENERATED_BODY()

public:
    explicit StateTreeRandomCondition(Allocator& allocator) noexcept
        : StateTreeCondition(allocator) {
    }

    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override;

    StateTreeInstanceDefaults InstanceDefaults() const noexcept override;

    // 묶지 않은 입력의 값이다.
    ROCKS_PROPERTY(Edit, Category = "Parameter") StateTreeRandomConditionInstanceData instance;
};

} // namespace rocks

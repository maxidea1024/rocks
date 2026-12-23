#pragma once

#include <Meta/Annotations.h>
#include <StateTree/StateTreeInstanceDefaults.h>
#include <StateTree/StateTreeTask.h>
#include <StateTree/Tasks/StateTreeDelayTaskInstanceData.h>

namespace rocks {

// 정한 시간을 기다렸다가 성공하는 task다(UE FStateTreeDelayTask — Docs/Design/StateTree 11.15절).
// 들어갈 때 시간을 한 번 정하고, 이 실행의 난수에서 뽑으므로 seed가 같으면 결과도 같다. 다른 할
// 일이 없는 tree는 기다리는 동안 잔다.
//
// 사용 예: 순찰 지점에서 2초에서 4초 동안 둘러본다: duration = 3, randomDeviation = 1.
ROCKS_CLASS()
class ROCKS_STATETREE_API StateTreeDelayTask final : public StateTreeTask {
    ROCKS_GENERATED_BODY()

public:
    explicit StateTreeDelayTask(Allocator& allocator) noexcept : StateTreeTask(allocator) {
    }

    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override;

    StateTreeInstanceDefaults InstanceDefaults() const noexcept override;

    // 묶지 않은 매개변수의 값이다.
    ROCKS_PROPERTY(Edit, Category = "Parameter") StateTreeDelayTaskInstanceData instance;
};

} // namespace rocks

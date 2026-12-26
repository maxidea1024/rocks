#pragma once

#include <Core/Memory/SharedPtr.h>

namespace rocks {

class BehaviorTreeComponent;
struct BehaviorTreeStep;

// World의 behavior tree가 내는 단계를 받는다(Docs/Design/AiRuntime 17.2절).
// BehaviorTreeDebugSubsystem::AddObserver로 건다. 기록하고 다시 보려면 BehaviorTreeRecorder를 쓴다.
class BehaviorTreeStepObserver {
public:
    virtual ~BehaviorTreeStepObserver() noexcept = default;

    // tree의 단계가 생겼다. task의 단계는 ExecuteTask가 돌아온 뒤에 온다. step은 바뀌지 않으므로
    // World가 끝난 뒤까지 쥐고 있어도 된다. 다만 메모리는 Engine에 준 allocator의 것이라 그
    // allocator가 사라지기 전에 놓는다. 실행기 안에서 불리므로 읽기만 한다. World를 멈추라고
    // 청하는 것(World::SetDebugPaused)은 된다.
    virtual void OnBehaviorTreeStep(const BehaviorTreeComponent& tree,
                                    const SharedPtr<const BehaviorTreeStep>& step) noexcept = 0;
};

} // namespace rocks

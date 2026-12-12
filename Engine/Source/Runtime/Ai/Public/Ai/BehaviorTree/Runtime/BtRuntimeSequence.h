#pragma once

#include <Ai/BehaviorTree/Runtime/BtRuntimeComposite.h>

namespace rocks {

// BtSequence의 실행 노드다(UE UBTComposite_Sequence — Docs/Design/AiRuntime 3.4절).
class ROCKS_AI_API BtRuntimeSequence final : public BtRuntimeComposite {
public:
    BtRuntimeSequence() noexcept = default;

    // 처음이면 0번, 앞 자식이 성공했고 다음이 있으면 다음, 아니면 부모로 돌아간다(UE).
    int32 NextChild(BtSearchData& search, int32 previousChild,
                    BtNodeResult lastResult) const noexcept override;

    // 순서를 깨므로 낮은 우선순위 중단을 못 한다(UE CanAbortLowerPriority 거짓).
    bool CanAbortLowerPriority() const noexcept override {
        return false;
    }
};

} // namespace rocks

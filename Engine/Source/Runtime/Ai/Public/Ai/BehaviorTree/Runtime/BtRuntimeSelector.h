#pragma once

#include <Ai/BehaviorTree/Runtime/BtRuntimeComposite.h>

namespace rocks {

// BtSelector의 실행 노드다(UE UBTComposite_Selector — Docs/Design/AiRuntime 3.4절).
class ROCKS_AI_API BtRuntimeSelector final : public BtRuntimeComposite {
public:
    BtRuntimeSelector() noexcept = default;

    // 처음이면 0번, 앞 자식이 실패했고 다음이 있으면 다음, 아니면 부모로 돌아간다(UE).
    int32 NextChild(BtSearchData& search, int32 previousChild,
                    BtNodeResult lastResult) const noexcept override;
};

} // namespace rocks

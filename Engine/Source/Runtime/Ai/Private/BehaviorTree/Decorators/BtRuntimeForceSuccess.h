#pragma once

#include <Ai/BehaviorTree/Runtime/BtRuntimeDecorator.h>

namespace rocks {

// BtDecoratorForceSuccess 실행 노드다(UE UBTDecorator_ForceSuccess — Docs/Design/AiRuntime 8.4절).
class BtRuntimeForceSuccess final : public BtRuntimeDecorator {
public:
    BtRuntimeForceSuccess() noexcept;

    // 결과를 Succeeded로 바꾼다. 탐색 밖이면 탐색 root가 부모 또는 자기 노드일 때만이다(UE).
    // Aborted를 바꾸려 하면 계약 위반 Error다(UE checkf).
    void OnNodeProcessed(BtSearchData& search, BtNodeResult& result) const noexcept override;
};

} // namespace rocks

#pragma once

#include "../Script/BtScriptBinding.h"

#include <Ai/BehaviorTree/Runtime/BtNodeMemory.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeService.h>
#include <Base/Types.h>
#include <Core/Text/String.h>

namespace rocks {

// BtScriptService 재정의 가능 함수 번호다(Docs/Design/AiRuntime 14.5절). 일반 버전 바로 뒤가 AI
// 버전이다.
enum class BtScriptServiceFunction : uint8 {
    Tick,
    TickAi,
    SearchStart,
    SearchStartAi,
    Activation,
    ActivationAi,
    Deactivation,
    DeactivationAi,
    Count
};

// BtServiceScriptNode 실행 노드다(UE UBTService_BlueprintBase의 동작 몫 — 14.8절). 공유 노드라
// 알림 표지를 모두 켜고 처리기가 호출 때의 구현 판정으로 거른다(AID86).
class BtRuntimeScriptService final : public BtRuntimeService {
public:
    BtRuntimeScriptService(BtScriptBinding binding, String description) noexcept;

    usize InstanceMemorySize() const noexcept override {
        return BtNodeMemory<BtScriptNodeMemory>::Size;
    }

    usize InstanceMemoryAlignment() const noexcept override {
        return BtNodeMemory<BtScriptNodeMemory>::Alignment;
    }

    void InitializeMemory(BehaviorTreeComponent& owner, uint8* memory,
                          BtMemoryInit reason) const noexcept override;
    void CleanupMemory(BehaviorTreeComponent& owner, uint8* memory,
                       BtMemoryClear reason) const noexcept override;

    // tick도 탐색 시작도 구현하지 않았으면 할 일이 없다(UE는 표지로 건너뛴다).
    void NotifyParentActivation(BtSearchData& search) const noexcept override;
    void OnSearchStart(BtSearchData& search) const noexcept override;
    void OnBecomeRelevant(BehaviorTreeComponent& owner, uint8* memory) const noexcept override;
    void OnCeaseRelevant(BehaviorTreeComponent& owner, uint8* memory) const noexcept override;
    void TickNode(BehaviorTreeComponent& owner, uint8* memory,
                  float deltaSeconds) const noexcept override;
    Result<void> StaticDescription(String& out) const noexcept override;

private:
    BtScriptBinding binding_;
    String description_;
};

} // namespace rocks

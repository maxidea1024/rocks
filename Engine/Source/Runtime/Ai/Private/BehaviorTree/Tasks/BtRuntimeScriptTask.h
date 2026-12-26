#pragma once

#include "../Script/BtScriptBinding.h"

#include <Ai/BehaviorTree/Runtime/BtNodeMemory.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeTask.h>
#include <Base/Types.h>
#include <Core/Text/String.h>

namespace rocks {

// BtScriptTask 재정의 가능 함수 번호다(함수 ID 표·호출 실패 경고 bit — Docs/Design/AiRuntime
// 14.5절). 일반 버전 바로 뒤가 AI 버전이다.
enum class BtScriptTaskFunction : uint8 {
    Execute,
    ExecuteAi,
    Abort,
    AbortAi,
    Tick,
    TickAi,
    Count
};

// 스크립트 task의 node memory다(14.4절): 노드 객체와 tick 카운트다운(UE FIntervalCountdown
// TimeLeft).
struct BtScriptTaskMemory {
    BtScriptNodeMemory script;
    float tickTimeLeft = 0.0f;
};

// BtTaskScriptNode 실행 노드다(UE UBTTask_BlueprintBase의 동작 몫 — 14.4절·14.6절). 공유 노드라
// 알림 표지(tick·task finished)를 모두 켜고, 처리기가 호출 때의 구현 판정으로 거른다(AID86).
// 노드 객체는 InitializeMemory(Initialize)가 World에 만들고 CleanupMemory(Destroy)가 파괴한다.
class BtRuntimeScriptTask final : public BtRuntimeTask {
public:
    BtRuntimeScriptTask(BtScriptBinding binding, float tickInterval, String description) noexcept;

    usize InstanceMemorySize() const noexcept override {
        return BtNodeMemory<BtScriptTaskMemory>::Size;
    }

    usize InstanceMemoryAlignment() const noexcept override {
        return BtNodeMemory<BtScriptTaskMemory>::Alignment;
    }

    void InitializeMemory(BehaviorTreeComponent& owner, uint8* memory,
                          BtMemoryInit reason) const noexcept override;
    void CleanupMemory(BehaviorTreeComponent& owner, uint8* memory,
                       BtMemoryClear reason) const noexcept override;

    BtNodeResult ExecuteTask(BehaviorTreeComponent& owner, uint8* memory) const noexcept override;
    BtNodeResult AbortTask(BehaviorTreeComponent& owner, uint8* memory) const noexcept override;
    void TickTask(BehaviorTreeComponent& owner, uint8* memory,
                  float deltaSeconds) const noexcept override;
    void OnTaskFinished(BehaviorTreeComponent& owner, uint8* memory,
                        BtNodeResult result) const noexcept override;
    Result<void> StaticDescription(String& out) const noexcept override;

private:
    BtScriptBinding binding_;
    float tickInterval_ = -1.0f;
    String description_;
};

} // namespace rocks

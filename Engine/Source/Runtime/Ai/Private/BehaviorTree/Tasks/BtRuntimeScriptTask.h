#pragma once

#include <Ai/BehaviorTree/Runtime/BtNodeMemory.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeTask.h>
#include <Base/Types.h>
#include <Core/Text/String.h>
#include <Meta/TypeSchema.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class BtScriptTask;

// BtScriptTask 재정의 가능 함수 번호다(함수 ID 표·호출 실패 경고 bit — Docs/Design/AiRuntime
// 14.5절).
enum class BtScriptTaskFunction : uint8 {
    Execute,
    ExecuteAi,
    Abort,
    AbortAi,
    Tick,
    TickAi,
    Count
};

// 스크립트 task의 node memory다(14.4절): BT instance의 노드 객체, tick 카운트다운(UE
// FIntervalCountdown TimeLeft), 객체를 빌리지 못한 Error를 남겼는지(memory마다 한 번).
struct BtScriptNodeMemory {
    ObjectHandle instance;
    float tickTimeLeft = 0.0f;
    bool missingReported = false;
};

// BtTaskScriptNode 실행 노드다(UE UBTTask_BlueprintBase의 동작 몫 — 14.4절·14.6절). 공유 노드라
// 알림 표지(tick·task finished)를 모두 켜고, 처리기가 호출 때의 구현 판정으로 거른다(AID86).
// 노드 객체는 InitializeMemory(Initialize)가 World에 만들고 CleanupMemory(Destroy)가 파괴한다.
class BtRuntimeScriptTask final : public BtRuntimeTask {
public:
    BtRuntimeScriptTask(TypeId scriptClass, float tickInterval, const Guid* functionIds,
                        String description) noexcept;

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

    BtNodeResult ExecuteTask(BehaviorTreeComponent& owner, uint8* memory) const noexcept override;
    BtNodeResult AbortTask(BehaviorTreeComponent& owner, uint8* memory) const noexcept override;
    void TickTask(BehaviorTreeComponent& owner, uint8* memory,
                  float deltaSeconds) const noexcept override;
    void OnTaskFinished(BehaviorTreeComponent& owner, uint8* memory,
                        BtNodeResult result) const noexcept override;
    Result<void> StaticDescription(String& out) const noexcept override;

    // 노드 객체의 Sparks 클래스다.
    TypeId ScriptClass() const noexcept {
        return scriptClass_;
    }

private:
    // 노드 객체를 만들어 component 목록에 넣는다(실패면 Error 뒤 null — AID91·AID95).
    ObjectHandle CreateInstance(BehaviorTreeComponent& owner) const noexcept;
    // 호출 상태를 채운다(Initialize·RestoreSubtree).
    void BindInstance(BehaviorTreeComponent& owner, uint8* memory,
                      BtScriptTask& task) const noexcept;
    // 있어야 할 노드 객체를 빌리지 못했다(외부 파괴 등) — memory마다 한 번 Error다. handle이
    // null이면 만들기 실패가 이미 Error를 남겼다(AID91).
    void ReportMissingInstance(BehaviorTreeComponent& owner, BtScriptNodeMemory& state,
                               ErrorCode error) const noexcept;

    TypeId scriptClass_;
    float tickInterval_ = -1.0f;
    Guid functionIds_[static_cast<usize>(BtScriptTaskFunction::Count)];
    String description_;
};

} // namespace rocks

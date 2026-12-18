#include "../../AiLog.h"

#include <Ai/BehaviorTree/BehaviorTreeComponent.generated.h>
#include <Ai/BehaviorTree/BehaviorTreeComponent.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeTask.h>
#include <Ai/BehaviorTree/Script/BtScriptTask.h>
#include <Core/Text/NamePool.h>
#include <Gameplay/Ai/AiRequestId.h>
#include <World/World.h>

// BtScriptTask의 기반 본문과 스크립트가 부르는 함수다(UE BTTask_BlueprintBase.cpp — Docs/Design/
// AiRuntime 14.3절·14.12절).
namespace rocks {

namespace {

// 호출 상태가 떨어졌을 때(만들기 전·파괴 뒤) 로그의 노드 이름이다(14.12절).
constexpr StringView DetachedScriptNodeName = "(detached)";
// 메시지 이름을 풀지 못했을 때의 로그 글이다.
constexpr StringView UnknownMessageName = "(unknown name)";
// SetFinishOnMessage의 요청 id다(UE RequestID 기본 −1 — AiRequestId::Invalid(), 아무 요청).
constexpr int32 AnyScriptRequestId = -1;

StringView ScriptTaskNodeName(const BtScriptCallState& call) noexcept {
    return call.node != nullptr ? call.node->NodeName() : DetachedScriptNodeName;
}

// 호출 상태의 component와 실행 노드로 function(component, node)을 부른다. 떨어졌거나 component를
// 빌리지 못하면(파괴 대기 등) 거짓이다.
template <class Function>
bool WithScriptTaskOwner(const BtScriptCallState& call, Function&& function) noexcept {
    if (call.node == nullptr || call.world == nullptr) {
        return false;
    }

    const BtRuntimeTask& node = *static_cast<const BtRuntimeTask*>(call.node);
    auto done = call.world->With<BehaviorTreeComponent>(
        call.component,
        [&](BehaviorTreeComponent& component) noexcept { function(component, node); });
    return done.IsOk();
}

// 자기 BT instance의 task 상태다(떨어졌으면 Inactive — AID97).
BtTaskStatus OwnTaskStatus(const BtScriptCallState& call) noexcept {
    BtTaskStatus status = BtTaskStatus::Inactive;
    static_cast<void>(WithScriptTaskOwner(call, [&](BehaviorTreeComponent& component,
                                                    const BtRuntimeTask& node) noexcept {
        status = component.TaskStatus(node, component.FindInstanceByIdIndex(call.instanceIdIndex));
    }));
    return status;
}

} // namespace

BtScriptTask::BtScriptTask(Allocator& allocator) noexcept {
    static_cast<void>(allocator);
}

// --- 재정의 가능 함수의 기반 본문: 비어 있다(스크립트 `base.` 호출도 여기로 온다 — AID98) ---

void BtScriptTask::ReceiveExecute(WeakObjectRef<Actor> owner) noexcept {
    static_cast<void>(owner);
}

void BtScriptTask::ReceiveExecuteAi(WeakObjectRef<AiController> controller,
                                    WeakObjectRef<Pawn> pawn) noexcept {
    static_cast<void>(controller);
    static_cast<void>(pawn);
}

void BtScriptTask::ReceiveAbort(WeakObjectRef<Actor> owner) noexcept {
    static_cast<void>(owner);
}

void BtScriptTask::ReceiveAbortAi(WeakObjectRef<AiController> controller,
                                  WeakObjectRef<Pawn> pawn) noexcept {
    static_cast<void>(controller);
    static_cast<void>(pawn);
}

void BtScriptTask::ReceiveTick(WeakObjectRef<Actor> owner, float deltaSeconds) noexcept {
    static_cast<void>(owner);
    static_cast<void>(deltaSeconds);
}

void BtScriptTask::ReceiveTickAi(WeakObjectRef<AiController> controller, WeakObjectRef<Pawn> pawn,
                                 float deltaSeconds) noexcept {
    static_cast<void>(controller);
    static_cast<void>(pawn);
    static_cast<void>(deltaSeconds);
}

// --- 스크립트가 부르는 함수 ---

void BtScriptTask::FinishExecute(bool success) noexcept {
    const BtNodeResult result = success ? BtNodeResult::Succeeded : BtNodeResult::Failed;
    if (call_.storeFinishResult) {
        call_.currentCallResult = result;
        return;
    }

    bool finished = false;
    const bool aborting = call_.isAborting;
    const uint16 idIndex = call_.instanceIdIndex;
    static_cast<void>(WithScriptTaskOwner(
        call_, [&](BehaviorTreeComponent& component, const BtRuntimeTask& node) noexcept {
            const int32 instance = component.FindInstanceByIdIndex(idIndex);
            if (!aborting && component.TaskStatus(node, instance) == BtTaskStatus::Active) {
                finished = true;
                node.FinishLatentTask(component, result);
            }
        }));
    if (!finished) {
        Log::Warning(LogBehaviorTree,
                     "Behavior tree script task {Node} FinishExecute was called while the task is "
                     "not executing",
                     ScriptTaskNodeName(call_));
    }
}

void BtScriptTask::FinishAbort() noexcept {
    if (call_.storeFinishResult) {
        call_.currentCallResult = BtNodeResult::Aborted;
        return;
    }

    bool finished = false;
    const bool aborting = call_.isAborting;
    const uint16 idIndex = call_.instanceIdIndex;
    static_cast<void>(WithScriptTaskOwner(
        call_, [&](BehaviorTreeComponent& component, const BtRuntimeTask& node) noexcept {
            const int32 instance = component.FindInstanceByIdIndex(idIndex);
            if (aborting && component.TaskStatus(node, instance) == BtTaskStatus::Aborting) {
                finished = true;
                node.FinishLatentAbort(component);
            }
        }));
    if (!finished) {
        Log::Warning(LogBehaviorTree,
                     "Behavior tree script task {Node} FinishAbort was called while the task is "
                     "not aborting",
                     ScriptTaskNodeName(call_));
    }
}

void BtScriptTask::SetFinishOnMessage(Name message) noexcept {
    SetFinishOnMessageWithId(message, AnyScriptRequestId);
}

void BtScriptTask::SetFinishOnMessageWithId(Name message, int32 requestId) noexcept {
    // UE FAIRequestID(int32) 그대로 uint32로 바꾼다(−1 → Invalid, 아무 요청).
    const AiRequestId id = AiRequestId::FromValue(static_cast<uint32>(requestId));
    ErrorCode error = ErrorCode::None;
    const bool reached = WithScriptTaskOwner(
        call_, [&](BehaviorTreeComponent& component, const BtRuntimeTask& node) noexcept {
            auto waited = node.WaitForMessage(component, message, id);
            error = waited ? ErrorCode::None : waited.Error();
        });
    if (!reached) {
        error = ErrorCode::NotReady;
    }

    if (error == ErrorCode::None) {
        return;
    }

    // 메시지 이름은 World 이름 pool에서 푼다(풀지 못하면 대신 글).
    NamePool* names = call_.world != nullptr ? call_.world->Objects().Names() : nullptr;
    auto lease = names != nullptr ? names->Acquire(message)
                                  : Result<NameLease>::Failure(ErrorCode::NotReady);
    Log::Error(LogBehaviorTree,
               "Behavior tree script task {Node} could not wait for message {Message} ({Error})",
               ScriptTaskNodeName(call_), lease ? lease.Value().View() : UnknownMessageName,
               ErrorCodeName(error));
}

bool BtScriptTask::IsTaskExecuting() const noexcept {
    return OwnTaskStatus(call_) == BtTaskStatus::Active;
}

bool BtScriptTask::IsTaskAborting() const noexcept {
    // UE IsTaskAborting은 bIsAborting을 돌려준다(task 상태가 아니다 — StopTree는 중단 표시 전에
    // ReceiveAbort를 부른다).
    return call_.isAborting;
}

WeakObjectRef<Actor> BtScriptTask::OwnerActor() const noexcept {
    return WeakObjectRef<Actor>(call_.ownerActor);
}

WeakObjectRef<AiController> BtScriptTask::OwnerController() const noexcept {
    return WeakObjectRef<AiController>(call_.ownerController);
}

} // namespace rocks

#include "../../AiLog.h"
#include "BtScriptOwner.h"

#include <Ai/BehaviorTree/Runtime/BtRuntimeTask.h>
#include <Ai/BehaviorTree/Script/BtScriptTask.h>
#include <Core/Text/NamePool.h>
#include <Gameplay/Ai/AiRequestId.h>

// BtScriptTask의 기반 본문과 스크립트가 부르는 함수다(UE BTTask_BlueprintBase.cpp — Docs/Design/
// AiRuntime 14.3절·14.12절).
namespace rocks {

namespace {

// SetFinishOnMessage의 요청 id다(UE RequestID 기본 −1 — AiRequestId::Invalid(), 아무 요청).
constexpr int32 AnyScriptRequestId = -1;

// 자기 BT instance의 task 상태다(떨어졌으면 Inactive — AID97).
BtTaskStatus OwnTaskStatus(const BtScriptCallState& call) noexcept {
    BtTaskStatus status = BtTaskStatus::Inactive;
    static_cast<void>(WithBtScriptOwner<BtRuntimeTask>(
        call, [&](BehaviorTreeComponent& component, const BtRuntimeTask& node) noexcept {
            status =
                component.TaskStatus(node, component.FindInstanceByIdIndex(call.instanceIdIndex));
        }));
    return status;
}

} // namespace

BtScriptTask::BtScriptTask(Allocator& allocator) noexcept : BtScriptNode(allocator) {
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
    BtScriptCallState& call = CallState();
    const BtNodeResult result = success ? BtNodeResult::Succeeded : BtNodeResult::Failed;
    if (call.storeFinishResult) {
        call.currentCallResult = result;
        return;
    }

    bool finished = false;
    const bool aborting = call.isAborting;
    const uint16 idIndex = call.instanceIdIndex;
    static_cast<void>(WithBtScriptOwner<BtRuntimeTask>(
        call, [&](BehaviorTreeComponent& component, const BtRuntimeTask& node) noexcept {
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
                     BtScriptNodeName(call));
    }
}

void BtScriptTask::FinishAbort() noexcept {
    BtScriptCallState& call = CallState();
    if (call.storeFinishResult) {
        call.currentCallResult = BtNodeResult::Aborted;
        return;
    }

    bool finished = false;
    const bool aborting = call.isAborting;
    const uint16 idIndex = call.instanceIdIndex;
    static_cast<void>(WithBtScriptOwner<BtRuntimeTask>(
        call, [&](BehaviorTreeComponent& component, const BtRuntimeTask& node) noexcept {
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
                     BtScriptNodeName(call));
    }
}

void BtScriptTask::SetFinishOnMessage(StringView message) noexcept {
    SetFinishOnMessageWithId(message, AnyScriptRequestId);
}

void BtScriptTask::SetFinishOnMessageWithId(StringView message, int32 requestId) noexcept {
    // UE FAIRequestID(int32) 그대로 uint32로 바꾼다(−1 → Invalid, 아무 요청).
    const AiRequestId id = AiRequestId::FromValue(static_cast<uint32>(requestId));

    // 메시지 이름은 World 이름 pool에 넣는다(Sparks에는 Name 타입이 없다 — 개정 66).
    NamePool* names = CallState().world != nullptr ? CallState().world->Objects().Names() : nullptr;
    auto interned =
        names != nullptr ? names->TryIntern(message) : Result<Name>::Failure(ErrorCode::NotReady);
    ErrorCode error = interned ? ErrorCode::None : interned.Error();
    if (interned) {
        const bool reached = WithBtScriptOwner<BtRuntimeTask>(
            CallState(), [&](BehaviorTreeComponent& component, const BtRuntimeTask& node) noexcept {
                auto waited = node.WaitForMessage(component, interned.Value(), id);
                error = waited ? ErrorCode::None : waited.Error();
            });
        if (!reached) {
            error = ErrorCode::NotReady;
        }
    }

    if (error == ErrorCode::None) {
        return;
    }

    Log::Error(LogBehaviorTree,
               "Behavior tree script task {Node} could not wait for message {Message} ({Error})",
               BtScriptNodeName(CallState()), message, ErrorCodeName(error));
}

bool BtScriptTask::IsTaskExecuting() const noexcept {
    return OwnTaskStatus(CallState()) == BtTaskStatus::Active;
}

bool BtScriptTask::IsTaskAborting() const noexcept {
    // UE IsTaskAborting은 bIsAborting을 돌려준다(task 상태가 아니다 — StopTree는 중단 표시 전에
    // ReceiveAbort를 부른다).
    return CallState().isAborting;
}

} // namespace rocks

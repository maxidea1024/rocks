#include "BtScriptOwner.h"

#include <Ai/BehaviorTree/BehaviorTreeComponent.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeDecorator.h>
#include <Ai/BehaviorTree/Script/BtScriptDecorator.h>

// BtScriptDecorator의 기반 본문과 스크립트가 부르는 함수다(UE BTDecorator_BlueprintBase.cpp —
// Docs/Design/AiRuntime 14.3절·14.7절).
namespace rocks {

BtScriptDecorator::BtScriptDecorator(Allocator& allocator) noexcept : BtScriptNode(allocator) {
}

// --- 재정의 가능 함수의 기반 본문: 비어 있다(스크립트 `base.` 호출도 여기로 온다 — AID98) ---

Result<bool> BtScriptDecorator::PerformConditionCheck(WeakObjectRef<Actor> owner) noexcept {
    static_cast<void>(owner);
    return Result<bool>::Success(false);
}

Result<bool> BtScriptDecorator::PerformConditionCheckAi(WeakObjectRef<AiController> controller,
                                                        WeakObjectRef<Pawn> pawn) noexcept {
    static_cast<void>(controller);
    static_cast<void>(pawn);
    return Result<bool>::Success(false);
}

void BtScriptDecorator::ReceiveExecutionStart(WeakObjectRef<Actor> owner) noexcept {
    static_cast<void>(owner);
}

void BtScriptDecorator::ReceiveExecutionStartAi(WeakObjectRef<AiController> controller,
                                                WeakObjectRef<Pawn> pawn) noexcept {
    static_cast<void>(controller);
    static_cast<void>(pawn);
}

void BtScriptDecorator::ReceiveExecutionFinish(WeakObjectRef<Actor> owner,
                                               BtNodeResult result) noexcept {
    static_cast<void>(owner);
    static_cast<void>(result);
}

void BtScriptDecorator::ReceiveExecutionFinishAi(WeakObjectRef<AiController> controller,
                                                 WeakObjectRef<Pawn> pawn,
                                                 BtNodeResult result) noexcept {
    static_cast<void>(controller);
    static_cast<void>(pawn);
    static_cast<void>(result);
}

void BtScriptDecorator::ReceiveObserverActivated(WeakObjectRef<Actor> owner) noexcept {
    static_cast<void>(owner);
}

void BtScriptDecorator::ReceiveObserverActivatedAi(WeakObjectRef<AiController> controller,
                                                   WeakObjectRef<Pawn> pawn) noexcept {
    static_cast<void>(controller);
    static_cast<void>(pawn);
}

void BtScriptDecorator::ReceiveObserverDeactivated(WeakObjectRef<Actor> owner) noexcept {
    static_cast<void>(owner);
}

void BtScriptDecorator::ReceiveObserverDeactivatedAi(WeakObjectRef<AiController> controller,
                                                     WeakObjectRef<Pawn> pawn) noexcept {
    static_cast<void>(controller);
    static_cast<void>(pawn);
}

void BtScriptDecorator::ReceiveTick(WeakObjectRef<Actor> owner, float deltaSeconds) noexcept {
    static_cast<void>(owner);
    static_cast<void>(deltaSeconds);
}

void BtScriptDecorator::ReceiveTickAi(WeakObjectRef<AiController> controller,
                                      WeakObjectRef<Pawn> pawn, float deltaSeconds) noexcept {
    static_cast<void>(controller);
    static_cast<void>(pawn);
    static_cast<void>(deltaSeconds);
}

// --- 스크립트가 부르는 함수 ---

bool BtScriptDecorator::IsDecoratorExecutionActive() const noexcept {
    bool executing = false;
    static_cast<void>(WithBtScriptOwner<BtRuntimeDecorator>(
        CallState(),
        [&](BehaviorTreeComponent& component, const BtRuntimeDecorator& decorator) noexcept {
            const BtRuntimeNode* node = decorator.MyNode();
            executing =
                node != nullptr && component.IsExecutingBranch(*node, decorator.ChildIndex());
        }));
    return executing;
}

bool BtScriptDecorator::IsDecoratorObserverActive() const noexcept {
    bool observing = false;
    const uint16 idIndex = CallState().instanceIdIndex;
    static_cast<void>(WithBtScriptOwner<BtRuntimeDecorator>(
        CallState(),
        [&](BehaviorTreeComponent& component, const BtRuntimeDecorator& decorator) noexcept {
            observing =
                component.IsAuxNodeActive(decorator, component.FindInstanceByIdIndex(idIndex));
        }));
    return observing;
}

} // namespace rocks

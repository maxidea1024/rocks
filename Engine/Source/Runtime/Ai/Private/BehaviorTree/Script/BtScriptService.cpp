#include "BtScriptOwner.h"

#include <Ai/BehaviorTree/BehaviorTreeComponent.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeService.h>
#include <Ai/BehaviorTree/Script/BtScriptService.h>

// BtScriptService의 기반 본문과 스크립트가 부르는 함수다(UE BTService_BlueprintBase.cpp —
// Docs/Design/AiRuntime 14.3절·14.8절).
namespace rocks {

BtScriptService::BtScriptService(Allocator& allocator) noexcept : BtScriptNode(allocator) {
}

// --- 재정의 가능 함수의 기반 본문: 비어 있다(스크립트 `base.` 호출도 여기로 온다 — AID98) ---

void BtScriptService::ReceiveTick(WeakObjectRef<Actor> owner, float deltaSeconds) noexcept {
    static_cast<void>(owner);
    static_cast<void>(deltaSeconds);
}

void BtScriptService::ReceiveTickAi(WeakObjectRef<AiController> controller,
                                    WeakObjectRef<Pawn> pawn, float deltaSeconds) noexcept {
    static_cast<void>(controller);
    static_cast<void>(pawn);
    static_cast<void>(deltaSeconds);
}

void BtScriptService::ReceiveSearchStart(WeakObjectRef<Actor> owner) noexcept {
    static_cast<void>(owner);
}

void BtScriptService::ReceiveSearchStartAi(WeakObjectRef<AiController> controller,
                                           WeakObjectRef<Pawn> pawn) noexcept {
    static_cast<void>(controller);
    static_cast<void>(pawn);
}

void BtScriptService::ReceiveActivation(WeakObjectRef<Actor> owner) noexcept {
    static_cast<void>(owner);
}

void BtScriptService::ReceiveActivationAi(WeakObjectRef<AiController> controller,
                                          WeakObjectRef<Pawn> pawn) noexcept {
    static_cast<void>(controller);
    static_cast<void>(pawn);
}

void BtScriptService::ReceiveDeactivation(WeakObjectRef<Actor> owner) noexcept {
    static_cast<void>(owner);
}

void BtScriptService::ReceiveDeactivationAi(WeakObjectRef<AiController> controller,
                                            WeakObjectRef<Pawn> pawn) noexcept {
    static_cast<void>(controller);
    static_cast<void>(pawn);
}

// --- 스크립트가 부르는 함수 ---

bool BtScriptService::IsServiceActive() const noexcept {
    bool active = false;
    const uint16 idIndex = CallState().instanceIdIndex;
    static_cast<void>(WithBtScriptOwner<BtRuntimeService>(
        CallState(),
        [&](BehaviorTreeComponent& component, const BtRuntimeService& service) noexcept {
            active = component.IsAuxNodeActive(service, component.FindInstanceByIdIndex(idIndex));
        }));
    return active;
}

} // namespace rocks

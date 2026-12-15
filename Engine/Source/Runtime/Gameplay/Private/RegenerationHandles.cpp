// 재생성 뒤 Gameplay native handle 옮기기다(Docs/Design/EngineRuntime 41장 — ScriptRuntime 28장
// 32.63절 c5d-D4·32.65절 c5d2-D1).
#include <Gameplay/Ai/AiController.generated.h>
#include <Gameplay/Ai/AiController.h>
#include <Gameplay/Ai/PathFollowingComponent.generated.h>
#include <Gameplay/Ai/PathFollowingComponent.h>
#include <Gameplay/Camera/CameraDirector.generated.h>
#include <Gameplay/Camera/CameraDirector.h>
#include <Gameplay/Components/CharacterMovementComponent.generated.h>
#include <Gameplay/Components/CharacterMovementComponent.h>
#include <Gameplay/Components/PawnMovementComponent.generated.h>
#include <Gameplay/Components/PawnMovementComponent.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/Controller.h>
#include <Gameplay/GameDirector.generated.h>
#include <Gameplay/GameDirector.h>
#include <Gameplay/GameState.generated.h>
#include <Gameplay/GameState.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <World/WorldTypes.h>

namespace rocks {

namespace {

// 배열 원소마다 옮긴다.
uint32 RemapGameplayHandles(Array<ObjectHandle>& handles, ActorRegenerationRemap remap,
                            void* user) noexcept {
    uint32 changed = 0;
    for (ObjectHandle& handle : handles) {
        changed += RemapRegenerationHandle(handle, remap, user);
    }

    return changed;
}

} // namespace

uint32 Controller::RemapRegenerationHandles(ActorRegenerationRemap remap, void* user) noexcept {
    const uint32 changed = RemapRegenerationHandle(pawn_, remap, user) +
                           RemapRegenerationHandle(playerState_, remap, user);
    return changed + Actor::RemapRegenerationHandles(remap, user);
}

uint32 Pawn::RemapRegenerationHandles(ActorRegenerationRemap remap, void* user) noexcept {
    const uint32 changed = RemapRegenerationHandle(controller_, remap, user) +
                           RemapRegenerationHandle(playerInputComponent_, remap, user) +
                           RemapRegenerationHandle(playerState_, remap, user);
    return changed + Actor::RemapRegenerationHandles(remap, user);
}

uint32 GameState::RemapRegenerationHandles(ActorRegenerationRemap remap, void* user) noexcept {
    const uint32 changed = RemapGameplayHandles(playerStates_, remap, user);
    return changed + Actor::RemapRegenerationHandles(remap, user);
}

uint32 PlayerState::RemapRegenerationHandles(ActorRegenerationRemap remap, void* user) noexcept {
    const uint32 changed = RemapRegenerationHandle(pawn_, remap, user);
    return changed + Actor::RemapRegenerationHandles(remap, user);
}

uint32 GameDirector::RemapRegenerationHandles(ActorRegenerationRemap remap, void* user) noexcept {
    const uint32 changed = RemapRegenerationHandle(gameState_, remap, user);
    return changed + Actor::RemapRegenerationHandles(remap, user);
}

uint32 PlayerController::RemapRegenerationHandles(ActorRegenerationRemap remap,
                                                  void* user) noexcept {
    // 입력 스택은 차례만 쥔 목록이다(구독 없음 — 41.2절).
    const uint32 changed = RemapRegenerationHandle(localPlayer_, remap, user) +
                           RemapRegenerationHandle(cameraDirector_, remap, user) +
                           RemapGameplayHandles(inputStack_, remap, user) +
                           RemapGameplayHandles(actorComponents_, remap, user);
    return changed + Controller::RemapRegenerationHandles(remap, user);
}

uint32 CameraDirector::RemapRegenerationHandles(ActorRegenerationRemap remap, void* user) noexcept {
    uint32 changed = 0;
    for (ObjectHandle& notified : notified_) {
        changed += RemapRegenerationHandle(notified, remap, user);
    }

    return changed + Actor::RemapRegenerationHandles(remap, user);
}

uint32 AiController::RemapRegenerationHandles(ActorRegenerationRemap remap, void* user) noexcept {
    const uint32 changed = RemapRegenerationHandle(brain_, remap, user) +
                           RemapRegenerationHandle(blackboard_, remap, user) +
                           RemapRegenerationHandle(perceptionComponent_, remap, user) +
                           RemapRegenerationHandle(gameplayTasks_, remap, user);
    return changed + Controller::RemapRegenerationHandles(remap, user);
}

uint32 PathFollowingComponent::RemapRegenerationHandles(ActorRegenerationRemap remap,
                                                        void* user) noexcept {
    uint32 changed = RemapRegenerationHandle(navMovement_, remap, user) +
                     RemapRegenerationHandle(destinationActor_, remap, user) +
                     RemapRegenerationHandle(currentCustomLink_, remap, user) +
                     RemapRegenerationHandle(moveSegmentCustomLink_, remap, user);
    // 부딪힘 구독은 옛 Pawn과 함께 사라졌다 — 새 Pawn에 다시 건다(41.2절).
    ObjectHandle pawn = hitPawn_;
    if (RemapRegenerationHandle(pawn, remap, user) != 0) {
        hitPawn_ = {};
        hitSubscription_ = {};
        SubscribeActorHit(pawn);
        ++changed;
    }

    return changed + PathFollowingAgentComponent::RemapRegenerationHandles(remap, user);
}

uint32 PawnMovementComponent::RemapRegenerationHandles(ActorRegenerationRemap remap,
                                                       void* user) noexcept {
    const uint32 changed = RemapRegenerationHandle(pawnOwner_, remap, user);
    return changed + NavMovementComponent::RemapRegenerationHandles(remap, user);
}

uint32 CharacterMovementComponent::RemapRegenerationHandles(ActorRegenerationRemap remap,
                                                            void* user) noexcept {
    // 기반(MovementComponent)이 갱신 대상을 먼저 옮긴다 — touch 구독은 그 뒤 새 대상에 건다.
    uint32 changed = PawnMovementComponent::RemapRegenerationHandles(remap, user);
    changed += RemapRegenerationHandle(deferredUpdatedComponent_, remap, user);

    ObjectHandle touched = touchSubscribedComponent_;
    if (RemapRegenerationHandle(touched, remap, user) != 0) {
        // 옛 대상의 구독은 옛 객체와 함께 사라졌다.
        touchSubscribedComponent_ = {};
        touchSubscription_ = {};
        SubscribeCapsuleTouch();
        ++changed;
    }

    // base나 간선 선행이 재생성되면 간선을 다시 건다(NotifyBaseChanged는 부르지 않는다 — 41.2절).
    ObjectHandle base = movementBase_;
    bool rebase = RemapRegenerationHandle(base, remap, user) != 0;
    for (const ObjectHandle prerequisite : baseTickPrerequisites_) {
        ObjectHandle probe = prerequisite;
        rebase = rebase || RemapRegenerationHandle(probe, remap, user) != 0;
    }

    if (rebase) {
        changed += base != movementBase_ ? 1u : 0u;
        RemoveBaseTickPrerequisites();
        movementBase_ = base;
        if (!base.IsNull() && IsDynamicBase(base)) {
            AddBaseTickPrerequisites(base);
        }
    }

    return changed;
}

} // namespace rocks

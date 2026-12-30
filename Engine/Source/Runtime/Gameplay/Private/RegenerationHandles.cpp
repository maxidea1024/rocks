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
#include <Gameplay/GameplayWorldSubsystem.h>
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
    // 리플렉션 필드라 참조 교체가 이미 옮겼을 수 있다. 그때는 바꿀 것이 없다.
    uint32 changed = 0;
    if (ObjectHandle pawn = PawnHandle(); RemapRegenerationHandle(pawn, remap, user) != 0) {
        pawn_ = WeakObjectRef<Pawn>(pawn);
        ROCKS_NET_DIRTY(pawn_);
        ++changed;
    }

    if (ObjectHandle state = PlayerStateHandle();
        RemapRegenerationHandle(state, remap, user) != 0) {
        SetPlayerState(state);
        ++changed;
    }

    // 이동 component만 재생성되면 그 tick 간선은 옛 component와 함께 사라졌다 — 새 component에
    // 다시 건다(파생 간선 포함 — AiController의 경로 추종, 41.2절).
    ObjectHandle movement = tickMovement_;
    if (RemapRegenerationHandle(movement, remap, user) != 0) {
        tickMovement_ = {};
        if (!PawnHandle().IsNull()) {
            AddPawnTickDependency(PawnHandle());
        }

        ++changed;
    }

    return changed + Actor::RemapRegenerationHandles(remap, user);
}

uint32 Pawn::RemapRegenerationHandles(ActorRegenerationRemap remap, void* user) noexcept {
    uint32 changed = RemapRegenerationHandle(controller_, remap, user) +
                     RemapRegenerationHandle(playerInputComponent_, remap, user);
    if (ObjectHandle state = PlayerStateHandle();
        RemapRegenerationHandle(state, remap, user) != 0) {
        SetPlayerState(state);
        ++changed;
    }

    return changed + Actor::RemapRegenerationHandles(remap, user);
}

uint32 GameState::RemapRegenerationHandles(ActorRegenerationRemap remap, void* user) noexcept {
    uint32 changed = RemapGameplayHandles(playerStates_, remap, user);
    // 이 객체가 재생성된 것이면 옛 객체가 남긴 값을 가져온다. 시작한 게임은 새 객체에서도 시작한
    // 것이다.
    if (auto* gameplay = GetWorld().GetSubsystem<GameplayWorldSubsystem>()) {
        detail::GameStateRecord& record = gameplay->regeneratedGameState_;
        ObjectHandle moved = record.object;
        if (RemapRegenerationHandle(moved, remap, user) != 0 && moved == Handle()) {
            SetDirectorType(record.directorType);
            hasBegunPlay_ = record.hasBegunPlay;
            ROCKS_NET_DIRTY(hasBegunPlay_);
            matchStarted_ = record.matchStarted;
            record = {};
            ++changed;
        }
    }

    return changed + Actor::RemapRegenerationHandles(remap, user);
}

uint32 PlayerState::RemapRegenerationHandles(ActorRegenerationRemap remap, void* user) noexcept {
    uint32 changed = RemapRegenerationHandle(pawn_, remap, user);
    // 이 객체가 재생성된 것이면 옛 객체가 남긴 값을 가져온다(반사 밖이라 엔진이 옮기지 않는다).
    if (auto* gameplay = GetWorld().GetSubsystem<GameplayWorldSubsystem>()) {
        for (detail::PlayerStateRecord& record : gameplay->regeneratedStates_) {
            ObjectHandle moved = record.object;
            if (RemapRegenerationHandle(moved, remap, user) == 0 || moved != Handle()) {
                continue;
            }

            playerName_ = Move(record.playerName);
            accountId_ = Move(record.accountId);
            playerId_ = record.playerId;
            isSpectator_ = record.isSpectator;
            isOnlySpectator_ = record.isOnlySpectator;
            isBot_ = record.isBot;
            inactive_ = record.inactive;
            ROCKS_NET_DIRTY(playerName_);
            ROCKS_NET_DIRTY(accountId_);
            ROCKS_NET_DIRTY(playerId_);
            ROCKS_NET_DIRTY(isSpectator_);
            ROCKS_NET_DIRTY(isOnlySpectator_);
            ROCKS_NET_DIRTY(isBot_);
            ROCKS_NET_DIRTY(inactive_);
            record.object = {};
            ++changed;
            break;
        }
    }

    return changed + Actor::RemapRegenerationHandles(remap, user);
}

uint32 GameDirector::RemapRegenerationHandles(ActorRegenerationRemap remap, void* user) noexcept {
    const uint32 changed = RemapRegenerationHandle(gameState_, remap, user) +
                           RemapGameplayHandles(inactivePlayerStates_, remap, user);
    return changed + Actor::RemapRegenerationHandles(remap, user);
}

uint32 PlayerController::RemapRegenerationHandles(ActorRegenerationRemap remap,
                                                  void* user) noexcept {
    // 입력 스택은 차례만 쥔 목록이다(구독 없음 — 41.2절).
    uint32 changed = RemapRegenerationHandle(player_, remap, user) +
                     RemapRegenerationHandle(cameraDirector_, remap, user) +
                     RemapGameplayHandles(inputStack_, remap, user) +
                     RemapGameplayHandles(actorComponents_, remap, user) +
                     RemapGameplayHandles(controllerComponents_, remap, user);
    // 재생성된 것도 계속 가리키는 중이다. 나감의 짝을 지킨다.
    changed += RemapRegenerationHandle(mouseTarget_.component, remap, user) +
               RemapRegenerationHandle(mouseTarget_.actor, remap, user);
    for (PointerTarget& target : fingerTargets_) {
        changed += RemapRegenerationHandle(target.component, remap, user) +
                   RemapRegenerationHandle(target.actor, remap, user);
    }

    // 이 객체가 재생성된 것이면 옛 객체가 셀을 읽던 자리를 가져온다.
    if (auto* gameplay = GetWorld().GetSubsystem<GameplayWorldSubsystem>()) {
        for (detail::PlayerControllerRecord& record : gameplay->regeneratedControllers_) {
            ObjectHandle moved = record.object;
            if (RemapRegenerationHandle(moved, remap, user) == 0 || moved != Handle()) {
                continue;
            }

            hasStreamingOrigin_ = true;
            ROCKS_NET_DIRTY(hasStreamingOrigin_);
            streamingOrigin_ = record.streamingOrigin;
            ROCKS_NET_DIRTY(streamingOrigin_);
            streamingOriginCount_ = record.streamingOriginCount;
            record.object = {};
            ++changed;
            break;
        }
    }

    return changed + Controller::RemapRegenerationHandles(remap, user);
}

uint32 CameraDirector::RemapRegenerationHandles(ActorRegenerationRemap remap, void* user) noexcept {
    // 대상 칸과 받은 목록을 함께 옮겨 view target hook 짝을 지킨다(37.3절 — UE ViewTarget·
    // PendingViewTarget은 반사 참조다).
    uint32 changed = RemapRegenerationHandle(current_.target, remap, user) +
                     RemapRegenerationHandle(pending_.target, remap, user);
    for (ObjectHandle& notified : notified_) {
        changed += RemapRegenerationHandle(notified, remap, user);
    }

    return changed + Actor::RemapRegenerationHandles(remap, user);
}

uint32 AiController::RemapRegenerationHandles(ActorRegenerationRemap remap, void* user) noexcept {
    // focus 칸은 옮기지 않는다(UE FocusInformation도 반사 밖 약한 참조 — 41.2절).
    uint32 changed = RemapRegenerationHandle(brain_, remap, user) +
                     RemapRegenerationHandle(blackboard_, remap, user) +
                     RemapRegenerationHandle(perceptionComponent_, remap, user);
    // 주장 Event 구독은 옛 component와 함께 사라졌다 — 새 component에 다시 건다.
    ObjectHandle tasks = gameplayTasks_;
    if (RemapRegenerationHandle(tasks, remap, user) != 0) {
        gameplayTasks_ = tasks;
        claimedSubscription_ = {};
        if (!tasks.IsNull()) {
            AttachGameplayTasks(PawnHandle());
        }

        ++changed;
    }

    return changed + Controller::RemapRegenerationHandles(remap, user);
}

uint32 PathFollowingComponent::RemapRegenerationHandles(ActorRegenerationRemap remap,
                                                        void* user) noexcept {
    uint32 changed = RemapRegenerationHandle(destinationActor_, remap, user) +
                     RemapRegenerationHandle(currentCustomLink_, remap, user) +
                     RemapRegenerationHandle(moveSegmentCustomLink_, remap, user);
    // 이동 연결은 양방향이다 — 새 이동 component에 이 경로 추종을 다시 알린다(SetNavMovement,
    // 옛 component는 끝나 풀 것이 없다).
    ObjectHandle movement = navMovement_;
    if (RemapRegenerationHandle(movement, remap, user) != 0) {
        navMovement_ = {};
        SetNavMovement(movement);
        ++changed;
    }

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

    ObjectHandle provider = rootMotionProvider_;
    if (RemapRegenerationHandle(provider, remap, user) != 0) {
        SetRootMotionProvider(provider);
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
        // base 칸이나 간선 선행이 바뀌었다 — 다시 건 것 하나로 센다.
        ++changed;
        RemoveBaseTickPrerequisites();
        movementBase_ = base;
        if (!base.IsNull() && IsDynamicBase(base)) {
            AddBaseTickPrerequisites(base);
        }
    }

    return changed;
}

} // namespace rocks

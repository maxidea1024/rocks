#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Gameplay/Ai/AiLogicResuming.h>
#include <Gameplay/Ai/AiMessage.h>
#include <Gameplay/Ai/AiRequestPriority.h>
#include <Gameplay/Ai/AiResourceLock.h>
#include <Meta/Annotations.h>
#include <World/Component.h>

namespace rocks {

// AI 판단 컴포넌트의 기반이다(UE UBrainComponent — Docs/Design/EngineRuntime 39.3절,
// Docs/Design/AiRuntime 4.10절). AiController가 Possess 때 StartLogic(startAiLogicOnPossess),
// UnPossess 때 Cleanup(stopAiLogicOnUnpossess)을 부른다. 기본은 아무것도 하지 않는다. behavior tree
// 같은 구현은 파생이 한다. 자원 잠금(LockResource)은 기반이 PauseLogic·ResumeLogic으로
// 한다(Docs/Design/AiRuntime 6.5절).
//
// AI 메시지(AiMessage)는 HandleMessage가 대기열에 넣고 파생의 Tick이 ProcessMessages로 관찰자에
// 보낸다(UE는 UBrainComponent::TickComponent가 처리한다 — Rocks BrainComponent는 Tick하지 않는다).
//
// 사용 예(파생):
//   void StartLogic() noexcept override { running_ = true; }
//   bool IsRunning() const noexcept override { return running_; }
//   void OnTick(const TickContext&) noexcept override { (void)ProcessMessages(); }
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(Abstract)
class ROCKS_GAMEPLAY_API BrainComponent : public Component {
    ROCKS_GENERATED_BODY()

public:
    explicit BrainComponent(Allocator& allocator) noexcept
        : Component(allocator), messagesToProcess_(allocator), messageObservers_(allocator),
          allocator_(&allocator) {
    }

    ~BrainComponent() noexcept override;

    // 판단을 시작한다(UE StartLogic).
    virtual void StartLogic() noexcept {
    }

    // 처음부터 다시 시작한다(UE RestartLogic).
    virtual void RestartLogic() noexcept {
    }

    // 판단을 멈춘다(UE StopLogic). reason은 로그용 설명이다.
    virtual void StopLogic(StringView reason) noexcept {
        (void)reason;
    }

    // 멈추고 쥔 자원을 놓는다(UE Cleanup — UnPossess가 부른다).
    virtual void Cleanup() noexcept {
    }

    // 잠시 멈춘다(UE PauseLogic). reason은 로그용 설명이다. 기반은 아무것도 하지 않는다.
    virtual void PauseLogic(StringView reason) noexcept {
        (void)reason;
    }

    // 다시 잇는다(UE ResumeLogic — Docs/Design/AiRuntime 6.4절). 기반은 Info 로그를 남기고,
    // RequestLogicRestartOnUnlock 표지가 있으면 끄고 RestartLogic을 부른 뒤 RestartedInstead,
    // 아니면 Continue를 돌려준다. 파생은 기반을 먼저 부르고 RestartedInstead면 잇는 처리를 하지
    // 않는다.
    virtual AiLogicResuming ResumeLogic(StringView reason) noexcept;

    virtual bool IsRunning() const noexcept {
        return false;
    }

    virtual bool IsPaused() const noexcept {
        return false;
    }

    // 지금 하는 판단을 여러 줄의 영어 글로 out 끝에 붙인다(UE GetDebugInfoString). 줄마다 끝에
    // 줄바꿈이 있다. 게임플레이 디버거가 보인다(Docs/Design/AiRuntime 15.4절). 기본은 아무것도
    // 붙이지 않는다. 오류: 할당 실패.
    virtual Result<void> DescribeLogic(String& out) const noexcept {
        static_cast<void>(out);
        return Result<void>::Success();
    }

    // 이 brain의 AI Controller다(UE GetAIOwner — Docs/Design/AiRuntime 2.6절): 주인 Actor가
    // AiController면 그것, Pawn이면 그 Controller가 AiController일 때 그것, 아니면 null이다. UE는
    // 등록 때 캐시하고 Rocks는 부를 때 계산한다(Possess 뒤에도 맞다). World 밖이면 null이다.
    ObjectHandle AiOwner() const noexcept;

    // --- 자원 잠금(UE IAIResourceInterface 구현 — Docs/Design/AiRuntime 6.5절) ---

    // priority로 판단을 잠근다(UE LockResource). 전에 잠기지 않았으면 PauseLogic("Locking Resource
    // with source {우선순위}")을 부른다.
    //   brain.LockResource(AiRequestPriority::HardScript);   // 스크립트 동작 동안 판단을 멈춘다
    void LockResource(AiRequestPriority priority) noexcept;

    // priority 잠금을 푼다(UE ClearResourceLock). 모두 풀리면 ResumeLogic("unlocked")이다.
    void ClearResourceLock(AiRequestPriority priority) noexcept;

    // 모든 잠금을 풀고 ResumeLogic("unlocked: forced")이다(UE ForceUnlockResource).
    void ForceUnlockResource() noexcept;

    bool IsResourceLocked() const noexcept {
        return resourceLock_.IsLocked();
    }

    // 잠겨 있으면 다음 해제 때 이어 가지 않고 RestartLogic하게 한다(UE
    // RequestLogicRestartOnUnlock). 잠겨 있지 않으면 무동작이다.
    void RequestLogicRestartOnUnlock() noexcept;

    const AiResourceLock& ResourceLock() const noexcept {
        return resourceLock_;
    }

    // --- AI 메시지(UE HandleMessage·FAIMessageObserver — AiRuntime 4.10절) ---

    // 메시지를 처리 대기열에 넣는다(UE HandleMessage). 파생은 기반을 부른 뒤 처리를 앞당길 수 있다
    // (behavior tree는 다음 Tick을 바로 잡는다). 할당 실패는 Error 로그 뒤 버린다.
    virtual void HandleMessage(const AiMessage& message) noexcept;

    // 메시지 관찰자를 등록한다(UE FAIMessageObserver::Create). 이름이 같고, requestFilter가 무효가
    // 아니면 메시지 requestId가 그와 IsEquivalent일 때 부른다(UE bFilterByID). 등록 순서대로
    // 부른다. 오류: 빈 observer InvalidArgument, 할당 실패 그 오류.
    //   auto handle = brain.RegisterMessageObserver(moveFinished, requestId,
    //       AiMessageObserver::CreateRaw(this, &Task::OnMoveFinished));
    Result<AiMessageObserverHandle> RegisterMessageObserver(Name message, AiRequestId requestFilter,
                                                            AiMessageObserver observer) noexcept;

    // 관찰자를 푼다(UE FAIMessageObserver::Unregister — 없는 handle은 할 일이 없다). 처리 중이면
    // 그 뒤로 부르지 않는다.
    void UnregisterMessageObserver(AiMessageObserverHandle handle) noexcept;

    // 처리를 기다리는 메시지 수다.
    usize PendingMessageCount() const noexcept {
        return messagesToProcess_.Size();
    }

protected:
    // 지금 대기열의 메시지를 받은 순서대로 관찰자에 보내고 비운다(UE
    // UBrainComponent::TickComponent). 처리 중 들어온 메시지는 다음 처리다. 처리한 메시지가 있으면
    // 참이다.
    bool ProcessMessages() noexcept;

private:
    struct MessageObserverEntry {
        explicit MessageObserverEntry(AiMessageObserver&& callback) noexcept
            : observer(Move(callback)) {
        }

        AiMessageObserver observer;
        Name message;
        AiRequestId requestFilter;
        AiMessageObserverHandle handle = InvalidAiMessageObserverHandle;
        bool removed = false;
    };

    void SweepRemovedMessageObservers() noexcept;

    ROCKS_NATIVE() Array<AiMessage> messagesToProcess_;
    ROCKS_NATIVE() Array<UniquePtr<MessageObserverEntry>> messageObservers_;
    ROCKS_NATIVE() Allocator* allocator_ = nullptr;
    ROCKS_NATIVE() AiMessageObserverHandle nextMessageObserverHandle_ = 1;
    ROCKS_NATIVE() uint32 dispatchDepth_ = 0;
    ROCKS_NATIVE() AiResourceLock resourceLock_;
    ROCKS_NATIVE() bool restartLogicOnUnlock_ = false;
};

} // namespace rocks

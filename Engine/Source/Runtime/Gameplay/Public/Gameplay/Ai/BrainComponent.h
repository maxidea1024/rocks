#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/StringView.h>
#include <Gameplay/Ai/AiMessage.h>
#include <Meta/Annotations.h>
#include <World/Component.h>

namespace rocks {

// AI 판단 컴포넌트의 기반이다(UE UBrainComponent — Docs/Design/EngineRuntime 39.3절,
// Docs/Design/AiRuntime 4.10절). AiController가 Possess 때 StartLogic(startAiLogicOnPossess),
// UnPossess 때 Cleanup(stopAiLogicOnUnpossess)을 부른다. 기본은 아무것도 하지 않는다. behavior tree
// 같은 구현은 파생이 한다(자원 잠금은 CR31 AI2d).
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

    // 잠시 멈춘다·다시 잇는다(UE PauseLogic·ResumeLogic).
    virtual void PauseLogic(StringView reason) noexcept {
        (void)reason;
    }

    virtual void ResumeLogic(StringView reason) noexcept {
        (void)reason;
    }

    virtual bool IsRunning() const noexcept {
        return false;
    }

    virtual bool IsPaused() const noexcept {
        return false;
    }

    // 이 brain의 AI Controller다(UE GetAIOwner — Docs/Design/AiRuntime 2.6절): 주인 Actor가
    // AiController면 그것, Pawn이면 그 Controller가 AiController일 때 그것, 아니면 null이다. UE는
    // 등록 때 캐시하고 Rocks는 부를 때 계산한다(Possess 뒤에도 맞다). World 밖이면 null이다.
    ObjectHandle AiOwner() const noexcept;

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
};

} // namespace rocks

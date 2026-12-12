#pragma once

#include <Core/Text/StringView.h>
#include <Meta/Annotations.h>
#include <World/Component.h>

namespace rocks {

// AI 판단 컴포넌트의 기반이다(UE UBrainComponent 중 Controller가 부르는 몫 — Docs/Design/
// EngineRuntime 39.3절). AiController가 Possess 때 StartLogic(startAiLogicOnPossess), UnPossess 때
// Cleanup(stopAiLogicOnUnpossess)을 부른다. 기본은 아무것도 하지 않는다. behavior tree 같은 구현은
// 파생이 한다(CR31 — 메시지·자원 잠금·blackboard도 그때).
//
// 사용 예(파생):
//   void StartLogic() noexcept override { running_ = true; }
//   bool IsRunning() const noexcept override { return running_; }
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(Abstract)
class ROCKS_GAMEPLAY_API BrainComponent : public Component {
    ROCKS_GENERATED_BODY()

public:
    explicit BrainComponent(Allocator& allocator) noexcept : Component(allocator) {
    }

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
};

} // namespace rocks

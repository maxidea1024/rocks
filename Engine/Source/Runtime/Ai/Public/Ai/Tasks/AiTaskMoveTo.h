#pragma once

#include <Ai/AiOptionFlag.h>
#include <Ai/Tasks/AiTask.h>
#include <Core/Delegate.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Gameplay/Ai/AiMoveRequest.h>
#include <Gameplay/Ai/AiRequestId.h>
#include <Gameplay/Ai/PathFollowingResult.h>
#include <Gameplay/Ai/PathFollowingTypes.h>
#include <Object/ObjectHandle.h>
#include <World/Navigation/NavQueryFilter.h>

namespace rocks {

// AI controller의 이동 task다(UE UAITask_MoveTo — Docs/Design/AiRuntime 7.8절). Movement 자원을
// 필요·주장하므로 같은 controller의 더 높은 우선순위 Movement task가 멈추게 하고(PauseMove) 끝나면
// 잇는다(ResumeMove, 실패하면 새 이동). 이동 끝은 경로 추종 requestFinished로 받는다. 연속 추적이면
// Actor 목표에 도착한 뒤 다음 Tick에 다시 이동한다.
//
// 사용 예:
//   auto task = AiTaskMoveTo::AiMoveTo(world, controller, Vec3d(500.0, 0.0, 0.0), {});
//   if (task) {
//       (void)task.Value()->moveFinished.TryAddLambda(
//           [](PathFollowingResultCode code, ObjectHandle controller) noexcept { ... });
//       task.Value()->ReadyForActivation();
//   }
//
// 수명: task는 component 목록과 부른 쪽이 쥔다. 경로 추종 구독은 약한 참조라 task가 먼저 사라져도
// 된다. 끝내거나 파괴하면 진행 중 이동을 OwnerFinished로 끝낸다.
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_AI_API AiTaskMoveTo final : public AiTask {
public:
    // controller의 이동 task를 AiTaskPriority::High로 만든다(UE AIMoveTo). goalActor가 있으면 Actor
    // 요청, 아니면 goalLocation 요청이다. 옵션은 PickAiOption으로 고르고 controller의 기본 filter와
    // allowStrafe를 넣는다. lockAiLogic이면 Logic을 주장한다(활성 동안 brain 잠금). 실행은 부른
    // 쪽이 ReadyForActivation한다. acceptanceRadius가 음수면 경로 추종 기본 반경이다. 오류:
    // controller가 AiController가 아니면 InvalidArgument, 그 밖에 만들기·초기화·filter 사본 오류.
    static Result<SharedPtr<AiTaskMoveTo>>
    AiMoveTo(World& world, ObjectHandle controller, const Vec3d& goalLocation,
             ObjectHandle goalActor,
             double acceptanceRadius = AiMoveRequest::DefaultAcceptanceRadius,
             AiOptionFlag stopOnOverlap = AiOptionFlag::Default,
             AiOptionFlag acceptPartialPath = AiOptionFlag::Default, bool usePathfinding = true,
             bool lockAiLogic = true, bool useContinuousGoalTracking = false,
             AiOptionFlag projectGoalOnNavigation = AiOptionFlag::Default,
             AiOptionFlag requireNavigableEndLocation = AiOptionFlag::Default) noexcept;

    // pausable, Movement 필요·주장, 요청 기본(AiMoveDefaults), 결과 Invalid다(UE 생성자).
    explicit AiTaskMoveTo(Allocator& allocator) noexcept;
    ~AiTaskMoveTo() noexcept override;

    // controller와 요청을 둔다(UE SetUp). request.filter가 있으면 사본을 두고 이동마다 그 사본을
    // 쓴다. 오류: filter 사본 실패(앞 값 그대로).
    Result<void> SetUp(ObjectHandle controller, const AiMoveRequest& request) noexcept;
    // 연속 추적을 켜고 끈다(UE SetContinuousGoalTracking). Tick task가 되므로 활성화 전에 부른다
    // (활성 중이면 Error 뒤 무시한다).
    void SetContinuousGoalTracking(bool enable) noexcept;

    const AiMoveRequest& MoveRequest() const noexcept {
        return moveRequest_;
    }

    // 지금 이동 요청 id다(UE MoveRequestID — 없으면 Invalid).
    AiRequestId MoveRequestId() const noexcept {
        return moveRequestId_;
    }

    // 끝 결과다(UE GetMoveResult — 끝나기 전 Invalid).
    PathFollowingResultCode MoveResult() const noexcept {
        return moveResult_;
    }

    // 끝 결과가 Success인지다(UE WasMoveSuccessful).
    bool WasMoveSuccessful() const noexcept {
        return moveResult_ == PathFollowingResultCode::Success;
    }

    // 지금 요청으로 이동한다(UE ConditionalPerformMove — Rocks는 미루기가 없어 바로 PerformMove,
    // Docs/Design/AiRuntime 7.9절 2). SetUp으로 요청을 바꾼 Active task를 다시 움직일 때 쓴다
    // (behavior tree MoveTo가 key 값이 바뀌면 부른다 — 8.12절).
    //   if (task->IsActive()) { task->ConditionalPerformMove(); }
    void ConditionalPerformMove() noexcept {
        PerformMove();
    }

    bool UsesContinuousGoalTracking() const noexcept {
        return continuousTracking_;
    }

    StringView DebugName() const noexcept override {
        return "AiTaskMoveTo";
    }

    // 요청이 실패해 Invalid로 끝났다(UE OnRequestFailed).
    MulticastDelegate<void()> requestFailed;
    // Invalid가 아닌 결과로 끝났다(UE OnMoveFinished — 결과, controller).
    MulticastDelegate<void(PathFollowingResultCode, ObjectHandle)> moveFinished;
    // 어떤 결과로든 끝났다(UE OnMoveTaskFinished — moveFinished·requestFailed 뒤).
    MulticastDelegate<void(PathFollowingResultCode, ObjectHandle)> moveTaskFinished;

protected:
    // 기반 → 연속 추적 Info → 요청 id 비움 → PerformMove(UE Activate).
    void Activate() noexcept override;
    // 다음 Tick 이동이 기다리면 PerformMove(UE SetTimerForNextTick 자리 — 7.9절 3).
    void TickTask(float deltaSeconds) noexcept override;
    // 기반 → 구독·대기 지움 → 진행 중 이동을 OwnerFinished로 끝냄(UE OnDestroy).
    void OnDestroy(bool ownerFinished) noexcept override;
    // 요청 id가 있으면 PauseMove, 대기 지움, 기반(UE Pause).
    void Pause() noexcept override;
    // 기반 뒤 이어 가지 못하면 새 이동(UE Resume).
    void Resume() noexcept override;

private:
    // 경로 추종 handle이다(controller가 없으면 null).
    ObjectHandle PathFollowing() const noexcept;
    PathFollowingStatus PathFollowingStatusNow() const noexcept;
    // 이동을 요청한다(UE PerformMove).
    void PerformMove() noexcept;
    // 진행 중 이동을 끝내고 결과를 두고 EndTask 뒤 알린다(UE FinishMoveTask).
    void FinishMoveTask(PathFollowingResultCode code) noexcept;
    // 경로 추종 끝 알림이다(UE OnRequestFinished).
    void OnRequestFinished(AiRequestId id, const PathFollowingResult& result) noexcept;
    // 경로 추종 구독을 푼다(UE ResetObservers).
    void ResetObservers() noexcept;
    // 진행 중 이동이 있으면 OwnerFinished로 끝낸다.
    void AbortActiveMove() noexcept;

    AiMoveRequest moveRequest_;
    NavQueryFilter filter_;
    bool hasFilter_ = false;
    AiRequestId moveRequestId_;
    PathFollowingResultCode moveResult_ = PathFollowingResultCode::Invalid;
    ObjectHandle subscribedPathFollowing_;
    DelegateHandle finishSubscription_;
    bool continuousTracking_ = false;
    bool moveOnNextTick_ = false;
};

} // namespace rocks

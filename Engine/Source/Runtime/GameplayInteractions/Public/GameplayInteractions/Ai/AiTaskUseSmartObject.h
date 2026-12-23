#pragma once

#include <Ai/Tasks/AiTask.h>
#include <Core/Delegate.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <GameplayInteractions/Ai/UseSmartObjectSetup.h>
#include <GameplayInteractions/InteractionAbortReason.h>
#include <GameplayInteractions/InteractionRunner.h>
#include <Object/ObjectHandle.h>
#include <SmartObjects/SmartObjectEntranceHandle.h>
#include <StateTree/StateTreeTypes.h>

namespace rocks {

class AiTaskMoveTo;
class SmartObjectSubsystem;
class World;

// 예약한 자리로 걸어가서 자리의 StateTree를 돌리는 AI task다(UE UAITask_UseGameplayInteraction —
// Docs/Design/SmartObject 6.3절). 자리의 정의에 StateTreeInteractionBehavior가 있어야 한다.
//
// 사용 예:
//   UseSmartObjectSetup setup;
//   setup.claim = claim;
//   auto task = AiTaskUseSmartObject::UseSmartObject(world, controller, setup);
//   if (task) {
//       (void)task.Value()->succeeded.TryAddLambda([]() noexcept { ... });
//       task.Value()->ReadyForActivation();
//   }
//
// 예약은 task가 맡는다. 어떻게 끝나든, 활성화하지 않고 버려도 푼다. 끝 알림을 보낼 때 자리는 이미
// 비었다. 알림의 순서는 moveToFailed(걷지 못했을 때), succeeded나 failed, finished다.
//
// 자리의 StateTree가 부르는 콜백 안에서 끝내면(EndTask·RequestAbort·객체 파괴) 그 갱신이 끝날 때
// 끝난다.
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_GAMEPLAYINTERACTIONS_API AiTaskUseSmartObject final : public AiTask {
public:
    // controller의 task를 AiTaskPriority::High로 만든다. 실행은 부른 쪽이 ReadyForActivation한다.
    // 오류(setup.claim은 이미 풀렸다): InvalidArgument(controller가 AiController가 아니다),
    // NotReady(controller에 GameplayTasksComponent가 없거나 World에 SmartObjectSubsystem이 없다),
    // StaleHandle(예약이 유효하지 않다), 만들기 오류.
    static Result<SharedPtr<AiTaskUseSmartObject>>
    UseSmartObject(World& world, ObjectHandle controller,
                   const UseSmartObjectSetup& setup) noexcept;

    explicit AiTaskUseSmartObject(Allocator& allocator) noexcept;
    ~AiTaskUseSmartObject() noexcept override;

    // 다른 길(NewAiTask·NewBtAiTask)로 만든 task의 설정이다. ReadyForActivation 전에 한 번 부른다.
    // 성공하면 예약을 맡는다. 오류(예약은 부른 쪽의 것이다): NotReady·StaleHandle은 위와 같고,
    // InvalidArgument는 이미 설정했거나 활성화했다.
    Result<void> SetUp(const UseSmartObjectSetup& setup) noexcept;

    // 쓰기를 그만둔다(까닭은 External). 이미 끝났거나 끝내는 중이면 아무 일도 없다.
    void RequestAbort() noexcept;

    // tree가 Succeeded로 끝났고 중단이 없었다. 끝나기 전에는 거짓이다.
    bool WasSuccessful() const noexcept {
        return successful_;
    }

    // 쓰기를 중단한 까닭이다. 스스로 끝났으면 None이다.
    InteractionAbortReason AbortReason() const noexcept {
        return abortReason_;
    }

    StringView DebugName() const noexcept override {
        return "AiTaskUseSmartObject";
    }

    // 자리까지 가지 못했다. 중단했을 때는 보내지 않는다.
    MulticastDelegate<void()> moveToFailed;
    MulticastDelegate<void()> succeeded;
    // 가지 못했거나, 자리를 쓰지 못했거나, tree가 실패했거나, 중단했다.
    MulticastDelegate<void()> failed;
    // 어떻게든 끝났다.
    MulticastDelegate<void()> finished;

protected:
    void Activate() noexcept override;
    void TickTask(float deltaSeconds) noexcept override;
    // 끝내는 순서가 있으므로 기반을 나중에 부른다(6.3절).
    void OnDestroy(bool ownerFinished) noexcept override;
    void Pause() noexcept override;
    void Resume() noexcept override;

private:
    // 끝났거나 끝내는 중이다.
    bool IsEnding() const noexcept {
        return ending_ || IsFinished();
    }

    SmartObjectSubsystem* Objects() const noexcept;
    // 자리를 쓰는 Actor다. Pawn이 없으면 controller다.
    ObjectHandle User() const noexcept;
    // 걸어갈 위치를 정한다. 입구로 가면 entrance_도 둔다.
    Result<Vec3d> FindDestination() noexcept;
    void StartMove() noexcept;
    // 이동 task가 끝났으면 다음 단계로 간다.
    void ContinueAfterMove() noexcept;
    void StartInteraction() noexcept;
    // task가 스스로 끝났다. 시작하지 못했으면 status는 Failed다.
    void Conclude(StateTreeRunStatus status) noexcept;
    void Abort(InteractionAbortReason reason) noexcept;
    // 끝내는 순서다(6.3절).
    void Finish(bool ownerFinished) noexcept;
    void ReleaseClaim() noexcept;

    UseSmartObjectSetup setup_;
    SmartObjectEntranceHandle entrance_;
    // component가 연결을 끊은 뒤에도 자리를 비우려고 SetUp에서 기억한다.
    World* smartObjectWorld_ = nullptr;
    SharedPtr<AiTaskMoveTo> move_;
    InteractionRunner runner_;
    // tree의 콜백 안에서 끝내라고 한 동안 자신을 붙잡는다.
    SharedPtr<GameplayTask> pendingEnd_;
    StateTreeRunStatus runStatus_ = StateTreeRunStatus::Unset;
    InteractionAbortReason abortReason_ = InteractionAbortReason::None;
    // task가 스스로 끝났다(tree가 끝났거나, 가지 못했거나, 시작하지 못했다).
    bool concluded_ = false;
    bool moveFailed_ = false;
    bool ownsClaim_ = false;
    bool ending_ = false;
    bool successful_ = false;
};

} // namespace rocks

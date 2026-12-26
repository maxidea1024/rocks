#pragma once

#include <Base/Types.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <GameplayInteractions/InteractionAbortContext.h>
#include <GameplayInteractions/InteractionAbortReason.h>
#include <GameplayInteractions/InteractionSetup.h>
#include <GameplayStateTree/StateTreeWorldAccess.h>
#include <Object/InstancedStruct.h>
#include <Object/ObjectHandle.h>
#include <Object/TypeLease.h>
#include <StateTree/Execution/StateTreeTickScheduler.h>
#include <StateTree/StateTreeInstanceData.h>
#include <StateTree/StateTreeTypes.h>
#include <Tags/Tag.h>

namespace rocks {

class StateTreeActorContext;
class StateTreeExecutionContext;
class World;

// 점유한 자리의 StateTree를 돌리는 곳이다(UE FGameplayInteractionContext — Docs/Design/SmartObject
// 6.2절). 예약하고 이동하고 자리를 비우는 일은 쓰는 쪽이 한다. AI는 이것을 바로 쓰지 않고
// AiTaskUseSmartObject를 쓴다. 플레이어처럼 이동을 직접 하는 쪽이 쓴다.
//
// 사용 예:
//   InteractionSetup setup;
//   setup.user = pawn;
//   setup.claim = claim;
//   setup.occupancy =
//       Move(objects.OccupySlot(claim, TypeIdOf<StateTreeInteractionBehavior>()).Value());
//   auto status = runner.Activate(world, setup, {});
//   ...
//   status = runner.Tick(deltaSeconds);              // 매 Tick. Running이 아니면 끝났다
//   ...
//   if (runner.Deactivate(InteractionAbortReason::External)) {
//       (void)objects.ReleaseSlot(claim);            // 나가는 노드가 자리를 쓴 뒤에 비운다
//   }
//
// 사용자 Actor가 없어지기 전에(예: 그 Actor의 OnEndPlay) Deactivate한다. 이미 없으면 나가는 노드를
// 부르지 못해서, 나갈 때 되돌리는 태그와 꺼 둔 자리가 그대로 남는다.
//
// 수명: World보다 먼저 없앤다. 도는 중에 없애면 나가는 노드를 부르지 못하므로 먼저 Deactivate한다.
// tree의 노드가 부르는 콜백 안에서 없애면 안 된다(StoppedDelegate 안은 된다).
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_GAMEPLAYINTERACTIONS_API InteractionRunner final : private StateTreeTickScheduler {
public:
    // Deactivate가 미룬 멈춤이 Activate와 Tick 밖에서 끝났다. Activate마다 많아야 한 번 부른다.
    using StoppedDelegate = Delegate<void()>;

    explicit InteractionRunner(Allocator& allocator) noexcept;
    ~InteractionRunner() noexcept override;

    InteractionRunner(const InteractionRunner&) = delete;
    InteractionRunner& operator=(const InteractionRunner&) = delete;

    // tree를 시작한다. Running이 아니면 그 안에서 끝났고, Deactivate를 부를 필요가 없다. 자리에
    // InteractionSlotUser를 둔다. 오류(시작하지 않았다): Busy(이미 돈다), StaleHandle(예약이
    // 유효하지 않다), InvalidArgument(행동이나 사용자가 없거나, 객체에 주인 Actor가 없거나,
    // Actor의 클래스가 스키마와 맞지 않다), NotReady(World에 SmartObjectSubsystem이 없다), 할당
    // 실패.
    Result<StateTreeRunStatus> Activate(World& world, const InteractionSetup& setup,
                                        StoppedDelegate stopped) noexcept;

    // tree를 한 번 갱신한다. Running이 아니면 끝났다. 필요한 data를 잃은 tree는 Warning을 남기고
    // 멈춘 뒤 Failed다. 객체의 주인을 잃었으면 AbortReason이 SlotInvalidated, 사용자를 잃었으면
    // External이고, 그 밖의 data면 None이다. 오류: Busy(노드의 콜백 안에서 불렀다),
    // NotReady(돌고 있지 않다).
    Result<StateTreeRunStatus> Tick(float deltaSeconds) noexcept;

    // tree를 멈춘다. reason은 나가는 노드가 AbortContext로 읽는다(처음 준 것이 남는다). 참이면
    // 멈췄거나 이미 멈춰 있다. 노드의 콜백 안이면 거짓이고, 그 갱신이 끝날 때 멈춘다. 그때 돌던
    // Activate나 Tick이 Stopped를 돌려주고, 갱신 밖의 콜백이었으면 StoppedDelegate를 부른다.
    bool Deactivate(InteractionAbortReason reason) noexcept;

    // tree에 event를 보낸다. 노드의 콜백 안에서도 된다. 돌고 있지 않거나 event가 가득 찼으면
    // 거짓이다.
    bool SendEvent(const tags::Tag& tag, InstancedStruct<> payload = {}, Name origin = {}) noexcept;

    // Activate가 성공하고 아직 끝나지 않았다.
    bool IsActive() const noexcept {
        return active_;
    }

    // tree의 노드가 일하는 중이다.
    bool IsUpdating() const noexcept {
        return data_.ExecutionState().phase != StateTreeUpdatePhase::Unset;
    }

    // 멈춘 까닭이다. 다음 Activate가 None으로 되돌린다.
    InteractionAbortReason AbortReason() const noexcept {
        return abort_.reason;
    }

private:
    // 매 Tick 돌므로 깨울 일이 없다.
    void ScheduleNextTick(StateTreeTickReason) noexcept override {
    }

    void OnExternalRunFinished() noexcept override;

    bool IsRunning() const noexcept {
        return data_.ExecutionState().treeRunStatus == StateTreeRunStatus::Running;
    }

    // 실행 data와 문맥 data의 형식을 준비한다.
    Result<void> Prepare(World& world, const InteractionSetup& setup) noexcept;
    // 문맥 data를 채운다. 필수인 것이 모두 맞으면 참이다.
    bool Apply(StateTreeActorContext& actor, StateTreeExecutionContext& context,
               bool logErrors) noexcept;
    // 문맥을 채우고 run(context) -> StateTreeRunStatus를 부른다. 문맥이 맞지 않으면 부르지 않고
    // Unset이다.
    template <class Run>
    StateTreeRunStatus Update(bool logErrors, Run&& run) noexcept;
    // 갱신이 끝났다. 끝난 tree면 정리하고 그 결과를 준다.
    StateTreeRunStatus Finish(StateTreeRunStatus status) noexcept;
    // tree가 data를 잃었을 때, 없어진 Actor로 중단 까닭을 정한다. 이미 정했으면 그대로 둔다.
    void SetReasonOfLostActor() noexcept;
    // 상태를 나간다.
    void StopNow() noexcept;
    // 자리에 사용자를 적는다. 빈 handle이면 지운다. 예약이 이미 풀렸으면 아무 일도 없다.
    Result<void> WriteSlotUser(ObjectHandle user) noexcept;
    // 도는 실행을 콜백 없이 버린다.
    void Discard() noexcept;

    Allocator& allocator_;
    World* world_ = nullptr;
    InteractionSetup setup_;
    // 객체의 주인 Actor다. 객체가 없어지는 중에도 나가는 노드가 본다.
    ObjectHandle objectActor_;
    InteractionAbortContext abort_;
    TypeLease claimType_;
    TypeLease entranceType_;
    TypeLease abortType_;
    // data_의 약한 문맥이 빌려 쓰므로 data_보다 오래 산다.
    UniquePtr<StateTreeWorldAccess> access_;
    StateTreeInstanceData data_;
    // Activate·Tick·멈춤이 쓰고 있는 문맥이다.
    StateTreeExecutionContext* updating_ = nullptr;
    StoppedDelegate stopped_;
    // data_에 건 관찰자의 번호다(StateTreeDebugSubsystem::Attach).
    uint64 debugListeners_ = 0;
    bool active_ = false;
    bool stopRequested_ = false;
};

} // namespace rocks

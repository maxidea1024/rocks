#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <GameplayStateTree/StateTreeWorldAccess.h>
#include <GameplayTasks/IGameplayTaskOwner.h>
#include <Gameplay/Ai/BrainComponent.h>
#include <Meta/Annotations.h>
#include <Object/Event.h>
#include <Object/InstancedStruct.h>
#include <Object/ObjectHandle.h>
#include <Meta/TypeSchema.h>
#include <StateTree/Execution/StateTreeScheduledTick.h>
#include <StateTree/Execution/StateTreeTickScheduler.h>
#include <StateTree/StateTreeInstanceData.h>
#include <StateTree/StateTreeTemplate.h>
#include <StateTree/StateTreeTypes.h>
#include <Tags/Tag.h>

namespace rocks {

class StateTreeExecutionContext;

// Actor에서 StateTree를 돌린다(UE UStateTreeComponent — Docs/Design/StateTree 12.6절). 스키마가
// StateTreeComponentSchema나 그 파생인 tree를 받는다. 할 일이 없으면 Tick을 끄고, event나 전환
// 요청이 오면 다시 켠다.
//
// 사용 예:
//   auto brain = world.AddComponent<StateTreeComponent>(door);
//   auto set = world.With<StateTreeComponent>(brain.Value(), [&](StateTreeComponent& tree) noexcept
//   {
//       return tree.SetStateTree(doorTemplate);   // 시작할 때 스스로 돈다(startLogicAutomatically)
//   });
//   // 문을 두드렸다
//   static_cast<void>(tree.SendStateTreeEvent(knockTag));
//
// 노드 콜백 안에서 StopLogic·PauseLogic·SendStateTreeEvent는 부를 수 있고, StartLogic과
// SetStateTree는 거부한다. runStatusChanged를 받는 쪽은 모두 부를 수 있다.
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_GAMEPLAYSTATETREE_API StateTreeComponent : public BrainComponent,
                                                       public IGameplayTaskOwner {
    ROCKS_GENERATED_BODY()

public:
    explicit StateTreeComponent(Allocator& allocator) noexcept;
    ~StateTreeComponent() noexcept override;

    // 돌릴 tree와, 그것이 부를 에셋의 template들을 둔다(UE SetStateTree). 빈 templ은 비운다.
    // 시작은 StartLogic이 한다. 오류(로그 뒤 앞의 tree 그대로): 도는 중이면 Busy(Warning), 스키마가
    // 맞지 않으면 InvalidArgument(Error), 할당 실패 OutOfMemory.
    Result<void> SetStateTree(SharedPtr<const StateTreeTemplate> templ,
                              Span<const SharedPtr<const StateTreeTemplate>> linked = {}) noexcept;

    const SharedPtr<const StateTreeTemplate>& Tree() const noexcept {
        return tree_;
    }

    // --- BrainComponent ---

    // 처음부터 시작한다. 도는 중이면 먼저 나간다. tree가 없으면 아무 일도 없다. 노드 콜백 안이면
    // Error 뒤 무시한다. 문맥 data를 채우지 못하면 Warning 뒤 시작하지 않는다.
    void StartLogic() noexcept override;
    void RestartLogic() noexcept override;
    // 멈춘다. 노드 콜백 안이면 그 갱신의 끝에 멈춘다.
    void StopLogic(StringView reason) noexcept override;
    void Cleanup() noexcept override;
    // 멈춘 동안 온 event와 전환 요청은 남아 있다가 ResumeLogic 뒤 처리된다.
    void PauseLogic(StringView reason) noexcept override;
    AiLogicResuming ResumeLogic(StringView reason) noexcept override;

    // 시작했고 아직 끝나거나 멈추지 않았는지다(일시정지 중에도 참이다).
    bool IsRunning() const noexcept override {
        return running_;
    }

    bool IsPaused() const noexcept override {
        return paused_;
    }

    // 메시지가 오면 다음 frame에 처리하게 깨운다. 도는 중이 아니면 듣는 노드가 없으므로 버린다.
    void HandleMessage(const AiMessage& message) noexcept override;

    // 편집기가 이 컴포넌트에 고르게 할 tree의 스키마 기반이다(UE GetSchema). 실행은
    // StateTreeComponentSchema의 파생이면 모두 받는다.
    virtual TypeId SchemaType() const noexcept;

    // --- event와 상태 ---

    // 도는 tree에 event를 보낸다(UE SendStateTreeEvent). 거짓: 도는 중이 아님(Warning),
    // StateTreeExecutionContext::SendEvent가 거부함.
    bool SendStateTreeEvent(tags::Tag tag, InstancedStruct<> payload = {},
                            Name origin = {}) noexcept;

    // tree의 실행 상태다(UE GetStateTreeRunStatus). 시작 전과 StopLogic 뒤는 Unset이고, 스스로
    // 끝난 tree는 그 결과가 남는다.
    StateTreeRunStatus RunStatus() const noexcept {
        return data_.ExecutionState().treeRunStatus;
    }

    // 실행 data다. 활성 상태와 노드의 instance를 읽는다(진단·시험).
    const StateTreeInstanceData& InstanceData() const noexcept {
        return data_;
    }

    bool StartsLogicAutomatically() const noexcept {
        return startLogicAutomatically_;
    }

    // 시작 뒤에 바꾸면 쓰이지 않는다.
    void SetStartLogicAutomatically(bool automatic) noexcept {
        startLogicAutomatically_ = automatic;
    }

    // 실행 상태가 바뀌었다(UE OnStateTreeRunStatusChanged). 갱신이 모두 끝난 뒤 알린다. 받는 쪽이
    // 그 안에서 다시 시작하면 나중에 등록한 쪽은 새 알림을 먼저 받는다. 지금 상태는 RunStatus()다.
    ROCKS_PROPERTY(Category = "AI", Params = "status")
    Event<StateTreeRunStatus> runStatusChanged;

    // --- IGameplayTaskOwner(UE와 같다): AI task면 그 AI Controller, 아니면 task의 component가
    // 답한다. null task는 이 판단의 AI Controller다 ---

    ObjectHandle GameplayTasksComponentFor(const GameplayTask& task) const noexcept override;
    ObjectHandle GameplayTaskOwnerActor(const GameplayTask* task) const noexcept override;
    ObjectHandle GameplayTaskAvatarActor(const GameplayTask* task) const noexcept override;
    uint8 GameplayTaskDefaultPriority() const noexcept override;
    void OnGameplayTaskInitialized(GameplayTask& task) noexcept override;

protected:
    Result<void> OnRegister() noexcept override;
    void OnEnable() noexcept override;
    void OnDisable() noexcept override;
    void OnTickEnabledChanged(bool enabled) noexcept override;
    void OnStart() noexcept override;
    void OnTick(const TickContext& context) noexcept override;
    void OnDestroy(EndPlayReason reason) noexcept override;
    void OnUnregister() noexcept override;

private:
    // 할 일이 생긴 tree가 부르면 다음 frame에 돌게 Tick만 켠다(UE
    // FStateTreeComponentExecutionExtension).
    class TickWaker final : public StateTreeTickScheduler {
    public:
        explicit TickWaker(StateTreeComponent& owner) noexcept : owner_(owner) {
        }

        void ScheduleNextTick(StateTreeTickReason reason) noexcept override {
            owner_.ApplySchedule(StateTreeScheduledTick::NextFrame(reason));
        }

    private:
        StateTreeComponent& owner_;
    };

    // Tick이 할 일이 있는지다.
    bool NeedsTick() const noexcept {
        return stopPending_ || (running_ && !paused_);
    }

    // 노드 콜백 안이거나 약한 실행 문맥이 일하는 중인지다.
    bool IsUpdating() const noexcept {
        return data_.ExecutionState().phase != StateTreeUpdatePhase::Unset;
    }

    bool IsSchemaCompatible(const StateTreeTemplate& templ) const noexcept;
    // 실행 data를 tree_로 준비한다(이미 그 tree면 그대로). 실패는 Error 뒤 거짓이다.
    bool PrepareData() noexcept;
    void StartTree() noexcept;
    // Start나 Tick이 result로 끝났다. 그 안에서 부른 StopLogic을 처리하고 다음 Tick을 잡는다. 알릴
    // 상태를 준다.
    StateTreeRunStatus FinishUpdate(StateTreeExecutionContext& context,
                                    StateTreeRunStatus result) noexcept;
    // 갱신 밖에서 바로 멈춘다.
    void StopNow() noexcept;
    // 멈췄는데 나가지 못한 실행을 콜백 없이 버린다. 실행 문맥이 사라진 뒤에 부른다.
    void DiscardUnexitedRun() noexcept;
    // previous와 다르면 알린다. 받는 쪽이 다시 시작하거나 tree를 바꿀 수 있어 마지막에 부른다.
    void NotifyStatus(StateTreeRunStatus previous, StateTreeRunStatus current) noexcept;
    uint64 NextRandomSeed() noexcept;

    // 다음 Tick을 next대로 잡는다. 돌지 않거나 일시정지면 끈다.
    void ApplySchedule(const StateTreeScheduledTick& next) noexcept;
    void DisableTick() noexcept;
    // 갱신할 수 없어 Tick을 끈다. 미룬 멈춤이 있으면 그대로 둔다.
    void SuspendTick() noexcept;
    // Tick이 꺼진 동안은 시간을 세지 않는다. 끄기 전에 흐른 시간은 다시 켤 때 잇는다.
    void StopClock() noexcept;
    void StartClock() noexcept;
    double GameTimeSeconds() const noexcept;

    // StartLogic을 부르지 않아도 시작할 때 돈다(UE bStartLogicAutomatically).
    ROCKS_PROPERTY(ReadOnly, Name = "startLogicAutomatically", Edit, Category = "AI",
                   Help = "Start the state tree when the component starts.")
    bool startLogicAutomatically_ = true;

    ROCKS_NATIVE() SharedPtr<const StateTreeTemplate> tree_;
    ROCKS_NATIVE() Array<SharedPtr<const StateTreeTemplate>> linkedTrees_;
    // data_의 약한 문맥이 빌려 쓰므로 data_보다 오래 산다.
    ROCKS_NATIVE() UniquePtr<StateTreeWorldAccess> access_;
    ROCKS_NATIVE() TickWaker waker_;
    ROCKS_NATIVE() StateTreeInstanceData data_;
    ROCKS_NATIVE() bool running_ = false;
    ROCKS_NATIVE() bool paused_ = false;
    // 갱신 끝으로 미룬 StopLogic이 있다. 일시정지 중이어도 Tick이 처리한다.
    ROCKS_NATIVE() bool stopPending_ = false;
    ROCKS_NATIVE() double tickInterval_ = 0.0;
    // 마지막 갱신의 게임 시각이다. Tick이 꺼졌던 시간만큼 뒤로 옮긴다.
    ROCKS_NATIVE() double lastUpdateSeconds_ = 0.0;
    // Tick을 끌 때까지 흐른, 아직 tree에 주지 않은 시간이다.
    ROCKS_NATIVE() double carriedSeconds_ = 0.0;
    ROCKS_NATIVE() bool clockStopped_ = true;
    // 월드에서 빠지는 중이다. 다시 시작하지 않는다.
    ROCKS_NATIVE() bool ending_ = false;
    // 마지막 갱신이 움직이던 Actor다. Pawn을 놓은 뒤에도 그것으로 나간다.
    ROCKS_NATIVE() ObjectHandle controlledActor_;
    ROCKS_NATIVE() uint64 startCount_ = 0;
};

} // namespace rocks

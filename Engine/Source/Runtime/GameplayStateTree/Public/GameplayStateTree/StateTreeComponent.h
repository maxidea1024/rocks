#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <GameplayStateTree/StateTreeSoftReference.h>
#include <GameplayStateTree/StateTreeSoftReferenceOverride.h>
#include <GameplayStateTree/StateTreeWorldAccess.h>
#include <GameplayTasks/IGameplayTaskOwner.h>
#include <Gameplay/Ai/BrainComponent.h>
#include <Meta/Annotations.h>
#include <Object/Event.h>
#include <Object/InstancedStruct.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <Object/PropertyBag.h>
#include <Meta/TypeSchema.h>
#include <StateTree/Execution/StateTreeScheduledTick.h>
#include <StateTree/Execution/StateTreeTickScheduler.h>
#include <StateTree/StateTreeInstanceData.h>
#include <StateTree/StateTreeTemplate.h>
#include <StateTree/StateTreeTypes.h>
#include <Tags/Tag.h>

namespace rocks {

class StateTreeExecutionContext;
struct ComponentAssetReady;

// Actor에서 StateTree를 돌린다(UE UStateTreeComponent — Docs/Design/StateTree 12.6절). 스키마가
// StateTreeComponentSchema나 그 파생인 tree를 받는다. 할 일이 없으면 Tick을 끄고, event나 전환
// 요청이 오면 다시 켠다.
//
// 레벨에 놓은 것은 stateTree에 적은 에셋을 등록할 때 로드하고, 그동안 주인 Actor의 시작을 미룬다.
//
// 사용 예:
//   StateTreeSoftReference guard(allocator);
//   static_cast<void>(guard.asset.TryAssign(guardTreeId, {}));
//   auto brain = world.AddComponent<StateTreeComponent>(door);
//   auto set = world.With<StateTreeComponent>(
//       brain.Value(), [&](StateTreeComponent& tree) noexcept {
//           return tree.SetStateTreeReference(guard);   // 시작할 때 스스로 돈다
//       });
//   // 문을 두드렸다
//   static_cast<void>(tree.SendStateTreeEvent(knockTag));
//
// 노드 콜백 안에서 StopLogic·PauseLogic·SendStateTreeEvent와 LinkedStateTreeOverride들은 부를 수
// 있고, StartLogic·SetStateTree·SetStateTreeReference는 거부한다. runStatusChanged를 받는 쪽은 모두
// 부를 수 있다.
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_GAMEPLAYSTATETREE_API StateTreeComponent : public BrainComponent,
                                                       public IGameplayTaskOwner {
    ROCKS_GENERATED_BODY()

public:
    explicit StateTreeComponent(Allocator& allocator) noexcept;
    ~StateTreeComponent() noexcept override;

    // --- 에셋(12.7절) ---

    // 돌릴 에셋과 바꿀 매개변수다(UE StateTreeRef). 코드가 template을 직접 두었으면 비어 있다.
    const StateTreeSoftReference& Reference() const noexcept {
        return stateTree_;
    }

    // 돌릴 에셋을 reference의 사본으로 바꾼다(UE SetStateTreeReference). 등록되어 있으면 바로,
    // 아니면 등록할 때 로드한다. 로드가 끝나기 전에 부른 StartLogic은 끝난 뒤 시작한다. 오류(앞의
    // 것 그대로): 도는 중이면 Busy(Warning), 할당 실패 OutOfMemory. 로드 실패는 Warning이고 tree
    // 없음과 같다.
    Result<void> SetStateTreeReference(const StateTreeSoftReference& reference) noexcept;

    // LinkedAsset 상태의 에셋을 상태 태그로 바꾸는 표다(UE LinkedStateTreeOverrides).
    Span<const StateTreeSoftReferenceOverride> LinkedStateTreeOverrides() const noexcept {
        return linkedStateTreeOverrides_.View();
    }

    // 표 전체를 overrides의 사본으로 바꾼다. 도는 중에도 된다: 새 에셋을 모두 로드하면, 그 뒤에
    // 들어가는 상태부터 새 표를 쓴다. 로드하지 못한 항목의 상태는 선택되지 않는다. 오류(표는
    // 그대로): 항목이 ComponentStateTreeOverrideSlotCount를 넘으면 CapacityExceeded, 할당 실패
    // OutOfMemory.
    Result<void>
    SetLinkedStateTreeOverrides(Span<const StateTreeSoftReferenceOverride> overrides) noexcept;
    // stateTag의 항목을 바꾸거나 끝에 더한다. 오류는 위와 같다.
    Result<void> AddLinkedStateTreeOverride(tags::Tag stateTag,
                                            const StateTreeSoftReference& reference) noexcept;
    // stateTag의 항목을 뺀다. 있었으면 참이다. 오류: 할당 실패.
    Result<bool> RemoveLinkedStateTreeOverride(tags::Tag stateTag) noexcept;

    // 에셋 로드를 기다리는지다.
    bool IsLoadPending() const noexcept;

    bool IsReadyToStart() const noexcept override {
        return !IsLoadPending();
    }

    // --- template ---

    // 돌릴 tree와, 그것이 부를 에셋의 template들을 코드로 둔다(UE SetStateTree). 에셋 참조는
    // 비운다. 빈 templ은 비운다. 시작은 StartLogic이 한다. 오류(로그 뒤 앞의 tree 그대로): 도는
    // 중이면 Busy(Warning), 스키마가 맞지 않으면 InvalidArgument(Error), 할당 실패 OutOfMemory.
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

    // DescribeStateTree의 글이다. 멈춰 두었으면 앞에 "Paused", 에셋을 기다리면 "Loading"이 온다.
    Result<void> DescribeLogic(String& out) const noexcept override;

    // 노드 콜백 안이거나 약한 실행 문맥이 일하는 중인지다. 그동안은 tree를 바꾸거나 시작할 수 없다.
    bool IsUpdating() const noexcept {
        return data_.ExecutionState().phase != StateTreeUpdatePhase::Unset;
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
        ChangeField(&StateTreeComponent::AssignStartLogicAutomatically, automatic);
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
    // 편집하거나 undo한 에셋과 표를 다시 로드한다.
    void ApplyEditEffects(uint16 effects) noexcept override;

#if ROCKS_WITH_EDITOR_DATA
    // 도는 동안에는 stateTree를 바꿀 수 없다(SetStateTreeReference와 같다).
    bool CanEditField(const EditQuery& query) const noexcept override;
    Result<void> SettleEditedField(Guid field) noexcept override;
#endif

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

    // 도는 중이 아닌지다. 도는 중이면 Warning을 남긴다.
    bool CanChangeTree() const noexcept;
    // 컴포넌트가 돌릴 수 있는 스키마인지다. 아니면 Error를 남긴다.
    bool CheckSchema(const StateTreeTemplate& templ) const noexcept;
    // 실행 data를 tree_로 준비한다(이미 그 tree면 그대로). 실패는 Error 뒤 거짓이다.
    bool PrepareData() noexcept;
    void StartTree() noexcept;
    // 로드를 기다리던 시작을 한다.
    void StartIfWaiting() noexcept;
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

    // --- 에셋(StateTreeComponentAssets.cpp) ---

    Result<void> ReplaceOverrides(const Array<StateTreeSoftReferenceOverride>& overrides) noexcept;
    // 등록하면 로드할 에셋이 있는지다.
    bool WillLoad() const noexcept;
    bool IsSlotPending(uint32 slot) const noexcept;
    bool AreOverridesPending() const noexcept;
    void RequestAsset(uint32 slot, const SoftObjectRef<StateTree>& asset) noexcept;
    void RequestOverrides() noexcept;
    void ReleaseSlot(uint32 slot) noexcept;
    void ReleaseOverrides() noexcept;
    // 로드 통지 함수다(EngineRuntime 33.4절). 실패도 준비로 친다.
    static void OnAssetReady(const ComponentAssetReady& ready) noexcept;
    // 로드한 에셋과 그것이 부르는 에셋들의 template을 넣는다. 로드하지 못했으면 templates가 비었다.
    void ApplyLoaded(uint32 slot, const AssetId& asset,
                     Span<const SharedPtr<const StateTreeTemplate>> templates) noexcept;
    void ApplyLoadedTree(const AssetId& asset,
                         Span<const SharedPtr<const StateTreeTemplate>> templates) noexcept;
    // 실패하면 그 번호의 template이 그대로다. 오류는 KeepTemplates와 같다.
    Result<void>
    ApplyLoadedOverride(usize index, const AssetId& asset,
                        Span<const SharedPtr<const StateTreeTemplate>> templates) noexcept;
    // 다시 저장된 에셋의 template을 넣는다. 도는 tree는 그대로 두고 다음 시작이 새 판을 쓴다.
    // 태그로 바꾼 에셋은 다음에 고를 때 쓴다. 실패하면 가진 것이 그대로다.
    // 오류: 가진 판과 달리 부르는 에셋을 만들지 못한 판이면 DependencyFailed, KeepTemplates의 오류.
    Result<void> ApplyRefreshed(uint32 slot, const AssetId& asset,
                                Span<const SharedPtr<const StateTreeTemplate>> templates) noexcept;
    // 스키마를 보고 templates의 first번부터를 list에 둔다. 실패는 Error를 남기고 list가 그대로다.
    // 오류: 컴포넌트 스키마가 아니면 InvalidArgument, 할당 실패.
    Result<void> KeepTemplates(Span<const SharedPtr<const StateTreeTemplate>> templates,
                               usize first,
                               Array<SharedPtr<const StateTreeTemplate>>& list) const noexcept;
    // 표의 에셋을 모두 로드했으면 준비된 실행 data의 표를 바꾼다.
    void ApplyLoadedOverrides() noexcept;
    // 실행 data에 표와, linkedTrees_를 더한 그 template들을 넣는다. 실패는 Error 뒤 거짓이고, 다음
    // 시작이 다시 넣는다.
    bool ApplyOverrides() noexcept;
    Result<void> FillOverrides() noexcept;
    // 에셋의 기본값에 stateTree_가 바꾼 값을 얹어 parameters_에 둔다.
    Result<void> MakeParameters() noexcept;
    void ClearTree() noexcept;
    void ClearNextTree() noexcept;
    // 멈춘 동안 새 판의 tree로 바꾼다. 새 판이 없으면 무동작이다.
    void UseNextTree() noexcept;
    // stateTree의 Apply와 linkedStateTreeOverrides의 Apply다. 로드는 다른 객체를 부르므로 미룬다.
    void OnTreeFieldAssigned() noexcept;
    void OnOverridesFieldAssigned() noexcept;
    // stateTree_에 쓰고 알린다. 알림을 들은 쪽이 부른 시작은 바꾸기가 끝날 때까지 기다린다. 오류면
    // 값이 그대로다. 쓴 뒤의 통지 실패는 Warning이다.
    Result<void> WriteStateTree(const StateTreeSoftReference& reference) noexcept;
    // 가진 tree를 버리고 stateTree_를 로드한다. 등록 전이면 등록할 때 로드한다.
    void ReloadTree() noexcept;
    // 편집으로 바뀐 stateTree를 다시 로드한다. 도는 중이면 그대로 두고 다음 시작이 한다.
    void ReloadEditedTree() noexcept;
    // 바뀐 표를 다시 로드한다. 끝날 때까지 실행 data는 앞의 표를 쓴다.
    void ReloadEditedOverrides() noexcept;

    // 다음 Tick을 next대로 잡는다. 돌지 않거나 일시정지면 끈다.
    void ApplySchedule(const StateTreeScheduledTick& next) noexcept;
    void DisableTick() noexcept;
    // 갱신할 수 없어 Tick을 끈다. 미룬 멈춤이 있으면 그대로 둔다.
    void SuspendTick() noexcept;
    // Tick이 꺼진 동안은 시간을 세지 않는다. 끄기 전에 흐른 시간은 다시 켤 때 잇는다.
    void StopClock() noexcept;
    void StartClock() noexcept;
    double GameTimeSeconds() const noexcept;

    // 돌릴 에셋과 매개변수다(UE StateTreeRef).
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnTreeFieldAssigned", Name = "stateTree", Edit,
                   Category = "AI", Help = "State tree to run on this component.")
    StateTreeSoftReference stateTree_;
    ROCKS_SETTER(AssignStateTree, stateTree_)
    // 태그가 맞는 LinkedAsset 상태는 자기 에셋 대신 이 표의 것을 부른다.
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnOverridesFieldAssigned",
                   Name = "linkedStateTreeOverrides", Edit, Category = "AI",
                   Help = "Replaces the state trees of linked states that have a matching tag.")
    Array<StateTreeSoftReferenceOverride> linkedStateTreeOverrides_;
    ROCKS_SETTER(AssignLinkedStateTreeOverrides, linkedStateTreeOverrides_)
    // StartLogic을 부르지 않아도 시작할 때 돈다(UE bStartLogicAutomatically).
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "startLogicAutomatically", Edit, Category = "AI",
                   Help = "Start the state tree when the component starts.")
    bool startLogicAutomatically_ = true;
    ROCKS_SETTER(AssignStartLogicAutomatically, startLogicAutomatically_)

    ROCKS_NATIVE() SharedPtr<const StateTreeTemplate> tree_;
    // tree_가 stateTree_에서 왔다. 거짓이면 코드가 두었다.
    ROCKS_NATIVE() bool treeFromAsset_ = false;
    // 필드가 바뀌었고 아직 다시 로드하지 않았다.
    ROCKS_NATIVE() bool treeEdited_ = false;
    // 도는 중이라 다시 로드하지 못했다고 이미 알렸다.
    ROCKS_NATIVE() bool treeReloadWaits_ = false;
    // stateTree_를 쓰고 알리는 중이다. 다시 바꾸기는 거부하고 시작은 미룬다.
    ROCKS_NATIVE() bool writingTree_ = false;
    ROCKS_NATIVE() bool overridesEdited_ = false;
    ROCKS_NATIVE() Array<SharedPtr<const StateTreeTemplate>> linkedTrees_;
    // stateTree_의 에셋이 다시 저장돼 다음 시작이 쓸 tree와, 그것이 부르는 에셋들이다. 없으면
    // 비었다.
    ROCKS_NATIVE() SharedPtr<const StateTreeTemplate> nextTree_;
    ROCKS_NATIVE() Array<SharedPtr<const StateTreeTemplate>> nextLinkedTrees_;
    // linkedStateTreeOverrides_의 같은 번호가 로드한 template들이다. 로드 전이거나 못 했으면
    // 비었다.
    ROCKS_NATIVE() Array<Array<SharedPtr<const StateTreeTemplate>>> overrideTrees_;
    // 시작할 때 줄 전역 매개변수다. 비면 에셋의 기본값이다.
    ROCKS_NATIVE() PropertyBag parameters_;
    // 실행 data가 지금 표를 쓴다.
    ROCKS_NATIVE() bool overridesApplied_ = false;
    // 로드가 끝나면 시작한다.
    ROCKS_NATIVE() bool startWaitsForLoad_ = false;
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
    // data_에 건 관찰자의 번호다(StateTreeDebugSubsystem::Attach).
    ROCKS_NATIVE() uint64 debugListeners_ = 0;
};

} // namespace rocks

#pragma once

#include <Ai/BehaviorTree/BehaviorTree.h>
#include <Ai/BehaviorTree/BehaviorTreeTemplateSet.h>
#include <Ai/BehaviorTree/BehaviorTreeTypes.h>
#include <Ai/BehaviorTree/Runtime/BtInstance.h>
#include <Ai/BehaviorTree/Runtime/BtInstanceId.h>
#include <Ai/BehaviorTree/Runtime/BtNodeIndex.h>
#include <Ai/BehaviorTree/Runtime/BtNodeInstance.h>
#include <Ai/BehaviorTree/Runtime/BtSearchData.h>
#include <Base/TypeTraits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <GameplayTasks/GameplayTaskTypes.h>
#include <GameplayTasks/IGameplayTaskOwner.h>
#include <Gameplay/Ai/BrainComponent.h>
#include <Tags/Tag.h>
#include <Tags/TagId.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefArray.h>
#include <Object/SoftObjectRef.h>
#include <World/World.h>

namespace rocks {

struct AssetId;
struct ComponentAssetReady;
class BlackboardComponent;
class BtRuntimeAuxiliary;
class BtRuntimeComposite;
class BtRuntimeDecorator;
class BtRuntimeRunBehaviorDynamic;
class BtRuntimeNode;
class BtRuntimeTask;
struct BehaviorTreeNodeValue;

namespace detail {
class BehaviorTreeStepWriter;
} // namespace detail

// behavior tree 실행기다(UE UBehaviorTreeComponent — Docs/Design/AiRuntime 4장). template 묶음
// (BuildBehaviorTreeTemplates)의 0번 트리를 돌린다: 실행 요청을 모아 다음 Tick에 탐색하고(자식
// 고르기·decorator 조건·보조 노드 활성), task를 실행하고, latent task의 끝·중단을 받는다. node
// memory는 component가 instance마다 가진다.
//
// 사용 예:
//   auto templates = BuildBehaviorTreeTemplates(assets, access, treeAsset, allocator);
//   (void)world.With<BehaviorTreeComponent>(brain, [&](BehaviorTreeComponent& bt) noexcept {
//       return bt.StartTree(Move(templates.Value()));
//   });
//
// 실행 노드 콜백(ExecuteTask 등)은 이 component를 받아 OnTaskFinished·RegisterMessageObserver 등을
// 부른다. 콜백은 component를 Borrow한 범위(Tick·World::With) 안에서만 불린다.
//
// 스레드: World의 게임 스레드 전용이다.
//
// gameplay task owner다(Docs/Design/AiRuntime 8.10절, AID40 — UE는 BT 노드 객체가 owner).
// BtRuntimeTask::NewBtAiTask로 만든 AI task의 비활성 알림을 task id 표로 그 노드에 보낸다.
ROCKS_CLASS(DisplayName = "Behavior Tree", Category = "AI")
class ROCKS_AI_API BehaviorTreeComponent : public BrainComponent, public IGameplayTaskOwner {
    ROCKS_GENERATED_BODY()

public:
    // service 간격 편차 난수의 기본 seed다(4.8절 — SetRandomSeed로 바꾼다).
    static constexpr uint64 DefaultBehaviorTreeRandomSeed = 0xb7a1e5eedull;

    explicit BehaviorTreeComponent(Allocator& allocator) noexcept;
    ~BehaviorTreeComponent() noexcept override;

    // --- 시작·정지(4.4절) ---

    // templates의 0번 트리를 시작한다(UE StartTree). 같은 트리가 돌고 있으면 할 일이 없고, 다른
    // 트리면 멈추고 바꾼다. 오류(Error 로그): null 묶음·실행할 수 없는 template InvalidArgument,
    // blackboard가 맞지 않으면 InvalidArgument, 할당 실패 그 오류. 맵이 AI를 껐으면(WorldSettings
    // enableAiSystem) 오류가 아니라 Info를 남기고 NotReady다.
    Result<void> StartTree(SharedPtr<const BehaviorTreeTemplateSet> templates,
                           BtExecutionMode mode = BtExecutionMode::Looped) noexcept;

    // 멈춘다(UE StopTree). Safe는 latent 중단이 끝나기를 기다린다.
    void StopTree(BtStopMode mode = BtStopMode::Safe) noexcept;

    // 다시 시작한다(UE RestartTree).
    void RestartTree(BtRestartMode mode = BtRestartMode::ForceReevaluateRootNode) noexcept;

    // 멈춘다·다시 잇는다(UE PauseLogic·ResumeLogic — 6.4절). 멈춘 동안 실행 요청·Tick이 쉬고
    // blackboard 관찰자 통지가 쌓인다. ResumeLogic은 기반 결과(다시 시작했으면 RestartedInstead)를
    // 돌려준다.
    void PauseLogic(StringView reason) noexcept override;
    AiLogicResuming ResumeLogic(StringView reason) noexcept override;

    // --- 하위 트리(6.2절·6.3절) ---

    // instance stack 상한과 instance 기록 상한이다(AID30 — 넘으면 push가 Error 뒤 실패한다).
    static constexpr usize MaxInstanceStackSize = 64;
    static constexpr usize MaxKnownInstances = 1024;

    // templates의 index번 트리를 새 instance로 올리고 그 뿌리부터 실행을 요청한다(UE
    // PushInstance). deactivationNotify는 이 instance가 끝날 때 OnTaskFinished hook을 받을 task다
    // (하위 트리 task가 자신을 넘긴다). 실패(원인 로그 뒤 false): null 묶음·범위 밖 번호, 맞지 않는
    // blackboard, 실행할 수 없는 template, 부모 composite 거절(CanPushSubtree), 상한, 할당 실패.
    //   if (!owner.PushInstance(owner.InstanceTemplates(instance), subtree, this)) { return Failed;
    //   }
    bool PushInstance(SharedPtr<const BehaviorTreeTemplateSet> templates, BtTemplateIndex index,
                      const BtRuntimeTask* deactivationNotify = nullptr) noexcept;

    // instance가 쓰는 template 묶음이다(범위 밖이면 null 묶음). 하위 트리 task가 자기 묶음 안
    // 번호를 찾을 때 쓴다.
    const SharedPtr<const BehaviorTreeTemplateSet>&
    InstanceTemplates(int32 instanceIndex) const noexcept;

    // injectTag와 맞는(노드 태그가 그것이거나 하위) 동적 하위 트리 task의 트리를 subtree 묶음의
    // 0번으로 바꾼다(UE SetDynamicSubtree — 6.3절). startingNode가 있으면 그 composite 아래만,
    // 없으면 stack의 모든 instance를 본다. 바뀐 task가 실행 중이면 다시 실행한다. null subtree는
    // "트리 없음"이다. 바꾼 것이 있으면 true, 없으면 Info 로그 뒤 false다. 오류: World 태그 사전
    // 없음 NotReady(Error 로그), 할당 실패.
    //   auto changed = bt.SetDynamicSubtree(dictionary.Find("Combat.Melee"), meleeTemplates);
    Result<bool> SetDynamicSubtree(tags::TagId injectTag,
                                   SharedPtr<const BehaviorTreeTemplateSet> subtree,
                                   const BtRuntimeComposite* startingNode = nullptr) noexcept;

    // stack의 task마다 visitor(const BtRuntimeTask& task, int32 instanceIndex)를 부른다(UE
    // ForEachChildTask). 실행 순번 순이고, startingNode가 있으면 그 composite 아래만 본다. 부르는
    // 동안 stack을 바꾸면 안 된다(실행 요청은 다음 Tick에 처리하므로 된다).
    //
    // 사용 예:
    //   owner.ForEachChildTask([&](const BtRuntimeTask& task, int32) noexcept { ++count; });
    template <class Visitor>
    void ForEachChildTask(Visitor&& visitor,
                          const BtRuntimeComposite* startingNode = nullptr) const noexcept {
        using Target = RemoveReferenceT<Visitor>;
        VisitChildTasks(
            [](void* target, const BtRuntimeTask& task, int32 instanceIndex) noexcept {
                (*static_cast<Target*>(target))(task, instanceIndex);
            },
            const_cast<void*>(static_cast<const void*>(&visitor)), startingNode);
    }

    // instance의 동적 하위 트리 task가 지금 쓸 트리다: 할당이 있으면 그 묶음 0번(null 묶음은 없음),
    // 없으면 자기 묶음의 기본 번호다. 쓸 트리가 없으면 templates가 null이거나 index가 범위 밖이다.
    void DynamicSubtree(const BtRuntimeRunBehaviorDynamic& node, int32 instanceIndex,
                        SharedPtr<const BehaviorTreeTemplateSet>& templates,
                        BtTemplateIndex& index) const noexcept;

    // --- 기본 트리 에셋(UE DefaultBehaviorTreeAsset — 6.6절) ---

    // 등록 때 로드해 두고 StartLogic이 시작 정보가 없을 때 돌릴 트리 에셋이다(soft 참조 — null이면
    // 없음). 같은 에셋 객체를 쓰는 component는 template 묶음 하나를 나눈다.
    const SoftObjectRef<BehaviorTree>& DefaultBehaviorTreeAsset() const noexcept {
        return defaultBehaviorTreeAsset_;
    }

    // 기본 에셋을 바꾼다. 다음 등록에서 쓴다(UE도 등록 전 설정이다). 오류: 할당 실패(그대로).
    //
    // 사용 예:
    //   SoftObjectRef<BehaviorTree> asset(allocator);
    //   (void)asset.TryAssign(guardTreeId, {});
    //   (void)bt.SetDefaultBehaviorTreeAsset(asset);
    Result<void> SetDefaultBehaviorTreeAsset(const SoftObjectRef<BehaviorTree>& asset) noexcept;

    // 기본 에셋 로드를 기다리는지다(그동안 IsReadyToStart가 거짓).
    bool IsDefaultTreeLoadPending() const noexcept;

    // 로드한 기본 트리 묶음이다(없으면 null).
    const SharedPtr<const BehaviorTreeTemplateSet>& DefaultTemplates() const noexcept {
        return defaultTemplates_;
    }

    // 시작했으면 Info 뒤 끝이다(UE StartLogic). 시작 정보가 없으면 기본 트리 묶음을 쓴다. 기본 트리
    // 로드가 대기 중이면 끝난 뒤 시작한다(Info). 돌릴 트리가 없으면 Info 뒤 끝이다.
    void StartLogic() noexcept override;
    void RestartLogic() noexcept override;
    void StopLogic(StringView reason) noexcept override;
    void Cleanup() noexcept override;
    bool IsRunning() const noexcept override;
    bool IsPaused() const noexcept override;

    // 실행 중이고 instance가 있다(UE TreeHasBeenStarted).
    bool TreeHasBeenStarted() const noexcept {
        return isRunning_ && !instanceStack_.IsEmpty();
    }

    // --- 실행 요청(4.5절) ---

    // 활성 노드 결과로 이어 탐색을 요청한다(UE RequestExecution(EBTNodeResult) =
    // RequestBranchEvaluation). Aborted·InProgress는 할 일이 없다.
    void RequestExecution(BtNodeResult continueWithResult) noexcept;

    // 실행 요청 본체다(UE RequestExecution). requestedByChildIndex가 0 이상이고 Aborted면 그 가지로
    // 범위를 좁혀 높은 우선순위로 바꾼다. isRecorded가 거짓이면 실행 기록에 요청으로 적지 않는다(UE
    // bStoreForDebugger).
    void RequestExecution(const BtRuntimeComposite& requestedOn, int32 instanceIndex,
                          const BtRuntimeNode& requestedBy, int32 requestedByChildIndex,
                          BtNodeResult continueWithResult, bool isRecorded = true) noexcept;

    // task가 끝났다(UE OnTaskFinished — latent 끝·latent 중단 끝도 이것).
    void OnTaskFinished(const BtRuntimeTask& task, BtNodeResult result) noexcept;

    // --- decorator 중단 요청(5.3절) ---

    // decorator 중단 모드대로 가지 평가를 요청한다(UE RequestBranchEvaluation(UBTDecorator) —
    // Self면 그 가지를 떠나고 LowerPriority면 그 가지로 들어간다, Both는 실행 중인지로 고른다).
    // branch action이 미뤄지는 중이면 대기열에 넣는다.
    void RequestBranchEvaluation(const BtRuntimeDecorator& decorator) noexcept;

    // 조건이 통과한 decorator의 가지를 활성으로 요청한다(UE RequestBranchActivation). 실행 중이
    // 아니면 평가, 실행 중이면 requestEvenIfExecuting·중단 대기·가지 뿌리 비활성 요청일 때 가지를
    // 처음부터 다시 한다.
    void RequestBranchActivation(const BtRuntimeDecorator& decorator,
                                 bool requestEvenIfExecuting) noexcept;

    // 조건이 거짓이 된 decorator의 가지를 비활성으로 요청한다(UE RequestBranchDeactivation).
    // 실행 중이면 평가, 아니면 그 가지의 활성 보조 노드를 뺀다.
    void RequestBranchDeactivation(const BtRuntimeDecorator& decorator) noexcept;

    // node 가지의 활성 보조 노드를 뺀다(UE RequestUnregisterAuxNodesInBranch — 미뤄지는 중이면
    // 대기열).
    void RequestUnregisterAuxNodesInBranch(const BtRuntimeComposite& node) noexcept;

    // a가 b보다 높은 우선순위인지다(UE CalculateRelativePriority — 같은 instance는 실행 순번,
    // 다른 instance는 stack 번호, stack 밖은 낮다).
    BtNodeRelativePriority CalculateRelativePriority(const BtRuntimeNode& a,
                                                     const BtRuntimeNode& b) const noexcept;

    // node(childIndex번 가지)가 지금 실행 중인 가지인지다(UE IsExecutingBranch).
    bool IsExecutingBranch(const BtRuntimeNode& node, int32 childIndex) const noexcept;

    // --- 병렬 task(5.5절) ---

    // 활성 instance에 task를 병렬 task로 등록한다(UE RegisterParallelTask — BtSimpleParallel 등
    // composite가 부른다). task가 활성 노드면 InactiveTask로 바꿔 배경 트리를 시작하게 한다.
    // 목록이 가득 차면(계약 위반) Error 로그 뒤 등록하지 않는다.
    void RegisterParallelTask(const BtRuntimeTask& task) noexcept;

    // instance 목록에서 task 항목 하나를 뒤에서부터 찾아 뺀다(UE UnregisterParallelTask).
    void UnregisterParallelTask(const BtRuntimeTask& task, uint16 instanceIndex) noexcept;

    // --- 메시지(4.10절) ---

    // brain 관찰자 등록(이름·id filter·delegate)도 그대로 쓴다.
    using BrainComponent::RegisterMessageObserver;

    // task가 메시지를 기다린다(UE RegisterMessageObserver — 위치는 stack 마지막 instance). 오류:
    // 할당 실패.
    Result<void> RegisterMessageObserver(const BtRuntimeTask& task, Name message,
                                         AiRequestId requestId = AiRequestId::Invalid()) noexcept;

    // task의 관찰자를 모두 푼다(UE UnregisterMessageObserversFrom).
    void UnregisterMessageObserversFrom(const BtRuntimeTask& task) noexcept;
    void UnregisterMessageObserversFrom(const BtNodeIndex& taskIndex) noexcept;

    // 기반을 부른 뒤 다음 Tick을 바로 잡는다(UE HandleMessage).
    void HandleMessage(const AiMessage& message) noexcept override;

    // --- 보조 노드(4.5절) ---

    // index보다 뒤인 활성 보조 노드의 Remove를 대기열에 넣는다(UE UnregisterAuxNodesUpTo).
    void UnregisterAuxNodesUpTo(const BtNodeIndex& index) noexcept;

    // (from, to) 사이 활성 보조 노드의 Remove를 넣는다(UE UnregisterAuxNodesInRange).
    void UnregisterAuxNodesInRange(const BtNodeIndex& from, const BtNodeIndex& to) noexcept;

    // node 범위의 활성 보조 노드를 뺀다(UE UnregisterAuxNodesInBranch — applyImmediately면 바로
    // 적용하고 대기열은 그대로 둔다).
    void UnregisterAuxNodesInBranch(const BtRuntimeComposite& node,
                                    bool applyImmediately = true) noexcept;

    // --- Tick(4.8절) ---

    // nextNeededDeltaTime 뒤에 Tick한다(UE ScheduleNextTick — BtDisableTick이면 Tick을 끈다).
    void ScheduleNextTick(float nextNeededDeltaTime) noexcept;

    // 다음 Tick에 탐색한다(UE ScheduleExecutionUpdate).
    void ScheduleExecutionUpdate() noexcept;

    // 지금 Tick이 쓰는 모은 delta다(UE GetAccumulatedTickDeltaTime).
    float AccumulatedTickDeltaTime() const noexcept {
        return accumulatedTickDeltaTime_;
    }

    // service 간격 편차 난수다(4.8절).
    RandomStream& Random() noexcept {
        return random_;
    }

    void SetRandomSeed(uint64 seed) noexcept {
        random_.Seed(seed);
    }

    // --- gameplay task owner(8.10절) ---

    // AI controller(AiOwner)의 GameplayTasksComponent다(없으면 null — UE AITask controller의
    // component).
    ObjectHandle GameplayTasksComponentFor(const GameplayTask& task) const noexcept override;
    // AI controller다(UE AITask controller).
    ObjectHandle GameplayTaskOwnerActor(const GameplayTask* task) const noexcept override;
    // AI controller의 Pawn이다.
    ObjectHandle GameplayTaskAvatarActor(const GameplayTask* task) const noexcept override;
    // AiTaskPriority::AutonomousAi다(UE UBTNode).
    uint8 GameplayTaskDefaultPriority() const noexcept override;
    // task 표에서 노드를 찾아 BtRuntimeTask::OnGameplayTaskDeactivated를 부른다. Finished면 표
    // 항목을 뺀다(Paused는 남긴다). instance가 사라졌으면 Info 뒤 항목만 뺀다.
    void OnGameplayTaskDeactivated(GameplayTask& task) noexcept override;

    // task 표에 넣는다(BtRuntimeTask::NewBtAiTask가 부른다). memory는 node의 instance memory다.
    // 오류: memory가 instance stack 밖 InvalidArgument(Error 로그), 할당 실패.
    Result<void> RegisterGameplayTask(const BtRuntimeTask& node, const uint8* memory,
                                      GameplayTaskId id) noexcept;
    // node(memory의 instance)가 만든 task 가운데 우선순위 대기열에 있는 것을 TaskOwnerEnded로
    // 끝내고 그 node의 표 항목을 모두 뺀다(UE WrappedOnTaskFinished의
    // EndAllResourceConsumingTasksOwnedBy(node)).
    void EndGameplayTasksOwnedBy(const BtRuntimeTask& node, const uint8* memory) noexcept;
    // AI controller의 GameplayTasksComponent에서 id의 task를 찾는다(없으면 null — 노드 memory가
    // task id를 쥐므로 8.10절).
    SharedPtr<GameplayTask> FindGameplayTask(GameplayTaskId id) const noexcept;
    // task 표 항목 수다(시험·진단).
    usize GameplayTaskEntryCount() const noexcept {
        return gameplayTasks_.Size();
    }

    // --- 태그 cooldown(Docs/Design/AiRuntime 8.19절 — UE CooldownTagsMap) ---
    // 표는 component 수명 동안 남는다(StopTree·Cleanup·다시 시작이 비우지 않는다 — UE). 일치는
    // 정확한 태그(안정 id)다.
    //
    // 사용 예:
    //   (void)tree.AddCooldownTagDuration(attackTag, 3.0f, false);
    //   const bool locked = tree.TagCooldownEndTime(attackTag) > now;

    // tag의 cooldown 끝 시각(World 게임 시간 초)이다. 없으면 0이다(UE GetTagCooldownEndTime).
    double TagCooldownEndTime(const tags::Tag& tag) const noexcept;

    // tag의 cooldown을 늘리거나 정한다(UE AddCooldownTagDuration). addToExisting이고 항목이 있으면
    // 끝 시각에 duration을 더하고, 아니면 끝 시각 = 지금 + duration이다. 빈 태그는 아무것도 하지
    // 않고 성공이다(UE IsValid). 오류: duration 비유한 InvalidArgument, World 밖 NotReady, 할당
    // 실패 OutOfMemory(표 그대로).
    Result<void> AddCooldownTagDuration(const tags::Tag& tag, float duration,
                                        bool addToExisting) noexcept;

    // cooldown 표 항목 수다(시험·진단).
    usize TagCooldownCount() const noexcept {
        return tagCooldowns_.Size();
    }

    // --- 조회 ---

    // node가 든 instance 번호다(없으면 -1 — UE FindInstanceContainingNode).
    int32 FindInstanceContainingNode(const BtRuntimeNode& node) const noexcept;

    // node memory 포인터가 든 instance 번호다(없으면 -1). 같은 트리가 stack에 여러 번 있을 때
    // 실행 노드 콜백이 자기 instance를 찾는다.
    int32 FindInstanceOwningMemory(const uint8* memory) const noexcept;

    // instance의 node instance memory다(없으면 null — UE GetNodeMemory).
    uint8* NodeMemory(const BtRuntimeNode& node, int32 instanceIndex) const noexcept;

    // task 상태다(UE GetTaskStatus — 병렬 목록을 먼저 본다).
    BtTaskStatus TaskStatus(const BtRuntimeTask& task) const noexcept;

    // instanceIndex instance 안의 task 상태다(범위 밖이면 Inactive — 스크립트 노드가 자기
    // instance를 본다, Docs/Design/AiRuntime 14.12절 AID97).
    BtTaskStatus TaskStatus(const BtRuntimeTask& task, int32 instanceIndex) const noexcept;

    // 기록 번호 idIndex(BtInstance::instanceIdIndex)의 stack instance 번호다(stack에 없으면 -1).
    int32 FindInstanceByIdIndex(uint16 idIndex) const noexcept;

    // --- 스크립트 노드 객체(Docs/Design/AiRuntime 14.4절 — UE NodeInstances) ---

    // 스크립트 노드 객체를 GC 목록에 넣는다(실행 노드가 만든 직후). 오류: 할당 실패 등 참조 넣기
    // 오류(World 밖이면 InvalidArgument).
    Result<void> AddScriptNodeObject(ObjectHandle object) noexcept;

    // 목록에서 뺀다(있었으면 참 — 두 번째 정리는 거짓, AID96).
    bool RemoveScriptNodeObject(ObjectHandle object) noexcept;

    // 지금 쥔 스크립트 노드 객체다(넣은 순서 — 다음 변경까지 유효, 디버깅·시험).
    Span<const ObjectHandle> ScriptNodeObjects() const noexcept {
        return scriptNodeObjects_.View();
    }

    // --- 노드 실행 객체(4.7절 — UE NodeInstances) ---

    // 노드의 실행 객체를 맡고 번호를 준다. 노드가 CleanupMemory(Destroy)에서 뺀다. 오류: 빈 객체
    // InvalidArgument, 할당 실패 OutOfMemory.
    Result<BtNodeInstanceKey> AddNodeInstance(SharedPtr<BtNodeInstance> instance) noexcept;

    // 번호의 객체다(없으면 null). 부르는 동안 노드가 빠질 수 있으면 받은 것을 쥐고 부른다.
    SharedPtr<BtNodeInstance> FindNodeInstance(BtNodeInstanceKey key) const noexcept;

    // 번호의 객체를 놓는다. 있었으면 참이다 — 보관한 memory 사본이 같은 번호를 가질 수 있다.
    bool RemoveNodeInstance(BtNodeInstanceKey key) noexcept;

    // 활성 보조 노드인지다(UE IsAuxNodeActive).
    bool IsAuxNodeActive(const BtRuntimeAuxiliary& node) const noexcept;
    bool IsAuxNodeActive(const BtRuntimeAuxiliary& node, int32 instanceIndex) const noexcept;

    // 활성 instance의 활성 노드다(없으면 null — UE GetActiveNode).
    const BtRuntimeNode* ActiveNode() const noexcept;

    uint16 ActiveInstanceIndex() const noexcept {
        return activeInstanceIndex_;
    }

    usize InstanceStackSize() const noexcept {
        return instanceStack_.Size();
    }

    bool IsInstanceStackEmpty() const noexcept {
        return instanceStack_.IsEmpty();
    }

    // instance stack의 index번이다(범위 밖 null).
    const BtInstance* Instance(usize index) const noexcept {
        return index < instanceStack_.Size() ? &instanceStack_[index] : nullptr;
    }

    // 정지 뒤 다시 시작을 기다리는지·중단을 기다리는지다(UE IsRestartPending·IsAbortPending).
    bool IsRestartPending() const noexcept;
    bool IsAbortPending() const noexcept;

    // 돌리는 template 묶음·뿌리 트리·활성 instance 트리다(없으면 null).
    const SharedPtr<const BehaviorTreeTemplateSet>& CurrentTemplates() const noexcept {
        return templates_;
    }

    const BehaviorTreeTemplate* RootTemplate() const noexcept;
    const BehaviorTreeTemplate* CurrentTemplate() const noexcept;

    // 쓰는 BlackboardComponent다(등록 때 주인 Actor에서 찾는다 — UE GetBlackboardComponent).
    ObjectHandle Blackboard() const noexcept {
        return blackboard_;
    }

    // 쓰는 blackboard를 빌려 function(BlackboardComponent&)을 부른다(Docs/Design/AiRuntime
    // 8.3절 — 노드가 key를 읽고 쓴다). 반환은 World::With와 같다. blackboard가 없거나 World 밖이면
    // 부르지 않고 NotFound다. 부르는 쪽은 BlackboardComponent.h를 포함한다.
    //
    // 사용 예:
    //   float seconds = 0.0f;
    //   (void)owner.WithBlackboard([&](BlackboardComponent& blackboard) noexcept {
    //       seconds = blackboard.GetValueAsFloat(key);
    //   });
    template <class Function>
    auto WithBlackboard(Function&& function) const noexcept {
        using Returned = decltype(function(DeclVal<BlackboardComponent&>()));
        using Output = typename detail::WithResult<Returned>::Type;
        if (blackboard_.IsNull() || !HasWorld()) {
            return Output::Failure(ErrorCode::NotFound);
        }

        return GetWorld().template With<BlackboardComponent>(blackboard_,
                                                             Forward<Function>(function));
    }

    void CacheBlackboardComponent(ObjectHandle blackboard) noexcept {
        if (!blackboard.IsNull()) {
            blackboard_ = blackboard;
        }
    }

    // 실행 중인 task·트리 설명을 out 끝에 붙인다(UE DescribeActiveTasks·DescribeActiveTrees). 오류:
    // 할당 실패.
    Result<void> DescribeActiveTasks(String& out) const noexcept;
    Result<void> DescribeActiveTrees(String& out) const noexcept;
    // 쌓인 트리마다 뿌리에서 활성 노드까지, 그 뒤에 활성 decorator와 service를 한 줄씩 붙인다(UE
    // GetDebugInfoString — Docs/Design/AiRuntime 15.4절). 돌지 않으면 아무것도 붙이지 않는다.
    Result<void> DescribeLogic(String& out) const noexcept override;
    // instanceIndex번 트리의 노드마다 지금 실행 값의 글을 실행 순번 순으로 out에 붙인다(UE
    // StoreDebuggerRuntimeValues). 값이 없는 노드는 빼고, 범위 밖이면 아무것도 붙이지 않는다.
    // BehaviorTreeNodeValue.h를 포함해서 쓴다. 오류: 할당 실패.
    Result<void> DescribeNodeValues(usize instanceIndex,
                                    Array<BehaviorTreeNodeValue>& out) const noexcept;

    // node memory 블록을 persistent 사본과 주고받는다(UE CopyInstanceMemoryToPersistent·
    // FromPersistent — 탐색 되돌림).
    void CopyInstanceMemoryToPersistent() noexcept;
    void CopyInstanceMemoryFromPersistent() noexcept;

protected:
    // 재생성 뒤 반사 밖 native handle을 새 객체로 옮긴다(Docs/Design/EngineRuntime 41장).
    uint32 RemapRegenerationHandles(ActorRegenerationRemap remap, void* user) noexcept override;

    // 주인 Actor의 blackboard를 찾아 두고, 기본 트리 에셋 로드를 요청한다(6.6절).
    Result<void> OnRegister() noexcept override;
    // 기본 트리 로드를 놓고 instance를 지운다.
    void OnUnregister() noexcept override;
    void OnTick(const TickContext& context) noexcept override;
    // 기본 트리 로드를 기다리는 동안 거짓이다(EngineRuntime 33.4절).
    bool IsReadyToStart() const noexcept override;

private:
    // DescribeLogic의 줄이다. 앞의 것은 뿌리에서 node까지의 줄을 차례로 붙인다.
    Result<void> DescribeNodesFromRoot(const BtInstance& instance, const BtRuntimeNode& node,
                                       String& out) const noexcept;
    Result<void> DescribeNode(const BtInstance& instance, const BtRuntimeNode& node,
                              StringView indent, String& out) const noexcept;

    // 듣는 쪽이 있으면 단계를 모으고 없으면 그만둔다(17.2절).
    void UpdateStepWriter() noexcept;
    // 지금 상태의 단계를 시작한다. 모으지 않으면 아무 일도 없다.
    void BeginStep(bool hasActiveNodes) noexcept;

    // 기본 트리 로드(6.6절).
    static void OnDefaultTreeReady(const ComponentAssetReady& ready) noexcept;
    void RequestDefaultTree() noexcept;
    void ReleaseDefaultTree() noexcept;
    void ApplyLoadedDefaultTree(const AssetId& requested,
                                SharedPtr<const BehaviorTreeTemplateSet> templates) noexcept;

    // 실행 요청이다(UE FBTNodeExecutionInfo).
    struct ExecutionRequest {
        BtNodeIndex searchStart;
        BtNodeIndex searchEnd;
        const BtRuntimeComposite* executeNode = nullptr;
        uint16 executeInstanceIndex = 0;
        BtNodeResult continueWithResult = BtNodeResult::Succeeded;
        bool tryNextChild = false;
        bool isRestart = false;
    };

    // 탐색이 고른 다음 실행이다(UE FBTPendingExecutionInfo).
    struct PendingExecution {
        bool IsSet() const noexcept {
            return (nextTask != nullptr || outOfNodes) && !locked;
        }

        bool IsLocked() const noexcept {
            return locked;
        }

        void Lock() noexcept {
            locked = true;
        }

        void Unlock() noexcept {
            locked = false;
        }

        const BtRuntimeTask* nextTask = nullptr;
        bool outOfNodes = false;
        bool locked = false;
    };

    // 시작할 트리다(UE FBTTreeStartInfo).
    struct TreeStartInfo {
        bool IsSet() const noexcept {
            return static_cast<bool>(templates);
        }

        bool HasPendingInitialize() const noexcept {
            return pendingInitialize && IsSet();
        }

        SharedPtr<const BehaviorTreeTemplateSet> templates;
        BtExecutionMode mode = BtExecutionMode::Looped;
        bool pendingInitialize = false;
    };

    // 미룬 branch action이다(UE FBranchActionInfo).
    struct BranchActionInfo {
        const BtRuntimeNode* node = nullptr;
        BtNodeResult continueWithResult = BtNodeResult::Succeeded;
        BtBranchAction action = BtBranchAction::None;
    };

    // task 메시지 관찰자다(UE TaskMessageObservers).
    struct TaskMessageObserver {
        BtNodeIndex task;
        AiMessageObserverHandle handle = InvalidAiMessageObserverHandle;
    };

    // UE 같은 이름 함수들(Private/BehaviorTree/BehaviorTreeComponent*.cpp).
    Result<void> ProcessPendingInitialize() noexcept;
    void ClearTaskMessageObservers() noexcept;
    // task 표 한 칸이다(8.10절 — task id → 노드).
    struct GameplayTaskEntry {
        GameplayTaskId id = InvalidGameplayTaskId;
        BtNodeIndex node;
        const BtRuntimeTask* task = nullptr;
    };

    // 태그 cooldown 표 한 칸이다(8.19절 — 태그 안정 id → 끝 시각).
    struct TagCooldownEntry {
        Guid tag;
        double endTime = 0.0;
    };

    // 노드가 맡긴 실행 객체 한 칸이다(4.7절).
    struct NodeInstanceEntry {
        BtNodeInstanceKey key = InvalidBtNodeInstanceKey;
        SharedPtr<BtNodeInstance> instance;
    };

    using TaskVisitor = void (*)(void* target, const BtRuntimeTask& task,
                                 int32 instanceIndex) noexcept;
    void VisitChildTasks(TaskVisitor visitor, void* target,
                         const BtRuntimeComposite* startingNode) const noexcept;

    // 남은 task를 모두 TaskOwnerEnded로 끝내고 표를 비운다(instance stack이 빌 때).
    void EndAllGameplayTasks() noexcept;
    // AI controller의 GameplayTasksComponent handle이다(없으면 null).
    ObjectHandle ControllerTasksComponent() const noexcept;
    // 동적 하위 트리 할당 한 칸이다(6.3절 — UE 노드 instance의 BehaviorAsset).
    struct DynamicSubtreeEntry {
        SharedPtr<const BehaviorTreeTemplateSet> templates;
        uint16 instanceIdIndex = 0;
        BtExecutionIndex node = InvalidBtExecutionIndex;
    };

    Result<void> TryPushInstance(const SharedPtr<const BehaviorTreeTemplateSet>& templates,
                                 BtTemplateIndex index,
                                 const BtRuntimeTask* deactivationNotify) noexcept;
    Result<uint16> UpdateInstanceId(const SharedPtr<const BehaviorTreeTemplateSet>& templates,
                                    const BehaviorTreeTemplate& tree,
                                    const BtRuntimeNode* originNode, int32 originInstance) noexcept;
    Result<void> ReserveInstanceCapacity(const BehaviorTreeTemplate& tree) noexcept;
    // 이 World에서 트리를 돌릴 수 있는지다. 맵이 AI를 껐으면(IsAiSystemEnabled) Info를 남기고
    // 거짓이다. blackboard도 비어 있을 때라 호환 검사보다 먼저 본다.
    bool CanRunInWorld(const BehaviorTreeTemplate& tree) const noexcept;
    bool IsBlackboardCompatible(const BehaviorTreeTemplate& tree) noexcept;
    // 노드 memory 초기화·정리다(UE FBehaviorTreeInstance::Initialize·CleanupNodes — base는
    // instance memory 블록 시작).
    void InitializeNodes(const BtRuntimeComposite& node, uint8* base, BtMemoryInit reason) noexcept;
    void InitializeNode(const BtRuntimeNode& node, uint8* base, BtMemoryInit reason) noexcept;
    void CleanupNodes(const BtRuntimeComposite& node, uint8* base, BtMemoryClear reason) noexcept;
    void CleanupInstance(BtInstance& instance, BtMemoryClear reason) noexcept;
    void RemoveAllInstances() noexcept;
    void OnTreeFinished() noexcept;
    void EvaluateBranch(BtNodeResult continueWithResult) noexcept;
    void EvaluateBranch(const BtRuntimeDecorator& decorator) noexcept;
    void ActivateBranch(const BtRuntimeDecorator& decorator, bool forceEvenIfExecuting) noexcept;
    void DeactivateBranch(const BtRuntimeDecorator& decorator) noexcept;
    void ProcessExecutionRequest() noexcept;
    void ProcessPendingExecution() noexcept;
    void RollbackSearchChanges() noexcept;
    bool DeactivateUpTo(const BtRuntimeComposite& node, uint16 nodeInstanceIndex,
                        BtNodeResult& nodeResult, int32& lastDeactivatedChildIndex) noexcept;
    void ApplySearchData(const BtRuntimeNode* newActiveNode) noexcept;
    void ApplyDiscardedSearch() noexcept;
    // 대기열(searchState_.pendingUpdates)을 적용한다(UE ApplyAllSearchUpdates·
    // ApplySearchUpdatesImpl).
    void ApplyAllSearchUpdates(int32 newNodeExecutionIndex, bool doPostUpdate) noexcept;
    void ApplySearchUpdates(int32 newNodeExecutionIndex, bool postUpdate) noexcept;
    // searchState_에 이 component를 묶은 탐색 view다(stack에서만 쓴다).
    BtSearchData SearchView() noexcept {
        return BtSearchData(*this, searchState_);
    }
    // 병렬 task 갱신 하나를 적용한다(UE ApplySearchUpdatesImpl의 task 몫 — 5.5절).
    void ApplyParallelTaskUpdate(BtSearchUpdate& update, int32 newNodeExecutionIndex) noexcept;
    void TickNewlyAddedAuxNodes() noexcept;
    void ExecuteTask(const BtRuntimeTask& task) noexcept;
    void AbortCurrentTask() noexcept;
    bool TrackPendingLatentAborts() noexcept;
    void TrackNewLatentAborts() noexcept;
    bool HasActiveLatentAborts() const noexcept;
    void ReceivedTaskMessage(const BtRuntimeTask& task, const AiMessage& message) noexcept;
    void SuspendBranchActions(BtBranchAction actions) noexcept;
    void ResumeBranchActions() noexcept;
    // 미뤄 둔 branch action을 처리한다. 아직 미루는 중이면 그대로 둔다.
    void RunPendingBranchActions() noexcept;
    bool IsSuspended(BtBranchAction action) const noexcept;
    void QueueBranchAction(const BtRuntimeNode* node, BtNodeResult result,
                           BtBranchAction action) noexcept;
    void ApplyTickSchedule() noexcept;
    bool FindCommonParent(const BtRuntimeComposite& nodeA, uint16 instanceA,
                          const BtRuntimeComposite& nodeB, uint16 instanceB,
                          const BtRuntimeComposite*& commonParent,
                          uint16& commonInstance) const noexcept;
    StringView CurrentAssetName() const noexcept;

    // branch action suspend 범위다(UE FBTSuspendBranchActionsScoped).
    class SuspendScope {
    public:
        SuspendScope(BehaviorTreeComponent& owner, BtBranchAction actions) noexcept
            : owner_(owner) {
            owner_.SuspendBranchActions(actions);
        }

        SuspendScope(const SuspendScope&) = delete;
        SuspendScope& operator=(const SuspendScope&) = delete;

        ~SuspendScope() noexcept {
            owner_.ResumeBranchActions();
        }

    private:
        BehaviorTreeComponent& owner_;
    };

    // 탐색 중 decorator와 service를 부르는 범위다(AID111). 그 안에서 부른 StopTree·Cleanup·다시
    // 시작은 탐색이 쓰는 instance를 없애므로, 탐색이 끝난 뒤(또는 다음 Tick)로 미룬다.
    class SearchCallbackScope {
    public:
        explicit SearchCallbackScope(BehaviorTreeComponent& owner) noexcept : owner_(owner) {
            ++owner_.searchCallbackDepth_;
        }

        SearchCallbackScope(const SearchCallbackScope&) = delete;
        SearchCallbackScope& operator=(const SearchCallbackScope&) = delete;

        ~SearchCallbackScope() noexcept {
            --owner_.searchCallbackDepth_;
        }

    private:
        BehaviorTreeComponent& owner_;
    };

    friend struct BtSearchData;
    friend class BtRuntimeComposite;

    // 등록 때 로드할 기본 트리다(UE DefaultBehaviorTreeAsset — 6.6절).
    ROCKS_PROPERTY(Name = "defaultBehaviorTreeAsset", Edit, Category = "AI")
    SoftObjectRef<BehaviorTree> defaultBehaviorTreeAsset_;
    // 스크립트 노드 객체다(UE NodeInstances — 저장하지 않는 강한 참조, 14.4절).
    ROCKS_PROPERTY(Transient, ReadOnly, Name = "scriptNodeObjects")
    ObjectRefArray<Object> scriptNodeObjects_;
    ROCKS_NATIVE() Allocator* allocator_ = nullptr;
    // 로드한 기본 트리 묶음이다(공유 값 — 6.6절).
    ROCKS_NATIVE() SharedPtr<const BehaviorTreeTemplateSet> defaultTemplates_;
    ROCKS_NATIVE() SharedPtr<const BehaviorTreeTemplateSet> templates_;
    ROCKS_NATIVE() Array<BtInstance> instanceStack_;
    ROCKS_NATIVE() Array<BtInstanceId> knownInstances_;
    // 탐색 값이다(콜백에는 SearchView()로 owner를 묶어 넘긴다 — 4.2절, RMC2205).
    ROCKS_NATIVE() BtSearchState searchState_;
    // 탐색 밖 decorator 알림용 search data다(UE FakeSearchData — 용량 0, 5.6절·AID23).
    ROCKS_NATIVE() BtSearchState detachedSearch_;
    // UnregisterAuxNodesInBranch가 대기열을 잠시 옮겨 두는 자리다(용량은 대기열과 같다).
    ROCKS_NATIVE() Array<BtSearchUpdate> spareUpdates_;
    ROCKS_NATIVE() ExecutionRequest executionRequest_;
    ROCKS_NATIVE() PendingExecution pendingExecution_;
    ROCKS_NATIVE() TreeStartInfo treeStartInfo_;
    ROCKS_NATIVE() Array<BranchActionInfo> pendingBranchActions_;
    ROCKS_NATIVE() Array<TaskMessageObserver> taskMessageObservers_;
    ROCKS_NATIVE() Array<GameplayTaskEntry> gameplayTasks_;
    ROCKS_NATIVE() Array<DynamicSubtreeEntry> dynamicSubtrees_;
    ROCKS_NATIVE() Array<TagCooldownEntry> tagCooldowns_;
    ROCKS_NATIVE() Array<NodeInstanceEntry> nodeInstances_;
    ROCKS_NATIVE() BtNodeInstanceKey lastNodeInstanceKey_ = InvalidBtNodeInstanceKey;
    // InstanceTemplates의 범위 밖 결과다(빈 묶음 — 참조를 돌려주려고 둔다).
    ROCKS_NATIVE() SharedPtr<const BehaviorTreeTemplateSet> noTemplates_;
    // 듣는 쪽이 있는 동안만 있다(17.2절).
    ROCKS_NATIVE() UniquePtr<detail::BehaviorTreeStepWriter> stepWriter_;
    // stepWriter_를 만들지 못했다고 이미 알렸다.
    ROCKS_NATIVE() bool hasReportedStepWriter_ = false;
    // 낸 단계의 수와 트리를 시작한 횟수다.
    ROCKS_NATIVE() uint64 stepNumber_ = 0;
    ROCKS_NATIVE() uint64 stepRun_ = 0;
    ROCKS_NATIVE() RandomStream random_;
    ROCKS_NATIVE() ObjectHandle blackboard_;
    ROCKS_NATIVE() BtBranchAction suspendedBranchActions_ = BtBranchAction::None;
    ROCKS_NATIVE() uint16 searchCallbackDepth_ = 0;
    ROCKS_NATIVE() uint16 activeInstanceIndex_ = 0;
    ROCKS_NATIVE() float nextTickDeltaTime_ = 0.0f;
    ROCKS_NATIVE() float accumulatedTickDeltaTime_ = 0.0f;
    ROCKS_NATIVE() float currentFrameDeltaTime_ = 0.0f;
    ROCKS_NATIVE() bool isRunning_ = false;
    ROCKS_NATIVE() bool isPaused_ = false;
    ROCKS_NATIVE() bool requestedFlowUpdate_ = false;
    ROCKS_NATIVE() bool requestedStop_ = false;
    ROCKS_NATIVE() bool waitingForLatentAborts_ = false;
    ROCKS_NATIVE() bool loopExecution_ = false;
    ROCKS_NATIVE() bool tickedOnce_ = false;
    // 기본 트리 로드를 기다리는 동안 StartLogic이 왔다(로드가 끝나면 시작한다).
    ROCKS_NATIVE() bool startWaitsForDefaultTree_ = false;
};

} // namespace rocks

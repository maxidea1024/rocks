# AI 런타임 — 4. behavior tree 실행기 핵심(AI2b)

[목차](README.ko.md)

## 4. behavior tree 실행기 핵심(AI2b)

UE 원본: `AI/Classes/BehaviorTree/BehaviorTreeComponent.h`, `AI/Private/BehaviorTree/BehaviorTreeComponent.cpp`(시작·정지·`RequestExecution`·`ProcessExecutionRequest`·`ProcessPendingExecution`·`RollbackSearchChanges`·`DeactivateUpTo`·`ExecuteTask`·`AbortCurrentTask`·`OnTaskFinished`·`OnTreeFinished`·`TickComponent`·`ScheduleNextTick`·`PushInstance`·`ResumeBranchActions`·메시지 관찰자), `AI/Classes/BehaviorTree/BehaviorTreeTypes.h`·`AI/Private/BehaviorTree/BehaviorTreeTypes.cpp`(`FBehaviorTreeInstance`·`FBehaviorTreeInstanceId`·`FBTNodeIndex`·`FBehaviorTreeSearchData`·`AddUniqueUpdate`), `AI/Private/BehaviorTree/BTCompositeNode.cpp`(`FindChildToExecute`·`GetNextChild`·`OnChildActivation`·`OnChildDeactivation`·`OnNodeActivation`·`OnNodeDeactivation`·`NotifyDecoratorsOn*`·`DoDecoratorsAllowExecution`), `BTTaskNode.cpp`·`BTAuxiliaryNode.cpp`·`BTService.cpp`·`BTDecorator.cpp`(Wrapped 함수), `AI/Classes/BrainComponent.h`·`AI/Private/BrainComponent.cpp`(`FAIMessage`·`FAIMessageObserver`), `AI/Private/Navigation/PathFollowingComponent.cpp`(`OnPathFinished` 메시지).

### 4.1 범위

AI2b는 트리 하나(뿌리 instance)를 끝까지 돌리는 실행기다.

- **넣는 것**: `BehaviorTreeComponent`(4.3절), 시작·정지·다시 시작(4.4절), 실행 요청과 탐색(자식 고르기·decorator 조건과 논리 연산·보조 노드 활성 대기열·탐색 되돌림 — 4.5절), task 실행·결과·latent 끝·latent 중단(4.6절), node memory 초기화·정리·되돌림 사본(4.7절), 보조 노드(service·decorator) 활성·Tick과 Tick 일정(4.8절), branch action 미루기(4.9절), AI 메시지(Gameplay `BrainComponent` — 4.10절).
- **instance stack**: 자료 구조와 탐색 코드는 UE처럼 instance 번호를 다룬다(부모 instance로 돌아가기·instance 알림 포함). AI2b에서 stack은 뿌리 instance 하나다. 하위 트리 push(`BtTaskRunBehavior`)와 그 경로의 시험은 AI2d다.
- **AI2c로 미루는 것**: decorator 관찰자 중단 요청(`RequestBranchEvaluation(decorator)`·`RequestBranchActivation`·`RequestBranchDeactivation`·`ConditionalFlowAbort`·`IsExecutingBranch`·`CalculateRelativePriority`), 병렬 task(`RegisterParallelTask`·`UnregisterParallelTask`·대기열의 task 갱신·`BtSimpleParallel`). AI2b의 탐색은 관찰 decorator를 활성 보조 노드로 넣고 빼지만(UE `NotifyDecoratorsOnActivation` 등) 조건 변화로 실행을 요청하는 쪽은 AI2c다.
- **AI2d로 미루는 것**: 하위 트리 push·pop과 `KnownInstances` 경로 복원, 동적 하위 트리, `PauseLogic`·`ResumeLogic`, 자원 잠금, AiController `RunBehaviorTree`·`UseBlackboard`, 기본 트리 에셋(`DefaultBehaviorTreeAsset`)과 template 공유 관리자(`BehaviorTreeManager`).

### 4.2 형식

`Ai/BehaviorTree/BehaviorTreeTypes.h`에 더한다(UE 이름에서 `E`·`F`·`BT`를 뺀 Rocks 이름).

| Rocks | UE | 값 |
|---|---|---|
| `BtExecutionMode` | `EBTExecutionMode` | `SingleRun`, `Looped` |
| `BtStopMode` | `EBTStopMode` | `Safe`, `Forced` |
| `BtRestartMode` | `EBTRestartMode` | `ForceReevaluateRootNode`, `CompleteRestart` |
| `BtActiveNode` | `EBTActiveNode` | `Composite`, `ActiveTask`, `AbortingTask`, `InactiveTask` |
| `BtTaskStatus` | `EBTTaskStatus` | `Active`, `Aborting`, `Inactive` |
| `BtNodeUpdateMode` | `EBTNodeUpdateMode` | `Unknown`, `Add`, `Remove` |
| `BtBranchAction` | `EBTBranchAction`(비트) | `DecoratorEvaluate`·`DecoratorActivateIfNotExecuting`·`DecoratorActivateEvenIfExecuting`·`DecoratorDeactivate`·`UnregisterAuxNodes`·`StopTreeSafe`·`StopTreeForced`·`ActiveNodeEvaluate`·`SubTreeEvaluate`·`ProcessPendingInitialize`·`Cleanup`·`UninitializeComponent`, 묶음 `DecoratorActivate`·`StopTree`·`ChangingTopologyActions`·`All` |
| `BtDisableTick` | `UE::BehaviorTree::DisableTick` | `float` 최댓값(Tick 끔) |

`Ai/BehaviorTree/Runtime/` 아래 struct(리플렉션 없음, 클래스당 파일):

- **`BtNodeIndex { uint16 instanceIndex; BtExecutionIndex executionIndex; }`**(UE `FBTNodeIndex`): 기본은 둘 다 `InvalidBtExecutionIndex`다. `TakesPriorityOver(other)`는 instance 번호가 작으면 참, 같으면 실행 순번이 작으면 참이다. `IsSet()`은 instance 번호가 무효가 아닌지다. 같음 비교가 있다.
- **`BtSearchUpdate { const BtRuntimeAuxiliary* auxNode; const BtRuntimeTask* taskNode; uint16 instanceIndex; BtNodeUpdateMode mode; bool postUpdate; bool applySkipped; }`**(UE `FBehaviorTreeSearchUpdate`): AI2b는 `auxNode`만 쓴다(`taskNode`는 병렬 task — AI2c).
- **`BtSearchUpdateNotify { uint16 instanceIndex; BtNodeResult result; }`**(UE `FBehaviorTreeSearchUpdateNotify`).
- **`BtSearchState`**(UE `FBehaviorTreeSearchData`의 값 부분): `pendingUpdates`, `pendingNotifies`, `searchRootNode`·`searchStart`·`searchEnd`, `searchId`, `rollbackInstanceIndex`(없음 -1), `deactivatedBranchStart`·`End`와 그 되돌림 사본, 표지 `filterOutRequestFromDeactivatedBranch`·`postponeSearch`·`searchInProgress`·`preserveActiveNodeMemoryOnRollback`. 함수 `AssignSearchId()`, `Reset()`. component가 `searchState_`·`detachedSearch_`(분리 알림용)로 담는다(ROCKS_NATIVE).
- **`BtSearchData`**(UE `FBehaviorTreeSearchData`의 `OwnerComp` 참조 포함 꼴): 탐색·알림 콜백에 넘기는 stack 전용 view다 — `BtSearchData(owner, state)`로 만들고 복사하지 않는다. `Owner()`(component), `state`(위 `BtSearchState` 참조 — 콜백은 `search.state.searchId`처럼 값을 읽고 쓴다), 함수 `AddUniqueUpdate(update)`, `NodeMemory(node) → uint8*`(활성 instance에서 그 노드 instance memory — UE `GetNodeMemory<T>(SearchData)`), `SpecialMemory(node)`. UE는 component가 `OwnerComp` 참조를 가진 search data를 멤버로 담지만, Rocks에서 ROCKS_NATIVE 멤버는 Object 날 포인터·참조를 담지 못한다(RMC2205 — GC가 보지 못하는 강한 참조). 그래서 owner는 저장하지 않는 view에만 두고 값은 `BtSearchState`로 나눈다(개정 67).
  - `AddUniqueUpdate`는 UE와 같다: 같은 노드(포인터)의 앞 항목을 지우고, 같은 모드면 더하지 않고, 짝(Add 뒤 Remove, Remove 뒤 Add)이면 둘 다 없앤다. 활성이 아닌 보조 노드의 Remove는 더하지 않는다. service의 Add는 `postUpdate`다.
  - `searchId`는 component마다 1부터 센다(UE는 전역 정적 카운터 — 4.12절).
- **`BtInstance`**(UE `FBehaviorTreeInstance`): `tree`(template 포인터 — 개정 8), `rootNode`(`const BtRuntimeComposite*`), `activeNode`(`const BtRuntimeNode*` — 없으면 null), `activeNodeType`, `activeAuxNodes`(`Array<const BtRuntimeAuxiliary*>`), `instanceMemory`(template 크기·정렬의 블록), `instanceIdIndex`(4.7절 기록 번호). 함수 `HasActiveNode(executionIndex)`, `DeactivateNodes(search, instanceIndex)`(UE와 같다: 이 instance의 Add 대기를 지우고 활성 보조 노드마다 Remove를 넣는다), `AddToActiveAuxNodes`·`RemoveFromActiveAuxNodes`·`ResetActiveAuxNodes`, 보조 노드 순회(순회 중 목록 변경은 계약 위반 — 디버그 검사).
- **`BtInstanceId`**(UE `FBehaviorTreeInstanceId`): `tree`(template 포인터 — 개정 8), `path`(실행 순번 경로 — 뿌리는 `[0xFFFF]`), `persistentMemory`(4.7절). 같음은 template과 경로다.

component 안 상태(UE 이름 대응): `executionRequest_`(`FBTNodeExecutionInfo` — `searchStart`·`searchEnd`·`executeNode`(composite)·`executeInstanceIndex`·`continueWithResult`·`tryNextChild`·`isRestart`), `pendingExecution_`(`FBTPendingExecutionInfo` — `nextTask`·`outOfNodes`·`locked`, `IsSet() = (nextTask || outOfNodes) && !locked`), `treeStartInfo_`(`FBTTreeStartInfo` — template 묶음·실행 모드·`pendingInitialize`), `suspendedBranchActions_`·`pendingBranchActions_`(4.9절), `taskMessageObservers_`(4.10절), `activeInstanceIndex_`, 표지 `isRunning_`·`isPaused_`(AI2d가 바꾼다)·`requestedFlowUpdate_`·`requestedStop_`·`waitingForLatentAborts_`·`loopExecution_`·`tickedOnce_`, Tick 값 `nextTickDeltaTime_`·`accumulatedTickDeltaTime_`·`currentFrameDeltaTime_`.

### 4.3 `BehaviorTreeComponent`

`Ai/BehaviorTree/BehaviorTreeComponent.h`, `ROCKS_CLASS() class BehaviorTreeComponent : public BrainComponent`(UE `UBehaviorTreeComponent`). 저장하는 필드는 AI2b에 없다(기본 트리 에셋은 AI2d). 실행 상태는 모두 `ROCKS_NATIVE()`다.

| 함수 | UE | 뜻 |
|---|---|---|
| `StartTree(SharedPtr<const BehaviorTreeTemplateSet> templates, BtExecutionMode mode = Looped) → Result<void>` | `StartTree` | 묶음 0번 트리를 시작한다(4.4절) |
| `StopTree(BtStopMode mode = Safe)` | `StopTree` | 멈춘다(4.4절) |
| `RestartTree(BtRestartMode mode = ForceReevaluateRootNode)` | `RestartTree` | 다시 시작한다(4.4절) |
| `StartLogic()`·`RestartLogic()`·`StopLogic(reason)`·`Cleanup()`·`IsRunning()`·`IsPaused()` | 같은 이름 | `BrainComponent` override(4.4절). `PauseLogic`·`ResumeLogic`는 AI2d |
| `TreeHasBeenStarted()` | 같은 이름 | 실행 중이고 stack이 비지 않았다 |
| `RequestExecution(BtNodeResult continueWithResult)` | `RequestExecution(EBTNodeResult)` = `RequestBranchEvaluation` | 활성 노드 결과로 이어 탐색을 요청한다(4.5절) |
| `RequestExecution(const BtRuntimeComposite& requestedOn, int32 instanceIndex, const BtRuntimeNode& requestedBy, int32 requestedByChildIndex, BtNodeResult continueWithResult)` | 같은 이름 | 실행 요청 본체(4.5절) |
| `OnTaskFinished(const BtRuntimeTask& task, BtNodeResult result)` | 같은 이름 | task 끝·latent 끝·latent 중단 끝(4.6절) |
| `RegisterMessageObserver(const BtRuntimeTask&, Name message, AiRequestId requestId = 무효) → Result<void>`·`UnregisterMessageObserversFrom(const BtRuntimeTask&)` | 같은 이름 | task가 기다리는 메시지(4.10절) |
| `UnregisterAuxNodesUpTo`·`UnregisterAuxNodesInRange`·`UnregisterAuxNodesInBranch(const BtRuntimeComposite&, bool applyImmediately = true)` | 같은 이름 | 보조 노드 Remove를 대기열에 넣는다(4.5절) |
| `ScheduleNextTick(float nextNeededDeltaTime)`·`ScheduleExecutionUpdate()` | 같은 이름 | 4.8절 |
| `FindInstanceContainingNode(const BtRuntimeNode&) → int32` | 같은 이름 | 노드가 든 instance(없으면 -1) |
| `NodeMemory(const BtRuntimeNode&, int32 instanceIndex) → uint8*` | `GetNodeMemory` | 없으면 null |
| `TaskStatus(const BtRuntimeTask&) → BtTaskStatus` | `GetTaskStatus` | 활성 task 상태(병렬 task는 AI2c) |
| `IsAuxNodeActive(const BtRuntimeAuxiliary&) → bool`·`(…, int32 instanceIndex)` | 같은 이름 | 활성 보조 노드인지 |
| `ActiveNode()`·`ActiveInstanceIndex()`·`InstanceStackSize()`·`IsInstanceStackEmpty()`·`IsRestartPending()`·`IsAbortPending()`·`AccumulatedTickDeltaTime()`·`CurrentTemplates()`·`RootTemplate()`·`CurrentTemplate()` | `GetActiveNode` 등 | 조회 |
| `Blackboard() → ObjectHandle`·`CacheBlackboardComponent(ObjectHandle)` | `GetBlackboardComponent`·`CacheBlackboardComponent` | 주인 Actor의 `BlackboardComponent`(등록 때 찾는다 — UE `UBrainComponent::InitializeComponent`) |
| `SetRandomSeed(uint64)` | (UE 없음) | service 간격 편차 난수(4.8절) |
| `DescribeActiveTasks(String&)`·`DescribeActiveTrees(String&) → Result<void>` | 같은 이름 | 설명(로그·시험) |

- 실행 노드의 콜백(예: `ExecuteTask`)은 `BehaviorTreeComponent&`를 받고 위 함수를 부른다. component는 World 객체라 콜백은 component를 Borrow한 범위(Tick·`World::With`) 안에서만 불린다.
- task 도우미(UE `UBTTaskNode`의 같은 이름 함수)를 `BtRuntimeTask`에 둔다: `FinishLatentTask(owner, result) const`, `FinishLatentAbort(owner) const`, `WaitForMessage(owner, message[, requestId]) const → Result<void>`, `StopWaitingForMessages(owner) const`, `SetNextTickTime(memory, remaining) const`(tick 간격 special memory). 보조 노드에 `SetNextTickTime`·`NextTickRemainingTime`·`NextNeededDeltaTime`을 둔다.
- 함수 인자 `float deltaSeconds`·`float` 간격은 UE와 같다(World Tick의 `double`을 `float`로 바꿔 넘긴다).
- Tick: component Tick은 처음에 꺼져 있다. `ScheduleNextTick`이 켜고 끈다(4.8절). Tick 단계는 기본 단계다(UE `TG_PrePhysics`).
- 정리: component 해제(UE `UninitializeComponent`)는 `RemoveAllInstances`다. 남은 node memory 정리를 모두 부른다(4.7절).

### 4.4 시작·정지·다시 시작

- **`StartTree(templates, mode)`**(UE `StartTree`): `templates`가 null이거나 0번 template이 실행할 수 없으면 Error 로그 `Behavior tree ({Asset}) can't be started: {Reason}` 뒤 `InvalidArgument`다. 트리 blackboard가 component blackboard와 맞지 않으면(아래 push와 같은 검사) 멈추기 전에 Error·`InvalidArgument`다(개정 8 — 4.12절 11). 실행 중인 뿌리 template이 같은 에셋(`Asset()` handle)이고 시작했으면 할 일이 없다(UE). 다른 트리가 돌고 있으면 Log 로그 `Behavior tree ({Current}) is replaced by ({Next})` 뒤 `StopTree(Safe)`, 시작 정보를 두고 `ProcessPendingInitialize`다.
- **`ProcessPendingInitialize`**: suspend 중이면 미룬다(4.9절). `StopTree(Safe)` 뒤 latent 중단을 기다리면 돌아간다(task가 중단을 끝내면 `OnTaskFinished`가 다시 부른다). `RemoveAllInstances`, `loopExecution_ = (mode == Looped)`, `isRunning_ = true`, 뿌리 instance push(아래), `pendingInitialize = false`. 대기열에서 꺼낼 때는 아직 시작할 것이 남아 있을 때만 부른다. task 실행 중에 다른 트리를 시작하면 `StartTree`와, 멈추는 동안의 `OnTaskFinished`가 하나씩 쌓기 때문이다. UE는 둘 다 처리해서 새 트리를 시작하자마자 멈추고 다시 시작한다(뿌리 service가 두 번 켜진다).
- **뿌리 instance push**(UE `PushInstance`의 뿌리 몫):
  - 트리 blackboard가 있고 component의 blackboard가 그와 쓸 수 없으면(`IsCompatibleWith` 거짓) Error 로그 `Behavior tree ({Asset}) uses blackboard ({Tree}) that isn't compatible with ({Component})` 뒤 `InvalidArgument`다(UE는 Log 로그 뒤 false).
  - instance 기록 번호를 찾거나 만들고(`BtInstanceId` — 뿌리는 경로 `[0xFFFF]`), 처음이면 persistent memory를 template 크기로 만들어 0으로 채운다(UE `AddZeroed`). instance memory 블록을 만들어 persistent memory를 복사하고 `Initialize`(처음이면 `BtMemoryInit::Initialize`, 아니면 `RestoreSubtree`)를 부른다(4.7절).
  - 뿌리 composite의 service마다 `NotifyParentActivation`(4.8절) → 활성 보조 노드에 넣기 → `OnBecomeRelevant`.
  - suspend 중 `SubTreeEvaluate`면 미루고, 아니면 `RequestExecution(root, instance, root, 0, InProgress)`다.
  - 할당 실패는 그 오류다(Error 로그 `Behavior tree ({Asset}) can't allocate instance memory: {Error}` — 만든 것을 되돌리고 `StopTree(Forced)`).
- **`StopTree(mode)`**(UE): suspend 중이면 `StopTreeSafe`·`StopTreeForced`로 미룬다. 모든 branch action을 suspend한 범위에서(4.9절), 처음 부른 것이면(`requestedStop_`) instance를 뒤에서부터: 활성 보조 노드마다 `OnCeaseRelevant` → 목록 비움 → 활성 task면 메시지 관찰 해제, `AbortingTask`로 바꾸고 `AbortTask`, 그대로 `AbortingTask`면 `OnTaskFinished(task, 결과)`. latent 중단을 기다리면 `Safe`는 돌아간다(중단이 끝나면 Tick이 `StopTree(Safe)`를 다시 부른다 — 4.6절). 그 뒤 stack이 있으면 `DeactivateUpTo(뿌리, 0, Aborted)`, instance마다 `Cleanup(Destroy)`, stack·메시지 관찰자·search data·요청·대기를 비우고 `activeInstanceIndex_ = 0`, 표지를 내리고 `ScheduleNextTick(BtDisableTick)`.
- **`RestartTree(mode)`**(UE): 실행 중이 아니면 시작 정보가 있을 때 `ProcessPendingInitialize`, 없으면 Warning `Behavior tree can't restart: no tree to start`. 정지 요청 중이면 `pendingInitialize`만 둔다. 아니면 `ForceReevaluateRootNode`는 `RequestExecution(뿌리, 0, 뿌리, -1, Aborted)`, `CompleteRestart`는 지금 뿌리 묶음·모드로 시작 정보를 두고 `ProcessPendingInitialize` 뒤 `StopTree(Safe)`(UE 순서 그대로).
- **`StartLogic`**(UE): 시작했으면 할 일이 없다. 시작 정보가 있으면 `ProcessPendingInitialize`, 없으면 Log 로그 `Behavior tree can't start: no tree asset`(기본 트리 에셋은 AI2d). `RestartLogic` = `RestartTree()`, `StopLogic` = `StopTree(Safe)`, `Cleanup`(UE) = suspend 중이면 미루고 아니면 `StopTree(Forced)` → `RemoveAllInstances` → 기록 비움.
- **`OnTreeFinished`**(UE): `activeInstanceIndex_ = 0`. 반복이고 stack이 있으면 뿌리 instance의 활성 노드를 비우고(`Composite`) `UnregisterAuxNodesUpTo({0, 0})` 뒤 `RequestExecution(뿌리, 0, 뿌리, 0, InProgress)`, 아니면 `StopTree(Safe)`다.

### 4.5 실행 요청과 탐색

UE 함수를 그대로 옮긴다. 노드는 실행 노드 포인터로, 실행 순번·instance 번호는 `BtNodeIndex`로 다룬다.

- **`RequestExecution(result)`**(UE `RequestBranchEvaluation(result)`·`EvaluateBranch(result)`): `Aborted`·`InProgress`면 할 일이 없다. suspend 중 `ActiveNodeEvaluate`면 미룬다(활성 노드와 함께). 아니면 활성 instance의 실행 부모(활성 노드 없음 = 뿌리, composite = 그 노드, task = 그 부모)에서 `RequestExecution(부모, stack 크기 - 1, 활성 노드 또는 뿌리, -1, result)`.
- **`RequestExecution(requestedOn, instance, requestedBy, childIndex, result)`**(UE 본체): 실행 중이 아니거나 활성 instance가 없으면 무시, 노드 없음 대기(`outOfNodes`) 중이면 무시. suspend 중이면 미룬 `DecoratorDeactivate`·`UnregisterAuxNodes` 가지 안의 요청을 버린다. `Aborted`(높은 우선순위로 바꿈)이고 가지 번호가 있으면 탐색 범위를 그 가지로 좁힌다(`ChildExecutionIndex(i, FirstNode)`…`(i + 1)`). 이미 더 앞선 요청이 있으면 끝 범위만 고친다. 비활성 가지 거르기(`filterOutRequestFromDeactivatedBranch`·latent 중단 대기). 높은 우선순위로 바꿈이면 decorator 조건(실행 중 가지가 아니면)과 공통 부모(`FindCommonParent` — 깊이 맞추고 부모로 올라간다, instance 경계에서는 아래 instance의 활성 노드)까지의 decorator 조건을 보고, 통과하면 실행 노드를 공통 부모로 둔다. 아니면(이어 하기) 요청한 decorator 가지 조건이 이미 통과면 무시하고 실행 노드는 `requestedOn`이다. 그 뒤 범위·시작·결과·`tryNextChild = !높은 우선순위`·`isRestart = (requestedBy != 활성 노드)`를 두고 `pendingExecution_.Lock()`. 탐색 중이면 `postponeSearch`, latent 중단 대기·활성 task 중단 중이면 끝 범위를 지우고 `RollbackSearchChanges`, latent 중단 대기가 아니면 `ScheduleExecutionUpdate`다.
- **`ScheduleExecutionUpdate`**: `ScheduleNextTick(0)`, `requestedFlowUpdate_ = true`. 실제 탐색은 다음 Tick의 `ProcessExecutionRequest`다(UE — 요청은 모아서 한 번에).
- **`ProcessExecutionRequest`**(UE 그대로):
  1. `requestedFlowUpdate_ = false`. 활성 instance가 없거나 멈춤·latent 중단 대기면 돌아간다. 대기 실행이 있으면 `ProcessPendingExecution`.
  2. 되돌림 기록(`rollbackInstanceIndex`·비활성 가지)과 `searchRootNode`를 둔다. `CopyInstanceMemoryToPersistent`(4.7절).
  3. 활성 노드가 실행 노드가 아니면 `DeactivateUpTo(실행 노드)`(UE — 활성 노드에서 부모로 올라가며 `OnChildDeactivation`, instance 뿌리에서 `OnNodeDeactivation`·instance 알림·instance 내림, 뿌리 instance 뿌리에 닿으면 Warning `Behavior tree ({Asset}) can't find the node to deactivate up to, restarting` 뒤 `RestartTree()`·실패). 비활성 가지를 기록한다.
  4. `AssignSearchId`, 탐색 표지를 켠다. 활성 노드가 없으면 뿌리를 활성으로 두고 `OnNodeActivation`. `tryNextChild`가 아니면(다시 시작) `searchStart` 앞까지 보조 노드 Remove, 실행 노드 `OnNodeRestart`, 탐색 범위를 둔다. 이어 하기 `Failed`면 `searchStart`까지 Remove.
  5. 반복: 지금 composite의 `FindChildToExecute`(아래). 탐색 미룸이면 멈추고 무효. 부모로 돌아가면 부모가 없을 때 뿌리 `OnNodeDeactivation`, 아래 instance면 `DeactivateNodes`·알림·instance 내림·그 활성 노드의 부모로. 부모가 있으면 `OnChildDeactivation(자식, 결과, 요청 instance가 유효한지)`. 가지를 고르면 task면 끝, composite면 그 안으로.
  6. task를 찾으면 `searchEnd`보다 앞서야 유효하다. `IgnoreRestartSelf`이고 그 task가 이미 실행 중이면 무효다. 무효이거나 미룸이면 `RollbackSearchChanges`.
  7. 미룸이 아니면 요청을 비우고 `Unlock`. 유효하면 활성 task를 `AbortCurrentTask`(비활성 가지 거르기 켠 채)하고, 잠기지 않았으면 대기 실행에 다음 task(없으면 `outOfNodes`)를 둔다. `ProcessPendingExecution`. 미룸이면 `ScheduleExecutionUpdate`.
- **`FindChildToExecute(search, lastResult&)`**(UE `UBTCompositeNode`, `BtRuntimeComposite`의 비virtual 함수): composite memory의 지금 자식에서 `GetNextChild` → 가지마다 decorator 조건(`DoDecoratorsAllowExecution`)이 통과면 `OnChildActivation` 뒤 그 가지, 아니면 결과를 `Failed`로 두고 `NotifyDecoratorsOnFailedActivation`(표지 `useDecoratorsFailedActivationCheck`면 `CanNotifyDecoratorsOnFailedActivation`이 허락할 때) 뒤 다음. `GetNextChild`는 처음(`NotInitialized`)이고 `searchStart`가 이 노드 뒤면 그 위치에 맞는 가지(`GetMatchingChildIndex`), override 자식이 있고 다시 시작 대기가 아니면 그것(한 번), 아니면 virtual `NextChild`다. `SetChildOverride(search, index)`를 둔다(UE — 범위 안 또는 `ReturnToParent`).
- **활성·비활성 알림**(UE 그대로): `OnNodeActivation`(= `OnNodeRestart` + 표지면 `NotifyNodeActivation` + service마다 Add 대기·`NotifyParentActivation`), `OnNodeDeactivation`(표지면 `NotifyNodeDeactivation`, service마다 Remove, `applyDecoratorScope`면 자기 범위 보조 노드 Remove와 범위 안 Add 대기 삭제), `OnNodeRestart`(지금·override 자식을 `NotInitialized`로), `OnChildActivation`(decorator 활성 알림 → 자식 composite `OnNodeActivation` → 지금 자식 기록), `OnChildDeactivation`(task면 그 service Remove, composite면 `OnNodeDeactivation`, 그다음 decorator 비활성 알림).
- **decorator 알림**(UE 그대로): 활성은 `OnNodeActivation` 뒤 중단 모드 `LowerPriority`는 Remove, `Self`·`Both`는 Add. 비활성은 결과가 `Aborted`면 `OnNodeDeactivation`만, 아니면 `OnNodeProcessed`·`OnNodeDeactivation` 뒤 요청 instance가 유효하지 않으면 Remove, `Self`면 Remove, `LowerPriority`면 Add. 실패 활성은 `OnNodeProcessed` 뒤 `LowerPriority`·`Both`면 Add. 각 virtual은 표지(`notifyActivation` 등)가 켜졌을 때만 부른다(UE `Wrapped*`).
- **`DoDecoratorsAllowExecution(owner, instance, child)`**(UE 그대로): 가지 범위 밖은 Error 로그 `Behavior tree ({Asset}) composite ({Node}) has no child {Child}` 뒤 거짓. decorator가 없으면 참. 연산이 없으면 모두 And(하나라도 거짓이면 거짓). 연산이 있으면 연산 stack으로 계산한다(And는 첫 거짓, Or는 첫 참에서 결과를 고정하고 남은 Test는 부르지 않는다, Not은 뒤집는다, 수를 다 쓰면 pop하고 위로 결과를 올린다, stack이 비면 끝). 조건은 `InverseCondition() != CalculateRawConditionValue(owner, memory)`다. 연산 stack은 고정 크기 배열이다(깊이 상한 = 가지 연산 수, 만들기가 가지 연산 수를 `MaxBtDecoratorOps`(255) 안으로 막는다 — 넘으면 3.7절처럼 Error·`CapacityExceeded`).
- **`ProcessPendingExecution`**(UE): latent 중단 대기거나 대기가 없으면 돌아간다. 대기를 꺼내 비우고 다음 task 위치(없으면 `{0, 0}`)까지 보조 노드 Remove, 모든 branch action suspend, `ApplySearchData(다음 task)`, 활성 instance 위 instance는 `Cleanup(StoreSubtree)` 뒤 빼고(AI2d에서 쓰인다), 다음 task가 있으면 `ExecuteTask`(그 끝에서 resume), 없으면 resume 뒤 `OnTreeFinished`.
- **`ApplySearchData(newActiveNode)`**(UE): 되돌림 기록을 지우고, instance 알림을 보낸다(AI2d — 하위 트리 끝 알림), 비활성 가지 거르기를 켜고 대기열을 적용한다(`ApplyAllSearchUpdates` — 일반 다음 post 두 번). 새로 더한 보조 노드를 delta 0으로 한 번 Tick(UE `TickNewlyAddedAuxNodesHelper` — `currentFrameDeltaTime_`, 다음 필요 시간은 버린다). 대기열·알림·비활성 가지를 비운다.
- **대기열 적용**(UE `ApplySearchUpdatesImpl`): 항목마다 post 단계가 맞고 instance가 있으면 활성 instance 번호를 잠시 그 instance로 두고, 이미 활성(Add)·비활성(Remove)이거나 새 활성 노드보다 뒤(Add)면 건너뜀 표지. 반복 실행의 뿌리 service는 Remove·이미 활성이면 건너뛴다(UE). Remove는 목록에서 뺀 뒤 `OnCeaseRelevant`, Add는 목록에 넣은 뒤 `OnBecomeRelevant`.
- **`RollbackSearchChanges`**(UE): 되돌림 기록이 있으면 활성 instance·비활성 가지를 되돌리고, `preserveActiveNodeMemoryOnRollback`면 각 instance 활성 노드의 instance memory를 persistent에 먼저 복사한 뒤 instance memory를 persistent로 되돌리고, 아니면 바로 되돌린다(`CopyInstanceMemoryFromPersistent`). 그리고 `ApplyDiscardedSearch`(UE 기본값 `bApplyAuxNodesFromFailedSearches` 거짓 — 대기열·알림만 비운다).

### 4.6 task 실행·끝·중단

- **`ExecuteTask(task)`**(UE): task service마다 활성 목록에 넣고 `OnBecomeRelevant`, 다음에 service마다 `currentFrameDeltaTime_`로 Tick(다음 필요 시간은 버린다). 활성 노드 = task, `ActiveTask`. `ExecuteTask` 호출(tick 간격 task면 special memory에 누적 시간 보정 — UE `WrappedExecuteTask`). 실행 뒤 활성 노드가 아직 이 task면 `OnTaskFinished(task, 결과)`. 끝에 branch action resume.
- **`OnTaskFinished(task, result)`**(UE): stack이 비었거나 task가 든 instance가 없으면 무시한다. 부모 composite의 `ConditionalNotifyChildExecution`(표지 `useChildExecutionNotify`면 virtual `NotifyChildExecution(owner, memory, child, result&)`). 결과가 `InProgress`가 아니면 메시지 관찰 해제, 표지(`notifyTaskFinished`)면 `OnTaskFinished`, 활성 노드가 이 task면 `InactiveTask`로 두고 중단 중이 아니었으면 `RequestExecution(result)`, 중단 중이었으면 대기 실행이 있을 때 `ScheduleExecutionUpdate`. 활성 노드가 아니고 `Aborted`면 그 instance를 `InactiveTask`로. 그다음 `TrackNewLatentAborts`, 시작 대기가 있으면 `ProcessPendingInitialize`다.
- **`AbortCurrentTask`**(UE): 마지막 instance의 활성 task를 `AbortingTask`로, 메시지 관찰 해제, `preserveActiveNodeMemoryOnRollback = true`, `AbortTask`. 아직 `AbortingTask`이고 같은 instance면 `OnTaskFinished(task, 결과)`. 결과가 `InProgress`면 latent 중단이다: task가 나중에 `FinishLatentAbort`(= `OnTaskFinished(Aborted)`)를 부른다.
- **latent 중단 추적**(UE): `TrackNewLatentAborts`는 기다리지 않을 때 마지막 instance 활성 노드가 `AbortingTask`인지로 표지를 켠다(병렬 task는 AI2c). Tick의 `TrackPendingLatentAborts`가 끝남을 보면 정지 요청이면 `StopTree(Safe)`, 아니면 요청이 있을 때 `Lock`·끝 범위 지움 후 `ScheduleExecutionUpdate`다.
- **`TaskStatus`**(UE `GetTaskStatus`의 활성 task 몫): 활성 노드가 그 task면 `ActiveTask` → `Active`, `AbortingTask` → `Aborting`, 그 밖 `Inactive`.
- **`OnMessage` 기본**(UE): 상태가 `Active`면 `FinishLatentTask(성공이면 Succeeded, 아니면 Failed)`, `Aborting`이면 `FinishLatentAbort`다.

### 4.7 node memory

- **크기·배치**: template의 `InstanceMemorySize()`·`InstanceMemoryAlignment()`(3.7절 7). instance memory 블록과 persistent memory는 component allocator로 그 정렬에 맞춰 만든다.
- **형식 계약(AID16)**: node memory 형식은 trivially copyable이다. 실행기가 탐색 되돌림(UE `CopyInstanceMemoryToPersistent`·`FromPersistent`)과 하위 트리 저장·복원(AI2d)에서 블록을 byte로 복사하기 때문이다(UE도 `TArray<uint8>` 복사다). `BtNodeMemory<T>`는 `static_assert`로 이를 막는다. 할당한 자원(문자열·배열)은 node memory에 두지 않고 handle(번호)로 둔다. `Cleanup`은 소멸자를 부르지 않는다(trivially destructible) — node 전용 정리는 `CleanupMemory` override에 쓴다.
- **노드 실행 객체(AID101)**: 할당한 자원이 필요한 노드는 `BtNodeInstance`를 파생한 객체를 `BehaviorTreeComponent::AddNodeInstance`에 맡기고 memory에는 번호(`BtNodeInstanceKey`)만 둔다. UE의 `bCreateNodeInstance`와 `NodeInstances`가 하던 일이다. `InitializeMemory(Initialize)`에서 맡기고 `CleanupMemory(Destroy)`에서 `RemoveNodeInstance`로 뺀다. 하위 트리를 내렸다 올려도 번호가 memory와 함께 남아 같은 객체를 쓴다. 번호는 다시 쓰지 않으므로 옛 memory 사본이 남의 객체를 가리키지 않는다. 첫 쓰임은 StateTree를 돌리는 task다([StateTree](../StateTree/12-GameplayStateTree.ko.md) 12.9절).
- **중단 중의 멈춤과 바꾸기(AID102)**: 탐색이 활성 task를 중단하는 동안(`AbortCurrentTask`)에도 Tick 때처럼 트리 모양을 바꾸는 action을 미룬다. 중단된 task가 `StopTree`나 `StartTree`를 부르면 중단이 끝난 뒤 처리하고, 트리가 비었으면 찾은 다음 task를 실행하지 않는다. UE는 부른 자리에서 처리해 도는 노드를 부술 수 있다.
- **초기화**(UE `FBehaviorTreeInstance::Initialize`, 순서 그대로): composite의 service → composite → 가지마다 [decorator → (composite면) 재귀, (task면) task service → task]. 노드마다 special memory를 먼저 초기화하고(tick 간격 memory 0, composite memory — 아래) `InitializeMemory(owner, memory, reason)`을 부른다. `RestoreSubtree`는 persistent에서 복사한 byte를 그대로 쓴다(UE `InitializeNodeMemory<T>`는 `Initialize`일 때만 생성한다).
- **정리**(UE `Cleanup`·`CleanupNodes`, 같은 순서): `CleanupMemory(owner, memory, reason)`. `Destroy`면 그 기록의 persistent memory를 놓고, `StoreSubtree`면 instance memory를 persistent에 복사한다. `RemoveAllInstances`는 stack이 있으면 `StopTree(Forced)` 뒤 남은 기록마다 persistent memory로 `Cleanup(Destroy)`를 부르고 기록을 비운다(UE).
- **composite memory(AID17)**: UE `FBTCompositeMemory { int8 CurrentChild; int8 OverrideChild; }`는 composite instance memory 앞부분이다(파생 memory가 상속). Rocks는 composite special memory `BtCompositeMemory { int16 currentChild; int16 overrideChild; }`로 둔다. 파생 composite의 instance memory는 자기 형식만 쓴다. 가지 수 상한 255(3.7절 3)를 담으려고 `int16`이다. `BtRuntimeComposite::SpecialMemorySize`가 이것을 알리고(3.7절 7 배치를 그대로 쓴다) `CompositeMemory(search)`로 읽는다.

### 4.8 보조 노드·Tick 일정

- **`OnTick`**(UE `TickComponent` 그대로):
  1. `nextTickDeltaTime_ -= delta`. 아직 남았으면 누적하고 남은 시간으로 `ScheduleNextTick` 뒤 돌아간다. 아니면 누적 시간을 이번 delta로 쓰고 끝에 0으로 되돌린다.
  2. 메시지 처리(`BrainComponent::ProcessMessages` — 4.10절, 처리한 메시지가 있으면 "한 일 있음").
  3. `ChangingTopologyActions`를 suspend한 범위에서 instance마다 활성 보조 노드 Tick(`TickNode` 계열 — 아래).
  4. `TrackPendingLatentAborts`(4.6절).
  5. 흐름 갱신 요청이 있으면 `ProcessExecutionRequest`, 다음 필요 시간을 끄고(`BtDisableTick`) 보조 노드 시간을 다시 모은다.
  6. 실행 중이고 멈춤이 아니면 같은 suspend 범위에서 활성 task Tick(활성·중단 중), 아래 instance가 중단 중이면 그것도 Tick(UE).
  7. 다시 모으기면 활성 보조 노드마다 `NextNeededDeltaTime` 최솟값. `ScheduleNextTick(다음 필요 시간)`.
- **`ScheduleNextTick(t)`**(UE): `nextTickDeltaTime_ = t`, 흐름 갱신 요청이면 0. `BtDisableTick`이면 Tick을 끄고(`SetTickEnabled(false)`), 아니면 켜고 간격을 둔다(`World::SetTickInterval` — UE `SetComponentTickIntervalAndCooldown`, 처음 Tick 전 0은 아주 작은 값 `BtForceTickInterval`). World 밖이면 값만 둔다.
- **보조 노드 Tick**(UE `WrappedTickNode`): `notifyTick`이 꺼졌으면 할 일이 없다. tick 간격이면 special memory의 남은 시간에서 delta를 빼고 누적, 0 이하면 누적 시간으로 `TickNode`·0으로 되돌림, 다음 필요 시간을 남은 시간으로 줄인다. 아니면 매번 `TickNode`, 다음 필요 시간 0. task Tick(UE `WrappedTickTask`)도 같다.
- **service**(UE `UBTService`): `TickNode` 기본은 `ScheduleNextTick`(다음 간격 = `[max(0, interval - deviation), interval + deviation)`의 난수)다. 파생이 override하면 기반을 불러야 간격이 이어진다(UE `Super::TickNode`와 같다). `NotifyParentActivation(search)`: tick 간격이면 남은 시간(`restartTimerOnEachActivation`면 0)이 0 이하일 때 다음 간격을 정하고, `notifyOnSearch`면 `OnSearchStart`, `callTickOnSearchStart`면 `TickNode(owner, memory, 0)`.
- **난수**: 간격 편차는 component의 `RandomStream`이다(기본 seed는 이름 있는 상수 `DefaultBehaviorTreeRandomSeed`, `SetRandomSeed`로 바꾼다 — 시험이 정한다). UE는 전역 `FMath::FRandRange`다(4.12절).

### 4.9 branch action 미루기

UE `SuspendBranchActions`·`ResumeBranchActions`·`FBTSuspendBranchActionsScoped` 그대로다. suspend는 다시 들어갈 수 없다(계약 위반 — 디버그 검사). suspend 중 미룰 수 있는 요청은 대기열(`pendingBranchActions_` — 노드·결과·action)에 넣고, resume이 빌 때까지 꺼내 처리한다(처리 중 새로 쌓인 것도). 처리 규칙은 UE와 같다(decorator action은 그 decorator가 아직 활성일 때만 — AI2c, `ActiveNodeEvaluate`는 활성 노드가 같을 때만, `SubTreeEvaluate`는 활성 instance 뿌리가 같을 때만). 대기열 넣기의 할당 실패는 Error 로그 `Behavior tree ({Asset}) can't queue branch action {Action}: {Error}` 뒤 그 요청을 버린다(4.11절).

- **탐색 콜백(AID111 — 14.13절)**: 탐색 중 decorator의 조건·통지와 service의 탐색 시작을 부르는 동안은 `ChangingTopologyActions`도 미룬다. suspend 범위와 달리 범위가 끝날 때 처리하지 않는다. `ProcessExecutionRequest`와 `ProcessPendingInitialize`가 끝난 뒤, 그 밖이면 다음 Tick에 처리한다.

### 4.10 AI 메시지(Gameplay)

UE `FAIMessage`·`FAIMessageObserver`는 `UBrainComponent`(AIModule)에 있다. Rocks `BrainComponent`는 Gameplay(CR39)에 있으므로 메시지도 Gameplay에 둔다(AID18). 경로 추종 컴포넌트(Gameplay)가 이동 끝 메시지를 보내기 때문이기도 하다.

- **`AiMessage`**(`Gameplay/Ai/AiMessage.h`, UE `FAIMessage`): `Name messageName`, `ObjectHandle sender`, `AiRequestId requestId`(기본 무효), `AiMessageStatus status { Failure, Success }`(기본 Success), `uint8 messageFlags`, `SetFlag`·`ClearFlag`·`HasFlag`. 이름 상수 `AiMessageNames::MoveFinished`("MoveFinished")·`RepathFailed`("RepathFailed")·`QueryFinished`("QueryFinished")(UE `UBrainComponent::AIMessage_*`).
- **보내기**(UE `FAIMessage::Send`·`Broadcast`): `SendAiMessage(World&, ObjectHandle target, const AiMessage&)` — target이 `BrainComponent`면 그것, `AiController`면 그 `Brain()`, Pawn이면 그 Controller가 `AiController`일 때 그 brain이다. brain이 없으면 할 일이 없다(UE). `BroadcastAiMessage(World&, const AiMessage&)` — World의 모든 Controller에 보낸다.
- **`BrainComponent` 메시지 몫**(UE `UBrainComponent`): virtual `HandleMessage(const AiMessage&)`(기본은 처리 대기열에 넣는다, 할당 실패는 Error 로그 `Brain can't queue AI message ({Message}): {Error}` 뒤 버린다), `RegisterMessageObserver(Name, AiRequestId filter, AiMessageObserver) → Result<AiMessageObserverHandle>`(filter가 무효면 id를 보지 않는다 — UE `bFilterByID`), `UnregisterMessageObserver(handle)`, protected `ProcessMessages() → bool`(대기열 메시지를 순서대로 관찰자에 보내고 비운다. 처리 중 넣은 메시지는 다음 처리다. 처리 중 해제한 관찰자는 그 뒤 부르지 않는다 — UE는 관찰자 handle 수명으로 같은 효과). 관찰자 형식 `AiMessageObserver = Delegate<void(BrainComponent&, const AiMessage&)>`, 맞는지는 이름 같음과(filter가 있으면) `requestId.IsEquivalent(filter)`다(UE `IsEquivalent` — Invalid는 맞지 않는다).
  - UE `UBrainComponent`는 Tick에서 처리한다. Rocks `BrainComponent`는 Tick하지 않으므로 파생의 Tick이 `ProcessMessages`를 부른다(BT는 4.8절 2). `BehaviorTreeComponent::HandleMessage`는 기반을 부른 뒤 `ScheduleNextTick(0)`이다(UE).
- **BT task 관찰자**(UE `TaskMessageObservers`): `RegisterMessageObserver(task, message[, id])`는 위치 `{stack 마지막 instance, task 실행 순번}`과 함께 brain 관찰자를 등록한다. 관찰자는 받으면 task가 든 instance의 memory로 `OnMessage(owner, memory, name, requestId, 성공)`을 부른다(instance가 없으면 Warning `Behavior tree ({Asset}) task ({Node}) got a message outside the instance stack`). `UnregisterMessageObserversFrom(task)`는 그 위치의 관찰자를 모두 푼다.
- **경로 추종**(UE `OnPathFinished`): `PathFollowingComponent::OnPathFinished`가 `requestFinished` 알림 뒤 주인 Controller에 `AiMessage{MoveFinished, sender = 경로 추종 컴포넌트, requestId = 끝난 요청, status = 성공 여부, flags = 결과 flag 하위 8 bit}`를 보낸다.

### 4.11 실행 중 할당 실패

실행 콜백은 `Result`를 돌려줄 곳이 없다. 그래서 탐색 중 할당이 없게 미리 잡는다.

- push 때 잡는다: 활성 보조 노드 목록(template 보조 노드 수), 대기열(묶음의 보조 노드 수 합 — `AddUniqueUpdate`는 노드마다 한 항목), instance 알림·stack(AI2b는 1), instance memory·persistent memory. 실패는 시작 실패다(4.4절).
- 미리 잡을 수 없는 것: branch action 대기열(4.9절)·메시지 대기열(4.10절)은 Error 로그 뒤 그 요청을 버린다. 메시지 관찰자 등록은 `Result`다(task는 실패를 `FinishLatentTask(Failed)` 등으로 다룬다).
- 탐색 중 잡은 용량을 넘으면 계약 위반이다(디버그 검사, release는 Error 로그 `Behavior tree ({Asset}) search update list is full` 뒤 그 갱신을 버린다).

### 4.12 UE와 다른 점

| 번호 | UE | Rocks | 까닭 |
|---|---|---|---|
| 1 | `StartTree(UBehaviorTree&)`가 관리자로 template을 만든다 | `StartTree(template 묶음)` — 에셋 범위에서 만든 묶음을 받는다(관리자·기본 트리 에셋은 AI2d) | World 객체는 에셋을 Borrow 밖에서 쥐지 않는다(1.3절) |
| 2 | 시작 실패(blackboard 맞지 않음 등)는 로그 뒤 계속 | `Result` 오류와 Error 로그 | 조용한 실패 금지 |
| 3 | `FBehaviorTreeSearchData::NextSearchId` 전역 정적 | component마다 센다 | 전역 가변 상태를 두지 않는다. 쓰는 곳(디버거·노드)은 같은 component 안에서만 비교한다 |
| 4 | service 간격 편차는 전역 `FRandRange` | component `RandomStream`(seed 지정 가능) | 결정적 시험·재현 |
| 5 | composite memory는 instance memory 앞(`int8` 자식 번호) | special memory `int16`(AID17) | 파생 memory 상속이 필요 없고 가지 255를 담는다 |
| 6 | node memory 형식 제약 없음(byte 복사는 같음) | trivially copyable `static_assert`(AID16) | byte 복사 되돌림에서 소유 자원이 깨지지 않게 막는다 |
| 7 | 메시지 관찰자 handle 수명(`TSharedPtr`) | 번호 handle과 명시 해제 | Rocks 관찰자 관례(blackboard 2.5절과 같다) |
| 8 | 실행 중 배열 증가(할당 실패 없음) | 미리 잡고, 못 잡는 것은 Error 로그 뒤 버림(4.11절) | 할당 실패를 숨기지 않는다 |
| 9 | 메시지는 `UBrainComponent::TickComponent`가 처리 | 파생 Tick이 `ProcessMessages`를 부른다 | `BrainComponent`는 Tick하지 않는다(CR39) |
| 10 | `currentFrameDeltaTime_`는 World frame delta(`GetDeltaSeconds`) | 이번 component Tick의 delta(개정 8) | Rocks World에는 frame delta 조회가 없다. 쓰는 곳(새 보조 노드·task service의 첫 Tick)은 매 frame Tick 중에 불린다 |
| 11 | `StartTree`는 지금 트리를 멈춘 뒤 `PushInstance`에서 blackboard를 보고, 맞지 않으면 멈춘 채로 끝난다 | 멈추기 전에 본다: 맞지 않으면 Error·`InvalidArgument`이고 지금 트리는 그대로 돈다(개정 8) | 실패한 호출이 상태를 바꾸지 않는다. push 때 검사(UE 자리)도 남는다(하위 트리 — AI2d) |

### 4.13 시험(AI2b)

새 파일 `Ai/Tests/BehaviorTreeExecutionTests.cpp`(World·Actor·`BehaviorTreeComponent`·`BlackboardComponent`, 고정 delta의 World Tick). fixture 모듈 `AiTestFixtures`를 넓힌다: 호출 기록(`TestEventLog` — 노드 이름·사건 종류: 실행·중단·Tick·활성·비활성·memory 초기화·정리·메시지), 조종 값(`TestControl` — 노드 이름별 task 결과·latent 여부·중단 결과·decorator 조건, 시험이 실행 중 바꾼다). fixture 노드는 `ROCKS_NATIVE()` 포인터 칸으로 둘을 본다(3.9절 `liveCounter`와 같다).

| 시험 | 내용 |
|---|---|
| `BehaviorTreeRun_SelectorSequence` | Selector·Sequence의 자식 고르기와 결과 전달(성공·실패), 단일 실행 끝(정지)과 반복(뿌리부터 다시) |
| `BehaviorTreeRun_DecoratorLogic` | decorator 조건·반전, 연산 없음(And), And·Or·Not 중첩과 고정 결과 뒤 건너뜀, 실패 활성 알림 |
| `BehaviorTreeRun_LatentTask` | `InProgress` task와 Tick(`notifyTick`·tick 간격), `FinishLatentTask` 뒤 다음 탐색, `notifyTaskFinished` |
| `BehaviorTreeRun_AbortAndLatentAbort` | `RestartTree(ForceReevaluateRootNode)`·`StopTree(Safe)`의 중단, latent 중단 대기와 `FinishLatentAbort` 뒤 정지·재탐색, `StopTree(Forced)` |
| `BehaviorTreeRun_AuxiliaryNodes` | composite·task service의 활성·비활성 순서, 간격과 편차(seed 고정), `callTickOnSearchStart`·`restartTimerOnEachActivation`, 반복 실행의 뿌리 service 유지, 관찰 decorator(Self·LowerPriority)의 활성 목록, `applyDecoratorScope` |
| `BehaviorTreeRun_NodeMemory` | 초기화·정리 순서와 이유, 탐색 되돌림(`IgnoreRestartSelf`·`searchEnd`)에서 memory 복원, 정지 때 모든 정리, 누수 없음 |
| `BehaviorTreeRun_StartStopErrors` | null 묶음·맞지 않는 blackboard의 오류와 로그, 같은 트리 다시 시작 무시, 다른 트리로 교체(뿌리 없는 요청 트리는 만들기가 거절한다 — 3.7절. 실행할 수 없는 하위 template은 AI2d 시험) |
| `BehaviorTreeRun_TickSchedule` | 할 일 없으면 Tick 꺼짐, 요청 뒤 다음 Tick 탐색, service 간격만큼 Tick 간격 |
| `BehaviorTreeRun_BranchActionsDeferred` | task 실행 중 `StopTree`·`RequestExecution(결과)`가 resume 뒤 처리 |
| `AiMessage_ObserversAndBehaviorTree` | 보내기 대상(brain·AiController·Pawn), 이름·id filter, 처리 중 해제, task `WaitForMessage`와 기본 `OnMessage`(Active → 끝, Aborting → 중단 끝) |
| `PathFollowing_MoveFinishedMessage`(Gameplay `PathFollowingTests.cpp`, 개정 8) | 경로 추종 끝의 `MoveFinished`(보낸 쪽·요청 id·성공 여부·결과 flag 하위 8 bit)가 주인 Controller의 brain에 간다 — Ai 시험은 Gameplay 시험 Pawn·이동을 다시 만들지 않는다 |

### 4.14 구현 세부(개정 8)

AI2b 구현에서 정한 세부다.

- **instance**: `BtInstance`·`BtInstanceId`는 묶음 안 번호 대신 template 포인터 `tree`(`const BehaviorTreeTemplate*`)를 쥔다(묶음이 살아 있는 동안 — component가 묶음 `SharedPtr`를 쥔다). instance stack을 줄일 때는 `TryRemoveAt`이다(`BtInstance`는 기본 생성자가 없다 — 실패는 계약 위반 assert).
- **node memory 도우미**: `BtNodeMemory<T>::Initialize(memory, reason)`만 둔다(정리는 trivially destructible이라 할 일이 없다 — 4.7절). 실행 노드 도우미 `OwnerTemplate()`·`SpecialMemoryFrom(memory)`·`ParentNode()`를 둔다.
- **메시지 이름**: `AiMessageNames`는 `StringView` 상수이고 Name은 World 이름 pool에서 intern한다(4.10절 — 경로 추종도 같다).
- **오류·로그**: 대기열 용량을 넘은 탐색 갱신은 Error 로그 뒤 버린다(4.11절). 캐시한 blackboard component를 빌릴 수 없으면 Warning `Behavior tree ({Asset}) can't read its blackboard component: {Error}` 뒤 캐시를 비우고 검사를 건너뛴다(UE 약한 참조가 비면 검사하지 않는 것과 같은 결과를 로그와 함께). 빈 stack에서 task 메시지 관찰 등록은 Error `Behavior tree task ({Node}) can't wait for a message outside the instance stack`과 `InvalidArgument`다. `ProcessPendingInitialize`는 push 실패를 `Result`로 돌려준다(`StartTree`가 그대로 돌려준다).
- **앞당긴 것**: `IsExecutingBranch`(AI2c 예정)는 높은 우선순위 요청의 decorator 검사(4.5절)가 쓰므로 AI2b에 둔다. `DescribeActiveTasks`는 활성 task 이름만 붙인다(UE `GetActiveNode()->GetNodeName()`).
- **단일 실행 끝의 비활성 알림**: UE처럼 `OnTreeFinished`(단일 실행)는 활성 노드를 남긴 채 `StopTree(Safe)`를 부르므로, 끝난 task의 가지 decorator는 `OnNodeDeactivation`을 한 번 더(`Aborted`) 받는다. 고치지 않는다(UE와 같은 동작 — 시험이 기록한다).
- **시험 fixture**(4.13절): `TestEventLog`(노드 이름 + 사건 기호 — `TestEventSymbols` `"!xtfm+-~sadp?ic"`, mask로 고른 줄 `Describe`), `TestControl`(노드 이름별 `TestNodeControl` — task 결과·중단 결과·조건·메시지 대기(latent 중단에서도)·Tick에서 끝냄·tick 간격·실행 중 `StopTree`·`RequestExecution`), `TestNodeHooks`(기록·조종 칸과 notify 표지 bit). 에셋 노드는 `ROCKS_PROPERTY uint32 notify`(bit `TestNotify*` — 실행 노드의 notify 표지)와 `ROCKS_NATIVE` 포인터 칸 `eventLog`·`control`을 가진다. memory가 4 byte 이상인 시험 task는 `ExecuteTask` 수를, decorator는 조건 계산 수를 memory 앞 칸에 세어 탐색 되돌림 복원을 본다. `TestComposite`는 Sequence처럼 자식을 고른다. 시험 공용 환경(`TreeEnv`·`TreeLogs`)은 `Ai/Tests/BehaviorTreeTestSupport.h`(모듈 타입 등록은 `.cpp`)다.

### 4.15 리뷰 반영(2026-12-14)

밀린 단계 리뷰(AI2)에서 고친 것과 주의다(개정 31).

- **주인 파괴 대기**: `RequestExecution` 본체는 주인 Actor가 파괴 대기(`World::IsPendingDestroy`)면 바로 돌아간다(UE `IsPendingKillPending` — `BehaviorTreeComponent.cpp:1163`). 같은 프레임의 decorator 관찰·task 끝 요청이 탐색·task 실행을 한 번 더 하지 않는다.
- **`RestartTree(CompleteRestart)` 주의**: UE 순서 그대로 `ProcessPendingInitialize` 뒤 `StopTree(Safe)`라, latent 중단이 없으면 새로 시작한 트리를 곧바로 멈춘 채 끝난다(UE도 같다). 처음부터 다시 돌리려면 `StartTree`를 다시 부른다.
- **`ApplySearchUpdates` 전제**: 적용 중 update·instance 참조를 보조 노드 콜백 너머로 쥔다. 콜백 중 branch action은 미뤄지고(4.9절) 목록 용량은 미리 잡으므로 안전하다. 콜백이 instance stack·대기열을 바로 바꾸는 길을 더하면 참조를 다시 얻어야 한다(코드 주석).
- **공유 실행 노드의 관찰자 owner**는 8장의 주의(같은 하위 트리가 stack에 두 번이면 한쪽 `OnCeaseRelevant`가 둘 다 푼다 — UE와 같다)를 따른다.

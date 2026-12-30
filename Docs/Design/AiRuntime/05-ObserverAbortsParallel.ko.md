# AI 런타임 — 5. decorator 관찰자 중단·병렬 task(AI2c)

[목차](README.ko.md)

## 5. decorator 관찰자 중단·병렬 task(AI2c)

UE 원본: `AI/Private/BehaviorTree/BehaviorTreeComponent.cpp`(`RequestBranchEvaluation(UBTDecorator)`·`EvaluateBranch`·`RequestBranchActivation`·`ActivateBranch`·`RequestBranchDeactivation`·`DeactivateBranch`·`RequestUnregisterAuxNodesInBranch`·`CalculateRelativePriority`·`ResumeBranchActions`의 decorator action·`GetTaskStatus`·`RegisterParallelTask`·`UnregisterParallelTask`·`HasActiveLatentAborts`·`ApplySearchUpdatesImpl`의 task 갱신·`StopTree`·`TickComponent`의 병렬 task·`DescribeActiveTasks`), `AI/Private/BehaviorTree/BehaviorTreeTypes.cpp`(`FBehaviorTreeInstance::AddToParallelTasks`·`RemoveParallelTaskAt`·`MarkParallelTaskAsAbortingAt`·`ExecuteOnEachParallelTask`·`HasActiveNode`), `AI/Private/BehaviorTree/BTDecorator.cpp`(`ConditionalFlowAbort`), `AI/Classes/BehaviorTree/Composites/BTComposite_SimpleParallel.h`·`AI/Private/BehaviorTree/Composites/BTComposite_SimpleParallel.cpp`.

### 5.1 범위

AI2c는 AI2b 실행기(4장)에 조건 변화로 실행을 요청하는 길과 병렬 task를 더한다. 4장의 "AI2c로 미루는 것"·"병렬 task는 AI2c" 표시는 이 장이 채운다.

- **넣는 것**: decorator 중단 요청(평가·활성·비활성 — 5.3절), `BtRuntimeDecorator::ConditionalFlowAbort`(5.3절), `CalculateRelativePriority`(5.3절), branch action 대기열의 decorator action(5.4절), 병렬 task 목록과 등록·해제·대기열 갱신·상태·중단·Tick·설명(5.5절), `BtSimpleParallel` 에셋·실행 노드(5.6절), composite 자식 검사(5.6절).
- **AI2b에 이미 있는 것**: 실행 요청 본체의 decorator 쪽 처리(미룬 비활성 가지 안 요청 버림, 논리 연산 가지의 허락 무시 — 4.5절), `IsExecutingBranch`(4.14절 — AI2c에서 public으로), `ignoreRestartSelf`, `applyDecoratorScope`(composite 비활성 때 범위 보조 노드 해제), 관찰 decorator의 활성 목록 넣고 빼기.
- **AI2d 이후**: 하위 트리 instance push(병렬 main task 아래 push 금지 `CanPushSubtree`는 여기서 정하고 AI2d가 부른다), blackboard 관찰 decorator(`BtDecoratorBlackboard` 등 표준 노드 — AI3)가 `ConditionalFlowAbort`를 부르는 쪽.

### 5.2 형식

`Ai/BehaviorTree/BehaviorTreeTypes.h`에 더한다.

| Rocks | UE | 값 |
|---|---|---|
| `BtDecoratorAbortRequest` | `EBTDecoratorAbortRequest` | `ConditionResultChanged`(조건 결과가 바뀔 때만), `ConditionPassing`(통과하면 실행 중이어도 요청) |
| `BtNodeRelativePriority` | `EBTNodeRelativePriority` | `Lower`, `Same`, `Higher` |
| `BtParallelMode`(ROCKS_ENUM) | `EBTParallelMode` | `AbortBackground`(main task가 끝나면 배경 트리를 바로 중단), `WaitForBackground`(배경 트리가 끝나기를 기다림) |

`Ai/BehaviorTree/Runtime/` 아래:

- **`BtParallelTask { const BtRuntimeTask* taskNode; BtTaskStatus status; }`**(UE `FBehaviorTreeParallelTask`). 같음 비교는 task 포인터다.
- **`BtInstance`에 더한다**(UE `FBehaviorTreeInstance`): `parallelTasks`(`Array<BtParallelTask>`), `ParallelTasks()`(view), `AddToParallelTasks(task, status) → bool`, `RemoveParallelTaskAt(index)`, `MarkParallelTaskAsAbortingAt(index)`, 순회 `ForEachParallelTask(callback)`(UE `ExecuteOnEachParallelTask`: 번호로 돌고, 콜백이 지금 항목을 지웠으면 번호를 하나 물린다. 순회 중 더하기와 지금 항목이 아닌 항목 지우기는 계약 위반 — 디버그 검사). `HasActiveNode(executionIndex)`는 UE처럼 활성 노드 → 병렬 task(`Active`일 때만 참) → 활성 보조 노드 순으로 본다.
- **`BtParallelMemory`**(UE `FBTParallelMemory` — `BtSimpleParallel` instance memory, trivially copyable): `int32 lastSearchId`, `BtNodeResult mainTaskResult`, `bool mainTaskIsActive`, `bool forceBackgroundTree`, `bool repeatMainTask`. composite 기반 몫(지금·override 자식)은 special memory다(AID17 — UE처럼 기반 struct를 상속하지 않는다).
- **`BtRuntimeComposite`에 더한다**: 표지 `usesParallelTask_`(protected — 자식 task를 병렬로 등록하는 composite가 생성자에서 켠다, 5.5절 용량), virtual `CheckChildren(StringView assetName) const → Result<void>`(5.6절, 기본 성공), `SetChildOverride`를 virtual로(UE virtual — `BtSimpleParallel`이 덮는다), `NotifyDecoratorsOnDeactivation`을 protected로(파생이 탐색 밖 알림에 쓴다 — 5.6절), 도우미 `RequestDelayedExecution(owner, lastResult)`(UE — `owner.RequestExecution(lastResult)`).

### 5.3 decorator 중단 요청

`BehaviorTreeComponent`에 더한다(public — 표준 decorator·사용자 decorator가 부른다). 이름과 순서는 UE와 같다.

| 함수 | UE | 뜻 |
|---|---|---|
| `RequestBranchEvaluation(const BtRuntimeDecorator&)` | 같은 이름 | `DecoratorEvaluate`가 suspend면 대기열, 아니면 `EvaluateBranch(decorator)` |
| `RequestBranchActivation(const BtRuntimeDecorator&, bool requestEvenIfExecuting)` | 같은 이름 | `DecoratorActivate`가 suspend면 대기열(`DecoratorActivateEvenIfExecuting`·`IfNotExecuting`), 아니면 `ActivateBranch` |
| `RequestBranchDeactivation(const BtRuntimeDecorator&)` | 같은 이름 | `DecoratorDeactivate`가 suspend면 대기열, 아니면 `DeactivateBranch` |
| `RequestUnregisterAuxNodesInBranch(const BtRuntimeComposite&)` | 같은 이름 | `UnregisterAuxNodes`가 suspend면 대기열, 아니면 `UnregisterAuxNodesInBranch(node, 바로 적용)` |
| `CalculateRelativePriority(const BtRuntimeNode& a, const BtRuntimeNode& b) → BtNodeRelativePriority` | 같은 이름 | 같은 노드면 `Same`. 같은 instance면 실행 순번이 작은 쪽이 `Higher`. 다른 instance면 둘 다 stack에 있을 때 instance 번호가 작은 쪽이 `Higher`, 하나만 있으면 있는 쪽이 `Higher`(a가 없으면 `Lower`) |
| `IsExecutingBranch(const BtRuntimeNode&, int32 childIndex) → bool` | 같은 이름 | AI2b의 것을 public으로 |

private(UE 같은 이름):

- **`EvaluateBranch(decorator)`**: 중단 모드가 `None`이면 할 일이 없다. 부모 composite가 든 instance가 없으면 할 일이 없다. 마지막 instance가 `ActiveTask`이고 `CalculateRelativePriority(decorator, 활성 task)`가 `Lower`면 Error 로그 `Behavior tree ({Asset}) decorator ({Node}) requesting restart has lower priority than current task ({Task})` 뒤 계속한다(UE `ensure` — 5.7절 1). `Both`는 `IsExecutingBranch(decorator, 가지 번호)`면 `Self`, 아니면 `LowerPriority`로 본다. `RequestExecution(부모, instance, decorator, 가지 번호, Self면 Failed 아니면 Aborted)`.
- **`ActivateBranch(decorator, forceEvenIfExecuting)`**: decorator가 든 instance가 없으면 할 일이 없다. 실행 중인 가지가 아니면 `EvaluateBranch(decorator)`. 실행 중이면 `forceEvenIfExecuting`이거나 중단 대기(`IsAbortPending`)거나 지금 요청이 이 가지 뿌리를 비활성으로 하는 것(`executionRequest_.continueWithResult == Failed`이고 `searchStart == {instance, decorator 실행 순번}`)일 때 `RequestExecution(부모, instance, decorator, 가지 번호, Aborted)`(가지를 처음부터 다시).
- **`DeactivateBranch(decorator)`**: 실행 중인 가지면 `EvaluateBranch(decorator)`. 아니면 부모와 가지 번호가 맞는지 보고(맞지 않으면 Error 로그 `Behavior tree ({Asset}) decorator ({Node}) has no parent or is not a valid child` — 5.7절 2), 중단 대기면 `RequestExecution(부모, instance, decorator, -1, Aborted)`(부모의 모든 자식을 다시 본다 — UE), 가지 노드가 composite면 그 가지의 보조 노드를 뺀다(`UnregisterAuxNodes`가 suspend면 대기열, 아니면 바로).

**`BtRuntimeDecorator::ConditionalFlowAbort(BehaviorTreeComponent& owner, BtDecoratorAbortRequest request) const`**(UE): 중단 모드 `None`이면 할 일이 없다. 부모 composite가 든 instance가 없으면 할 일이 없다(뿌리 decorator 포함). 그 instance의 memory로 `WrappedCanExecute`를 보고 통과하지 않으면 `RequestBranchDeactivation`, 통과하면 `RequestBranchActivation(request == ConditionPassing)`이다. 관찰 decorator(blackboard key 관찰·Tick 검사)가 조건이 바뀌었을 때 부른다.

### 5.4 branch action 대기열의 decorator action

`ResumeBranchActions`(4.9절)에 UE 처리를 더한다: `DecoratorEvaluate`·`DecoratorActivate*`·`DecoratorDeactivate`는 그 decorator가 아직 활성 보조 노드일 때만(`IsAuxNodeActive` — 모든 instance) 각각 `EvaluateBranch`·`ActivateBranch(EvenIfExecuting인지)`·`DeactivateBranch`를 부르고, 아니면 건너뛴다. `UnregisterAuxNodes` 항목은 AI2b와 같다(`UnregisterAuxNodesInBranch(node, 바로)`).

### 5.5 병렬 task

composite가 자식 task를 "배경에서 계속 도는 task"로 등록한다. 등록한 task는 활성 노드가 아니어도 Tick·메시지·중단을 받고, 실행기는 그동안 다른 가지(배경 트리)를 탐색·실행한다.

- **`RegisterParallelTask(const BtRuntimeTask&)`**(public, UE): 활성 instance 목록에 `Active`로 더한다. 그 task가 활성 노드면 `InactiveTask`로 바꾼다(배경 트리를 시작할 수 있게).
- **`UnregisterParallelTask(const BtRuntimeTask&, uint16 instanceIndex)`**(public, UE): 그 instance 목록을 뒤에서부터 보고 같은 task 항목 하나를 지운다(상태를 보지 않는다 — UE).
- **대기열 갱신**(UE `ApplySearchUpdatesImpl`): `BtSearchUpdate::taskNode` 항목을 적용한다. 활성 여부는 목록에 그 task가 `Active`로 있는지다. 건너뜀 규칙은 보조 노드와 같다(Remove인데 활성 아님, Add인데 활성이거나 새 활성 노드보다 뒤). Remove는 그 task의 메시지 관찰을 풀고 `AbortTask`, 그 뒤 항목이 아직 같은 자리에 있으면(`AbortTask` 안에서 `FinishLatentAbort`로 지워졌을 수 있다) `InProgress`일 때 `Aborting`으로 표시하고 latent 중단 대기를 켠 뒤 `OnTaskFinished(task, 결과)`다. Add는 목록에 `Active`로 더한다. task 갱신은 `postUpdate`가 아니다(UE).
- **상태**(UE `GetTaskStatus`): task가 든 instance의 병렬 목록을 먼저 보고(있으면 그 상태), 없으면 AI2b 규칙(활성 노드)이다.
- **latent 중단**(UE `HasActiveLatentAborts`): 마지막 instance 활성 노드가 `AbortingTask`이거나 어느 instance든 병렬 항목이 `Aborting`이면 참이다. `TrackNewLatentAborts`·`TrackPendingLatentAborts`(4.6절)는 이것을 쓴다.
- **정지**(UE `StopTree`): instance마다 보조 노드 정리 뒤, `Active` 병렬 task마다 메시지 관찰 해제 → `AbortTask` → `InProgress`면 항목이 아직 같은 자리일 때 `Aborting` 표시와 대기 켬(지워졌으면 Warning `Behavior tree ({Asset}) parallel task ({Node}) was unregistered before completing its abort`) → `OnTaskFinished(task, 결과)`. 순회는 `ForEachParallelTask`다(`OnTaskFinished`가 항목을 지운다).
- **Tick**(UE `TickComponent`): 활성 task Tick 앞에 instance 순서대로 병렬 항목마다(상태와 상관없이 — UE) `WrappedTickTask`를 부른다. 다음 필요 시간을 함께 줄인다. 같은 suspend 범위(`ChangingTopologyActions`) 안이다.
- **설명**(UE `DescribeActiveTasks`): 활성 task 이름 뒤에 `Active` 병렬 task 이름을 ` (A, B)` 꼴로 붙인다.
- **용량**(4.11절): 실행기는 push 때 template의 `usesParallelTask_` composite 수(병렬 칸)를 센다. push 때 instance 병렬 목록은 칸마다 2(`Active` 하나와 끝나기를 기다리는 `Aborting` 하나), 탐색 대기열은 보조 노드 수 + 병렬 칸만큼 잡는다. latent 중단을 기다리는 동안은 대기가 처리되지 않으므로(4.6절) 같은 task가 둘을 넘지 않는다. 넘으면 계약 위반이다: Error 로그 `Behavior tree ({Asset}) parallel task list is full ({Node})` 뒤 등록을 버린다(`AddToParallelTasks`가 거짓 — `RegisterParallelTask`는 활성 노드 종류를 바꾸지 않는다).

### 5.6 `BtSimpleParallel`

main task 하나(0번 자식, task)와 배경 트리(1번 자식, composite 또는 task)를 함께 돌리는 composite다(UE `UBTComposite_SimpleParallel`).

- **에셋** `Ai/BehaviorTree/Composites/BtSimpleParallel.h`: `ROCKS_PROPERTY(Edit) BtParallelMode finishMode = AbortBackground`. 생성자에서 `applyDecoratorScope = true`(UE 생성자. UE는 이 칸을 편집기에서 숨긴다 — 5.7절 4). 실행 노드는 `BtRuntimeSimpleParallel`이다.
- **실행 노드** `Ai/BehaviorTree/Runtime/BtRuntimeSimpleParallel.h`: 상수 `BtParallelMainTask = 0`, `BtParallelBackgroundTree = 1`. instance memory `BtParallelMemory`. 표지는 UE `INIT_COMPOSITE_NODE_NOTIFY_FLAGS`가 켜는 것(자식 실행 알림·노드 비활성 알림·decorator 비활성 검사)과 `usesParallelTask_`다. `CanAbortLowerPriority`·`CanAbortSelf`는 거짓이다(그래서 자식 decorator 중단 모드는 template 만들기가 `None`으로 고친다 — 3.7절 4).
- **`NextChild`**(UE `GetNextChildHandler`): 처음이면 main task(결과 기억은 Failed, 반복 표지 내림). main task가 돌거나 배경 강제 표지면 — 다시 시작 대기(`IsRestartPending`)가 아닐 때 — 배경 트리(강제 표지 내림). 반복 표지면 main task(표지 내림). 그 밖은 부모로 돌아간다. 같은 탐색(`searchId`) 안에서 같은 자식을 다시 고르면 무한 반복을 막으려고 `postponeSearch`를 켠다. `lastSearchId`를 지금 탐색 번호로 둔다.
- **`NotifyChildExecution`**(UE): main task 결과만 본다. 결과를 기억한다. `InProgress`이고 그 task 상태가 `Active`면(latent 중단이 `InProgress`를 돌려준 경우는 아니다) main 활성 표지를 켜고 강제 표지를 내린 뒤 `RegisterParallelTask(main)`과 `RequestDelayedExecution(Succeeded)`(배경 트리 탐색). main이 돌던 중에 끝났으면(활성 표지 → 내림) main task 가지 decorator에 비활성 알림을 탐색 밖 search data로 하고(아래), `UnregisterParallelTask(main, 이 composite instance)`, 결과가 `Aborted`가 아니고 반복 표지가 아니며 `AbortBackground`면 `RequestExecution(이 composite, instance, main, 0, 결과)`(배경 트리를 중단하고 이 composite를 끝낸다). main이 바로 `Succeeded`로 끝났고 `WaitForBackground`면 강제 표지를 켜고 `RequestDelayedExecution(Succeeded)`(배경 트리를 한 번 돌린다).
- **`NotifyNodeDeactivation`**(UE): main이 돌지 않으면 결과를 기억한 main 결과로 바꾼다. main task의 Remove 갱신을 대기열에 넣는다(돌고 있으면 5.5절 대기열 갱신이 중단한다).
- **`CanNotifyDecoratorsOnDeactivation`**: main 가지이고 main이 돌면 거짓(배경으로 넘어갈 뿐이다 — main decorator는 task가 끝날 때 알림을 받는다).
- **`CanPushSubtree`**: main 가지가 아니면 참(AI2d가 부른다).
- **`SetChildOverride`**: main 가지면 반복 표지를 켠다. 다른 가지는 무시한다(배경 트리는 이미 반복된다). 기반의 override를 쓰지 않는다(UE).
- **탐색 밖 알림**(UE `FakeSearchData`): component는 용량 0인 search data(`detachedSearch_`)를 하나 가진다. `BtRuntimeComposite::NotifyDecoratorsOnDeactivationOutsideSearch(owner, childIndex, result)`가 그것을 비운 뒤 넘긴다. 병렬 composite 아래 decorator는 중단 모드가 `None`이라 갱신을 넣지 않는다. 넣으면 대기열이 가득 찬 계약 위반(Error 로그 뒤 버림 — 4.11절)이다(UE는 버리는 사본에 넣는다).
- **자식 검사**(`CheckChildren` — template 만들기 4 끝, 자식 연결 뒤): 자식이 없거나 0번 자식이 task가 아니면 Error 로그 `Behavior tree ({Asset}) simple parallel ({Node}) needs a task as its main child`, 자식이 2를 넘으면 `Behavior tree ({Asset}) simple parallel ({Node}) has more than 2 children` 뒤 `InvalidArgument`다. 배경 트리가 없는 것(자식 1)은 허용한다(UE: 배경 탐색이 부모로 돌아가 composite가 끝난다).

### 5.7 UE와 다른 점

| # | UE | Rocks | 까닭 |
|---|---|---|---|
| 1 | `EvaluateBranch`의 낮은 우선순위 요청은 visual log Error와 `ensure` | Error 로그 뒤 계속 | 실행은 UE처럼 계속한다. 대화상자·중단 없이 로그로 알린다 |
| 2 | `DeactivateBranch`의 부모·가지 오류는 `ensureMsgf`와 visual log Error | Error 로그 | 1과 같다 |
| 3 | SimpleParallel 자식 모양은 편집기 graph(핀 둘, main은 task)가 막는다 | template 만들기가 검사한다(5.6절) | 데이터는 편집기 밖에서도 만든다. 실행 중 null task를 막는다 |
| 4 | SimpleParallel `bApplyDecoratorScope`는 생성자에서 켜고 편집기에서 숨긴다 | 에셋 생성자 기본값이 참이고 데이터 값을 쓴다 | 에셋 노드 칸은 리플렉션 데이터다. 편집기(Strata)가 숨기는 것은 클래스 정보로 남긴다 |
| 5 | `FakeSearchData`는 버리는 사본(할당 가능) | 용량 0 search data(할당 없음, 넣으면 계약 위반) | 실행 중 할당을 만들지 않는다(4.11절). 넣을 수 있는 모드는 template 만들기가 없앤다 |
| 6 | 병렬 목록은 필요할 때 자란다 | push 때 칸마다 2를 잡고 넘으면 계약 위반 | 4.11절. 5.5절 상한 |

### 5.8 시험(AI2c)

`Ai/Tests/BehaviorTreeExecutionTests.cpp`에 더하고(AI2b fixture 그대로), template 검사는 `BehaviorTreeTemplateTests.cpp`다. fixture 조종 값에 decorator 중단 요청을 더한다: `flowAbortOnTick`·`flowAbortOnRelevant`(참이면 그 decorator의 `TickNode`·`OnBecomeRelevant`가 `ConditionalFlowAbort(owner, flowAbortRequest)`를 부른다), `flowAbortRequest`. 시험은 조건(`condition`)을 바꾼 뒤 `World::With` 안에서 `ConditionalFlowAbort`를 직접 부르거나 위 조종 값으로 부르게 한다.

| 시험 | 내용 |
|---|---|
| `BehaviorTreeRun_ObserverAbortSelf` | 실행 중 가지의 Self decorator 조건이 거짓이 되면 그 가지 task가 중단되고 다음 가지로, 같은 조건이 참이면 할 일 없음 |
| `BehaviorTreeRun_ObserverAbortLowerPriority` | 낮은 우선순위 task가 도는 중 앞 가지의 LowerPriority decorator 조건이 참이 되면 중단·앞 가지 실행, 조건이 거짓이 되면 그 가지 보조 노드 해제(`DeactivateBranch` — 실행 중이 아닌 가지), latent 중단 대기 중 다시 거짓이 되면 부모 전체 재평가(앞 가지를 실행하지 않는다) |
| `BehaviorTreeRun_ObserverAbortBoth` | Both가 실행 중이면 Self, 아니면 LowerPriority로 움직인다, `ConditionPassing`이면 실행 중인 가지를 처음부터 다시 |
| `BehaviorTreeRun_ObserverAbortDeferred` | suspend 중(`OnBecomeRelevant`) 요청이 resume 뒤(새 task가 실행 중인 가지일 때) 처리, Tick 중 요청은 바로 처리 |
| `BehaviorTreeRun_RelativePriority` | `CalculateRelativePriority`(같음·순번·stack 밖), 낮은 우선순위 decorator의 평가 요청 Error 로그 |
| `BehaviorTreeRun_SimpleParallelAbortBackground` | main latent task와 배경 트리 동시 실행·Tick, `TaskStatus`(병렬 `Active`), 설명 ` (M)`, main 끝 → 배경 중단 → composite 결과는 main 결과 |
| `BehaviorTreeRun_SimpleParallelWaitForBackground` | main이 끝나도 배경 트리가 끝날 때까지, main이 바로 성공하면 배경 트리 한 번, 배경에 실행할 task가 없으면 탐색 미룸(무한 반복 없음) |
| `BehaviorTreeRun_SimpleParallelAbort` | 높은 우선순위 중단·`StopTree`가 main task를 중단(대기열 Remove), main latent 중단은 새 task가 도는 동안 배경 Tick에서 `FinishLatentAbort`로 끝남, main 가지 decorator 비활성 알림 한 번 |
| `BehaviorTreeTemplate_SimpleParallelChecks` | main이 task가 아님·자식 없음·자식 셋의 오류와 로그, 배경 트리 없음 허용, 자식 decorator 중단 모드 고침 Warning, 병렬 칸 표지·`applyDecoratorScope` 기본값 |

### 5.9 구현 세부(개정 10)

AI2c 구현에서 정한 세부다.

- **파일**: 실행 노드 `BtRuntimeSimpleParallel`(상수 `BtParallelMainTask`·`BtParallelBackgroundTree`·`BtParallelMaxChildren`), memory `BtParallelMemory`, 항목 `BtParallelTask`, `ConditionalFlowAbort`는 `Private/BehaviorTree/BtRuntimeDecorator.cpp`, decorator 중단 요청과 병렬 대기열 갱신(`ApplyParallelTaskUpdate`)은 `BehaviorTreeComponentSearch.cpp`, 병렬 등록·해제·상태·정지·Tick·설명은 `BehaviorTreeComponent.cpp`다.
- **병렬 칸 수**: template에 수를 두지 않고 실행기가 push 때 노드를 훑어 센다(보조 노드 수와 같은 방식 — `UsesParallelTask()`).
- **자식 검사 순서**: `CheckChildren`은 template 만들기 끝(memory 배치·이름·view 연결 뒤)에 실행 순번 순으로 부른다. 첫 실패에서 멈춘다.
- **탐색 밖 알림**: `NotifyDecoratorsOnDeactivationOutsideSearch`는 용량 0 search data를 앞뒤로 비운다. component의 `friend class BtRuntimeComposite`로 닿는다.
- **SimpleParallel 설명**: `DescribeRuntimeValues`는 `main task: active`·`main task: not active`와 `, force background tree`다(UE Detailed 값).
- **중단 대기와 새 task**: 대기열 적용 중 병렬 main task가 latent 중단에 들어가도 이미 고른 task는 그 자리에서 실행된다(UE `ProcessPendingExecution`은 시작 때만 중단 대기를 본다). 병렬 task의 중단은 Tick에서 이어 끝난다. 시험(`SimpleParallelAbort`)이 이 순서를 기록한다.
- **시험 fixture**: `TestNodeControl`에 `flowAbortOnTick`·`flowAbortOnRelevant`·`flowAbortRequest`를 더했다. 실행 시험 World 도우미는 `FlowAbort`(decorator 이름으로 `ConditionalFlowAbort`)·`Status`(task 상태)·`ActiveTasksAre`(설명 비교)다.

# AI 런타임 — 6. 하위 트리·일시 정지·자원 잠금·AiController(AI2d)

[목차](README.ko.md)

## 6. 하위 트리·일시 정지·자원 잠금·AiController(AI2d)

UE 원본:
- `AI/Private/BehaviorTree/BehaviorTreeComponent.cpp`: `PushInstance`·`UpdateInstanceId`·`ApplySearchData`의 `DeactivationNotify`·`SetDynamicSubtree`·`ForEachChildTask`·`PauseLogic`·`ResumeLogic`·`StartLogic`·`RemoveAllInstances`.
- `AI/Private/BehaviorTree/Tasks/BTTask_RunBehavior.cpp`·`BTTask_RunBehaviorDynamic.cpp`.
- `AI/Private/BrainComponent.cpp`: `LockResource`·`ClearResourceLock`·`ForceUnlockResource`·`IsResourceLocked`·`RequestLogicRestartOnUnlock`·`ResumeLogic`.
- `AI/Classes/AITypes.h`·`AI/Private/AITypes.cpp`: `EAIRequestPriority`·`FAIResourceLock`. `AI/Classes/AIResourceInterface.h`.
- `AI/Private/AIController.cpp`: `RunBehaviorTree`·`UseBlackboard`·`InitializeBlackboard`·`OnPossess`의 blackboard 몫.
- `AI/Classes/BehaviorTree/BehaviorTreeManager.h`·`AI/Private/BehaviorTree/BehaviorTreeManager.cpp`(`LoadTree` 캐시·`AddActiveComponent`).

### 6.1 범위와 나눔

AI2d는 4장의 "AI2d로 미루는 것"을 채운다. 둘로 나눈다(AID24).

| 단계 | 내용 | 절 |
|---|---|---|
| AI2d1 | 하위 트리 push·pop(`BtTaskRunBehavior`), 동적 하위 트리(`BtTaskRunBehaviorDynamic`·`SetDynamicSubtree`), `PauseLogic`·`ResumeLogic`, 자원 잠금(`AiResourceLock`·`BrainComponent`) | 6.2–6.5 |
| AI2d2 | 기본 트리 에셋 로드와 template 공유(UE `BehaviorTreeManager` 몫), AiController `RunBehaviorTree`·`UseBlackboard`·`InitializeBlackboard`, Possess 때 `SelfActor` | 6.6–6.7 |

- **AI2b에 이미 있는 것**: instance stack 자료와 탐색의 instance 넘나듦(instance 떠날 때 뿌리 비활성·`pendingNotifies`·`activeInstanceIndex_` 내림, `ProcessPendingExecution`의 위 instance 보관 `StoreSubtree`), `KnownInstances` 경로·보관 memory(`UpdateInstanceId`·`CleanupInstance`), `RestoreSubtree` 초기화, `CanPushSubtree` 호출 자리, `SubTreeEvaluate` branch action.
- **AI3 이후**: 경로 추종의 자원 잠금(UE `UPathFollowingComponent::LockResource` — `IAIResourceInterface` 둘째 구현), gameplay task 자원(`UAIResource_Logic` 주장 → brain `Logic` 잠금 — UE `OnGameplayTaskResourcesClaimed`), 스크립트 쪽 잠금(UE `AIBlueprintHelperLibrary` `LockAIResourcesWithAnimation`).

### 6.2 하위 트리 push·pop(AI2d1)

- **`PushInstance(SharedPtr<const BehaviorTreeTemplateSet> templates, BtTemplateIndex index) → bool`**(UE `PushInstance`, public): 묶음 안 template을 새 instance로 올린다. 4.4절 `PushRootInstance`를 대신한다(뿌리 push는 묶음 0번). 검사 순서(UE)와 실패(false):
  1. 범위 밖 번호·null 묶음: Error `Behavior tree ({Asset}) can't push subtree: {Reason}`.
  2. blackboard 호환(4.4절 `IsBlackboardCompatible` — Error).
  3. 실행할 수 없는 template(뿌리 없음 — 3.7절 5): Warning `Behavior tree ({Asset}) can't run subtree ({Subtree}): the tree has no root node`(UE `LoadTree` false).
  4. 부모 허락: 활성 노드의 부모 composite `CanPushSubtree`가 거짓이면 Warning `Behavior tree ({Asset}) can't run subtree ({Subtree}): parent of active node does not allow it ({Node})`(UE 문구 — `BtSimpleParallel` main 가지, 5.6절).
  5. 상한(AID30): stack이 `BtMaxInstanceStackSize`(64)면 Error `Behavior tree ({Asset}) can't run subtree ({Subtree}): instance stack limit ({Limit}) reached`, 새 기록이 필요한데 `knownInstances_`가 `BtMaxKnownInstances`(1024)면 같은 문구의 `known instance limit`.
  6. 할당 실패: 4.11절 Error 문구.
- **instance 기록이 묶음을 쥔다**(AID27): `BtInstanceId`에 `SharedPtr<const BehaviorTreeTemplateSet> templates`를 더한다. 그 묶음의 template을 쓰는 instance가 stack에 있거나 보관 memory가 남은 동안 묶음이 산다(동적 하위 트리는 다른 묶음이다). 같은 기록 판정은 지금처럼 template 포인터와 경로다(같은 에셋을 다른 묶음으로 만들면 다른 기록 — UE는 에셋 포인터).
- **하위 트리 노드 찾기**: 하위 트리 task는 자기 instance 기록의 묶음에서 번호로 template을 찾는다(`SubtreeTemplatesOf(instanceIndex) → const SharedPtr<…>&` — component 도우미).
- **`BtRuntimeRunBehavior::ExecuteTask`**(UE): 번호가 비면 Error `Behavior tree ({Asset}) task ({Node}) is missing its behavior asset`(UE `'%s' is missing BehaviorAsset!`) 뒤 `Failed`. push가 되면 새 instance의 `deactivationNotify`를 자기로 두고 `InProgress`, 아니면 `Failed`. `AbortTask`는 기본(바로 `Aborted` — 하위 instance는 탐색이 뺀다).
- **instance 끝 알림**(UE `DeactivationNotify`): `BtInstance::deactivationNotify`(`const BtRuntimeTask*`). `ApplySearchData`가 맨 처음에 `pendingNotifies`를 순서대로 보낸다: stack에 있는 instance이고 알림 task가 있으면 `task.OnTaskFinished(owner, 그 task memory, result)`(UE가 부르는 것은 hook `OnTaskFinished`다 — 결과 전달은 탐색이 부모 composite로 한다). 두 하위 트리 실행 노드는 hook을 비워 두므로 보이는 동작은 없다(UE와 같다).
- **설명**: `DescribeActiveTrees`는 stack 순서로 template 이름을 `, `로 잇는다(4장 그대로 — 하위 트리가 함께 나온다).

### 6.3 동적 하위 트리(AI2d1)

- **태그**(AID26): `BtTaskRunBehaviorDynamic::injectionTag`를 `tags::Tag`(안정 Guid — [TagDictionary](../TagDictionary.ko.md) TD2a)로 바꾼다. 실행 노드는 Guid를 쥔다. 판정은 World 태그 사전(`World::Tags()`)으로 한다: 노드 태그 `FindById`가 `TagId`이고 `Matches(nodeTag, injectTag)`(UE `HasMatchingTag` = `InjectionTag.MatchesTag(Tag)` — 노드 태그가 요청 태그이거나 그 하위). 빈 태그는 맞지 않는다. 사전에 없는 Guid는 Warning `Behavior tree ({Asset}) dynamic subtree task ({Node}) has an unknown injection tag` 뒤 맞지 않음이다. `Ai`가 `Tags`를 public 의존한다.
- **할당 표**(AID25): component가 `dynamicSubtrees_`(`{uint16 instanceIdIndex, BtExecutionIndex node, SharedPtr<const BehaviorTreeTemplateSet> templates}`)를 가진다. 항목이 있으면 그 instance 기록의 그 노드는 할당된 묶음의 0번 template을 쓰고(null 묶음은 "트리 없음"), 없으면 노드의 기본 하위 트리(자기 묶음 안 번호)를 쓴다. UE는 노드 instance(`bCreateNodeInstance`)의 `BehaviorAsset`이고 instance 기록마다 하나다 — 뜻이 같다. `RemoveAllInstances`가 표를 비운다(UE 노드 instance 소멸 → 다음 생성 때 기본값).
- **`ForEachChildTask(visitor, startingNode = nullptr)`**(UE): 쌓은 트리의 task마다 `visitor(task, instanceIndex)`를 실행 순번 순으로 부른다. `startingNode`가 있으면 그 아래만 본다. `SetDynamicSubtree`와 StateTree의 `SetDynamicStateTree`가 쓴다.
- **`SetDynamicSubtree(tags::TagId injectTag, SharedPtr<const BehaviorTreeTemplateSet> subtree, const BtRuntimeComposite* startingNode = nullptr) → Result<bool>`**(UE): `startingNode`가 있으면 그 노드를 담은 instance의 그 아래, 없으면 stack의 모든 instance 뿌리 아래 task를 실행 순번 순으로 본다(UE `ForEachChildTask` — stack에 없는 보관 기록은 바꾸지 않는다). 맞는 동적 task마다 지금 할당과 다르면(같음은 묶음 0번 template의 에셋 handle — UE 에셋 비교, 둘 다 없음이면 같음) 표를 고치고 Info `Replaced subtree in {Node} with {Subtree} (tag: {Tag})`, 그 task가 그 instance의 활성 task면 `RequestExecution(부모, instance, task, 가지, Aborted)`다(UE — 다시 실행되며 새 트리를 push). 바꾼 것이 없으면 Info `Failed to inject subtree {Subtree} at tag {Tag}` 뒤 `false`다. 오류: World 사전 없음 Error `Behavior tree ({Asset}) can't match dynamic subtree tags: the world has no tag dictionary` 뒤 `NotReady`, 표 넣기 할당 실패(앞에서 고친 것은 남는다 — Error 로그).
- **`BtRuntimeRunBehaviorDynamic::ExecuteTask`**(UE): 쓸 template이 없으면 Warning `Behavior tree ({Asset}) dynamic subtree task ({Node}) executed with no behavior asset` 뒤 `Failed`. template의 뿌리 decorator가 있으면 Error `Behavior tree ({Asset}) dynamic subtree task ({Node}) executed with a behavior asset ({Subtree}) containing root level decorators. These decorators will be ignored by design.`(UE 문구) 뒤 계속한다. 나머지는 6.2절 정적 task와 같다.
- **뿌리 decorator 수**: `BehaviorTreeTemplate::RootDecoratorCount()`(template 만들기가 센다 — 정적 하위 트리는 이 decorator를 부모 가지에 주입한다, 3.7절).
- **설명**: `DescribeRuntimeValues`는 `subtree: {Name}`(없으면 `None`)이다. UE의 `subtree path:` 줄(편집기 debugger가 경로로 에셋을 찾는다)은 AI9가 정한다.

### 6.4 일시 정지·다시 시작(AI2d1)

- **`ResumeLogic`의 결과**: Gameplay `AiLogicResuming { Continue, RestartedInstead }`(UE `EAILogicResuming`, `ROCKS_ENUM`). `BrainComponent::ResumeLogic(reason) → AiLogicResuming`으로 바꾼다.
- **`BrainComponent::ResumeLogic`**(UE): Info `Execution updates: RESUMED ({Reason})`. 잠금 해제 때 다시 시작 표지(6.5절)가 있으면 끄고 `RestartLogic()` 뒤 `RestartedInstead`, 아니면 `Continue`.
- **`BehaviorTreeComponent::PauseLogic(reason)`**(UE): Info `Execution updates: PAUSED ({Reason})`, `isPaused_ = true`, blackboard 관찰자 통지를 멈춘다(`PauseObserverNotifications` — 2.5절, blackboard가 없거나 읽을 수 없으면 건너뜀).
- **`BehaviorTreeComponent::ResumeLogic(reason)`**(UE): 기반을 먼저 부른다. 멈춰 있었으면 `isPaused_ = false`, `ScheduleNextTick(0)`. 기반 결과가 `Continue`면 blackboard 통지를 쌓인 것과 함께 다시 켜고(`ResumeObserverNotifications(true)`), 실행 요청이 있거나 대기가 `outOfNodes`면 `ScheduleExecutionUpdate`. `RestartedInstead`면 쌓인 통지를 버리고 다시 켠다. 기반 결과를 돌려준다.
- 멈춘 동안의 동작은 AI2b 그대로다: `ProcessExecutionRequest`가 무시하고(4.5절), Tick의 task·보조 노드 Tick을 건너뛴다(4.8절), `IsRunning`이 거짓이다.

### 6.5 자원 잠금(AI2d1)

Gameplay `Gameplay/Ai/AiResourceLock.h`(AiController·경로 추종과 함께 쓰므로 Gameplay — AID18과 같은 까닭).

- **`AiRequestPriority`**(UE `EAIRequestPriority`, `ROCKS_ENUM`, uint8): `SoftScript, Logic, HardScript, Reaction, Ultimate`. 개수 상수 `AiRequestPriorityCount = 5`. `AiRequestPriorityLowest = Logic`(UE `Lowest`).
- **`AiResourceLock`**(UE `FAIResourceLock`): 잠금 bit(`uint16`)와 선택적 수 세기(`uint8 counts[AiRequestPriorityCount]`, 할당 없음 — UE `TArray<uint8>` 16칸).
  - `SetLock(p)`: 수 세기면 그 수 +1(255에서 더하면 계약 위반 Error 뒤 무시), bit 켬.
  - `ClearLock(p)`: 수 세기면 0이 아닐 때 -1(0이면 Error — UE `ensure`), 0이 되면 bit 끔. 아니면 bit 끔.
  - `SetUseResourceLockCount(bool)`: 바꾸고 모두 푼다. `ForceClearAllLocks()`. `IsLocked()`·`IsLockedBy(p)`·`IsAvailableFor(p)`(p 이상 우선순위 잠금이 없을 때 참 — UE: 같은 우선순위로 잠겨 있어도 거짓).
  - `DescribeLockPriorities(String&) → Result<void>`: 잠긴 우선순위 이름을 `, `로 잇는다(UE `GetLockPriorityName`은 끝에 `, `가 붙는다 — Rocks는 붙이지 않는다).
- **`BrainComponent`**(UE): `LockResource(p)`(전에 안 잠겼으면 `PauseLogic("Locking Resource with source {Names}")`), `ClearResourceLock(p)`(다 풀리면 `ResumeLogic("unlocked")`), `ForceUnlockResource()`(모두 풀고 `ResumeLogic("unlocked: forced")`), `IsResourceLocked()`, `RequestLogicRestartOnUnlock()`(잠겨 있으면 표지를 켜고 Info `Scheduling Logic Restart on next brain unlocking`), `ResourceLock() → const AiResourceLock&`. virtual이 아니다(UE `IAIResourceInterface` 구현 — 경로 추종 쪽 둘째 구현은 AI3가 정한다).

### 6.6 기본 트리 에셋과 template 공유(AI2d2)

UE `UBehaviorTreeComponent::DefaultBehaviorTreeAsset`(EditDefaultsOnly, 하드 참조)과 `UBehaviorTreeManager`(에셋 → template 캐시, 활성 component 목록). Rocks는 별도 관리자 없이 33장 공유 값으로 한다(AID28).

- 필드 `SoftObjectRef<BehaviorTree> defaultBehaviorTreeAsset`(ROCKS_PROPERTY Edit, Category "AI"), `DefaultBehaviorTreeAsset()`, `SetDefaultBehaviorTreeAsset(ref) → Result<void>`(다음 등록에서 쓴다).
- 등록: 기본 에셋이 null이 아니면 `ComponentAssetLoader::Request(handle, ComponentBehaviorTreeAssetSlot, asset, BehaviorTree 형식, 통지)`다. slot은 EngineAssets `ComponentAssetSlots.h`의 `ComponentBehaviorTreeAssetSlot = 5`(33.4절 표). 33.4절 Warning 규칙을 따른다. 대기 중 `IsReadyToStart`가 거짓이다.
- 준비 통지: 실패는 Warning `Behavior tree {Asset} failed to load: {Error}`(기본 묶음 없음). 성공이면 공유 값 `BehaviorTreeTemplateSetShared`를 찾고, 없으면 에셋 범위에서 `BuildBehaviorTreeTemplates(manager Registry, …, ready.allocator)`로 만들어 넣는다(넣기 실패는 Warning 뒤 만든 묶음을 쓴다, 만들기 오류는 3.7절 원인 로그 뒤 Warning). World 범위 적용: 요청한 에셋이 지금 기본 에셋과 다르면 무동작(ERD64), 아니면 `defaultTemplates_`에 둔다. 대기 중 `StartLogic`이 왔으면 이어서 시작한다.
- **`StartLogic`**(UE): 시작했으면 Info `StartLogic: Skipping, logic already started.` 뒤 끝. 시작 정보가 없으면 `defaultTemplates_`를 쓴다. 있으면 `ProcessPendingInitialize`. 없고 기본 에셋 로드가 대기 중이면 시작 대기 표지를 켜고 Info `Behavior tree start waits for the default tree asset`(UE에 없는 경우 — 하드 참조), 아니면 Info `StartLogic: Could not find BehaviorTree asset to run.`.
- `OnUnregister`: slot을 놓고 기본 묶음·시작 대기를 지운다.
- **관리자 몫 대응**: 캐시 = 공유 값(같은 에셋 객체를 쓰는 component가 묶음 하나를 나눈다), 활성 component 목록(UE World 정리 때 `Cleanup`) = World가 component를 해제하며 `OnUnregister`가 instance를 지운다, `MaxDebuggerSteps` = AI9.

### 6.7 AiController 함수(AI2d2)

Gameplay는 Ai를 모른다(ERD122). UE `AAIController`의 blackboard·behavior tree 함수는 Gameplay 자리와 Ai 함수로 나눈다(1.2절).

- **Gameplay `AiBlackboardBase`**(AID29, `Gameplay/Ai/AiBlackboardBase.h`, `ROCKS_CLASS(Abstract)` Component): Controller가 보는 blackboard 몫. virtual `HasBlackboardAsset() const → bool`(기본 false), `SetSelfActor(ObjectHandle actor)`(기본 무동작). Ai `BlackboardComponent`가 이것을 상속하고 override한다(`SetSelfActor`는 사본에 `SelfActor` Object key가 있으면 `SetValueAsObject` — 실패는 Warning).
- **Gameplay `AiController` 더하는 것**: `Blackboard() → ObjectHandle`(지정한 것, 없으면 자기 `AiBlackboardBase` — UE `PostInitializeComponents`의 `FindComponentByClass`), `SetBlackboard(handle) → Result<void>`(null이거나 자기 `AiBlackboardBase`가 아니면 `InvalidArgument`), virtual `OnUsingBlackboard(ObjectHandle blackboard)`(UE `OnUsingBlackBoard` — 기본 무동작).
- **`OnPossess` 순서**(UE): 기반 → 경로 추종 Initialize → (PlayerState) → blackboard가 있고 에셋이 있으면 `SetSelfActor(pawn)`·`OnUsingBlackboard` → `startAiLogicOnPossess`면 brain `StartLogic`.
- **Ai 함수**(`Ai/AiControllerFunctions.h`, namespace `rocks` — UE 멤버 함수 이름):
  - `InitializeBlackboard(World&, ObjectHandle controller, ObjectHandle blackboard, SharedPtr<const BlackboardLayout>) → Result<void>`(UE): blackboard 주인이 controller가 아니면 Error 뒤 `InvalidArgument`(UE `check`). `BlackboardComponent::InitializeBlackboard`(같은 에셋이면 값 유지 — 2.5절) 뒤 `SetSelfActor(pawn)`, `OnUsingBlackboard`.
  - `UseBlackboard(World&, ObjectHandle controller, SharedPtr<const BlackboardLayout>) → Result<ObjectHandle>`(UE): null 사본은 Info `UseBlackboard: trying to use NULL Blackboard asset. Ignoring` 뒤 `InvalidArgument`. controller의 `BlackboardComponent`를 찾고 없으면 `AddComponent`로 만든 뒤 초기화한다. 있고 사본이 없으면 초기화, 다른 에셋이면 Info `UseBlackboard: requested blackboard {New} while already has {Current} instantiated. Forcing new BB.` 뒤 초기화. controller `SetBlackboard`. handle을 돌려준다.
  - `RunBehaviorTree(World&, ObjectHandle controller, SharedPtr<const BehaviorTreeTemplateSet>) → Result<void>`(UE): null·빈 묶음은 Warning `RunBehaviorTree: Unable to run NULL behavior tree` 뒤 `InvalidArgument`. 트리 blackboard가 있고 controller blackboard가 없거나 호환이 아니면 `UseBlackboard`(실패면 그 오류). controller brain이 `BehaviorTreeComponent`가 아니면 Info `RunBehaviorTree: spawning BehaviorTreeComponent..` 뒤 `AddComponent`. brain으로 지정(`SetBrain`), blackboard handle을 `CacheBlackboardComponent`로 알린 뒤 `StartTree(묶음, Looped)`(오류는 그 오류).
- **기본 blackboard 늦은 적용**: 2.11.2절 `ApplyLoadedDefaultBlackboard`가 사본을 넣은 뒤 주인이 `AiController`이고 pawn이 있으면 `SetSelfActor(pawn)`·`OnUsingBlackboard`다(UE는 하드 참조라 Possess 전에 사본이 있다 — 늦게 와도 결과가 같게).

### 6.8 UE와 다른 점

| # | UE | Rocks | 까닭 |
|---|---|---|---|
| 1 | 하위 트리는 에셋 포인터로 `LoadTree`(관리자 캐시) | 정적 하위 트리는 묶음 안 번호, 동적은 할당한 묶음(6.2·6.3절) | 실행 중 에셋을 빌리지 않는다(1.3절). 묶음은 기록이 쥔다 |
| 2 | instance 기록 번호 `uint8`(`IntCastChecked` — 순환 하위 트리는 256에서 멈춤) | stack 64·기록 1024 상한, 넘으면 Error 뒤 task `Failed`(AID30) | 순환 하위 트리가 process를 멈추지 않는다 |
| 3 | 동적 하위 트리 에셋은 노드 instance 칸 | component 할당 표(AID25) | 실행 노드는 불변이고 node memory는 복사 가능해야 한다(AID16) |
| 4 | 태그는 `FGameplayTag`(이름) | `tags::Tag`(Guid) + World 사전 판정, 사전 없으면 `NotReady` | 이름을 바꿔도 데이터가 깨지지 않는다(TagDictionary). 조용히 맞지 않음으로 두지 않는다 |
| 5 | `BehaviorTreeManager`가 캐시·활성 목록·debugger 상한 | 공유 값·World 수명·AI9(AID28) | 33장 공유 값이 같은 일을 한다 |
| 6 | 기본 트리는 하드 참조(레벨과 로드) | soft 참조 + 로드 대기 중 시작 대기 | World → 에셋은 soft(ERD60) |
| 7 | `AAIController`가 blackboard·BT 멤버 함수 | Gameplay 자리(`AiBlackboardBase`·`OnUsingBlackboard`) + Ai 함수(AID29) | Gameplay는 Ai를 모른다 |
| 8 | `GetLockPriorityName` 끝에 `, ` | 붙이지 않는다 | 로그 문구만 다르다 |
| 9 | `FAIResourceLock` 수 세기 `TArray<uint8>`(16칸) | 고정 배열 5칸, 넘침·0 아래는 Error | 할당 없음. 우선순위는 5개다 |

### 6.9 시험

새 시험 파일 `Ai/Tests/BehaviorTreeSubtreeTests.cpp`(실행 시험 파일이 크다 — 4.13절 공용 환경을 쓴다)와 Gameplay `AiResourceLock` 시험.

| 시험 | 단계 | 내용 |
|---|---|---|
| `BehaviorTreeRun_SubtreePushPop` | AI2d1 | 하위 트리 task가 instance를 올리고 끝나면 내린다, 하위 트리 결과가 부모 composite로 간다(성공·실패), `DescribeActiveTrees`, 정적 하위 트리 뿌리 decorator가 부모 가지에서 막는다 |
| `BehaviorTreeRun_SubtreeAbortRestore` | AI2d1 | 하위 트리 task 실행 중 높은 우선순위 중단이 instance를 내린다(하위 보조 노드 해제), 다시 들어가면 `RestoreSubtree` 초기화와 보관 memory |
| `BehaviorTreeRun_SubtreePushRefused` | AI2d1 | 빈 번호 Error·`Failed`, 실행할 수 없는 template Warning, 병렬 main 가지 거절 Warning, 순환 하위 트리 stack 상한 Error |
| `BehaviorTreeRun_DynamicSubtree` | AI2d1 | 기본 하위 트리, 부모 태그로 교체(계층 판정)와 활성 task 재시작, 맞지 않는 태그 `false`·Info, 사전 없음 `NotReady`, null 묶음 실행 Warning·`Failed`, 뿌리 decorator Error, 시작 노드 범위, `RemoveAllInstances` 뒤 기본값 |
| `BehaviorTreeRun_PauseResume` | AI2d1 | 멈춘 동안 실행 요청·Tick이 쉬고 blackboard 통지가 쌓인다, 다시 시작이 통지를 보내고 요청을 처리한다 |
| `BehaviorTreeRun_ResourceLock` | AI2d1 | 잠금이 멈춘다(두 번째 잠금은 다시 멈추지 않는다), 하나 남으면 계속 멈춤, 모두 풀면 다시 시작, 강제 해제, 잠금 해제 때 다시 시작(`RestartedInstead`·쌓인 통지 버림) |
| `AiResourceLock_Flags` | AI2d1 | bit·`IsAvailableFor`·수 세기·넘침과 0 아래 Error·설명 |
| `BehaviorTreeAsset_DefaultTreeLoads` | AI2d2 | 등록 요청, 대기 중 시작 안 함, 대기 중 `StartLogic` 뒤 로드가 시작, 두 component의 묶음 공유, 로드 실패 Warning |
| `AiController_UseBlackboard` | AI2d2 | 없으면 만든다, `SelfActor`, 같은 에셋 값 유지, 다른 에셋 다시 초기화 Info, null 오류, `OnUsingBlackboard`, 남의 blackboard `InvalidArgument` |
| `AiController_RunBehaviorTree` | AI2d2 | BT component를 만들고 brain으로 둔다, 트리 blackboard 사용, 반복 실행, null 오류 |
| `AiController_PossessSetsSelfActor` | AI2d2 | Possess가 `SelfActor`를 고친다, 늦게 로드된 기본 blackboard도 |

### 6.10 구현 세부(개정 12, AI2d1)

- **파일**: 동적 하위 트리·instance 찾기·일시 정지는 `BehaviorTreeComponentSubtree.cpp`, 하위 트리 task 실행은 `BtRuntimeRunBehavior.cpp`·`BtRuntimeRunBehaviorDynamic.cpp`다. 자원 잠금 값은 Gameplay `AiResourceLock.h`·`AiRequestPriority.h`·`AiLogicResuming.h`다.
- **`AiLogicResuming`**: `ResumeLogic`의 반환값일 뿐 저장·반영하지 않으므로 `ROCKS_ENUM`이 아닌 일반 `enum class`다. `AiRequestPriority`는 저장될 수 있어 `ROCKS_ENUM`이다(id 등록).
- **동적 task 찾기**: 실행 task 기반에 가상 `AsRunBehaviorDynamic()`(기본 null)을 둬 `SetDynamicSubtree`가 형식 판별 없이 동적 task를 찾는다.
- **설명 instance**: `DescribeRuntimeValues`는 memory 주소로 instance를 찾는다(`FindInstanceOwningMemory` — 같은 template이 stack에 여러 번 있을 때 맞는 instance). 못 찾으면 노드를 품은 첫 instance다.
- **빈 묶음**: `InstanceTemplates`가 범위 밖 번호에 돌려줄 빈 `SharedPtr`을 component가 멤버(`noTemplates_`)로 쥔다(참조 반환).
- **push 실패 보고**: 내부 `TryPushInstance`가 `Result<void>`로 원인을 돌려주고, 공개 `PushInstance`는 로그를 남긴 뒤 `bool`이다. 처음 트리 시작도 같은 길(`TryPushInstance(templates_, 0, nullptr)`)이다.
- **알림 전달**: 내려간 instance의 `deactivationNotify`(하위 트리 task)는 `ApplySearchData`가 보류 알림을 보낼 때 `OnTaskFinished`로 받는다(UE와 같이 빈 hook).
- **시험 공용 환경**: 실행 시험 공용 도우미(`BtWorld`·노드 만들기·사건 mask)를 `Ai/Tests/BehaviorTreeRunSupport.h`(`rocks::test::ai_bt_run`, inline)로 옮겼다. 실행 시험 파일마다 그 안의 파일 namespace를 쓴다(unity 이름 충돌 방지).
- **시험 조정(6.9절)**: `SubtreePushPop`은 `DescribeActiveTrees` 대신 stack 크기와 `DescribeActiveTasks`를 본다. `PauseResume`은 통지 쌓임 대신 blackboard 통지 멈춤 상태(`AreObserverNotificationsPaused`)를 본다. 동적 하위 트리 태그는 `ROCKS_DEFINE_TAG`로 선언해 엔진 사전에서 찾는다. 정리는 `RemoveAllInstances`를 직접 부르지 않고 `Cleanup`으로 본다.

### 6.11 구현 세부(개정 13, AI2d2)

- **파일**: 기본 트리 로드와 `StartLogic`은 `BehaviorTreeComponentDefaultTree.cpp`, Ai 함수는 `Ai/AiControllerFunctions.h`·`Private/AiControllerFunctions.cpp`, Gameplay `AiBlackboardBase.h/.cpp`다.
- **SelfActor 갱신 자리(6.7절 고침)**: UE는 `OnPossess`가 아니라 `SetPawn`이 SelfActor를 넣는다. Rocks는 Pawn이 바뀔 때 부르는 `OnNewPawn`에서 blackboard에 에셋이 있으면 `SetSelfActor(새 Pawn)`이다(Possess·다른 Pawn·UnPossess의 null). `OnPossess`는 `OnUsingBlackboard`를 부르지 않는다(UE도 부르지 않는다 — `InitializeBlackboard`만 부른다).
- **늦은 기본 blackboard**: `ApplyLoadedDefaultBlackboard`는 주인 `AiController`의 Pawn이 있으면 `SetSelfActor`만 한다(UE 기본 에셋 경로도 `OnUsingBlackBoard`를 부르지 않는다).
- **SelfActor key 찾기**: key 이름은 에셋 Registry pool의 `Name`이므로 사본의 `Names()` pool에서 `SelfActor`를 찾는다(World pool이 아니다 — 시험 에셋 pool과 엔진 pool이 달라도 맞다). pool에 없으면 key도 없다.
- **`Blackboard()` 찾기**: `OnFrameworkPostAwake`에서 비었으면 소유 Component 중 첫 `AiBlackboardBase`다(brain 찾기와 같은 때).
- **brain·blackboard 서로 알림**: `BehaviorTreeComponent::OnRegister`가 찾은 blackboard에 `CacheBrainComponent(자신)`도 부른다(UE `UBrainComponent::InitializeComponent`). `RunBehaviorTree`도 둘을 서로 알린다.
- **로드 실패와 시작 대기**: 로드 실패 통지도 `ApplyLoadedDefaultTree(null)`로 가서, 시작을 기다리던 `StartLogic`이 Info `StartLogic: Could not find BehaviorTree asset to run.`로 끝난다.
- **시험 공용 환경**: 쿠킹 장면(`AiCookedScene`)과 loader·AiSystem World(`AiAssetWorld`)를 `Ai/Tests/AiCookedSceneSupport.h`로 옮겨 blackboard 에셋 시험과 함께 쓴다. `TreeEnv::packageKind`로 쿠킹 패키지 트리·blackboard를 만든다. 시험 파일은 `AiControllerFunctionsTests.cpp`(UseBlackboard·RunBehaviorTree)와 `AiDefaultAssetTests.cpp`(DefaultTreeLoads·PossessSetsSelfActor)다.
- **시험 조정(6.9절)**: `DefaultTreeLoads`의 로드 실패는 형식이 다른 에셋(blackboard id)으로 만든다. `UseBlackboard`의 `SetBlackboard` 거절은 남의 blackboard로 본다.

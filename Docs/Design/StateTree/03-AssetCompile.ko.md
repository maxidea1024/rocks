# StateTree — 3. 에셋·노드·컴파일·instance data 배치(SR1a)

[목차](README.ko.md)

## 3. 에셋·노드·컴파일·instance data 배치(SR1a)

UE 원본:
- 편집 데이터: `STE/Public/StateTreeState.h`(`UStateTreeState`·`FStateTreeTransition`)·`StateTreeEditorData.h`·`StateTreeEditorNode.h`.
- 컴파일: `STE/Private/StateTreeCompiler.cpp`(`CompileInternalImpl`·`CreateStates`·`CreateStateRecursive`·`CreateEvaluators`·`CreateGlobalTasks`·`CreateStateTasksAndParameters`·`CreateStateTransitions`·`CreateStateEnterConditions`·`ResolveTransitionStateAndFallback`·`CreateCondition(s)`·`CreateNode`·`CreateTask`·`MakeCompletionTasksMask`)·`StateTreeState.cpp`(`GetNextSelectableSiblingState`).
- 실행 데이터: `ST/Public/StateTreeTypes.h`(enum·handle·`FCompactStateTreeState`·`FCompactStateTransition`·`FCompactStateTreeFrame`·`FCompactStateTreeParameters`)·`StateTreeNodeBase.h`·`StateTreeTaskBase.h`·`StateTreeConditionBase.h`·`StateTreeEvaluatorBase.h`·`StateTreeExecutionTypes.h`·`StateTreeTasksStatus.h`, `ST/Private/StateTree.cpp`(`UpdateRuntimeFlags`).

### 3.1 SR1 나눔

1.6절 SR1을 셋으로 나눈다(SRD16). 단계마다 설계 세부 → 구현 → 리뷰 → 커밋·push다.

| 단계 | 내용 | 장 |
|---|---|---|
| SR1a | 모듈 골격, enum·handle, 에셋(`StateTree`)·상태(`StateTreeState`)·전환(`StateTreeTransition`)·에셋 노드 클래스(task·condition·evaluator), 실행 노드 기반, 컴파일(`StateTreeCompiler` → `StateTreeTemplate`), instance data 배치와 기본값, 패키지 왕복 | 3장 |
| SR1b | 실행기 핵심: Start·Stop·Tick, 상태 선택(None·TryEnterState·TrySelectChildrenInOrder·TryFollowTransitions), 들어가기·나가기, task 완료와 상태 완료(Any·All), evaluator·전역 task, 전환(완료·성공·실패·tick, 대상 종류 전부, 우선순위, fallback NextSelectableSibling), Changed·Sustained, 판정 반복 5, condition 평가 범위 instance, 실행 마커(`hasTickTasks`·`hasTransitionTasks`·`cachedRequestTick` — UE `UpdateRuntimeFlags`) | 4장 |
| SR1c | 시작 인자(태그 시작 상태 — `RandomSeed`는 SR3, SRD35), 나눠 부르는 Tick(`TickUpdateTasks`·`TickTriggerTransitions`), `RequestTransition`·`FinishTask` | 5장 |

- event와 OnlyOnEvents 마커는 SR3a(9장)다. 전환 지연은 SR3b, delegate는 SR3c, 일정 tick 마커는 SR3d다.

### 3.2 모듈 골격

- 위치 `Engine/Source/Runtime/StateTree/`, 이름공간 `rocks`, 로그 범주 `LogStateTree`, unity on.
- 공개 의존: `ObjectRuntime`·`AssetRuntime`·`Tags`(1.2절). private 의존은 처음 쓰는 단계가 넣는다(`EngineAssets`는 에셋 로드 SR6).
- 등록 함수 `RegisterStateTreeTypes(ModuleRegistration&)`(생성 `rocks::generated::StateTree::RegisterModuleTypes`), 식별자 명세 `StateTree.rocksids.json`.
- 시험 fixture 모듈 `StateTreeTestFixtures`(Developer — EngineTests만 의존, AI `AiTestFixtures`와 같다. 소스는 모듈 진입점과 노드 본문이다 — 3.12절). 시험 노드(결과·tick·instance data를 정할 수 있는 task·condition·evaluator)를 둔다.

### 3.3 enum과 handle

`StateTree/StateTreeTypes.h`. enum은 리플렉션 enum(`ROCKS_ENUM`)이고 값과 순서는 UE 그대로다. UE deprecated 값(`NotSet`·`TrySelectChildrenAtUniformRandom` 등)은 들이지 않는다(1.1절).

| Rocks | 값 |
|---|---|
| `StateTreeRunStatus` | Running·Stopped·Succeeded·Failed·Unset |
| `StateTreeStateType` | State·Group·Linked·LinkedAsset·Subtree |
| `StateTreeStateSelectionBehavior` | None·TryEnterState·TrySelectChildrenInOrder·TrySelectChildrenAtRandom·TrySelectChildrenWithHighestUtility·TrySelectChildrenAtRandomWeightedByUtility·TryFollowTransitions |
| `StateTreeTaskCompletionType` | All·Any |
| `StateTreeTransitionTrigger`(Flags) | None 0·OnStateSucceeded 1·OnStateFailed 2·OnStateCompleted 3·OnTick 4·OnEvent 8·OnDelegate 16 |
| `StateTreeTransitionType` | None·Succeeded·Failed·GotoState·Parent·NextState·NextSelectableState·NextParent·NextSelectableParent |
| `StateTreeTransitionPriority` | None·Low·Normal·Medium·High·Critical(값 비교가 우선순위다) |
| `StateTreeExpressionOperand` | Copy·And·Or·Multiply(Copy는 컴파일이 첫 항에만 쓴다 — 편집 값으로는 받지 않는다) |
| `StateTreeConditionEvaluationMode` | Evaluated·ForcedTrue·ForcedFalse |
| `StateTreeSelectionFallback` | None·NextSelectableSibling |
| `StateTreeTransitionChangeTypeRules` | ForceChanged·ForceSustained·Default |
| `StateTreeStateChangeType` | None·Changed·Sustained |
| `StateTreeFinishTaskType` | Failed·Succeeded |

- `StateTreeStateHandle { uint16 index; }`: `Invalid` 0xFFFF, `Succeeded` 0xFFFE, `Failed` 0xFFFD, `Stopped` 0xFFFC, `Root` 0. `IsValid`(Invalid 아님), `IsCompletionState`(Succeeded·Failed·Stopped).
- `StateTreeIndex16 { uint16 value; }`(0xFFFF 무효)·`StateTreeIndex8`(0xFF 무효).
- `StateTreeDataHandle { StateTreeDataSourceType source; uint16 index; StateTreeStateHandle state; }`. SR1a가 쓰는 종류는 `GlobalInstanceData`(evaluator·전역 task)·`ActiveInstanceData`(상태 task)·`StateParameterData`(상태 매개변수 — 3.8절)·`EvaluationScopeInstanceData`(condition)다. 나머지 종류는 그 단계에서 더한다(저장하지 않는 실행 값이라 번호 자리를 미리 비워 두지 않는다).

### 3.4 에셋

`StateTree/StateTree.h` — `StateTree : Asset`. UE는 편집 데이터(`UStateTreeEditorData`)와 컴파일 결과를 함께 저장하지만 Rocks는 편집 데이터만 저장하고 컴파일은 로드 쪽이 한다(SRD2).

| 필드(ROCKS_PROPERTY) | UE | 뜻 |
|---|---|---|
| `ObjectRefArray<StateTreeState> subTrees` | `EditorData->SubTrees` | 맨 위 상태들. Subtree 종류가 아닌 것이 뿌리 frame이 되고 Subtree 종류는 연결 대상 frame이다(SR4) |
| `ObjectRefArray<StateTreeEvaluator> evaluators` | `Evaluators` | 전역 evaluator |
| `ObjectRefArray<StateTreeTask> globalTasks` | `GlobalTasks` | 전역 task |
| `StateTreeTaskCompletionType globalTasksCompletion` | `GlobalTasksCompletion`(Any) | 전역 task 완료 방식 |
| `Array<StateTreePropertyBinding> bindings` | `EditorData->EditorBindings` | property binding 목록({소스 경로, 대상 경로} — 7.4절, SR2b2) |
| `Guid parametersId` | `EditorData->RootParametersGuid` | 전역 매개변수의 binding id(8.3절, SR2c2) |
| `PropertyBag parameters` | `EditorData->RootParameterPropertyBag` | 전역 매개변수의 서술과 기본값(8.3절, SR2c2) |

- 스키마는 6장이다. 상태 선택 규칙(SR4)은 그 단계에서 더한다.
- 상태·전환·노드는 이 에셋의 하위 객체(같은 패키지)다. 하나가 두 자리에 놓이면 컴파일 Error다(3.7절 — UE는 Instanced 복제·struct 값이라 생기지 않는다).

### 3.5 상태와 전환

`StateTree/StateTreeState.h` — `StateTreeState : Object`(UE `UStateTreeState`).

| 필드 | UE | 기본값·뜻 |
|---|---|---|
| `Guid id` | `ID` | 상태 id(전환 대상·이름 테이블·기록 전환) |
| `Name name` | `Name` | |
| `tags::Tag tag` | `Tag` | 태그 시작 상태(SR1c)·조회 |
| `StateTreeStateType type` | `Type` | State |
| `StateTreeStateSelectionBehavior selectionBehavior` | `SelectionBehavior` | TrySelectChildrenInOrder |
| `StateTreeTaskCompletionType tasksCompletion` | `TasksCompletion` | Any |
| `bool enabled` | `bEnabled` | 참 |
| `bool checkPrerequisitesWhenActivatingChildDirectly` | 같음 | 참 |
| `ObjectRefArray<StateTreeCondition> enterConditions` | `EnterConditions` | |
| `ObjectRefArray<StateTreeTask> tasks` | `Tasks` | |
| `ObjectRefArray<StateTreeTransition> transitions` | `Transitions` | |
| `ObjectRefArray<StateTreeState> children` | `Children` | |
| `Guid parametersId` | `Parameters.ID` | 상태 매개변수의 binding id(8.3절, SR2c2) |
| `PropertyBag parameters` | `Parameters.Parameters` | 상태 매개변수의 서술과 기본값(8.3절, SR2c2) |
| `bool copyParameterBindingsOnTick` | `bCopyParameterBindingsOnTick` | 거짓. Tick마다 매개변수 binding을 다시 복사(8.6절, SR2c2) |

- 부모는 저장하지 않는다(UE `Parent`는 편집기 편의 칸이다). 컴파일이 `subTrees`·`children`을 따라가며 **편집 부모**를 정하고, 압축 부모(frame 안 부모)와 따로 기록한다. UE의 Parent·Next* 풀기와 다른 subtree 판정은 편집 부모(`SourceState->Parent`·`GetRootState`)를 쓴다. 둘은 중첩 Subtree(SR4)에서만 다르다(압축 부모는 무효, 편집 부모는 있음).
- 뒤 단계 칸: `linkedSubtree`·`linkedAsset`(SR4), `hasRequiredEventToEnter`·`requiredEventToEnter`(SR3a — 9.3절), `customTickRate`(SR3d), `weight`·`considerations`(SR4), 스키마 `SingleTask`(SR2). EditorOnly(`#if ROCKS_WITH_EDITOR_DATA`): `description`·`color`·`expanded`(Strata).

`StateTree/StateTreeTransition.h` — `StateTreeTransition : Object`(UE `FStateTreeTransition` struct). condition 목록(`ObjectRefArray`)을 가진 struct는 리플렉션으로 배열 원소가 될 수 없어(`ObjectRefArray`는 복사·이동이 막혀 `Array<S>` 원소가 못 되고, `StructRefArray<S>` 원소는 `ObjectRefArray`를 담지 못한다) 에셋 하위 객체로 둔다(AI `EnvQueryOption`과 같은 해법).

| 필드 | UE | 기본값 |
|---|---|---|
| `Guid id` | `ID` | |
| `StateTreeTransitionTrigger trigger` | `Trigger` | OnStateCompleted |
| `StateTreeStateLink state` | `State` | 대상(struct `{ StateTreeTransitionType linkType; Guid id; }` — GotoState만 id를 쓴다. UE `FStateTreeStateLink`의 `Name`은 편집 표시라 두지 않는다) |
| `StateTreeTransitionPriority priority` | `Priority` | Normal |
| `bool delayTransition`·`float delayDuration`·`float delayRandomVariance` | 같음 | 거짓·0·0 |
| `ObjectRefArray<StateTreeCondition> conditions` | `Conditions` | |
| `StateTreeTransitionChangeTypeRules reactivateTargetState` | `ReactivateTargetState` | Default |
| `bool transitionEnabled` | `bTransitionEnabled` | 참 |

- 뒤 단계 칸: `requiredEvent`(SR3a — 9.3절), `delegateListener`(SR3c).

**SR1이 받지 않는 값**(SRD18): 다음은 그 단계 전까지 컴파일 Error `State Tree ({Asset}) {Where} uses {Value}, which is not supported yet`와 `Unsupported`다(조용히 다른 동작으로 바꾸지 않는다).
- 상태 종류 Linked·LinkedAsset·Subtree(SR4). Subtree는 맨 위 `subTrees`에 있든 일반 상태의 자식이든 상태 둘째 차례(3.7절 1)가 만나는 자리에서 낸다 — 첫 차례는 Subtree 자식을 건너뛰므로 거기서 내지 않으면 조용히 빠진다.
- 선택 방식 TrySelectChildrenAtRandom·WithHighestUtility·AtRandomWeightedByUtility(SR4).
- 전환 trigger OnDelegate(SR3c), 다른 trigger와 섞인 OnEvent(9.3절).
- 완료 계열이 아닌 trigger의 `delayTransition` 참(SR3b — 실행기가 지연을 모르면 바로 전환된다). 완료 계열 trigger의 지연은 UE처럼 컴파일이 지운다(3.7절 5).

### 3.6 노드: 에셋 노드와 실행 노드(SRD3)

에셋 노드는 리플렉션 클래스(에셋 하위 객체)이고 `CreateRuntimeNode`로 실행 노드를 만든다. 실행 노드는 C++ 객체(리플렉션 없음)이고 template이 가지며 만든 뒤 `const`로만 부른다(AI 런타임 3.2절과 같은 나눔).

**에셋 노드**(`StateTree/` 아래 클래스당 파일):

| 클래스 | UE | 필드 |
|---|---|---|
| `StateTreeNode`(Abstract) | `FStateTreeNodeBase`·`FStateTreeEditorNode` | `Guid id`(binding 소스 id·이름 테이블), `Name name`(비면 클래스 도구 이름) |
| `StateTreeTask`(Abstract) | `FStateTreeTaskBase` | `bool taskEnabled`(참), `bool consideredForCompletion`(참 — 컴파일이 완료 mask에만 쓴다), `StateTreeTransitionPriority transitionHandlingPriority`(Normal) |
| `StateTreeCondition`(Abstract) | `FStateTreeConditionBase` | `uint8 expressionIndent`(0), `StateTreeExpressionOperand expressionOperand`(And), `StateTreeConditionEvaluationMode evaluationMode`(Evaluated) |
| `StateTreeEvaluator`(Abstract) | `FStateTreeEvaluatorBase` | — |

- `consideredForCompletion`은 UE에서 EditorOnly지만 Rocks는 로드 때 컴파일하므로 실행 스키마에 남긴다(SRD2 (2)). UE `bCanEditConsideredForCompletion`(노드 형식이 편집 가능 여부를 정함)은 Strata 편집 메타로 남긴다(실행에 쓰지 않는다).
- 가상 함수(모두 `noexcept`):
  - `CreateRuntimeNode(StateTreeBuildContext&) const → Result<UniquePtr<StateTreeRuntimeNode>>`. 빈 포인터 성공은 `InvalidArgument`로 본다.
  - `InstanceDefaults() const → StateTreeInstanceDefaults`. instance data 형식과 기본값이다. 없는 노드는 빈 값이다.
- **instance data 기본값의 자리**(SRD17): 노드 클래스가 instance data struct를 자기 필드(`ROCKS_PROPERTY(Edit) MyInstanceData instance;`)로 가지고 `InstanceDefaults`가 `StateTreeInstanceDefaults::Of(instance)`를 돌려준다. `Of<T>(const T&)`가 `GeneratedType<T>::Id()`와 주소를 함께 만들므로 손으로 형식과 값을 어긋나게 쓸 길이 없다. UE는 편집 노드의 `FInstancedStruct Instance`에 두지만, Rocks InstancedStruct는 묶음을 담을 수 없어서(2.3절 담기 규칙 — RunParallelStateTree의 `StateTreeReference` 매개변수) 노드 필드로 둔다.
  - instance data struct의 객체 참조는 `WeakObjectRef`, 에셋 참조는 `SoftObjectRef`다. 강한 `ObjectRef`·Registry 컨테이너 멤버가 있으면 생성 복사 op가 없어(`ValueCopyable`) 3.8절 Error가 난다. 묶음(`PropertyBag`)은 `TryClone`으로 복사 op가 선다.
  - UE의 UObject instance data(`*Object` 자료원 종류·`InstanceObject`)는 SR7(스크립트 노드)이다(1.1절·SRD9).
- task 동작 마커 중 UE가 UPROPERTY로 저장하지 않는 것(`bShouldStateChangeOnReselect`·`bShouldCallTick`·`bShouldCallTickOnlyOnEvents`·`bShouldCopyBoundPropertiesOnTick`·`bShouldCopyBoundPropertiesOnExitState`·`bShouldAffectTransitions`·`bConsideredForScheduling`)은 노드 형식이 정하는 동작이라 실행 노드 칸이다(생성자가 정한다 — UE 기본값 참·참·거짓·참·참·거짓·참). condition의 `bHasShouldCallStateChangeEvents`(UE 생성자 마커)도 실행 condition 칸이다.

**실행 노드**(`StateTree/Runtime/` 아래):

| 클래스 | 공통 정보 |
|---|---|
| `StateTreeRuntimeNode` | `NodeIndex()`(uint16 — template 노드 배열 번호), `NodeId()`(Guid), `NodeName()`, `NodeType()`(에셋 노드 클래스 `TypeId`), `Kind()`(`StateTreeNodeKind` — Task·Condition·Evaluator), `InstanceDataHandle()`(3.8절 — instance 없으면 무효), `InstanceTemplateIndex()`(template 기본값 테이블 번호, 없으면 무효), `BindingsBatch()`·`OutputBindingsBatch()`(template 복사 묶음 번호 — 없으면 무효, 7.7절) |
| `StateTreeRuntimeTask` | 에셋에서 옮긴 `TaskEnabled()`·`TransitionHandlingPriority()`, 생성자 마커 7개(위), virtual `EnterState`·`ExitState`·`StateCompleted`·`Tick`·`TriggerTransitions` |
| `StateTreeRuntimeCondition` | 컴파일이 정한 `Operand()`·`DeltaIndent()`(int8), `EvaluationMode()`, 생성자 마커 `ShouldCallStateChangeEvents()`, virtual `TestCondition` |
| `StateTreeRuntimeEvaluator` | virtual `TreeStart`·`TreeStop`·`Tick` |

- 완료에 드는지는 실행 task 칸이 아니라 상태의 완료 mask가 가진다(UE도 실행기는 mask만 본다).
- 실행 함수의 인자(실행 문맥·전환 결과·delta time)와 기본 동작은 SR1b가 정한다. SR1a는 자리와 UE 기본 구현 값만 둔다: task `EnterState`·`Tick`은 Running, condition `TestCondition`은 거짓(UE 기본 false), 나머지는 아무것도 하지 않는다.
- 노드 생성은 `StateTreeBuildContext::MakeNode<T>(args…)`(template allocator — AI `BtBuildContext`와 같다)다. 기반 칸(번호·id·이름·형식·handle·마커·Operand·DeltaIndent)은 컴파일이 채운다.

### 3.7 컴파일

`StateTreeCompiler`(SRD2) — `BuildStateTreeTemplate(ObjectRegistry&, const ObjectAccessContext&, ObjectHandle tree, Allocator&) → Result<SharedPtr<const StateTreeTemplate>>`. 에셋 범위에서 부른다. 진단은 Error·Warning 로그(`LogStateTree`)이고 모든 문구는 `State Tree ({Asset})`로 시작한다. 한 단계 안에서는 Error를 모두 모아 알리고, Error가 있으면 그 단계 끝에서 실패한다(UE `bSucceeded` 모으기와 같다). 반환 오류는 첫 Error의 것이다.

순서는 UE `CompileInternalImpl` 그대로다(SRD19 — 번호가 에셋 배열 순서로만 정해진다):

1. **상태**(`CreateStates`).
   - 첫 차례: `subTrees` 중 Subtree 종류가 아닌 것마다 전위 깊이 우선으로 번호를 준다. 자식 중 Subtree 종류는 건너뛴다(부모의 자식 범위에 들지 않는다). 꺼진(`enabled` 거짓) 상태도 번호를 받는다.
   - 둘째 차례(UE 829–846): `subTrees` 항목마다 stack 깊이 우선으로 위계 전체를 돈다. `pop` 뒤 자식을 차례대로 `push`하므로 자식을 **뒤에서부터** 방문한다(형제 Subtree A·B면 B가 먼저). 만난 Subtree 종류 상태는 부모 없는 frame 뿌리로 첫 차례와 같은 전위 번호를 받는다. SR1에서는 Subtree를 만나면 `Unsupported` Error다(3.5절).
   - 둘째 차례는 방문 집합을 둔다: 상태마다 한 번만 push하고, 다시 만난 상태는 Error `... is reached twice`와 `InvalidArgument` 뒤 push하지 않는다. 첫 차례는 Subtree 자식을 건너뛰므로 Subtree를 거친 순환(일반 A → Subtree S → A)이나 두 부모 아래 Subtree는 첫 차례에서 보이지 않는다 — 방문 집합이 이것을 막아 순회가 늘 끝난다. 첫 차례가 Error면 둘째 차례로 가지 않는다.
   - 상태마다: 압축 상태의 `Parent`(frame 안 부모), `ChildrenBegin`(자기 다음 번호), `ChildrenEnd`(마지막 자손 다음 번호 — 다음 형제), `Depth`, 이름·태그·종류·선택 방식·켜기·선행 검사 마커를 채우고 편집 부모를 기록한다. 부모가 없으면 frame을 하나 더한다(`StateTreeCompactFrame { rootState; numberOfTasksStatusMasks; }`).
   - 빈 참조 자식·`subTrees` 항목은 Warning `State Tree ({Asset}) state ({State}) has a missing child state`(맨 위는 `State Tree ({Asset}) has a missing root state`) 뒤 건너뛴다. UE는 말없이 건너뛴다 — 다른 점이다.
   - 같은 상태가 두 번 나오면(두 부모·순환) Error `State Tree ({Asset}) state ({State}) is reached twice`와 `InvalidArgument`다.
   - 상태 수가 0xFFFC를 넘으면(번호가 특별 값 0xFFFC–0xFFFF에 닿으면) Error `State Tree ({Asset}) has more than {Limit} states`와 `CapacityExceeded`다. UE는 `IsValidCount16`(≤ 0xFFFF)만 봐 번호가 Stopped·Failed·Succeeded와 겹칠 수 있다 — Rocks가 고친 다른 점이다.
   - 깊이가 `MaxActiveStates`(8) 이상이면 Error `State Tree ({Asset}) state ({State}) exceeds the maximum depth of execution ({Limit})`와 `CapacityExceeded`다(UE는 4단계에서 같은 조건을 본다).
   - 뿌리 frame이 없으면 Error `State Tree ({Asset}) has no root state`와 `InvalidArgument`다.
2. **evaluator**(`CreateEvaluators`): 노드 배열 맨 앞. 빈 참조는 Warning `State Tree ({Asset}) has a missing evaluator` 뒤 건너뛴다(UE는 말없이 — 다른 점).
3. **전역 task**(`CreateGlobalTasks`): 그다음. 빈 참조는 Warning `State Tree ({Asset}) has a missing global task` 뒤 건너뛴다(UE는 말없이). 전역 task 수 > 32면 Error `State Tree ({Asset}) exceeds the maximum number of global tasks (32)`. 완료 mask는 시작 bit 0이다(아래).
4. **상태 task와 매개변수 자리**(`CreateStateTasksAndParameters`): 상태 번호 순. 상태마다 활성 자리 첫 번호 = 부모 첫 번호 + 부모 자리 수(뿌리는 0)이고, 자리는 매개변수(3.8절) → task 순이다(필요 event는 자리를 쓰지 않는다 — SRD61). 빈 task 참조는 Warning `State Tree ({Asset}) state ({State}) has a missing task` 뒤 건너뛴다(UE는 말없이). task 수 > 32면 Error `State Tree ({Asset}) state ({State}) exceeds the maximum number of tasks (32)`, 자리 수 > 255는 `CapacityExceeded`. 완료 mask는 부모의 다음 bit(뿌리는 전역 task 끝 bit)에서 시작하고 frame의 mask 수를 갱신한다.
5. **전환과 enter condition**(`CreateStateTransitions`): 상태 번호 순으로 상태마다 enter condition(노드 배열에 이어 붙임) → 전환마다 [압축 전환 → 그 condition]이다.
   - enter condition 중 실행 condition의 `ShouldCallStateChangeEvents()`가 하나라도 참이면 상태 마커 `hasStateChangeConditions`(UE 1458–1470).
   - 빈 전환 참조는 Warning `State Tree ({Asset}) state ({State}) has a missing transition` 뒤 건너뛴다(UE struct 배열에는 빈 원소가 없다). 같은 전환 객체가 두 자리에 나오면 Error `State Tree ({Asset}) transition ({Transition}) is used twice`.
   - 전환: trigger·우선순위·변화 규칙·켜기·지연을 옮긴다. 처리 순서는 UE 그대로다: 지연 옮기기 → 선택 방식 TryFollowTransitions 상태의 지연 전환 Warning `Transition to '{Target}' with delay will be ignored during state selection.`(완료 계열도 지우기 전이라 Warning이 난다. UE 1650–1654처럼 `delayTransition` 마커만 보므로 지연 값이 0이어도 난다) → 완료 계열 trigger(OnStateCompleted·Succeeded·Failed)는 우선순위 None·지연 지우기, 대상 None이면 Error `State completion transition to '{Target}' must have transition to valid state, 'None' not accepted.`. 3.5절 SR1 규칙 때문에 SR1에서 지연이 남는 것은 완료 계열뿐이다.
   - 대상 풀기(UE `ResolveTransitionStateAndFallback`): GotoState는 id로 찾고(없으면 Error `Failed to resolve transition to state '{Target}'.`, 대상 선택 방식 None이면 Error `The target State '{Target}' is not selectable, it's selection behavior is set to None.`, 편집 뿌리가 다르면 Warning `Target state '{Target}' is in different subtree. Verify that this is intentional.`), Parent는 편집 부모(없으면 — 맨 위 상태 — Error `Failed to resolve transition, there's no selectable parent state.`), NextState·NextSelectableState는 편집 부모의 자식 중 자기 뒤에서 켜져 있고 선택 방식이 None이 아닌 첫 형제(없거나 맨 위 상태면 Error `Failed to resolve transition, there's no selectable next state.`), NextParent·NextSelectableParent는 편집 부모의 그런 다음 형제(없으면 Error `Failed to resolve transition, there's no selectable next state for the parent state.`), Succeeded·Failed는 특별 handle, None은 무효 handle이다. 형제 찾기는 빈 자식 참조를 건너뛴다(UE `GetNextSelectableSiblingState`는 null 자식을 역참조한다). NextSelectable 둘은 fallback NextSelectableSibling, 나머지는 None.
   - 상태 마커: 켜진 전환의 trigger로 `hasTickTriggerTransitions`·`hasCompletedTriggerTransitions`·`hasSucceededTriggerTransitions`·`hasFailedTriggerTransitions`·`hasEventTriggerTransitions`(9.3절)를 모은다(delegate 마커는 SR3c).
   - 상태 하나의 enter condition·전환·전환 하나의 condition 수는 255 이하(uint8 — 넘으면 `CapacityExceeded`).
6. **condition 식**(`CreateConditions`): 목록 첫 항은 Operand Copy·들여쓰기 0, 나머지는 자기 `expressionOperand`, 들여쓰기는 [0, `MaxExpressionIndent`(4)]로 자른다(UE `Clamp`). `DeltaIndent` = 다음 항 들여쓰기 − 자기 들여쓰기(마지막은 0까지).
   - 빈 condition 참조는 Error `State Tree ({Asset}) state ({State}) has a missing condition`과 `InvalidArgument`다. UE도 빈 condition은 `CreateNode`가 null이라 컴파일이 실패한다(`Failed to create state enter condition.`·`Failed to create condition for transition to '%s'.`). 건너뛰면 식의 들여쓰기가 다시 계산돼 뜻이 조용히 바뀐다.
   - 편집 값 Copy는 Error `State Tree ({Asset}) condition ({Node}) uses the Copy operand`다(UE는 Hidden 값이라 편집기가 막는다. 실행기는 첫 항이 아닌 Copy를 "앞 결과 대체"로 정의한다 — 데이터로 들어온 경우를 막는다).
   - Multiply는 consideration 전용이라 condition의 첫 항이 아닌 자리에서 Error `State Tree ({Asset}) condition ({Node}) uses the Multiply operand`다(UE 실행기 `TestAllConditions`는 `checkf(false, "Unhandled operand")`로 멈춘다 — Shipping에서는 값이 그대로다). 첫 항은 편집 값과 상관없이 Copy라 Multiply여도 Error가 아니다(UE도 첫 항 편집 값을 보지 않는다).
   - ForcedTrue·ForcedFalse는 그대로 옮긴다(UE Info 로그는 들이지 않는다).
7. **노드 하나 만들기**(`CreateNode`·`CreateTask`·`CreateEvaluator`): 노드 번호를 주고(16 bit — 넘으면 `CapacityExceeded`), `CreateRuntimeNode`를 부른다(실패는 Error `State Tree ({Asset}) node ({Node}) can't be created: {Error}`와 그 오류). 실행 노드 종류가 자리와 다르면 Error `... created a runtime node of another kind`와 `InvalidArgument`. instance 기본값이 있으면 template 기본값 테이블에 복사한다(3.8절). 노드 하나가 두 자리에 나오면 Error `State Tree ({Asset}) node ({Node}) is used twice`.
8. **id와 이름 테이블**: 상태 id → handle, 노드 id → 번호, 전환 id → 번호(UE `IDToStateMappings` 등 — 기록 전환·debugger). 상태·전환·노드 id가 비었거나 에셋 안에서 겹치면 Error `State Tree ({Asset}) {Kind} ({Name}) has an empty id`·`... id {Id} is used twice`와 `InvalidArgument`다. 매개변수 id(SR2c2)도 함께 겹침을 본다. 빈 매개변수 id는 묶음이 비어 있지 않을 때만 Error다(8.3절)(SRD20 — 기록 전환이 다른 process에서 같은 대상을 가리켜야 하고, binding 소스 id(SR2)가 하나를 가리켜야 한다).
   - 선행: Strata StateTree 편집의 복사·붙여넣기·복제는 이 id를 다시 발급해야 한다(LZ5c2a1 Text 키 재발급과 같은 자리의 hook). 그 hook 없이 복제하면 정상 편집이 컴파일 Error가 된다 — Strata StateTree 편집 단계의 선행으로 적는다.
8a. **property binding**(SR2b2 — 7.4–7.7절): id 검사가 끝난 뒤(소스·대상 id를 id 테이블로 찾으므로 id가 겹치지 않아야 한다), 실행 데이터 마무리(9단계 전 SR1b 마커·평가 범위) 앞이다. 대상 노드 번호 순으로 binding을 풀어 복사 묶음을 만든다. UE는 노드를 만들며 묶음을 만들지만 결과(노드별 묶음·묶음 안 순서)는 같다.
9. 실패하면 만든 실행 노드·기본값을 모두 소멸한다(누수 없음).

**완료 mask**(UE `MakeCompletionTasksMask`, mask 형식 uint32):
- 상대 bit i = task i(켜져 있고 `consideredForCompletion`이면 1). 완료에 드는 task가 하나도 없으면 상태 자신의 완료 bit를 상대 위치 N(task 수 — task bit들 **위**)에 두고 1로 한다. 필요한 bit 수 = N(+1).
- 시작 bit에서 필요한 bit가 다음 uint32로 넘어가면 새 uint32의 0 bit에서 시작하고 끝 bit = 새 mask 번호 × 32 + 필요 bit 수다. 아니면 mask를 시작 bit의 uint32 안 위치만큼 밀고 끝 bit = 시작 bit + 필요 bit 수다.
- 결과는 mask·mask 번호(uint32 배열 번호 — 255 이하)·첫 bit 위치·끝 bit 위치다.
- 필요 bit 수 > 32면 Error `State Tree ({Asset}) {Where} needs more than 32 completion bits`와 `CapacityExceeded`다. UE는 task 32개가 모두 완료 제외일 때 33 bit를 uint32에 밀어 자기 bit가 사라진다(mask 0 — UE 주석이 문제라고 한 값). Rocks가 막는 다른 점이다.
- 전역 task는 시작 bit 0이고, 0개여도 자기 bit 하나를 쓴다. 뿌리 상태는 전역 task 끝 bit에서 시작하므로, 전역 task가 0개면 bit 1에서 시작한다.

### 3.8 template과 instance data 배치

`StateTreeTemplate`(`StateTree/StateTreeTemplate.h`)은 에셋 하나의 불변 실행 사본이다. `SharedPtr<const StateTreeTemplate>`으로 나눈다. template끼리 서로 쥐지 않는다(1.3절 — 연결 에셋은 instance data의 template 테이블, SR4).

| 칸 | 뜻 |
|---|---|
| `States()` | `StateTreeCompactState` 배열(UE `FCompactStateTreeState` 중 SR1 칸: 이름·태그·부모·자식 범위·enter condition 범위·전환 범위·task 범위·매개변수 handle·완료 mask·mask 번호·첫 bit·완료 방식·task 수·켜진 task 수·instance 자리 수·깊이·종류·선택 방식·켜기·선행 검사·`hasStateChangeConditions`·전환 마커 4개. 매개변수 복사 묶음 `parameterBindingsBatch`와 `copyParameterBindingsOnTick`은 SR2c2, 실행 마커는 SR1b, 필요 event 서술과 event·OnlyOnEvents 마커는 SR3a(9.3절), delegate 마커는 SR3c, 일정 tick 마커는 SR3d) |
| `Transitions()` | `StateTreeCompactTransition`(condition 범위·대상·지연·trigger·우선순위·fallback·변화 규칙·켜기) |
| `Frames()` | `StateTreeCompactFrame` |
| `Nodes()` | 실행 노드 배열(번호 순) |
| `EvaluatorsBegin/Num`·`GlobalTasksBegin/Num`·`CompletionGlobalTasksMask`·`CompletionGlobalTasksControl` | 전역 범위 |
| `InstanceTemplates()` | instance 기본값 테이블(아래) |
| `GlobalInstanceDataNum()` | 전역 자리 수 |
| `DefaultParameters()` | 전역 매개변수의 기본값(에셋 묶음의 사본 — 8.3절, SR2c2) |
| `FindState(Guid)`·`FindNode(Guid)`·`FindTransition(Guid)` | 이름 테이블 |
| `AssetName()`·`Asset()` | 설명·같은 에셋 판정 |
| `NeedsTagDictionary()` | SRD6 마커(event 서술의 태그가 켠다, 9.3절 — 태그 시작 상태는 Start 인자라 사전 필요를 Start가 판정한다, SRD36) |
| `Copies()`·`CopyBatches()`·`CopySteps()`·`BindingTypes()` | property binding 복사 표·묶음·공용 값 자리 단계 pool·binding이 쓰는 형식 lease(7.7절 — SR2b2) |
| `PropertyReferences()` | property ref가 가리키는 소스 자리 표(ref의 번호가 이 표의 칸 — 8.7절, SR2c3) |

**instance 기본값 테이블**: 항목마다 `{ TypeLease type; 기본값(type 크기·정렬로 template allocator에 만든 값) }`. 노드의 `InstanceDefaults()`를 형식의 복사 op로 복사해 만든다(복사 op가 없는 형식은 Error `State Tree ({Asset}) node ({Node}) instance data type {Type} can't be copied`). template 소멸이 값을 소멸한다.

**자리 번호 규칙**(UE 그대로 — 종류마다 다르다):
- **전역 자리**(`GlobalInstanceData`): 번호 = 지금까지의 전역 자리 수다(UE `InstanceStructs.Num()`). instance data가 없는 evaluator·전역 task는 자리를 차지하지 않고 handle이 무효다 — 다음 노드가 그 번호를 쓴다. Start가 모두 만들고 Stop이 소멸한다(SR1b).
- **활성 자리**(`ActiveInstanceData`): 상태마다 [매개변수 자리 → task 자리들]. 빈 참조가 아닌 task는 instance data가 없어도 늘 자리 하나를 차지하고(UE `InstanceDataIndex++`) 자리 수에 든다. instance가 없으면 그 task의 handle과 기본값 번호만 무효다. 상태 첫 번호 규칙(3.7절 4) 때문에 활성 경로 하나의 자리는 겹치지 않는 연속 번호다. 들어갈 때 만들고 나갈 때 소멸한다(SR1b).
  - 매개변수 자리: UE는 상태마다 `FCompactStateTreeParameters` 자리를 늘 만든다. Rocks는 리플렉션 struct `StateTreeCompactParameters { ROCKS_PROPERTY() PropertyBag parameters; }`(UE `FCompactStateTreeParameters`)를 자리 형식으로 두고, 기본값은 에셋 상태 묶음의 사본이다(SR2c2 — 8.3절). 매개변수가 없는 상태는 빈 묶음이다.
- **condition 자리**(`EvaluationScopeInstanceData`): UE 5.8 기본(`bEnableConditionWithEvaluationScopeInstanceData` 참)처럼 condition instance data는 평가하는 동안만 산다. 번호 = 지금까지의 평가 범위 자리 수이고 instance가 없으면 자리가 없다. 평가 범위 버퍼(식 하나의 크기·정렬 합 — enter condition 목록·전환마다)는 SR1b 실행기가 쓴다.

`StateTreeInstanceData`(`StateTree/StateTreeInstanceData.h`): 컴포넌트가 가진 실행 상태다(1.3절). SR1a는 만들기·소멸과 전역 자리만 둔다.
- `StateTreeInstanceData(Allocator&)`, `Initialize(SharedPtr<const StateTreeTemplate>) → Result<void>`(SR1a: 전역 자리를 기본값 복사로 만든다 — 실패하면 만든 것을 소멸하고 그 오류. SR1b부터 template만 쥐고 전역 자리는 Start가 만든다 — 4.3절·SRD25), `Reset()`(모든 자리 소멸·template 놓기).
- 활성 자리·활성 상태·frame·완료 상태는 SR1b가 더한다.
- 자리 값 접근은 `StateTreeDataHandle`로 한다(`GetMutable(handle) → void*`, 형식 확인 `TypeOf(handle)`).
- 자리 저장은 기본값 표처럼 `{ TypeLease, 값 byte }`이고 InstancedStruct가 아니다(매개변수 자리 `StateTreeCompactParameters`는 묶음을 담아 InstancedStruct에 넣을 수 없다 — 2.3절).

### 3.9 패키지

- `StateTree`·`StateTreeState`·`StateTreeTransition`·노드 클래스는 에디터·쿠킹 패키지에 저장한다. 상태·전환·노드는 에셋 하위 객체다.
- 이 클래스들은 WorldOnly가 아니다(에셋 Registry 정책 `rejectWorldOnly`).
- template은 저장하지 않는다(SRD2).

### 3.10 시험(SR1a)

새 파일 `StateTree/Tests/StateTreeCompileTests.cpp`(EngineTests). 시험 노드는 `StateTreeTestFixtures`의 `state_tree_fixture::TestTask`·`TestTaskNoInstance`·`TestCondition`·`TestEvaluator`·`TestEvaluatorNoInstance`(instance data 형식 `TestTaskInstanceData { int32 value; }` 등, 만들기 실패·다른 종류 실행 노드, `liveCounter`로 실행 노드 생존 수)다.

| 시험 | 내용 |
|---|---|
| `StateTreeCompile_StateOrder` | 전위 번호·부모·자식 범위·다음 형제·깊이·frame, 꺼진 상태도 번호, 빈 자식·맨 위 Warning, 두 번 나온 상태·순환 Error(둘째 차례로 가지 않음), Subtree 자식을 거친 순환과 두 부모 아래 Subtree(Unsupported와 reached twice Error가 함께 나고 끝남), 깊이 8 Error, 한 단계의 서로 다른 Error는 첫 코드를 돌려줌, 뿌리 없음 |
| `StateTreeCompile_NodeOrder` | 노드 번호(evaluator → 전역 task → 상태 task(상태 순) → 상태마다 enter condition → 전환 condition), 데이터 handle, 노드 id 테이블, 두 자리 노드·두 자리 전환 Error, 빈 evaluator·전역 task·task·전환 Warning |
| `StateTreeCompile_InstanceLayout` | 상태별 첫 자리(부모 다음)·매개변수 자리·task 자리, instance 없는 상태 task가 자리를 차지함, instance 없는 evaluator가 다음 번호를 당김, 전역 자리 수, 기본값 복사(노드 필드 값), 강한 참조 멤버(복사 op 없음) Error |
| `StateTreeCompile_CompletionMask` | task 수·완료 제외·꺼진 task·빈 상태(자기 bit가 task bit 위), 전역 task 0개도 bit 0을 쓰고 뿌리가 bit 1에서 시작, 32 bit 넘김(다음 mask·끝 bit), frame mask 수, 전역 task 33개 Error, task 32개 모두 완료 제외(33 bit) Error |
| `StateTreeCompile_Transitions` | 대상 종류 8개 풀기와 fallback, 맨 위 상태의 Parent·Next* Error, 빈 형제 건너뜀, 완료 trigger 우선순위 None·지연 지움·None 대상 Error, TryFollowTransitions 상태의 완료 전환 지연 Warning(지우기 전·지연 값 0 포함), 꺼진 상태로 GotoState 허용, 선택 방식 None 대상 Error, 다른 subtree Warning, 상태 마커 |
| `StateTreeCompile_ConditionExpression` | 첫 항 Copy·들여쓰기 자르기·DeltaIndent, 빈 condition Error(enter·전환), Copy·Multiply 편집 값 Error(첫 항 Multiply는 무시), 평가 방식 옮김, `hasStateChangeConditions` |
| `StateTreeCompile_Unsupported` | SR1이 받지 않는 종류(맨 위·자식 Subtree 포함)·선택 방식·trigger·완료 계열 아닌 지연의 `Unsupported` Error(값마다) |
| `StateTreeCompile_Failures` | 노드 만들기 실패 전파·빈 포인터·다른 종류, 실패 뒤 실행 노드 누수 없음, 상태·전환·노드 id 빈 값·중복 Error, 읽지 못하는 노드 이름(다른 name pool)은 그 오류로 실패, 모든 자리의 할당 실패 전파·누수 없음 |
| `StateTreeCompile_Limits` | 상태 수 0xFFFC 받음·넘으면 Error(특별 값 충돌 없음) — 큰 시험은 생성 도우미로 |
| `StateTreeCompile_Deterministic` | 같은 에셋 두 번 만들기의 번호·테이블이 같음, 패키지 왕복 뒤에도 같음 |
| `StateTreeInstanceData_GlobalSlots` | Initialize가 전역 자리를 기본값으로 만들고 Reset이 소멸(생존 수), 만들기 실패 뒤 소멸 |
| `StateTreeAsset_PackageRoundTrip` | 에디터 패키지 왕복(상태·전환·노드 하위 객체·condition 식 칸·instance 필드), 재저장 byte |

SR4 시험 예정(지금 규칙만 정함): 둘째 차례 순서(형제 Subtree 뒤에서부터), 일반 상태 아래 Subtree가 부모 없는 frame 뿌리(태그로 그 Subtree에서 시작하면 그 Subtree가 frame 뿌리 — 5.2절), 중첩 Subtree의 편집 부모와 압축 부모.

### 3.11 결정

| 번호 | 결정 | 까닭 |
|---|---|---|
| SRD16 | SR1을 SR1a(에셋·컴파일·배치)·SR1b(실행기 핵심)·SR1c(시작 인자·나눠 부르는 Tick·요청 API)로 나눈다 | UE 실행기 8,400줄. AI2 나눔과 같은 크기 |
| SRD17 | instance data 기본값은 에셋 노드의 형식 있는 필드다(`InstanceDefaults` = `StateTreeInstanceDefaults::Of(field)`). 객체 참조는 weak, 에셋은 soft | InstancedStruct는 묶음을 담지 못한다(2.3절). 형식을 필드에서 끌어내 어긋남이 없다. 강한 참조는 복사 op가 없다 |
| SRD18 | 뒤 단계 값(종류·선택 방식·trigger·완료 계열 아닌 지연)은 그 단계 전까지 컴파일 `Unsupported` Error다 | 조용히 다른 동작으로 돌지 않게 한다. 에셋 칸은 그 단계가 더한다 |
| SRD19 | 번호 규칙은 UE 그대로(상태 전위와 둘째 차례·노드 순서·자리 종류별 번호)이고 condition instance는 평가 범위다(UE 5.8 기본) | 기록 전환·debugger 번호가 UE와 같은 뜻이다. 결정성(SRD2 (3)) |
| SRD20 | 상태·전환·노드의 중복 사용, id 빈 값·중복, 빈 condition, 편집 값 Copy·condition Multiply는 컴파일 Error다. 빈 evaluator·task·전환·자식은 Warning 뒤 건너뛴다 | UE는 편집기가 막거나(Copy·중복) 컴파일이 실패하거나(빈 condition) assert한다(Multiply). Rocks는 데이터가 다른 길로도 들어온다(도구·import). 빈 칸 건너뛰기는 UE와 같은 결과이고 Warning만 더한다 |
| SRD21 | UE 결함 둘을 고친다: 상태 번호가 특별 handle 값과 겹치지 않게 상한 0xFFFC, 완료 bit가 32를 넘는 상태는 Error | UE는 둘 다 검사가 없어 잘못된 handle·mask 0이 된다 |

### 3.12 SR1a 구현 결정

- **fixture 모듈 소스**: `InstanceDefaults`의 `Of(instance)`가 instance struct의 생성 헤더(`GeneratedType<T>`)를 필요로 하고, 손으로 쓴 공개 헤더는 형식별 생성 헤더를 include하지 않는다. 그래서 노드 본문(`CreateRuntimeNode`·`InstanceDefaults`)은 fixture 모듈 `.cpp`에 두고 모듈 진입점을 둔다(`WorldTestFixtures`와 같다). 시험 노드: `TestTask`·`TestTaskNoInstance`·`TestStrongTask`(강한 참조 instance `TestStrongInstanceData` — 3.8절 Error)·`TestCondition`(`hasInstance`·`stateChangeEvents`)·`TestEvaluator`·`TestEvaluatorNoInstance`. 공통 칸 `failCreate`(InvalidArgument)·`returnNull`(빈 포인터 성공)·`wrongKind`(다른 종류 실행 노드)·`liveCounter`.
- **컴파일러 파일**: `StateTreeCompiler`(rocks 이름공간 클래스 — template·실행 노드·빌드 문맥의 friend)를 `Private/StateTreeCompilerInternal.h`에 선언하고 본문을 셋으로 나눈다 — `StateTreeCompiler.cpp`(순서·상태·id 테이블·이름), `StateTreeCompilerNodes.cpp`(evaluator·전역 task·상태 task·노드 하나·완료 mask), `StateTreeCompilerTransitions.cpp`(enter condition·전환·condition 식).
- **오류 흐름**: 데이터 오류는 로그하고 첫 코드를 기억한 뒤 단계를 이어 가고, 단계 끝에서 실패한다(3.7절). 이어 갈 번호가 없는 상한(상태 0xFFFC·노드 0xFFFF·전환 0xFFFF·기본값 테이블 0xFFFF)과 할당·빌리기 실패는 바로 멈춘다. 상한으로 멈출 때도 반환 오류는 기억한 첫 코드다.
- **상한 추가**: 기본값 테이블 번호(`StateTreeIndex16`)와 전환 번호(`FindTransition`)가 16 bit라 넘으면 Error `State Tree ({Asset}) has more than {Limit} instance defaults`·`... transitions`와 `CapacityExceeded`다(UE도 같은 16 bit 번호를 쓴다). 목록 상한(3.7절 5 — uint8 칸)은 `State Tree ({Asset}) {Where} has more than {Limit} conditions`·`... transitions`다.
- **상태 자리 수**: 매개변수 하나 + task(≤ 32)라 255를 넘을 수 없다. 3.7절 4의 "자리 수 > 255는 `CapacityExceeded`"는 실행 검사 대신 정적 확인(`static_assert`)으로 둔다.
- **진단 자리 문구**: `{Where}`는 `state (이름)`·`state (이름) transition (객체 이름)`·`global tasks`다. 상태 이름은 `name`(비면 객체 이름), 전환은 객체 이름이다. UE 문구를 옮긴 전환 진단은 `State Tree ({Asset}) {Where}: <UE 문구>`다.
- **시험 파일**: 3.10절 시험을 셋으로 나눈다 — `StateTreeCompileTests.cpp`(StateOrder·NodeOrder·InstanceLayout·CompletionMask·Limits), `StateTreeCompileTransitionTests.cpp`(Transitions·ConditionExpression·Unsupported·Failures — 할당 실패 전 자리 누수 없음 포함), `StateTreeAssetTests.cpp`(Deterministic·InstanceData_GlobalSlots·PackageRoundTrip). 공용은 `StateTreeTestSupport.h`(로그 기록·생존 블록을 세는 실패 allocator·트리 만들기)와 기대 문구 `StateTreeCompileMessages.h`다.
- **실행 노드 기반 생성자**: `StateTreeRuntimeNode` 생성자는 private이고 종류 기반 셋(`StateTreeRuntimeTask`·`StateTreeRuntimeCondition`·`StateTreeRuntimeEvaluator`)만 friend다. 그래서 `Kind()`와 실제 형식이 늘 맞아 컴파일러가 종류를 확인한 뒤 그 기반으로 바꿀 수 있다.
- **노드 이름**: 노드 이름은 실행 데이터(template 글자 테이블)라 이름 풀이(name pool 없음·lease 실패)나 할당이 실패하면 컴파일이 그 오류로 실패한다. 진단 문구의 이름은 실패하면 `(unknown name)`으로 남는다(진단은 결과를 바꾸지 않는다). 진단 자리 문구는 로그할 때만 만든다.
- **instance data 소멸**: `Reset`·`Initialize` 실패는 자리를 역순 소멸하고 저장소까지 놓는다(`Array::Empty`).

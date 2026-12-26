# StateTree — 1. 범위·모듈·단계·결정

[목차](README.ko.md)

## 1. 범위·모듈·단계·결정

### 1.1 범위

UE 5.8 `StateTreeModule`과 `GameplayStateTreeModule`의 런타임 몫이다. 크기는 `ST/`의 헤더 70개(Public 58개), cpp 약 22,700줄이다. 그중 실행기(`StateTreeExecutionContext.cpp`)가 8,400줄이다.

- **에셋과 상태 계층**: `UStateTree`. 상태(`UStateTreeState`)에는 다음이 있다:
  - 종류: State·Group·Linked·LinkedAsset·Subtree;
  - 선택 방식: None·TryEnterState·TrySelectChildrenInOrder·AtRandom·WithHighestUtility·AtRandomWeightedByUtility·TryFollowTransitions;
  - task 완료 방식: Any·All;
  - 태그(시작 상태 지정·조회), 켜기(`bEnabled`), 사용자 tick 주기(`bHasCustomTickRate`·`CustomTickRate`), 들어갈 때 필요한 event, 자식으로 곧바로 들어갈 때 선행 검사(`bCheckPrerequisitesWhenActivatingChildDirectly`), 가중치, 상태 매개변수와 Tick마다 binding 복사(`bCopyParameterBindingsOnTick`), task 하나만 허용하는 스키마의 `SingleTask`.

  전환(`FStateTreeTransition`)에는 다음이 있다:
  - trigger: OnStateCompleted·Succeeded·Failed·OnTick·OnEvent·OnDelegate;
  - 대상: GotoState·Succeeded·Failed·NextState·NextSelectableState·Parent·NextParent·NextSelectableParent(`ST/Public/StateTreeTypes.h:76-105`);
  - 우선순위: Low–Critical;
  - 전환 condition(`FStateTreeTransition::Conditions` — 식은 condition 노드와 같다), 켜기(`bTransitionEnabled`), 필요 event(tag·payload struct — `FCompactEventDesc`)와 소비(`bConsumeEventOnSelect`);
  - 지연(무작위 편차 포함), 재활성 규칙, fallback.
- **에셋 단위 규칙**: 상태 선택 규칙 `StateSelectionRules`(`StateTreeTypes.h:110` — 기본은 CompletedTransitionStatesCreateNewStates·CompletedStateBeforeTransitionSourceFailsTransition), 전역 task 완료 방식.
- **노드 다섯 종류**: task(`EnterState`·`Tick`·`ExitState`·`StateCompleted`·`TriggerTransitions`), condition(`TestCondition`, 평가 방식 Evaluated·ForcedTrue·ForcedFalse), evaluator(`TreeStart`·`Tick`·`TreeStop`), consideration(`GetScore` — utility 선택), property function(`Execute` — binding 값을 계산한다).
  - 식: condition·consideration은 연산자(And·Or, consideration은 Multiply도 — `StateTreeTypes.h:137-150`)와 들여쓰기(`MaxExpressionIndent` 4 — `:28`)로 식을 이룬다.
  - task 플래그(`ST/Public/StateTreeTaskBase.h:113-156`): `bShouldCallTick`·`bShouldCallTickOnlyOnEvents`·`bShouldCopyBoundPropertiesOnTick`·`bShouldCopyBoundPropertiesOnExitState`·`bShouldAffectTransitions`·`TransitionHandlingPriority`·`bConsideredForCompletion`·`bConsideredForScheduling`·`bShouldStateChangeOnReselect`·`bTaskEnabled`.
- **컴파일과 실행 데이터**: UE에서는 편집기 컴파일러(`STE/StateTreeCompiler`)가 편집 데이터를 압축 실행 테이블로 바꾼다:
  - 압축 테이블: `FCompactStateTreeState`·`FCompactStateTransition`·`FCompactStateTreeFrame`;
  - 노드 배열, 기본 instance data·공유 instance data, 이름 → handle 테이블.
- **instance data**: 다음을 담는다:
  - 노드별 instance data(struct; UE는 UObject도 받는다), 실행 runtime data, 평가 범위 data;
  - 활성 상태 경로(`FStateTreeActiveStates` — frame 하나 안의 깊이 최대 8)와 실행 frame(최대 8 — 연결 하위 트리·연결 에셋). RunParallelStateTree task는 frame이 아니라 따로 instance data를 갖고 event 대기열을 공유한다;
  - event 대기열(최대 64), 지연 전환, task 완료 상태 bit mask.
- **데이터 연결**:
  - 문맥 data: 스키마가 정한다(Actor·AiController 등);
  - 외부 data: linker가 찾는 subsystem·컴포넌트;
  - property binding: 소스 경로 → 대상 경로를 복사하는 묶음이고, 출력 binding도 있다;
  - 매개변수: 전역·상태·연결 에셋 매개변수가 있고, `FInstancedPropertyBag`(실행 중 정하는 struct)이다;
  - property ref.
- **event와 delegate**:
  - event는 `FStateTreeEvent`(tag·payload struct·origin)다. 보내기·소비가 있고, 상태에 들어갈 때 필요한 event를 지정할 수 있다;
  - delegate는 dispatcher·listener다(task가 알리고, 전환이나 다른 task가 듣는다).
- **실행기**: `FStateTreeExecutionContext`가 맡는 일:
  - Start(시작 인자 `FStartParameters` — `StateTreeExecutionContext.h:440-471`: 초기 전역 매개변수, 실행 확장 `FStateTreeExecutionExtension`, 공유 event 대기열, `RandomSeed`, 태그로 시작 상태 지정)·Tick·나눠 부르는 Tick(`TickUpdateTasks`·`TickTriggerTransitions` — `:1833`·`:1853`, RunParallel task가 쓴다)·Stop, 상태 선택, 전환 판정과 적용, 상태 들어가기·나가기;
  - task 완료와 상태 완료, 강제 전환, 일정 tick(잠들기 — 다음 tick 시각 보고);
  - 약한 실행 문맥(`FStateTreeWeakExecutionContext` — delegate 콜백이 task를 끝내는 길)과 그것이 잠깐 잡는 강한 문맥(`TStateTreeStrongExecutionContext` — `StateTreeAsyncExecutionContext.h:60`);
  - 기록 전환(`GetRecordedTransitions`·`ForceTransition` — `StateTreeExecutionContext.h:822-825`).
- **표준 노드**:
  - condition: 비교(Int·Float·Bool·Enum·Distance·Name)·Random·Object(IsValid·Equals·IsChildOfClass)·태그(SingleMatch·Match·ContainerMatch·Query);
  - consideration: Constant·FloatInput(response curve)·EnumInput;
  - task: Delay·DebugText·RunParallelStateTree;
  - property function: Boolean algebra·Float·Int·Interval·Transform·Actor.
- **Gameplay 연결(`GameplayStateTreeModule`)**:
  - `UStateTreeComponent`: `UBrainComponent` 파생, gameplay task owner, 연결 에셋 override, event 보내기, 일정 tick;
  - 스키마: `UStateTreeComponentSchema`(문맥 Actor 클래스)·`UStateTreeAIComponentSchema`(AI 컨트롤러 클래스), `UStateTreeAIComponent`;
  - AI task: `FStateTreeMoveToTask`·`FStateTreeRunEnvQueryTask`;
  - behavior tree task: `UBTTask_RunStateTree`·`UBTTask_RunDynamicStateTree`;
  - AI condition 기반.
- **확장(뒤 단계)**:
  - 스크립트 노드(UE `*BlueprintBase` — Sparks);
  - debugger trace와 실행 기록(UE `StateTreeTrace`·`StateTreeDebugger`);
  - 실행 중 검증(`StateTreeRuntimeValidation`).

범위 밖:

| 항목 | 처리 |
|---|---|
| StateTree 편집기(트리 편집·binding UI·debugger 창) | Rocks Strata. 데이터와 컴파일 진단은 이 문서가 정한다 |
| `UStateTreeExtension`·`UStateTreeEditorDataExtension`(플러그인 확장 칸) | 쓰는 곳이 생길 때 |
| crash reporter 처리기 | Rocks는 공통 미니덤프 수집기가 있다 |
| UE deprecated 경로 | 들이지 않는다(5.8에서 deprecated인 enum 값·필드·`Compile(InstanceDataView, Messages)` 등) |
| 동작을 바꾸는 CVar(`StateTreeExecutionContext.cpp:38-80`) | 5.8 기본값을 고정 동작으로 들이고 옛 동작은 들이지 않는다: `TickGlobalNodesFollowingTreeHierarchy` 참, `GlobalTasksCompleteOwningFrame` 참, `CopyBoundPropertiesOnNonTickedTask` 거짓, `TargetStateRequiresTheSameEventForStateSelectionAsTheRequestedTransition` 거짓, `CaptureStateEventPayloadForSustainedState` 참, `SetDeprecatedTransitionResultProperties` 거짓 |
| `UStateTreeFunctionLibrary`·`UGameplayStateTreeBlueprintFunctionLibrary` | 스크립트 노드(SR7) 때 Sparks 함수로 |

### 1.2 모듈

| 모듈 | 위치 | 공개 의존 | 내용 |
|---|---|---|---|
| `StateTree` | `Engine/Source/Runtime/StateTree/` | `ObjectRuntime`·`CoreTypeBindings`·`AssetRuntime`·`CurveAssets`(consideration 응답 곡선)·`PropertyBinding`(복사 규칙·값 복사 — 7.7절)·`Tags`(태그 사전 `tags::TagDictionary` — Core·ObjectRuntime만 의존). private: `EngineAssets`·`ObjectSerialization` | 에셋, 노드 기반, 컴파일(template), instance data, 실행기, binding·매개변수, event·delegate, 표준 노드(Gameplay가 필요 없는 것) |
| `GameplayStateTree` | `Engine/Source/Runtime/GameplayStateTree/` | `StateTree`·`World`·`Gameplay`·`Ai`·`GameplayTasks`. `Navigation`은 의존하지 않는다 — MoveTo task는 `AiTaskMoveTo`(Ai)를 만들고 navmesh 질의는 그 뒤에 있다(UE는 `NavigationSystem` public이지만 쓰는 곳이 `AITask_MoveTo` 경유다) | `StateTreeComponent`·스키마 둘·`StateTreeAiComponent`, AI task·condition, behavior tree task 둘, World 객체를 쓰는 표준 노드(Actor property function, World 객체 handle을 보는 Object condition, DebugText — 나눔은 SR5 세부) |
| `PropertyBinding` | `Engine/Source/Runtime/PropertyBinding/` | `ObjectRuntime` | 경로 세그먼트 `PropertyBindingSegment`와 경로 풀기 `PropertyBindingPath`, 바꾼 매개변수의 규칙 `PropertyBagOverrides`(11.17절), 복사 판정 `PropertyCopyRules`, 값 복사 `PropertyCopyValues`, 끝·종류 `PropertyCopy`·`PropertyCopyEnd`·`PropertyCopyKind`, 묶음 멤버와 객체 필드를 잇는 `PropertyBagObjectLink`(13.4절). behavior tree 스크립트 노드와 Smart Object의 정의 매개변수([SmartObject 7.3절](../SmartObject/07-EqsScriptCollection.ko.md))도 쓴다(UE `PropertyBindingUtils`가 따로인 것과 같다) |

- 나눔은 Rocks 몫이다. UE `StateTreeModule`은 Engine·AIModule을 public 의존하고 DebugText task와 Object condition을 담지만, Rocks `StateTree`는 World를 모르고 World 객체를 쓰는 노드를 `GameplayStateTree`로 옮긴다. 시간은 Tick 인자로 받고, 문맥 객체와 태그 사전(`const tags::TagDictionary*` — 컴포넌트가 `World::Tags()`를 넘긴다)은 실행기 밖(스키마·컴포넌트)이 넣는다.
- 이름공간은 `rocks`이고 로그 범주는 `LogStateTree`(UE 이름)다. 모듈 할당기는 두지 않는다. instance data는 그것을 가진 쪽(컴포넌트)의 allocator를 쓴다.

### 1.3 에셋과 World의 경계

[AI 런타임](../AiRuntime/01-ScopeModulesStages.ko.md) 1.3절 규칙을 그대로 따른다:

- 에셋 쪽:
  - `StateTree`는 `Asset` 파생이다. 상태와 노드는 에셋 안 subobject이고, 에셋 안 참조는 `ObjectRef`다(자식 상태, 연결 에셋 Hard 참조).
  - World 객체(컴포넌트)는 에셋을 soft 참조로만 가리킨다.
  - 실행은 에셋에서 만든 **불변 template**(UE 컴파일 결과 대응)을 쓴다. template은 에셋 객체를 가리키지 않는다.
- template 만들기:
  - 에셋을 Borrow한 동안만 만든다.
  - 33장 공유 값으로 에셋마다 하나를 나눠 쓴다. template끼리는 서로 쥐지 않는다(연결 에셋 순환이 `SharedPtr` 순환이 되지 않게).
  - 연결 에셋(LinkedAsset 상태의 기본 에셋, override `StateTreeReferenceOverrides`, RunParallelStateTree·`BtTaskRunDynamicStateTree`의 에셋)은 behavior tree 정적 하위 트리(AID13)와 달리 실행 중 바뀐다. 그래서 묶음에 번호로 담지 않는다. 쓰는 쪽(컴포넌트)이 에셋 로드 때 쓸 수 있는 에셋의 template을 모아 instance data의 template 테이블(에셋 id → `SharedPtr<template>`)에 넣고, LinkedAsset frame을 올릴 때 override를 먼저 적용한 에셋 id로 테이블에서 찾는다. 테이블에 없으면 그 frame 선택이 실패한다(Error 한 번 — 로드되지 않은 에셋). 같은 에셋을 경로에서 두 번 부르지 않고(SRD87), 깊이는 frame 상한이 막는다. 세부는 10.10절이다.
- instance data(활성 상태·노드 instance·event·지연 전환)는 쓰는 template들을 `SharedPtr`로 쥐고 컴포넌트가 가진다.

### 1.4 실행 모양 요약

UE 5.8 `ST/Private/StateTreeExecutionContext.cpp` 흐름이다. 세부 순서는 각 단계 장에서 UE 줄 단위로 대조한다.

- **Start**(`:1461`):
  1. 문맥 data가 모두 있는지 검사한다.
  2. instance data를 template 기본값으로 만든다.
  3. evaluator `TreeStart`와 전역 task `EnterState`를 부르고, evaluator를 `Tick(0)`한다(`:1570`).
  4. 뿌리 frame에서 상태를 고른다(`SelectState`).
  5. 고른 경로의 task `EnterState`를 부모에서 자식 순으로 부른다.

  결과는 셋이다(`:1586-1633`): 전역 task가 Succeeded로 끝나거나 처음 고른 대상이 Succeeded면 tree가 Succeeded, 전역 task 실패·고를 상태 없음·Failed 대상이면 Failed, 그 밖은 Running이다.
- **Tick**(`:1812`):
  1. prelude(`:1754-1789`): 문맥 유효성 검사, 외부 data 수집(실패하면 Failed), 실행 상태 확인, 갱신 단계 표시(이 뒤로 들어온 Stop은 postlude까지 미뤄진다).
  2. 지연 전환의 남은 시간을 줄인다(`:1885-1888`).
  3. task를 Tick한다(`TickTasks`): 5.8 기본(`TickGlobalNodesFollowingTreeHierarchy`)에서는 frame 계층 순서대로 그 frame의 evaluator·전역 task를 먼저, 활성 상태 task를 부모 → 자식으로 Tick한다(`:1907-1911`). task 결과와 상태의 완료 방식(Any·All)으로 상태 완료를 정한다.
  4. 전환을 판정하고 적용한다(`TriggerTransitions`). 판정 순서(`:5782-5900`): 먼저 `RequestTransition` 요청, 다음 만료된 지연 전환, 다음 tick·event·delegate 전환과 task가 처리하는 전환(`TransitionHandlingPriority`)을 frame 끝에서 뿌리로·상태 자식에서 부모로 모아 우선순위로 고른다. 적용은 떠나는 상태의 `ExitState`(자식 → 부모), 새 상태의 `EnterState`(부모 → 자식)이고, 다시 고른 상태는 Changed·Sustained로 구분한다. `EnterState`가 실패하면 같은 Tick에 다시 고른다 — 판정·적용은 한 Tick에 최대 5번이다(`MaxIterations` — `:1979`).
  5. postlude(`:1791`): 미룬 Stop을 처리한다.

  일정 tick(잠들기)은 실행기가 아니라 컴포넌트가 Tick 뒤에 `GetNextScheduledTick`으로 처리한다(`GST/Private/Components/StateTreeComponent.cpp:146`).
- **완료**:
  - 뿌리 상태가 끝나거나 Succeeded·Failed 대상 전환을 타면 tree가 그 결과로 끝난다.
  - `Stop`은 남은 상태를 나가게 하고 전역 task·evaluator를 멈춘다.
- **선택**(`:6600`):
  - 상태의 enabled 여부, 필요한 event, enter condition을 본 뒤 선택 방식에 따라 자식으로 내려간다.
  - Linked·LinkedAsset 상태는 새 frame을 올린다(최대 8, 이은 경로는 상태 32개까지 — 10.9절).
  - utility 선택은 consideration 점수 × 가중치로 고른다.

### 1.5 이름 대응

| UE | Rocks |
|---|---|
| `UStateTree` | `StateTree`(`Asset` 파생) |
| `UStateTreeState`·`FStateTreeTransition`·`FStateTreeEditorNode`(편집 데이터) | `StateTreeState`(에셋 subobject)·`StateTreeTransition`(struct)·노드 subobject |
| `FCompactStateTreeState`·`FCompactStateTransition`·`FCompactStateTreeFrame`(컴파일 결과) | `StateTreeTemplate` 안 `StateTreeCompactState`·`StateTreeCompactTransition`·`StateTreeCompactFrame` |
| `FStateTreeCompiler` | `StateTreeCompiler`(런타임 모듈 — SRD2) |
| `FStateTreeNodeBase`·`FStateTreeTaskBase`·`FStateTreeConditionBase`·`FStateTreeEvaluatorBase`·`FStateTreeConsiderationBase`·`FStateTreePropertyFunctionBase` | 에셋 노드 `StateTreeNode`·`StateTreeTask`·`StateTreeCondition`·`StateTreeEvaluator`·`StateTreeConsideration`·`StateTreePropertyFunction`(리플렉션 클래스) + 실행 노드 `StateTreeRuntimeNode` 파생(C++ — SRD3) |
| `FStateTreeInstanceData` | `StateTreeInstanceData` |
| `FStateTreeExecutionContext`·`FStateTreeReadOnlyExecutionContext`·`FStateTreeMinimalExecutionContext`·`FStateTreeWeakExecutionContext`·`TStateTreeStrongExecutionContext` | `StateTreeExecutionContext`·`StateTreeReadOnlyExecutionContext`·(최소 문맥은 SR3에서 정함)·`StateTreeWeakExecutionContext`·`StateTreeStrongExecutionContext` |
| `FStartParameters`·`FStateTreeExecutionExtension` | `StateTreeStartParameters`·`StateTreeTickScheduler` |
| `EStateTreeRunStatus`·`EStateTreeStateType`·`EStateTreeStateSelectionBehavior`·`EStateTreeTransitionTrigger`·`EStateTreeTransitionType`·`EStateTreeTransitionPriority`·`EStateTreeTaskCompletionType`·`EStateTreeStateChangeType`·`EStateTreeFinishTaskType`·`EStateTreeExpressionOperand`·`EStateTreeSelectionFallback`·`EStateTreeTransitionChangeTypeRules`·`EStateTreeStateSelectionRules` | 같은 이름에서 `E`를 뗀다(`StateTreeRunStatus` 등) |
| `FStateTreeStateHandle`·`FStateTreeIndex16`·`FStateTreeDataHandle` | `StateTreeStateHandle`·`StateTreeIndex16`·`StateTreeDataHandle` |
| `FStateTreeActiveStates`·`FStateTreeExecutionFrame`·`FStateTreeTransitionResult` | `StateTreeActiveStates`·`StateTreeExecutionFrame`·`StateTreeTransitionResult` |
| `FStateTreeEvent`·`FStateTreeEventQueue`·`FStateTreeSharedEvent` | `StateTreeEvent`·`StateTreeEventQueue`·`StateTreeSharedEvent`(tag는 `tags::Tag`, payload는 `InstancedStruct<>`) |
| `FStateTreeDelegateDispatcher`·`FStateTreeDelegateListener` | `StateTreeDelegateDispatcher`·`StateTreeDelegateListener` |
| `FStateTreePropertyBindings`·`FPropertyBindingPath`·`FStateTreePropertyRef` | template 복사 표(`Copies()`·`CopyBatches()` — 7.7절)·에셋 `StateTreeBindingPath`(필드 id 세그먼트 — SRD50)·`StateTreePropertyRef` |
| `FInstancedPropertyBag`·`UPropertyBag` | Core `PropertyBag`(SR0 — SRD4) |
| `FStateTreeReference`·`FStateTreeReferenceOverrides` | `StateTreeReference`·`StateTreeReferenceOverrides` |
| `UStateTreeSchema`·`FStateTreeExternalDataDesc`·`FStateTreeLinker` | `StateTreeSchema`·`StateTreeExternalDataDesc`·`StateTreeLinker` |
| `UStateTreeComponent`·`UStateTreeAIComponent`·`UStateTreeComponentSchema`·`UStateTreeAIComponentSchema` | `StateTreeComponent`·`StateTreeAiComponent`·`StateTreeComponentSchema`·`StateTreeAiComponentSchema` |
| `FStateTreeAITaskBase`·`FStateTreeAIActionTaskBase`·`FStateTreeAIConditionBase`·`FStateTreeMoveToTask`·`FStateTreeRunEnvQueryTask` | `StateTreeAiTask`·`StateTreeAiActionTask`·`StateTreeAiCondition`·`StateTreeMoveToTask`·`StateTreeRunEnvQueryTask` |
| `UBTTask_RunStateTree`·`UBTTask_RunDynamicStateTree` | `BtTaskRunStateTree`·`BtTaskRunDynamicStateTree`(AI 런타임 이름 규칙) |
| 표준 노드 `FStateTreeCompareIntCondition` 등 | 접두 `StateTree` + 종류 이름(`StateTreeCompareIntCondition`·`StateTreeDelayTask`·…). 태그 condition은 `StateTreeTagMatchCondition` 등(Rocks 태그 이름) |

### 1.6 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| SR0 | Core `PropertyBag`: 이름·id·값 종류 서술로 실행 중 struct 배치를 만들고(XF10 런타임 struct), 값 읽기·쓰기, 서술 변경 뒤 값 옮기기, 저장 왕복을 한다(UE `FInstancedPropertyBag`) | XF10 |
| SR1 | `StateTree` 모듈 골격과 실행 핵심:<br>에셋·상태·전환·노드 기반(condition 식 — 연산자·들여쓰기·평가 방식 포함), 컴파일(계층·task·enter condition·전환 condition·전환 켜기 — binding 없이, 결정적), instance data, Start(시작 인자 중 태그 시작 상태 — `RandomSeed`는 SR3, SRD35)·Tick·나눠 부르는 Tick·Stop, 판정 반복 5;<br>선택(None·TryEnterState·TrySelectChildrenInOrder·TryFollowTransitions);<br>전환(완료·성공·실패·tick 전환, 대상 종류 전부, 우선순위);<br>task 완료 방식, evaluator·전역 task, 상태 변화 Changed·Sustained, `RequestTransition`·`FinishTask`.<br>세부 착수 때 다시 나눈다 | — |
| SR2 | 데이터 연결: 문맥 data·스키마, 외부 data·linker, property binding(복사 묶음·출력 binding·형 변환 규칙), 전역·상태 매개변수, property ref | SR0b(묶음 저장), SR1 |
| SR3 | event(대기열·소비·필요 event·OnEvent 전환·payload binding), delegate(dispatcher·listener·OnDelegate 전환), 전환 지연과 시작 인자 `RandomSeed`(실행 난수 stream — SRD35), 약한 실행 문맥, 일정 tick(잠들기) | SR2 |
| SR4 | 연결 하위 트리(Linked·Subtree)·연결 에셋(LinkedAsset)과 frame, 연결 에셋 override, utility·무작위 선택(consideration), property function, consideration·property function의 평가 범위 data(condition 평가 범위는 SR1b)·실행 runtime data, 상태 선택 규칙(fallback NextSelectableSibling은 SR1b). SR4a–SR4e로 나눈다(10.1절) | SR3 |
| SR5 | 표준 노드(1.1절 목록 중 World가 필요 없는 것) | SR4 |
| SR6 | `GameplayStateTree`: `StateTreeComponent`(BrainComponent·gameplay task owner·override·event·일정 tick)·스키마 둘·AI 컴포넌트, AI task(MoveTo·RunEnvQuery)·AI condition, behavior tree task 둘, World 객체를 쓰는 표준 노드, 에셋 로드(33장)·패키지 왕복. DebugText task는 화면 글자(엔진 런타임 45장)가 생긴 뒤 12.12절에서 더했다 | SR5, AI8 |
| SR7 | 스크립트 노드(Sparks — UE `UStateTreeTaskBlueprintBase`·`ConditionBlueprintBase`·`EvaluatorBlueprintBase`·`ConsiderationBlueprintBase`)와 UObject instance data. 선행(함수 리플렉션 FR3, Sparks 연동 EI10)은 끝났다. SR7a–SR7d로 나눈다(13.1절) | SR6, EI10 |
| SR8 | debugger trace·실행 기록(TraceSystem 위)과 실행 중 검증. 편집기 표시는 Strata, 화면 디버그 그리기는 CR23. SR8a–SR8c로 나눈다(14.1절) | SR6, [trace 시스템](../TraceSystem.ko.md)(T 단계 — 기록 채널·분석) |

- 단계마다 설계 세부 → 구현 → 리뷰어 1명 → 커밋·push다. 세부는 그 단계 장에 쓴다(SR0 = 2장).
- SR1은 UE 실행기 몫이 커서 SR1a(에셋·컴파일·instance data 배치 — 3장)·SR1b(실행기 핵심)·SR1c(시작 인자·나눠 부르는 Tick·요청 API)로 나눈다(SRD16).
- SR2는 SR2a(스키마·문맥·외부 data — 6장)·SR2b(property binding — 7장)·SR2c(매개변수·property ref — 8장)로 나눈다(SRD41). SR2b는 다시 SR2b1(Core 값 자리·용도 플래그)·SR2b2(편집 데이터·컴파일)·SR2b3(실행 복사)로 나눈다(SRD47). SR2c는 SR2c1(Core 묶음 멤버의 값 자리)·SR2c2(전역·상태 매개변수)·SR2c3(property ref)로 나눈다(8.1절).
- SR3은 SR3a(event)·SR3b(전환 지연과 실행 난수)·SR3c(delegate)·SR3d(약한 실행 문맥·일정 tick)로 나눈다(9.1절).

### 1.7 결정

| 번호 | 결정 | 까닭 |
|---|---|---|
| SRD1 | 모듈 `StateTree`(UE StateTreeModule)와 `GameplayStateTree`(UE GameplayStateTreeModule)를 새로 만든다. 이름은 UE 그대로다(일반 용어 — behavior tree와 같다) | UE 모듈 경계. 실행기가 World 없이 시험된다 |
| SRD2 | 컴파일은 런타임 모듈의 `StateTreeCompiler`가 한다. 저장하는 것은 편집 데이터(상태·노드·전환·binding·Guid)이고, template은 에셋 로드 준비 통지에서 만들어 에셋마다 나눈다(33장 공유 값 — 처음 Start에서 만들지 않는다). 규칙:<br>(1) 컴파일은 실행 스키마에 남는 것만 쓴다. UE는 binding 용도(Input·Output·Context·Parameter)를 편집 메타 `Category`로 정하지만(`ST/Private/StateTreePropertyBindings.cpp:35-60`, `STE/Private/StateTreeCompiler.cpp:2985,3125`) Rocks 편집 메타는 `ROCKS_WITH_EDITOR_DATA=0` 빌드에 없다. 용도는 실행 스키마에 남는 마커(리플렉션 필드 마커 또는 노드가 돌려주는 용도 테이블 — 형식은 SR2 세부)로 읽는다.<br>(2) 실행에 쓰는 편집 데이터는 EditorOnly가 아니다. 설명·색·펼침 같은 편집 표시만 `#if ROCKS_WITH_EDITOR_DATA` 안에 둔다.<br>(3) 컴파일은 결정적이다 — 같은 에셋이면 기계와 무관하게 상태 handle·노드 번호·전환 번호가 같다(기록 전환 `ForceTransition`이 다른 process에서 쓰인다).<br>(4) 진단은 Error 로그이고 실패한 에셋은 시작을 거부한다. 쿠킹은 같은 컴파일러로 검증해 실패하면 쿠킹을 실패시킨다 | AI 런타임 AID2(불변 실행 사본) 선례다. UE는 편집기가 컴파일한 결과와 편집 데이터를 함께 저장해 두 사본이 어긋날 수 있고, 그래서 hash로 편집기에서 다시 컴파일한다(`LastCompiledEditorDataHash`, `STE/Private/StateTreeEditorModule.cpp:345`). 한 소스에서 만들면 그 문제가 없다. 위험과 대책: 로드 때 컴파일 비용(에셋마다 한 번, 준비 통지 안 — 측정이 크면 같은 컴파일러가 만든 쿠킹 파생 결과로 바꿀 길을 남긴다), 쿠킹을 거치지 않은 loose 콘텐츠의 오류는 로드 때야 드러난다 |
| SRD3 | 노드는 에셋 노드(리플렉션 클래스 — 설정·참조, 에셋 subobject)와 실행 노드(`StateTreeRuntimeNode` 파생 C++ 객체 — 동작)로 나눈다. 에셋 노드의 `CreateRuntimeNode`가 컴파일 때 실행 노드를 만든다. 노드 instance data는 리플렉션 struct이고, 노드가 형식과 기본값을 정한다 | 리플렉션 struct는 virtual 함수를 가질 수 없다(RMC2301). UE는 노드가 virtual이 있는 USTRUCT다. behavior tree AID12와 같은 나눔이다 |
| SRD4 | 매개변수 묶음은 Core `PropertyBag`(SR0)이다. XF10 런타임 struct 배치를 엔진이 직접 만든다(host = PropertyBag). ObjectRuntime에 둔다 | UE `FInstancedPropertyBag`은 CoreUObject StructUtils다. 매개변수는 편집기에서 C++ 형식 없이 만든다. XF10이 같은 문제(C++ 형식 없는 struct)를 이미 풀었다 |
| SRD5 | property binding 경로는 Core 속성 경로(`PropertyPath` 해석 — 저장은 에셋 struct `StateTreeBindingPath`의 필드 id 세그먼트, SRD50)다. 컴파일이 저장 경로를 Core `PropertyPath`로 바꿔 소스·대상 struct 스키마에 풀어 복사 명령(Core 값 자리 단계 — 멤버 주소 thunk, SRD48·값 종류·변환)으로 바꾼다. 소스 struct는 binding 소스 id(Guid — 노드·상태 매개변수·전역 매개변수·문맥 data)로 가리킨다 | UE `FPropertyBindingPath`(struct id + segment)와 같은 모양이다. 실행 중 이름을 풀지 않는다 |
| SRD6 | event tag와 상태 태그는 `tags::Tag`이고, 계층 판정은 실행 문맥이 받은 태그 사전(`const tags::TagDictionary*` — 컴포넌트가 `World::Tags()`를 넘긴다)으로 한다. 컴파일이 template에 "태그 판정 필요"(event 조건·필요 event·태그 condition)를 기록하고, 그런 template을 사전 없이 Start하면 `NotReady`로 거부한다. 태그 시작 상태는 Start 인자라 Includes 찾기를 사전 없이 부르면 Start가 같은 `NotReady`로 거부한다(SRD36) | AI 런타임 AID26과 같은 결과(사전 없으면 `NotReady`)다. 실행 중 판정이 조용히 거짓이 되지 않게 시작에서 막는다. UE `FGameplayTag::MatchesTag` |
| SRD7 | 실행은 game thread 하나에서 한다. 비동기 완료(delegate 콜백)는 약한 실행 문맥이 instance data를 세대 handle로 다시 찾는 길뿐이다 | UE도 실행기가 thread-safe가 아니다(`FStateTreeWeakExecutionContext`). Rocks 객체 계약(Borrow 밖에서 쥐지 않음)과 같다 |
| SRD8 | 상한은 UE 값을 따른다: frame 하나 안의 활성 상태 깊이 8, frame 8, event 64, 식 들여쓰기 4, 한 Tick의 판정 반복 5, 노드 번호 16 bit. 깊이·들여쓰기·번호는 컴파일 Error다. frame이 넘으면 그 선택이 실패한다(Error). event가 64를 넘으면 UE처럼 Error 로그 뒤 그 event만 버리고 tree는 계속한다(`StateTreeEvents.cpp:45-49`) | UE `FStateTreeActiveStates::MaxStates`·`MaxExecutionFrames`·`MaxActiveEvents`·`MaxExpressionIndent`·`MaxIterations`·`FStateTreeIndex16`. 활성 상태·frame은 고정 칸이다. 지연 전환·공유 event는 UE처럼 가변 배열이다(실행 중 할당이 있다 — 할당 실패는 Error 뒤 Tick이 Failed) |
| SRD9 | 스크립트 노드와 UObject instance data는 SR7이고 FR3을 기다린다 | AI7과 같은 선행이다. 그 전에는 C++ 노드만 있다 |
| SRD10 | StateTree 편집기와 debugger 창은 Rocks Strata 몫이다. 이 문서는 편집 데이터·컴파일 진단·trace 형식까지만 정한다 | AI 런타임 범위 밖 규칙과 같다 |

### 1.8 개정 이력

- 개정 70(2026-12-26): 실행을 글로 적는 `DescribeStateTree`와 `StateTreeComponent::DescribeLogic` — [게임플레이 디버거](../GameplayDebugger/04-SystemCategories.ko.md) 4.2절.
- 개정 69(2026-12-25): 다시 저장된 에셋을 쓰는 때 — 12.7절(SRD151).
- 개정 68(2026-12-25): DebugText task — 12.12절(SRD150).
- 개정 67(2026-12-23): binding 경로 세그먼트(`StateTreeBindingSegment` → `PropertyBindingSegment`, 형식 id는 그대로)와 경로 풀기, 바꾼 매개변수의 규칙을 `PropertyBinding`으로 옮김(1.2·7장). Smart Object의 정의 매개변수가 같이 쓴다.
- 개정 66(2026-12-23): Smart Object의 상호작용([SmartObject 6장](../SmartObject/06-Interaction.ko.md))이 쓰는 것을 더함 — 6.2절 `StateTreeNode::RequiredSchema`, 12.4절 `StateTreeActorContext::SetObject`, 12.7절 `BuildStateTreeTemplates` 공개.
- 개정 65(2026-12-23): 값 복사 코드를 공용 모듈 `PropertyBinding`으로 뗌(1.2절 — [AiRuntime 14.9절](../AiRuntime/14-ScriptNodes.ko.md) AI7c1이 함께 쓴다). 이름은 `StateTreeCopy*` → `PropertyCopy*`, `StateTreeObjectValueLink` → `PropertyBagObjectLink`. `StateTreePropertyCopy`는 `PropertyCopy`에서 파생하고, property ref 형식 판정은 `StateTreePropertyRefType::Of`가 됐다. 동작은 같다.
- 개정 64(2026-12-23): SR8c — 14.7절(`StateTreeDebugSubsystem`, 바로 기록하는 `StateTreeRecorder`와 중단점, 시간 이동 `StateTreeDebugger`, 사건·글·실행 수의 상한, SRD146–SRD149). SR8b 리뷰 반영 — `StateTree.Instance`를 활성 경로와 함께 되풀이, 도는 중에 켠 채널의 활성 경로, 어긋난 World 시각, `MissingDefinitions`, 깨진 글과 겹친 형 id, 값의 글을 `StateTreeDebugText`로 모음.
- 개정 63(2026-12-23): SR8b — 14.5·14.6절(trace 기록기 `StateTreeTraceRecorder`, 채널 `state_tree`·`state_tree.data`, 새 모듈 `StateTreeDebug`, SRD144·SRD145), `StateTreeTemplate::Number`. SR8a 리뷰 반영 — 소비한 event의 사본, host를 먼저 알림. SR7 시험 정정으로 13장의 `$init` 시점 문구를 고침.
- 개정 62(2026-12-23): SR8 설계 — 14장(실행 사건과 관찰자, trace 채널 둘, `StateTreeDebug` 모듈, 디버거, SRD138–SRD143). SR8a 구현 — `StateTreeDebugObserver`, 주인 검사. 13.11절 리뷰 반영(`references`로 가는 binding은 `ref` 통째만).
- 개정 61(2026-12-23): SR7d — 13.11절(스크립트의 property ref: `references`, `ReadReference`·`WriteReference`·`IsReferenceValid`, SRD136·SRD137), 8.7절(노드에도 `StateTreeParameterRef`)
- 개정 60(2026-12-23): SR7c — 13.8절(이름표 셋, `ResolveStateLink`, `outputs`를 먼저 읽기 SRD135, C++ `RunStateTree`), property ref는 SR7d로 나눔.
- 개정 59(2026-12-23): SR7b — 13.4–13.7절(값 옮기기의 기반 `ObjectFieldEdit`·`StateTreeObjectValueLink`, 다시 적용한 클래스 다시 잇기, 실행 상태를 되돌리는 때), 13.10절 시험.
- 개정 58(2026-12-23): SR7 — 13장(스크립트 노드 설계 SRD129–SRD134, SR7a Sparks 필드와 `ObjectRefArray` 원소를 읽는 binding 구현), 7·8·12장 문구.
- 개정 56(2026-12-23): SR6f — 12.10절(객체의 멤버를 읽는 binding, Core `ObjectFieldView`·`ResolveObjectValueLocation`, 객체 → Soft — SRD126–SRD128), 7장·11장 문구, SRD55 갱신, 시험 테이블.
- 개정 55(2026-12-23): SR6e — 12.9절(behavior tree task 둘, `StateTreeTickScheduler::OnExternalRunFinished` — SRD124·SRD125), 시험 테이블.
- 개정 54(2026-12-23): SR6d — 12.8절(MoveTo·RunEnvQuery task, `StateTreeBuildContext::HasBinding`, `World::FindComponent`의 interface 형식 — SRD122·SRD123), 시험 테이블.
- 개정 53(2026-12-23): SR6c — 12.7절(에셋 참조, 로드와 시작 미루기, 매개변수, 바꾸기 표 — SRD120·SRD121), 시험 테이블.
- 개정 52(2026-12-23): SR6b 구현 — 12.6절(스키마 기반 `SchemaType`, 갱신 밖 알림, 문맥 없는 멈춤, 첫 시작 안의 멈춤, 나가는 동안의 객체 — SRD116–SRD119), 시험 테이블.
- 개정 51(2026-12-22): SR6 설계(12장) — SR6a–SR6f 나눔, World를 보는 객체 접근, 컴포넌트 스키마 둘, 외부 data 수집기, Actor property function, 컴포넌트(SRD111–SRD115).
- 개정 50(2026-12-22): SR5c 리뷰 반영 — 옛 배치의 묶음을 지나는 binding은 컴파일 오류, property ref 번호는 묶음 배치까지 같을 때만 공유(8.2절), 나란히 도는 tree는 event 때문에 부모를 더 깨우지 않는다(11.17절), `copyParametersOnTick`과 자는 부모(11.18절).
- 개정 49(2026-12-22): SR5c3 — binding 경로가 struct의 `PropertyBag` 멤버 안으로 내려간다(8.2절), RunParallel task의 `copyParametersOnTick`·`copyParametersOnExitState`(11.18절).
- 개정 48(2026-12-22): SR5c 설계(11.14–11.18절, SRD105–SRD110) — Delay task, 다른 실행을 host로 두는 instance data, RunParallelStateTree task와 `StateTreeReference`. SR5c1·SR5c2 구현. 8.2절의 UE 설명 정정.
- 개정 47(2026-12-22): SR5b 설계(11.8–11.13절, SRD101–SRD104) — `StateTreeAnyEnum`과 binding 규칙, enum 비교·점수, 태그 condition 넷, 객체 condition 셋과 `StateTreeObjectAccess`. 7.7절 표에 두 줄.
- 개정 46(2026-12-22): SR5 나눔과 SR5a 설계(11장, SRD96–SRD99) — 비교·난수 condition, consideration 둘, property function 열아홉.
- 개정 45(2026-12-22): SR4e 스키마의 선택 규칙 설계(10.12절, SRD94·SRD95·SRD100).
- 개정 44(2026-12-22): SR4d2 연결 에셋 바꾸기와 전역 매개변수의 ref 설계(10.11절, SRD91–SRD93).
- 개정 43(2026-12-22): SR4d1b LinkedAsset 상태 구현(10.10절) — 외부 data 묶음 상한과 문구, 활성 상태가 없는 tree의 전환 요청, 전환이 속한 tree에서 frame 찾기, 먼저 끝난 연결 상태의 결과, `TemplateOf`. 3장(받는 상태 종류)·6장(문맥 안 view 자리) 반영.
- 개정 42(2026-12-22): SR4c2 리뷰 반영(8.7절) — 돌아오는 매개변수 ref는 Error와 `NotReady`, ref를 담은 struct의 override는 Warning 뒤 Subtree의 값, 시험 목록 보강(8.8·10.9절).
- 개정 41(2026-12-22): SR4d LinkedAsset 상태 설계(10.10절, SRD86–SRD90) — 에셋마다의 실행 tree, 넣어 둔 template 표, 고르는 동안의 전역 시작·정리, 전역 완료 전파, 외부 data 자리. SR4d1a(실행 tree로 정리)·SR4d1b(연결 에셋)·SR4d2(override)로 나눈다.
- 개정 40(2026-12-22): SR4c2b 세부 확정(8.7절) — ref는 매개변수 묶음에만 두고 실행 runtime data에는 두지 않음, 시험 목록.
- 개정 39(2026-12-22): SR4c2b 매개변수에 든 property ref 설계 — `StateTreeParameterRef`와 간접 참조(8.7절, SRD85).
- 개정 38(2026-12-22): SR4c2를 SR4c2a(매개변수)와 SR4c2b(매개변수에 든 property ref)로 나누고 SR4c2a 세부 확정(10.9절) — 빈 Subtree 자리, 쓰지 않는 값, 들어가기·나가기 복사의 자리. SR4c1 리뷰 반영 — 새 frame의 utility 점수가 옛 frame의 매개변수·event를 읽지 않음, 순환 오류를 먼저 보고 무시된 자식 아래까지 찾음.
- 개정 37(2026-12-22): SR4c1 구현 — 활성 경로와 frame 경계, 연결 풀기, 완료 전파(10.9절). `NextState`가 Subtree 형제를 건너뛰지 않음과 Subtree 전환 Warning 문구를 UE에 맞게 정정. `StateTreeScheduledTick::Sleep`을 `Sleeping`으로 개명(9.13절 — 정책 검사가 OS `Sleep` 호출로 본다). 3–7장 반영.
- 개정 36(2026-12-22): SR4c 여러 frame·Subtree·Linked 상태 설계(10.9절, SRD81–SRD84) — 활성 경로 하나와 frame 경계, 선택·완료 전파, 연결 상태의 매개변수. SR4c1(실행)과 SR4c2(매개변수)로 나눈다.
- 개정 35(2026-12-22): SR4b2 실행 runtime data 설계·구현(10.8절) — 상태에 드나들어도 남고 tree가 스스로 끝난 뒤에도 다음 Start·Stop까지 읽히는 노드의 값.
- 개정 34(2026-12-22): SR4b1 property function 설계·구현(10.7절) — 에셋의 함수 목록과 binding 소스 id, 복사 앞의 함수 실행, 소스 실패의 전파, 결정 SRD77–SRD80. 3·5·7장 반영.
- 개정 33(2026-12-22): SR4 나눔과 SR4a 설계·구현(10장) — consideration 노드와 점수 식, 상태 `weight`, 무작위·가장 높은 utility·utility 비례 선택, 결정 SRD74–SRD76. 3·4·7장 반영.
- 개정 32(2026-12-22): SR3d 약한 실행 문맥·일정 tick 설계(9.13절) — `Run`이 빌려주는 문맥, 실행 번호, 미룬 Stop, 다음 tick 표, 깨우기 interface, 결정 SRD71–SRD73.
- 개정 31(2026-12-22): SR3c delegate 설계(9.12절) — dispatcher·listener와 번호, 전환·task 완료 binding, 콜백이 문맥을 받음, 판정용 목록과 반복 조건, 결정 SRD68–SRD70.
- 개정 30(2026-12-22): SR3b 전환 지연·실행 난수 구현 — 3·4·5장 반영, 지연 칸은 `StateTreeInstanceData`가 가짐, 만료 칸의 순서(UE는 섞인다)와 편차 0일 때의 난수 사용을 바로잡음(9.11절).
- 개정 29(2026-12-22): SR3b 전환 지연과 실행 난수 설계(9.11절) — 0.01초 단위 지연 값, 만료 마커와 판정 순서, 지연이 붙잡는 event, 시작 인자 `randomSeed`, 결정 SRD65–SRD67.
- 개정 28(2026-12-22): SR3a event 구현(9장) — 섞인 OnEvent trigger 거부, 태그 사전 검사는 Tick도, event 소스 id는 표에 넣지 않고 되돌려 찾음, 요청의 event는 대상 상태만 씀(대상 아래 자식은 대기열). 리뷰 반영: 따라가며 빠진 상태의 event도 소비(UE와 같게), Start의 선택은 소비하지 않음, 유지되는 상태와 옛 instance의 event 읽기 규칙을 적음(9.7절). 8.2절에 `String` 원소 배열도 길이 함수가 없음을 더함. 3·4·6·7·8장의 SR3 표기를 단계별로 나눔.
- 개정 27(2026-12-22): SR3 나눔과 SR3a event 설계(9장) — event 값·서술 판정·대기열, 필요 event와 OnEvent 전환, event binding 소스, 선택·전환의 소비, OnlyOnEvents Tick, 결정 SRD61–SRD64. 3장의 "SR3 필요 event 자리"를 없앰(SRD61).
- 개정 26(2026-12-22): SR2c3 property ref 구현(8.7절) — 기대 형식을 `To<T...>()`로 선언(SRD60), 참조 표 `PropertyReferences()`, 연쇄, 읽기·쓰기 오류 코드. 3장 template 표에 반영.
- 개정 25(2026-12-22): SR2c2 구현(8.3–8.6절) — 전역·상태 매개변수의 에셋 칸과 binding, Start 인자와 `SetGlobalParameters`, 선택 때 임시 자리, Tick 복사, `CopyBatch`의 결과 셋. 8.6절 2의 까닭과 8.8절 시험 줄을 정정(같은 id로 다시 고르는 경우는 에셋으로 만들 수 없다). 3·4·5·7장에 반영.
- 개정 24(2026-12-22): SR2c1 구현(8.2절) — 칸 접근 표, 형식 지움 컨테이너 복사 함수, 복사 종류 `BagContainer`. 리뷰 반영: 복사 연산이 없는 struct는 묶음에 담지 않음(2.3절), 형식 지움 Map·Set ↔ C++는 `TypeMismatch`, `PromoteArray` 실패의 예외. 2·7장에 참조를 더함.
- 개정 23(2026-12-22): SR2c 설계(8장) — SR2c를 SR2c1–SR2c3으로 나눔, 외부 전역 매개변수 제외(SRD56), 묶음 멤버의 값 자리와 칸 접근 표(SRD57), 선택 때 임시 매개변수 자리(SRD58), property ref의 `TryRead`·`TryWrite`(SRD59).
- 개정 22(2026-12-22): SR2b3 리뷰 반영(7.8–7.10절) — 소스 자리가 무효면 그 복사만 빼고 묶음을 계속한다(UE 활성 경로와 같다 — 앞 판의 "결과가 같다"는 틀렸다: 빈 선택 문맥 data가 같은 노드의 다른 입력을 막았다), 문맥 struct 출력의 allocator 계약, 완료 전환 나가기 중 할당 실패의 결과, 시험 NodeTargets·FailedOutput·Sustained·OptionalContextTask 추가.
- 개정 21(2026-12-20): SR2b3 실행 복사(7.8·7.9절 정정, 4장 4.17절) — UE 대조로 고침: 상태 변화 event는 복사 결과를 보지 않고 condition을 부른다, condition 평가 복사가 실패하면 남은 condition을 평가하지 않는다, 전역 멈춤엔 전체 복사가 없다(나가기 처음의 것), 전역 소스 자리는 있으면 유효, 건너뜀 로그는 Debug. 구현 결정 — 한 길로 늘 검사, 할당 실패 Error 문구, 파생 문맥 view는 `reflectedBase`, weak 쓰기, 배열 승격 길이 세기, Float64 → Float32 IEEE.
- 개정 20(2026-12-19): SR2b2 구현(7.4–7.7절, 1·3장 반영) — 에셋 `bindings`, 컴파일 8a단계(`StateTreeBindingCompiler`·`StateTreeCopyRules`), template 복사 표·묶음·단계 pool·형식 lease, 실행 노드 묶음 번호, Core 값 자리 끝 값 정보(원소·key 형식, 정적 배열 N, 원소 주소·연산, `Array` 길이 함수 `RuntimeStructFieldOps::resize`, InstancedStruct 담긴 값). 구현 결정 — 오류 코드 표, 추가 진단 문구, 노드 역할 기록, 정렬 키, 시험이 아직 다루지 못하는 것(7.7절 끝).
- 개정 19(2026-12-19): SR2b1 구현 결정(7.2·7.3절) — 값 연산 표는 깊은 복사·무할당 교환이 되는 형식만(아니면 null, `CanCopy` 거짓), `element`는 정적 배열도 채우고 Registry 컨테이너는 비움, InstancedStruct 담긴 값 thunk `instancedContent` 추가, 단계 종류 넷(`Member`·`StaticElement`·`ArrayElement`·`Instanced`), 빈 경로는 root `StructOps`로 복사, `LevenshteinDistance`는 `Result`와 짧은 쪽 상한 1024, MetaCompiler 진단 RMC2214와 descriptor schema 23. 리뷰 반영: 파생 struct를 담은 InstancedStruct는 실행 중 `RuntimeStructOps::reflectedBase`(생성 `ReflectedBaseValue`)로 base 하위 객체로 옮긴다(빈 base 때문에 offset이 0이 아닐 수 있다), 담을 수 없는 형식은 풀기 거부, 정규형이 아닌 단계는 Syntax, `IsWholeValue`는 성공한 빈 경로만.
- 개정 18(2026-12-19): SR2b 설계(7장) — SR2b 나눔(SRD47), Core 값 자리는 멤버 주소 thunk·값 연산 표(SRD48 — SRD5의 offset을 대신함), binding 용도 필드 플래그(SRD49), 편집 데이터와 필드 id 세그먼트(SRD50), 소스 접근 규칙과 아직 없는 소스(SRD51), 호환·승격(SRD52), 복사 시점(SRD53), 묶음 순서(SRD54), 객체 멤버 소스는 SR6(SRD55). 설계 리뷰 반영 — 아직 없는 소스와 condition 복사 실패는 UE처럼 condition 목록 강제 거짓, condition 상태 변화 event 앞 복사, 문맥 소스 형식은 IsA, InstancedStruct 단계는 파생 형식을 받고 형식은 기본값에서 채움·lease는 template이 쥠, 복사할 수 없는 끝 값·condition 출력·없는 대상 id는 Error, Subtree에서 접근 경로 멈춤, 단계 pool, Core `LevenshteinDistance`·`KnownFieldFlags`, 1.5절 경로 저장 대응.
- 개정 17(2026-12-19): SR2a 구현 결정(6장) — id 종류 사이 검사 순서는 상태 → 노드 → 전환 → 문맥 data, 외부 data enum·열기 실패 문구, fixture(`TestOtherSchema`·시험 hook `TestDataCallback`·시험 형식)와 `TreeScene::Tree(id, schemaType)`. 구현 리뷰 반영 — 외부 data의 이어 갈 수 없는 연결 오류는 컴파일을 바로 끝냄, 무효 handle 판정이 콜백 검사보다 먼저, 부모 문맥 생성자는 문맥 서술이 다르면 Error, Tick Warning의 함수 이름, 완료 방식 실행 시험.
- 개정 16(2026-12-19): SR2a 설계(6장) — SR2를 SR2a·SR2b·SR2c로 나눔(SRD41), 스키마 하위 객체와 컴파일 제한(SRD42), data view(SRD43), 문맥 안 view 칸 64(SRD44), 수집 때마다 필수 문맥 data 검사와 외부 수집 결과 기억(SRD45), 부모 문맥 생성자(SRD46), linker(노드 단위 실패)·수집기, id 겹침은 종류 사이. 설계 리뷰 반영.
- 개정 15(2026-12-18): SR1c 구현 리뷰 반영(5장) — 대기열 소비 중 넣은 요청은 다음 판정(SRD40), 시작 인자 헤더 셋(클래스당 파일), fixture `ProbeCondition::requestFresh`·`TestCallLog::Truncate`, 리뷰 반영 시험.
- 개정 14(2026-12-18): SR1c 구현 정정(5장) — 시작 상태 찾기는 깊이별 배열 훑기(대기열 없음), 대기열 원소는 공개 헤더, frame `listed` 마커, 문맥 `InstanceData()`, Sustained로 남는 상태의 ExitState 끝내기는 같은 Tick의 다음 판정 반복에서 완료, fixture 칸(`finishSecondType`·`freshContext`·`publishSelf`·`finishOther`·`restartSplit`·기록 `target`).
- 개정 13(2026-12-18): SR1c 설계(5장)와 설계 리뷰 반영 — 시작 대상은 실행 상태 되돌림(4a) 뒤에 찾음, 압축 부모로 frame 뿌리, 바로 처리 마커는 판정 함수 전체, Start 중 요청은 frame 없음 Warning(`frameListed`), handle로 활성 id 찾기, 대기열 원소·내부 판정 결과 이름, 태그 시작 상태(너비 우선·frame 뿌리)와 태그 사전 문맥 인자(SRD36), 나눠 부르는 Tick, RequestTransition 바로 처리·대기열 32(SRD38)·소비, condition 안 바로 처리 요청 거부(SRD37), FinishTask(계약 위반 Error — SRD39), 지금 상태 마커, `RandomSeed`는 SR3(SRD35).
- 개정 12(2026-12-18): SR1b 리뷰 반영(4장) — 새 상태 Enter event 묶음 실패면 상태를 활성에서 뺌(SRD34), 평가 범위 버퍼 사용 중 마커와 겹침 Fatal, 실행 중 빈 활성 상태·처리기 배열 넘침 Fatal, 자리 위치(instance data), fixture 칸(할당하는 condition instance 포함)·시험 파일 수, 닿지 않는 시험 줄을 검토로.
- 개정 11(2026-12-18): SR1b 구현 정정(4장) — 헤더 경로(`StateTree/Execution/`), ResetStatus 문장(task bit 전체와 mask), 실패한 선택 걷기의 target 되돌림(SRD32), 요청 전환의 currentRunStatus, 식 값 6칸, template 상태 이름, TryFollowTransitions 따라가기 사슬의 루프 검사(SRD33), SR1b에서 닿지 않는 시험 줄(활성 형제 fallback) 정리.
- 개정 10(2026-12-18): SR1b 실행기 핵심 설계(4장) — 실행 문맥 API·노드 함수 모양, frame 하나와 새 뿌리 전환(SRD22), 선택 규칙 Default 고정(SRD23), 문맥으로 instance 읽기(SRD24), 전역 자리는 Start가(SRD25), 실행 중 할당 실패(SRD26), 평가 범위 버퍼(SRD27), 로그 수준(SRD28), 갱신 중 호출(SRD29), 완료 칸 버퍼 9(SRD30), ResetStatus 자기 bit 고침(SRD31). 설계 리뷰 반영(대상 id 판정, 같은 뿌리 전역 Sustained 재시작, 부르지 않은 task 결과 제외, 지금 노드 검사, 들어가기 중 할당 실패).
- 개정 9(2026-12-18): SR1a 구현 결정(3.12절) — fixture 모듈 소스, 컴파일러 파일 나눔, 기본값 테이블·전환 상한, 상태 자리 수는 정적 확인, 목록 상한 문구, 시험 파일 나눔.
- 개정 8(2026-12-17): SR1a 설계(3장)와 설계 리뷰 반영 — SR1을 SR1a·SR1b·SR1c로 나눔, 에셋·상태·전환(에셋 하위 객체)·노드 칸, 컴파일 순서(둘째 차례 포함)·진단, 자리 종류별 번호, 완료 mask, instance 기본값은 노드 필드(SRD17), 뒤 단계 값과 지연은 `Unsupported`(SRD18), 빈 condition Error(SRD20), UE 결함 둘 고침(SRD21), SR4 줄 평가 범위·fallback 정정. 결정 SRD16–SRD21.
- 개정 7(2026-12-16): SR0a2 컨테이너 설계(2.13절).
- 개정 6(2026-12-16): SR0a1 리뷰 반영.
- 개정 5(2026-12-16): 2장 재확인 반영 — 숨김 묶음 struct는 전체 나열(쿠커 지문)에서도 빠짐, 생성 스레드 밖 열기는 TypeRegistry lease 먼저·Collect는 Unregister 성공 때만, 컨테이너 상자 테이블(Name Map 거부), 같음은 값 단위, 주기 Collect 자리.
- 개정 4(2026-12-16): 2장 리뷰 반영 — 배치 테이블 소유·생성 스레드 회수·숨김 마커, Name·Text 상자 멤버(SRD15 — XF 칸 확장 없음), 담기 규칙, Object는 실행 중 handle이고 에셋은 SoftObject, wire 형식 버전·도메인 접두·TypeId 재계산, 옮기기·키·이름 규칙 정정, SR2 선행 SR0b.
- 개정 3(2026-12-16): 1장 리뷰 반영 — SRD2 컴파일 규칙(실행 스키마만·EditorOnly 경계·결정성·로드 준비 때 컴파일), 범위 보강(전환 대상 둘·전환 condition·식 연산자·상태·task 플래그·시작 인자·나눠 부르는 Tick·선택 규칙·CVar 고정), 연결 에셋 template 테이블(묶음 번호 대신), 태그 사전 문맥 인자와 `NotReady`, 1.4 Tick 흐름 정정(prelude·지연·계층 Tick·판정 순서·반복 5·postlude·Start 결과), 상한 테이블 정정, 모듈 나눔 문구, 대응 테이블 보강.
- 개정 2(2026-12-16): SR0 매개변수 묶음 설계(2장 — 결정 SRD11–SRD14).
- 개정 1(2026-12-16): CR46 착수 — 범위, 모듈(`StateTree`·`GameplayStateTree`), 에셋과 World의 경계, 실행 모양 요약, 이름 대응, 단계 SR0–SR8, 결정 SRD1–SRD10.

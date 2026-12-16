# StateTree — 1. 범위·모듈·단계·결정

[목차](README.ko.md)

## 1. 범위·모듈·단계·결정

### 1.1 범위

UE 5.8 `StateTreeModule`과 `GameplayStateTreeModule`의 런타임 몫이다. 크기는 `ST/`의 공개 헤더 70개, cpp 약 22,700줄이다. 그중 실행기(`StateTreeExecutionContext.cpp`)가 8,400줄이다.

- **에셋과 상태 계층**: `UStateTree`. 상태(`UStateTreeState`)에는 다음이 있다:
  - 종류: State·Group·Linked·LinkedAsset·Subtree;
  - 선택 방식: None·TryEnterState·TrySelectChildrenInOrder·AtRandom·WithHighestUtility·AtRandomWeightedByUtility·TryFollowTransitions;
  - task 완료 방식: Any·All;
  - 사용자 tick 주기, 들어갈 때 필요한 event, 가중치, 상태 매개변수.

  전환(`FStateTreeTransition`)에는 다음이 있다:
  - trigger: OnStateCompleted·Succeeded·Failed·OnTick·OnEvent·OnDelegate;
  - 대상: GotoState·Succeeded·Failed·NextState·NextSelectableState·Parent;
  - 우선순위: Low–Critical;
  - 지연(무작위 편차 포함), 재활성 규칙, fallback.
- **노드 다섯 종류**: task(`EnterState`·`Tick`·`ExitState`·`StateCompleted`·`TriggerTransitions`), condition(`TestCondition`, 연산자 And·Or, 들여쓰기 식), evaluator(`TreeStart`·`Tick`·`TreeStop`), consideration(`GetScore` — utility 선택), property function(`Execute` — binding 값을 계산한다).
- **컴파일과 실행 데이터**: UE에서는 편집기 컴파일러(`STE/StateTreeCompiler`)가 편집 데이터를 압축 실행 표로 바꾼다:
  - 압축 표: `FCompactStateTreeState`·`FCompactStateTransition`·`FCompactStateTreeFrame`;
  - 노드 배열, 기본 instance data·공유 instance data, 이름 → handle 표.
- **instance data**: 다음을 담는다:
  - 노드별 instance data(struct; UE는 UObject도 받는다), 실행 runtime data, 평가 범위 data;
  - 활성 상태 경로(`FStateTreeActiveStates`, 최대 8)와 실행 frame(최대 8 — 연결 하위 트리·연결 에셋);
  - event 대기열(최대 64), 지연 전환, task 완료 상태 bit mask.
- **데이터 연결**:
  - 문맥 data: 스키마가 정한다(Actor·AiController 등);
  - 외부 data: linker가 찾는 subsystem·컴포넌트;
  - property binding: 원천 경로 → 대상 경로를 복사하는 묶음이고, 출력 binding도 있다;
  - 매개변수: 전역·상태·연결 에셋 매개변수가 있고, `FInstancedPropertyBag`(실행 중 정하는 struct)이다;
  - property ref.
- **event와 delegate**:
  - event는 `FStateTreeEvent`(tag·payload struct·origin)다. 보내기·소비가 있고, 상태에 들어갈 때 필요한 event를 지정할 수 있다;
  - delegate는 dispatcher·listener다(task가 알리고, 전환이나 다른 task가 듣는다).
- **실행기**: `FStateTreeExecutionContext`가 맡는 일:
  - Start·Tick·Stop, 상태 선택, 전환 판정과 적용, 상태 들어가기·나가기;
  - task 완료와 상태 완료, 강제 전환, 일정 tick(잠들기 — 다음 tick 시각 보고);
  - 약한 실행 문맥(`FStateTreeWeakExecutionContext` — delegate 콜백이 task를 끝내는 길).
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
| `UStateTreeFunctionLibrary`·`UGameplayStateTreeBlueprintFunctionLibrary` | 스크립트 노드(SR7) 때 Sparks 함수로 |

### 1.2 모듈

| 모듈 | 위치 | 공개 의존 | 내용 |
|---|---|---|---|
| `StateTree` | `Engine/Source/Runtime/StateTree/` | `ObjectRuntime`·`AssetRuntime`·`Tags`. private: `EngineAssets`·`ObjectSerialization` | 에셋, 노드 기반, 컴파일(template), instance data, 실행기, binding·매개변수, event·delegate, 표준 노드(Gameplay가 필요 없는 것) |
| `GameplayStateTree` | `Engine/Source/Runtime/GameplayStateTree/` | `StateTree`·`World`·`Gameplay`·`Ai`·`GameplayTasks` | `StateTreeComponent`·스키마 둘·`StateTreeAiComponent`, AI task·condition, behavior tree task 둘, World 객체를 쓰는 표준 노드(Actor property function, World 객체 handle을 보는 Object condition, DebugText — 나눔은 SR5 세부) |

- UE 모듈 경계를 따른다. 실행기는 World를 모른다. 시간은 Tick 인자로 받고, 문맥 객체는 실행기 밖(스키마·컴포넌트)이 넣는다.
- 이름공간은 `rocks`이고 로그 범주는 `LogStateTree`(UE 이름)다. 모듈 할당기는 두지 않는다. instance data는 그것을 가진 쪽(컴포넌트)의 allocator를 쓴다.

### 1.3 에셋과 World의 경계

[AI 런타임](../AiRuntime/01-ScopeModulesStages.ko.md) 1.3절 규칙을 그대로 따른다:

- 에셋 쪽:
  - `StateTree`는 `Asset` 파생이다. 상태와 노드는 에셋 안 subobject이고, 에셋 안 참조는 `ObjectRef`다(자식 상태, 연결 에셋 Hard 참조).
  - World 객체(컴포넌트)는 에셋을 soft 참조로만 가리킨다.
  - 실행은 에셋에서 만든 **불변 template**(UE 컴파일 결과 대응)을 쓴다. template은 에셋 객체를 가리키지 않는다.
- template 만들기:
  - 에셋을 Borrow한 동안만 만든다.
  - 33장 공유 값으로 에셋마다 하나를 나눠 쓴다.
  - 연결 에셋 상태(LinkedAsset)가 가리키는 에셋도 같은 묶음 안에 번호로 담는다(behavior tree 정적 하위 트리 AID13 선례).
- instance data(활성 상태·노드 instance·event·지연 전환)는 template을 `SharedPtr`로 쥐고 컴포넌트가 가진다.

### 1.4 실행 모양 요약

UE 5.8 `ST/Private/StateTreeExecutionContext.cpp` 흐름이다. 세부 순서는 각 단계 장에서 UE 줄 단위로 대조한다.

- **Start**(`:1461`):
  1. 문맥 data가 모두 있는지 검사한다.
  2. instance data를 template 기본값으로 만든다.
  3. evaluator `TreeStart`와 전역 task `EnterState`를 부른다.
  4. 뿌리 frame에서 상태를 고른다(`SelectState`).
  5. 고른 경로의 task `EnterState`를 부모에서 자식 순으로 부른다.

  하나라도 실패하면 tree가 Failed다.
- **Tick**(`:1812`):
  1. 일정 처리(prelude)를 한다.
  2. evaluator와 전역 task를 Tick한다.
  3. 활성 상태 task를 Tick한다(부모 → 자식). task 결과와 상태의 완료 방식(Any·All)으로 상태 완료를 정한다.
  4. 전환을 판정한다(`TriggerTransitions`). 대상은 완료 전환·tick 전환·event 전환·delegate 전환이고, 활성 상태를 따라 우선순위가 가장 높은 첫 전환을 고른다. 지연 전환은 시각을 기록해 두고 나중에 적용한다.
  5. 고른 전환을 적용한다: 떠나는 상태의 `ExitState`(자식 → 부모), 새 상태의 `EnterState`(부모 → 자식). 다시 고른 상태는 Changed·Sustained로 구분한다.
- **완료**:
  - 뿌리 상태가 끝나거나 Succeeded·Failed 대상 전환을 타면 tree가 그 결과로 끝난다.
  - `Stop`은 남은 상태를 나가게 하고 전역 task·evaluator를 멈춘다.
- **선택**(`:6600`):
  - 상태의 enabled 여부, 필요한 event, enter condition을 본 뒤 선택 방식에 따라 자식으로 내려간다.
  - Linked·LinkedAsset 상태는 새 frame을 올린다(최대 8).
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
| `FStateTreeExecutionContext`·`FStateTreeReadOnlyExecutionContext`·`FStateTreeMinimalExecutionContext`·`FStateTreeWeakExecutionContext` | `StateTreeExecutionContext`·`StateTreeReadOnlyExecutionContext`·(최소 문맥은 SR3에서 정함)·`StateTreeWeakExecutionContext` |
| `EStateTreeRunStatus`·`EStateTreeStateType`·`EStateTreeStateSelectionBehavior`·`EStateTreeTransitionTrigger`·`EStateTreeTransitionType`·`EStateTreeTransitionPriority`·`EStateTreeTaskCompletionType`·`EStateTreeStateChangeType`·`EStateTreeFinishTaskType`·`EStateTreeExpressionOperand`·`EStateTreeSelectionFallback`·`EStateTreeTransitionChangeTypeRules`·`EStateTreeStateSelectionRules` | 같은 이름에서 `E`를 뗀다(`StateTreeRunStatus` 등) |
| `FStateTreeStateHandle`·`FStateTreeIndex16`·`FStateTreeDataHandle` | `StateTreeStateHandle`·`StateTreeIndex16`·`StateTreeDataHandle` |
| `FStateTreeActiveStates`·`FStateTreeExecutionFrame`·`FStateTreeTransitionResult` | `StateTreeActiveStates`·`StateTreeExecutionFrame`·`StateTreeTransitionResult` |
| `FStateTreeEvent`·`FStateTreeEventQueue`·`FStateTreeSharedEvent` | `StateTreeEvent`·`StateTreeEventQueue`·`StateTreeSharedEvent`(tag는 `tags::Tag`, payload는 `InstancedStruct<>`) |
| `FStateTreeDelegateDispatcher`·`FStateTreeDelegateListener` | `StateTreeDelegateDispatcher`·`StateTreeDelegateListener` |
| `FStateTreePropertyBindings`·`FPropertyBindingPath`·`FStateTreePropertyRef` | `StateTreePropertyBindings`·Core `PropertyPathBuffer`(SRD5)·`StateTreePropertyRef` |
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
| SR1 | `StateTree` 모듈 골격과 실행 핵심:<br>에셋·상태·전환·노드 기반, 컴파일(계층·task·enter condition·전환 — binding 없이), instance data, Start·Tick·Stop;<br>선택(None·TryEnterState·TrySelectChildrenInOrder·TryFollowTransitions);<br>전환(완료·성공·실패·tick 전환, 대상 종류 전부, 우선순위);<br>task 완료 방식, evaluator·전역 task, 상태 변화 Changed·Sustained, `RequestTransition`·`FinishTask`.<br>세부 착수 때 다시 나눈다 | — |
| SR2 | 데이터 연결: 문맥 data·스키마, 외부 data·linker, property binding(복사 묶음·출력 binding·형 변환 규칙), 전역·상태 매개변수, property ref | SR0, SR1 |
| SR3 | event(대기열·소비·필요 event·OnEvent 전환·payload binding), delegate(dispatcher·listener·OnDelegate 전환), 전환 지연, 약한 실행 문맥, 일정 tick(잠들기) | SR2 |
| SR4 | 연결 하위 트리(Linked·Subtree)·연결 에셋(LinkedAsset)과 frame, 연결 에셋 override, utility·무작위 선택(consideration), property function, 평가 범위 data·실행 runtime data, 상태 선택 규칙·fallback | SR3 |
| SR5 | 표준 노드(1.1절 목록 중 World가 필요 없는 것) | SR4 |
| SR6 | `GameplayStateTree`: `StateTreeComponent`(BrainComponent·gameplay task owner·override·event·일정 tick)·스키마 둘·AI 컴포넌트, AI task(MoveTo·RunEnvQuery)·AI condition, behavior tree task 둘, World 객체를 쓰는 표준 노드, 에셋 로드(33장)·패키지 왕복. DebugText task(UE `DrawDebugString`)는 화면 글자가 필요해 CR23(렌더 RS13)을 기다린다 — 그 전에는 들이지 않는다 | SR5, AI8 |
| SR7 | 스크립트 노드(Sparks — UE `UStateTreeTaskBlueprintBase`·`ConditionBlueprintBase`·`EvaluatorBlueprintBase`·`ConsiderationBlueprintBase`)와 UObject instance data. **함수 리플렉션 FR3을 기다린다**(AI7과 같은 선행 — Sparks 연동 EI10) | SR6, EI10 |
| SR8 | debugger trace·실행 기록(TraceSystem 위)과 실행 중 검증. 편집기 표시는 Strata, 화면 디버그 그리기는 CR23 | SR6 |

- 단계마다 설계 세부 → 구현 → 리뷰어 1명 → 커밋·push다. 세부는 그 단계 장에 쓴다(SR0 = 2장).
- SR1은 UE 실행기 몫이 커서 착수 때 SR1a(에셋·컴파일·instance data)와 SR1b(실행기)처럼 나눈다.

### 1.7 결정

| 번호 | 결정 | 까닭 |
|---|---|---|
| SRD1 | 모듈 `StateTree`(UE StateTreeModule)와 `GameplayStateTree`(UE GameplayStateTreeModule)를 새로 만든다. 이름은 UE 그대로다(일반 용어 — behavior tree와 같다) | UE 모듈 경계. 실행기가 World 없이 시험된다 |
| SRD2 | 컴파일은 런타임 모듈의 `StateTreeCompiler`가 한다. 저장하는 것은 편집 데이터(상태·노드·전환·binding)이고, template은 로드 뒤 처음 쓸 때 만들어 에셋마다 나눈다(33장 공유 값). 컴파일 진단은 Error 로그로 내고, 실패한 에셋은 시작을 거부한다. 쿠킹은 같은 컴파일러로 검증해 실패하면 쿠킹을 실패시킨다 | AI 런타임 AID2(불변 실행 사본) 선례다. UE는 편집기가 컴파일한 결과와 편집 데이터를 함께 저장해 두 사본이 어긋날 수 있다(`LastCompiledEditorDataHash`·재컴파일 경로). 한 원천에서 만들면 그 문제가 없다. 컴파일 비용은 에셋마다 한 번이다 |
| SRD3 | 노드는 에셋 노드(리플렉션 클래스 — 설정·참조, 에셋 subobject)와 실행 노드(`StateTreeRuntimeNode` 파생 C++ 객체 — 동작)로 나눈다. 에셋 노드의 `CreateRuntimeNode`가 컴파일 때 실행 노드를 만든다. 노드 instance data는 리플렉션 struct이고, 노드가 형식과 기본값을 정한다 | 리플렉션 struct는 virtual 함수를 가질 수 없다(RMC2301). UE는 노드가 virtual이 있는 USTRUCT다. behavior tree AID12와 같은 나눔이다 |
| SRD4 | 매개변수 묶음은 Core `PropertyBag`(SR0)이다. XF10 런타임 struct 배치를 엔진이 직접 만든다(host = PropertyBag). ObjectRuntime에 둔다 | UE `FInstancedPropertyBag`은 CoreUObject StructUtils다. 매개변수는 편집기에서 C++ 형식 없이 만든다. XF10이 같은 문제(C++ 형식 없는 struct)를 이미 풀었다 |
| SRD5 | property binding 경로는 Core `PropertyPath`다. 컴파일이 경로를 원천·대상 struct 스키마에 풀어 복사 명령(offset·값 종류·변환)으로 바꾼다. 원천 struct는 binding 원천 id(Guid — 노드·상태 매개변수·전역 매개변수·문맥 data)로 가리킨다 | UE `FPropertyBindingPath`(struct id + segment)와 같은 모양이다. 실행 중 이름을 풀지 않는다 |
| SRD6 | event tag는 `tags::Tag`이고, 계층 판정은 World 태그 사전으로 한다. 사전이 없을 때 계층 판정이 필요하면 event가 맞지 않는다고 보고 Warning을 한 번 낸다 | AI 런타임 AID26 선례. UE `FGameplayTag::MatchesTag` |
| SRD7 | 실행은 game thread 하나에서 한다. 비동기 완료(delegate 콜백)는 약한 실행 문맥이 instance data를 세대 handle로 다시 찾는 길뿐이다 | UE도 실행기가 thread-safe가 아니다(`FStateTreeWeakExecutionContext`). Rocks 객체 계약(Borrow 밖에서 쥐지 않음)과 같다 |
| SRD8 | 상한은 UE 값을 따른다: 활성 상태 8, frame 8, event 64, 노드 번호 16 bit. 넘으면 컴파일 Error(정적)거나 실행 중 Error 뒤 실패다 | UE `FStateTreeActiveStates::MaxStates`·`MaxExecutionFrames`·`MaxActiveEvents`·`FStateTreeIndex16`. 고정 상한이라 실행 중 할당이 없다 |
| SRD9 | 스크립트 노드와 UObject instance data는 SR7이고 FR3을 기다린다 | AI7과 같은 선행이다. 그 전에는 C++ 노드만 있다 |
| SRD10 | StateTree 편집기와 debugger 창은 Rocks Strata 몫이다. 이 문서는 편집 데이터·컴파일 진단·trace 형식까지만 정한다 | AI 런타임 범위 밖 규칙과 같다 |

### 1.8 개정 이력

- 개정 1(2026-12-16): CR46 착수 — 범위, 모듈(`StateTree`·`GameplayStateTree`), 에셋과 World의 경계, 실행 모양 요약, 이름 대응, 단계 SR0–SR8, 결정 SRD1–SRD10.

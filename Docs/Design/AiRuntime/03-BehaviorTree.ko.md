# AI 런타임 — 3. behavior tree 에셋·노드·template(AI2a)

[목차](README.ko.md)

## 3. behavior tree 에셋·노드·template(AI2a)

UE 원본: `AI/Classes/BehaviorTree/BehaviorTree.h`·`BTNode.h`·`BTCompositeNode.h`·`BTTaskNode.h`·`BTDecorator.h`·`BTService.h`·`BTAuxiliaryNode.h`·`BehaviorTreeTypes.h`·`BehaviorTreeManager.h`, `AI/Private/BehaviorTree/BehaviorTreeManager.cpp`(`LoadTree`·`InitializeNodeHelper`·`MergeDecoratorOpsHelper`), `AI/Public/BehaviorTreeNodeInitializationData.h`, `AI/Classes/BehaviorTree/Tasks/BTTask_RunBehavior.h`·`BTTask_RunBehaviorDynamic.h`.

### 3.1 AI2 나눔

UE behavior tree 핵심(`BehaviorTreeComponent.cpp` 3600줄)을 네 단계로 나눈다. 단계마다 설계 세부 → 구현 → 커밋·push다.

| 단계 | 내용 | 장 |
|---|---|---|
| AI2a | 에셋(`BehaviorTree`)과 에셋 노드 클래스, 실행 노드 기반, template 만들기(실행 순번·부모·memory 배치·하위 트리 모음·root decorator 주입), 패키지 왕복, 기본 composite `BtSelector`·`BtSequence` | 3장 |
| AI2b | 실행기 `BehaviorTreeComponent` 핵심: instance stack, 시작·정지, 탐색(자식 고르기·decorator 조건·논리 연산), task 실행·결과·latent 끝·중단, node memory 초기화·정리, service·보조 노드 활성·Tick, AI 메시지 | 4장 |
| AI2c | decorator 관찰자 중단(`FlowAbortMode` — Self·LowerPriority·Both), 실행 요청·탐색 되돌림, 병렬 task(`BtSimpleParallel`) | 5장 |
| AI2d | 하위 트리 실행(`BtTaskRunBehavior` — instance push·pop), 동적 하위 트리(`BtTaskRunBehaviorDynamic` — 태그·로드), 일시 정지·다시 시작, 자원 잠금, AiController `RunBehaviorTree`·`UseBlackboard` | 6장 |

### 3.2 노드 형태(AID12)

UE 노드는 `UBTNode` 파생 UObject다. 설정은 UPROPERTY, 동작은 virtual이고, `LoadTree`가 에셋 노드를 template으로 복제(`StaticDuplicateObject`)해 모든 component가 나눠 쓴다. 노드 객체는 상태가 없고, component마다 상태는 node memory(실행 순번마다 정한 offset의 byte 블록)에 둔다.

Rocks는 에셋 객체를 World 쪽에서 쥘 수 없다(1.3절 — 실행은 에셋 범위 밖이다). 그래서 노드 하나를 둘로 나눈다.

- **에셋 노드**: `BtNode` 파생 리플렉션 클래스(Object)다. 설정 필드(ROCKS_PROPERTY)와 참조(`ObjectRef` — 하위 트리·자식 노드·decorator·service)를 가진다. `BehaviorTree` 에셋의 하위 객체로 같은 패키지에 산다. 편집기·패키지 저장이 다루는 것은 이것이다.
- **실행 노드**: `BtRuntimeNode` 파생 C++ 객체(리플렉션 없음)다. UE 노드의 virtual 동작(`ExecuteTask`·`CalculateRawConditionValue`·`TickNode`…)을 가진다. template이 가지며 만든 뒤 바뀌지 않는다(`const` 호출만 — UE 비-instance 노드와 같다).
- 에셋 노드 클래스는 `virtual Result<UniquePtr<BtRuntimeNode>> CreateRuntimeNode(BtBuildContext& context) const`를 구현한다. template 만들기가 에셋 범위 안에서 노드마다 부른다. 실행 노드는 필요한 설정을 값으로 복사하고, blackboard key 선택자는 `context.Blackboard()`(트리 blackboard 사본)로 푼다(UE `InitializeFromAsset`).
- 리플렉션 struct는 virtual 함수를 가질 수 없다(RMC2301). 그래서 "struct 하나(설정+동작)"가 아니라 "클래스(설정) + 실행 객체(동작)"다. UE에서도 노드마다 memory struct(`FBTWaitTaskMemory` 등)를 따로 쓰므로 사용자가 쓰는 형식 수는 같다(설정·동작·memory 셋).
- UE `bCreateNodeInstance`(component마다 노드 객체 복제)는 AI7(스크립트 노드)에서 정한다. AI2–AI4의 노드는 모두 공유 실행 노드다.

### 3.3 에셋

`Ai/BehaviorTree/BehaviorTree.h`:

| 필드(ROCKS_PROPERTY) | UE | 뜻 |
|---|---|---|
| `ObjectRef<BtCompositeNode> rootNode` | `RootNode` | 뿌리 composite. 비어 있으면 실행할 수 없는 트리다 |
| `ObjectRef<BlackboardData> blackboardAsset` | `BlackboardAsset` | 트리가 쓰는 blackboard(Hard 의존) |

- `BehaviorTree : Asset`. 노드는 이 에셋의 하위 객체이고 참조는 같은 패키지의 `ObjectRef`다.
- **root decorator**: UE `RootDecorators`·`RootDecoratorOps`는 뿌리 노드의 decorator(3.4절 `decorators`·`decoratorOps`)로 둔다. 뿌리 decorator는 트리를 하위 트리로 쓸 때만 뜻이 있다(부모 트리의 `RunBehavior` 가지에 주입 — 3.6절). 트리를 직접 실행하면 UE처럼 무시한다.
- EditorOnly: UE `BTGraph`·`LastEditedDocuments`(편집기 그래프)는 Strata 몫이다(AI2a는 두지 않는다).

### 3.4 에셋 노드 클래스

`Ai/BehaviorTree/` 아래 클래스당 파일이다.

| 클래스 | UE | 필드(ROCKS_PROPERTY) |
|---|---|---|
| `BtNode`(Abstract) | `UBTNode` | `String nodeName`(Edit — 비면 설명은 클래스 이름) |
| `BtCompositeNode`(Abstract) | `UBTCompositeNode` | `ObjectRefArray<BtNode> children`(composite 또는 task), `ObjectRefArray<BtService> services`, `bool applyDecoratorScope` |
| `BtTaskNode`(Abstract) | `UBTTaskNode` | `ObjectRefArray<BtService> services`, `bool ignoreRestartSelf` |
| `BtAuxiliaryNode`(Abstract) | `UBTAuxiliaryNode` | — |
| `BtDecorator`(Abstract) | `UBTDecorator` | `bool inverseCondition`, `BtFlowAbortMode flowAbortMode` |
| `BtService`(Abstract) | `UBTService` | `float interval`(0.5), `float randomDeviation`(0.1), `bool callTickOnSearchStart`, `bool restartTimerOnEachActivation` |
| `BtSelector`·`BtSequence` | `UBTComposite_Selector`·`_Sequence` | — |
| `BtTaskRunBehavior` | `UBTTask_RunBehavior` | `ObjectRef<BehaviorTree> behaviorAsset` |
| `BtTaskRunBehaviorDynamic` | `UBTTask_RunBehaviorDynamic` | `Name injectionTag`, `ObjectRef<BehaviorTree> defaultBehaviorAsset` |

- **가지 decorator**: UE는 decorator를 composite의 자식 연결(`FBTCompositeChild::Decorators`·`DecoratorOps`)에 둔다. 노드의 부모는 하나뿐이므로 Rocks는 자식 노드 쪽에 둔다: `BtNode`가 아닌 "가지 끝" 두 클래스(`BtCompositeNode`·`BtTaskNode`)에 `ObjectRefArray<BtDecorator> decorators`와 `Array<BtDecoratorLogic> decoratorOps`가 있다. 뜻은 "이 노드로 들어가는 가지의 decorator"로 UE와 같다. 뿌리 노드의 것은 root decorator다(3.3절).
- `BtDecoratorLogic { BtDecoratorLogicOp operation; uint16 number; }`, `BtDecoratorLogicOp { Invalid, Test, And, Or, Not }`(UE `EBTDecoratorLogic`). 비어 있으면 모든 decorator의 And다(UE).
- `BtFlowAbortMode { None, LowerPriority, Self, Both }`(UE `EBTFlowAbortMode`). 부모 composite가 못 하는 중단 모드는 실행 노드를 만들 때 고친다(UE 편집기 `UpdateFlowAbortMode`와 같은 결과 — 3.7절 4).
- 동적 하위 트리 태그는 AI2d에서 `tags::Tag`(안정 Guid — TagDictionary)로 바꾼다(6.3절, AID26). AI2a는 `Name`이었다.
- 시험용 노드(조건·결과를 정할 수 있는 task·decorator·service)는 시험 fixture 모듈 쪽 클래스다(엔진 모듈에 넣지 않는다).

### 3.5 실행 노드

`Ai/BehaviorTree/Runtime/` 아래 클래스당 파일이다. 모두 `noexcept`이고 template이 만든 뒤 `const`로만 부른다.

| 클래스 | 공통 정보 |
|---|---|
| `BtRuntimeNode` | `ExecutionIndex()`(uint16), `TreeDepth()`(uint8), `Parent()`(composite 실행 순번 — 뿌리는 무효), `MemoryOffset()`·`SpecialMemoryOffset()`, `NodeName()`, `NodeType()`(에셋 노드 클래스 `TypeId` — 설명), virtual `InstanceMemorySize()`·`InstanceMemoryAlignment()`·`InitializeMemory(component, memory, BtMemoryInit)`·`CleanupMemory(component, memory, BtMemoryClear)`·`StaticDescription(String&)`·`DescribeRuntimeValues(…)` |
| `BtRuntimeComposite` | 자식 목록(자식마다 실행 노드 순번·decorator 범위·논리 연산 범위), service 목록, `LastExecutionIndex()`, virtual `NextChild(search, previous, lastResult) → int32`(UE `GetNextChildHandler`)·`CanAbortLowerPriority()`·`CanAbortSelf()`(기본 참 — UE), 알림 표지(UE `bUseChildExecutionNotify` 등) |
| `BtRuntimeTask` | service 목록, `IgnoreRestartSelf()`, 표지 `notifyTick`·`notifyTaskFinished`·`tickIntervals`, virtual `ExecuteTask`·`AbortTask`·`TickTask`·`OnMessage`·`OnTaskFinished` |
| `BtRuntimeAuxiliary` | 가지의 자식 번호(`ChildIndex` — UE `InitializeParentLink`), 표지 `notifyBecomeRelevant`·`notifyCeaseRelevant`·`notifyTick`·`tickIntervals`, virtual `OnBecomeRelevant`·`OnCeaseRelevant`·`TickNode` |
| `BtRuntimeDecorator` | `InverseCondition()`, `FlowAbortMode()`, `IsInjected()`, 표지 `notifyActivation`·`notifyDeactivation`·`notifyProcessed`, virtual `CalculateRawConditionValue`·`OnNodeActivation`·`OnNodeDeactivation`·`OnNodeProcessed` |
| `BtRuntimeService` | `Interval()`·`RandomDeviation()`, `CallTickOnSearchStart()`·`RestartTimerOnEachActivation()`, 표지 `notifyOnSearch`, virtual `OnSearchStart` |

- **구현 세부(개정 6)**: 실행 노드 생성자는 allocator를 받지 않는다. 이름(`NodeName`·`NodeTypeName`)과 목록(composite 가지·decorator·연산·service, task service)은 template이 가진 배열의 view이고 만들기 끝에 채운다. 노드 종류는 `BtRuntimeNodeKind`(Composite·Task·Decorator·Service)이고 가지는 `BtRuntimeChild { node, firstDecorator, decoratorCount, firstOperation, operationCount }`(범위는 composite의 `Decorators()`·`DecoratorOps()` 안)다. `BtBuildContext::MakeNode<T>(args…)`가 묶음 allocator로 만들어 `UniquePtr<BtRuntimeNode>`로 돌려준다. 기반 클래스 필드(composite `applyDecoratorScope`, task `ignoreRestartSelf`, decorator 반전·중단 모드, service 간격·편차·표지)는 만들기가 에셋 노드에서 옮긴다. 하위 트리 task 실행 노드는 `BtRuntimeRunBehavior`(`SubtreeTemplate()`)·`BtRuntimeRunBehaviorDynamic`(`InjectionTag()`·`DefaultSubtreeTemplate()`), 기본 composite 실행 노드는 `BtRuntimeSelector`·`BtRuntimeSequence`(UE `GetNextChildHandler` — Sequence는 `CanAbortLowerPriority` 거짓)다.
- 실행 함수의 인자(component·search data·memory)와 결과 형식(`BtNodeResult { Succeeded, Failed, Aborted, InProgress }`)은 AI2b가 정한다. AI2a는 virtual 자리와 기본 동작(UE 기본 구현과 같은 값 — `ExecuteTask`는 Succeeded, `AbortTask`는 Aborted, `CalculateRawConditionValue`는 참)만 둔다.
- 메모리 형식: 실행 노드는 node memory 형식을 `InstanceMemorySize()`·`InstanceMemoryAlignment()`로 알리고 `InitializeMemory`가 제자리 생성, `CleanupMemory`가 소멸한다. 도우미 `BtNodeMemory<T>`(형식 T의 크기·정렬과 생성·소멸)를 둔다(UE `InitializeNodeMemory<T>`·`CleanupNodeMemory<T>`).
- special memory: 기반 클래스가 쓰는 몫(UE `FBTAuxiliaryMemory`·`FBTTaskMemory` — tick 간격 남은 시간)은 `SpecialMemorySize()`·`SpecialMemoryAlignment()`다(`BtTickIntervalMemory { nextTickRemainingTime, accumulatedDeltaTime }`). 표지 `tickIntervals`가 없으면 0이다(UE). service는 UE처럼 생성자에서 `notifyTick`·`tickIntervals`·`notifyOnSearch`를 켠다.

### 3.6 template

`BehaviorTreeTemplate`(`Ai/BehaviorTree/BehaviorTreeTemplate.h`)은 트리 하나의 불변 실행 사본이다. `BehaviorTreeTemplateSet`은 한 번에 만든 template 묶음이다.

- **묶음**: 요청한 트리(0번)와 그 트리에서 닿는 정적 하위 트리(`BtTaskRunBehavior::behaviorAsset`, `BtTaskRunBehaviorDynamic::defaultBehaviorAsset` — Hard 참조라 함께 로드된다)를 모두 담는다. 하위 트리 실행 노드는 묶음 안 번호로 template을 가리킨다. 그래서 하위 트리 순환(A → B → A)도 `SharedPtr` 순환 없이 담긴다(UE는 template을 관리자 표로 가리키고 순환은 실행 때 instance stack 깊이로 막는다 — AI2d).
- 묶음은 `SharedPtr<const BehaviorTreeTemplateSet>`으로 나눈다(AID2). component·실행 instance는 묶음과 그 안 번호를 쥔다.
- template 하나가 가진 것: 실행 노드 배열(실행 순번 순 — `Node(index)`), 뿌리 = 0번, `InstanceMemorySize()`·`InstanceMemoryAlignment()`, 트리 blackboard 사본(`SharedPtr<const BlackboardLayout>` — 없으면 null), 에셋 이름(설명·로그), 에셋 handle(같은 트리 판정 — `BlackboardLayout::Asset`과 같은 뜻).
- 사용자 실행 노드는 묶음 allocator(만든 쪽이 준다)로 만든다.

### 3.7 template 만들기

`BuildBehaviorTreeTemplates(ObjectRegistry&, const ObjectAccessContext&, ObjectHandle tree, Allocator&) → Result<SharedPtr<const BehaviorTreeTemplateSet>>`. 에셋 범위에서 부른다(blackboard `BuildBlackboardLayout`과 같다).

1. **트리 모으기**: 요청 트리부터 너비 우선으로 정적 하위 트리 참조를 따라가 묶음 번호를 준다(같은 에셋 handle은 한 번). 트리 수 상한은 `MaxBehaviorTreeTemplates`(256)이고 넘으면 Error 로그 `Behavior tree ({Asset}) reaches more than {Limit} subtrees` 뒤 `CapacityExceeded`다.
2. **blackboard**: 트리마다 `blackboardAsset`의 사본을 만든다(`BuildBlackboardLayout` — 같은 에셋은 묶음 안에서 한 번). 사본 만들기 실패는 그 오류다(원인 로그는 2.4절).
3. **실행 순번**(UE `InitializeNodeHelper` 순서 그대로): 노드 → (composite면) 그 service들 → 자식마다 [그 자식의 decorator들 → (자식이 `BtTaskRunBehavior`면) 하위 트리 root decorator 주입 → (자식이 task면) 그 task의 service들 → 자식 노드(재귀, 깊이 + 1)]. composite의 `LastExecutionIndex`는 마지막 자손 순번이다. 부모·깊이는 UE와 같다: composite service·가지 decorator·task service의 부모는 그 composite이고 깊이는 composite 깊이, 가지 번호는 composite service가 `BtChildOwnedByComposite`(0xFF), 나머지는 가지 번호다. 가지 번호는 건너뛴 가지를 세지 않는다. 순번은 uint16이고 넘으면 `CapacityExceeded`(Error 로그 `Behavior tree ({Asset}) has more than {Limit} nodes`), 깊이는 uint8이고 넘으면 Error `Behavior tree ({Asset}) has more than {Limit} levels`와 `CapacityExceeded`다(노드 참조 순환도 여기서 멈춘다). composite 자식 수는 `MaxBehaviorTreeChildren`(255 — 보조 노드 가지 번호가 uint8이고 0xFF는 OwnedByComposite)이고 넘으면 Error `Behavior tree ({Asset}) composite ({Node}) has more than {Limit} children`과 `CapacityExceeded`다. 가지 하나의 논리 연산 수(주입 합친 뒤)는 `MaxBtDecoratorOps`(255 — 실행기의 연산 stack이 고정 크기다, 4.5절)이고 넘으면 Error `Behavior tree ({Asset}) composite ({Node}) branch {Branch} has more than {Limit} decorator operations`와 `CapacityExceeded`다(개정 7).
4. **실행 노드 만들기**: 위 순서로 에셋 노드마다 `CreateRuntimeNode`를 부른다. 실패는 그 오류다(Error 로그 `Behavior tree ({Asset}) node ({Node}) can't be created: {Error}` — 빈 포인터 성공은 `InvalidArgument`로 본다). 실행 노드 종류가 에셋 노드 종류와 다르면 Error `Behavior tree ({Asset}) node ({Node}) created a runtime node of another kind`와 `InvalidArgument`다. 노드 이름은 `nodeName`, 비면 클래스 도구 이름(`TypeSchema::toolName`)이다. 기반이 정하는 것(순번·부모·깊이·가지 번호·주입 표지·흐름 중단 고침)은 만들기가 채운다. 흐름 중단 고침은 UE `UBTDecorator::UpdateFlowAbortMode`(편집기가 저장 전에 하는 것)를 실행 사본에 한다: 부모 composite(주입 decorator는 부모 트리의 composite)가 낮은 우선순위 중단을 못 하면(`CanAbortLowerPriority` 거짓) Both → Self(자기 중단 가능) 또는 None, LowerPriority → None이고, 자기 중단을 못 하면(`CanAbortSelf` 거짓) Both → LowerPriority(낮은 우선순위 가능) 또는 None, Self → None이다. 바꾼 값은 Warning 로그 `Behavior tree ({Asset}) decorator ({Node}) can't use abort mode {Mode} under {Parent}`다(편집기가 막는 값이 데이터로 들어온 경우다). decorator 클래스의 허용 표지(UE `bAllowAbortNone`·`bAllowAbortLowerPri`·`bAllowAbortChildNodes`)는 편집기 화면이 고를 수 있는 값을 줄이는 것이라(UE도 실행은 보지 않는다) 실행 노드에 두지 않는다 — 편집기(Strata)가 쓸 클래스 정보로 남긴다.
5. **빈 참조**: 자식·decorator·service 자리의 빈 참조는 UE처럼 Warning 로그(`{Asset} has missing service node! (parent: {Parent})`·`{Asset} has missing decorator node! (parent: {Parent}, branch: {Branch})`·`{Asset} has missing child node! (parent: {Parent}, branch: {Branch})`) 뒤 건너뛴다. 빈 자식 Warning은 Rocks가 더한 것이다(UE 자식 연결은 composite·task 칸이 둘 다 비면 말없이 건너뛴다). `children`은 `BtNode` 참조라 composite·task가 아닌 노드도 들어갈 수 있다: Warning `{Asset} has child node ({Node}) that is not a composite or task! (parent: {Parent}, branch: {Branch})` 뒤 건너뛴다. null 트리 handle은 `Behavior tree (None) has no root node` Error 뒤 `InvalidArgument`다. 하위 트리 root decorator 자리의 빈 참조는 `{Asset} can't inject decorator from {Subtree}! (parent: {Parent}, branch: {Branch})`다. 뿌리 노드가 비면 Error `Behavior tree ({Asset}) has no root node` 뒤 `InvalidArgument`다(UE `LoadTree` false). 하위 트리의 뿌리가 비면 그 하위 트리 template은 실행할 수 없는 표지를 가진다(실행 때 실패 — AI2d).
6. **root decorator 주입**: `BtTaskRunBehavior` 가지에 하위 트리 뿌리 decorator를 복사해 가지 decorator 뒤에 붙이고(주입 표지), 논리 연산을 UE `MergeDecoratorOpsHelper`대로 합친다: 원래 decorator가 있으면 맨 앞에 And(원래 연산이 있으면 2, 없으면 원래 수 + 1)를 넣고 원래 연산이 없으면 원래 decorator마다 Test를 더한다. 주입 연산이 없으면 And(주입 수) + 주입 decorator마다 Test, 있으면 주입 연산을 복사하되 Test 번호에 원래 decorator 수를 더한다. 주입 decorator의 실행 노드는 하위 트리 에셋 노드에서 만들고 부모 트리의 blackboard로 푼다(UE `InitializeFromAsset(TreeAsset)` — 부모 트리).
7. **memory 배치**: 노드마다 크기 = special(instance 정렬로 올림) + instance, 블록 정렬 = special이 있으면 둘의 큰 정렬, 없으면 instance 정렬이다. `SpecialMemoryOffset()`은 블록 시작, `MemoryOffset()`은 instance 시작이다. 정렬이 0이거나 2의 거듭제곱이 아니면 Error `Behavior tree ({Asset}) node ({Node}) has invalid memory alignment {Alignment}`와 `InvalidArgument`다. 크기 합 초과 로그는 `Behavior tree ({Asset}) needs more than {Limit} bytes of node memory`다. UE는 4 byte 올림으로 크기 내림차순 정렬해 offset을 준다. Rocks는 정렬을 지킨다: (정렬 내림차순, 크기 내림차순, 실행 순번 오름차순)으로 정렬하고 offset을 각 노드 정렬로 올린다. `InstanceMemoryAlignment()`는 노드 정렬의 최댓값이다. 크기 합은 uint32이고 넘으면 `CapacityExceeded`다(UE uint16 — 2.9절 같은 표의 차이로 적는다).
8. 묶음 만들기 실패는 만든 실행 노드를 모두 소멸한다(묶음 allocator 누수 없음).

### 3.8 패키지

- `BehaviorTree`·노드 클래스는 에디터·쿠킹 패키지에 저장한다. 노드는 트리 에셋 하위 객체다(대표 에셋 아래).
- `blackboardAsset`·`behaviorAsset`·`defaultBehaviorAsset`은 다른 패키지면 Hard 의존이다(UE 하드 참조 — 함께 로드).
- 노드 클래스는 WorldOnly가 아니다(에셋 Registry 정책 `rejectWorldOnly`).

### 3.9 시험(AI2a)

새 파일 `Ai/Tests/BehaviorTreeTemplateTests.cpp`. 시험 노드는 새 시험 fixture 모듈 `AiTestFixtures`(Developer, 헤더만 — EngineTests만 의존)의 `ai_fixture::TestTask`·`TestDecorator`·`TestService`·`TestComposite`다: memory 크기·정렬, tick 간격, 만들기 실패, 다른 종류 실행 노드(task), key 선택자(task·decorator), 중단 가능 여부(composite)를 정하고, 저장하지 않는 `liveCounter` 칸으로 실행 노드 생존 수를 센다(실패 뒤 누수 없음 확인).

| 시험 | 내용 |
|---|---|
| `BehaviorTree_ExecutionOrder` | 실행 순번이 UE 순서(노드 → composite service → 가지 decorator → task service → 자식), 부모·깊이·가지 번호, `LastExecutionIndex` |
| `BehaviorTree_MemoryLayout` | 정렬·크기·순번 정렬, offset 정렬, special memory, 총 크기·정렬 |
| `BehaviorTree_MissingNodesSkipped` | 빈 자식·decorator·service Warning과 건너뜀, 뿌리 없음 `InvalidArgument`, 노드 만들기 실패 전파와 누수 없음 |
| `BehaviorTree_SubtreesCollected` | 정적 하위 트리 묶음 번호, 순환(A → B → A), root decorator 주입과 연산 합치기(원래 연산 있음·없음 × 주입 연산 있음·없음), 상한 |
| `BehaviorTree_FlowAbortModeFixed` | 부모 composite가 못 하는 중단 모드 고침(Both·LowerPriority·Self 각각)과 Warning, 주입 decorator는 부모 트리 composite 기준 |
| `BehaviorTree_BlackboardResolved` | 트리 blackboard 사본, 실행 노드의 key 선택자 풀기, 같은 blackboard는 한 번 |
| `BehaviorTreeAsset_PackageRoundTrip` | 에디터 패키지 왕복(노드 하위 객체·참조·연산), 하위 트리·blackboard Hard 의존, 재저장 byte, 로드한 에셋의 template이 원본과 같음 |

### 3.10 리뷰 반영(2026-12-14)

밀린 단계 리뷰(AI2·AI3)에서 고친 것이다(개정 31).

- **decorator 연산 검사**: 가지마다 빠진(null) decorator를 건너뛴 뒤 Test 번호를 남은 decorator 번호로 당긴다(원래 decorator와 주입 root decorator 각각). 빠진 decorator를 시험하는 Test가 있거나, 합친 연산이 한 식 나무가 아니면(Test 번호가 가지 decorator 수 이상, And·Or·Not 자식 수 0, 자식이 모자람, 식이 끝난 뒤 연산이 더 있음, `Invalid` 연산) Error `Behavior tree ({Asset}) composite ({Node}) branch {Branch} has decorator operations that do not match its decorators`와 `InvalidArgument`로 만들기를 끝낸다. 연산 수 상한(`CapacityExceeded`)을 먼저 본다. UE `InitializeNodeHelper`는 null을 지우기만 하고 연산을 고치지 않아 엉뚱한 decorator를 시험하거나 범위 밖을 읽는다.
- **시험** `BehaviorTree_DecoratorOpsChecked`: 빠진 0번 뒤 번호 당기기, 거절 다섯 경우(빠진 것 시험·범위 밖·자식 모자람·남는 연산·자식 수 0)와 Error 수, 누수 없음.

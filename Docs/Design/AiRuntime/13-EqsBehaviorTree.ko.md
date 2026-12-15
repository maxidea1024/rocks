# AI 런타임 — 13. EQS 실행 연결(AI8c)

[목차](README.ko.md)

## 13. EQS 실행 연결(AI8c)

11장 EQS 핵심 위에 behavior tree·AI task에서 질의를 돌리는 길을 더한다(11.14절 개요의 상세 — 개정 54). 구조와 기본값은 UE 5.8 `AIModule/Classes/EnvironmentQuery/EnvQueryTypes.h`(`FAIDynamicParam`·`FEQSParametrizedQueryExecutionRequest`), `Private/EnvironmentQuery/EnvQuery.cpp`(`FEQSParamsExporter`·`CollectQueryParams`), `EnvQueryManager.cpp`(`FEnvQueryRequest::SetDynamicParam`), `BehaviorTree/Services/BTService_RunEQS.cpp`, `BehaviorTree/Tasks/BTTask_RunEQSQuery.cpp`, `Tasks/AITask_RunEQS.cpp`를 따른다.

### 13.1 나눔

| 단계 | 내용 | 선행 |
|---|---|---|
| AI8c1 | 매개변수 요청 — `AiDynamicParam`(13.2절), `EnvQueryParametrizedRequest`·`EnvQueryPreparedRequest`(13.3절), behavior tree 묶음의 질의 template(13.4절), `CollectEnvQueryParams`(13.5절), 질의 요청 id(13.6절), item 형식 `StoreInBlackboard` 시험 | AI8a, AI2 |
| AI8c2 | 노드 — `BtServiceRunEqs`(13.7절), `BtTaskRunEqsQuery`(13.8절), `AiTaskRunEqs`(13.9절) | AI8c1, AI3b |

blackboard key에 든 질의 에셋을 돌리는 UE `bUseBBKeyForQueryTemplate`는 들이지 않는다(11.16절 차이 9). Rocks blackboard Object 값은 World 객체 handle이고 World는 에셋 Registry를 모른다. 쓰는 곳이 생기면 World 에셋 접근과 함께 더한다.

UE Blueprint 질의 경로(`UEnvQueryManager::RunEQSQuery`·`UEnvQueryInstanceBlueprintWrapper`)는 이 단계 밖이다 — Sparks 연결 단계가 다룬다.

### 13.2 `AiDynamicParam`(AI8c1)

ROCKS_STRUCT 값 struct(`Ai/Eqs/AiDynamicParam.h` — UE `FAIDynamicParam`). 선택자가 할당기를 받아 `AiDynamicParam(Allocator&)`다.

| 필드 | 기본 | UE |
|---|---|---|
| `paramName`(Name) | None | `ParamName` |
| `paramType`(`AiParamType`) | Float | `ParamType` |
| `allowBlackboardKey` | 참 | `bAllowBBKey` |
| `value`(float) | 0 | `Value`(Int는 정수 값, Bool은 0보다 크면 참 — `EnvNamedValue`와 같다) |
| `blackboardKey`(`BlackboardKeySelector`) | 비어 있음, `noneIsAllowedValue = true` | `BBKey`(`AllowNoneAsValue(true)`) |

- **`ConfigureBlackboardKey() → Result<void>`**(UE `ConfigureBBKey`): filter를 비우고 형식대로 넣는다 — Float·Int는 Float·Int filter 둘, Bool은 Bool filter다. `noneIsAllowedValue`는 참이다. 오류: 할당 실패.
- **filter는 저장되지 않는다**: `BlackboardKeySelector`의 허용 종류는 실행 값(`ROCKS_NATIVE`)이고 배열 원소는 역직렬화로 만들어져 비어 있다(UE `AllowedTypes`는 저장된다). 그래서 쓰는 쪽이 매번 넣는다 — 준비(13.3절)는 매개변수 사본에 `ConfigureBlackboardKey`를 부른 뒤 key를 풀고, 편집기는 매개변수를 보여 줄 때 부른다(Strata 단계).
- 편집기가 `allowBlackboardKey`를 끄면 key 이름도 비운다(UE `InvalidateResolvedKey` — Strata 단계). 남은 key 이름은 준비가 Warning한다(13.3절).

### 13.3 매개변수 요청(AI8c1)

**`EnvQueryParametrizedRequest`**(ROCKS_STRUCT, `Ai/Eqs/EnvQueryParametrizedRequest.h` — UE `FEQSParametrizedQueryExecutionRequest`). 노드 에셋 필드다.

| 필드 | 기본 | UE |
|---|---|---|
| `queryTemplate`(`ObjectRef<EnvQuery>`) | null | `QueryTemplate`(Hard — 13.4절) |
| `queryConfig`(`Array<AiDynamicParam>`) | 빈 배열 | `QueryConfig` |
| `runMode`(`EnvQueryRunMode`) | SingleResult | `RunMode` |

**`EnvQueryPreparedRequest`**(C++ 실행 값, `Ai/Eqs/EnvQueryPreparedRequest.h`): 노드 template 만들기가 만들고 실행 노드가 쥔다(불변 — 묶음 수명).
- 담는 것: `SharedPtr<const EnvQueryTemplate>`(질의가 없으면 null), run mode, 매개변수 표(이름·형식·값·풀린 blackboard key·key 종류).
- **만들기** `PrepareEnvQueryRequest(BtBuildContext&, const EnvQueryParametrizedRequest&) → Result<EnvQueryPreparedRequest>`(UE `InitForOwnerAndBlackboard`):
  - `queryTemplate`가 null이면 Warning `{Node} has no EQS query; it fails at run time` 뒤 template 없는 요청이다(UE는 실행 때 `INDEX_NONE` — 원인을 만들 때 남긴다).
  - template은 `BtBuildContext::AcquireEnvQueryTemplate`(13.4절)이다. 만들기 오류는 그 오류다(앞에 원인 로그 — 고장 난 질의 에셋은 트리 만들기 실패).
  - 매개변수마다 선택자 사본에 `ConfigureBlackboardKey`를 부르고(13.2절 — 저장되지 않은 filter), `allowBlackboardKey`이고 key 이름이 있으면 `BtBuildContext::ResolveKeySelector`로 푼다(트리에 blackboard가 없으면 그 Warning 뒤 key 없음 — 값을 쓴다). `allowBlackboardKey`가 거짓인데 key 이름이 있으면 Warning `{Node}: dynamic param {Param} doesn't allow a blackboard key but has one; using its value` 뒤 값을 쓴다(UE `ensureMsgf`). 풀린 key 종류가 형식의 filter 밖이면(Float·Int 매개변수에 Float·Int 아닌 key, Bool에 Bool 아닌 key) Warning `{Node}: dynamic param {Param} can't read {Kind} key {Key}; using its value` 뒤 값을 쓴다.
  - 오류: 할당 실패, template 만들기 오류.
- **실행** `Execute(World&, ObjectHandle querier, const BlackboardComponent*, EnvQueryFinishedDelegate) const → int32`(UE `Execute`): template이 없으면 `EnvQueryInvalidId`다(만들 때 Warning을 남겼다). `EnvQueryRequest`를 만들고 매개변수마다 값을 넣은 뒤 `EnvQueryRequest::Execute(world, runMode, finished)`다(UE `SetDynamicParam`).
  - key가 있으면 blackboard 값을 읽는다. key 종류대로 읽어 매개변수 형식으로 바꾼다 — Float 매개변수는 Float key 그대로·Int key는 float로, Int 매개변수는 Int key 그대로·Float key는 0쪽 버림(AID68), Bool은 Bool key다. UE는 매개변수 형식의 key로만 읽어 Int key를 받은 Float 매개변수가 0이다(차이 1).
  - key가 있는데 blackboard가 null이면 Warning `Query [{Query}]: dynamic param {Param} has a blackboard key but no blackboard was given; using its value` 뒤 값이다(UE `checkf`).
  - 매개변수 넣기 할당 실패는 Error 뒤 `EnvQueryInvalidId`다.

### 13.4 behavior tree 묶음의 질의 template(AI8c1)

behavior tree template 묶음은 World 밖에서 만든다(3.6절). 노드가 쓰는 질의 template도 그때 만들어 실행 노드가 `SharedPtr`로 쥔다(11.7절).

- **`BtBuildContext::AcquireEnvQueryTemplate(ObjectHandle query) → Result<SharedPtr<const EnvQueryTemplate>>`**: 한 묶음 만들기 안에서 질의 에셋마다 한 번 `BuildEnvQueryTemplate(Assets(), Access(), query, NodeAllocator())`로 만들어 캐시한다(같은 질의를 쓰는 노드 둘은 template 하나를 함께 쥔다). 캐시는 만들기가 끝나면 버린다. 오류: `BuildEnvQueryTemplate` 오류(앞에 원인 로그 `{Node}: EQS query {Query} can't be built: {Error}`), 할당 실패.
- 질의 에셋 참조는 노드 필드의 `ObjectRef`라 다른 패키지면 Hard 의존이다(하위 트리와 같다 — 3.4절).
- 수명: template은 묶음이 쥔다. template이 담은 `InstancedStruct`가 에셋 TypeRegistry 등록을 쥐므로 묶음은 에셋 Registry보다 먼저 놓는다(11.9절 `AcquireTemplate`와 같은 계약 — 묶음은 이미 실행 노드·blackboard 사본으로 같은 계약이다).

### 13.5 `CollectEnvQueryParams`(AI8c1)

`CollectEnvQueryParams(ObjectRegistry& assets, const ObjectAccessContext& access, ObjectHandle query, Array<AiDynamicParam>& params) → Result<void>`(`Ai/Eqs/EnvQueryParamCollect.h` — UE `UEnvQuery::CollectQueryParams`). 편집기가 노드의 `queryTemplate`을 바꿀 때 `queryConfig`를 맞춘다(Strata 단계가 부른다). 에셋 범위에서 부른다.

- `query`가 null이면 `params`를 비운다(UE `QueryConfig.Reset()`).
- option마다 생성기와 시험(null 시험은 건너뛴다)의 리플렉션 필드를 돈다(UE `FEQSParamsExporter::AddNamedValuesFromObject`). 생성기가 null인 option은 시험까지 통째로 건너뛴다(UE `continue`). 필드는 기반 클래스 필드를 포함한다(UE `PropertyLink` — `EnvQueryTest`의 `floatValueMin` 등). 노드의 최상위 필드만 보고 struct 안 struct는 들어가지 않는다(UE와 같다).
  - 형식이 `AiDataProviderIntValue`·`AiDataProviderFloatValue`·`AiDataProviderBoolValue`인 struct 필드: `binding` 형식이 `AiDataProviderQueryParams`이거나 그 파생(Random 포함 — UE `Cast`)이고 `paramName`이 None이 아니면 그 이름이 필요하다.
  - 원소가 `EnvQueryNode` 파생인 `ObjectRefArray` 필드(Composite 생성기의 자식)는 그 원소마다 같은 일을 한다(재귀).
- 같은 이름을 노드 둘이 다른 형식으로 요구하면 처음 요구한 형식이 기준이다(뒤 것은 이름만 필요로 센다 — UE `HasNamedValue`).
- 필요한 이름이 `params`에 없으면 끝에 더한다 — 형식은 값 struct 종류, 값은 `defaultValue`(Int는 float 값 그대로, Bool은 참 1·거짓 −1 — UE), 그 뒤 `ConfigureBlackboardKey`. UE는 Int 기본값의 bit를 float로 읽는다(차이 2).
- 이미 있는 이름은 값·key를 그대로 둔다(편집한 값 보존 — UE). 형식이 바뀌었으면 형식을 고치고 값을 새 기본값으로, key를 비운 뒤 `ConfigureBlackboardKey`다(UE는 옛 형식을 둔다 — 차이 3).
- 필요하지 않은 이름은 뺀다(UE). 순서는 남은 것의 원래 순서 뒤에 새 이름의 발견 순서다.
- 오류(앞 내용은 그대로): Borrow 오류, 필드 읽기 오류, 할당 실패.

### 13.6 질의 요청 id(AI8c1)

behavior tree task는 질의 끝을 AI 메시지 `QueryFinished`로 기다린다(4.10절). UE는 질의 id를 그대로 `FAIRequestID`로 쓰는데 첫 질의 id 0이 와일드카드(`AnyRequestID`)와 겹쳐, 병렬 가지의 두 질의 task가 서로의 끝을 받는다. Rocks는 `EqsQueryRequestId(int32 queryId) → AiRequestId`(`AiRequestId::FromValue(static_cast<uint32>(queryId) + 1)` — uint32로 더해 넘치지 않는다, 음수 id는 `AiRequestId::Invalid()` — `Ai/Eqs/EnvQueryTypes.h`)로 바꿔 보내고 기다린다(차이 4).

manager 질의 id는 0부터 `NumericLimits<int32>::Max()`까지 주고 그 다음은 0으로 돌아간다(AI8a `nextQueryId_++`의 int32 넘침을 이 단계에서 고친다 — 돌아간 id가 아직 도는 질의와 겹칠 수는 없다고 본다: 2³¹개 질의 동안 끝나지 않는 질의는 없다).

### 13.7 `BtServiceRunEqs`(AI8c2)

에셋 `BtServiceRunEqs : BtServiceBlackboardBase`(`Ai/BehaviorTree/Services/BtServiceRunEqs.h` — UE `UBTService_RunEQS`). 노드 이름 `Run EQS query on a regular basis`.

| 필드 | 기본 | UE |
|---|---|---|
| `eqsRequest`(`EnvQueryParametrizedRequest`) | 13.3절 | `EQSRequest` |
| `updateBlackboardOnFail` | `AiEqsDefaults::ClearBlackboardEntryOnBtEqsFail`(참) | `bUpdateBBOnFail`(기본은 `bClearBBEntryOnBTEQSFail` 설정) |

- 생성자는 `blackboardKey`에 Object(`Actor`)·Vector filter를 넣는다(UE).
- `AiSettings::clearBlackboardEntryOnBtEqsFail`는 편집기가 새 노드를 만들 때 이 필드의 처음 값으로 넣는다(Strata 단계 — UE는 CDO 생성자가 설정을 읽는다). 실행은 필드 값만 본다.
- **탐색 시작 tick 금지**: 요청이 비동기라 노드가 relevant여야 결과를 받는다(UE `bCanTickOnSearchStartBeExposed = false`). `BtService`에 가상 `CanTickOnSearchStart() → bool`(기본 참)을 두고 이 노드는 거짓이다. template 만들기가 `callTickOnSearchStart`가 참인데 거짓인 노드를 만나면 Warning `{Node} can't tick on search start; ignoring it` 뒤 끈다.

실행 노드 `BtRuntimeRunEqsService`(Private): instance memory `{int32 requestId = EnvQueryInvalidId}`, `OnCeaseRelevant` 알림을 쓴다(UE `bNotifyBecomeRelevant = false`·`bNotifyCeaseRelevant = true`). tick 간격 memory는 기반 service의 special memory(`BtTickIntervalMemory`)에 따로 있다(UE `FBTEQSServiceMemory`는 `FBTAuxiliaryMemory`를 상속한다).
- **querier**(UE): owner component의 owner가 Controller면 그 Pawn, 아니면 owner다. 없으면(Pawn 없음) 질의하지 않는다.
- **`TickNode`**: querier가 있고 `requestId`가 무효면(앞 질의가 끝났으면) `Execute(world, querier, blackboard, 완료)`의 id를 둔다. 그 뒤 기반 `TickNode`(다음 간격)다.
- **완료**(UE `OnQueryFinished`): delegate는 `World*`, owner component handle, 실행 노드, 그 노드를 든 묶음의 `SharedPtr<const BehaviorTreeTemplateSet>`(질의를 시작한 instance의 `BtInstanceId::templates` — 실행 노드 포인터가 delegate보다 먼저 사라지지 않는다)을 담는다. UE는 결과 주인 Pawn의 Controller에서 component를 찾는다(Pawn을 다른 Controller가 가지면 엉뚱한 트리다 — 차이 5).
  - Aborted면 아무것도 하지 않는다(UE).
  - component가 죽었으면 할 일 없음이다(component와 함께 트리가 끝났다).
  - memory는 노드를 담은 instance들(같은 트리를 재귀로 돌리면 둘 이상) 가운데 `requestId`가 결과 id와 같은 것이다. UE는 template이 같은 첫 instance만 봐 둘째 instance의 id가 풀리지 않는다(차이 10). 없으면 Error `{Node} got a finished query #{Query} while it isn't waiting for it` 뒤 끝이다(UE `ensureMsgf`).
  - 성공이고 item이 하나 이상이면 결과 item 형식의 `StoreInBlackboard(world, blackboard, key, 0번 item raw)`다. 거짓이면 Warning `Failed to store query result! item:{Item} key:{KeyKind}`(UE)다. 실패면 `updateBlackboardOnFail`일 때 key를 지운다(`ClearValue`). blackboard가 없으면 Warning `{Node}: no blackboard to store query result`다(UE `check`).
  - 끝에 `requestId`를 무효로 한다.
- **`OnCeaseRelevant`**: `requestId`가 유효하면 World `EnvQueryManager::AbortQuery`(완료가 Aborted로 바로 불리고 무시된다) 뒤 무효로 한다. manager가 없으면 무효로만 한다. 그 뒤 기반.
- **`CleanupMemory`**: `requestId`가 아직 유효하면(relevant가 끝나지 않고 memory를 치움 — 계약 위반) Error `{Node} memory was cleaned up with a running query #{Query}; aborting it` 뒤 질의를 중단한다(UE 편집기 `ensure`).
- 정적 설명: `{기반}: {질의 이름 또는 None}` 줄과 `Result Blackboard key: {Key}` 줄(UE).

### 13.8 `BtTaskRunEqsQuery`(AI8c2)

에셋 `BtTaskRunEqsQuery : BtTaskBlackboardBase`(`Ai/BehaviorTree/Tasks/BtTaskRunEqsQuery.h` — UE `UBTTask_RunEQSQuery`). 노드 이름 `Run EQS Query`. 필드는 `eqsRequest`·`updateBlackboardOnFail`(13.7절과 같다). key filter는 넣지 않는다(UE `CollectKeyFilters`가 비어 있다 — 모든 key를 받고 저장 못 하는 형식은 실행 Warning).

UE 에셋에 남은 `bUseBBKey`(쓰지 않는 필드)와 item 형식 `AddBlackboardFilters`(UE가 부르지 않는다)는 들이지 않는다(11.4절 개요에서 뺀다).

실행 노드 `BtRuntimeRunEqsQuery`(Private): instance memory `{int32 requestId = EnvQueryInvalidId}`.
- **`ExecuteTask`**: querier(13.7절)가 있으면 `Execute`다. id가 유효하면 `WaitForMessage(owner, QueryFinished, EqsQueryRequestId(id))` 뒤 InProgress다. 대기 등록이 실패하면(할당) Error 뒤 질의를 중단하고 Failed다. querier가 없거나 id가 무효면 Failed다(UE).
- **`AbortTask`**: `requestId`의 질의를 `AbortQuery` 뒤 Aborted다(UE — 완료는 Aborted로 무시된다).
- **완료**: 13.7절과 같이 저장·지우기를 한 뒤 component에 `AiMessage(QueryFinished, component handle, EqsQueryRequestId(결과 id), 성공)`을 보낸다(UE `FAIMessage::Send(BrainComp, …)` — 성공은 저장까지 된 것). 받은 task가 `OnMessage` 기본으로 끝난다(4.10절). memory 확인은 하지 않는다(UE — 메시지 id가 거른다).
- **`DescribeRuntimeValues`**: Detailed면 `request: {id}`(UE).
- 정적 설명: 13.7절과 같다.

### 13.9 `AiTaskRunEqs`(AI8c2)

`AiTaskRunEqs : AiTask`(`Ai/Tasks/AiTaskRunEqs.h` — UE `UAITask_RunEQS`). pausable이 아니다(UE).

- **`RunEqs(World&, ObjectHandle controller, SharedPtr<const EnvQueryTemplate> query) → Result<SharedPtr<AiTaskRunEqs>>`**(UE `RunEQS`): 우선순위 High로 만든다. 실행은 부른 쪽이 `ReadyForActivation`한다. 오류: query null·controller가 `AiController`가 아님 InvalidArgument(UE는 null 반환), 만들기·초기화 오류.
- `SetQueryTemplate(SharedPtr<const EnvQueryTemplate>)`, `SetNotificationDelegate(EnvQueryFinishedDelegate)`(UE), `QueryResult() → const SharedPtr<EnvQueryResult>&`(UE `QueryResult` 필드 — 끝나기 전 null).
- **`Activate`**: template·controller의 Pawn이 있으면 기반 뒤 run mode SingleResult로 질의를 시작한다(querier는 Pawn, blackboard는 controller의 것 — 없어도 된다). 없거나 질의 id가 무효면 Warning `AiTaskRunEqs can't run: {Reason}` 뒤 `EndTask`다. UE는 blackboard까지 요구하고 조건이 맞지 않으면 아무것도 하지 않아 task가 끝나지 않는다(차이 6).
- **완료**(UE `OnEQSRequestFinished`): delegate는 task의 약한 참조를 담는다. task가 끝나지 않았으면 결과를 두고 알림 delegate를 부른 뒤 `EndTask`다.
- **`OnDestroy`**: 질의가 끝나지 않았으면 중단한다(UE는 질의를 끝까지 돌린다 — 차이 7). `AbortQuery`는 완료를 동기로 부르므로 순서가 정해져 있다 — 질의 id와 World를 지역 사본으로 두고 멤버 id를 무효로 한 뒤 기반 `OnDestroy`(task가 Finished가 된다)를 부르고, 그 뒤 지역 사본으로 `AbortQuery`다(기반 뒤에는 `this`를 쓰지 않는다 — 마지막 강한 참조가 놓였을 수 있다). 완료는 약한 참조가 죽었거나 끝난 task를 보고 무시한다(알림 0번).

### 13.10 주의

- 질의를 delegate 없이 지우면(`RemoveAllQueriesByQuerier(querier, false)`·`SilentlyRemoveAllQueriesByQuerier`) 기다리던 service의 `requestId`는 유효로 남아 다시 질의하지 않고 task는 끝나지 않는다. 엔진은 이 둘을 behavior tree querier에 부르지 않는다(UE도 부르는 곳이 없다). 게임이 부르면 그 트리를 다시 시작해야 한다.
- manager 정리(`Deinitialize`)는 남은 질의를 Failed로 delegate를 부른다(11.9절) — component가 살아 있으면 service·task는 실패로 처리하고(task는 메시지로 Failed), 죽었으면 할 일 없음이다.

### 13.11 결정

| 번호 | 결정 | 이유 |
|---|---|---|
| AID79 | behavior tree 노드의 질의 template은 묶음을 만들 때 함께 만들어 실행 노드가 쥔다(묶음 안 질의마다 하나). World `EnvQueryManager` 캐시를 쓰지 않는다 | 묶음은 World 밖에서 만들고 여러 World가 함께 쓴다(33장 공유 값). 실행 중 에셋 접근이 없다 |
| AID80 | 질의 완료 delegate는 owner component handle과 실행 노드를 담는다(AI task는 약한 참조) | Rocks 실행 노드는 공유 불변이라 `this` delegate로 component를 알 수 없다. 주인 Pawn에서 거꾸로 찾는 UE 방식은 Controller가 바뀌면 틀린다 |
| AID81 | 질의 id를 AI 요청 id로 바꿀 때 1을 더한다 | 질의 id 0이 와일드카드 요청 id와 겹친다(13.6절) |

### 13.12 UE와 다른 점

| 번호 | UE | Rocks | 이유 |
|---|---|---|---|
| 1 | blackboard 매개변수는 매개변수 형식의 key로만 읽음(Int key의 Float 매개변수는 0) | key 종류대로 읽어 바꿈 | filter가 받는 key를 0으로 읽는 결함(AID78) |
| 2 | 수집한 Int 기본값을 float bit로 읽음 | float 값 그대로 | 결함(AID78) |
| 3 | 수집할 때 형식이 바뀐 매개변수를 옛 형식으로 둠 | 형식·값·key를 새로 | 실행이 잘못 읽는다 |
| 4 | 질의 id를 그대로 요청 id로(0은 와일드카드) | id + 1 | AID81 |
| 5 | 완료를 주인 Pawn의 Controller에서 찾음 | component handle을 담음 | AID80 |
| 6 | AI task 조건이 맞지 않으면 끝나지 않음, blackboard 필수 | Warning 뒤 `EndTask`, blackboard 없어도 됨 | 결함(AID78). 매개변수 없는 요청은 blackboard를 읽지 않는다 |
| 7 | 파괴된 AI task의 질의를 끝까지 돌림 | 중단 | 쓸 곳 없는 일을 하지 않는다 |
| 8 | 매개변수 설정 오류는 `check`·`ensure`, 질의 없음은 실행 때 조용히 실패 | 만들 때·실행 때 Warning 뒤 값 | 원인을 남긴다 |
| 9 | blackboard key의 질의 에셋(`bUseBBKeyForQueryTemplate`) | 들이지 않음 | 13.1절 |
| 10 | service 완료는 template이 같은 첫 instance의 memory를 봄 | 노드를 담은 instance 가운데 id가 같은 memory | 재귀 하위 트리에서 둘째 instance가 멈춘다(AID78) |

### 13.13 시험

`Ai/Tests/EqsRequestTests.cpp`(AI8c1)·`Ai/Tests/EqsBehaviorTreeTests.cpp`(AI8c2). 질의는 AI8a 시험 질의(내비 없는 생성기)로 돌리고 manager `Tick`을 직접 부른다(시간 조각 끔 — 결정적).

- AI8c1:
  - `ConfigureBlackboardKey` 형식마다 filter.
  - 준비·실행: 정적 값, Float·Int·Bool key 읽기, Int key의 Float 매개변수·Float key의 Int 매개변수 변환, key 허용 거짓인데 key 있음 Warning, 형식 밖 key Warning, blackboard null Warning, 질의 없음 Warning 뒤 무효 id.
  - 묶음 template: 같은 질의를 쓰는 노드 둘이 template 하나, 고장 난 질의 에셋은 트리 만들기 실패(원인 로그).
  - `CollectEnvQueryParams`: 생성기 QueryParams·시험 Random binding·Composite 자식·같은 이름은 처음 것(형식 포함)·Int 기본값·Bool ±1·편집한 값 보존·형식 바뀜·필요 없는 이름 빼기·순서, null 질의는 비움, 생성기 null option의 시험은 건너뜀, 시험 기반 클래스 필드.
  - 저장·다시 읽기 뒤 filter가 빈 매개변수도 준비가 형식대로 filter를 넣어 key를 푼다.
  - manager 질의 id가 최댓값 뒤 0으로 돈다.
  - `EqsQueryRequestId`: 0 → 1, 최댓값 → 2³¹, 무효 → Invalid.
  - item 형식 `StoreInBlackboard`: Point → Vector key, Actor → Object key·Vector key, 맞지 않는 key 거짓.
- AI8c2:
  - service: 주기 질의가 Actor·Vector를 key에 저장, 끝나기 전 새 질의 없음, 실패 때 `updateBlackboardOnFail` 참이면 지움·거짓이면 둠, 저장 실패 Warning, relevant가 끝나면 질의 중단(key 그대로 — Aborted 완료는 무시되고 id는 `OnCeaseRelevant`가 푼다), 탐색 시작 tick Warning 뒤 끔, querier는 Pawn, 질의 중 querier Pawn 파괴(OwnerLost — 실패로 id를 풀고 다음 tick에 다시 질의), StopTree(Forced)에서 service·task 질의 중단과 `CleanupMemory` Error 0번, manager 정리 때 기다리던 질의(component 살아 있음·죽음), 같은 트리를 재귀로 돌린 두 instance가 각자 결과를 받음.
  - task: 성공 저장 뒤 Succeeded, 실패 Failed(key 지움), 질의 없음 Failed, 중단 Aborted와 질의 중단, 병렬 가지 두 질의 task가 각자 끝을 받음(첫 질의 id 0), 다른 Controller가 Pawn을 가져도 시작한 트리에 결과, 완료 메시지가 대기열에 있는 동안 중단, 저장한 key를 관찰하는 decorator의 다시 실행 요청과 메시지 처리 순서.
  - AI task: 결과·알림 뒤 끝남, Pawn 없음 Warning 뒤 끝남, blackboard 없이 실행, 파괴하면 질의 중단(알림 0번·Error 0번), `RunEqs` InvalidArgument(query null, AiController 아님).

### 13.14 AI8c 구현 반영(개정 56)

- **커밋**: AI8c1·AI8c2를 한 커밋으로 넣었다 — 준비 요청(`PrepareEnvQueryRequest`)은 노드 template 만들기(`BtBuildContext`) 안에서만 돌아 노드 실행으로 시험한다.
- **파일**: Public `Ai/Eqs/AiDynamicParam.h`·`EnvQueryParametrizedRequest.h`·`EnvQueryPreparedRequest.h`·`EnvQueryParamCollect.h`, `Ai/BehaviorTree/Services/BtServiceRunEqs.h`·`Tasks/BtTaskRunEqsQuery.h`, `Ai/Tasks/AiTaskRunEqs.h`. Private `Eqs/EnvQueryPreparedRequest.cpp`(`ConfigureBlackboardKey`·준비·실행), `Eqs/EnvQueryParamCollect.cpp`, `BehaviorTree/BtEqsNodes.cpp`(두 노드 — 실행 노드 `Services/BtRuntimeRunEqsService.h`·`Tasks/BtRuntimeRunEqsQuery.h`, memory `BtEqsQueryMemory.h`), `Tasks/AiTaskRunEqs.cpp`. `EqsQueryRequestId`·`NextEnvQueryId`는 `EnvQueryTypes.h`의 constexpr 함수다.
- **묶음 질의 template**: `BtBuildContext`가 만들기의 캐시 배열(`BuiltQuery` — 만들기 소유)을 참조로 받는다. 실패 로그의 질의 이름은 에셋 Registry `GetName`이다.
- **수집**: 필드 순회는 노드 타입 lease의 펼친 필드 표(기반 필드 포함)다. 값은 문자열 경로(`필드.binding`·`필드.binding.paramName`·`필드.defaultValue`·`필드[i]`)를 `ParsePropertyPath`로 풀어 `PathReadInstancedType`·`PathRead`·`PathCount`로 읽는다. `TypeRegistry::IsA`는 클래스만 받아 QueryParams 파생 판정은 struct 스키마 `baseType` 사슬을 따른다. 노드 안 노드 깊이 상한 32(넘으면 Error 뒤 CapacityExceeded).
- **노드 delegate**: `World*`·component handle·실행 노드·그 instance의 묶음 `SharedPtr`를 담는다(48 byte 안 — 할당 없음). task는 결과를 저장한 뒤 component를 놓고 나서 메시지를 보낸다.
- **AI task**: AiController의 GameplayTasksComponent는 Pawn에 붙는다(7장) — Pawn이 없으면 task는 활성화 전에 끝나 Activate의 Warning 갈래(`AiTaskRunEqs can't run: {Reason}`)는 질의가 없거나 질의가 시작되지 않은 경우에 온다.
- **시험**(`Ai/Tests/EqsBehaviorTreeTests.cpp` 10개): 요청 id·다음 id, 매개변수 filter, task 저장·실패 지우기·질의 없음, Int key → Float 매개변수, key 허용·형식 Warning, service 저장·탐색 시작 tick Warning, 수집(형식 바뀜·필요 없는 이름·Random·생성기 없는 option·편집 값 보존·null 질의), AI task(결과·알림, 파괴 중단 알림 0번·Error 0번, InvalidArgument, Pawn 없음).
- **남은 시험**(13.13절 중 — 13.15절에서 일부 더했다): 병렬 가지 두 질의 task(id 0), 재귀 하위 트리 service, StopTree(Forced)·`CleanupMemory`, manager 정리, querier Pawn 파괴(OwnerLost), 완료 메시지 대기 중 중단, decorator 다시 실행 순서, Actor item → Object key, service relevant 끝 중단, 다른 Controller가 Pawn을 가진 경우, 저장·다시 읽기 뒤 filter.

### 13.15 AI8c 리뷰 반영(개정 57)

- **service 완료 순서**: id가 같은 memory를 찾은 뒤 `requestId`를 먼저 비우고 저장한다. 저장은 blackboard 관찰자를 동기로 부르고 그 안에서 트리가 멈추면 memory가 정리·재초기화되므로 저장 뒤에는 memory를 건드리지 않는다(UE와 같은 순서였다 — 정리의 가짜 `memory was cleaned up with a running query` Error와 해제된 memory 쓰기를 없앤다).
- **바깥 중단**: Aborted 완료도 id가 같은 memory를 찾아 비운다(자기 중단은 이미 비웠다). `RemoveAllQueriesByQuerier(…, true)`처럼 바깥에서 중단된 질의가 service를 영구히 멈추지 않는다.
- **수집 원자성**: 할당이 드는 준비(형식이 바뀐 이름의 새 항목, 더할 항목, 용량 확보)를 먼저 끝내고 할당 없이 적용한다 — 오류면 `params`는 그대로다(13.5절).
- **실행 중 할당**: 요청 매개변수는 `EnvQueryManager::GetAllocator()`(World 수명 — 새 공개 함수)에 만든다. 묶음 할당기는 여러 World가 함께 쓴다. manager가 없으면 Warning `Missing EQS manager!` 뒤 무효 id다.
- **묶음 못 찾음**: memory를 담은 instance를 찾지 못하면(계약 위반) Error `Behavior tree ({Asset}) node ({Node}) can't find the instance of its memory; the query is not started` 뒤 질의하지 않는다(task는 Failed).
- **저장 중 component 끝남**: task는 저장 뒤 component가 살아 있을 때만 메시지를 보낸다.
- **주의**: 수집은 이름 경로로 읽으므로 파생 클래스가 기반과 같은 이름의 필드를 가리면 경로가 파생 필드를 가리킨다(리플렉션 실효 이름은 사슬 안에서 유일해야 해 생기지 않는다).
- **시험 더함**: 저장 key를 관찰하는 decorator가 질의 끝에서 낮은 우선순위를 중단하고 실행(중첩 빌림), 질의 중 StopTree(Forced) — 질의 Aborted·정리 Error 0번, querier Pawn 파괴(OwnerLost) — key 지움·task Failed, 수집 Composite 자식·Int 기본값·Bool −1, AI task 중단 전 질의 실행 확인·질의 없음 Warning.
- **남은 시험**: 병렬 가지 두 질의 task(id 0), 재귀 하위 트리 service, service relevant 끝 → 다시 relevant, manager 정리, 완료 메시지 대기 중 중단, Actor item → Object key, 다른 Controller가 Pawn을 가진 경우.

### 13.16 AI8c 남은 시험 보강(개정 58)

- **시험 더함**(`Ai/Tests/EqsBehaviorTreeTests.cpp`): SimpleParallel(배경 기다림)의 main·배경 가지가 각자 질의 task를 돌려 각자 key에 결과(첫 질의 id 0 — 요청 id 1), Actor item 결과를 Object key에 그 Actor로 저장(ActorsOfClass 생성기), 질의 중 AI 컨트롤러 파괴 — 질의 중단·완료가 죽은 component에 닿지 않음(정리·대기 아님 Error 0번).
- 시험에서 본 것: 두 단계 질의를 만드는 시험 값(`SlowValue` 1.0)은 Filter 기본 범위(`Range` 0–0)를 벗어나 질의가 끝나면 실패한다 — 그 값을 쓰는 시험은 모두 끝나기 전에 중단하는 장면이라 성공 저장을 보지 않는다. 또 main task가 배경 가지를 시작하는 미룬 탐색보다 먼저 끝나면 배경 가지는 돌지 않는다(main 활성 표시가 내려가 부모로 돌아간다 — UE `NotifyChildExecution`과 같다). 병렬 시험은 시간 조각에서 main 질의를 두 단계(생성·통과하는 `Minimum` Filter)로, 배경 질의를 한 단계로 두고 배경을 기다리는 finishMode를 쓴다.
- **리뷰 반영(개정 59)**:
  - 병렬 시험은 main task가 배경 질의의 끝 메시지를 받는지 가린다 — main 질의는 네 단계(생성·점수 시험 둘·통과 못 하는 Filter)라 결과 없이 끝나고 배경 질의는 한 단계다. 배경 가지가 질의를 낸 뒤 시계를 멈추면 manager가 두 질의를 번갈아(breadth) 돌려 배경 질의가 먼저 성공한다. 요청 id가 질의 id 0 그대로면 main이 그 성공을 받아 After가 돌고, 제대로면 main이 실패해 Fallback이 돈다. 요청 id를 질의 id 그대로 쓰게 바꾸면 이 시험이 실패함을 확인했다. 시계를 멈출 때 main에 단계가 둘 이상 남았는지(지금 시험 번호 ≤ 1)도 확인한다 — 하나만 남으면 main이 먼저 끝나 시험이 가려내지 못한다.
  - 컨트롤러 파괴 시험은 `DestroyActor` 뒤 `Settle` 직후(manager Tick 전 — 질의가 스스로 끝날 수 없음) 질의가 중단됐는지 보고, 다음 Tick에 목록에서 빠지는지 본다. 정리·대기 아님 Error 확인은 service 경로 문구라 task 시험에서 뺐다.
  - Actor item 시험은 찾는 클래스(AiController)의 Actor가 AI 컨트롤러 하나뿐이고 질의 주인(Pawn)과 더 가까운 다른 Actor가 있는 장면에서 key 값이 그 컨트롤러인지 본다.
- **시험 더함(개정 60)**:
  - 질의 중 다른 AI 컨트롤러가 Pawn을 가져가도(처음 컨트롤러는 `stopAiLogicOnUnpossess` 거짓) 결과는 질의를 시작한 트리의 blackboard에 저장되고 그 트리의 After가 돈다(차이 5).
  - 질의 0번이 도는 중에 트리를 다시 시작(`ForceReevaluateRootNode`)해 task가 중단·다시 실행되고 질의 1번이 도는 동안, 옛 요청 id(질의 0번)의 성공 메시지를 brain에 넣어도 다시 시작한 task는 끝나지 않는다(다음 Tick에 After 0번) — 중단된 task의 관찰자가 남거나 요청 id를 거르지 못하면 실패한다. 질의 1번이 끝나야 After가 돈다. 대기열의 진짜 끝 메시지로는 이 장면을 만들 수 없다: BT Tick은 메시지를 실행 요청보다 먼저 처리해(UE와 같다) 다시 시작 요청 전에 옛 task가 그 메시지를 정상으로 받는다.
- **시험 더함(개정 61)**: service가 붙은 가지(Flag decorator, `Both`)의 relevant가 질의 0번 중에 끝나면 질의가 중단되고 key는 그대로다. Flag를 다시 켜 relevant가 되면 새 질의가 key에 쓴다(정리·대기 아님 Error 0번).
- **시험 더함(개정 62)**: 같은 트리를 제 하위 트리로 돌려(test decorator로 instance 둘에서 멈춤) 두 instance의 service가 여러 번 질의한다 — 둘째 instance의 질의 끝도 id가 같은 memory를 찾아 대기 아님 Error가 없다(차이 10). 끝 처리가 첫 instance만 보게 바꾸면 이 시험이 실패함을 확인했다.
- **개정 63**:
  - 재귀 시험은 끝나지 않은 질의 둘이 함께 있는 frame을 확인한다(두 instance의 service가 각자 질의 — 둘째 instance의 service가 relevant가 되지 않는 회귀도 잡는다). service는 frame마다 tick하고(간격 한 frame, 흔들림 0) 질의는 세 단계(생성·점수 시험·통과하는 Filter)다 — 두 단계면 새 질의가 나는 frame에 앞 질의가 끝나 frame 사이에는 늘 하나만 보인다(추적으로 두 service가 번갈아 질의하는 것을 확인했다).
  - 질의 중 World를 끝내도(엔진 Shutdown) Error·실행 없이 끝난다 — 끝내기 연기 시험이다. 정리 순서는 `World::Shutdown`(World.cpp)이 정한다: Actor 정리(`EndPlay`·`DestroyAllActors` — BT가 멈춰 task·service 질의를 중단)가 Subsystem `Deinitialize`보다 먼저라 manager 정리 때 component가 살아 있는 대기 질의는 World 끝에서 생기지 않는다. 이 시험은 그 순서를 가려내지 못한다(거꾸로여도 task 완료는 key를 지우고 메시지를 넣을 뿐 Error 경로가 없다) — 순서를 관찰할 접점(정리 때 Failed로 끝낸 질의 수 등)은 시험 하나를 위해 공개 API를 늘리는 일이라 두지 않는다. 13.7절의 "살아 있으면 실패로 처리" 갈래는 World 밖에서 manager만 먼저 정리하는 경우의 방어다.
- AI8c 남은 시험은 끝났다.

# AI 런타임 — 11. EQS(환경 질의)

[목차](README.ko.md)

## 11. EQS(환경 질의)

AI8(1.5절)이다. UE 5.8 원본은 아래와 같다(`AI/` = `Engine/Source/Runtime/AIModule/`).

- 핵심: `AI/Classes/EnvironmentQuery/EnvQueryTypes.h`(1401줄)·`Private/EnvironmentQuery/EnvQueryTypes.cpp`, `EnvQueryInstance.cpp`(997줄), `EnvQueryManager.h`·`.cpp`(1348줄), `EnvQuery.h`·`.cpp`, `EnvQueryOption.h`, `EnvQueryNode.h`·`.cpp`, `EnvQueryGenerator.h`·`.cpp`, `EnvQueryTest.h`·`.cpp`, `EnvQueryContext.h`·`.cpp`
- item 형식: `Items/EnvQueryItemType*.h`·`.cpp`(Point·Direction·Actor·VectorBase·ActorBase)
- context: `Contexts/EnvQueryContext_Querier`·`_Item`·`_NavigationData`·`_BlueprintBase`
- data provider: `AI/Classes/DataProviders/AIDataProvider*.h`·`Private/DataProviders/*.cpp`
- 생성기: `Generators/EnvQueryGenerator_*`(ProjectedPoints·CurrentLocation·Composite·SimpleGrid·OnCircle·Donut·Cone·ActorsOfClass·PathingGrid·PerceivedActors·BlueprintBase)
- 시험: `Tests/EnvQueryTest_*`(Distance·Dot·Random·GameplayTags·Project·Trace·Overlap·Pathfinding·PathfindingBatch·Volume)
- 실행 연결: `BehaviorTree/Services/BTService_RunEQS`, `BehaviorTree/Tasks/BTTask_RunEQSQuery`, `Tasks/AITask_RunEQS`
- 설정: `Config/BaseGame.ini` `[/Script/AIModule.EnvQueryManager]`(`MaxAllowedTestingTime=0.01`·`bTestQueriesUsingBreadth=true`·`QueryCountWarningThreshold=0`·`QueryCountWarningInterval=30.0`), `AISystem.h`(`bAllowControllersAsEQSQuerier`·`bClearBBEntryOnBTEQSFail`)

### 11.1 나눔

| 단계 | 내용 | 기반 |
|---|---|---|
| AI8a | 핵심 — 형식(11.2절), data provider(11.3절), item 형식(11.4절), context(11.5절), 에셋·노드(11.6절), template(11.7절), 질의 실행(11.8절), `EnvQueryManager`(11.9절), 내비·물리 없는 생성기 7(11.10절)과 시험 2(11.11절), IsAtLocation 매개변수 반경(11.12절) | AI1·AI4 |
| AI8b | 내비·물리 — trace 자료·투영·raycast 도우미, `ProjectedPoints` 투영, `PathingGrid`·`PerceivedActors` 생성기, Project·Trace·Overlap·Pathfinding·PathfindingBatch·Volume 시험, NavigationData context(상세 12장 — AI8b1 내비·AI8b2 물리) | AI8a, NV, CR16 |
| AI8c | 실행 연결 — 매개변수 요청(`EnvQueryParametrizedRequest`), `BtServiceRunEqs`·`BtTaskRunEqsQuery`·`AiTaskRunEqs`(11.14절 — 상세는 착수 전에) | AI8a, AI3b |

- **들이지 않는 것**:
  - 비동기 노드(`bCanRunAsync`·`IsCurrentlyRunningAsync` — Mass 생성기만 쓴다, AID70)
  - Composite의 `bAllowDifferentItemTypes`·`ForcedItemType`(UE도 "use at own risk" 메모리 배치 우회 — 형식이 다른 자식은 만들기 오류, AID65)
  - `EnvQueryTest_Random`(UE 5.8 `DeprecatedNode` — run mode의 무작위 고르기가 대신한다)
  - 이름으로 template 찾기(`FindQueryTemplate` — 콘솔 `RunEQS`용, AI9), `UEnvQueryInstanceBlueprintWrapper`·`RunEQSQuery`(스크립트 노출 — EI5), 디버그 자료(`USE_EQS_DEBUGGER`의 `DebugData`·`FEQSDebugger` — AI9, [15.7절](15-GameplayDebugger.ko.md)의 `EnvQueryRecord`), 통계 저장·`GetBoundingBox`·`EQSRenderingComponent`·`EQSTestingPawn`(AI9), 시각 로그
  - 노드 판(`VerNum`·`UpdateNodeVersion`)과 옛 에셋 고침(`ReferenceValueFix`·`TestOrder` 다시 채우기·`EEnvQueryParam` 이름 바꿈 — 하위호환)
  - blackboard key에 담긴 질의 template(`bUseBBKeyForQueryTemplate` — Object key 값은 World handle이라 에셋을 담지 못한다, AID4)
- **기다리는 것**: `EnvQueryTest_GameplayTags`는 태그 질의(TagDictionary TD3 `TagQuery`)를 기다린다. 스크립트 노드(`EnvQueryGenerator_BlueprintBase`·`EnvQueryContext_BlueprintBase`)는 AI7d에서 들였다(14.15절).

### 11.2 형식(AI8a)

파일은 `Ai/Eqs/`(공개)·`Private/Eqs/`다. 리플렉션 enum은 `ROCKS_ENUM`, 값과 기본값은 UE와 같다.

| Rocks | UE | 값 |
|---|---|---|
| `EnvTestPurpose` | `EEnvTestPurpose` | Filter·Score·FilterAndScore |
| `EnvTestFilterType` | `EEnvTestFilterType` | Minimum·Maximum·Range·Match |
| `EnvTestScoreEquation` | `EEnvTestScoreEquation` | Linear·Square·InverseLinear·SquareRoot·Constant |
| `EnvTestCost` | `EEnvTestCost` | Low·Medium·High |
| `EnvTestFilterOperator` | `EEnvTestFilterOperator` | AllPass·AnyPass |
| `EnvTestScoreOperator` | `EEnvTestScoreOperator` | AverageScore·MinScore·MaxScore·Multiply |
| `EnvItemStatus` | `EEnvItemStatus` | Passed·Failed(리플렉션 안 함) |
| `EnvQueryStatus` | `EEnvQueryStatus` | Processing·Success·Failed·Aborted·OwnerLost·MissingParam |
| `EnvQueryRunMode` | `EEnvQueryRunMode` | SingleResult·RandomBest5Pct·RandomBest25Pct·AllMatching |
| `EnvQueryResultNormalization` | `EEnvQueryResultNormalizationOption` | Default·Normalized·Unaltered |
| `AiParamType` | `EAIParamType` | Float·Int·Bool |
| `EnvDirectionMode` | `EEnvDirection` | TwoPoints·Rotation |
| `EnvQueryTestClamping` | `EEnvQueryTestClamping` | None·SpecifiedValue·FilterThreshold |
| `EnvQueryNormalizationType` | `EEQSNormalizationType` | Absolute·RelativeToScores |
| `EnvQueryPointSpacingMethod` | `EEnvQueryPointSpacingMethod` | BySpaceBetween·ByNumberOfPoints |

- **`EnvNamedValue`**(리플렉션 struct): `Name paramName`·`AiParamType paramType = Float`·`float value = 0`.
- **`EnvDirection`**(리플렉션 struct): context 형식 id 셋 `Guid lineFrom`·`lineTo`·`rotation`(11.5절)과 `EnvDirectionMode mode = TwoPoints`.
- **`EnvQueryItem`**: `float score = 0`, `int32 dataOffset = -1`, `bool discarded = false`. `IsValid() = dataOffset >= 0 && !discarded`. 순서(UE `operator<`): 유효한 것이 크고, 점수가 다르면 점수, 같으면 `dataOffset`. 정렬은 큰 것부터다(UE `TGreater` — 점수가 같으면 `dataOffset`이 큰 것, 곧 나중에 만든 item이 앞).
- **`EnvQueryResult`**: `Array<EnvQueryItem> items`, `const EnvQueryItemType* itemType`, `Array<uint8> rawData`, `int32 optionIndex`, `int32 queryId`, `ObjectHandle owner`(질의 주인 — 꼭 querier가 아니다), 상태(`Status()`·`IsFinished`·`IsAborted`·`IsSuccessful`). item 읽기 `ItemScore(i)`(범위 밖 0), `ItemAsActor(world, i)`·`ItemAsLocation(world, i)`, `AllAsActors`·`AllAsLocations`(null Actor도 자리를 지킨다 — UE), `ItemRawMemory(i)`(범위 밖은 계약 위반 Fatal).
- **질의 id**: `int32`, 무효는 `EnvQueryInvalidId = -1`(UE `INDEX_NONE`). manager가 0부터 준다.
- **완료 delegate**: `EnvQueryFinishedDelegate = Delegate<void(const SharedPtr<EnvQueryResult>&)>`(UE `FQueryFinishedSignature`).
- 상수 `EnvQuerySkippedItemValue = -FLT_MAX`(UE `UEnvQueryTypes::SkippedItemValue`)와 `EnvQueryUnlimitedStepTime = -1`(UE `UnlimitedStepTime` — 0 이하면 시간 제한 없음).

### 11.3 data provider(AI8a)

UE `FAIDataProvider*Value`(기본값 + `Instanced` provider 객체 + 속성 이름)과 `UAIDataProvider`(`BindData(Owner, RequestId)`가 속성을 채운다).

- **값 struct**(리플렉션): `AiDataProviderIntValue { int32 defaultValue = 0; }`·`AiDataProviderFloatValue { float defaultValue = 0; }`·`AiDataProviderBoolValue { bool defaultValue = false; }`, 셋 다 `InstancedStruct<AiDataProvider> binding`(비면 정적 값 — UE `IsDynamic`). UE `DataField`(provider 속성 이름)는 두지 않는다 — provider가 float·int·bool 셋을 낸다(AID67).
- **provider 설정 struct**(리플렉션, `InstancedStruct` 기반): `AiDataProvider`(빈 기반), `AiDataProviderQueryParams { Name paramName; }`(UE Query Params), `AiDataProviderRandom : AiDataProviderQueryParams { float min = 0; float max = 1; bool integer = false; }`(UE Random number — UE도 QueryParams 파생).
- **binder 표**: 프로세스 전역 표다(AID67 — 모듈 등록 때 한 번 넣고 World 종류마다 다시 넣지 않는다). `RegisterAiDataProvider(TypeId 설정 형식, AiDataProviderBindFunction)`·`UnregisterAiDataProvider(TypeId)`. 함수는 `Result<AiDataProviderValues>(AiSystem&, const AiDataProviderBindContext&, const void* 설정)`이고 `AiDataProviderValues { float floatValue; int32 intValue; bool boolValue; }`, 문맥은 `World*`·주인 handle·질의 id(질의 밖이면 `EnvQueryInvalidId`). 내장 둘은 Ai 모듈 형식 등록(`RegisterAiTypes`)이 넣는다. 같은 형식 두 번은 `AlreadyExists`, 0 id는 `InvalidArgument`. 표는 잠금으로 지킨다.
  - QueryParams: World의 `EnvQueryManager::FindNamedParam(queryId, paramName)`(11.9절). manager가 없으면 0·0·거짓(UE). 질의 id가 유효하고 그 질의가 있는데 이름이 없으면 그 질의에서 이름마다 한 번 Warning `Query [{Query}] has no parameter {Param}; using zero` 뒤 0(UE는 조용히 0). 매개변수 값은 형식 있는 값이고 읽기 변환은 AID68이다(int → float 그대로, float → int 0쪽 버림, bool → float ±1·int 1/0, float → bool 0보다 큼, int → bool 0이 아님).
  - Random: `AiSystem` 난수(`RandomStream` — `SetRandomSeed`, EQS RandomBest 고르기와 같은 stream — UE `UAISystem::GetRandomStream`) `NextFloat01() * (max - min) + min`, int는 반올림(UE `RoundToInt`), bool은 int ≠ 0, `integer`면 float도 int 값.
- **값 읽기**: `Value(const AiDataProviderBindContext&) → T`. binding이 비면 `defaultValue`다. 있으면 전역 표의 binder를 부른다. World·`AiSystem`이 없거나 형식이 등록되지 않았거나 binder가 실패하면 Error 로그(형식 이름·원인) 뒤 `defaultValue`다(UE는 provider가 늘 있다 — Rocks는 원인을 남긴다).
- 설명 문자열(UE `ToString`): 정적이면 값, QueryParams는 `QueryParam.{paramName}`, Random은 `Random number`.
- **수집**(UE `UEnvQuery::CollectQueryParams`): `EnvQuery::CollectQueryParams(Array<EnvNamedValue>&)`가 option마다 생성기·시험(Composite 자식 포함)의 리플렉션 필드를 돌아 QueryParams binding을 가진 값 struct의 `{paramName, 형식, 기본값}`을 모은다(같은 이름은 처음 것). AI8c 매개변수 요청이 쓴다.

### 11.4 item 형식(AI8a)

UE item 형식은 `UClass` 계층이고 CDO가 값 크기와 읽기 함수를 가진다. Rocks item 형식은 리플렉션하지 않은 C++ 서술자 단일 객체다(AID65).

- `EnvQueryItemType`(abstract): `Parent()`(계층 — `IsChildOf(const EnvQueryItemType&)`), `ValueSize()`(uint16), `Name()`(설명·로그), `Description(world, raw) → String`(기본 `item`), `StoreInBlackboard(World&, BlackboardComponent&, BlackboardKey, raw) → bool`(기본 거짓). UE `AddBlackboardFilters`는 UE도 부르지 않아 들이지 않는다(13.8절).
- `EnvQueryItemTypeVectorBase`(abstract): `ItemLocation(world, raw) → Vec3d`(기본 0), `ItemRotation(world, raw) → Rotator<double>`(기본 0). blackboard: Vector key면 위치를 쓴다. 설명 `(X=%.0f,Y=%.0f,Z=%.0f)`.
- `EnvQueryItemTypeActorBase : VectorBase`(abstract): `ItemActor(world, raw) → ObjectHandle`. blackboard: 부모가 못 쓰면 Object key에 Actor를 쓴다. 설명은 Actor 이름(null은 `None`).
- 구체 셋(`Get()` 정적 단일 객체):
  - `EnvQueryItemTypePoint`: 값 `NavLocation`(World `Navigation/NavLocation.h` — 위치 + node ref), 위치 = 값 위치.
  - `EnvQueryItemTypeDirection`: 값 `Vec3d`, 회전 = 방향의 `Rotation()`, 설명 `(P=%.0f,Y=%.0f,R=%.0f)`.
  - `EnvQueryItemTypeActor`: 값 `ObjectHandle`(UE `FWeakObjectPtr` — 세대 handle이라 약한 참조와 같다), 위치·회전은 Actor transform, 풀리지 않으면 `AiInvalidLocation`·`AiInvalidRotation`.
- 값 쓰기는 instance의 `AddItemData<T>(value)`·`AddItemData<T>(Span)`(11.8절)와 context 도우미 `SetContextHelper`(Point·Direction·Actor — 하나·여럿)다. 값은 trivially copyable이고 `ValueSize` 칸에 그대로 복사한다(UE와 같다).

### 11.5 context(AI8a)

UE context는 클래스(`TSubclassOf<UEnvQueryContext>`)이고 manager가 클래스마다 지역 객체를 하나 만든다(`PrepareLocalContext`). instance는 클래스마다 결과를 한 번 계산해 쌓는다(`ContextCache`). Item context는 계산하지 않는 표지다.

- **가리키기**: 노드 필드는 context 형식 id(`Guid` — 리플렉션 struct `EnvQueryContext`(빈 표지 기반)를 이은 표지 struct의 TypeId)다(AID66, UE `TSubclassOf<UEnvQueryContext>`). 기본값은 생성자가 `TypeIdOf<EnvQueryContextQuerier>()`처럼 넣는다. 0 id는 UE null 클래스와 같다(준비 실패). 내장 표지: `EnvQueryContextQuerier`, `EnvQueryContextItem`. 편집기는 `EnvQueryContext` 파생 struct 목록에서 고른다(필드 지정자 `TypeFilter`는 Strata 편집기 단계). template 만들기가 형식을 검사한다(11.7절).
- **실행**: `EnvQueryRuntimeContext`(abstract C++) `ProvideContext(EnvQueryInstance&, EnvQueryContextData& out) const`. 프로세스 전역 표 `RegisterEnvQueryContext(TypeId, EnvQueryContextFactory)`·`UnregisterEnvQueryContext(TypeId)`에 넣는다(AID66 — 모듈 등록 때 한 번). 공장은 `Result<UniquePtr<EnvQueryRuntimeContext>>(Allocator&)`이고, manager가 형식마다 처음 쓸 때 실행 객체를 만들어 갖는다(UE 지역 context 객체 `PrepareLocalContext` — context 설정 값은 실행 객체가 갖는다, UE의 클래스 기본값 자리). 내장 Querier는 Ai 모듈 등록이 넣는다. Item은 표에 넣지 않는 표지다. 같은 형식 두 번은 `AlreadyExists`, 0 id는 `InvalidArgument`. 표는 잠금으로 지킨다.
- **Querier**: 주인 handle이 Actor면 그 Actor 하나, 아니면 null 하나(UE `Cast<AActor>` — 위치로 읽으면 무효 위치로 걸러진다). 주인이 Controller이고 `AiSettings::allowControllersAsEqsQuerier`가 거짓이면 Warning `Using Controller as query's owner is dangerous since Controller's location is usually not what you expect it to be!`(UE).
- **`EnvQueryContextData`**: `const EnvQueryItemType* valueType`, `int32 numValues`, `Array<uint8> rawData`.
- **준비**(UE `PrepareContext`): `PrepareContext(TypeId, EnvQueryContextData&) → bool`. 0 id면 거짓. Item이 아니면 instance 캐시(형식 id → 자료, UE `ContextCache`)를 보고 없으면 manager 표의 실행 context로 만들어 쌓는다. 표에 형식이 없거나(만든 뒤 등록을 푼 경우) 실행 객체를 만들지 못하면 Error `Query [{Query}] can't use context {Context}: {Reason}` 뒤 거짓. 값이 0개면 Info `Query [{Query}] is missing values for context [{Context}], skipping test {Option}:{Test} [{Test name}]` 뒤 거짓(UE Log).
- **읽기 도우미**: `PrepareContext(id, Array<EnvQuerySpatialData>&)`(위치·회전 — VectorBase 값만), `Array<Vec3d>&`(무효 위치를 빼고 뺀 수만큼 Warning `PrepareContext found {N} invalid vectors from context {Context}`, 하나라도 있으면 참), `Array<Rotator<double>>&`(무효 회전 같은 규칙), `Array<ObjectHandle>&`(ActorBase 값, 풀리지 않는 Actor는 뺀다). 형식이 맞지 않으면 빈 배열이다(UE와 같다).
- `IsContextPerItem(id)`는 Item 표지인지다.

### 11.6 에셋·노드(AI8a)

behavior tree와 같은 나눔이다(AID12·AID64): 에셋 노드는 설정을 가진 리플렉션 객체(`EnvQuery` 에셋의 하위 객체)이고 동작은 만들기가 만든 실행 노드(C++, 불변·공유)가 가진다.

- **`EnvQuery`**(`Asset` 파생, UE `UEnvQuery : UDataAsset`): `Array<ObjectRef<EnvQueryOption>> options`, `bool stripFromClientBuilds = false`(쿠킹 규칙은 서버·클라이언트 target 때 — 지금은 저장만). 질의 이름은 에셋 이름이다(UE `QueryName` — `PostLoad`·`PostRename` 고침이 필요 없다).
- **`EnvQueryOption`**(`Object`): `ObjectRef<EnvQueryGenerator> generator`, `Array<ObjectRef<EnvQueryTest>> tests`(에셋 순서가 시험 순서 — UE `TestOrder`).
- **`EnvQueryNode`**(abstract `Object`): 설명(`DescriptionTitle`·`DescriptionDetails` — 기본은 짧은 형식 이름과 빈 문자열, Strata 편집기용).
- **`EnvQueryGenerator : EnvQueryNode`**(abstract): `String optionName`, `bool autoSortTests = true`, `EnvQueryResultNormalization normalization = Default`. 순수 가상 `CreateRuntimeGenerator(EnvQueryBuildContext&) → Result<UniquePtr<EnvQueryRuntimeGenerator>>`. 실행 기반 `EnvQueryRuntimeGenerator`: `ItemType()`(UE `ItemType` — 생성기가 정한다), `IsValidGenerator()`(기본 item 형식 있음), `GenerateItems(EnvQueryInstance&) const`, `Normalization()`.
- **`EnvQueryTest : EnvQueryNode`**(abstract): `EnvTestPurpose testPurpose = FilterAndScore`, `String testComment`, `EnvTestFilterOperator multipleContextFilterOp = AllPass`, `EnvTestScoreOperator multipleContextScoreOp = AverageScore`, `EnvTestFilterType filterType = Range`, `AiDataProviderBoolValue boolValue {true}`, `AiDataProviderFloatValue floatValueMin`, `floatValueMax`, `EnvTestScoreEquation scoringEquation = Linear`, `EnvQueryTestClamping clampMinType = None`·`clampMaxType = None`, `EnvQueryNormalizationType normalizationType = Absolute`, `AiDataProviderFloatValue scoreClampMin`·`scoreClampMax`·`scoringFactor {1}`·`referenceValue`, `bool defineReferenceValue = false`. 저장하지 않는 C++ 값: `Cost()`(파생 생성자 — UE `Cost`는 UPROPERTY가 아니다), `ValidItemType()`, `WorksOnFloatValues()`. bool 시험은 생성자가 `SetWorkOnFloatValues(false)`로 `filterType = Match`·`scoringEquation = Constant`를 둔다(UE). 순수 가상 `CreateRuntimeTest`.
- **실행 시험 기반 `EnvQueryRuntimeTest`**: 위 설정을 복사해 갖고(data provider 값은 binding째) `RunTest(EnvQueryInstance&) const`, `IsSupportedItem(type)`(`type`이 있고 `ValidItemType`과 같거나 파생), `CanRunAsFinalCondition()`(UE식 — 거르고, 점수를 안 매기거나 Constant), `IsScoring`·`IsFiltering`, `NormalizeItemScores(EnvQueryInstance&) const`(11.8절), 도우미 `ItemLocation`·`ItemRotation`·`ItemActor(instance, index)`.
- **`EnvQueryBuildContext`**: 실행 노드 할당기(`MakeNode<T>`), 에셋 Registry·접근(Composite 자식), 질의 이름(로그).

### 11.7 template(AI8a)

UE `CreateQueryInstance`는 (에셋, run mode)마다 에셋을 manager 아래로 복제하고 option·시험을 거르고 정렬한 instance 원형을 캐시한다. Rocks는 에셋에서 불변 `EnvQueryTemplate`을 만들고 run mode에 따른 시험 순서 둘을 함께 둔다(AID64). `EnvQueryManager::AcquireTemplate(assets, access, query)`가 에셋 handle(세대 handle — 다시 로드하면 다른 handle)마다 만든 template을 캐시한다(UE instance 원형 캐시 대응). `ClearTemplateCache()`는 편집기가 에셋을 고칠 때 부른다(Strata 단계). AI8c behavior tree 묶음은 World 밖에서 만들어지므로 쓰는 질의 template을 함께 만들어 묶음과 같이 나눈다(33장 공유 값).

- `BuildEnvQueryTemplate(ObjectRegistry&, const ObjectAccessContext&, ObjectHandle query, Allocator&) → Result<SharedPtr<const EnvQueryTemplate>>`. 에셋 범위에서 부른다(BT `BuildBehaviorTreeTemplates`와 같다).
- **option 거르기**(UE 순서): option마다 — option이 null이면 Error `Trying to spawn a query with broken Template (null option): {Query}, option {N}`, 생성기가 null이면 `(generator:MISSING)`, 실행 생성기가 `IsValidGenerator` 거짓이면 `(generator:invalid itemType:…)` Error 뒤 그 option을 뺀다. `sourceOptionIndex`는 에셋 번호다.
- **시험 거르기**: null이거나 `IsSupportedItem(생성기 item 형식)`이 거짓이면 Warning `Query [{Query}] can't use test [{Test}] in option {N} [{OptionName}], removing it` 뒤 뺀다.
- **형식 검사**(UE에 없음 — 실행 때마다의 오류를 만들 때 한 번으로): 노드의 context id(0이 아니면)가 TypeRegistry에 있고 `EnvQueryContext` 파생이며 전역 표에 있는지(Item 제외), ActorsOfClass `searchedActorClass`가 `Actor` 파생 클래스인지를 `EnvQueryBuildContext::CheckContextType`·`CheckActorClass`로 본다. 어긋나면 Error `Query [{Query}] node [{Node}] {Field} is invalid: {Reason}` 뒤 만들기 `InvalidArgument`.
- **시험 순서 둘**:
  - 기본(AllMatching·RandomBest): `autoSortTests`면 안정 정렬 — 거르는 시험(Score가 아님)이 먼저, 같은 무리에서 `Cost` 낮은 것 먼저(UE `FAllMatching`). 아니면 에셋 순서.
  - SingleResult: `autoSortTests`이고 Filter 시험이 있으면 가장 비싼 Filter(UE 판정 — 뒤에서 앞으로 보며 처음이거나 비용이 더 큰 것, 곧 같은 비용이면 뒤의 것) 하나를 빼고 나머지를 위처럼 정렬한 뒤 그 시험을 끝에 붙인다. 아니면 기본과 같다.
- 남은 option이 0이면 `InvalidArgument`(Warning `Query [{Query}] doesn't have any valid options!` — 에셋에 option이 없을 때도).
- template은 실행 노드·질의 이름을 가진다. 실행 노드는 template 수명이고 질의 instance가 template을 `SharedPtr`로 쥔다.

### 11.8 질의 실행(AI8a)

UE `FEnvQueryInstance`. Rocks `EnvQueryInstance : EnvQueryResult`(C++, `SharedPtr`로 산다 — manager 목록과 완료 delegate가 나눠 쥔다).

- **상태**: template, run mode, World, 이름 있는 매개변수(11.9절), context 캐시(형식 id → 자료), option 번호·지금 시험(`-1`이면 생성기)·시험 시작 item, item 세부(`TestResults` — 시험마다 값), 유효 item 수, 값 크기, `foundSingleResult`·`passOnSingleResult`·`hasLoggedTimeLimitWarning`, 시작 시각·총 실행 시간·이번 단계 시간 한도, 질의 id.
- **`ExecuteOneStep(timeLimit)`**(UE 그대로):
  1. 주인 handle이 풀리지 않으면 `OwnerLost`로 끝.
  2. option 번호가 범위 밖이면 유효 0으로 `FinalizeQuery`.
  3. 생성기 단계: raw·item을 비우고 item 형식·값 크기를 option 것으로, `passOnSingleResult = false`, `GenerateItems`, 생성 시간이 `generationTimeWarningSeconds` 이상이면 Warning `Query {Query} is over generation time warning. {T} second (limit is {L} second)`, `FinalizeGeneration`(유효 수 = item 수, 세부를 시험 수만큼 0으로, `foundSingleResult = false`).
  4. 시험 단계: 시작 item이 0일 때 `passOnSingleResult = 마지막 시험 && SingleResult && CanRunAsFinalCondition`, 참이면 앞 시험 중 Filter가 아닌 것이 있을 때 `SortScores`. `RunTest`. 단계 끝 = 시작 item이 item 수 이상이거나 `foundSingleResult`거나 처리한 item이 없었음. 끝이면 `FinalizeTest`(마지막 거름 탐색이 아니면 `NormalizeItemScores`, 탐색이면 세부를 비운다). 주의(UE와 같다): 남은 시간이 item 하나에도 못 미쳐 처리가 0개면 그 시험은 남은 item을 건너뛴 채 끝난다.
  5. 시험 번호가 범위 밖이면 Warning `Query [{Query}] is trying to execute non existing test! [option:{O} test:{T}]`.
  6. 단계가 끝났으면 시험 번호 + 1, 시작 item 0.
  7. 끝나지 않았고 (시험을 다 했거나 유효 0)이면: 유효가 있으면 `FinalizeQuery`, 없으면 다음 option(없으면 `FinalizeQuery` — 실패).
- **item 반복자**(`EnvQueryItemIterator` — UE `FItemIterator`): 시험의 filter·score 연산과 거름 여부를 잡고 마감 시각(`timeLimit > 0`이면 지금 + 한도, 아니면 없음)을 둔다. 유효 item만 돈다. 계속 조건 = item이 남고 `!foundSingleResult` 이고 (마감 없음 또는 지금 < 마감). 소멸이 instance 시작 item을 지금 item으로 둔다(시간 조각 이어 하기).
  - `SetScore(purpose, filterType, float score, min, max)`: 강제 상태면 무시. Score 아님이면 거름 — Maximum `score <= max`, Minimum `score >= min`, Range 둘 다, Match는 Error `Filtering Type set to 'Match' for floating point test.  Will consider test as failed in all cases.` 뒤 실패. 통과면 점수 합침(연산별 — Average 더함, Min·Max 첫 값 또는 비교, Multiply 첫 값 또는 곱), 통과 수 + 1. 시험 수 + 1.
  - `SetScore(purpose, filterType, bool score, bool expected)`: Match만(다른 형식은 UE 문구 Error 뒤 실패). 통과이거나 거름이 아니면 점수 1 또는 0을 합치고 통과 수 + 1.
  - `ForceItemState(status, score = EnvQuerySkippedItemValue)`: 뒤의 `SetScore`를 무시한다.
  - 다음으로(`++`): 결과 저장 → 통과 판정(강제가 아니면: 시험 0이면 실패, 거름이 아니면 통과, AllPass는 모두, AnyPass는 하나 이상), NaN 점수는 Error(UE `ensure`). 거름 탐색이면 통과 시 (강제면 세부에 점수) `PickSingleItem(지금)`·`foundSingleResult`, 실패 시 버림. 아니면 실패이고 거름이면 버림(점수 -1, 유효 -1), 통과이고 강제가 아니면 Average는 통과 수로 나눔(0이면 0 — UE `!bForced`). 세부 `TestResults[지금 시험] = 점수`.
- **`NormalizeItemScores`**(UE `UEnvQueryTest::NormalizeItemScores` 그대로): 주인이 없거나 점수를 안 매기면 무동작. `scoringFactor` 값, Min = Absolute면 0 아니면 `+BIG`, Max = `-BIG`(UE `BIG_NUMBER = 3.4e38`), clamp 형식으로 Min·Max를 filter 값·지정 값으로, None인 쪽은 유효 item의 건너뛰지 않은 값으로 넓힌다. Min ≠ Max이면 목표 = reference 값 또는 Max, 폭 = max(|목표-Min|, |목표-Max|), item마다 clamp 뒤 정규 값(factor ≥ 0이면 `1 - |목표-v|/폭`, 아니면 `|목표-v|/폭`)에 식(Linear·InverseLinear·Square·SquareRoot·Constant = 정규 값 > 0이면 |factor|)을 적용해 item 점수에 더한다. 건너뛴 값은 0을 더한다.
- **마무리**(UE `FinalizeQuery`): 유효가 있으면 생성기 정규화 설정을 보고 — SingleResult: 찾은 것이 없고 거름 탐색도 아니었으면 정렬·(Normalized면 정규화)·`PickSingleItem(0)`. RandomBest5/25: 정렬·(Normalized면 정규화)·`PickRandomItemOfScoreAtLeast(items[0].score × 0.95 또는 0.75)`. AllMatching: 정렬·유효 수로 자름·(Unaltered가 아니면 정규화). 그 뒤 `Success`. 유효가 없으면 item을 비우고 `Failed`.
- **`NormalizeScores`**: Min = 0부터, Max = -BIG부터 유효 item으로 넓히고, 같으면 (Min이 0이면 0, 아니면 1) 모두, 다르면 `(s - Min)/(Max - Min)`.
- **`PickRandomItemOfScoreAtLeast(min)`**: 1번부터 처음으로 점수 < min인 번호가 개수(없으면 유효 수), manager 난수 `RandHelper(개수)`로 하나 고른다.
- **`PickSingleItem(i)`**: 범위 밖이면 Warning `Query [{Query}] tried to pick item {I} as best item, but this index is out of scope (num items: {N}). Falling back to item 0.` 뒤 0. 그 item 하나만 남기고 유효 1.
- **`SortScores`**: item과 세부를 함께 큰 것부터 정렬한다(UE 디버거 경로 — 세부 번호가 item과 맞는다).
- **`AddItemData<T>`**: 값 크기 검사(`T::ValueSize() <= 값 크기`, 아니면 계약 위반 Fatal), raw에 값 크기만큼 0으로 늘려 값을 쓰고 item을 더한다. 할당 실패는 질의를 `Failed`로 끝낸다(Error `Query {Query} failed to store items: OutOfMemory`).
- 실행 시간 설명(`ExecutionTimeDescription` — `Total Execution Time: {ms} ms`, 단계별 세부는 AI9 디버그 자료와 함께).

### 11.9 `EnvQueryManager`(AI8a)

UE `UEnvQueryManager : UAISubsystem`. Rocks는 따로 WorldSubsystem이다(AID52 선례). 생성 정보 이름 `EnvQueryManager`, Game·Editor·Tryout·Preview World(AiSystem과 같다). 편집 World에서는 Tick하지 않는다(16.1절).

- **요청** `EnvQueryRequest`: `SharedPtr<const EnvQueryTemplate>`, 주인 handle, 이름 있는 매개변수(`SetFloatParam`·`SetIntParam`·`SetBoolParam`·`SetNamedParam(EnvNamedValue)`·`SetNamedParams` — 형식 있는 값 `EnvQueryParamValue`, AID68). `Execute(world, runMode, delegate) → int32`: 주인이 무효면 Warning `Unknown owner of request: {Query}`, manager가 없으면 Warning `Missing EQS manager!` 뒤 무효 id.
- **`RunQuery(request, runMode, delegate) → int32`**: instance를 만들어(template 없음은 Warning `Error creating query instance for QueryTemplate: NONE - Owner: {Owner}` 뒤 무효 id) 실행 목록에 넣고 id를 돌려준다. `RunQuery(instance, delegate)`도 있다.
- **`RunInstantQuery(request, runMode) → SharedPtr<EnvQueryResult>`**: 외부 질의로 등록하고 시간 제한 없이 끝까지 돌린 뒤 해제한다(UE — 시험·도구용).
- **`PrepareQueryInstance(request, runMode)`**: 시작 시각, 매개변수, id(`nextQueryId_++`).
- **`AbortQuery(id) → bool`**: 끝나지 않은 그 질의를 `Aborted`로 하고 delegate를 바로 부른다. 목록에서는 다음 Tick에 뺀다.
- **`RemoveAllQueriesByQuerier(handle, executeFinishDelegate)`**·`SilentlyRemoveAllQueriesByQuerier`: 주인이 그 handle이거나 풀리지 않는 끝나지 않은 질의를 `Aborted`로(바라면 delegate).
- **`FindNamedParam(queryId, name) → EnvQueryParamValue`**: 외부 질의 표를 먼저, 아니면 실행 목록에서. 없으면 0 값.
- **`RegisterExternalQuery`·`UnregisterExternalQuery`**.
- **Tick**(`OnTick`, UE `Tick` 그대로): 남은 시간 = `maxAllowedTestingTime`. 계속 조건 = 시간 > 0, 번호 < 시작 때 수, (이번에 끝난 수 + 지난 Tick 뒤 중단 수) < 시작 때 수(UE의 비동기 수는 AID70으로 늘 0). 끝난 것은 건너뛴다. 아니면 `ExecuteOneStep(남은 시간)`, 끝나면 총 시간 경고(`Query {Query} (Owner: {Owner}) has finished in {ms} ms, exceeding the configured limit of {L} ms. Execution details: {설명}`)·delegate(걸린 시간이 `handlingResultTimeWarningSeconds`보다 크면 Warning)·끝난 수 + 1·다음 번호. breadth면 다음 번호. 진행 중 총 시간이 한도를 넘으면 한 번 Warning. breadth이고 끝에 닿으면 0으로. 시간 조각이 켜져 있으면 남은 시간 -= (걸린 시간 - delegate 시간). 끝에 끝난 것을 목록에서 뺀다(UE 두 갈래 — 결과는 같다: 끝난 것을 순서를 지켜 뺀다).
- **질의 수 경고**: `queryCountWarningThreshold > 0`이고 수가 그 이상이면 `queryCountWarningInterval`마다 Warning `The number of EQS queries ({N}) has reached the warning threshold ({T}).  Logging queries.`와 질의마다 한 줄. `PrintActiveQueryInfo`.
- **정리**(UE `OnWorldCleanup`): subsystem 끝에서 끝나지 않은 질의를 `Failed`로 하고 delegate를 부른 뒤 목록을 비운다.
- **설정**: `AiSettings` EQS 항목(AID71) — `maxAllowedTestingTime = 0.01`(초), `testQueriesUsingBreadth = true`, `queryCountWarningThreshold = 0`, `queryCountWarningInterval = 30`, `executionTimeWarningSeconds = 0.025`, `handlingResultTimeWarningSeconds = 0.025`, `generationTimeWarningSeconds = 0.01`, `allowControllersAsEqsQuerier = false`(UE `UAISystem`), `clearBlackboardEntryOnBtEqsFail = true`(AI8c). 만들 때 World 설정에서 읽고 `Configure(EnvQueryManagerConfig)`로 바꾼다(Info `Applying new EnvQueryManagerConfig: {설정}`).
- **시간 원천**(AID69): `SetTimeSource(EnvQueryTimeSource)`(초를 돌려주는 함수 — 기본은 플랫폼 단조 시계). 시험은 부를 때마다 정한 만큼 오르는 시계로 시간 조각을 결정적으로 시험한다. `SetAllowTimeSlicing(bool)`(UE 정적 — Rocks는 manager마다).
- **난수**: `AiSystem` stream이다(UE 하나의 `UAISystem` stream — RandomBest 고르기와 Random provider가 나눈다). `AiSystem`이 없으면 RandomBest 질의는 Error `Query [{Query}] needs AiSystem for random picks` 뒤 `Failed`다.
- **재진입**(UE와 같은 안전): 완료 delegate는 Tick·`AbortQuery`·`RemoveAllQueriesByQuerier`·정리 안에서 동기로 불린다. Tick은 시작 때 수만큼 번호로 돌므로 delegate 안 `RunQuery`가 더한 질의는 다음 Tick부터 돈다. delegate 안 `AbortQuery`·`RemoveAll`은 표지만 바꾸고 빼기는 다음 Tick이다(Tick 끝 빼기는 이번 Tick에 끝난 수만큼 뒤에서 찾는다). `RemoveAll`은 뒤에서 앞으로 돈다. 정리는 목록을 옮겨 비운 뒤 delegate를 부른다.
- **template 캐시**: `AcquireTemplate`(11.7절)·`ClearTemplateCache`.

### 11.10 생성기(AI8a)

모두 `EnvQueryGenerator` 파생 리플렉션 클래스와 실행 생성기다. 값·기본값·식은 UE와 같다(설명 문구는 Strata 편집기 단계).

- **`EnvQueryGeneratorProjectedPoints`**(abstract): item 형식 Point. 실행 기반의 `ProjectAndFilterNavPoints`(AI8a는 무동작)·`StoreNavPoints`. 투영 필드(`projectionData`·`navDataOverrideContext`)와 투영은 trace 자료(물리 채널 대응)와 함께 AI8b가 더한다. 그 전까지 이 파생은 UE trace None과 같이 동작한다. AI8b부터는 navigation이 있는 World에서 기본(Navigation)으로 투영하고 못 한 점을 뺀다(12.5절).
- **`CurrentLocation`**: `queryContext = Querier`. 위치를 Point로(UE 기본도 투영 None).
- **`Composite`**: `Array<ObjectRef<EnvQueryGenerator>> generators`. 자식이 없거나 무효면 무효(UE). 자식 item 형식이 모두 같아야 하고 다르면 만들기 Error `Composite generator children produce different item types ({A}, {B})` 뒤 `InvalidArgument`(AID65 — UE는 조용히 0개). 자식을 차례로 돌린다.
- **`SimpleGrid`**: `gridSize {500}`(UE 표시 이름 GridHalfSize), `spaceBetween {100}`, `generateAround = Querier`. 개수 = `trunc(2r/d) + 1`, 점 = context − (d·(ix − half), d·(iy − half), 0). 총수 > int32 최대면 Error `{Query}: attempting to generate {N} items. That's way more than expected or supported. Please review the query's config.`, 0 이하 값은 Error(UE 문구).
- **`OnCircle`**: `circleRadius {1000}`, `pointOnCircleSpacingMethod = BySpaceBetween`, `spaceBetween {50}`, `numberOfPoints {8}`, `arcDirection`(TwoPoints, from·rotation = Querier), `arcDirectionOffsetDegrees {0}`, `arcAngle {360}`, `circleCenter = Querier`, `ignoreAnyContextActorsWhenGeneratingCircle = false`, `circleCenterZOffset {0}`, `defineArc = false`. 원 trace(`traceData` — UE 기본 Navigation)는 AI8b가 더하고 그 전까지는 UE trace None과 같다(시험은 AI8b에서 기본값을 다시 본다). 식은 UE `GenerateItems`·`CalcDirection` 그대로(호 길이, 단계 수, `RotateAngleAxis`(도 단위, Z축), context 값마다 원).
- **`Donut`**: `innerRadius {300}`, `outerRadius {1000}`, `numberOfRings {3}`, `pointOnRingSpacingMethod = ByNumberOfPoints`, `spaceBetweenPoints {50}`, `pointsPerRing {8}`, `arcDirection`, `arcAngle {360}`, `useSpiralPattern = false`, `center = Querier`, `defineArc = false`. 식은 UE `GenerateDonutNavPoints` 그대로(나선, 간격 방식별, `IsAngleAllowed`의 0.01 여유와 `NormalizeAxis`).
- **`Cone`**: `alignedPointsDistance {100}`, `coneDegrees {90}`, `angleStep {10}`, `range {1000}`, `centerActor = Querier`, `includeContextLocation = false`. 각도 반복은 UE처럼 float 누적이다. UE처럼 값을 clamp한다: `coneDegrees` = |값|을 0–359로(0이면 생성 안 함), `angleStep` 1–359, `range` ≥ 0. `alignedPointsDistance` ≤ 0은 Error `Cone generator needs a positive aligned points distance` 뒤 생성 안 함(UE는 0 나누기). 중심은 Actor context(위치와 앞 방향)다.
- **`ActorsOfClass`**: `TypeId searchedActorClass`(기본 Actor — 추상 허용), `generateOnlyActorsInRadius {true}`, `searchRadius {500}`, `searchCenter = Querier`. World Actor 차례(World 반복 순서)로 그 클래스 파생을 모으고, 반경을 쓰면 어느 context 위치와 거리 제곱 < 반경 제곱인 것만. item 형식 Actor. 파생 hook `ProcessItems`(UE virtual). 파괴 대기(PendingDestroy) Actor는 뺀다(UE `TActorIterator`가 pending kill을 뺀다). `searchedActorClass` 0·Actor 파생이 아님은 만들기 오류다(11.7절 형식 검사). 주인이 풀리지 않으면 생성 안 함(UE).
- 편집 때 값 고침(UE `PostEditChangeProperty` — ArcAngle 0–360·`defineArc`, 최소값)은 Strata 편집기가 한다. 실행은 UE처럼 범위 밖 값이면 생성하지 않는다.

### 11.11 시험(AI8a)

- **`EnvQueryTestDistance`**: `EnvTestDistanceMode testMode`(Distance3D·Distance2D·DistanceZ·DistanceAbsoluteZ), `distanceTo = Querier`. 비용 Low, item VectorBase. 거리는 double로 재고 float로 바꾼다(UE). context 준비가 실패하면 아무것도 안 한다.
- **`EnvQueryTestDot`**: `EnvDirection lineA`(Rotation, rotation = Querier), `lineB`(TwoPoints, from = Querier, to = Item), `EnvTestDotMode testMode = Dot3D`(Dot3D·Dot2D — `CosineAngle2D`), `absoluteValue = false`. Item context면 item마다 방향을 다시 모은다(UE `RequiresPerItemUpdates`). NaN은 0.

### 11.12 IsAtLocation 매개변수 반경(AI8a)

8장 IsAtLocation이 미룬 `ParametrizedAcceptableRadius`·`bUseParametrizedRadius`를 더한다: `AiDataProviderFloatValue parametrizedAcceptableRadius`, `bool useParametrizedRadius = false`. 반경 = 쓰고 AiController에 Pawn이 있고 binding이 있으면 provider 값(주인 = Pawn, 질의 id 무효 — UE), 아니면 `acceptableRadius`.

### 11.13 AI8b 개요

`ProjectedPoints`의 `projectionData`(UE 기본 Navigation·`ExtentX = 0`)·`navDataOverrideContext`와 OnCircle `traceData`(기본 Navigation) 필드, `EnvTraceData`(trace 형식 None·Navigation·GeometryByChannel·GeometryByProfile·NavigationOverLedges, 모양 Line·Box·Sphere·Capsule, 위·아래 투영, extent, 투영 뒤 높이), `EnvOverlapData`, trace 도우미(`EnvQueryTraceHelpers` — nav 투영·nav raycast·물리 raycast·물리 투영·벽만 맞는 nav raycast), `ProjectedPoints`의 nav·물리 투영, `PathingGrid`(경로 거리 grid), `PerceivedActors`(perception 기억 Actor), 시험 Project·Trace·Overlap·Pathfinding·PathfindingBatch·Volume, `EnvQueryContextNavigationData`, `FindNavigationDataForQuery`. 상세는 [12장](12-EqsNavigationPhysics.ko.md)이다(개정 48).

### 11.14 AI8c 개요

`AiDynamicParam`(이름·형식·값·blackboard key — UE `FAIDynamicParam`), `EnvQueryParametrizedRequest`(template·매개변수·run mode — 노드 template 만들기에서 key를 푼다), `BtServiceRunEqs`(service — 결과 하나를 blackboard에, `OnCeaseRelevant`가 중단), `BtTaskRunEqsQuery`(task — 결과 하나를 key에, `AiMessage` QueryFinished로 끝냄, 중단은 `AbortQuery`), `AiTaskRunEqs`, 실패 때 key 지우기(`updateBlackboardOnFail`). behavior tree의 질의 에셋 참조는 Hard다(하위 트리와 같다 — template 묶음 만들 때 질의 template도 만든다). 상세는 [13장](13-EqsBehaviorTree.ko.md)이다(개정 54).

### 11.15 결정

| 번호 | 결정 | 이유 |
|---|---|---|
| AID63 | AI7(스크립트 노드)은 함수 리플렉션 FR3(`ScriptOverridable` — C++ 가상 함수의 Sparks 재정의)을 기다린다. 이벤트 필드로 우회하지 않는다 | UE `BlueprintBase` 노드는 BlueprintImplementableEvent다. decorator 조건은 bool을 돌려주고 노드 instance가 있어야 한다. 2026-12-15 코드에 FR3·IF3이 없다 |
| AID64 | EQS 에셋 노드(`EnvQuery`·`EnvQueryOption`·생성기·시험)는 리플렉션 객체이고 동작은 만들기가 만든 실행 노드다. template은 에셋마다 불변 하나(33장 공유 값)이고 run mode 시험 순서 둘을 함께 둔다 | AID12·AID28과 같다. UE가 (에셋, run mode)마다 복제하는 것은 시험 순서 때문이다 |
| AID65 | item 형식은 리플렉션하지 않은 C++ 서술자 단일 객체(부모 사슬)다. 에셋은 item 형식을 이름으로 가리키지 않는다(Composite 강제 형식을 들이지 않는다) | Rocks에는 살아 있는 클래스 기본 객체가 없다. UE item 형식은 CDO의 값 크기·읽기 함수만 쓴다 |
| AID66 | context는 노드 필드의 형식 id(`Guid` — `EnvQueryContext` 파생 표지 struct의 TypeId)이고 실행 context 공장은 프로세스 전역 표(모듈 등록 때 한 번)다. manager가 형식마다 실행 객체를 만들어 갖고 캐시는 형식마다다 | UE `TSubclassOf`·지역 context 객체·클래스별 캐시와 같다. 생성자가 기본값(Querier)을 넣을 수 있다. World 종류마다 등록하지 않는다 |
| AID67 | data provider는 값 struct의 `InstancedStruct<AiDataProvider>` 설정이고 binder 표는 프로세스 전역(모듈 등록)이다. `DataField`는 두지 않고 provider가 float·int·bool을 낸다 | UE 내장 provider 둘이 그 세 속성만 가진다. 리플렉션 struct는 virtual을 가질 수 없다(RMC2301) |
| AID68 | 이름 있는 매개변수는 형식 있는 값이다. 형식이 다른 읽기는 바꿔 읽는다(int→float 그대로, float→int 버림, bool→±1·int 1/0) | UE는 float 칸에 int bit를 숨겨 다른 형식 읽기가 쓰레기 값이다 |
| AID69 | 시간 조각은 manager 시간 원천(기본 플랫폼 단조 시계, 바꿀 수 있음)으로 재고 난수는 `AiSystem`의 seed 있는 `RandomStream` 하나다 | 시험이 시간·난수에 기대지 않고 결정적이다(AID20). UE도 stream이 하나다 |
| AID70 | 비동기 생성기·시험은 들이지 않는다 | UE는 Mass 생성기만 쓴다. 쓰는 곳이 생기면 더한다 |
| AID71 | EQS 설정은 `AiSettings`(Engine 갈래 Ai 절)의 EQS 항목이고 `Configure`로 바꾼다 | AID41과 같다. UE는 EnvQueryManager config(Game)와 AISystem config로 나뉜다 |
| AID72 | AI8을 AI8a(핵심·내비 없는 노드), AI8b(내비·물리), AI8c(behavior tree·AI task 연결)로 나눈다 | 기반이 다르다. AI8a는 World·blackboard만으로 시험한다 |

### 11.16 UE와 다른 점

| 번호 | UE | Rocks | 이유 |
|---|---|---|---|
| 1 | (에셋, run mode)마다 에셋 복제·instance 원형 캐시 | 에셋마다 불변 template, 시험 순서 둘 | AID64 |
| 2 | context·item 형식은 클래스(CDO) | context는 표지 struct 형식 id + manager 표(설정 값은 실행 객체), item 형식은 C++ 단일 객체 | AID65·AID66 |
| 3 | provider 속성 이름(`DataField`) | float·int·bool 셋 | AID67 |
| 4 | 매개변수 float 칸에 int bit | 형식 있는 값 | AID68 |
| 5 | 형식이 다른 Composite 자식은 조용히 0개 | 만들기 오류 | 조용한 실패 금지 |
| 6 | provider 없음·형식 모름은 없는 경우 | Error 뒤 기본값 | 원인을 남긴다 |
| 7 | 디버거가 꺼지면 정렬이 item만 | item과 세부를 함께 정렬 | 세부 번호가 늘 맞다(결과는 같다) |
| 8 | 시간 조각 끄기는 정적·개발 빌드만 | manager마다, 시간 원천 바꾸기 | AID69 |
| 9 | Random 시험·blackboard 질의 template·비동기 노드 | 들이지 않음 | 11.1절 |
| 10 | 질의 이름 `QueryName` 필드 | 에셋 이름 | 이름 고침 hook이 필요 없다 |
| 11 | context 클래스·Actor 클래스 검사 없음 | template 만들 때 형식 검사 | 실행마다의 오류를 한 번으로 |
| 12 | 없는 매개변수 이름은 조용히 0 | 질의마다 이름당 한 번 Warning 뒤 0 | 원인 추적 |
| 13 | Cone 거리 0 이하는 0 나누기 | Error 뒤 생성 안 함 | UE 결함 |

### 11.17 시험(AI8a)

시험 파일은 `Ai/Tests/Eqs*Tests.cpp`, 질의는 시험 World(EnvQueryManager·AiSystem)와 손으로 만든 에셋 객체다. 기대값은 UE 식으로 손계산한 golden이다.

- **data provider**: 정적 값, QueryParams(형식별·없는 이름 0·manager 없음 0), Random(seed 고정 golden·integer), 등록 안 된 형식 Error·기본값, binder 두 번 `AlreadyExists`, 수집(Composite 자식·같은 이름 처음 것).
- **item 형식**: 부모 사슬, 값 크기, Point·Direction·Actor 읽기(풀리지 않는 Actor 무효 위치), blackboard 저장(Vector·Object·맞지 않는 key 거짓).
- **context**: Querier(Actor·Component 주인 null 값·Controller Warning과 설정 끔), Item 표지, 같은 형식 한 번 계산(캐시), 0 id 거짓, 등록 안 된 형식 Error, 등록 두 번 `AlreadyExists`·0 id `InvalidArgument`, 값 0개 Info·거짓, 무효 위치 제거 Warning.
- **template**: 형식 검사(없는 context 형식·다른 기반·등록 안 됨·Actor 아닌 클래스 오류, 0 id는 통과), null option·null 생성기·무효 생성기 Error와 제거, 지원 안 되는 시험 Warning과 제거, option 0 `InvalidArgument`, 시험 순서(기본 정렬·SingleResult 끝 Filter·같은 비용의 앞 것·autoSort 끔), Composite 형식 다름 오류, 공유 값 재사용.
- **실행**: run mode 넷의 결과(정렬 동점은 나중 item 먼저 golden, RandomBest seed golden), 정규화 설정 셋 × 모드, filter 형식·연산(AllPass·AnyPass)·score 연산 넷·bool Match·잘못된 filter 형식 Error, 강제 상태·건너뛴 값, `NormalizeItemScores`(clamp 형식·Relative·reference·음수 factor·식 다섯 golden), 거름 탐색 SingleResult(앞 점수 시험이 있으면 정렬 뒤 첫 통과), option 넘어가기(유효 0 → 다음 option·마지막 실패), 주인 잃음 `OwnerLost`. SingleResult에 Filter 시험이 없음(정렬 뒤 0번), 거름 탐색의 강제 통과 item 점수 저장, Average × 강제 상태, `NormalizeScores` Min == Max(0이면 0, 아니면 1), 시간 부족으로 처리 0개인 시험 끝(정한 시계 golden).
- **manager**: id 차례, `AbortQuery` 즉시 delegate·다음 Tick 제거, querier 제거(delegate 있음·없음), instant 질의, 시간 조각(정한 시계 — 한 Tick에 item 일부만, 다음 Tick 이어 하기, breadth·depth 순서), 끝난 시간·처리 시간·생성 시간 Warning(정한 시계), 질의 수 경고와 간격, subsystem 끝 `Failed` delegate, `Configure`, `FindNamedParam`(외부·실행 중). 재진입(delegate 안 `RunQuery`는 다음 Tick·delegate 안 `AbortQuery`·Tick 중 `RemoveAll`), template 캐시(같은 handle 재사용·`ClearTemplateCache`), RandomBest의 AiSystem stream과 AiSystem 없음 `Failed`, 없는 매개변수 Warning 한 번, bool 매개변수를 float·int·bool로 읽기.
- **생성기**: 일곱 각각 기본값 golden(점 수·첫 점·마지막 점), 범위 밖 값 생성 안 함과 Error, SimpleGrid 넘침 Error, OnCircle 호·방향 offset·ByNumberOfPoints·context 여럿, Donut 나선·간격 방식·호, Cone context 위치 포함, ActorsOfClass 반경(경계 제외)·전체·클래스 거르기. Cone clamp와 거리 0 Error, ActorsOfClass 파괴 대기 제외. OnCircle golden은 AI8b가 기본 trace(Navigation)를 열 때 다시 본다.
- **시험 노드**: Distance 넷 golden, Dot 3D·2D·절대값·Item 방향(item마다)·Rotation 방향.
- **IsAtLocation**: 매개변수 반경(QueryParams 없는 질의 id → 0·정적 binding 없음 → acceptableRadius).

### 11.18 AI8a1 구현 반영(개정 44)

AI8a를 둘로 나눠 커밋한다: AI8a1(형식·data provider·item 형식·context·에셋·template·실행·manager)과 AI8a2(생성기 7·Distance·Dot 시험·IsAtLocation 매개변수 반경). 구현에서 정한 것:

- **파일**: 공개 `Ai/DataProviders/`(provider 설정 셋·값 struct 셋·`AiDataProviderValues`·`AiDataProviderBindContext`·`AiDataProviderBinding`·`AiDataProviderRegistry`), `Ai/Eqs/`(`EnvQueryTypes.h`에 enum·상수·delegate를 모은다 — `BehaviorTreeTypes.h` 선례), `Ai/Eqs/Items/`(item 형식 여섯), `Ai/Eqs/Contexts/`(표지 셋·실행 context·전역 표), `Ai/AiEqsDefaults.h`. 비공개 `Private/DataProviders/`·`Private/Eqs/`(template 만들기 `EnvQueryTemplateBuild.cpp`). 로그 범주 `LogEqs`("EQS").
- **내장 provider·context는 표 밖 고정 항목**이다: `RegisterAiTypes`가 TypeRegistry마다 불려(시험·도구가 Registry를 여럿 만든다) 등록하면 두 번째부터 `AlreadyExists`가 된다. 내장 형식(QueryParams·Random·Querier·Item)을 표에 넣으려 하면 `InvalidArgument`다. 표는 고정 용량 배열(64)과 `platform::Mutex`다.
- **이름 pool**: `Name`은 pool마다 다르다. template은 에셋 Registry의 `NamePool`(`Names()`)을 가지고, QueryParams 매개변수 이름(에셋 값)과 요청 매개변수 이름은 그 pool의 `Name`이어야 같다. 없는 매개변수 Warning은 그 pool에서 이름 글자를 얻는다.
- **`AiSystem` 난수**: `Random()`·`SetRandomSeed`, 기본 seed `DefaultAiRandomSeed`. Random provider와 RandomBest 고르기가 나눈다(`NextFloat01`·`NextUInt32Below` — UE `GetFraction`·`RandHelper`와 분포만 같고 값은 Rocks `RandomStream`이다).
- **manager `Tick()` 공개**(UE도 공개): World Tick이 `OnTick`으로 부르고 시험이 직접 부른다. 완료 delegate는 목록 칸에서 꺼내(move) 부른다 — delegate 안 `RunQuery`가 목록을 늘려도 실행 중 delegate가 옮겨지지 않는다. Tick 끝 빼기는 끝난 질의를 모두 순서대로 뺀다(UE 두 갈래와 결과가 같다). `Deinitialize`는 목록을 옮겨 비운 뒤 delegate를 부른다.
- **시험 값 표**: item × 시험 수의 평평한 배열이고 `SortScores`가 item과 함께 옮긴다. `PickSingleItem`은 고른 item의 줄만 남긴다. 마지막 거름 탐색이 끝나도 표를 비우지 않는다(UE는 비운다 — 뒤에서 읽지 않으니 결과는 같다).
- **item 저장 실패**: `AddItemData`·`ReserveItemData`·시험 값 표의 할당 실패는 Error `Query {Query} failed to store items: {Error}` 뒤 질의 `Failed`다. 값 크기가 질의 값 칸보다 크면 계약 위반 Fatal(UE check).
- **질의 이름**: 에셋 객체 이름, 비면 형식 이름(`EnvQuery`). 노드 로그 이름도 같다.
- **AI8c로 옮긴 것**: `CollectEnvQueryParams`(리플렉션 필드 순회 — 쓰는 곳이 매개변수 요청), item 형식 `StoreInBlackboard`의 시험(behavior tree 노드와 함께 — `AddBlackboardFilters`는 들이지 않는다, 13.8절).
- **시험 fixture**(AiTestFixtures): `TestEqsGenerator`(정한 점·around context·무효 item 형식·만들기 실패·생성 시간 — 시험 시계를 민다), `TestEqsTest`(만든 차례 번호로 값·둘째 값·강제 상태, bool 시험, 비용, Actor item만, 형식 검사 context), 표지 `TestEqsContext`·`TestEqsUnregisteredContext`. 시험 공용 환경 `Ai/Tests/EqsTestSupport.h`(에셋 장면·정한 시계·AiSystem·EnvQueryManager World).
- **시험**(30개 — `EqsCoreTests.cpp`·`EqsExecutionTests.cpp`): 매개변수 변환, provider·context 전역 표, provider 값(Random seed golden·World 없음 Error·깊은 복사), item 형식, template(거르기·형식 검사·시험 순서), run mode 넷, 동점 순서, 거름 탐색, context 연산·점수 연산, bool 시험, 강제 상태, 정규화 식·reference·clamp·Relative, 0 점수, option 넘어가기·OwnerLost, 이름 있는 매개변수, Querier context(Actor·Component·Controller), 사용자 context 캐시, manager 실행·중단·querier 제거·breadth/depth·재진입·시간 조각·시간 부족 golden·경고 넷·template 캐시·정리.

### 11.19 AI8a1 리뷰 반영(개정 45)

- **context 캐시 중첩**: 실행 context가 `ProvideContext` 안에서 다른 context를 준비하면 캐시가 다시 할당된다. 지역 자료에 먼저 계산한 뒤 칸을 넣는다(UE 순서 — 전에는 칸을 먼저 넣어 해제된 칸에 썼다).
- **실패한 context는 한 번만 알린다**: manager 없음·형식을 만들지 못함은 질의 캐시에 실패 표지로 남기고 다음 준비는 로그 없이 거짓이다.
- **template 캐시 열쇠**: (에셋 Registry, handle)이다(다른 Registry의 같은 handle과 섞이지 않는다). 에셋이 바뀌면 편집기가 `ClearTemplateCache`를 부른다. template·결과는 World 수명 안에서만 쥔다.
- **정리 중 질의 거절**: `Deinitialize`가 표지를 켜고, 그 뒤 `RunQuery`·`PrepareQueryInstance`는 Error `EQS manager is not running; the query is not started` 뒤 무효 id, `LocalContext`는 `ShuttingDown`이다(delegate 안 새 질의가 조용히 버려지지 않는다).
- **파괴 대기 주인은 잃은 것이다**: `ExecuteOneStep`·`RemoveAllQueriesByQuerier`가 `IsPendingDestroy`도 본다(UE pending kill은 무효).
- **전역 context 표 해제 계약**: `UnregisterEnvQueryContext`는 manager가 이미 만든 실행 객체를 지우지 않는다. 공장을 낸 모듈은 그 형식을 쓴 World가 모두 끝난 뒤에 해제한다.
- **`AsInt` 변환**: NaN은 0, int32 밖은 끝 값이다.
- **주의(UE와 같다)**: SingleResult 마지막 거름 탐색이 시간 부족으로 item을 하나도 보지 못하고 끝나면 고르기를 건너뛰어 여러 item이 남은 채 Success다.
- **시험 보강**: 중첩 context 준비, delegate 안 앞 질의 `AbortQuery`, 정리 중 `RunQuery` 거절, 파괴한 주인 `OwnerLost`, SingleResult 시간 부족, Registry별 template 캐시, RandomBest seed 여럿(두 item이 모두 나온다), 시험 context 등록 RAII. 저장 실패(`FailStorage`) 경로는 할당 실패 주입 접점이 없어 미룬다.

### 11.20 AI8a2 구현 반영(개정 46)

- **파일**: 생성기 에셋 `Ai/Eqs/Generators/`(여덟), 시험 노드 `Ai/Eqs/EnvQueryTestDistance.h`·`EnvQueryTestDot.h`(폴더 이름 `Tests`는 시험 소스로 보아 메타 스캔에서 빠지므로 쓰지 않는다), 실행 몸통 `Private/Eqs/EnvQueryGenerators.cpp`·`EnvQueryTestNodes.cpp`(실행 클래스는 cpp 안 — BT 표준 노드와 같다). enum `EnvTestDistanceMode`·`EnvTestDotMode`는 `EnvQueryTypes.h`.
- **값 struct 필드**: data provider 값 필드에는 `Units`를 붙이지 않는다(RMC3408 — 수 필드만). 단위는 설명 주석에 적는다.
- **ActorsOfClass `ProcessItems`**(UE 파생 hook)는 실행 클래스가 cpp 안이라 두지 않는다 — 파생 생성기는 자기 실행 생성기를 쓴다.
- **회전**: UE `RotateAngleAxis(deg, Up)`은 Z축 회전식(x' = c·x − s·y, y' = s·x + c·y)이고, 방향 안전 정규화는 World `component_checks::SafeNormal`(UE GetSafeNormal), Actor 앞 방향·위치는 BT 공간 도우미다.
- **Composite**: 자식 null·무효 item 형식은 무효 생성기(option이 빠진다), 형식이 다르면 만들기 오류(Error 이름은 두 형식).
- **IsAtLocation**: `useParametrizedRadius`·`parametrizedAcceptableRadius`를 더하고 실행 노드가 binding째 복사한다. 이동 시험 World(`MoveFixture`)에 AiSystem을 더했다(provider가 AiSystem을 쓴다).
- **시험**(`EqsGeneratorTests.cpp` 9개 + BT IsAtLocation 매개변수 반경 두 경우): CurrentLocation, SimpleGrid(점 차례·간격 0·넘침), OnCircle(기본 127점·점 수·호·offset·Z·방향 Warning·범위 밖), Donut(바퀴살·나선·간격·UE 호 비교·무효), Cone(기본·context 위치·clamp·거리 0 Error), ActorsOfClass(반경 경계·전체·클래스·파괴·Actor 아닌 클래스), Composite(같은 형식·다른 형식 오류·빈 것), Distance 넷, Dot(3D·2D·절대값).

### 11.21 AI8a2 리뷰 반영(개정 47)

- **임시 배열 할당 실패**: 생성기·시험 노드가 점·방향 목록에 더하지 못하면 `EnvQueryInstance::FailStorage`(공개 — Error 한 번 뒤 질의 `Failed`)로 알린다. 일부 점만으로 성공하지 않는다.
- **context 자기 준비**: 실행 context가 값을 내는 동안 같은 형식을 다시 준비하면 Error `Query [{Query}] context {Context} prepares itself` 뒤 거짓이다(UE는 끝없이 돈다).
- **Cone 오류 문구**에 질의 이름을 붙인다(`Query [{Query}]: Cone generator needs a positive aligned points distance`).
- **template 캐시 계약**: 에셋 Registry를 지우는 쪽은 먼저 `ClearTemplateCache`를 부른다(같은 주소의 새 Registry가 옛 template을 받지 않게).
- **시험 보강**: querier 회전(yaw 90)을 따르는 Cone·OnCircle 호(Rotation)·Donut 호(Rotation 중심 각)·Dot, TwoPoints 성공 방향(OnCircle·Donut), context 값 여럿(SimpleGrid 차례·Distance Average·Min), Dot item 회전(방향 item — fixture 생성기 `directions`), IsAtLocation 정적 binding·QueryParams(질의 밖 0). Pawn 없는 AiController의 IsAtLocation 갈래는 이동 fixture가 늘 Pawn을 두어 미룬다.

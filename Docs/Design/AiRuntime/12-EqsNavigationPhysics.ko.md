# AI 런타임 — 12. EQS 내비·물리(AI8b)

[목차](README.ko.md)

## 12. EQS 내비·물리(AI8b)

11장 EQS 핵심(AI8a) 위에 navmesh·물리 질의를 쓰는 생성기·시험을 더한다(11.13절 개요의 상세 — 개정 48). 구조와 기본값은 UE 5.8 `AI/Private/EnvironmentQuery/EnvQueryTraceHelpers.cpp`, `EnvQueryTypes.h`(`FEnvTraceData`·`FEnvOverlapData`), `Generators/EnvQueryGenerator_{ProjectedPoints,OnCircle,PathingGrid,PerceivedActors}.cpp`, `Tests/EnvQueryTest_{Project,Pathfinding,PathfindingBatch,Trace,Overlap,Volume}.cpp`, `Contexts/EnvQueryContext_NavigationData.cpp`를 따른다.

### 12.1 나눔

| 단계 | 내용 | 선행 |
|---|---|---|
| AI8b1 | 내비 — Navigation 접점 넷(Navigation 3.7절, 개정 83), 형식(12.2절), navigation 고르기·NavigationData context(12.3절), nav 도우미(12.4절), `ProjectedPoints` nav 투영·OnCircle nav trace, `PathingGrid`, 시험 Project(nav)·Pathfinding·PathfindingBatch | AI8a, NV |
| AI8b2 | 물리 — 물리 도우미(12.4절), `ProjectedPoints` 물리 투영·OnCircle 물리·NavigationOverLedges trace, Project(물리), Trace·Overlap·Volume 시험, World `Volume` 점 판정(12.7절), `PerceivedActors` | AI8b1, CR16, AI5 |

AI8b2는 AI8b1의 형식·도우미 틀을 그대로 쓴다(AID76).

### 12.2 형식(AI8b1)

`Ai/Eqs/EnvQueryTraceTypes.h`의 enum(ROCKS_ENUM, UE 값 순서):
- `EnvQueryTrace` — `None`, `Navigation`, `GeometryByChannel`, `GeometryByProfile`, `NavigationOverLedges`(UE `EEnvQueryTrace`).
- `EnvTraceShape` — `Line`, `Box`, `Sphere`, `Capsule`.
- `EnvOverlapShape` — `Box`, `Sphere`, `Capsule`.
- `EnvTestPathfinding` — `PathExist`, `PathCost`, `PathLength`.

**`EnvTraceData`**(ROCKS_STRUCT 값 struct, `Ai/Eqs/EnvTraceData.h` — UE `FEnvTraceData`). filter가 할당기를 받아 `EnvTraceData(Allocator&)`다.

| 필드 | 기본 | UE |
|---|---|---|
| `useNavigationFilter`·`navigationFilter`(`NavQueryFilter`) | 거짓 | `NavigationFilter` 클래스(None이면 navmesh 기본 filter — 8.14절 AID42와 같은 짝) |
| `projectDown`·`projectUp` | 1024 | 같음 |
| `extentX`·`extentY`·`extentZ` | 10 | 같음 |
| `postProjectionVerticalOffset` | 0 | 같음 |
| `traceChannel`(`CollisionChannel`) | Visibility | `TraceChannel`(TraceTypeQuery1 = Visibility) |
| `traceProfileName`(Name) | None | 같음 |
| `traceShape` | Line | 같음 |
| `traceMode` | None | 같음 |
| `traceComplex` | 거짓 | 같음 |
| `onlyBlockingHits` | 참 | 같음(UE도 trace에서 읽지 않는다 — 단일 trace는 막음만 본다) |

편집기 선택 제한 넷 `canTraceOnNavMesh`(참)·`canTraceOnGeometry`(참)·`canDisableTrace`(참)·`canProjectDown`(거짓)은 편집기 전용 필드다(`#if ROCKS_WITH_EDITOR_DATA`). 실행은 읽지 않는다(UE도 details customization만 읽는다). 소유 노드 생성자가 `SetGeometryOnly()`(GeometryByChannel, 내비 선택 끔, 끄기 끔)·`SetNavmeshOnly()`(Navigation, 물리 선택 끔, 끄기 끔)로 정한다(편집기 전용 필드는 편집기 빌드에서만 쓴다). UE `VersionNum`·`SerializedChannel`(옛 저장 변환)은 두지 않는다.

**`EnvOverlapData`**(ROCKS_STRUCT, `Ai/Eqs/EnvOverlapData.h` — UE `FEnvOverlapData`): `extentX/Y/Z` 10, `shapeOffset`(Vec3d) 0, `overlapChannel` WorldStatic, `overlapShape` Box, `onlyBlockingHits` 참, `overlapComplex` 거짓, `skipOverlapQuerier` 거짓.

실행 노드는 만들 때 trace 자료를 실행 사본 `EnvTraceRuntime`(Private — filter 사본, profile 이름 문자열, 값 그대로)으로 옮긴다. profile 이름은 template Name pool에서 문자열로 바꿔 둔다(World 질의 `QueryFilter::ByProfile`은 문자열을 받는다). filter 사본 할당 실패는 만들기 실패다.

### 12.3 navigation 고르기(AI8b1)

Rocks에는 UE `ANavigationData` Actor가 없다. navmesh는 agent 값(`NavAgentProperties`)으로 고른다(Navigation 4.6절 NV2e). 그래서 UE `FEQSHelpers::FindNavigationDataForQuery(QueryInstance, NavDataOverrideContext)`는 `FindEqsNavAgent(query, overrideContext) → Optional<NavAgentProperties>`(Private `EnvQueryTraceHelpers.h`)다(AID73):

1. World에 navigation system이 없으면 빈 값이다(UE null — 쓰는 쪽은 nav 일을 건너뛴다).
2. override context가 있으면 `PrepareContext(context, EnvQueryContextData&)`로 준비하고(값 수와 관계없이 자료를 본다) 자료의 `navigationData`가 있으면 그 값이다(UE `Cast<ANavigationData>` 후보). 없으면 Actor 값 차례로 nav agent(아래)인 첫 Actor의 값이다.
3. querier가 nav agent면 그 값이다.
4. 아니면 기본 `NavAgentProperties{}`다(UE `GetDefaultNavDataInstance` — Rocks는 크기 모름 규칙으로 고른다. 지원 agent가 여럿이면 Navigation이 World마다 한 번 Warning을 낸다).
5. 고른 값의 navmesh가 없으면(`NavigationSystem::HasNavMesh` 거짓 — Navigation ND55) 빈 값이다(UE `GetNavDataForProps` null — 개정 51). 쓰는 쪽은 nav 일을 건너뛴다(생성기 점은 그대로, Project·Pathfinding은 무동작).

nav agent(UE `INavAgentInterface`)는 Ai `FindActorNavAgent(World&, ObjectHandle) → Optional<NavAgentProperties>`가 푼다: Controller는 자기 Pawn으로 바꾸고(UE `AController::GetNavAgentPropertiesRef`), Pawn은 첫 이동 컴포넌트가 `NavMovementComponent`면 `NavAgentPropertiesForPaths()`다(UE `APawn` → `MovementComponent::GetNavAgentPropertiesRef`). 이동 컴포넌트가 없는 Pawn과 다른 Actor는 nav agent가 아니다(UE 기본 속성 — 크기 모름이라 3단계를 건너뛴다).

**`EnvQueryContextData::navigationData`**(`Optional<NavAgentProperties>`)를 더한다. context 캐시(11.5절)는 자료를 복사할 때 이 칸도 복사한다. `PrepareContext(context, EnvQueryContextData&)`는 `navigationData`가 있으면 값이 0개라도 참이고 "missing values" Info를 내지 않는다(개정 49 — NavigationData context는 값 없이 이 칸만 채운다, UE는 Actor 값 하나).

크기 모름 Warning을 한 번만 내는 상태는 navigation system(`NavigationWorldSubsystem`의 World마다 표지 — Navigation 4.6절)이 쥔다. EQS는 따로 두지 않는다.

**`EnvQueryContextNavigationData`**(ROCKS_STRUCT 표지, `EnvQueryContext` 파생 — UE `UEnvQueryContext_NavigationData`)와 실행 객체 **`EnvQueryNavigationDataRuntimeContext`**(공개, `Ai/Eqs/Contexts/` — 생성자가 `NavAgentProperties`를 받아 `ProvideContext`가 `navigationData`만 채운다)를 둔다. UE는 BP 파생이 `NavAgentProperties`를 정하고, Rocks는 쓰는 쪽이 표지 파생 struct를 만들고 그 값으로 이 실행 객체를 만드는 공장을 `RegisterEnvQueryContext`로 넣는다(11.5절 — 설정 값은 실행 객체가 갖는다). 표지 자체는 표에 없어 그대로 쓰면 template 만들 때 등록 안 된 context Error다(11.19절).

### 12.4 trace 도우미(AI8b1 nav·AI8b2 물리)

Private `Ai/Private/Eqs/EnvQueryTraceHelpers.h/.cpp`(namespace `eqs_trace` — UE `FEQSHelpers`). 점 목록은 `Array<NavLocation>`, 모드는 `EqsTraceMode{Keep, Discard}`(UE `ETraceMode`). 지우기는 차례를 지킨다(UE 뒤에서 앞 `RemoveAt`·`StableRemoveIf`와 같은 결과). 임시 배열 할당 실패는 `EnvQueryInstance::FailStorage`다(11.21절).

nav(AI8b1):
- **`RunNavRaycasts(query, agent, trace, source, points, mode = Keep)`**(UE `RunNavRaycasts` — `BatchRaycast`): 점마다 `NavigationSystem::Raycast(source, point, agent, filter)`. 결과가 Success이고 `startNotNavigable`이 거짓이며 hit면 점 = (hitLocation, hitPoly). 그 밖(막히지 않음·시작 다각형 없음·질의 실패)은 hit 없음이다 — 점은 끝점 그대로(UE `HitLocation` 초기값 RayEnd, poly ref 없음)이고 Discard면 뺀다. UE `BatchRaycast`는 시작 다각형이 없으면 hit 없음이다(단일 `NavMeshRaycast`의 시간 0 막힘과 다르다 — Navigation ND51의 표지로 가른다).
- **`RunNavProjection(query, agent, trace, points, mode = Discard)`**(UE `RunNavProjection`): `projectDown ≠ projectUp`이면 점을 (0, 0, (projectUp − projectDown) / 2)만큼 옮겨 질의하고, 범위는 (extentX, extentX, (projectDown + projectUp) / 2)다. `NavigationSystem::BatchProjectPoints`(Navigation ND52)로 한 번에 투영하고 성공한 점 = 결과 + (0, 0, postProjectionVerticalOffset)이다. Discard면 실패한 점을 뺀다(Keep이면 그대로). 질의 실패(NotReady·InvalidArgument)는 투영하지 않은 것과 같다(Navigation이 원인을 남긴다).
- filter는 trace 자료의 filter(쓰면) 또는 null(navmesh 기본)이다.

물리(AI8b2):
- profile 확인(개정 49): GeometryByProfile은 도우미마다 먼저 `World::CollisionProfiles()`에서 profile을 찾는다. 없으면 Error `Query [{Query}]: trace profile {Profile} is not in the collision profile table` 뒤 모든 점을 hit 없음으로 다룬다(Keep이면 그대로, Discard면 모두 빠진다). UE `FBatchTrace`는 찾기 실패를 보지 않고 초기화되지 않은 채널로 질의한다(정의되지 않은 동작 — 차이 10).
- 질의 filter: GeometryByProfile은 `QueryFilter::ByProfile(profile)`, 그 밖은 `QueryFilter::ByChannel(traceChannel)`(응답 모두 Block — UE `FCollisionResponseParams` 기본). 매개변수 `traceComplex`, 무시 Actor 목록(UE `AddIgnoredActors`).
- 한 번의 trace(UE `FBatchTrace::Run*Trace`): Line은 `LineTraceFirst`, Sphere는 `ShapeTraceFirst`(구 extentX, 회전 없음), Capsule은 (반경 extentX, 반 높이 extentZ), Box는 반 크기 (extentX, extentY, extentZ)·회전 = (end − start) 방향 Rotator의 quaternion(UE `FQuat((End - Start).Rotation())`). hit 위치는 `hit.location`이다(UE `OutHit.Location`).
- **`RunPhysRaycasts(query, trace, source, points, ignored, mode = Keep)`**: 점마다 source → 점, hit면 점 = hit 위치(poly ref 없음), 아니면 Discard면 뺀다.
- **`RunPhysProjection(query, trace, points, mode = Discard)`**: 점마다 (점 + (0,0,projectUp)) → (점 − (0,0,projectDown)), hit면 점 = hit 위치 + (0,0,postProjectionVerticalOffset). hit 표 판(`Array<uint8>& hits` — Keep, Project 시험용)도 둔다(UE 오버로드 둘).
- **`RunRaycastsOnNavHitOnlyWalls(query, agent, trace, source, points, ignored, mode)`**(UE): nav raycast가 막힌 점은 (막힌 자리 → 원래 끝점) 물리 trace 후보, 막히지 않은 점은 nav 결과(끝점) 그대로 남긴다. 후보마다 물리 trace를 해 hit면 hit 위치, 아니면 Keep일 때 끝점의 Z를 막힌 자리 Z로 바꾼 점을 넣는다(UE `DoMultiSourceMultiDestinations2D` — trace 자체는 원래 끝점으로 한다). 결과 차례는 nav 통과 점 뒤에 후보 점이다(UE).

### 12.5 생성기(AI8b1·AI8b2)

**`EnvQueryGeneratorProjectedPoints`**(AI8b1 nav, AI8b2 물리): 필드 `projectionData`(`EnvTraceData` — 기본 traceMode Navigation, `canProjectDown` 참, `canDisableTrace` 참, extentX 0 — UE 생성자)와 `navDataOverrideContext`(Guid, 빈 값 = 없음). 실행 기반의 `ProjectAndFilterNavPoints`(UE):
- Navigation: `FindEqsNavAgent(query, navDataOverrideContext)`가 있으면 `RunNavProjection(..., Discard)`.
- GeometryByChannel·GeometryByProfile: `RunPhysProjection(..., Discard)`.
- None·NavigationOverLedges: 그대로.
UE `bHasNavLocations`(option 표지)는 읽는 곳이 없어 두지 않는다. 파생 CurrentLocation·SimpleGrid·Donut·Cone·OnCircle이 모두 이 투영을 거친다. navigation system이 없는 World(AI8a 시험)는 결과가 그대로다. navigation이 있는 World에서는 AI8b부터 이 생성기들의 결과가 기본으로 navmesh에 투영되고 투영 못 한 점은 빠진다(UE와 같다 — 11.10절에도 적는다).

**OnCircle**(AI8b1·AI8b2): 필드 `traceData`(기본 Navigation, `canProjectDown` 거짓, `canDisableTrace` 참 — UE). 원마다 후보 점을 만든 뒤(11.10절) 원 중심(`center` + Z offset)에서 traceMode로 거른다(UE `GenerateItemsForCircle`): Navigation → `RunNavRaycasts(Keep)`(agent는 override 없이 고른다), Geometry → `RunPhysRaycasts(Keep, ignoreAnyContextActorsWhenGeneratingCircle면 중심 context Actor 무시)`, NavigationOverLedges → `RunRaycastsOnNavHitOnlyWalls(Keep)`, None → 그대로. 그다음 `ProjectAndFilterNavPoints`·`StoreNavPoints`다. AI8a의 OnCircle golden은 navigation 없는 World라 그대로다(11.17절 메모를 닫는다).

**`EnvQueryGeneratorPathingGrid`**(AI8b1, SimpleGrid 파생 — UE): 생성자가 `projectionData.SetNavmeshOnly()`, `gridSize` 1000, `spaceBetween` 100. 필드 `pathToItem`(bool provider, 참 — UE도 묶기만 하고 쓰지 않는다), `useNavigationFilter`·`navigationFilter`, `scanRangeMultiplier`(float provider, 1.5). `ProjectAndFilterNavPoints`:
1. 부모(nav 투영, Discard).
2. agent = `FindEqsNavAgent(query, 빈 override)`(UE `FindNavigationDataForQuery(QueryInstance)` — PathingGrid는 override를 넘기지 않는다). 없으면 끝.
3. context = `generateAround` 값들. 투영 범위 = (extentX, extentX, (projectDown + projectUp) / 2).
4. context마다(점이 남아 있는 동안): 최대 경로 거리 = √(점들과 context 거리 제곱의 최댓값) × multiplier. `NavigationSystem::SearchPathingDistance(context, 거리, agent, filter)`(Navigation ND54). 점을 뒤에서 앞으로: 점 poly가 검색 결과에 있으면 남긴다. 없고 poly가 유효하면 `ProjectPointMulti((x, y, context.z), 범위, z − projectDown, z + projectUp)`(Navigation ND53)의 결과 중 검색 결과에 있는 첫 위치로 바꾸고 Z에 postProjectionVerticalOffset을 더한다. 그래도 없으면 뺀다.
filter 사본 실패는 UE "can't obtain navigation filter" Error와 같은 자리다(만들 때 실패하므로 실행에는 없다).

**`EnvQueryGeneratorPerceivedActors`**(AI8b2, item 형식 Actor — UE): 필드 `allowedActorClass`(Guid, 빈 값 = 모두), `searchRadius`(float provider, −1), `listenerContext`(Guid, Querier), `senseToUse`(Name, None = 모든 감각 — UE `TSubclassOf<UAISense>`, 감각 형식 이름 9.9절), `includeKnownActors`(참). 감각 이름은 template Name pool이라 만들 때 문자열로 바꿔 두고, 실행 때 `AiPerceptionSystem::SenseIdOf(StringView)`로 찾는다(개정 49 — perception 쪽 Name pool과 다를 수 있다). 찾지 못하면 Error `Query [{Query}]: perceived actors sense {Sense} is not registered` 뒤 item을 내지 않는다. perception system이 없는 World도 같은 Error다. 생성:
- listener context의 Actor마다 `IAiPerceptionListener`면 그것, 아니면 Pawn인 listener의 Controller가 listener면 그것(UE는 querier를 Pawn으로 본다 — 차이 5). 둘 다 아니면 Error `Query [{Query}]: perceived actors listener {Actor} is not a perception listener` 뒤 건너뛴다. perception component가 없으면 Error `... listener {Actor} has no perception component`.
- `includeKnownActors`면 `KnownPerceivedActors(sense)`, 아니면 `CurrentlyPerceivedActors(sense)`. 대상마다 살아 있고, 반경이 0 이하이거나 listener Actor 위치와 거리 제곱 < 반경²이고, 클래스가 맞으면 모은다.
- 모은 목록을 handle 값 순으로 정렬하고 중복을 뺀 뒤 item으로 더한다(UE 포인터 순 정렬 — 차이 5).

### 12.6 시험(AI8b1·AI8b2)

모든 시험의 item 형식은 VectorBase다(UE).

**`EnvQueryTestProject`**(Medium, bool): `projectionData`(Navigation, `canProjectDown` 참, `canDisableTrace` 거짓, extentX 0). Navigation(AI8b1): agent(override 없음)가 없으면 아무것도 하지 않는다. 유효한 item마다 위치 + 수직 offset(12.4절과 같음)을 `BatchProjectPoints`, 범위는 12.4절과 같다. 투영 항목마다 item 번호를 함께 두고, item iterator가 보는 item의 번호로 항목을 찾아 그 결과를 점수(bool `projected`, 바라는 값 boolValue)로 쓰고(개정 49 — UE는 항목 0부터 iterator와 함께 세어 시간 조각 둘째 단계부터 다른 item의 결과를 쓴다, 차이 9), item 형식이 Point(파생 포함)이면 성공한 item 값을 결과 + (0,0,postProjectionVerticalOffset)으로 바꾼다(UE `SetItemNavLocation` — Actor item은 검사만). Geometry(AI8b2): hit 표 판 `RunPhysProjection`, hit이면 같게 바꾼다. 질의 실패는 모든 item 투영 실패다.

**`EnvQueryTestPathfinding`**(High, AI8b1): 필드 `testMode`(PathExist), `context`(Querier), `pathFromContext`(bool provider, 참), `skipUnreachable`(bool provider, 참), `useNavigationFilter`·`navigationFilter`, `navDataOverrideContext`. 생성자는 bool 시험(SetWorkOnBoolValues)·`floatValueMin`·`floatValueMax` 1000이다. 실행 시험을 만들 때 testMode가 PathExist가 아니면 float 시험으로 본다: filterType이 Match면 Range로, PathExist면 Match로 맞춘 실행 사본을 만든다(UE `SetWorkOnFloatValues(TestMode != PathExist)` — UE는 PostLoad·편집 때 에셋을 고치고 Rocks는 실행 사본만 고친다). 실행:
- navigation system·agent(`FindEqsNavAgent(query, override)`)·context 위치가 없으면 아무것도 하지 않는다.
- 경로 질의는 `NavPathQuery{from, to, filter, allowPartialPaths = false}`다. pathFromContext면 context → item, 아니면 item → context(UE `TestPathTo`·`TestPathFrom` — 이름과 반대 방향인 UE 그대로).
- PathExist: item·context마다 `FindPath` 결과가 Success면 참(UE `TestPathSync` — Rocks는 계층 질의가 없어 같은 결과의 경로 찾기다, 8.14절).
- PathCost·PathLength: Success면 `path.cost`·`path.Length()`, 아니면 `EnvQueryBigNumber`. skipUnreachable이고 값 ≥ `EnvQueryBigNumber`면 item을 Failed로 강제한다.

**`EnvQueryTestPathfindingBatch`**(Pathfinding 파생, AI8b1): `scanRangeMultiplier`(float provider, 1.5). 실행(UE):
1. 유효한 item 위치를 모으며 context마다 거리 제곱 최댓값을 잰다. `BatchProjectPoints(점들, navmesh 기본 범위)`(Navigation ND52 — 범위 인자 없음이 agent 기본 범위다).
2. context마다 `SearchPathingDistance(context, √최댓값 × multiplier, agent, filter)`.
3. iterator(시간 제한 무시 — UE `IgnoreTimeLimit`) 차례로: PathExist는 투영 poly가 그 context 검색 결과에 있는지, PathCost는 그 node의 `distance`, PathLength는 node `distance` + |node 위치 − 투영 위치|, 없으면 `EnvQueryBigNumber`(skipUnreachable면 Failed).
UE는 pathFromContext가 거짓이면 filter backtracking을 켠다. Rocks navmesh는 backtracking이 없어 한 방향 link를 늘 context에서 나가는 방향으로 본다(차이 4 — Navigation 4장 17번 미룸).

**`EnvQueryTestTrace`**(High, bool, AI8b2): `traceData`(SetGeometryOnly), `traceFromContext`(bool provider, 거짓), `itemHeightOffset`·`contextHeightOffset`(float provider, 0), `context`(Querier). 실행(UE `RunTraces`):
- context 위치가 없으면 아무것도 하지 않는다. context Actor를 무시 목록에 넣는다.
- GeometryByProfile은 World profile 표에 없으면 Error `Query [{Query}]: trace profile {Profile} is not in the collision profile table; the trace test fails` 뒤 모든 item을 (값 = !바라는 값)으로 점수 매긴다(UE). GeometryByChannel은 traceChannel, 그 밖(Navigation 등)은 WorldStatic 채널이다(UE 기본).
- context 위치 Z += contextHeightOffset, item 위치 Z += itemHeightOffset, item Actor를 그 item만 무시에 더한다.
- context마다 traceFromContext면 context → item, 아니면 item → context로 `LineTraceTest`/`ShapeTraceTest`(모양은 12.4절, 막음만)이고 값은 hit 여부다.

**`EnvQueryTestOverlap`**(High, bool, AI8b2): `overlapData`. 모양 Box(반 크기 extent)·Sphere(extentX)·Capsule(extentX, extentZ). `skipOverlapQuerier`면 Querier Actor를 무시한다. item마다 item Actor도 무시에 더해 (item 위치 + shapeOffset, 회전 없음)에서 onlyBlockingHits면 `OverlapBlocking`, 아니면 `OverlapAny`(채널 overlapChannel, 응답 모두 Block, `overlapComplex`)이고 값은 hit 여부다.

**`EnvQueryTestVolume`**(bool, AI8b2): `volumeContext`(Guid, 빈 값 = 없음), `volumeClass`(Guid — Volume 파생 형식, 빈 값 = 없음), `doComplexVolumeTest`(거짓), `skipTestIfNoVolumes`(거짓). 비용은 volumeContext가 있으면 Medium, 없으면 High다(UE PostEditChange — Rocks는 만들 때 정한다). 실행(UE):
- volumeContext가 있으면 그 Actor 중 `Volume` 파생, 없고 volumeClass가 있으면 World의 그 형식 Actor(파괴 대기 제외, World Actor 차례)를 모은다. 각 Volume의 bounds 상자를 미리 둔다(12.7절).
- Volume이 하나라도 있거나 (skipTestIfNoVolumes 거짓이고 바라는 값 참)일 때만 돈다: item 위치가 어느 bounds 상자 안(경계 제외 — UE `FBox::IsInside`의 엄격 부등호)이고 (complex가 아니거나 `EncompassesPoint`)면 참.

**만들기 검사**(개정 49 — 11.19절 `CheckActorClass`·`CheckContextType`와 같다): `volumeClass`는 Volume 파생, `allowedActorClass`는 Actor 파생, `listenerContext`·`volumeContext`·`navDataOverrideContext`·Trace `context`·Pathfinding `context`는 등록된 context 형식이어야 한다(빈 값은 없음). 아니면 template 만들기 오류다.

### 12.7 World `Volume` 점 판정(AI8b2)

`Volume`(World)에 더한다(UE `AVolume::GetBounds`·`EncompassesPoint`):
- `Optional<Box3d> VolumeBounds() const` — 뿌리 컴포넌트가 `ShapeComponent`면 그 `Bounds()` 상자, 아니면 비었다.
- `bool EncompassesPoint(const Vec3d& point, double sphereRadius = 0.0, double* outDistance = nullptr) const` — 뿌리 `ShapeComponent::TryDistanceToShape(point)`가 sphereRadius 이하이면 참(outDistance에 거리). 뿌리 형상이 없으면 Warning `Volume {Actor} has no shape component; EncompassesPoint is false`(Actor마다 한 번) 뒤 거짓(UE "No BrushComponent" Warning). 거리 오류(비유한)는 거짓.
UE는 brush 충돌(physics)로 재고 Rocks는 형상 거리다(EngineRuntime 28.3절 — 같은 판정, 차이 7).

### 12.8 결정

| 번호 | 결정 | 이유 |
|---|---|---|
| AID73 | EQS의 navigation data는 agent 값이다. 고르기는 `FindEqsNavAgent`, NavigationData context는 context 자료의 `navigationData` 칸을 채운다(12.3절) | Rocks에는 navigation data Actor가 없고 navmesh를 agent 값으로 고른다 |
| AID74 | batch 투영·여러 높이 투영·경로 거리 검색은 `NavigationSystem` virtual로 더한다(Navigation ND52–ND54) | Ai는 Detour를 모른다(World 접점만 안다 — 6장 AID62와 같은 경계) |
| AID75 | 경로 거리 검색 결과는 UE node pool과 같은 집합(닿은 node 포함)이고, 펼치지 않은 node의 거리는 거절된 가장 작은 거리다(Navigation ND54) | UE `HasPath` 판정을 지키면서 UE의 0 비용 결함을 따르지 않는다 |
| AID76 | AI8b를 AI8b1(내비)·AI8b2(물리·Volume·PerceivedActors)로 나눈다 | 선행(NV·CR16·AI5)과 시험 장면이 다르다 |
| AID77 | nav agent 풀기는 Ai 공개 함수(`FindActorNavAgent` — `Ai/ActorNavAgent.h`)이고 World에 새 interface를 두지 않는다 | Pawn·Controller 두 경우뿐이고 `PathFollowingComponent::AgentProperties`와 같은 원천(NavMovementComponent)이다. 쓰는 곳이 늘면 World 접점으로 올린다 |
| AID78 | 뜻이 분명한 UE 결함(12.9절 차이 2·5·9·10)은 따르지 않고 차이로 적는다(개정 49) | 결함을 옮기면 같은 결과가 아니라 같은 오작동이다. 애매한 동작은 UE를 따른다 |

### 12.9 UE와 다른 점

| 번호 | UE | Rocks | 이유 |
|---|---|---|---|
| 1 | NavigationData context가 navigation data Actor를 낸다 | `navigationData` 칸(Actor 값 없음) | AID73 |
| 2 | override context의 Actor가 navigation data가 아니면 querier의 agent를 본다 | 그 Actor의 agent를 본다 | UE 주석("Check if this actor use a NavData")의 뜻 — UE 결함 |
| 3 | 경로 거리 검색: 펼치지 않은 node는 비용·길이 0, 길이는 pool 차례로 계산(부모가 뒤면 0), 시작 다각형이 없으면 지난 질의 pool이 남는다 | 펼치지 않은 node는 거절된 거리, 거리는 부모 사슬 그대로, 시작이 없으면 빈 결과 | AID75 |
| 4 | PathfindingBatch item → context는 filter backtracking | backtracking 없음(한 방향 link는 정방향) | Navigation backtracking 미룸(Navigation 4장 17번) |
| 5 | PerceivedActors: Pawn listener는 querier의 Controller, 포인터 순 정렬 | listener의 Controller, handle 순 | UE 결함, 결정적 차례 |
| 6 | `FEnvTraceData` 판 번호·옛 채널, option `bHasNavLocations` | 없음 | 하위 호환 없음, 읽는 곳 없음 |
| 7 | Volume 점 판정은 brush 충돌 | 뿌리 형상 거리 | Rocks에 brush가 없다 |
| 8 | 여러 높이 투영이 off-mesh link 다각형에도 점을 낸다 | 지면 다각형만 | UE도 2차원 확인(ensure)에 걸리는 점이다(Navigation ND53) |
| 9 | Project 시험이 투영 항목을 iterator와 같이 0부터 센다(시간 조각 둘째 단계부터 어긋남) | item 번호로 찾는다 | UE 결함 |
| 10 | 물리 도우미가 profile 찾기 실패를 보지 않는다(초기화 안 된 채널) | Error 뒤 hit 없음 | 정의되지 않은 동작, 조용한 실패 금지 |
| 11 | Volume 시험 비용은 생성자 Medium, 편집 hook에서만 context 유무로 바뀐다(편집 안 한 에셋은 Medium) | 만들 때 context가 없으면 High | 편집 hook에 기대지 않는 같은 뜻 |

차이 2·5·9·10은 UE 결함을 따르지 않는 선택이다(AID78 — 결함이 분명하고 UE 주석·뜻이 수정 쪽이다).

### 12.10 시험

AI8b1(Ai `Tests/EqsNavigationTests.cpp`, navmesh 바닥 장면 — `BtMoveTestSupport.h`의 바닥·NavMeshBoundsVolume을 쓰고 섬 두 개·장애물 상자를 더한다):
- **ProjectedPoints nav 투영**: 바닥 밖 점은 빠짐, postProjectionVerticalOffset, projectDown ≠ projectUp의 질의 중심 offset(위쪽 바닥만 잡히는 높이), traceMode None은 그대로, override context로 고른 agent.
- **OnCircle nav trace**: 장애물에 막힌 점이 막힌 자리로, 막히지 않은 점은 그대로, 중심이 navmesh 밖이면 그대로(ND51 표지), None 그대로.
- **PathingGrid**: 다른 섬 점 빠짐, multiplier가 짧아 빠지는 점, 위층 다리 아래 점의 여러 높이 투영 바꿈.
- **Pathfinding**: PathExist(같은 섬·다른 섬, 방향 두 가지), PathCost·PathLength 값 golden(직선 길이), skipUnreachable(Failed·점수 0), float 실행 사본 filterType, NavigationData context로 고른 agent.
- **PathfindingBatch**: Pathfinding과 같은 장면의 PathExist 일치, PathLength golden(node 거리 + 마지막 구간), 투영 실패 item BigNumber.
- **Project(nav)**: Point item 값 바뀜·offset, Actor item 검사만, 바닥 밖 item 실패.
- **고르기**: `FindEqsNavAgent` — querier Pawn·Controller·이동 없는 Actor, override Actor, NavigationData context(고른 agent, "missing values" Info 0건), navigation 없음.
- **개정 49 보강**: PathingGrid context 둘(두 번째 context가 빼는 점), Project 시간 조각(정한 시계로 둘째 단계 item이 자기 결과를 받음), batch 투영의 filter 거름.
- Navigation 시험(`Navigation/Tests/NavEqsQueryTests.cpp`)은 Navigation 3.7.3절이다.

AI8b2(Ai `Tests/EqsPhysicsTests.cpp`, 물리 바닥·벽 장면):
- **물리 투영**: hit 위치 + offset, 놓친 점 Discard, Project(물리) Keep 표.
- **OnCircle 물리·OverLedges**: 벽에 막힌 점, 무시 context Actor, nav 막힘 뒤 물리 hit 없음 → 끝점 Z 바꿈.
- **Trace**: 모양 넷, 방향 두 가지, 높이 offset, context·item Actor 무시, 모르는 profile Error와 점수.
- **Overlap**: 모양 셋, onlyBlockingHits(겹침만 있는 물체), skipOverlapQuerier, shapeOffset.
- **Volume**: context·class 두 원천, bounds만·complex(회전한 상자), 볼륨 없음 네 경우(skip·바라는 값 조합).
- **PerceivedActors**: known·current, 반경(경계 제외), 클래스, 감각 이름, Pawn listener의 Controller, 둘이 같은 대상 중복 제거, listener 아님 Error.
- **World Volume**: `VolumeBounds`·`EncompassesPoint`(형상 없음 Warning 한 번).
- **개정 49 보강**: OverLedges 결과 차례(nav 통과 점 → 후보), Box 물리 투영의 회전(아래 방향), 도우미 profile 실패 Error와 Discard, Volume 경계 점(제외), 다른 Name pool의 같은 감각 이름, 모르는 감각 Error.

### 12.11 AI8b1 구현 반영(개정 50)

- **형식·노드 파일**: `Ai/Eqs/EnvQueryTraceTypes.h`(enum 넷), `EnvTraceData.h`·`EnvOverlapData.h`, `Contexts/EnvQueryContextNavigationData.h`·`EnvQueryNavigationDataRuntimeContext.h`, `Generators/EnvQueryGeneratorPathingGrid.h`(SimpleGrid 파생 — SimpleGrid는 final을 뗐다), `EnvQueryTestProject.h`·`EnvQueryTestPathfinding.h`(PathfindingBatch가 파생)·`EnvQueryTestPathfindingBatch.h`. 실행 몫은 Private `Eqs/EnvQueryTraceHelpers.h/.cpp`(`eqs_trace` — `EnvTraceRuntime`, `FindEqsNavAgent`, `RunNavRaycasts`, `RunNavProjection`, `EnvTraceData::SetGeometryOnly`·`SetNavmeshOnly`), `EnvQueryGenerators.cpp`(투영 기반·PathingGrid·OnCircle trace), `EnvQueryNavTestNodes.cpp`(시험 셋).
- **투영 복사**: 투영 생성기 다섯(CurrentLocation·SimpleGrid·OnCircle·Donut·Cone)과 PathingGrid는 `MakeEqsProjectedGenerator`로 `navDataOverrideContext` 형식 검사와 `projectionData` 실행 사본을 만든다. 실행 기반 `ProjectAndFilterNavPoints`는 virtual이다(PathingGrid가 부모 투영 뒤 거른다).
- **값 종류 hook**: `EnvQueryTest::ResolveValueKind(filterType, scoringEquation)`(public virtual, 기본 그대로)를 template 만들기가 거르기 설정 복사 뒤 부른다. Pathfinding은 PathExist면 Match·Constant, 아니면 Match일 때 Range다(UE `SetWorkOnFloatValues`).
- **item 대응**: Project·PathfindingBatch는 유효 item(discarded 아님)의 번호 배열을 투영 항목과 같이 두고, iterator 번호로 앞으로만 가는 cursor를 써서 찾는다(12.6절 개정 49).
- **거리 0**: 모든 점·item이 context 자리면 경로 거리 검색 거리가 0이다. UE는 0으로 부르고(ensure) 시작 다각형만 본다. Rocks 검색은 0을 받지 않아 `1.0e-3` cm로 부른다(같은 결과). 검색이 실패하면(NotReady·InvalidArgument) 거르지 않고 돌아가고, OutOfMemory는 `FailStorage`다.
- **물리 몫**: Geometry·NavigationOverLedges trace와 물리 투영은 AI8b2가 더한다 — 그 전까지 그 모드는 None과 같다(설정만 옮긴다).
- **시험**: `EqsTestSupport.h`의 `EqsWorld(bool navigation)`이 `NavigationWorldSubsystem`을 더한다. `Ai/Tests/EqsNavigationTests.cpp` 6개(Eqs_ProjectedPointsNavProjection·OnCircleNavTrace·PathingGrid·PathfindingTest·PathfindingBatchTest·ProjectTestNavigation) — 장면은 바닥·섬·장애물 상자와 NavMeshBoundsVolume이다. PathfindingBatch PathLength는 portal 가운데를 잇는 거리라 직선(1000) 이상·1600 이하 범위로 본다. `FindEqsNavAgent` 단위 시험 대신 NavigationData context를 쓴 Pathfinding 결과와 "missing values" Info 0건을 본다(Private 함수는 시험이 부르지 않는다). PathingGrid context 둘·Project 시간 조각·batch 투영 filter 시험은 AI8b2에서 물리 장면과 같이 더한다.

### 12.12 AI8b1 리뷰 반영(개정 51)

- **navmesh 없는 World**: `FindEqsNavAgent`가 고른 agent의 navmesh가 없으면 빈 값이다(12.3절 5단계 — Navigation ND55 `HasNavMesh`). 전에는 bounds volume이 없는 World에서 투영이 NotReady로 모든 점을 버렸다.
- **실패 원인**: navmesh 질의 실패는 `ReportEqsNavQuery`가 할당 실패면 `FailStorage`, 그 밖이면 Warning `Query [{Query}]: navmesh {Step} failed ({Error})`로 알린다(batch 투영·여러 높이 투영·경로 거리 검색). PathingGrid 여러 높이 투영의 할당 실패도 저장 실패다.
- **펼치지 않은 node 위치**: 거절 거리를 낸 시도의 portal 가운데다(Navigation 3.7.2절 개정 86 — 거리와 위치가 같은 시도에서 온다).
- **시험 보강**: `Eqs_NavigationWithoutNavMesh`(생성기 점 유지·Project·Pathfinding 무동작·Navigation Warning 0), `Eqs_NavigationDataContextChoosesAgent`(경로 질의 agent를 적는 시험 navigation `RecordingEqsNavigation` — querier 기본값과 context 값이 다르게 넘어감), `Eqs_PathfindingValuesMatchNavigation`(Pathfinding·PathfindingBatch의 PathCost·PathLength 값을 Navigation 공개 질의로 다시 계산해 대조 — Score 목적은 닿지 않는 item도 남긴다, UE), Navigation 시험의 펼치지 않은 node 규칙 대조(Detour 이웃 portal로 가장 작은 거절 거리·그 위치). `EqsWorld`는 추가 subsystem 목록을 받는다.
- PathingGrid 여러 높이 다시 투영 갈래는 층 사이 경사로가 있는 장면이 필요해 AI 시험으로 지나지 않는다 — Navigation `ProjectPointMulti` 시험과 코드 리뷰로 본다.

### 12.13 AI8b2 구현 반영(개정 52)

- **물리 도우미**(`EnvQueryTraceHelpers`): `CheckEqsTraceProfile`(profile 없으면 Error 뒤 hit 없음), `RunEqsShapeTrace`(filter를 받는 낮은 단계 — Trace 시험도 쓴다), `RunEqsPhysTrace`, `RunPhysRaycasts`, `RunPhysProjection`(hit 표 판 포함), `RunRaycastsOnNavHitOnlyWalls`.
- **연결**: ProjectedPoints Geometry 투영(Discard), OnCircle Geometry·NavigationOverLedges trace(중심 context Actor 무시 — `ignoreAnyContextActorsWhenGeneratingCircle`), Project 시험 Geometry 갈래(hit 표 — item 번호 대응).
- **새 노드**: `EnvQueryTestTrace`·`EnvQueryTestOverlap`·`EnvQueryTestVolume`(`EnvQueryPhysicsTestNodes.cpp`), `EnvQueryGeneratorPerceivedActors`(`EnvQueryPerceptionGenerators.cpp` — 감각 이름은 문자열로 두고 `SenseIdOf(StringView)` → `SenseNameOf`로 World pool Name을 얻는다).
- **만들기 검사**: `EnvQueryBuildContext::CheckDerivedClass(type, base, field)`를 더했다(Volume 형식). PerceivedActors `allowedActorClass`는 `CheckActorClass`다.
- **World `Volume`**: `VolumeBounds()`·`EncompassesPoint(point, sphereRadius, outDistance)`(`World/Private/Volume.cpp` — 뿌리 `ShapeComponent`, 형상 없음 Warning은 Actor마다 한 번).
- **시험**(`Ai/Tests/EqsPhysicsTests.cpp` 6개): 물리 장면은 `PhysicsWorldSubsystem`과 Static·Visibility/WorldStatic Block 상자, 질의 전 3 frame. Eqs_GeometryProjection(투영·offset·Discard·모르는 profile Error·Project Keep), Eqs_OnCircleGeometryTrace(Line·Sphere), Eqs_TraceTest(모양 넷 × 방향 둘, 높이 offset, 모르는 profile), Eqs_OverlapTest(모양 셋, shapeOffset), Eqs_VolumeTest(45도 PhysicsVolume — bounds만·형상, Volume 없음 세 조합), Eqs_PerceivedActors(hearing 소음 Pawn 둘 — 전체·반경·감각 이름·모르는 감각·Pawn querier·클래스·listener 아님).
- 미룬 시험: PathingGrid context 둘·Project 시간 조각은 정한 시계 시간 조각 장면과 함께 AI8c 전에 더한다(12.14절에서 더했다).

### 12.14 AI8b2 리뷰 반영(개정 53)

- **World `Volume`**: `VolumeBounds()`도 형상이 없으면 Actor마다 한 번 Warning이다(같은 표지 — bounds만 보는 Volume 시험이 조용히 Volume을 빼지 않게). `EncompassesPoint`는 거리 오류면 `outDistance`에 −1을 쓴다(UE).
- **시험 보강**: `Eqs_OnCircleOverLedges`(navmesh 장면 + 물리 벽 — nav 통과 점 먼저, 물리로 열린 후보는 끝점·막힌 자리 높이, 벽 앞 후보), `Eqs_OnCircleIgnoresContextActors`(충돌 상자 querier — 무시 끄면 Sphere trace가 시작에서 막힘), `Eqs_TraceShapesUseExtents`(벽 옆을 지나는 trace로 Sphere x·Capsule x·Box y가 결과를 바꿈), `Eqs_OverlapAnyAndQuerier`(겹침 응답 상자 Any/Blocking, querier 상자 skipOverlapQuerier), `Eqs_VolumeFromContext`(context Actor 원천), PerceivedActors 클래스 양성(Pawn)·더한 차례 handle 순, Geometry 투영 개수·높이(Box는 extentX를 10으로 — ProjectedPoints 기본 0이면 Rocks WorldCollision은 거의 0 형상을 선 trace로 다룬다), 닿지 않는 item의 시험 값(강제 Failed의 `EnvQuerySkippedItemValue`), `Eqs_PathingGridTwoContexts`(context 둘 교집합), `Eqs_ProjectTestTimeSliced`(단계 시간 1.5초·시계 1초 — 둘째 단계 item이 자기 결과).
- **시험 환경**: navmesh 시험 장면은 `PhysicsWorldSubsystem`도 둔다. 시험 World의 collision profile 표가 비어 NavMeshBoundsVolume의 NoCollision profile이 풀리지 않으므로 시험이 bounds 상자 충돌을 직접 끈다(실제 프로젝트는 profile 표로 끈다).
- 아는 profile의 GeometryByProfile 성공 경로는 시험 World profile 표가 비어 시험하지 않는다(모르는 profile Error만).

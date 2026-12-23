# 1. 범위·UE 대조

## 1.1 범위

이 문서가 정하는 것:

1. 스트리밍 레벨의 설정·격자·월드 층·Actor 칸(2장).
2. 저장 때 Actor 기술자 표(2.5절)와 쿠킹 때 셀 나누기(3장).
3. 게임 World에서 셀을 읽고 편입하고 내리는 런타임(4장).
4. 스트리밍 소스의 데이터 모양과 제공자 계약(2.6절 — `StreamingSourceComponent` 구현은 Components CM11).
5. 레벨 인스턴스를 바깥 셀에 굽는 자리(3.8절 — Prefab PF9d).

넣지 않는 것(5.2절에 까닭):

- HLOD 생성·표시(CR36·CM19). 셀 모델에 HLOD 칸 자리만 둔다(3.6절 `hlod`).
- 편집기의 Actor당 파일 저장, 편집기 부분 로드(UE loading region), 층 미리보기, 셀 잠금(EIP 10.2절 P2).
- External data layer·content bundle(게임 기능 플러그인 몫).
- 서버 스트리밍(UE도 기본 끔 — 4.9절). 전용 서버는 네트워크 단계(dedicated-server-required).
- 큰 월드 원점 이동(물리 10장 PH11b·렌더 카메라 상대 원점) — 그 문서들이 정한다.

## 1.2 UE 5.8 구조

### 1.2.1 런타임 hash와 격자

- 기본 런타임 hash는 `UWorldPartitionRuntimeHashSet`이다(`EC/BaseEngine.ini:3954` `RuntimeHashDefaultClass`, 새 맵 `WP/WorldPartition.cpp:1301-1309`). 이전 `RuntimeSpatialHash`가 아니다.
- 기본 구성은 partition 하나 "MainPartition"(`URuntimePartitionLHGrid` — 느슨한 계층 격자)이다(`WP/RuntimeHashSet/WorldPartitionRuntimeHashSet.cpp:264-303`). HLOD 층마다 partition이 하나씩 더해지고 셀 크기·로드 범위에 `2 << HLODIndex`를 곱한다(:288-297).
- 기본값: `LoadingRange = 25600`(`RuntimePartition.cpp:27`), `CellSize = LoadingRange / 2 = 12800`, `bIs2D = true`(`RuntimePartitionLHGrid.cpp:175-179`). partition 칸 `bBlockOnSlowStreaming`·`bClientOnlyVisible`·`Priority`·`LoadingRange`(`RuntimePartition.h:91-104`).
- Actor의 `RuntimeGrid`(FName — `EN/Classes/GameFramework/Actor.h:818`, EditorOnly)가 partition을 고른다(`WorldPartitionRuntimeHashSetStreamingGeneration.cpp:37-56`).

### 1.2.2 셀 배치(느슨한 계층 격자)

`RuntimePartitionLHGrid.cpp:36-85`, `:189-240`:

- 묶음 bounds가 2D면 Z를 0으로 본다.
- 단계 `L = ceil(max(log2(maxLength / CellSize), 0))`. L > 0이면 단계 L−1 셀(묶음 중심이 든 셀) 밖으로 나간 길이의 최댓값이 `CellSize / 4` 미만이면 L−1로 내린다(큰 물체가 셀을 크게 만들지 않게).
- 셀 좌표 = `floor((중심 − Origin) / (CellSize × 2^L))`, 셀 bounds = 좌표 × 크기부터 한 칸. 2D면 셀 bounds Z는 ±HALF_WORLD_MAX다.
- 공간 로드하지 않는 묶음은 좌표 `Invalid`(공간 밖 셀)로 간다.

### 1.2.3 셀 상태와 레벨 스트리밍

- `EWorldPartitionRuntimeCellState { Unloaded, Loaded, Activated }`(`WPH/WorldPartitionRuntimeCell.h:202-207`). 셀은 생성된 레벨 하나이고 `UWorldPartitionLevelStreamingDynamic`으로 움직인다(`WorldPartitionRuntimeLevelStreamingCell.h:92-99`).
- Load = 읽되 보이지 않음(`ShouldBeLoaded`·`!ShouldBeVisible`), Activate = 보임, Deactivate = 안 보이고 읽힌 채, Unload = 내리고 지움(`WorldPartitionLevelStreamingDynamic.cpp:633-693`). 보이지 않는 레벨은 World에 편입되지 않은 상태다(Actor의 BeginPlay 없음).
- 셀 상태는 레벨 스트리밍 상태에서 읽는다(`WorldPartitionRuntimeLevelStreamingCell.cpp:31-47`).

### 1.2.4 스트리밍 소스와 프레임 판정

- 소스 칸(`WPH/WorldPartitionStreamingSource.h:401-443`): Name, Location, Rotation, TargetState(Loaded·Activated), bBlockOnSlowLoading, Priority(u8 — Highest 0 … Lowest 255, Normal 128 — :328-337), Velocity, TargetBehavior(Include·Exclude)·TargetGrids, Shapes(없으면 격자 로드 범위 구 하나), bForce2D.
- 모양(`:95-135`, 기본값 `:99-107`): bUseGridLoadingRange(참)·LoadingRangeScale(1)·Radius(10000)·bIsSector(거짓)·SectorAngle(360)·Location·Rotation(소스 기준 상대).
- `APlayerController`가 제공자다(`EN/Classes/GameFramework/PlayerController.h:262`). 칸 `bEnableStreamingSource`·`bStreamingSourceShouldActivate`·`bStreamingSourceShouldBlockOnSlowStreaming`·`StreamingSourcePriority`·`StreamingSourceShapes`(:557-577, 기본 참·참·참·Default — `EN/Private/PlayerController.cpp:226-229`). 위치는 view target 눈 위치(:3705-3717), 로컬 controller이거나 서버일 때만 낸다(:3733-3742).
- `UWorldPartitionStreamingSourceComponent`(UActorComponent, 제공자): `TargetBehavior`(Include)·`TargetGrids`·`Shapes`·`Priority`(Normal)·`TargetState`(Activated)·`bStreamingSourceEnabled`(참), tick 없음(`EN/Classes/Components/WorldPartitionStreamingSourceComponent.h:56-90`, 기본값 `EN/Private/Components/WorldPartitionStreamingSourceComponent.cpp:11-23`).
- 판정 자리: `UWorld::Tick`이 pause가 아니고 게임 World일 때 `InternalUpdateStreamingState`(`EN/Private/LevelTick.cpp:1861-1866`) → WP Subsystem `UpdateStreamingStateInternal`(`WP/WorldPartitionSubsystem.cpp:1238-1438`). 실제 레벨 편입은 `UGameEngine::Tick`의 `UpdateLevelStreaming`(World Tick 뒤 — Rocks ERD169 자리).
- 한 프레임: 소스 모으기 → 정책 판정(소스·층 상태 epoch 해시가 같으면 건너뜀 — `WorldPartitionStreamingPolicy.cpp:360-369`) → 로드·활성 후보 → 정렬 → 예산(`wp.Runtime.MaxLoadingStreamingCells` 기본 **4** — 진행 중인 로드를 뺀 수, 클라이언트만, 막고 기다릴 때는 없음 — `WorldPartitionSubsystem.cpp:202`, `:1340-1365`) → 활성 → 로드 → 남은 셀에 레벨 스트리밍 우선순위.
- 정책 결과: 활성 = 이번 프레임 활성 − 이미 활성, 로드 = 이번 프레임 로드 − 이미 로드, 내림 = 지금 셀 중 둘 다 아닌 것(`WorldPartitionStreamingPolicy.cpp:625-644`). 활성이 로드를 이긴다(:554-557).
- 셀 고르기: 공간 셀은 소스 모양 구(반지름 = 격자 로드 범위 × 배율 또는 Radius)와 셀 **내용 bounds**(`GetStreamingBounds` = ContentBounds — `WorldPartitionRuntimeCellData.cpp:146-149`)의 교차, `TargetGrids`로 거름. 셀 원하는 층 상태가 Loaded이거나 소스 목표가 Loaded면 Loaded, 아니면 Activated(`WorldPartitionRuntimeHashSet.cpp:655-760`). 공간 밖 셀은 늘 보고 층 상태로만 거른다.
- 정렬(`WorldPartitionRuntimeCellData.cpp:109-134`): 소스 우선순위 최솟값 → 높은 계층 단계 먼저 → 셀 Priority(층 우선순위 더함) → 공간 정렬 값(거리·방향·속도).
- **hysteresis 없음.** 변경 감지 양자화만 있다(위치 400, 회전 10 — `WorldPartitionStreamingSource.cpp:10-19`). 서버는 반지름에 400 이상을 더 준다(`WorldPartitionSubsystem.cpp:63-74`).

### 1.2.5 data layer

- `EDataLayerRuntimeState { Unloaded, Loaded, Activated }`(`DataLayer/DataLayerInstance.h:23-33`), 인스턴스 `InitialRuntimeState`(:239), 에셋(`DataLayerAsset.h:78-88` — 종류·색·LoadFilter).
- 상태 바꾸기: `UDataLayerManager::SetDataLayerRuntimeState` → `AWorldDataLayers::SetDataLayerRuntimeState`(`DataLayerManager.cpp:306-323`, `WorldDataLayers.cpp:208-301`) — 권한 검사, 이름 집합 갱신(복제), `DataLayersStateEpoch` 증가. 실효 상태 = 부모 사슬 최솟값(:394-404).
- 셀은 층 조합마다 따로 생긴다(`WorldPartitionRuntimeHashSetStreamingGeneration.cpp:83-107`). 셀 원하는 상태: 층 없음이면 Activated, 있으면 프로젝트 연산(Or·And)으로 셀 층들을 합친다(`WorldPartitionRuntimeHash.cpp:841-891`).

### 1.2.6 항상 로드·쿠킹

- `bIsSpatiallyLoaded`(`Actor.h:1330`, EditorOnly, 기본 참). 공간 밖이고 층·content bundle이 없는 셀만 항상 로드다(`...HashSetStreamingGeneration.cpp:185`). 쿠킹이 그 Actor를 persistent Level로 옮기고 셀 패키지는 만들지 않는다(`WorldPartitionRuntimeHash.cpp:425-436`, `WorldPartitionRuntimeLevelStreamingCell.cpp:442-477`).
- 묶음: Actor의 `References`(강한·weak 객체 참조 — soft 경로는 아님, `ActorReferencesUtils.cpp:54-83`)로 무향 연결 요소(`ReferenceCluster.cpp:6-30`, `WorldPartitionStreamingGeneration.cpp:2108-2128`).
- 어긋남 고치기(`WorldPartitionStreamingGeneration.cpp:1693-1750`): 공간 로드 다름 → 둘 다 공간 밖, 런타임 층 다름 → 둘 다 층 없음, 격자 다름 → 둘 다 격자 없음. EditorOnly 칸을 통한 참조는 뺀다(:1783-1815).
- Actor 기술자(`WPH/WorldPartitionActorDesc.h:486-514`): Guid·클래스·Transform·런타임 bounds·RuntimeGrid·bIsSpatiallyLoaded·HLOD 층·DataLayers·References. 편집기에서 Actor가 저장될 때 채운다(`WorldPartitionActorDesc.cpp:186-252`).
- soft 참조는 묶지 않는다. 쿠킹이 셀 패키지 경로로 다시 쓰고, 런타임에는 그 셀이 읽혔을 때만 풀린다(`WorldPartitionLevelStreamingPolicy.cpp:196-307`).

### 1.2.7 Partitioned 레벨 인스턴스

- `ELevelInstanceRuntimeBehavior::Partitioned`("Embedded" — `EN/Public/LevelInstance/LevelInstanceTypes.h:56-65`)는 외부 Actor를 쓰는 레벨일 때 하위 컨테이너가 된다(`LevelInstanceActorDesc.cpp:220-265` — Transform = pivot × Actor).
- 생성은 하위 컨테이너로 내려가 안 Actor를 바깥 Actor처럼 묶고 나눈다. 공간 로드는 부모와 AND, 층은 합집합이다. 격자는 부모가 주 컨테이너이거나 부모 격자가 None이면 Actor 자신의 것, 아니면 부모 것이다(`WorldPartitionStreamingGeneration.cpp:1221-1374`, 격자는 `:1233`). 부모 값은 인스턴스 Actor의 합친 값이라, 바로 아래 인스턴스의 안쪽 Actor도 인스턴스 Actor에 격자가 있으면 그것을 쓴다. 컨테이너 Actor 자신은 셀에 넣지 않는다(:958-967).

### 1.2.8 완료 질의·막고 기다리기

- `UWorldPartitionSubsystem::IsStreamingCompleted(QueryState, QuerySources, bExactState)`·`IsAllStreamingCompleted()`(`WPH/WorldPartitionSubsystem.h:91-102`). 공간 밖 셀은 층 상태만큼, 소스마다 공간 질의가 목표 상태에 이르렀는지(정확하지 않으면 Activated가 Loaded를 만족 — `WorldPartitionStreamingPolicy.cpp:1085-1226`).
- 성능이 Critical이고 셀·소스가 block-on-slow면 `bRequestedBlockOnAsyncLoading`(`:910-923`) → `UGameEngine::Tick`이 `BlockTillLevelStreamingCompleted`(`EN/Private/GameEngine.cpp:1945-1949`) — 판정과 `FlushLevelStreaming`을 끝날 때까지 되풀이(`EN/Private/World.cpp:4813-4860`), 예산 없음.

## 1.3 Rocks 현재 상태

| 있는 것 | 자리 |
| --- | --- |
| 레벨 패키지(본문 graph·componentData 행·navigation 자료·sidecar 범위 읽기) | LevelPackage 2·7장 |
| 비동기 로더 `LevelLoader`(에셋 준비 → 본문 읽기 → 해석 → worker 검증 → 편입), 동기 `PrepareLevelNow` + `AdoptPreparedLevel` | LevelAssets `LevelLoader.h` |
| Tick 안 편입 자리 `EngineStage::LevelStreaming`(ScriptFrameEnd 뒤) | ER 15.4절 ERD169 |
| Level 레코드의 keepAlive(lease), `World::DestroyLevel` | ER 29장, LP-W13 |
| 레벨 인스턴스 편입(Entity ID 다시 매기기·levelTransform) | Prefab 16.42절 PF9a·PF9b |
| Actor `entityGuid`(영속 ID), SoftEntityId(지역 파생 + subPath), 펼친 노드 참조 행 | Prefab 14.8절, World |
| 컴포넌트 지역 bounds(`TryLocalBounds`)·`CalcBounds(world)` | World `SceneComponent.h:369`, `:474` |
| `WorldSettings`(주 Level 설정 Actor) | WorldSettings 2·3장 |

| 없는 것 | 이 문서 자리 |
| --- | --- |
| 스트리밍 설정·격자·층 | 2.1–2.4절 |
| Actor 기술자(저장 때 bounds·참조) | 2.5절 |
| 한 레벨을 셀로 나눠 쿠킹 | 3장 |
| 쿠킹 패키지 하나가 여러 의존 집합을 갖는 길(셀별 의존) | 3.6절 |
| 편입하지 않고 준비만 해 두는 비동기 요청 | 4.3절(LevelLoader 확장) |
| 소스·정책·예산·층 상태·완료 질의 | 4장 |

## 1.4 이 기능을 기다리는 것

| 문서 | 기다리는 것 | 이 문서 자리 |
| --- | --- | --- |
| Prefab PF9d | 레벨 인스턴스를 바깥 셀에 굽기 | 3.8절, WS7 |
| Terrain TN12b·TN14 | region을 셀의 공간 로드 Actor로, 격자 크기는 지형이 따로 | 3.4절(격자 선택), 5.4절 요청 |
| Terrain 9장 · LevelPackage LP-D24 | 쿠커의 레벨 사이 이웃 조회 | 3.1절 — 스트리밍 레벨은 원본이 한 레벨이라 같은 레벨 행으로 보인다 |
| Navigation ND22 | World 단위 tile 목록 | 3.11절 공간 자료와 [내비게이션](../Navigation/08-StreamingCells.ko.md) 8장 ND64 |
| 물리 10장 | 셀 크기에 묶인 region 격자 | 2.2절 격자 값 공개 |
| LevelPackage LP-D12 | 로드 시간 분할 | 4.6절 — 셀 단위가 분할이다(편입은 셀마다 한 번) |
| Components CM11 | `StreamingSourceComponent` 데이터 | 2.6절 |
| Components CR36·CM19 | HLOD | 3.6절 `hlod` 자리만 |
| ER 31장 | Tags 보이는 Level 거르기 | 4.10절 — 활성 셀만 보이는 Level |
| Sparks EI4e | 셀 사이 SoftEntityId·`Teleport` prefetch·층 | 4.8절, 4.7절 |

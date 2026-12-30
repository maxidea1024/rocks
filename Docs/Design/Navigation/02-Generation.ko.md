# 내비게이션 — 2. 생성

[목차](README.ko.md)

## 2. 생성

### 2.1 agent 설정 `NavAgentSettings`

리플렉션 struct(`Navigation/NavAgentSettings.h`). navmesh 하나는 agent 설정 하나로 짓는다(UE `ARecastNavMesh` 하나가 agent 하나 — `FNavDataConfig`). 기본값은 UE 설정(`CFG` `[/Script/NavigationSystem.RecastNavMesh]`)이다.

| 필드 | 기본 | 범위(UE meta) | UE |
|---|---|---|---|
| `radius` | 34 cm | 0–100000 | `AgentRadius` |
| `height` | 144 cm | 0–100000 | `AgentHeight` |
| `maxStepHeight` | 35 cm | ≥ 0 | `AgentMaxStepHeight` |
| `maxSlope` | 44° | 0–89 | `AgentMaxSlope` |
| `defaultQueryExtent` | (50, 50, 250) cm | 성분 ≥ 0 | `FNavDataConfig::DefaultQueryExtent`(`E/Private/AI/Navigation/NavigationTypes.cpp:96`) |

범위 밖·비유한 값은 빌드가 `InvalidArgument`로 거부한다(UE는 편집기 clamp — 4.4절 차이 2). 검사는 `NavAgentSettings::Validate`다. agent 이름(UE `FNavDataConfig::Name`)은 지원 agent 한 칸 `NavAgentConfig`가 가진다(4.6절 NV2e).

### 2.2 생성 설정 `NavMeshGenerationSettings`

리플렉션 struct(`Navigation/NavMeshGenerationSettings.h`).

| 필드 | 기본 | 범위 | UE |
|---|---|---|---|
| `tileSize` | 1000 cm | ≥ 300 | `TileSizeUU` |
| `cellSize` | 19 cm | 1–1024 | `CellSize`(Default 해상도) |
| `cellHeight` | 10 cm | 1–1024 | `CellHeight` |
| `minRegionArea` | 0 cm | ≥ 0 | `MinRegionArea` |
| `mergeRegionSize` | 400 cm | ≥ 0 | `MergeRegionSize` |
| `maxSimplificationError` | 1.3 | ≥ 0 | `MaxSimplificationError` |
| `partitioning` | `Watershed` | `Watershed`·`Monotone`·`Layers` | `RegionPartitioning`·`LayerPartitioning`(둘 다 기본 Watershed — UE는 layer와 tile cache 두 단계에 따로 쓴다, ND6). UE `ChunkyMonotone`은 UE 고친 몫이라 없다 |
| `maxSearchNodes` | 2048 | 4–65535(하한: Detour node hash 크기가 maxNodes / 4라 4보다 작으면 hash가 비어 깨진다. 상한: node 번호가 16 bit — UE meta는 없다) | `DefaultMaxSearchNodes`(`RECAST_MAX_SEARCH_NODES`) |
| `heuristicScale` | 0.999 | ≥ 0.1 | `HeuristicScale`(`RecastNavMesh.h:983` ClampMin 0.1, 상한 없음) |
| `verticalDeviationFromGroundCompensation` | 0 cm | ≥ 0 | 같은 이름(질의 높이 범위에 더한다 — 3.1절) |

고정 값(UE와 같다 — `NS/Private/NavMesh/RecastNavMeshGenerator.cpp:5290–5395`): `maxVertsPerPoly` 6, `detailSampleDist` 600 cm, `detailSampleMaxError` 1 cm, `maxEdgeLen` = trunc(1200 / cellSize).

### 2.3 Recast 설정 사상과 tile 빌드

**설정**(UE 위 함수와 같다, voxel 단위는 올림):
- `cs` = cellSize, `ch` = cellHeight, `walkableSlopeAngle` = maxSlope.
- `walkableHeight` = ceil(height / ch), `walkableClimb` = ceil(maxStepHeight / ch), `walkableRadius` = ceil(radius / cs).
- `minRegionArea` = trunc((minRegionArea / cs)²), `mergeRegionArea` = trunc((mergeRegionSize / cs)²).
- `tileSize`(voxel) = max(trunc(tileSize / cs), 1). 1이면 Warning(UE Error 로그). `borderSize` = walkableRadius + 3(upstream RecastDemo·UE 링크 생성 없을 때).
- Recast 한도: voxel 값은 double로 먼저 재고 `walkableHeight`·`walkableClimb` > 8191(upstream `RC_SPAN_MAX_HEIGHT` — span 높이 13 bit), tile heightfield 한 변(tileSize voxel + 2·borderSize) > 16381(UE `MaxHeightfieldSize` — `RecastNavMeshGenerator.cpp:96`), 빌드 경계 높이 범위 / ch > 8191이면 `InvalidArgument`(Warning)로 거부한다(int 변환 넘침·위쪽 형상이 소리 없이 잘림 대신 — ND5). UE는 span 높이를 29 bit로 넓혀 쓴다(4.4절 차이 7).
- maxStepHeight가 maxSlope 경사를 오르기에 낮으면(ceil(cs · tan(maxSlope) / ch) > walkableClimb) Warning(UE Log — 경사에 구멍이 난다).

**tile 격자**: navmesh 원점(1.3절) 기준 Recast x·z 평면의 tileSize·cs 정사각형 격자다. tile (tx, ty)는 Recast x ∈ [tx·w, (tx+1)·w), z ∈ [ty·w, (ty+1)·w)다(w = tileSize voxel × cs). 빌드 경계와 겹치는 tile만 짓는다.

**tile 하나 빌드**(upstream `Sample_TileMesh::buildTileMesh` 순서 — ND6. UE 생성기는 정적 빌드도 heightfield layer를 만들고 tile cache builder로 layer마다 다각형화한다 — `RecastNavMeshGenerator.cpp:3355–3395`·`4171–4324`, 4.4절 차이 5):
1. tile 경계를 borderSize·cs만큼 넓힌 영역에 heightfield를 만든다(높이 범위는 입력 경계).
2. 영역과 겹치는 삼각형에 `rcMarkWalkableTriangles`(경사) 뒤 `rcRasterizeTriangles`(병합 문턱 walkableClimb). (NV1은 tile마다 전체 삼각형의 x·z 경계를 훑는다 — O(tile × 삼각형). NV2 수집에서 tile별 삼각형 분배로 바꾼다.) 바로 뒤 경계 거르기(UE `ApplyVoxelFilter` — `RecastNavMeshGenerator.cpp:2282–2356`, `bPerformVoxelFiltering` 기본 참): 빌드 경계를 walkableRadius·cs만큼 모든 축으로 넓힌 상자 밖 span(아래 앞 모서리와 위 뒤 모서리가 모두 밖)을 걸을 수 없게 한다. 넓힌 만큼은 4의 침식이 깎으므로 navmesh 가장자리가 경계에 온다.
3. 거르기: `rcFilterLowHangingWalkableObstacles`·`rcFilterLedgeSpans`·`rcFilterWalkableLowHeightSpans`.
4. `rcBuildCompactHeightfield`·`rcErodeWalkableArea`(walkableRadius) 뒤 area modifier 칠하기(2.6절 — 분할 전, UE는 layer의 같은 자리 `MarkDynamicAreas`). UE 고친 거르기 가운데 ledge 경사 거르기 방식(`LedgeSlopeFilterMode::Recast`)·낮은 높이 area 표시(`bMarkLowHeightAreas` 거짓 — `RecastNavMesh.cpp:524–544`)는 upstream 기본 거르기로 대신한다(4.4절 차이 6). voxel 거르기는 2에서 UE처럼 한다.
5. 분할: Watershed는 `rcBuildDistanceField` + `rcBuildRegions`, Monotone은 `rcBuildRegionsMonotone`, Layers는 `rcBuildLayerRegions`.
6. `rcBuildContours`(maxSimplificationError, maxEdgeLen) → `rcBuildPolyMesh`(6) → `rcBuildPolyMeshDetail`.
7. 다각형이 없으면 tile이 없다(빈 tile — 오류 아님). 있으면 poly area는 칠한 번호(칠하지 않았으면 Default 63 = UE `RECAST_DEFAULT_AREA`), poly flag는 그 area의 `areaFlags`다(UE `FlagsPerArea` — `RecastNavMesh.cpp:4921`). `dtCreateNavMeshData`(agent 높이·반경·오르기 cm, tile 좌표, BV tree 켬) → `dtNavMesh::addTile`.

`dtNavMesh` 초기화: `orig` = (0, 0, 0)(원점 상대), tile 너비 = w, `maxTiles` = 빌드 경계 tile 수(NV1 — NV4에서 tile pool), `maxPolys` = 2^20(`DT_POLYREF64` poly bit).

**실패**: 설정 검사 실패는 `InvalidArgument`, Recast 할당 실패는 `OutOfMemory`이고 그 navmesh는 만들지 않는다(조용히 tile을 건너뛰지 않는다). Recast `rcContext` 로그(경고·오류)는 Rocks 로그 범주 `LogNavigation`으로 넘긴다.

**메모리**: `rcAllocSetCustom`·`dtAllocSetCustom`으로 Core `LibraryHeap`(C 라이브러리 hook용 공용 프로세스 수명 힙 — 해제가 크기를 받지 않으므로 블록 앞 크기 머리를 그 힙이 둔다)을 쓴다. `NavGeometry`·`NavPath` 배열과 navmesh 내부 상태는 모듈 소유 `NavigationAllocator()`다(쓰는 쪽은 allocator를 넘기지 않는다). 할당·assert hook은 전역이라 처음 지을 때 한 번 건다(지역 정적 초기화 — 모듈 시작 전에 짓는 시험·도구도 같다, 물리 Jolt hook과 같은 방식). assert 실패는 Fatal이다(NDEBUG 구성은 upstream assert가 컴파일되지 않는다).

### 2.4 수집 입력(NV2)

- 내비 관여(UE `UPrimitiveComponent::IsNavigationRelevant` — `E/Private/Components/PrimitiveComponent.cpp:3672–3687`): `canEverAffectNavigation`이 참이고, 질의 충돌이 켜져 있고, Pawn 또는 Vehicle 채널 응답이 Block이다. 기본값(UE): Primitive 거짓, MeshComponent·ShapeComponent·Brush 참, SkinnedMesh 거짓.
- 형상: 그 Primitive의 `BuildBodyGeometry` 원소(상자·구·캡슐·실린더·convex·삼각형 메시 — 정적 메시도 같은 가상 함수)를 월드 삼각형으로 낸다(UE `ExportRigidBodySetup` — `RecastNavMeshGenerator.cpp:1008–1021`). 원소별 모양·고르기 규칙은 4.6절 NV2d다. heightfield 원소는 삼각형으로 펴지 않고 표본을 공유한다(10장 NV10a).
- `dynamicObstacle`(ShapeComponent)이 참이면 형상 대신 area modifier로 낸다(2.6절, 원소 규칙은 4.8절 NV3c). `NavModifierVolume`도 modifier를 낸다.
- 경계: `NavMeshBoundsVolume` 상자 목록(합 상자가 아니다 — 경계 사이 빈 곳에는 tile을 짓지 않는다, UE `InclusionBounds`). 경계가 없으면 navmesh를 짓지 않는다(UE와 같다).
- 수집은 게임 스레드에서 원소를 월드 삼각형으로 복사하고(형상 사본 `NavGeometry`), rasterize부터는 worker에서 한다(EIP 19절 — 빌드가 World 객체를 직접 읽지 않는다).

### 2.5 동적 갱신(NV4)

- `NavRuntimeGeneration`(UE `ERuntimeGenerationType`): `Static`(실행 중 짓지 않는다), `DynamicModifiersOnly`(modifier 바뀜만 tile을 다시 짓는다), `Dynamic`(형상 바뀜도 tile을 다시 짓는다). 둘 다 2.3절 같은 빌드 경로로 tile 전체를 다시 짓는다(ND6 — UE `DynamicModifiersOnly`는 압축 layer에 area만 다시 칠한다). 기본은 UE처럼 `Static`이다.
- 관여 Primitive의 등록·해제·이동·충돌 바뀜이 dirty 영역(이전·이후 bounds)을 쌓고, subsystem Tick이 영역과 겹치는 tile을 worker job으로 다시 짓는다. 지은 tile은 게임 스레드에서 commit하고 navmesh 판(version)을 올린다(EIP 19절 — commit 앞에 실행 중 sliced 질의를 끝내거나 취소한다).
**NV4 설계(개정 14 — 교차검증 반영)** — UE 대응: `UNavigationSystemV1` dirty 영역(`FNavigationDirtyAreasController`), nav octree, `FRecastNavMeshGenerator::MarkDirtyTiles`·`ProcessTileTasksAsyncAndGetUpdatedTiles`·`SortPendingBuildTiles`·`DiscardCurrentBuildingTasks`, `UNavigationInvokerComponent`(`NS/Private/NavMesh/RecastNavMeshGenerator.cpp:5420–7244`, `NS/Private/NavigationSystem.cpp:826–860·5290–5310`).

- 설정 `NavigationSettings::runtimeGeneration`(`NavRuntimeGeneration` — 기본 `Static`). Editor World는 설정과 상관없이 `Dynamic`이다(UE 편집기 자동 갱신 — Strata가 Editor World를 Tick하는지는 Strata 연결 때 확인). Game·Tryout World의 `Static`은 색인을 만들지 않고 통지를 받자마자 돌아간다(UE `RequiresNavOctree` — Game World에 runtime generation이 없으면 octree가 없다). `DynamicModifiersOnly`는 `DynamicModifier` 표지가 있고 `NavigationBounds`가 없는 영역만 받는다(UE `IsGeometryRebuildDisabled`).
- World 통지(`NavigationSystem` 인터페이스 — NV2 `OnNavigationGeometryChanged`를 대신한다): `OnNavigationElementChanged(PrimitiveComponent&, NavElementChange)` — `Registered`·`Unregistered`·`Moved`(월드 transform 바뀜 — `OnTransformUpdated`, 부착 자식도 각자 Moved)·`DataChanged`. World는 navigation system이 있으면 `Registered`·`Unregistered`·`DataChanged`를 등록된 모든 Primitive에 부르고(관여 → 아님 전이를 받는 쪽이 본다), `Moved`는 Primitive의 `navigationTracked` 표지가 참일 때만 부른다(UE `bNavigationRelevant && bRegistered` 거르기 — 움직이는 비관여 Primitive는 bool 읽기 하나). 표지는 받는 쪽이 색인에 넣고 뺄 때 켜고 끈다(volume 상자 포함). 기존 `NotifyNavigationGeometryChanged`의 World 쪽 관여 거르기는 없앤다.
- `DataChanged` 원천: 형상 크기(`UpdateBodyGeometry` — weld 포함), 정적 메시 읽기 끝, `SetCanEverAffectNavigation`, `SetDynamicObstacle`·`SetDynamicObstacleArea`, 관여를 바꿀 수 있는 충돌 설정(profile·enabled·응답 — UE는 관여가 뒤집힐 때만 `UpdateComponentData`, `PrimitiveComponentPhysics.cpp:1449–1454`; Rocks는 바뀔 때마다 알리고 받는 쪽이 관여를 다시 본다), `NavModifierVolume::SetArea`·`SetAreaToReplace`(volume 상자의 DataChanged — UE `ANavModifierVolume::SetAreaClass`·`UpdateActorData`). 숨김은 원천이 아니다(UE와 같다 — 관여에 영향 없음). 레벨 스트리밍 load·unload는 Registered·Unregistered로 덮인다.
- nav element 색인(`NavElementIndex` — Navigation 비공개, SpatialIndex `LooseOctree`): 관여 Primitive, 동적 장애물 Shape, `NavModifierVolume` 상자, `NavMeshBoundsVolume` 상자를 handle → (월드 AABB, 종류 — Geometry·Obstacle·ModifierVolume·Bounds)로 쥔다. BeginPlay 빌드(또는 Editor 첫 빌드) 때 World를 한 번 훑어 채우고 통지로 고친다. 채우기 전 통지는 버린다(훑기가 덮는다). AABB는 `SceneComponent::Bounds()`(UE nav octree도 component bounds)이고 volume은 상자 꼭짓점 AABB다.
- 수집 순서(결정성 — 증분으로 다시 지은 tile = 전체 빌드 tile): 처음 빌드와 tile 수집 모두 요소를 handle 순서로 정렬한 뒤 내보낸다. modifier 칠하기 순서의 마지막 tie-break(수집 순서 — `NavAreaMarking`)가 그래서 요소 handle·요소 안 원소 순서가 된다(차이 15 갱신).
- dirty 영역(`NavDirtyArea{bounds, flags}` — UE `ENavigationDirtyFlag`: `Geometry`·`DynamicModifier`·`UseAgentHeight`·`NavigationBounds`): 등록·해제·이동·데이터 바뀜이 이전 AABB와 새 AABB를 쌓는다(이동은 둘, 등록은 새것, 해제는 이전 것). 관여 형상은 `Geometry`, 장애물·modifier volume은 `DynamicModifier`, 경계 volume은 `NavigationBounds`다. `UseAgentHeight`는 UE `bIncludeAgentHeight` modifier(UE `NavModifierComponent`) 몫이라 지금 원천이 없다(차이 17). 관여가 바뀐 Primitive(관여 → 아님, 장애물 켬·끔)는 두 종류를 다 쌓는다. 비유한 AABB는 Warning 뒤 버린다(UE ensure). 한 Tick의 영역은 Tick 끝에 한 번 tile로 바꾼다(UE `DirtyAreasUpdateFreq` 60 Hz 묶기 대신 Tick 묶기). 선택 진단: 설정 `dirtyAreaWarningSizeThreshold`(cm, 기본 0 = 끔 — UE `DirtyAreaWarningSizeThreshold`)보다 가장 긴 변이 큰 영역은 Game·Tryout World에서 매번 Warning(4.10절 NV4a3b).
- tile 고르기(UE `MarkDirtyTiles`): 영역을 빌드 경계 합과 자른 뒤(`NavigationBounds`가 아니면 — 겹침 없으면 버린다) UE `GrowDirtyBounds`처럼 XY는 Recast `borderSize` × `cellSize`(borderSize에 agent 반경 cell과 여유가 이미 있다 — 2.3절), Z는 `cellHeight`만큼 넓히고, 겹치는 tile 좌표 가운데 어떤 빌드 경계와 겹치는 것만 대기 집합에 넣는다(좌표 하나에 한 항목 — 표지는 합친다). `DynamicModifiersOnly`도 tile 전체를 다시 짓는다(ND6 — UE는 압축 layer에 area만 다시 칠한다).
- 경계 바뀜(M1 — UE처럼 tile 단위): navmesh가 생기면 원점·높이 범위·tile pool을 고정한다(원점은 경계 합 중심을 tile 폭 단위로 맞춘 점이라 격자 정렬은 경계가 바뀌어도 같다). 경계 volume의 생김·없어짐·이동은 `NavigationBounds` 영역(이전·새 상자)이고, 그 tile은 새 경계와 겹치면 다시 짓고 아니면 지운다. 새 경계 합이 고정한 범위를 넘으면(원점 기준 float 정밀도 한도 2^22 cm — 차이 12, 높이 범위의 span 한도 — 2.3절, tile pool) 전체 다시 짓기를 예약한다: 경계 dirty가 마지막으로 온 뒤 `NavBoundsRebuildDelay`(0.5초 — 편집기 끌기 동안 한 번만) 지나 한 번 짓고, 그동안 질의는 이전 navmesh를 쓴다(NV4a는 동기, NV4b부터 worker). 경계 volume이 모두 없어지면 navmesh를 비운다(Info — NV2e와 같다).
- tile pool(`maxTiles`): 빌드 경계 합의 격자 tile 수 × `NavTilePoolHeadroom`(2 — 경계가 넓어져도 전체 다시 짓기를 줄인다)이고 Detour tile 번호 비트 한도(`DT_POLYREF64` tile 비트)를 넘으면 빌드를 거부한다(Warning·`InvalidArgument` — UE `TilePoolSize`는 설정 1024, `bFixedTilePoolSize` 거짓이면 경계로 계산). 메모리는 tile당 `dtMeshTile`과 위치 표다(큰 경계·작은 tile이면 수십 MB — 측정해 4.x절에 적는다). 지금 빌더는 비지 않은 tile 수라 NV4a에서 바꾼다.
- tile 다시 짓기: 게임 스레드가 대기 tile마다 색인에서 tile 범위(가장자리 포함)와 겹치는 항목을 찾아 handle 순서로 그 tile 입력(`NavGeometry` — 삼각형과 modifier, NV3c 수집 규칙과 같다)을 모은다(UE 기본 `GatherGeometryOnGameThread`). 빌드는 처음 빌드와 같은 tile 함수다(빌드 문맥 — 원점·Recast 설정·area 표·경계 목록을 navmesh가 쥔다). 결과가 비면 그 자리 tile을 지운다(UE `RemoveLayers`). commit은 게임 스레드에서 `removeTile` 뒤 `addTile`이고 commit 묶음마다 navmesh 판(`version`)을 하나 올린다.
- NV4a 동기 처리 순서: 대기 집합은 들어온 차례(먼저 들어온 좌표 먼저 — 같은 Tick에 들어온 것은 tile 좌표 (y, x) 순)를 지키고 Tick마다 `NavMaxSyncTileRebuildsPerTick`(8)개를 꺼낸다. 다시 dirty인 대기 좌표는 자리를 지킨다(굶지 않는다).
- worker(NV4b): 대기 tile을 Task worker job으로 짓는다. 동시 job은 min(max(worker 수 × 2, 1), 설정 `maxSimultaneousTileJobs`)(UE `MaxTileGeneratorTasks`·`GetMaxSimultaneousTileGenerationJobsCount` 1024). 같은 좌표가 짓는 중이면 내지 않는다(끝나면 commit하고 대기의 것은 다시 짓는다 — UE `RunningDirtyTiles`). job은 입력 전부를 소유한다: tile 입력, 빌드 문맥 사본(원점·Recast 설정·area 표·경계 목록), modifier 칠하기 준비. 거둘 때 navmesh 세대(전체 다시 짓기 횟수)가 job을 낸 때와 다르면 결과를 버린다. 전체 다시 짓기·Deinitialize는 대기를 비우고 짓는 중 job이 끝나기를 기다려 거둔 뒤 버린다(UE `DiscardCurrentBuildingTasks` — `EnsureCompletion` 뒤 지움; 기다림은 job 하나 길이). 대기 순서는 seed 위치(invoker·`SetNavigationSeedLocations`로 준 위치 — UE는 player 위치)에 가까운 tile 먼저, 같으면 들어온 차례다(UE `SortPendingBuildTiles`).
- invoker(NV4c — UE `UNavigationInvokerComponent`·`bGenerateNavigationOnlyAroundNavigationInvokers`): `NavigationInvokerComponent`(생성 반경 3000 cm, 지움 반경 5000 cm — 지움 반경은 생성 반경 이상으로 고친다, UE `NavigationSystem.cpp:5857–5858`; 지원 agent는 bit 마스크 `supportedAgents`, 기본 모든 agent). 설정 `generateOnlyAroundInvokers`가 참이면 활성 tile 집합(invoker 생성 반경 안 tile)만 짓고, 지움 반경 밖 tile은 지운다(Editor World·`Static`은 전체 빌드). 활성 집합 갱신 주기는 설정 `activeTilesUpdateInterval` 1초(UE `ActiveTilesUpdateInterval`). 접점·규칙은 4.10절 NV4c. 거짓이면 invoker는 seed 위치로만 쓴다.
- 질의와 commit은 같은 게임 스레드라 질의 중 tile이 바뀌지 않는다. 경로가 지나는 tile이 바뀐 것의 통지(UE `OnNavMeshTilesUpdated` → 경로 무효화)는 NV6이다. 경로의 `navMeshVersion`으로 낡음을 알 수 있다. 수집 Warning(모르는 area 이름 등)은 대상 handle을 밝히고 대상마다 한 번만 남긴다(NV3c 리뷰 L2 — 증분 빌드는 같은 대상을 자주 다시 모은다).
- 단계: NV4a(통지·`navigationTracked`·원천 설정자·색인·handle 순 수집·dirty 영역·`runtimeGeneration`·tile pool·경계 바뀜 tile 처리와 전체 다시 짓기 지연·동기 tile 다시 짓기 — 완료 조건: 모든 tile을 증분으로 다시 지은 navmesh tile byte = 전체 빌드 tile byte), NV4b(worker job·세대 검사·버림·seed 순서·동시 job 상한), NV4c(invoker·활성 tile).

### 2.6 area modifier(NV3)

- `NavGeometry::modifiers`(`NavAreaModifier` 배열 — UE `FAreaNavModifier`): 모양 Box(월드 AABB)·Cylinder(밑면 중심·반경·높이 — 수직)·Convex(수평 2D hull 점·minZ·maxZ), `area` 번호, `replaceArea` 번호(없으면 −1 — UE `AreaClassToReplace`).
- 모양 만들기(UE `FAreaNavModifier` 생성자·`SetBox`·`SetConvex`·`FillConvexNavAreaData` — `E/Private/AI/Navigation/NavigationModifier.cpp:337–720`):
  - 상자(transform 포함): 회전 pitch·yaw·roll이 모두 90° 배수에서 1° 안이면 꼭짓점 8개의 월드 AABB, 아니면 꼭짓점 8개의 Convex.
  - 원기둥: transform Z축이 수직(|Z·위| ≈ 1 — `UE_KINDA_SMALL_NUMBER` 1e-4)이면 반경 × max(|sx|, |sy|)·높이 × |sz|, 아니면 같은 크기 상자(위로 반 높이 옮김). 원기둥 축(회전한 Z × scale.z 부호 — 거울 포함)이 아래를 향하면 밑면은 원점에서 높이만큼 아래다(UE는 원점을 밑면으로 두어 위쪽을 칠한다 — 4.4절 차이 18).
  - Convex: 점을 월드로 옮기고 수평 거리 4 cm 안의 점은 하나로 합친 뒤(UE `CONVEX_HULL_POINTS_MIN_DISTANCE_SQ` 16 — `:19`·`:603`) 수평 2D convex hull(일직선 점 제외)과 Z 범위. hull 점이 3개 미만이면 modifier를 만들지 않는다(UE는 `ShapeType::Unknown`으로 칠하지 않는다 — 모양 도우미가 `InvalidArgument`를 돌려주고 수집은 Warning 뒤 그 modifier만 뺀다). `NavGeometry::modifierPoints`의 Convex 점은 이 hull 차례가 전제다(직접 넣은 오목·중복 점은 검사하지 않는다 — UE와 다른 모양일 수 있다).
- 칠하기(UE `MarkDynamicArea` — `RecastNavMeshGenerator.cpp:4878–5030`): agent 반경 r만큼 수평으로 넓힌다(Box ±r, Cylinder 반경 + r, Convex는 UE `GrowConvexHull` — `:1238–1370`: hull 감김을 보고 변마다 바깥으로 r 옮긴 직선의 교점, 교점이 꼭짓점에서 2r보다 멀면 그 방향으로 r·√2, 두 직선이 평행하면 꼭짓점 + 이동). 높이는 아래로 cellHeight, 위로 cellHeight(UE `bUseExtraTopCellWhenMarkingAreas` 기본 참). Cylinder는 UE 식 그대로 중심을 (위 − 아래 넓힘)/2 옮기고 높이를 그 두 배만큼 늘린다(위·아래가 같아 그대로다).
- 판정(UE `dtMarkBoxArea`·`dtMarkCylinderArea`·`dtMarkConvexArea`·`dtReplace*Area` — `Navmesh/Private/DetourTileCache/DetourTileCacheBuilder.cpp:2442–2796`을 compact heightfield의 모든 span에 이식 — upstream `rcMark*`는 잘라내기·월드 반경 판정이라 쓰지 않는다): cell 범위는 (경계 − 원점) / cs의 floor(양 끝 포함), 높이 범위는 floor((경계 − 원점) / ch)이고 span 바닥 y가 그 안이어야 한다. Box는 범위 안 cell 전부, Cylinder는 cell 중심과 중심 거리 제곱 ≤ (r / cs + 0.5)²(cell 단위), Convex는 cell 중심이 다각형 안. 칠하기는 Null span을 건너뛰고, 바꾸기는 area가 `replaceArea`인 span만 바꾼다. Null로 칠하면 구멍이다.
- 순서(UE `SortAreasForGenerator` — `RecastNavMesh.cpp:1143–1199`): 바꾸기 modifier가 뒤, 그 안에서 area 이동 비용 오름차순, 진입 비용 오름차순 — 비싼 area가 나중에 칠해 이긴다. 같으면 수집 순서다(안정 정렬 — 4.4절 차이 15).
- LowHeight를 바꾸는 modifier는 칠하지 않는다(UE는 low pass modifier를 `bMarkLowHeightAreas` 거짓이면 건너뛴다 — `:4672`, 낮은 높이 area 표시가 없다 — 차이 6). 수집이 Warning 뒤 빼고, 빌드 입력에 있으면 조용히 건너뛴다(효과가 없다).
- tile 고르기: 넓힌 모양 경계가 tile(가장자리 포함)과 겹치는 modifier만 그 tile에 칠한다(tile마다 modifier 경계를 차례로 훑는다 — 분배 표 없음. tile × modifier 비교라 큰 월드·많은 장애물은 NV4 tile 다시 짓기 때 공간 분배를 다시 본다).
- 검사(빌드 `InvalidArgument` + Warning — 직접 넣은 잘못된 입력): area·replaceArea 번호가 area 표 밖, `replaceArea`가 Null(침식·경사·경계 거르기로 걸을 수 없게 된 span이 섞여 있어 다시 걷게 된다 — UE layer는 그 자리를 따로 두지 않는다), 비유한 좌표, 음수 크기, 점 3개 미만 Convex.

### 2.7 비Primitive nav 요소(개정 87 — CM16a2)

[엔진 런타임](../EngineRuntime/42-AiNavComponents.ko.md) 42.4절 nav 관여 컴포넌트(`NavRelevantComponent`·`NavModifierComponent`·`SplineNavModifierComponent`)의 Navigation 몫이다. UE 대응: `INavRelevantInterface`·`FNavigationSystem::OnComponentRegistered`·`OnComponentUnregistered`·`UpdateComponentData`, `FAreaNavModifier::bIncludeAgentHeight`, `ENavigationDirtyFlag::UseAgentHeight`(`NS/Private/NavMesh/RecastNavMeshGenerator.cpp:4885`·`6603–6608`·`6787`).

#### 2.7.1 요소 종류와 접점

- 종류 `NavElementKind::ComponentModifier`: `NavRelevantComponent`가 낸 area modifier다. 장애물과 같은 무리다 — dirty 표지 `DynamicModifier`, `DynamicModifiersOnly`도 받는다(`AcceptsKind`). 색인 bounds는 낸 modifier 상자 꼭짓점의 월드 AABB이고 `localBounds`가 없다(옮기지 않고 늘 다시 모은다). 낸 modifier가 없거나 `navigationRelevant`가 거짓이면 색인에 넣지 않는다(None — 이전 항목이 있으면 그 상자를 dirty로 쌓고 뺀다).
- World `NavigationSystem` virtual은 바꾸지 않는다(ND56). component가 subsystem 공개 접점을 부른다:
  - `RegisterNavRelevant(NavRelevantComponent&)` — component `OnRegister`. 주인 표(주인 Actor → 등록 수)를 올리고 갱신 대기에 넣는다.
  - `UpdateNavRelevant(NavRelevantComponent&)` — 값·위치 바뀜. 갱신 대기에 넣는다(handle 집합 — 한 프레임의 여러 바뀜은 하나로 합친다).
  - `UnregisterNavRelevant(NavRelevantComponent&)` — component `OnUnregister`. 장부 일(대기에서 빼기·주인 표 내리기)은 언제나 바로 한다. 색인이 켜져 있으면 색인에서 빼고, 받는 갱신 방식이고 `EndingPlay`가 아닐 때만 이전 상자(색인 값)를 dirty로 쌓는다(Primitive 통지와 같은 관문 — 게임 끝 Actor 정리가 tile을 다시 짓지 않는다).
  - 대기는 subsystem Tick 처음(link 투영과 같은 자리 — dirty 영역을 tile로 바꾸기 전)에 handle 순으로 처리한다: 아직 등록된 component마다 변환 구독을 지금 `TransformSource()`에 맞추고(root가 바뀌었으면 옛 구독을 푼다) Primitive 통지와 같은 규칙(이전 상자 dirty → 다시 모음 → 색인 → 새 상자 dirty)이다(ND57). 같은 프레임에 등록 → 해제면 대기에서 빠져 수집·dirty가 없다. navmesh 전체 빌드(`FillIndex`) 뒤에도 주인 표의 모든 component 구독을 맞춘다(개정 89 — component 등록 뒤 root를 정한 Actor는 갱신 대기가 없는 `Static`·색인 전 상태에서도 구독을 얻는다).
  - `Static`은 대기를 쌓지 않는다(첫 빌드의 World 훑기가 덮는다). 빌드 뒤 바뀜은 Primitive와 같은 Info 한 번이다. 색인을 채우기 전 대기는 버린다(채우기가 훑어 덮는다). 주인 표는 갱신 방식과 상관없이 쥔다.
- 주인 Primitive 따라가기(ND58): `OnNavigationElementChanged`가 세 관문(`EndingPlay` 아님·`Static` 아님·색인 채움)을 지나면 그 주인 Actor가 주인 표에 있을 때 주인의 `NavRelevantComponent` handle을 모아 두고, 함수의 모든 출구(link·사라진 link·고정 형상 갈래 포함 — scope guard)에서 handle마다 `FollowsChangeOf(primitive)`(const virtual — 기본 참)가 참이면 갱신 대기에 넣는다. 통지 안에서는 대기에 넣기만 하고 다시 모으기·구독 맞추기는 Tick 처음이다(재진입 없음). Primitive 자신이 navigation 입력이 아니어도(종류 None — 충돌 켬·관여 아님, spline) 따른다.
  - 따르는 것: root 변환 사건(2.7.3절), 주인 Primitive의 `Registered`·`Unregistered`·`DataChanged`(World가 등록된 모든 Primitive에 보낸다), 추적 표지가 켜진 주인 Primitive의 `Moved`. 표지가 0인 root 아닌 Primitive의 상대 이동(예: `DynamicModifiersOnly`의 형상 Primitive — 종류 None이라 표지 0)은 따르지 않는다 — UE도 root `TransformUpdated`·root octree 항목만 따르는 같은 한계다(차이 25). 그런 이동 뒤에는 `RefreshNavigationModifiers`를 부른다.
  - `FollowsChangeOf` 계약: 상태를 바꾸지 않는 판정만 한다(spline modifier는 `updateNavDataOnSplineChange` 거짓이고 원천이 spline이면 거짓).
- 수집: `CollectNavElements`는 handle이 `NavRelevantComponent`이고 등록·`navigationRelevant`면 `AppendNavigationModifiers(context, out)`(virtual)를 부른다. `OutOfMemory`가 아닌 오류면 out을 부르기 전 크기로 되돌리고 그 component를 뺀다(수집 Warning 형식 그대로 대상마다 한 번 — area 이름이 표에 없으면 그 이유, 그 밖은 `the nav relevant component's modifiers were rejected`). `OutOfMemory`는 그대로 돌려준다(개정 89).
  - component 안 실패 격리(개정 89 — `NavModifierComponent`): 주인 Primitive 하나·원소 하나의 실패(형상 만들기·상자 검사)는 그것만 건너뛰고 나머지 modifier를 낸다. Warning `Nav modifier component #{Slot} skipped a collision element of owner component #{Skipped}: {Error}; ...`은 component마다 다음 전체 빌드까지 한 번이다(수집 Warning 표의 `OwnerElement` 칸 — 개정 90에서 형상 `Geometry` 칸과 나눴다). `OutOfMemory`·`Overflow`만 수집 전체를 실패시킨다. UE는 원소 하나의 실패라는 개념이 없다(body 원소를 그대로 상자로 바꾼다). 첫 빌드 World 훑기(`CollectNavComponentHandles` — Actor의 모든 component)와 `FillIndex`·tile 다시 짓기 수집은 같은 갈래를 탄다.
  - 수집 Warning 표 `NavCollectWarnings`의 종류(개정 90): `Geometry`(형상 원소 건너뜀)·`Modifier`(area modifier 건너뜀 — component 수집 거부 포함)·`OwnerElement`(nav 관여 component가 주인 원소를 건너뜀)·`Source`(nav 관여 component가 모양 원천을 찾지 못함 — spline modifier). 대상·종류마다 전체 빌드까지 한 번이다.
  - 문맥 `NavModifierCollectContext`(공개 `Navigation/NavModifierCollectContext.h`): `World& world`, `const NavAreaTable& areas`, `const PhysicsSettings& physics`(쿠킹 convex 표면 정점용), `NavCollectWarnings* warnings`(대상마다 한 번 Warning 표 — 없으면 매번 Warning, 개정 89). 부른 동안만 빌린다.
  - area 규칙은 `NavModifierVolume`과 공용 함수 `ResolveNavModifierAreas(areas, area, areaToReplace)`(공개 — `Navigation/NavModifierAreas.h`)로 옮긴다: 빈 area는 Null, 빈 바꾸기는 없음, 모르는 이름 `NotFound`, 바꾸기가 Null·LowHeight면 `InvalidArgument`, area Default이고 바꾸기 없음이면 낼 것 없음(성공 — `NavModifierAreas::emits` 거짓).
- 결정성: component modifier 차례는 component가 낸 차례다(42.4절 — 주인 component 차례, 원소 배열 차례). 요소 사이는 handle 순이다(4.10절 NV4a2와 같다).

#### 2.7.2 agent 높이 포함 modifier

- `NavAreaModifier::includeAgentHeight`(bool, 기본 거짓 — UE `bIncludeAgentHeight`): 칠하기 아래 넓힘이 cellHeight + agent 높이다(UE `MarkDynamicArea` `OffsetZMin`). tile마다 modifier 고르기의 넓힌 모양 경계도 같다(2.6절). 지금 원천은 `NavModifierComponent`뿐이다(volume·장애물은 거짓 — UE와 같다).
- dirty 표지 `NavDirtyUseAgentHeight`(1 << 3 — UE `ENavigationDirtyFlag::UseAgentHeight`): 요소가 낸 modifier 가운데 하나라도 `includeAgentHeight`면 그 요소의 dirty 영역에 더한다(`NavIndexedElement::usesAgentHeight`). tile 고르기는 영역을 빌드 경계와 자른 뒤 아래로 그 navmesh의 agent 높이만큼 넓힌다(UE `GrowDirtyBounds` — 자르기 뒤, `CutDownArea`, agent마다 자기 높이). 영역을 합치거나 늘리는 경로는 표지를 OR한다(합친 영역이 표지를 잃지 않는다). Rocks는 높이 범위 검사 전에 넓힌다 — 빌드 높이 범위 바로 위 agent 높이 안 영역은 UE(경계로 자른 뒤 넓힘 — 범위 밖이면 버림)와 달리 tile을 다시 짓는다(결과는 같고 다시 짓기만 더할 수 있다 — 차이 28, 개정 89).
- 이 bool은 수집 입력이라 쿠킹 지문·tile byte 형식은 그대로다.

#### 2.7.3 World 변경 — 변환 사건

- `SceneComponent::transformUpdated`(`Event<WeakObjectRef<SceneComponent>>` — UE `USceneComponent::TransformUpdated`, ND60): `PropagateTransformUpdated`가 `OnTransformUpdated` 뒤 구독이 있으면 자기 handle로 Broadcast한다(부모 바뀜으로 전해진 자손도 각자 — UE와 같다). 미루는 이동 범위 안이면 범위 끝 통지 때 낸다(11.3.3절 규칙 그대로). 구독이 없으면 bool 읽기 하나다.
- 쓰는 곳: `NavModifierComponent`는 주인 root, `SplineNavModifierComponent`는 spline을 구독한다(42.4절). root가 nav 입력이 아니어도(일반 SceneComponent root — Moved 통지가 없다) 따라간다.
- 구독자 계약: Broadcast는 변환 전파 도중이다(UE와 같다). 구독자는 대기에 넣기(`UpdateNavRelevant`)만 하고 이동·파괴·구독 바꾸기를 하지 않는다. Broadcast 중 구독 추가·제거는 Object `Event` 규칙(그 Broadcast는 시작 때 묶인 것만 부르고 제거된 것은 부르지 않는다)을 따른다. nav 관여 component는 `FollowsChangeOf(source)`(2.7.1절)가 참이면 대기에 넣는다.
- spline 값 바뀜(CM16a2b): World `SplineComponent`는 `UpdateSpline` 끝과 접선을 다시 계산하지 않는 편집 끝(`FinishEdit(false)` — 점·접선·닫힘 setter의 `updateSpline` 거짓) 에 `NotifyNavigationDataChanged()`(PrimitiveComponent 공개 — `DataChanged` 통지)를 부른다 — 주인 따라가기가 spline modifier를 다시 모은다.

#### 2.7.4 결정

| ID | 항목 | 결정 | 근거 |
|---|---|---|---|
| ND56 | 비Primitive 요소 경로 | Navigation 안 subsystem 접점 셋과 `ComponentModifier` 종류. World virtual은 그대로 | `NavRelevantComponent`가 Navigation 모듈에 있다. World는 그 형식을 모른다 |
| ND57 | 갱신 묶기 | 등록·갱신은 Tick 처음 handle 순으로 한 번 모으고 해제는 바로(관문은 Primitive 통지와 같다) | 이동마다 body 원소를 다시 모으지 않는다(UE는 바뀜마다 octree 갱신). 해제를 바로 하면 해제 뒤 대기에 남은 handle·같은 프레임 같은 handle 다시 등록을 다루지 않는다(이전 상자는 색인에 있다) |
| ND58 | 주인 Primitive 따라가기 | 주인 Actor의 Primitive 통지(등록·해제·값 바뀜·표지 켜진 Moved)마다 그 Actor의 nav 관여 component를 대기에 넣는다. 통지 안에서는 const 판정과 대기 넣기만 | modifier 모양이 주인 body에서 온다. UE는 root가 관여일 때만 root octree 항목에 붙어 따라간다(차이 25). 재진입을 막는다 |
| ND59 | agent 높이 포함 | modifier bool과 dirty 표지 `UseAgentHeight`, UE 넓힘 식 그대로 | 차이 17의 "필요해지면" — `NavModifierComponent` 기본이 참이다 |
| ND60 | 변환 사건 | `SceneComponent::transformUpdated` Event | 다른 객체가 구독할 이동 사건이 없었다(가상 `OnTransformUpdated`뿐). UE `TransformUpdated` delegate와 같은 자리 |

#### 2.7.5 시험

`Navigation/Tests/NavModifierComponentTests.cpp`(42.8절 — navmesh 장면 fixture), World `SceneComponent` 시험(사건 — 루트·자손 전파·미루는 범위 끝 한 번·구독 없음), `NavAreaMarking` 시험(`includeAgentHeight` 아래 넓힘 — 바닥 위 agent 높이 안 modifier가 칠함, 거짓이면 칠하지 않음, 높이가 다른 agent 둘은 각자 높이), dirty 영역 시험(`UseAgentHeight` 아래 넓힘은 자르기 뒤, 합친 영역 표지 OR). 사건 시험: Broadcast 중 구독 풀기, 미루는 범위 안 여러 이동 → 한 번.

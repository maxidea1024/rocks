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
- 형상: 그 Primitive의 `BuildBodyGeometry` 원소(상자·구·캡슐·실린더·convex·삼각형 메시 — 정적 메시도 같은 가상 함수)를 월드 삼각형으로 낸다(UE `ExportRigidBodySetup` — `RecastNavMeshGenerator.cpp:1008–1021`). 원소별 모양·고르기 규칙은 4.6절 NV2d다.
- `dynamicObstacle`(ShapeComponent)이 참이면 형상 대신 area modifier로 낸다(2.6절, 원소 규칙은 4.8절 NV3c). `NavModifierVolume`도 modifier를 낸다.
- 경계: `NavMeshBoundsVolume` 상자 목록(합 상자가 아니다 — 경계 사이 빈 곳에는 tile을 짓지 않는다, UE `InclusionBounds`). 경계가 없으면 navmesh를 짓지 않는다(UE와 같다).
- 수집은 게임 스레드에서 원소를 월드 삼각형으로 복사하고(형상 사본 `NavGeometry`), rasterize부터는 worker에서 한다(EIP 19절 — 빌드가 World 객체를 직접 읽지 않는다).

### 2.5 동적 갱신(NV4)

- `NavRuntimeGeneration`(UE `ERuntimeGenerationType`): `Static`(실행 중 짓지 않는다), `DynamicModifiersOnly`(modifier 바뀜만 tile을 다시 짓는다), `Dynamic`(형상 바뀜도 tile을 다시 짓는다). 둘 다 2.3절 같은 빌드 경로로 tile 전체를 다시 짓는다(ND6 — UE `DynamicModifiersOnly`는 압축 layer에 area만 다시 칠한다). 기본은 UE처럼 `Static`이다.
- 관여 Primitive의 등록·해제·이동·충돌 바뀜이 dirty 영역(이전·이후 bounds)을 쌓고, subsystem Tick이 영역과 겹치는 tile을 worker job으로 다시 짓는다. 지은 tile은 게임 스레드에서 commit하고 navmesh 판(version)을 올린다(EIP 19절 — commit 앞에 실행 중 sliced 질의를 끝내거나 취소한다).
- 세부(dirty 영역 병합·tile 우선순위·invoker 주변만 짓기)는 NV4 설계에서 정한다.

### 2.6 area modifier(NV3)

- `NavGeometry::modifiers`(`NavAreaModifier` 배열 — UE `FAreaNavModifier`): 모양 Box(월드 AABB)·Cylinder(밑면 중심·반경·높이 — 수직)·Convex(수평 2D hull 점·minZ·maxZ), `area` 번호, `replaceArea` 번호(없으면 −1 — UE `AreaClassToReplace`).
- 모양 만들기(UE `FAreaNavModifier` 생성자·`SetBox`·`SetConvex` — `E/Private/AI/Navigation/NavigationModifier.cpp:337–720`): 상자(transform 포함)는 회전 pitch·yaw·roll이 모두 90° 배수에서 1° 안이면 꼭짓점 8개의 월드 AABB, 아니면 꼭짓점 8개의 Convex. 원기둥은 transform Z축이 수직(|Z·위| ≈ 1 — `UE_KINDA_SMALL_NUMBER` 1e-4)이면 반경 × max(|sx|, |sy|)·높이 × |sz|, 아니면 같은 크기 상자(위로 반 높이 옮김). Convex는 점을 월드로 옮긴 뒤 수평 2D convex hull과 Z 범위.
- 칠하기(UE `MarkDynamicArea` — `RecastNavMeshGenerator.cpp:4878–5030`): agent 반경 r만큼 수평으로 넓힌다(Box ±r, Cylinder 반경 + r, Convex는 UE `GrowConvexHull` — 변을 바깥으로 r 옮긴 직선의 교점, `:1238–1330`). 높이는 아래로 cellHeight, 위로 cellHeight(UE `bUseExtraTopCellWhenMarkingAreas` 기본 참). Cylinder는 UE 식 그대로 중심을 (위 − 아래 넓힘)/2 옮기고 높이를 그 두 배만큼 늘린다(위·아래가 같아 그대로다). 칠하기는 upstream `rcMarkBoxArea`·`rcMarkCylinderArea`·`rcMarkConvexPolyArea`(Null span은 건너뛴다), 바꾸기는 같은 판정에서 area가 `replaceArea`인 span만 바꾼다(Rocks 구현 — UE `dtReplaceBoxArea` 등). Null로 칠하면 구멍이다.
- 순서(UE `SortAreasForGenerator` — `RecastNavMesh.cpp:1143–1199`): 바꾸기 modifier가 뒤, 그 안에서 area 이동 비용 오름차순, 진입 비용 오름차순 — 비싼 area가 나중에 칠해 이긴다. 같으면 수집 순서다(안정 정렬 — 4.4절 차이 15).
- LowHeight를 바꾸는 modifier는 칠하지 않는다(낮은 높이 area 표시가 없다 — 차이 6. UE도 `bMarkLowHeightAreas` 거짓이면 low pass modifier를 건너뛴다). 빌드마다 Warning 한 번.
- tile 분배: 넓힌 모양 경계가 tile(가장자리 포함)과 겹치는 modifier만 그 tile에 칠한다(삼각형과 같은 CSR 분배).
- 검사: area·replaceArea 번호가 area 표 밖, 비유한 좌표, 음수 크기, 점 3개 미만 Convex는 빌드 `InvalidArgument`(Warning).

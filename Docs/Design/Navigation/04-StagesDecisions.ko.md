# 내비게이션 — 4. 단계·결정

[목차](README.ko.md)

## 4. 단계·결정

### 4.1 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| NV1 | World 없는 핵심: Recast 반입, 설정, tile 빌드, 동기 질의(4.2절) | 없음 |
| NV2 | World 연결: World 접점 `NavigationSystem`, Primitive 내비 관여 필드, 형상 수집(물리 원소·정적 메시 원천), `NavMeshBoundsVolume`, `NavigationWorldSubsystem` 시작 빌드(`Static`), worker 병렬 tile 빌드, 프로젝트 설정(지원 agent 목록 — UE `SupportedAgents`) | NV1, 물리 충돌 원소 |
| NV3 | area·filter(3.6절), modifier volume(UE `ANavModifierVolume`), `dynamicObstacle` | NV2 |
| NV4 | 동적 갱신(2.5절): dirty 영역, worker 다시 짓기·commit·navmesh 판, `DynamicModifiersOnly`·`Dynamic`(같은 빌드 경로 — ND6), invoker 입력 | NV3 |
| NV5 | 쿠킹 저장·로드(레벨 패키지의 navmesh 데이터), 미상주 tile 결과 상태 | NV2, 레벨 패키지 |
| NV6 | off-mesh link(UE `ANavLinkProxy`·`FNavigationLink` 데이터), 비동기·sliced 질의, 경로 무효화 통지, `RandomPointInNavigableRadius` | NV4 |
| NV7 | crowd(DetourCrowd — UE `UCrowdManager`) | NV6 |
| NV8 | 디버그 표시(UE `UNavMeshRenderingComponent` 몫) | NV2, CR23(렌더 RS13) |

CR30이 NV6까지 끝나면 AI 컨트롤러(CR39) → AI 런타임(CR31) → CM16 순이다. 단계마다 설계 세부 → 구현 → 리뷰어 1명 → 커밋·push.

### 4.2 NV1 구현 세부

**NV1a 반입**
- `Engine/Source/ThirdParty/Recast/recastnavigation-1.6.0/`에 upstream v1.6.0의 `Recast/`·`Detour/`(Include·Source)와 `License.txt`. `Recast.Build.cs`(`ThirdPartyModuleRules`)와 `ThirdParty.json`(소스·정의 `DT_POLYREF64`·라이선스 zlib·파일 hash·Rocks 수정 목록).
- Rocks 수정(ND4 — UE도 같은 자리를 고쳤다): `dtNavMeshQuery::findPath`에 heuristic 배율·비용 상한 인자를 더하고(upstream은 `H_SCALE` 0.999 고정·상한 없음), `endRef` 0을 받아 투영하지 않은 끝점을 heuristic 목표로 부분 경로를 찾게 한다(UE `NM/Private/Detour/DetourNavMeshQuery.cpp:1636–1641`·`2084–2092`). 수정은 `ROCKS:` 주석과 `Rocks.patch`로 남기고 `ThirdParty.json`에 적는다.
- `Navigation` 모듈 골격: `Navigation.Build.cs`(공개 ObjectRuntime·CoreTypeBindings — 설정 struct 리플렉션·Vec3d 범위, 비공개 Recast), 로그 범주 `LogNavigation`·`LogNavigationRecast`(rcContext 경고·오류), 처음 지을 때 Recast·Detour 할당·assert hook(2.3절 — Core `LibraryHeap`, 블록 앞 크기 머리는 그 힙이 둔다), 모듈 할당기 `NavigationAllocator()`.

**NV1b 설정·빌드**
- 공개(`Navigation/`): `NavAgentSettings`·`NavMeshGenerationSettings`(리플렉션 struct — 2.1·2.2절, ids 등록), `NavRegionPartitioning`(리플렉션 enum), `NavGeometry`(월드 삼각형: `Array<Vec3d> vertices`, `Array<uint32> indices` — 리플렉션 없음), `NavMesh`(이동만 되는 소유 객체 — Detour navmesh·게임 스레드 질의 context·원점·설정 사본), `NavMeshBuilder::Build(geometry, bounds, agent, generation) → Result<NavMesh>`.
- 비공개: 좌표 변환(1.3절 — 원점 빼기·축 바꾸기·감김 뒤집기), Recast 설정 사상·tile 빌드(2.3절), `rcContext` 로그 연결.
- NV1은 빌드 경계 안 tile을 차례로 짓는다(worker 병렬은 NV2). tile 빌드는 서로 독립이라 NV2가 job으로 나눈다.

**NV1c 질의**
- `NavMesh`의 `FindPath`·`ProjectPoint`·`Raycast`(점을 품는 poly 찾기 포함)·`RandomReachablePointInRadius`(3장), `NavPath::Length`·`Cost`. 결과 표지 `partial`·`outOfNodes`·`truncated`·`startNotNavigable`. 공개 형식 `NavPathQuery`·`NavPathResult`·`NavPath`·`NavPathPoint`·`NavLocation`·`NavRaycastResult`·`NavQueryResult`·`NavPolyRef`.
- 기본 filter는 Detour 기본(`dtQueryFilter` — 모든 area 비용 1, 걷기 flag 포함)이다. area 비용 표는 NV3이다.
- `ProjectPoint`·`RandomReachablePointInRadius`의 오류: `InvalidArgument`(비유한·음수 인자), `NotFound`(찾지 못함), `NotReady`(빈 navmesh — Warning).
- Detour 임의 점 함수는 문맥 없는 함수 포인터(`float(*)()`)를 받으므로, 호출 동안만 스레드 지역 변수에 호출자 난수원을 둔다.

### 4.3 결정

| ID | 항목 | 결정 | 근거 |
|---|---|---|---|
| ND1 | 라이브러리 | upstream Recast·Detour 1.6.0을 반입한다. UE `Navmesh` 모듈(Epic이 고친 Recast)은 들이지 않는다 | EIP 19절. UE 소스는 Epic 라이선스라 옮길 수 없다. 필요한 UE 확장은 Rocks 수정으로 따로 단다 |
| ND2 | 좌표 정밀도 | float 그대로 쓰고 navmesh 원점 상대 좌표를 넘긴다(1.3절) | upstream은 float뿐이다. 원점 상대면 41 km 안에서 0.5 cm 간격. World Partition 큰 월드는 CR22 때 navmesh를 나눈다 |
| ND3 | navmesh 데이터 소유 | 설정은 프로젝트 설정(NV2 — UE도 `SupportedAgents`·RecastNavMesh 설정이 config다), 실행 navmesh는 subsystem이 소유한 native 객체, 쿠킹 데이터는 레벨 패키지(NV5). UE처럼 navmesh를 레벨에 놓인 Actor로 두지 않는다 | Rocks World 객체 수 규칙과 편집 단순성. UE `ARecastNavMesh`도 자동 생성·편집 숨김 Actor다(`bAutoCreateNavigationData`) |
| ND4 | Detour 수정 | `findPath`의 heuristic 배율·비용 상한만 고친다(UE `HeuristicScale`·`CostLimit`) | UE 동작을 맞추는 최소 수정 |
| ND5 | 설정 값 검사 | 범위 밖·비유한은 빌드가 `InvalidArgument`로 거부한다 | 잘못된 값을 조용히 고치지 않는다 |
| ND6 | 빌드 경로 | 정적·동적 모두 upstream 직접 경로(heightfield → region → contour → poly mesh → detail mesh) 하나로 tile 전체를 짓는다. DetourTileCache(압축 layer)는 쓰지 않는다 | 정적 tile과 동적 tile의 다각형화가 같아야 한다. upstream tile cache builder에는 detail mesh가 없다(UE가 더했다). modifier만 바뀌어도 tile을 다시 짓는 비용은 NV4에서 재서 필요하면 그때 layer 경로를 더한다 |

### 4.4 UE와 다른 점

1. 좌표가 float 원점 상대다(ND2). UE는 Recast를 double로 고쳐 쓴다.
2. 설정 범위 밖 값을 거부한다(ND5). UE는 편집기 meta clamp로 고치고 config 값은 검사하지 않는다.
3. UE가 Recast·Detour에 더한 계층 경로·segment link·자동 jump link·해상도별 tile·`ChunkyMonotone` 분할은 없다(1.1절).
4. node pool이 모자란 부분 경로는 결과 표지 `outOfNodes`로, 경로 버퍼가 모자란 경로는 `truncated`로 알린다(3.1·3.2절). UE는 부분 경로로만 돌려주고 버퍼는 동적이다.
5. 빌드 경로가 upstream 직접 경로다(ND6). UE는 heightfield layer를 만들고 tile cache builder로 layer마다 다각형화한다 — 같은 입력에서 다각형 모양이 다를 수 있다(경로 결과는 같은 걸을 수 있는 영역).
6. UE 고친 거르기 가운데 ledge 경사 거르기 방식·낮은 높이 area 표시는 없다(2.3절 4). 경계 밖 voxel 거르기는 UE와 같다(2.3절 2).
7. span 높이가 upstream 13 bit라 빌드 경계 높이 범위가 8191 cell(기본 cellHeight 10이면 약 819 m)을 넘으면 거부한다(2.3절). UE는 29 bit로 넓혀 쓴다.

### 4.5 시험(NV1)

`Navigation/Tests/NavMeshBuildTests.cpp`·`NavMeshQueryTests.cpp`(World 없음 — 삼각형을 직접 만든다):
- 설정: UE 기본값, 범위·비유한 거부.
- 좌표·감김: 바닥 사각형(앞면 위)은 navmesh가 생기고 투영이 바닥 높이다. 뒤집은 감김(아래를 향함)은 걸을 수 없다. 원점이 먼 경계(10 km 밖)도 같은 결과다. 축 부호: +X·+Y 사분면에만 있는 L자 바닥에서 투영·경로 점의 X·Y가 입력과 같은 사분면이다(X·Y 부호 바뀜을 잡는다). 범위 상자의 높이 성분이 Z로 간다(높이 범위만 큰 상자로 위 층을 찾는다).
- 빌드: 여러 tile에 걸친 바닥에서 tile 경계를 넘는 경로가 `Success`다. 빈 경계(삼각형 없음)는 tile 없는 navmesh다. 경계보다 넓은 바닥은 경계 안에만 navmesh가 생긴다(경계 밖 점은 `NotFound`). Recast 한도(tile heightfield 16381·아주 큰 tileSize·agent 높이 8191 cell·경계 높이 8191 cell)를 넘으면 `InvalidArgument`. Monotone·Layers 분할도 상자를 돌아가는 경로를 낸다.
- agent: 벽 가까운 점의 투영은 벽에서 반경 이상 떨어진다(침식). 높이 30 cm 단은 오르고 50 cm는 못 오른다(maxStepHeight 35 — voxel 문턱은 ceil(35/10) = 4칸이라 35–40 cm 사이는 단언하지 않는다). 40° 경사는 걷고 50°는 못 걷는다(maxSlope 44). 천장이 agent 높이보다 낮은 틈은 막힌다.
- 경로: 가운데 상자를 돌아간다(경로 길이 > 직선, 점이 상자를 반경만큼 비켜 간다). 끊어진 섬으로 가는 경로는 `allowPartialPaths`면 `Success`·`partial`, 아니면 `Fail`. 끝점이 navmesh 밖이면 `requireNavigableEndLocation`이 `Fail`, 거짓이면 부분 경로. 비용 상한이 작으면 부분 경로, 전체 비용보다 크면 같은 전체 경로. node pool이 작으면(하한 4) `outOfNodes`. (`truncated`는 버퍼가 넘칠 수 없어 시험하지 않는다 — 3.1절.) 시작점이 navmesh 밖이면 `Error`·`startNotNavigable`. 시작점 = 끝점이면 점 하나 `Success`. 끝점이 navmesh 밖이고 `requireNavigableEndLocation` 거짓이면 끝점 쪽으로 가장 가까이 간 부분 경로.
- 투영: 범위 밖이면 `NotFound`. raycast: 막힘(`hitPoly` 있음)·안 막힘·시작점이 navmesh 밖(시작점에서 hit)·두 층이 겹친 곳에서 시작점을 품는 층(수평으로 더 가까운 이웃 poly가 아닌)에서 시작. 임의 점: navmesh 위이고 원과 닿는 이어진 poly 위(끊어진 섬에는 나오지 않는다), 같은 seed면 같은 점, 음수 반경 거부.
- NV2 시험 목록에 넣을 것: 거울 transform(음수 행렬식) 바닥도 걸을 수 있다.

### 4.6 개정 이력

- 개정 1(2026-12-10): 처음 설계 — 범위·모듈·좌표(1장), 생성 설정과 tile 빌드(2장), 질의(3장), 단계 NV1–NV8·NV1 세부·결정 ND1–ND6(4장). 리뷰어 1명 교차 검증 반영(끝점 밖 부분 경로 Detour 수정, 빌드 경로 하나 ND6, 감김·거울·범위 축 규칙, 시작점 밖 `Error`·같은 점·한 poly 끝점, 경로 버퍼 `truncated`, 점을 품는 poly 찾기, 임의 점은 원 밖일 수 있음, 값 범위 정정, 시험 보강).
- 개정 2(2026-12-10): NV1 구현 반영 — agent 이름은 NV2로, `maxSearchNodes` 하한 4(Detour node hash), 할당 hook은 Core `LibraryHeap`·처음 지을 때 한 번, `truncated`는 방어 표지(시험 없음), 경로 비용 정의(구간 거리 × area 비용), raycast 결과 상태, 질의 오류 코드, 모듈 의존(ObjectRuntime·CoreTypeBindings).
- 개정 3(2026-12-10): NV1 리뷰 반영 — 경계 밖 voxel 거르기(UE `ApplyVoxelFilter`), Recast 한도 거부(span 높이 8191·heightfield 16381·경계 높이 — 4.4절 차이 7), raycast buffer 모자랄 때 `hitPoly` 다시 찾기, 임의 점 Detour 실패 Warning, 삼각형 훑기 O(tile × 삼각형)은 NV2·섞인 area 경로 비용은 NV3, 시험 보강.

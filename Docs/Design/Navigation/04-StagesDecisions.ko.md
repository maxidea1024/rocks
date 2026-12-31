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
| NV5 | 쿠킹 저장·로드(레벨 패키지의 navmesh 데이터), 미상주 tile 결과 상태(5장 — NV5a0·a·b·c·d) | NV2, 레벨 패키지 |
| NV6 | off-mesh link(UE `ANavLinkProxy`·`FNavigationLink` 데이터), 비동기 질의, 경로 무효화 통지, `RandomPointInNavigableRadius`(6장 — NV6a1·a2·b·c·d) | NV4 |
| NV7 | crowd(DetourCrowd — UE `UCrowdManager`), sliced 경로 질의(crowd 경로 대기열 — ND32)(7장 — NV7a1·a2·a3·a4·b1·b2) | NV6 |
| NV8 | 디버그 표시(UE `UNavMeshRenderingComponent` 몫 — 9장, NV8a·b·c) | NV2, CR23(렌더 RS13 — 끝) |
| NV9 | 월드 스트리밍 셀의 navigation 데이터(8장 — NV9a·b·c·d·e) | NV5, 월드 스트리밍 WS7 |
| NV10 | 시험용 Actor와 링크 정의 그리기, 모서리 띄우기(10장 — NV10a·b·c·d, 구현) | NV6, NV8 |
| NV11 | heightfield 입력과 지형 아래 채우기(11장 — NV11a·b, 구현) | NV5, PH13 |
| NV12 | 맵별 설정(12장 — NV12a·b 구현) | NV5, WT6 |
| NV13 | 인스턴스 정적 메시 입력과 형상 내보내기 값(13장 — NV13a·b·c 구현·빌드 전, NV13d 측정 남음) | NV11, NV12, CM6 |
| NV14 | `DynamicModifiersOnly`를 저장한 tile 표면에서 다시 짓기(14장 — 설계) | NV13 |
| NV15 | Strata에서 navmesh 짓기(설계 전, 14.12절): a 짓는 함수를 `NavigationSystem`에 둠, b 편집 World의 자동 갱신(`TickInEditor`)과 켜고 끄는 설정, c Build 메뉴의 Build Paths | NV15a는 없음 |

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
| ND7 | 질의 값 형식 자리 | `NavPathQuery`·`NavPathResult`·`NavPath`·`NavPathPoint`·`NavLocation`·`NavRaycastResult`·`NavQueryResult`·`NavPolyRef`·`NavAgentProperties`는 World 모듈(`World/Navigation/`)에 둔다. `Navigation` 모듈이 그 형식을 쓴다 | World 접점 `NavigationSystem`과 이동·AI 컴포넌트(CM16)가 `Navigation` 모듈 없이 질의한다(물리 `HitResult`가 World에 있는 것과 같다) |
| ND8 | convex·쿠킹 형상 표면 | convex 점의 hull 삼각형과 쿠킹 형상(convex·삼각형 메시)의 삼각형은 Physics 모듈 함수가 낸다(Jolt hull·형상 복원) | UE도 Chaos 형상에서 꺼낸다(`RecastNavMeshGenerator.cpp:394–543`). hull 생성을 따로 구현하지 않는다(공용 기능 중복 금지). Release 쿠킹 원소는 점이 없어 물리 형상만 원천이다 |
| ND9 | area 정의 | 기본 area 넷은 고정 값이고 프로젝트 area는 `NavigationSettings::areas` 표에 이름으로 더한다. 번호는 설정 순서다 | Rocks에는 UClass 기본 객체 config가 없다. 데이터 표면 번호가 결정적이고 쿠킹·도구가 읽기 쉽다 |
| ND10 | Detour filter | `DT_VIRTUAL_QUERYFILTER`로 `dtQueryFilter`를 상속한 Rocks filter가 진입 비용·제외 area를 낸다. `findPath`는 누적 비용을 더 돌려준다(ND4 수정 확장) | upstream 확장점을 쓰고 Detour 본문 수정을 늘리지 않는다. UE는 Detour filter 본문을 고쳤다. 정의는 `Recast.Build.cs` 공개 정의라 Detour·Rocks·시험·쿠커가 같은 배치를 본다(Rocks 비공개 헤더가 정의 없으면 `#error`). 가상 호출 비용은 NV3b에서 경로 질의 시간을 전후로 재서 기록한다. upstream sliced 경로(`initSlicedFindPath`)는 heuristic 배율·비용 상한·누적 비용이 없으므로 sliced 질의(NV6)는 같은 수정이 필요하다 |
| ND11 | area 참조 | modifier·filter는 area를 `Name`으로 가리킨다(빈 이름의 뜻은 쓰는 자리가 정한다 — volume은 Null, 장애물은 Obstacle) | 지원 agent 이름과 같은 방식. UE의 클래스 참조 대신 설정 표 이름 |
| ND12 | 동적 갱신 단위 | dirty 영역이 겹치는 tile을 처음 빌드와 같은 tile 함수로 통째로 다시 짓는다(형상·modifier 바뀜 모두 — ND6). tile 입력은 nav element 색인으로 tile 범위만 handle 순서로 모은다(증분 tile = 전체 빌드 tile). 경계 volume 바뀜도 tile 단위이고, 고정한 원점·높이 범위·tile pool을 넘을 때만 지연 뒤 전체를 다시 짓는다. |
| ND13 | nav element 색인 | Navigation 비공개 `NavElementIndex`(SpatialIndex `LooseOctree`)가 관여 Primitive·장애물·volume의 AABB를 쥔다. World는 Primitive 등록·해제·데이터 바뀜을 `NavigationSystem`에 알리고(관여 판정은 받는 쪽), 이동은 받는 쪽이 켠 `navigationTracked` 표지가 참일 때만 알린다. World 쪽 공간 색인은 만들지 않는다. |

### 4.4 UE와 다른 점

1. 좌표가 float 원점 상대다(ND2). UE는 Recast를 double로 고쳐 쓴다.
2. 설정 범위 밖 값을 거부한다(ND5). UE는 편집기 meta clamp로 고치고 config 값은 검사하지 않는다.
3. UE가 Recast·Detour에 더한 계층 경로·segment link·자동 jump link·해상도별 tile·`ChunkyMonotone` 분할은 없다(1.1절).
4. node pool이 모자란 부분 경로는 결과 표지 `outOfNodes`로, 경로 버퍼가 모자란 경로는 `truncated`로 알린다(3.1·3.2절). UE는 부분 경로로만 돌려주고 버퍼는 동적이다.
5. 빌드 경로가 upstream 직접 경로다(ND6). UE는 heightfield layer를 만들고 tile cache builder로 layer마다 다각형화한다 — 같은 입력에서 다각형 모양이 다를 수 있다(경로 결과는 같은 걸을 수 있는 영역).
6. UE 고친 거르기 가운데 ledge 경사 거르기 방식·낮은 높이 area 표시는 없다(2.3절 4). 경계 밖 voxel 거르기는 UE와 같다(2.3절 2).
7. span 높이가 upstream 13 bit라 빌드 경계 높이 범위가 8191 cell(기본 cellHeight 10이면 약 819 m)을 넘으면 거부한다(2.3절). UE는 29 bit로 넓혀 쓴다.
8. `NavMeshBoundsVolume`에 지원 agent 마스크(UE `SupportedAgents`)가 없어 모든 경계가 모든 agent에 쓰인다(필요해지면 NV3에 더한다).
9. 질의 충돌이 없는 원소는 내지 않는다(UE는 원소별 충돌 켬을 보지 않는다).
10. 거울 transform에서 기본 도형·convex도 감김을 뒤집는다(UE는 삼각형 메시만 뒤집는다 — 거울 상자 윗면이 걸을 수 없게 되는 UE 동작을 고친다).
11. 정적 메시는 body 충돌 원소를 낸다. UE는 `UStaticMesh::bHasNavigationData`로 거르고 `NavCollision`이 있으면 그것을 먼저 낸다(`StaticMeshComponentHelper.h:353–358`·`446–457`) — 메시 내비 전용 충돌은 필요해지면 메시 에셋 단계에서 더한다.
12. 경계 밖 voxel 거르기는 넓힌 경계와 가장자리 포함 heightfield의 겹침으로 경계 목록을 고르고, 경계값을 포함하며(UE `FBox::IsInside`는 엄격), span 모서리 쌍이 Recast (x, y)·(x + 1, y + 1)이고, 경계가 tile을 다 품어도 거른다(UE는 넓히지 않은 경계·border 없는 tile로 고르고 다 품으면 건너뛴다 — `RecastNavMeshGenerator.cpp:1820–1834`·`2338–2384`). 차이는 경계 가장자리 한 cell·침식 여유 안이다.

13. 기본 area 값과 기본 장애물 area(Obstacle)는 고정이다(ND9). UE는 config로 기본 area 클래스 값도 바꾸고 `SetDefaultObstacleArea`로 장애물 area를 바꾼다. meta area(`NavAreaMeta_SwitchByAgent`)·area 지원 agent 마스크는 없다.
14. filter의 모르는 area 이름은 질의 `Invalid`다(3.6절). UE는 그 항목을 건너뛴다.
15. modifier 순서에서 같은 값은 수집 순서다(2.6절 — NV3: Actor 차례, Actor 안에서는 `NavModifierVolume` 먼저·컴포넌트 차례, 컴포넌트 안에서는 원소 배열 순서. NV4a부터 요소 handle 순서·원소 배열 순서). UE 정렬은 불안정하고 장애물 원소는 상자 → 캡슐 → convex → 구 순서로 만든다(`NavigationModifier.cpp:976–1033`).
16. 장애물 구 원소 modifier는 원소 center를 쓴다. UE `CreateAreaModifiers`는 구 center를 빠뜨린다(`NavigationModifier.cpp:1024–1029`).
17. `NavModifierVolume`에 `NavMeshResolution`이 없고(채우기 막기는 11.3절) area 없음(UE `AreaClass` None — modifier를 내지 않는다)을 나타낼 수 없다(빈 이름은 Null). modifier `bExpandTopByCellHeight`(위 넓힘은 UE 기본 `bUseExtraTopCellWhenMarkingAreas` 참으로 늘 한다)와 filter의 `MaxSearchNodes`·`bInstantiateForQuerier`·meta filter·backtracking은 필요해지면 더한다. `UNavModifierComponent`·`bIncludeAgentHeight`는 개정 87(2.7절)이다.
18. 아래를 향한 원기둥 modifier(뒤집힌 캡슐·구 장애물, 거울 scale.z)는 원기둥이 실제로 있는 자리를 칠한다. UE는 원점을 밑면으로 두어 위쪽 공간을 칠한다.
19. `GrowConvexHull`의 평행 판정은 교점 식의 분모 0이다. UE는 교점이 원점(0, 0)이면 평행으로 본다.
20. 장애물 Convex 원소 modifier는 원소 center·rotation을 점에 적용한다(물리 body·삼각형 경로와 같다). UE `CreateAreaModifiers`는 `VertexData`에 컴포넌트 transform만 쓴다(`NavigationModifier.cpp:1003–1015`).
21. 경계 volume 바뀜이 고정한 원점 범위·높이 범위·tile pool을 넘으면 지연 뒤 navmesh 전체를 다시 짓는다(ND12 — Recast 높이 범위가 navmesh에 하나다). UE는 원점 offset 고정·tile pool 설정으로 언제나 `NavigationBounds` dirty tile만 더하거나 지운다. dirty 처리는 Tick마다 묶는다(UE 60 Hz).
22. World는 등록·해제·값 바뀜을 모든 Primitive에 알리고 navigation system이 관여를 본다(NV4a1 — 관여 → 아님 전이를 받는 쪽이 본다). UE는 `bCanEverAffectNavigation`이 거짓이거나 관여가 아니면 `OnComponentRegistered`를 부르지 않고 해제는 `bCanEverAffectNavigation`일 때만 보낸다(`PrimitiveComponent.cpp:670–688`·`738–752`). 등록·해제마다 가상 호출과 종류 판정(volume 상자 확인·profile 해석)이 더해진다(`Static`이면 판정 없이 돌아간다).
23. invoker(NV4c): `INavigationInvokerInterface`·`Priority`(실험)·`InvokersMaximumDistanceFromSeed`·`InvokerTilePriorityBump*`가 없다. 반경 오류는 clamp 대신 거부다. 경계 tile 범위 밖 좌표는 활성 집합에 넣지 않고, 활성 집합에서 빠진 좌표의 짓는 중 결과는 버린다(UE는 빈 tile을 짓고, 지운 뒤 끝난 결과가 다시 붙는다 — TODO 6076). 활성 모드가 아니어도 invoker를 갱신해 그 위치를 대기 정렬 seed로 쓴다(UE는 활성 모드에서만 갱신하고 seed는 player pawn뿐이다). 활성 모드 전체 빌드·경계 바뀜 뒤에는 다음 Tick에 바로 갱신한다(UE 원점은 경계와 무관한 고정 값이라 활성 좌표가 그대로 맞다). World Partition 갈래(`bIsWorldPartitioned`)는 없다. agent는 32개까지다(UE `FNavAgentSelector`는 최상위 bit가 초기화 표지라 31개).
24. Editor World는 `generateOnlyAroundInvokers`와 상관없이 전체를 짓는다. UE는 편집기에서도 활성 집합만 지어 invoker가 없으면 빈 navmesh다.
25. nav 관여 component modifier는 root 변환과 주인 Actor의 Primitive 등록·해제·값 바뀜·표지 켜진 Moved를 따라 다시 모은다(ND58). UE는 root가 관여이면 root octree 항목에 붙어 root 갱신만 따르고, 아니면 root `TransformUpdated`만 따른다 — 다른 주인 Primitive의 모양 바뀜은 다음 bounds 계산까지 옛 모양이다. 표지 0인 root 아닌 Primitive의 상대 이동은 둘 다 따르지 않는다(같은 한계).
26. `bAttachToOwnersRoot`·`ForceNavigationRelevancy`·`GetNavigationParent`가 없다 — 요소는 component마다 따로이고 색인 상자는 낸 modifier의 AABB다(UE는 component bounds를 따로 계산해 두고 회전한 failsafe 상자를 덮지 못할 수 있다).
27. nav 관여 component 등록·갱신은 Tick 처음에 묶어 모은다(ND57 — 같은 프레임의 여러 바뀜이 한 번).
28. `UseAgentHeight` dirty 영역은 높이 범위 검사 전에 아래로 넓힌다(2.7.2절). UE `GrowDirtyBounds`는 navigable 경계로 자른 뒤라 빌드 높이 범위 위쪽 agent 높이 안 영역을 버린다 — Rocks는 그 tile을 다시 짓는다(같은 결과, 다시 짓기가 더 많을 수 있다). nav modifier component는 주인 원소 하나의 실패를 그것만 건너뛴다(2.7.1절 — UE에는 원소 실패가 없다).

### 4.5 시험(NV1)

`Navigation/Tests/NavMeshBuildTests.cpp`·`NavMeshQueryTests.cpp`(World 없음 — 삼각형을 직접 만든다):
- 설정: UE 기본값, 범위·비유한 거부.
- 좌표·감김: 바닥 사각형(앞면 위)은 navmesh가 생기고 투영이 바닥 높이다. 뒤집은 감김(아래를 향함)은 걸을 수 없다. 원점이 먼 경계(10 km 밖)도 같은 결과다. 축 부호: +X·+Y 사분면에만 있는 L자 바닥에서 투영·경로 점의 X·Y가 입력과 같은 사분면이다(X·Y 부호 바뀜을 잡는다). 범위 상자의 높이 성분이 Z로 간다(높이 범위만 큰 상자로 위 층을 찾는다).
- 빌드: 여러 tile에 걸친 바닥에서 tile 경계를 넘는 경로가 `Success`다. 빈 경계(삼각형 없음)는 tile 없는 navmesh다. 경계보다 넓은 바닥은 경계 안에만 navmesh가 생긴다(경계 밖 점은 `NotFound`). Recast 한도(tile heightfield 16381·아주 큰 tileSize·agent 높이 8191 cell·경계 높이 8191 cell)를 넘으면 `InvalidArgument`. Monotone·Layers 분할도 상자를 돌아가는 경로를 낸다.
- agent: 벽 가까운 점의 투영은 벽에서 반경 이상 떨어진다(침식). 높이 30 cm 단은 오르고 50 cm는 못 오른다(maxStepHeight 35 — voxel 문턱은 ceil(35/10) = 4칸이라 35–40 cm 사이는 단언하지 않는다). 40° 경사는 걷고 50°는 못 걷는다(maxSlope 44). 천장이 agent 높이보다 낮은 틈은 막힌다.
- 경로: 가운데 상자를 돌아간다(경로 길이 > 직선, 점이 상자를 반경만큼 비켜 간다). 끊어진 섬으로 가는 경로는 `allowPartialPaths`면 `Success`·`partial`, 아니면 `Fail`. 끝점이 navmesh 밖이면 `requireNavigableEndLocation`이 `Fail`, 거짓이면 부분 경로. 비용 상한이 작으면 부분 경로, 전체 비용보다 크면 같은 전체 경로. node pool이 작으면(하한 4) `outOfNodes`. (`truncated`는 버퍼가 넘칠 수 없어 시험하지 않는다 — 3.1절.) 시작점이 navmesh 밖이면 `Error`·`startNotNavigable`. 시작점 = 끝점이면 점 하나 `Success`. 끝점이 navmesh 밖이고 `requireNavigableEndLocation` 거짓이면 끝점 쪽으로 가장 가까이 간 부분 경로.
- 투영: 범위 밖이면 `NotFound`. raycast: 막힘(`hitPoly` 있음)·안 막힘·시작점이 navmesh 밖(시작점에서 hit)·두 층이 겹친 곳에서 시작점을 품는 층(수평으로 더 가까운 이웃 poly가 아닌)에서 시작. 임의 점: navmesh 위이고 원과 닿는 이어진 poly 위(끊어진 섬에는 나오지 않는다), 같은 seed면 같은 점, 음수 반경 거부.
- NV2 시험 목록에 넣을 것: 거울 transform(음수 행렬식) 바닥도 걸을 수 있다.

### 4.6 NV2 구현 세부

**NV2a World 접점**
- 질의 값 형식을 `World/Navigation/`으로 옮긴다(ND7, 이름·필드 그대로). `Navigation` 모듈은 `World`에 의존하고 NV1 시험 include를 함께 고친다. `NavPath`·`NavPathResult`는 할당기를 받는 생성자만 둔다(`Array`에 기본 생성자가 없다). 결과는 언제나 구현이 프로세스 수명 `NavigationAllocator()`로 만든다(World 수명 할당기는 World 밖으로 나간 경로의 해제 시점이 위험하다). 결과를 멤버로 쥐는 쪽(CM16 경로 추종)은 `Optional<NavPath>`에 이동해 넣는다 — 할당기를 넘기지 않는다.
- `NavAgentProperties`(UE `FNavAgentProperties` — `E/Classes/AI/Navigation/NavigationTypes.h`): `radius`·`height`(cm, 기본 −1 = 모름 — UE와 같다), `preferredAgent`(`Name` — 지원 agent 이름, 비면 없음. UE `PreferredNavData`는 navigation data 클래스라 Rocks는 agent 이름으로 고른다).
- 추상 `NavigationSystem`(UE `UNavigationSystemV1` 질의 몫): `FindPath(query, agent)`·`ProjectPoint(point, extent, agent)`·`Raycast(start, end, agent)`·`RandomReachablePointInRadius(origin, radius, random, agent)` — 뜻은 3장과 같다. 고른 agent의 navmesh가 없으면 경로·raycast는 `Error`, 투영·임의 점은 `NotReady`다(Warning). `World::GetNavigationSystem`·`SetNavigationSystem`(규칙은 `SetPhysicsScene`과 같다 — Initialized·TearingDown에서만, 다른 접점이 있으면 `AlreadyExists`).
- `PrimitiveComponent::canEverAffectNavigation`(리플렉션 필드, Category Navigation — UE `UActorComponent::bCanEverAffectNavigation`). 기본: Primitive 거짓, ShapeComponent·StaticMeshComponent 참(UE `UShapeComponent`·`UMeshComponent` 생성자), SkinnedMesh 거짓(UE `USkinnedMeshComponent` 생성자가 끈다). `SetCanEverAffectNavigation`·`IsNavigationRelevant()`(2.4절 규칙 — body 충돌 켬에 질의가 있고 Pawn 또는 Vehicle 응답이 Block. ShapeComponent `dynamicObstacle`이면 충돌과 관계없이 관여다 — UE `ShapeComponent.cpp:183–189`).
- Pawn(`Gameplay`): `canAffectNavigationGeneration`(리플렉션 필드, 기본 거짓 — UE `APawn::bCanAffectNavigationGeneration`)과 가상 `UpdateNavigationRelevance()`를 둔다. 컴포넌트 초기화 뒤(UE `PostInitializeComponents` — `Pawn.cpp:131`)와 setter가 부른다. Character는 캡슐에 `SetCanEverAffectNavigation(그 값)`을 한다(UE `Character.cpp:255–259`). 그래서 캐릭터 캡슐은 기본으로 navmesh 장애물이 아니다.
- 형상 바뀜 통지: `NavigationSystem::OnNavigationGeometryChanged(primitive)`. `PrimitiveComponent::UpdateBodyGeometry`(형상 크기 바뀜)와 `StaticMeshComponent::OnLoadedMeshChanged`(메시 바뀜·비동기 읽기 끝 — 물리 상태를 다시 만드는 경로라 `UpdateBodyGeometry`를 지나지 않는다)가 관여 Primitive면 `NotifyNavigationGeometryChanged`로 부른다(weld된 Primitive의 다시 합치기 경로 포함, 등록 전 컴포넌트는 부르지 않는다). 관여 여부가 바뀌는 경로(`SetCanEverAffectNavigation`·충돌 바뀜·편집기 값 수정)의 갱신은 NV4다(UE `UpdateNavigationData`). NV2 구현은 다음 Tick에 모든 agent를 다시 짓는다(Info 로그 — BeginPlay 뒤에 도착한 메시가 조용히 빠지지 않게). NV4가 dirty tile로 바꾼다. (NV4a1이 `OnNavigationElementChanged`·`NotifyNavigationDataChanged`로 대신한다 — 4.10절.)

**NV2b 물리 표면 꺼내기(ND8)**
- Physics 공개 `ExtractBodyElementSurface(element, settings, vertices, indices)`: Convex(점 → hull, 또는 쿠킹 형상 복원)·TriangleMesh(삼각형 그대로, 또는 쿠킹 형상 복원)의 표면 삼각형을 원소 공간(center·rotation 적용, scale 전 cm)으로 배열 뒤에 더한다. 감김은 1.3절 입력 규칙(대수 cross가 바깥)이다. 쿠킹 형식 불일치 규칙은 body 경로와 같다(개발 구성은 점·삼각형으로, Release·원천 없음은 거부 — Warning, 장면 cache가 없어 부를 때마다 남는다). 쿠킹 형상 없는 TriangleMesh는 Release에서도 원천 삼각형을 낸다(Jolt 형상을 만들지 않는다 — body 경로는 거부). 다른 종류와 index가 uint32를 넘는 결과는 `InvalidArgument`다. 정점은 삼각형 사이에 공유되지 않을 수 있고, 원천 메시의 퇴화 삼각형은 남는다(Recast가 걸을 수 없는 면으로 친다). 알려진 한계: hull 경로는 center·rotation을 점에 넣은 뒤 Jolt float(m)로 왕복하므로 center가 크면 정밀도가 준다(10km에 약 0.1cm).
- 구현: 형상을 만들거나 복원한 뒤(`JoltRuntimeLease`를 쥔다 — 쿠킹 함수와 같다) `GetTrianglesStart`에 `inPositionCOM` = 형상 질량 중심(hull은 점을 질량 중심 기준으로 옮겨 저장한다), 회전 단위, scale 1, 상자는 모든 삼각형을 품는 큰 상자(MeshShape는 상자로 거른다)를 준다. 출력은 Jolt 축·m라 `FromJoltDisplacement`로 되돌린다. 축 사상은 행렬식 +1 순환 치환이라 감김이 보존된다. 쿠킹 메시는 언제나 단일 MeshShape다(CompoundShape는 삼각형 꺼내기를 지원하지 않는다).

**NV2c 빌드 확장**
- `NavMeshBuilder::Build(geometry, Span<const Box<double>> bounds, agent, generation, WorkerScheduler* scheduler = nullptr)`: 경계 여럿(UE `InclusionBounds`). 원점은 합 상자 중심(1.3절), 높이 한도는 합 상자 Z 범위(2.3절). 어느 경계와 겹치는 tile만 짓는다. 경계 거르기는 span이 넓힌 경계 **모두**의 밖일 때 지운다(UE `ApplyVoxelFilter`는 tile과 겹치는 경계 목록을 본다 — `RecastNavMeshGenerator.cpp:2282–2356`).
- tile별 삼각형 분배: 삼각형 x·z 경계를 borderSize·cs만큼 넓혀 걸치는 tile마다 삼각형 번호를 넣는다(NV1의 tile마다 전체 훑기 대신).
- scheduler가 있으면 tile을 `ParallelFor`로 짓는다(tile마다 Recast 문맥·작업 buffer). `addTile`은 부른 스레드에서 tile 순서대로 한다 — 결과가 scheduler 유무와 같다. tile 하나라도 실패하면 빌드 전체가 첫 오류로 실패한다.
- 구현: 경계마다 tile 범위를 모아 (ty, tx) 순서로 정렬하고 겹친 tile을 합친다(겹친 경계도 tile은 한 번). tile 수 한도(2^28)는 경계마다 더한 값으로 본다(겹친 경계는 보수적으로 거부될 수 있다). 경계의 tile 범위(가장자리 포함)가 원점에서 2^22 cm(1.3절 float 정밀도 한도)를 넘으면 거부한다(`InvalidArgument` — 떨어진 경계 여럿이면 원점이 그 사이 빈 곳에 놓여 모두 멀 수 있다. UE는 Recast를 double로 쓴다). 경계 없음도 거부한다. 삼각형 분배는 두 번 훑는 CSR이고 겹침 판정은 tile 빌드와 같은 float 범위다(NV1과 같은 tile 삼각형 목록). 넓은 삼각형은 후보 격자 대신 지을 tile을 차례로 본다. 공개 진단 함수 `navigation::AppendTileBytes`(`Navigation/NavMeshTileBytes.h`)가 tile byte를 꺼낸다(결정성 비교 — Recast는 전역 상태 라이브러리라 시험 실행 파일이 그 헤더를 보지 않고, 비공개 헤더는 export하지 않는다).

**NV2d 수집**
- 수집기(`Navigation` 공개 함수 — 아래 구현 줄): World의 Actor·PrimitiveComponent 가운데 `IsNavigationRelevant`인 것의 `BuildBodyGeometry` 원소를 월드 삼각형으로 `NavGeometry`에 더한다.
- 원소(UE `ExportRigidBodySetup` 순서·정점 배치·분할 수 — `RecastNavMeshGenerator.cpp:787–1021`): Box는 8점 12삼각형, Sphere는 16변·9고리 반원 회전(288삼각형 — 극의 퇴화 삼각형 포함, UE와 같다), Capsule은 16변 반구 arc 회전(288삼각형, UE `ExportRigidBodySphylElements` — Rocks `halfHeight`는 반구 포함이라 UE Length = 2(halfHeight − radius)), Cylinder(Rocks 추가 — UE에 없다)는 16변 옆면과 두 뚜껑, Convex·TriangleMesh는 NV2b. **감김**: UE 상자·구·캡슐 index 목록은 대수 cross가 안쪽인 UE 규약으로 쓰여 있으므로 삼각형마다 둘째·셋째 index를 바꿔 1.3절 입력 규약(바깥)으로 낸다. TriangleMesh는 `simpleQuery`가 참일 때만 낸다(UE는 `CTF_UseComplexAsSimple`일 때만 삼각형 메시를 낸다). 그 밖의 원소는 운동 규칙(`DynamicOnly` 포함)과 관계없이 낸다(UE는 ComplexAsSimple에서도 단순 원소를 함께 낸다). TaperedCapsule은 내지 않는다(UE와 같다 — physics asset 전용). 원소 `collisionEnabled`에 질의가 없으면 뺀다(4.4절 차이 9). ShapeComponent `dynamicObstacle`이면 형상을 내지 않는다(UE `ShapeComponent.cpp:168–171` — NV3이 area modifier로 낸다).
- transform: 기본 도형은 원소 transform(center·rotation) 뒤 컴포넌트 월드 transform(scale 포함 — UE `ToMatrixWithScale`). Convex·TriangleMesh는 NV2b가 이미 center·rotation을 적용했으므로 컴포넌트 transform만 한다. 행렬식이 음수면 감김을 한 번 더 뒤집는다(1.3절 — UE는 기본 도형·convex를 뒤집지 않는다, 4.4절 차이 10).
- `NavMeshBoundsVolume`(`Navigation` 모듈 Actor — UE `ANavMeshBoundsVolume`, `NS/Private/NavMesh/NavMeshBoundsVolume.cpp:35–50`): 선언 root `BoxComponent`(충돌 없음·`canEverAffectNavigation` 거짓 — UE NoCollision profile, Mobility Static). 배치 Actor라 리플렉션 stable ID를 등록한다. 경계는 상자의 월드 AABB다. UE `SupportedAgents` 마스크는 없다(모든 agent — 4.4절 차이 8).
- 구현: 공개 함수 셋(`Navigation/NavGeometryExport.h`) — `AppendBodyElementTriangles(element, toWorld, physicsSettings, out)`(원소 하나 — 시험이 World 없이 원소 규칙을 본다), `CollectNavGeometry(world, physicsSettings, out)`, `CollectNavBounds(world, out)`. 컴포넌트 월드 transform은 위치·회전·scale을 따로 쓴다(행렬 분해 없음 — body 경로와 같다, 거울 부호 유지). 원소 하나의 오류(음수·비유한 크기, 표면 꺼내기 실패)는 Warning 뒤 그 원소만 빼고, 할당 실패만 수집 전체를 실패시킨다. 원소 함수는 실패하면 out을 부르기 전 크기로 되돌린다. volume 상자는 Static이라 등록 뒤에는 옮기지 않는다(배치는 Spawn transform·레벨 데이터).
- 리뷰 반영: 크기는 절댓값이고 캡슐 반경은 반높이를 넘지 않는다(물리 body와 같다 — `JoltBodyBuild`). 비유한 크기·center·rotation과 비유한 월드 점(비유한 컴포넌트 transform)은 그 원소만 뺀다(빌드 전체가 `ConvertInput`에서 거부되지 않게). 파괴 요청된 Actor·컴포넌트는 정리 단계 전에도 빠진다. NV4로 미룬 것: 수집 범위를 경계로 줄이기(지금은 월드 전체를 모으고 경계 밖 삼각형은 tile 분배에서 버린다 — UE는 octree), 경계 volume 바뀜 통지(UE `OnNavigationBoundsUpdated`), 원소 표면 cache(convex hull을 재빌드마다 다시 만든다).

**NV2e 설정·subsystem**
- `NavigationSettings`(설정 branch Engine, 섹션 Navigation — UE `UNavigationSystemV1` config): `supportedAgents`(`Array<NavAgentConfig>` — 비면 기본 agent 하나, UE와 같다), `skipAgentHeightCheckWhenPickingNavData`(거짓 — UE 같은 이름). `NavAgentConfig`: `name`(`Name`), `agent`(`NavAgentSettings`), `generation`(`NavMeshGenerationSettings`). 빈 이름·이름 중복·칸 검사 실패는 `Validate`가 `InvalidArgument`다.
- `NavigationWorldSubsystem`(이름 "Navigation" — 호스트가 World Subsystem 목록에 넣는다, 물리와 같다): 만드는 World는 Game·Tryout·Editor다. Initialize에서 `NavigationSystem` 구현을 꽂고 Deinitialize에서 뗀다. Game·Tryout은 `OnWorldBeginPlay`에서 수집하고 agent마다 짓는다(scheduler는 World GC scheduler — 물리 job과 같다). tickable이고 Tick에서 형상 바뀜 통지(NV2a)가 있었으면 다시 짓는다 — 한 Tick의 통지는 한 번으로 모으고, BeginPlay 빌드가 그 전에 쌓인 통지를 지운다(같은 내용을 두 번 짓지 않는다). 메시가 여러 프레임에 걸쳐 들어오면 프레임마다 다시 지을 수 있다(NV4 dirty tile이 줄인다). 공개 `Rebuild()`(편집기·시험 — Editor World는 BeginPlay하지 않는다). agent 하나의 빌드 실패는 Warning 뒤 그 agent의 이전 navmesh를 두고(처음이면 없음 — 일시 실패로 쓰던 navmesh를 잃지 않게) 다른 agent는 계속한다. 수집이 실패하면(할당) Warning 뒤 다음 Tick에 다시 짓는다. 설정은 Initialize 때 한 번 읽는다(실행 중 바뀐 설정은 다음 World부터). 경계 volume의 생김·바뀜은 통지가 없다(NV4).
- agent 고르기(UE `GetNavDataForProps` — `NS/Private/NavigationSystem.cpp:2341–2420`): 지원 agent 설정이 하나 이하면 첫 agent(UE `MainNavData` — 지어진 수가 아니라 설정 수). `preferredAgent` 이름이 맞으면 그것. 모르는 이름이면 Warning 뒤 최적 맞춤(Warning은 World마다 종류별로 한 번 — 질의마다 부르므로). 최적 맞춤은 UE 비교식 그대로다(반경·높이 초과분이 0 → 양수 가장 작음 → 음수 가장 큼 — `skipAgentHeightCheckWhenPickingNavData`면 높이 0). 반경·높이가 −1(모름)이면 Warning이고 같은 비교식으로 고른다. 같은 값이면 뒤의 agent다(UE map 순서). 설정된 agent가 모두 후보다 — UE는 navmesh 생성이 실패해도 등록된 navigation data를 고르므로, 고른 agent의 navmesh가 비면 다른 크기의 navmesh로 대신하지 않고 빈 navmesh 결과다. 맞는 것이 없으면 첫 agent다(UE `:2418`). `bCanFly`는 없다(날기 agent는 후속).
- 구현: 공개 헤더 셋(`Navigation/NavAgentConfig.h`·`NavigationSettings.h`·`NavigationWorldSubsystem.h`). 고르기는 자유 함수 `SelectNavAgent(agents, properties, skipHeightCheck)`다(로그 없이 `NavAgentSelection`의 `unknownName`·`unknownSize` 표지로 알리고 subsystem이 한 번만 Warning을 남긴다). Initialize 전·Deinitialize 뒤 질의는 빈 navmesh 결과다. `BuildCount()`는 형상을 모아 지은 횟수다(시험·진단). 설정 검사는 설정 문맥의 `Validate` 훅이 한다(어긴 층은 얹을 때 거부되고 문맥은 이전 값 — subsystem은 다시 검사하지 않는다). 물리 설정(convex 표면 — NV2b)은 문맥에 `PhysicsSettings`가 있으면 그것, 없으면 기본값이다. 경계 volume이 없으면 Info 뒤 navmesh 없음이다(질의는 빈 navmesh 결과 — 경로·raycast Error, 투영·임의 점 NotReady). 형상 바뀜 통지는 지은 뒤에만 다음 Tick 재빌드를 부른다(Editor World는 `Rebuild()`를 한 번 부른 뒤부터). Sandbox가 subsystem을 등록하고, 쿠커(Commandlet)도 Navigation을 링크한다(BuildTargets 3.10절 쿠커 모듈 집합 — 셰이더 타입은 없다).

### 4.7 시험(NV2)

- 접점: `SetNavigationSystem` 상태 규칙·중복 거부. Primitive 관여: 기본값(Primitive·Shape·StaticMesh), 충돌 끔·Pawn 응답 Ignore면 관여 아님, `dynamicObstacle`이면 충돌 없어도 관여. Pawn: Character 캡슐은 기본으로 관여 아님, `canAffectNavigationGeneration` 참이면 관여.
- 물리 표면: 원점에서 벗어난 상자 점 8개 convex → 12삼각형, 정점이 입력 점과 같고(질량 중심 보정) 모든 삼각형 대수 cross가 바깥. center·rotation 있는 convex는 한 번만 변환된다. 쿠킹 convex·쿠킹 삼각형 메시가 원천과 같은 표면(정점 집합·삼각형 수). 다른 종류는 `InvalidArgument`.
- 빌드: 떨어진 경계 둘이면 사이 tile이 없다(사이 점 투영 `NotFound`, 두 경계 안은 된다). scheduler로 지은 navmesh와 직렬로 지은 navmesh의 tile 데이터 byte가 같다.
- 수집: Box·Sphere·Capsule·Cylinder·Convex·TriangleMesh 원소마다 삼각형 수(UE 분할 수)와 바깥 감김(상자 윗면이 걸을 수 있다), 회전·scale transform, 거울 scale도 바깥 감김, `simpleQuery` 거짓 삼각형 메시·TaperedCapsule·질의 없는 원소·`dynamicObstacle` 형상은 빠진다. ComplexAsSimple 메시는 삼각형 메시와 단순 원소가 함께 나온다. 관여 아닌 Primitive는 빠진다.
- subsystem: World에 바닥 상자·경계 volume을 두고 BeginPlay 뒤 `GetNavigationSystem()->FindPath`가 `Success`. 경계 volume이 없으면 질의가 `Error`. BeginPlay 뒤 관여 Primitive의 형상이 바뀌면(상자 크기 — 늦게 읽힌 메시와 같은 경로) 다음 Tick에 다시 지어 반영된다. agent 둘(반경 다름)이면 `NavAgentProperties`가 고른 navmesh로 좁은 틈 통과가 갈린다. agent 고르기: 설정 하나면 언제나 그것, −1 속성, 모르는 이름(Warning 뒤 최적 맞춤). 설정 검사(빈 이름·중복).

### 4.8 NV3 구현 세부

**NV3a area 표·modifier 빌드**
- 공개(`Navigation/`): `NavAreaDefinition`(리플렉션 struct — 3.6절, ids), 기본 area 상수(번호·이름 문자열·값), `NavAreaTable`(이동만 되는 값 — `Create(NamePool*, Span<const NavAreaDefinition>) → Result`, 번호·이름 찾기, 이동·진입 비용·flag 배열), `NavAreaModifier`·`NavAreaShape`(리플렉션 없음), `NavGeometry::modifiers`·`modifierPoints`, 모양 멤버 `NavGeometry::AddBoxModifier(localBox, toWorld, area, replace)`·`AddCylinderModifier(radius, height, toWorld, ...)`·`AddConvexModifier(points, toWorld, ...)`(2.6절 모양 규칙 — 시험과 수집이 같이 쓴다. 비유한 값·뒤집힌 상자·잘못된 transform·번호 64 이상은 `InvalidArgument`). `NavMesh::PolyArea(ref)`·`PolyFlags(ref)`(UE `GetPolyAreaID`·`GetPolyFlags` — 없는 navmesh `NotReady`, 잘못된 ref `InvalidArgument`).
- `NavMeshBuilder::Build(geometry, bounds, agent, generation, areas, scheduler)`: area 표를 받는다(기본 인자 없음 — 기본 area만이면 `NavAreaTable()`). modifier 준비(검사·넓힘·Recast 좌표·정렬)는 빌드마다 한 번, tile마다 침식 뒤 그 tile 범위와 겹치는 modifier를 차례로 훑어 칠한다(tile별 분배 표 없음 — modifier 수가 적다). poly flag는 표의 area flag다. navmesh가 표 사본을 쥐고 `Areas()`로 보인다.
- 비공개(`NavAreaMarking`): 칠하기·바꾸기 셋(2.6절 UE 판정 이식), `GrowConvexHull`·2D hull·점 합치기. area 번호는 설정 순서라 쿠킹 navmesh(NV5)는 번호를 쿠킹 데이터에 고정하고 로드 때 표와 맞춰야 한다.

**NV3b filter·질의**
- World 공개 `NavQueryFilter`·`NavFilterArea`(리플렉션 struct, ids — 3.6절). `NavPathQuery::filter`·`NavigationSystem` 질의 인자 `filter`.
- `Navigation` 비공개 Rocks Detour filter(ND10 — `Recast.Build.cs` 공개 정의 `DT_VIRTUAL_QUERYFILTER`, `ThirdParty.json` 정의 목록, 비공개 헤더 `#error` 가드), navmesh 기본 filter(빌드 때 표에서), 질의마다 filter 해석(덮어쓰기 없으면 기본 filter를 그대로 쓴다 — 할당 없음, 덮어쓰기는 navmesh의 질의 filter 자리에 기본 filter를 복사해 적용). 측정(Release, 12000 × 12000 cm 바닥·상자 121개, `maxSearchNodes` 8192, 대각 경로 2000회 평균의 다섯 번 최소): 비가상 Detour 기본 filter 87.0 µs → 가상 Rocks filter 90.8 µs(+4%, A* `passFilter`·`getCost` 가상 호출 — 진입 비용·제외 area를 위해 받아들인다).
- filter 규칙은 Detour 형식 없는 비공개 `NavFilterCosts`(비용·flag·lowest 이력·`ApplyQueryFilter`)이고 `NavDetourFilter`는 Detour 가상 함수에서 그 규칙을 부르는 얇은 층이다(NV3b 리뷰 반영 — 시험이 Detour 헤더 없이 규칙을 직접 본다. Recast는 Navigation 비공개 의존이라 시험 대상에 헤더가 없다). 질의 filter는 navmesh의 `queryCosts`에 적용한 뒤 `queryFilter`에 옮긴다.
- Rocks.patch: `findPath`가 누적 비용(`float* pathCost`, null 허용)을 돌려준다(끝 node — 부분 경로면 가장 가까운 node의 누적 비용). `NavPath::cost`는 이 값이다(3.2절).

**NV3c 수집·설정**
- `NavigationSettings::areas`(`Array<NavAreaDefinition>` — 검사는 3.6절). subsystem은 Initialize에서 area 표를 만든다(기본 area 이름은 World registry pool에 넣는다). `ConfigContext::Names()`(설정 문맥 Registry의 pool — 공개 접근자 추가)와 World registry pool이 다르면 Debug, World pool이 없으면 Warning(3.6절).
- ShapeComponent `dynamicObstacleArea`(`Name`, Category Navigation — 비면 Obstacle. UE `bUseSystemDefaultObstacleAreaClass`·`AreaClassOverride`를 하나로). 원소마다 modifier(UE `CreateAreaModifiers` — `NavigationModifier.cpp:971–1035`): 상자는 원소 center·rotation을 적용한 컴포넌트 공간 AABB를 컴포넌트 transform으로(UE `CalcAABB(Identity)`), 캡슐은 원기둥(반경 r, 높이 2 × halfHeight — Rocks halfHeight는 반구 포함, transform은 아래로 halfHeight · 원소 · 컴포넌트), 구는 원기둥(반경 r, 높이 2r, 원소 center 아래로 r — 차이 16), 실린더(Rocks — center가 가운데)는 원기둥(아래로 halfHeight · 원소 · 컴포넌트), Convex는 점(원소 · 컴포넌트 transform — 점 없는 쿠킹 convex는 NV2b 표면 정점). 삼각형 메시·TaperedCapsule은 없다(UE와 같다). 질의 충돌 없는 원소도 낸다(UE는 body setup 원소를 그대로 쓴다).
- `NavModifierVolume`(`Navigation` 모듈 Actor — UE `ANavModifierVolume`, `NS/Private/NavModifierVolume.cpp`): 선언 root `BoxComponent`(충돌 없음·`canEverAffectNavigation` 거짓·Static — `NavMeshBoundsVolume`과 같다), `area`(`Name` — 비면 Null, UE 기본 `UNavArea_Null`), `areaToReplace`(`Name` — 비면 없음). area가 Default이고 바꾸기가 없으면 modifier를 내지 않는다(UE). 모양은 상자 꼭짓점 8개(반 크기 · 컴포넌트 transform)의 Convex다 — UE brush는 convex 원소로 칠하므로 cell 중심이 안쪽인 cell만 칠한다(축 정렬 상자 판정보다 가장자리 한 cell 좁다). 배치 Actor라 stable ID를 등록한다.
- 수집 `CollectNavGeometry(world, physics, areas, out)`: 형상 삼각형과 modifier를 함께 모은다. 빌드는 잘못된 modifier 하나로 전체를 거부하므로(모든 agent의 navmesh가 갱신되지 않는다) 수집이 빌드 검사 조건을 모두 먼저 거른다 — 모르는 area 이름·Null 바꾸기·모양 도우미 `InvalidArgument`(3점 미만 Convex·비유한 transform 등 — 도우미는 로그가 없다)는 Warning 뒤 그 modifier만 빼고, LowHeight 바꾸기는 Warning 뒤 뺀다(효과가 없다 — 2.6절). 파괴 요청된 Actor·컴포넌트는 빠진다.
- 장애물 이동·volume 생김·바뀜은 통지가 없다(NV4 dirty 영역). 장애물 형상 크기 바뀜은 NV2 통지로 다시 짓는다.
- NV3c 리뷰 반영: 설정 문맥 pool과 World pool이 다르면 project area 이름을 World pool에 문자열로 다시 넣는다(World 쪽 Name이 project area를 찾는다. 정상 경우라 로그는 Debug다 — 12.3절). World pool이 없으면 Warning 뒤 이름 없는 표다(번호로 쓰는 기본 area·이름 없는 장애물·volume 기본값만 동작 — 실제 World는 registry pool을 준다). `ConfigContext::Names()`는 소유 스레드 검사(Fatal)를 한다. 쿠킹 convex 장애물의 표면 정점은 정렬해 같은 점을 지운 뒤 hull로 넘긴다. 기본 이름과 겹친 project area 하나로 project area 전부를 버리는 것은 설계대로 둔다(설정 검사·`Create` Warning이 항목 번호를 밝힌다). 수집 Warning(모르는 이름 등)에 대상 식별과 대상별 한 번 제한을 더하는 것은 NV4 증분 빌드에서 한다(재빌드 흐름이 바뀐다).
- 구현 반영: 원소 하나의 modifier는 공개 `AppendBodyElementModifier(element, toWorld, physics, area, out)`(시험이 원소별로 본다 — `AppendBodyElementTriangles`와 짝)다. transform 합성은 UE `FTransform` 곱과 같은 `Transform3d::MultiplyDiscardShear`다. 등록되지 않은 volume 상자·장애물 Shape는 빠진다. subsystem `Areas()`가 표를 보인다. 설정 area가 표를 만들지 못하면(기본 이름 겹침 — 설정 검사 훅이 못 잡는 경우) Warning 뒤 기본 area만의 표다(설정 문맥은 검사를 통과한 값만 게시하므로 나머지 거부는 생기지 않는다). Deinitialize는 표를 비운다.

### 4.9 시험(NV3)

- 빌드(World 없음): Null 상자 modifier는 구멍(가운데 점 투영 `NotFound`, 경로가 돌아간다). Obstacle modifier 자리 poly의 area가 Obstacle이고 flag가 1. 칠한 넓이가 agent 반경만큼 넓다(모양 경계 밖 r 안의 점도 그 area). 순서: 겹친 두 modifier는 비싼 area가 이긴다, 바꾸기는 칠하기 뒤. 바꾸기는 바꿀 area span만 바꾼다. 회전 상자(45°)는 Convex로 칠한다(꼭짓점 쪽 점이 칠해지고 AABB 모서리 점은 아니다). 수직 아닌 원기둥은 상자. LowHeight 바꾸기는 칠하지 않는다. 바꾸기 area가 apply보다 싸도 바꾸기가 뒤에 칠해진다. 원기둥은 원 모양으로 칠한다(모서리 점은 칠하지 않는다). cell 단위 판정(r + ½cell·floor 경계)은 공개 API로 보이지 않아 모양 단위 시험으로 갈음한다. 두 tile에 걸친 modifier가 양쪽에 칠해지고 이음매 경로가 일관된다. 일부가 빌드 경계 밖인 modifier. 4 cm보다 얇게 돌린 판자 Convex·예각 hull miter 제한·아래를 향한 원기둥(모양 도우미). 잘못된 번호·Null 바꾸기·비유한 modifier는 `InvalidArgument`.
- 표: 기본 area 번호·값, 프로젝트 area 번호 2부터, 61개째 거부, 이름 겹침·기본 이름·빈 이름·음수 비용 거부, pool 없는 project 표 거부(기본 이름 겹침은 pool로 본다 — `ValidateProject`는 이름 문자열을 볼 수 없어 NV3c 설정 검사 훅도 기본 이름 겹침은 못 잡고 subsystem 표 만들기가 Warning으로 거부한다).
- NV3a 리뷰 반영 시험: X·Y 비대칭 modifier(Recast 축 부호), 두 층 높이 범위(위층만·아래층만), Cylinder·Convex agent 반경 넓힘, 같은 비용이면 나중 modifier, project area flag(4), Null 원기둥 구멍, modifier 있는 병렬 빌드 = 직렬, 거울 scale.z 원기둥. 위 넓힘 한 cell은 span 높이 양자화(ceil·float)로 경계가 흔들려 결정적 시험을 두지 않는다.
- filter: 비싼 area를 돌아가는 경로(기본 filter) — 이동 비용 덮어쓰기 1이면 가로지른다. 제외 area는 지나지 않는다(다른 길 없으면 부분 경로). 진입 비용이 경로를 바꾼다. include·exclude flag. 모르는 area 이름·NaN 덮어쓰기는 `Invalid`. 투영·raycast·임의 점이 제외 area poly를 쓰지 않는다. 경로 비용: 한 area 경로는 corridor 거리 × 비용, 진입 비용이 더해진다(끝 구간에는 없다), 다각형 하나 경로는 진입 비용 없음, 부분 경로의 누적 비용. 기본 비용 1 미만 area(0.5 도로)에서 heuristic 배율이 적용되고 경로가 그 area를 탄다. 모르는 이름 Warning은 navmesh마다 한 번(로그 수는 시험하지 않는다). 구현 반영: A* 비용은 node(변 중점) 사이 거리라 시험은 꺾이는 점 길이 이상·1.3배 미만으로 본다. heuristic 시험은 가운데 구멍을 위·아래 같은 길이로 돌 수 있을 때 Road(0.5)를 칠한 쪽으로 도는지(양쪽 다)로 본다.
- NV3b 리뷰 반영 시험: 다각형 하나 바닥의 같은 다각형 경로 비용(REQUIRE로 다각형 하나 보장)과 끝 poly 없는 corridor 하나 부분 경로 비용, 끝점이 진입 비용 area 안인 경로(진입 비용 한 번), 이름 없는 filter 항목 건너뜀, 같은 점 경로는 잘못된 filter도 `Success`, `NavFilterCosts` 단위(lowest 이력 — 덮어쓰기·제외 뒤에도 0.5, 제외 뒤 이동 비용 덮어쓰기가 제외를 품, 제외 항목 진입 비용 무시, 비용 next 없음·같은 area·다른 area, flag). 같은 다각형 경로는 두 점의 투영 polyRef가 같은지로 보장하고(작은 바닥도 다각형이 여럿일 수 있다), 끝 poly 없는 경로는 작은 질의 범위로 만든다. 끝점이 Gate 안인 경로는 같은 navmesh에서 진입 비용만 0으로 덮어쓴 경로와 비교한다(다른 형상은 corridor node 위치가 달라 비용이 어긋난다).
- NV3c 리뷰 반영 시험: 컴포넌트 yaw 45° 상자 원소는 Convex, roll 90° 캡슐은 상자, 비균일 scale 구 반경은 × max(|sx|, |sy|), 거울 scale.z 캡슐 높이 범위, yaw 45° `NavModifierVolume`은 마름모 Convex(네 점), pool이 다를 때 World pool 이름으로 project area를 찾음, subsystem 끝까지 장애물 자리 poly area가 Obstacle이고 `dynamicObstacleArea` Road면 Road.
- 수집·subsystem: 장애물 상자·구·캡슐 Shape가 Obstacle modifier를 낸다(형상 삼각형 없음), `dynamicObstacleArea` 프로젝트 area, 모르는 이름은 빠진다. `NavModifierVolume` 기본은 구멍, Default·바꾸기 없음은 modifier 없음, 바꾸기. 설정 area로 filter 이름 해석. 충돌 없음(NoCollision) 장애물 Shape도 modifier를 낸다. 설정 문맥 pool과 World pool이 다르면 Warning. Sandbox 등록은 그대로. 구현 반영: 원소 모양(90° 돌린 상자 AABB·center 있는 구·반경이 반높이로 줄어드는 캡슐·원기둥·Convex 네 점)과 비유한 크기 거부는 원소 단위로, 충돌 없음은 원소 `collisionEnabled` NoCollision으로 본다. volume은 Default로 되돌리는 바꾸기·모르는 바꾸기 이름·파괴 요청도 본다. 설정 area 시험은 Road volume을 제외한 filter가 다리를 건너지 못하는지(설정 → 표 → 수집 → 빌드 → filter 이름)로 본다. World pool이 없는 경우의 Warning은 시험하지 않는다(시험 World는 설정 문맥 pool을 준다).

### 4.10 NV4 구현 세부

**NV4a1 World 통지**

- `NavElementChange`(World `World/Navigation/NavElementChange.h`)와 `NavigationSystem::OnNavigationElementChanged(PrimitiveComponent&, NavElementChange)`가 NV2 `OnNavigationGeometryChanged`를 대신한다. `PrimitiveComponent::NotifyNavigationGeometryChanged`는 공개 `NotifyNavigationDataChanged()`(DataChanged)로 바뀌고 관여 거르기가 없다. Registered·Unregistered·Moved는 비공개 `SendNavigationElementChange`만 보낸다.
- 보내는 자리: Registered는 `PrimitiveComponent::OnRegister` 끝(UE `UPrimitiveComponent::OnRegister` → `OnComponentRegistered` — 등록 표지와 시스템 상태 전, 시스템 상태 실패면 OnUnregister가 Unregistered로 짝을 맞춘다), Unregistered는 `OnUnregister` 처음(보낸 뒤 World가 `navigationTracked`를 끈다), Moved는 `OnTransformUpdated` 처음(weld·body 없음 early return 앞 — 월드 transform은 바뀌었다), DataChanged는 `UpdateBodyGeometry`(weld 포함)·정적 메시 읽기 끝·`UpdateBodyCollision` 끝(profile·enabled·object type·응답 설정자 공통 — 등록 안 됐으면 보내지 않는다)·`SetCanEverAffectNavigation`·`SetDynamicObstacle`·`SetDynamicObstacleArea`·`NavModifierVolume::SetArea`·`SetAreaToReplace`(값이 바뀔 때만 — volume 상자에 보낸다). 동적 장애물 설정자는 렌더와 무관하므로 렌더 상태 표시(`Change`)를 하지 않는다.
- `navigationTracked`는 실행 상태(`ROCKS_NATIVE`)이고 `IsNavigationTracked`·`SetNavigationTracked`로 navigation system이 켜고 끈다.
- subsystem(색인·dirty 영역 전 NV4a1 임시): 설정 `runtimeGeneration`(`NavRuntimeGeneration` — 기본 `Static`, Editor World는 늘 `Dynamic`)을 Initialize에서 읽는다. `Static`은 통지를 받자마자 돌아간다(표지도 켜지 않는다 — Game World 이동·충돌 바뀜이 전체 빌드를 부르지 않는다). 빌드 뒤 navmesh에 무엇을 내는 Primitive의 바뀜(BeginPlay 뒤 읽힌 메시 등)을 버리면 처음 한 번 Info다(설계 2.5절 — Rocks는 BeginPlay에 실행 중 수집으로 지으므로 늦게 읽힌 메시는 `Dynamic`이어야 담긴다). 그 밖에는 종류(관여 형상 Geometry·동적 장애물 Obstacle(`PrimitiveComponent::IsNavigationObstacle` — Shape가 재정의)·`NavModifierVolume` 상자·`NavMeshBoundsVolume` 상자 — 소유 Actor의 선언 root인지로 본다, 관여가 아니어도 따라간다)를 본다. World 표지는 bool이 아니라 navigation system이 뜻을 정하는 `uint8` 표지(`NavigationTrackTag` — 0이면 따라가지 않음)이고 subsystem은 받는 종류(`Dynamic`은 모두, `DynamicModifiersOnly`는 장애물·modifier volume)일 때만 종류를 적는다. 받는 종류의 Registered·Moved, 받는 종류로 바뀌었거나 받던 종류에서 벗어난 DataChanged(장애물 끔·관여 → 아님), 따라가던 것의 Unregistered가 다음 Tick 전체 다시 짓기를 건다. 해제·값 바뀜은 표지의 이전 종류로 본다(소유 Actor가 먼저 빠지는 해제 순서에도 다시 판정하지 않는다). 다시 짓기는 NV2처럼 다음 Tick의 전체 다시 짓기다 — `Dynamic`에서 따라가는 물리 시뮬레이션 body는 매 step Moved라 Tick마다 전체 빌드가 된다(NV4a3이 dirty tile로 줄인다). 컴포넌트 파괴는 프레임 끝에 등록을 풀므로 다시 짓기는 그다음 Tick이다(그 사이 수집은 파괴 요청 컴포넌트를 이미 뺀다).
- 표지는 등록 때 정해지므로 navigation system은 Primitive 등록 전(World Initialize의 subsystem)에 꽂는다. 뒤에 꽂거나 빼면 이미 등록된 Primitive의 표지는 맞지 않는다(NV4a3 색인 채우기 훑기가 다시 맞춘다). 편집기 속성 편집(`area`·`areaToReplace`·`canEverAffectNavigation`·`dynamicObstacle`)은 설정자를 거치지 않아 통지가 없다 — UE `PostEditChangeProperty` → `UpdateComponentData`·`UpdateActorData` 대응은 Strata 속성 편집이 바뀜 관찰자(CU5)를 navigation에 이을 때 더한다. `NavModifierVolume`이 상자에 알리지 못하면(낡은 handle) Warning이다.
- 시험: World 쪽은 관여 아닌 Primitive의 Registered, 표지 없으면 Moved 없음·있으면 Moved, 부착 자식도 부모 이동에 각자 Moved, 관여 아닌 Primitive의 형상 크기 DataChanged(같은 값은 없음), 충돌 설정자마다 DataChanged, `SetCanEverAffectNavigation`·장애물 설정자는 값이 바뀔 때만, 파괴 때 Unregistered(받을 때 표지가 아직 켜짐), navigation system이 없으면 보내지 않음. subsystem 쪽은 `Static`이 표지를 켜지 않고 형상 바뀜·새 다리를 짓지 않음, `Dynamic`에서 새 다리 등록·이동(bounds 아래로)·되돌림·관여 → 아님(표지 꺼짐, 그 뒤 이동은 짓지 않음)·다시 관여·파괴가 다음 Tick에 다시 지어 경로가 바뀜, volume 상자 표지(경계·modifier), 실행 중 modifier volume 놓기(다리 poly area Obstacle)·같은 값은 짓지 않음·빈 area(구멍)·옮기기(Movable로 바꿔)·Actor 지우기, 경계 volume 옮기기(비었다가 되돌림), 장애물 이동이 칠한 자리를 옮김, `DynamicModifiersOnly`는 형상 바뀜을 짓지 않고(형상은 따라가지 않는다) 장애물 켬·끔은 짓는다, `Static`의 빌드 뒤 버린 바뀜은 Info 한 번.

**NV4a2 tile 함수·빌드 문맥·tile pool·handle 순 수집**

- 빌드 문맥: navmesh(`NavMesh::State`)가 처음 빌드의 Recast 설정·tile 폭·높이 범위·넓힌 경계 상자·경계 목록·원점·agent·generation·area 표를 쥔다. 처음 빌드와 tile 다시 짓기가 같은 tile 함수(삼각형 tile 나누기 → modifier 준비 → `BuildTile`)를 쓴다.
- 공개 API(`NavMeshBuilder`): `BuildTile(navMesh, NavTileCoord, geometry)` → `NavTileData`(이동 전용, Detour tile 데이터 소유 — 다각형이 없으면 빈 tile), `CommitTiles(navMesh, Span<NavTileData>)`(좌표마다 있던 tile을 지우고 새 데이터를 더한다 — 빈 tile은 지우기만. navmesh가 바뀐 묶음마다 `version` + 1 — 빈 묶음·없는 tile만 지우는 묶음·첫 좌표 실패는 그대로), `AppendBoundsTiles(navMesh, out)`(경계와 겹치는 tile 좌표, (y, x) 순 — 겹친 경계는 한 번), `TileInputBounds(navMesh, coord)`(tile을 지을 입력 범위 — tile XY에 가장자리 borderSize·cs, Z는 빌드 높이 범위, float 반올림에 한 cell 여유. 이 상자와 겹치는 삼각형·modifier를 원래 순서대로 넘기면 전체 형상과 같은 tile — NV4a3 색인 질의 상자). `NavTileCoord{x, y}`는 Recast tile 번호다. 경계 밖 좌표도 지을 수 있다(경계 밖 voxel 거르기로 빈 tile — 경계 바뀜의 지우기, NV4a3). `BuildTile`은 navmesh를 읽기만 하지만(질의 context는 건드리지 않는다) 빌드 문맥을 navmesh에서 직접 읽으므로 navmesh를 소유한 스레드 전용이다 — NV4b가 worker용 문맥 사본 API를 더한다(commit·전체 다시 짓기가 문맥을 바꾸거나 푼다).
- 세대: navmesh마다 빌드 번호(`buildSerial` — 프로세스 안 증가 값)를 두고 `NavTileData`가 지은 navmesh의 번호를 쥔다. 다른 navmesh(전체 다시 짓기 뒤 포함)의 tile commit은 `InvalidArgument`(Warning)이다 — NV4b 세대 검사의 바탕.
- commit 실패: `addTile` 실패(할당·pool)는 그 좌표를 지운 채 두고 Warning 뒤 그 오류다(앞선 좌표는 이미 바뀌었다 — 하나라도 바뀌었으면 판은 올린다).
- tile pool: 경계 합의 격자 tile 수(겹친 경계는 한 번) × `NavTilePoolHeadroom`(2)이고 Detour tile bit 한도(2^28)를 넘으면 거부한다(`InvalidArgument`·Warning). `NavMesh::TilePoolSize()`가 보인다.
- tile byte(`AppendTileBytes`): tile 좌표 (y, x, layer) 순이고, link 영역과 다각형 `firstLink`는 뺀다(link는 `addTile`이 이웃 tile을 더한 순서·salt로 채우는 실행 연결이라 같은 tile도 commit 순서에 따라 다르다). 그래서 "증분으로 다시 지은 tile = 전체 빌드 tile"은 지은 데이터의 비교다.
- tile byte 실패: tile 데이터 배치가 데이터 크기를 넘으면 `CorruptData`, 할당 실패는 `OutOfMemory`다.
- NV4a3 메모(경계 바뀜): 경계를 tile 단위로 바꾸려면 문맥의 거르기 상자(`plan.filterBounds`)·경계 목록(`bounds`)을 바꾸는 경로가 있어야 한다(새 경계 안 tile이 걸러지지 않고 빠진 경계의 tile이 빈 tile이 되도록). 경계 가장자리 tile은 이전 거르기 상자로 지어져 있으므로 경계가 바뀌면 옛·새 경계 상자와 입력 범위가 겹치는 tile을 모두 다시 짓는다.
- 수집 순서: `CollectNavGeometry`는 파괴 요청 아닌 Actor의 컴포넌트 handle을 모아 `ObjectHandleLess`로 정렬한 뒤 `CollectNavElements(world, physics, areas, handles, out)`로 낸다. `NavModifierVolume`의 선언 root 상자는 volume modifier를 내고, 동적 장애물 Shape는 장애물 modifier, 나머지 Primitive는 형상이다(차이 15 — 요소 handle 순서·원소 배열 순서). NV4a3 색인 질의가 같은 함수를 쓴다.
- 시험: 빈 형상으로 지은 navmesh의 모든 경계 tile을 `BuildTile`·`CommitTiles`로 다시 지으면 tile byte가 전체 빌드와 같다(modifier 포함, 둘 이상 경계). 빈 결과 commit은 tile을 지우고 판이 한 번 오른다. 다른 navmesh의 tile commit 거부. pool 크기. 경계 밖 좌표는 빈 tile. scheduler 빌드 = 직렬(좌표 순 byte). 수집은 Actor 차례가 아니라 handle 순(뒤 Actor의 먼저 만든 컴포넌트가 먼저). 리뷰 반영 시험: tile마다 `TileInputBounds`와 겹치는 삼각형·modifier만 원래 순서대로 넘겨도(수집 번호가 달라짐) 전체 빌드와 같다 — 비용이 같고 area가 다른 modifier 둘이 겹치는 경우 포함(순서를 바꾼 전체 빌드는 달라 tie-break가 덮인다). 상자를 옮긴 뒤 옛·새 상자와 입력 범위가 겹치는 tile만 바뀐 형상의 부분으로 다시 지으면 바뀐 형상의 전체 빌드와 byte·경로 점이 같다(일부 tile만 — 이웃 link 다시 이음). 없는 tile을 지우는 빈 묶음은 판을 바꾸지 않는다.
- 구현 반영: 빌드 문맥은 비공개 `NavBuildPlan`(Recast 설정 포함)이고 처음 빌드는 `PlanBuild`(문맥·경계 tile 목록) → tile 자리 검사 → `BuildTileList`(입력 변환·tile 나누기·modifier 준비·tile 짓기 — tile 다시 짓기와 공용) 순서다. 시험 navmesh는 두 경계(겹침)·상자·modifier 셋이고, 거꾸로 하나씩 commit한 navmesh의 경로가 전체 빌드와 같은 점 수로 끝까지 간다(link가 이어짐). 수집은 `CollectNavElements`가 부른 쪽 순서를 따른다(거꾸로 주면 거꾸로).

**NV4a3a 색인·dirty 영역·tile 고르기·동기 tile 다시 짓기**

NV4a3은 둘로 나눈다: NV4a3a(이 절), NV4a3b(경계 volume 바뀜의 tile 처리·고정 범위를 넘을 때 지연 전체 다시 짓기·수집 Warning 대상별 한 번·큰 영역 Warning). NV4a3a에서 경계 volume(`Bounds` 종류) 바뀜은 NV4a1처럼 다음 Tick 전체 다시 짓기다.

- 색인(`navigation::NavElementIndex` — Navigation 비공개, SpatialIndex `LooseOctree`·기본 설정): handle → (월드 AABB, 종류 `NavElementKind` — `Geometry`·`Obstacle`·`ModifierVolume`·`Bounds`). 프록시 사용자 값은 항목 자리 번호다(자리 배열 + 빈 자리 목록 + handle → 자리 `HashMap`). `Query(box, out)`은 겹치는 handle을 `ObjectHandleLess` 순으로 out 뒤에 더한다. AABB는 그 요소의 navigation 입력(수집한 꼭짓점·modifier 상자)의 월드 AABB다(리뷰 M1 — 형상은 충돌 body에서 모으므로 render bounds × `boundsScale`과 다를 수 있다). 입력이 없는 요소(경계 volume·충돌 없음)는 `SceneComponent::Bounds()` 상자다. 항목은 같은 점들의 컴포넌트 공간 AABB(`localBounds`)와 그때의 월드 scale도 쥔다(역변환 실패면 없음). Tick 끝에 유지보수를 작업 수 예산 `NavIndexMaintenanceOperations`(64)로 돈다.
- 채우기: `Static`이 아니면 전체 빌드(`Rebuild` — BeginPlay·Editor 요청·전체 다시 짓기)마다 색인을 비우고 다시 채운다. 수집과 같은 handle 목록(`CollectNavComponentHandles` — 파괴 요청 아닌 Actor의 컴포넌트, handle 순)을 요소마다 수집 범위를 남기며 모으고, 등록된 Primitive를 종류로 나눠 None이 아니면 그 범위의 상자로 넣고, 표지는 받는 종류면 종류, 아니면 0으로 다시 맞춘다(navigation system을 늦게 꽂아 어긋난 표지도 고친다 — NV4a1 메모). 채우기 전(첫 빌드 전 Editor World 포함) 통지는 버린다.
- 표지와 색인: 색인은 따라가는 None이 아닌 요소를 쥔다. 표지(Moved를 받음)는 받는 종류만이다. 등록·해제·값 바뀜은 표지와 상관없이 색인을 고친다.
- 고정 형상(`DynamicModifiersOnly` — 리뷰 M2, UE game-static navmesh가 형상 층을 두고 modifier만 다시 칠함): 전체 빌드의 `Geometry` 요소는 따라가는 색인 대신 고정 색인과 고정 삼각형 범위로 가고, 빌드 뒤 그 수집 형상을 쥔다. 실행 중 형상 통지(등록·값 바뀜·해제)는 종류 None으로 본다(형상은 빌드 때 것 — 옮기거나 지운 형상도 남는다). 버린 등록·값 바뀜은 `Static`처럼 처음 한 번 Info다(BeginPlay 뒤 읽힌 메시 등 — 재확인 L2, 이동은 알리지 않는다). tile을 다시 지을 때 따라가는 색인·고정 색인 질의를 handle 순으로 합치고, 따라가는 색인에 있는 handle은 지금 값으로 모으고(장애물이 된 형상 등) 나머지는 고정 삼각형을 쓴다.
- 통지 처리(`Static`이 아니고 색인이 켜졌을 때): 이전 항목(색인)과 새 종류(Registered·DataChanged는 다시 나눔, Unregistered는 None, Moved는 이전 종류)를 본다. 이전 항목이 있으면 이전 상자를 이전 종류로, 새 종류가 None이 아니면 새 상자를 새 종류로 dirty 영역에 쌓는다(받는 종류만 — `DynamicModifiersOnly`의 형상은 쌓지 않는다). 종류 → 표지: 형상 `Geometry`, 장애물·modifier volume `DynamicModifier`, 경계 `NavigationBounds`(NV4a3a는 전체 다시 짓기 요청). 해제·Moved는 다시 나누지 않는다(소유 Actor가 먼저 빠지는 해제 순서). 새 상자: Moved이고 종류가 `Geometry`이고 `localBounds`가 있고 월드 scale이 같으면 `localBounds` 꼭짓점 8개를 새 transform으로 옮긴 AABB다(강체 이동 — 삼각형이 transform을 그대로 따른다, 다시 모으지 않는다). 장애물·modifier volume은 Moved에도 다시 모은다(원기둥 modifier는 회전을 따르지 않고 늘 수직이라 옮긴 상자가 칠하는 범위를 덮지 못한다 — 재확인 L1, 원소 몇 개라 싸다). 아니면 그 요소 하나를 다시 모은다(모으기 할당 실패는 Warning 뒤 다음 Tick 전체 다시 짓기). 경계 volume 바뀜의 전체 다시 짓기는 NV4a3b 전 임시다(volume을 끄는 동안 매 Tick 전체 빌드 — 리뷰 L2). 비유한 AABB는 Warning 뒤 그 요소를 색인에서 뺀다(이전 상자는 쌓는다). 색인 할당 실패는 Warning 뒤 다음 Tick 전체 다시 짓기다(색인을 믿을 수 없다).
- tile 고르기(`NavMeshBuilder::AppendDirtyTiles(navMesh, area, out)` — UE `MarkDirtyTiles`·`GrowDirtyBounds`): 영역 Z가 navmesh 높이 범위(± cellHeight)와 겹치지 않으면 없음. XY는 `borderSize` × `cellSize` + 한 cell + `NavGrowMiterFactor`(2) × agent 반경만큼 넓혀(= `TileInputBounds`와 겹침 — modifier는 반경만큼, Convex는 miter로 반경의 2배까지 넓혀 칠하므로 입력 범위도 그만큼 넓다, 리뷰 M1) tile 범위를 구하고 빌드 경계마다 경계 tile 범위와 겹친 좌표만 (y, x) 순·중복 없이 더한다. UE는 영역을 경계와 먼저 자르지만 Rocks는 tile 쪽에서 경계를 본다(경계 밖 영역이 가장자리 안 tile에 닿으면 그 tile도 다시 짓는다 — 더 넓게 고르는 쪽이라 결과는 같다). 오류: NotReady(빈 navmesh), InvalidArgument(유효하지 않은 상자 — Warning), OutOfMemory.
- 대기 tile: agent(navmesh)마다 대기열 하나(들어온 차례, 좌표 하나에 한 항목). Tick은 먼저 그 Tick까지 쌓인 영역을 agent마다 tile로 바꿔(한 Tick의 새 좌표는 (y, x) 순) 아직 대기 중이 아닌 좌표만 뒤에 붙이고 영역을 비운다. 다시 dirty인 대기 좌표는 자리를 지킨다. 전체 다시 짓기는 영역·대기를 비운다(새 빌드가 담는다). navmesh가 없는 agent는 대기를 비운다.
- 동기 다시 짓기: agent마다 Tick당 앞에서 `NavMaxSyncTileRebuildsPerTick`(8)개를 꺼내 `TileInputBounds` → 색인 질의 → `CollectNavElements` → `BuildTile`로 짓고, agent마다 한 묶음으로 `CommitTiles`(판 + 1)한다. 실패: 수집·짓기의 `OutOfMemory`는 그 좌표부터 대기에 남기고 다음 Tick에 다시 한다(Warning), 다른 오류(입력 오류)는 Warning 뒤 그 좌표를 버린다(그 tile은 이전 것). commit 실패는 Warning 뒤 다음 Tick 전체 다시 짓기다. 전체 빌드에서 agent 하나가 `OutOfMemory`로 실패하면 이전 navmesh를 두고 다음 Tick에 다시 짓는다(입력 오류는 다음 바뀜까지 둔다 — 리뷰 L1). Warning은 재시도에 들어갈 때 한 번이고, 재시도가 끝나면 Info 한 번이다(재확인 L3 — 메모리가 계속 모자라면 매 Tick 다시 짓지만 로그를 되풀이하지 않는다).
- 진단: `TileRebuildCount()`(commit한 tile 수 — 빈 tile 포함), `PendingTileCount()`(모든 agent 대기 합).
- 시험: 변경 뒤 Tick의 navmesh tile byte = 같은 World를 전체 빌드한 tile byte(등록·이동·값 바뀜·관여 → 아님·파괴·장애물 이동·modifier volume — 각 단계), 전체 빌드 수는 그대로이고 판·다시 지은 tile 수가 오름, 한 Tick 대기 8개 상한과 차례(넓은 바뀜은 여러 Tick), 경계 volume 바뀜은 전체 다시 짓기, `DynamicModifiersOnly`는 형상 바뀜을 쌓지 않고 다시 지은 tile도 빌드 때 형상(넓힌 다리가 들어오지 않음), 돌리며 옮긴 긴 벽 = 전체 빌드, 대기 중 다시 바뀐 tile은 자리를 지키고 한 번만(지은 tile만 뒤에 다시 섬), 큰 반경 agent의 45° modifier를 옛 입력 범위 바로 밖에 둔 부분 형상 = 전체 빌드, Editor World는 첫 `Rebuild` 전 통지를 버림, `AppendDirtyTiles`(높이 밖·경계 밖·넓힘 경계·여러 경계 중복 없음·잘못된 상자), 색인(넣기·옮기기·빼기·handle 순 질의·자리 재사용·잘못된 상자).

**NV4a3b 경계 바뀜 tile 처리·지연 전체 다시 짓기·수집 Warning·큰 영역 Warning**

- 경계 바뀜 표지: 경계 volume(`Bounds` 종류)의 등록·해제·이동·값 바뀜은 경계 바뀜 표지만 켠다(NV4a3a의 다음 Tick 전체 다시 짓기를 대신한다). 영역은 쌓지 않는다 — 다시 지을 tile은 이전·새 경계 목록을 비교해 정한다(리뷰 M1). 큰 영역 Warning은 이전·새 상자로 본다. `DynamicModifiersOnly`는 받지 않는다(UE `IsGeometryRebuildDisabled`).
- 경계 바꾸기(`NavMeshBuilder::UpdateBounds(navMesh, bounds)`): 빌드 문맥의 경계 목록과 거르기 상자만 새 경계로 바꾼다. 원점·높이 범위·Recast 설정·tile 자리·빌드 번호·판은 그대로다. 들어맞음 조건: 경계가 하나 이상, 상자마다 tile 범위(가장자리 포함)가 고정 원점에서 float 정밀도 한도(2^22 cm) 안, 상자 높이가 고정 높이 범위([minHeight, maxHeight]) 안, 경계 tile 수(겹친 경계는 한 번)가 tile 자리 이하. 실패: `NotReady`(빈 navmesh), `CapacityExceeded`(들어맞지 않음 — 로그 없음, 부른 쪽이 전체 다시 짓기를 정한다), `InvalidArgument`(빈·유효하지 않은 상자 — Warning), `OutOfMemory`. 실패하면 navmesh는 그대로다.
- 경계 비교(`NavMeshBuilder::BoundsChangedTiles(navMesh, bounds, out)` — navmesh를 바꾸지 않는다, 리뷰 M1): `UpdateBounds`와 같은 들어맞음 검사(같은 실패) 뒤, 결과가 달라질 수 있는 tile 좌표를 (y, x) 순으로 out 뒤에 더한다.
  - 대상: 이전·새 경계 tile 목록의 합이다. 둘 다 없는 좌표는 앞뒤 모두 빈 tile이다.
  - 한쪽 목록에만 있는 좌표는 고른다(새로 짓거나 지운다).
  - 둘 다 있는 좌표는 바뀐 상자(이전 목록에만·새 목록에만 있는 상자 — 값 비교)의 거르기 상자(agent 반경만큼 넓힘)가 그 tile heightfield 범위(XY, 가장자리 포함)와 겹칠 때 고른다.
  - 단, 이전 경계의 거르기 상자 하나와 새 경계의 거르기 상자 하나가 모두 tile heightfield 범위 전체(XY 가장자리 포함·높이 범위)를 덮으면 고르지 않는다(거르기가 앞뒤 모두 아무것도 지우지 않는다 — 큰 경계 안 가운데 tile, 경계 하나를 옮기거나 키울 때 안쪽 tile — 재확인 L1).
  - 고르지 않은 좌표는 거르기 상자 집합과 경계 tile 소속이 같아 byte도 같다.
- `BuildTile`: 경계 tile 범위 밖 좌표는 빈 tile이다(처음 빌드가 짓지 않는 좌표 — 이전에는 거르기 상자로만 비워 반경 안 이웃 좌표에 조각이 남을 수 있었다). `CommitTiles`가 그 자리 tile을 지운다.
- Tick 순서: 지연 전체 다시 짓기 시각이 되었으면 전체 다시 짓기만 한다. 아니면 경계 바뀜 표지가 켜졌을 때 경계를 다시 모은다(`CollectNavBounds`). agent 하나라도 navmesh가 없으면 지연 전체 다시 짓기다(재확인 L2). 모든 agent에서 먼저 `BoundsChangedTiles`로 검사하고 좌표를 받는다. 모두 들어맞고 agent마다 좌표 수가 `NavMaxBoundsTileRebuilds`(32 — 동기 4 Tick 분) 이하일 때만 모든 agent에 `UpdateBounds`를 부르고(원자 — 리뷰 L1, 이 단계의 실패는 할당뿐이다) 좌표를 그 Tick의 대기 좌표에 더한다. 영역은 `AppendDirtyTiles`로 고른다(새 경계로 자른다). agent 사이 경계는 같고 tile 폭만 다르다.
- 지연 전체 다시 짓기(UE 편집기 끌기 동안 한 번만): 다음 경우 경계 바뀜을 tile로 처리하지 않고 `NavBoundsRebuildDelay`(0.5초)를 센다.
  - 경계가 없다.
  - 유효한 navmesh가 없다(처음 빌드에 경계가 없었다).
  - `BoundsChangedTiles`가 `CapacityExceeded`나 `InvalidArgument`다.
  - 어떤 agent의 좌표 수가 `NavMaxBoundsTileRebuilds`를 넘는다(큰 경계를 넣고 빼면 수만 tile이 된다 — 전체 빌드는 scheduler 병렬이라 더 빠르다. UE는 worker로 다시 짓는다, NV4b 뒤 다시 본다).
  - 세는 중에 경계 바뀜이 다시 오면 처음부터 다시 센다.
  - Tick마다 `unscaledDeltaSeconds`(일시정지·시간 배율과 무관)를 빼고, 0 이하가 되면 전체 다시 짓기다.
  - 예약할 때 Info 한 번(이유·지연)을 남긴다. 세는 동안 질의와 다른 영역의 tile 다시 짓기는 이전 경계의 navmesh로 한다. 경계를 모두 지운 경우도 지연 동안 지운 경계의 navmesh가 질의에 남는다(리뷰 L4).
  - `BoundsChangedTiles`·`UpdateBounds`의 `OutOfMemory`는 다음 Tick 전체 다시 짓기다(Warning — NV4a3a 갱신 실패와 같다).
  - 검사가 모든 agent를 먼저 보므로 일부 agent만 경계가 바뀐 navmesh는 생기지 않는다(리뷰 L1).
- tile 정합: 경계 합 상자가 그대로면 증분 결과 = 전체 빌드 tile byte다. 합이 고정 범위 안에서 바뀌면 원점·높이 범위가 처음 빌드 것이라 새로 지은 전체 빌드와 byte가 다를 수 있다(같은 Recast 결과의 다른 양자화 — 다음 전체 빌드가 맞춘다).
- 수집 Warning 대상·종류별 한 번(NV3c 리뷰 L2 — 증분 빌드는 같은 대상을 자주 다시 모은다):
  - `NavCollectWarnings`(Navigation 공개)는 Warning을 남긴 (대상 handle, 종류 `NavCollectWarningKind` — `Geometry`·`Modifier`) 집합이다(리뷰 L2 — 같은 대상의 다른 종류 문제를 놓치지 않게). `MarkWarned(handle, kind)`는 처음이면 참이고, 집합 넣기 실패면 참이다(Warning을 잃지 않는다). `Clear()`가 있다.
  - `CollectNavElements(world, physics, areas, components, out, warnings = nullptr)`는 컴포넌트마다 그 컴포넌트를 대상으로 수집 Warning(원소 형상 거부·modifier 거부·모르는 area 이름·32-bit index 초과)을 `component #slot`과 함께 남긴다. warnings가 있으면 대상·종류마다 처음 한 번만 남기고, 그 메시지에 다음 전체 빌드까지 같은 종류 Warning을 생략한다고 적는다.
  - 대상 없는 공개 도우미(`AppendBodyElementTriangles`·`AppendBodyElementModifier`)는 대상 없이 매번 남긴다.
  - subsystem은 World마다 하나 쥐고 전체 빌드·tile 수집·요소 수집에 넘긴다. Static 빌드도 같다. Initialize와 전체 빌드(`Rebuild`)마다 비운다(고쳤다 다시 깨진 문제를 다음 전체 빌드에 다시 알린다 — 리뷰 L2).
- 큰 영역 Warning(UE `DirtyAreaWarningSizeThreshold` — `NavigationDirtyAreasController.cpp:216–218`):
  - 설정 `dirtyAreaWarningSizeThreshold`(cm, 기본 0 = 끔 — UE 기본 −1 = 끔). 음수·비유한 값은 `Validate`가 거부한다.
  - Game·Tryout World에서만 본다(UE는 GameMode이고 활성 tile 생성이 아닐 때 — 활성 tile은 NV4c).
  - 쌓는 영역 상자의 가장 긴 변(3D — UE `BoundsSize.GetMax()`)이 문턱을 넘으면 매번 Warning이다(원천 `component #slot`·표지·크기·문턱 — UE도 매번). 경계 volume의 이전·새 상자도 본다. 빈도 제한은 두지 않는다(리뷰 L3 — 기본 끔인 선택 진단이고 UE와 같다. 움직이는 큰 관여 형상은 Moved마다 남는다).
- 시험:
  - 빌더: `UpdateBounds`·`BoundsChangedTiles`의 들어맞음·각 실패와 실패 뒤 그대로, 경계를 바꾸고 `BoundsChangedTiles` 좌표만 다시 지으면 새 경계로 처음 지은 navmesh와 byte가 같음(합 상자 같음 — 빼기·넣기), 큰 경계 안 같은 높이 경계를 넣으면 좌표 없음, 큰 경계 가장자리 경계는 그 둘레 열만, 경계 하나를 키우면 둘레 띠만(가운데 tile 없음), 빠진 경계의 좌표를 냄, 경계 밖 `BuildTile`은 빈 tile.
  - subsystem: 경계 셋(합 상자는 바깥 둘)에서 가운데 경계를 지우기·다시 놓기·옮기기마다 전체 빌드 수 그대로이고 tile byte = 전체 빌드. 고정 범위를 넘는 경계 이동은 0.5초 전에는 전체 빌드 수 그대로·뒤에 한 번이고, 세는 중 다시 옮기면 다시 셈. 경계를 모두 지우면 지연 뒤 빈 navmesh. `DynamicModifiersOnly`는 경계 바뀜을 받지 않음. 좌표 수가 상한을 넘는 경계 넣기는 지연 전체 다시 짓기.
  - 수집 Warning: 모르는 area 이름 장애물을 여러 번 다시 모아도 그 대상 Warning 하나, 다른 대상은 따로, 전체 빌드 뒤 다시 하나. 같은 대상의 다른 종류는 따로(빌더 없이 `NavCollectWarnings` 단위).
  - 큰 영역: 문턱을 넘는 이동은 Warning, 문턱 아래·0·Editor World는 없음. 설정 검사(음수 거부).
- 게임 끝(구현 때 더함): World EndPlay가 Actor를 정리하는 동안(`WorldState::EndingPlay` — `OnWorldEndPlay` 전)의 통지는 버리고, `OnWorldEndPlay`는 색인을 끄고 영역·대기·경계 예약을 버린다(끝난 World의 navmesh는 질의만 — 정리 중 해제가 영역·큰 영역 Warning·Static Info를 내지 않게).
- 구현 반영: 큰 영역 Warning은 통지마다라 상자 하나를 놓으면 등록·크기·위치 통지가 각각 남긴다(UE도 `AddArea`마다). dirty 영역의 넓힌 tile 범위는 `GrownTileRange`, 거르기 상자 만들기는 `AppendFilterBox`(처음 빌드·경계 바꾸기 공용)다.

**NV4b worker tile job·세대 검사·버림·seed 순서·동시 job 상한**

- 범위: World에 scheduler(`World::GcScheduler()` — World 공용 worker, 전체 빌드도 같은 것을 쓴다)가 있으면 대기 tile을 worker job으로 짓는다. 없으면 NV4a3a 동기 경로(Tick당 8개) 그대로다. 둘 다 아래 seed 순서를 쓴다.
- 문맥 사본(`NavTileBuildContext` — Navigation 공개, 한 파일): `NavMeshBuilder::CaptureTileContext(navMesh)` → `Result<NavTileBuildContext>`. 빌드 문맥(Recast 설정·tile 폭·높이 범위·거르기 상자·원점·agent·생성 설정·area 표·경계 목록·빌드 번호)의 변하지 않는 사본을 공유 소유(`SharedPtr<const ...>`)로 쥔다. 복사는 참조 계수만 올린다. 실패: NotReady(빈 navmesh), OutOfMemory.
  - `NavMeshBuilder::BuildTile(context, coord, geometry)`는 어느 스레드에서나 부를 수 있다(문맥은 바뀌지 않고 geometry는 부른 쪽 소유 — navmesh를 읽지 않는다). 오류는 navmesh 판 `BuildTile`과 같다(빈 문맥은 NotReady). 결과의 빌드 번호는 문맥의 것이다.
  - navmesh 판 `BuildTile(navMesh, ...)`는 그대로 둔다(소유 스레드, 사본 없이 같은 내부 함수).
- 문맥 캐시(교차검증 L5): agent마다 잡은 사본을 쥐고 전체 빌드(`Rebuild`)·경계 바꾸기(`ApplyBoundsChange` 성공) 때 버린다(그 사이 문맥은 바뀌지 않는다). `CaptureTileContext`의 `OutOfMemory`는 그 agent의 그 Tick 내기를 멈추고 다음 Tick에 다시 한다(NV4a3a 재시도와 같은 Warning).
- job(`navigation::NavTileJob` — 비공개): agent 번호, 좌표, 문맥(캐시 공유), 형상(게임 스레드가 내기 전에 `TileInputBounds` → 색인 질의 → `CollectNavElements`로 모은 것 — UE 기본 `bDoFullyAsyncNavDataGathering` 거짓과 같다), 결과 `Result<NavTileData>`, task handle을 쥔다. job 몸체는 `BuildTile(context, coord, geometry)`만 하고 결과를 job에 쓴다. subsystem이 job을 `UniquePtr`로 쥐고, task가 끝나기(terminal) 전에는 풀지 않는다.
- Tick 순서:
  1. 지연 전체 다시 짓기 셈, 전체 다시 짓기(먼저 job을 버린다 — 아래).
  2. 거두기: 끝난 job을 낸 차례로 본다.
  3. `QueueDirtyTiles`, 새 좌표가 들어간 agent 대기열 정렬.
  4. 내기(scheduler) 또는 동기 다시 짓기.
  5. 색인 유지보수.
  - UE는 낸 뒤 같은 Tick에 거두지만 Rocks는 거두기를 앞에 둔다. 같은 Tick에 끝나는지는 worker 속도에 달려 결과가 비결정적이기 때문이다. 끝난 job은 다음 Tick에 commit된다(한 Tick 늦음).
- 거두기: agent마다 끝난 job 결과를 한 묶음으로 `CommitTiles`한다(판 + 1).
  - 세대 검사: 결과 빌드 번호가 지금 navmesh 번호와 다르면 버린다(전체 다시 짓기 뒤 — 보통은 버림이 먼저 지운다). `CommitTiles`도 다른 번호를 거부한다.
  - `OutOfMemory`: 그 좌표가 대기에 없으면 다시 넣는다(NV4a3a 재시도와 같은 Warning).
  - 입력 오류: Warning 뒤 버린다(그 tile은 이전 것).
  - task가 body 없이 끝남(scheduler `Cancel` 정지 등 — `Cancelled`·`Failed`): Warning 뒤 좌표를 대기에 다시 넣는다.
  - commit 실패는 NV4a3a와 같다(Warning 뒤 다음 Tick 전체 다시 짓기).
- 내기: agent마다 대기열 앞에서부터 꺼낸다. 짓는 중인 좌표(agent마다 집합)는 건너뛰고 대기에 남긴다(끝나면 다음 Tick에 낸다 — UE `RunningDirtyTiles`). 동기 경로도 같다(교차검증 M1 — 짓는 중 좌표를 동기로 지으면 늦게 끝난 job이 새 결과를 옛 결과로 덮는다).
  - 상한(교차검증 M2): 모든 agent의 짓는 중 job 합이 min(max(worker 수, 1), 설정 `maxSimultaneousTileJobs`) 이하다. UE는 navmesh마다 worker 수 × 2이고 GThreadPool에 내지만, Rocks scheduler는 GC 표식·레벨 검증과 같은 것이고 우선순위 없는 선형 대기열이다. 그래서 대기열에 쌓아 두지 않고 Tick마다 빈 칸만큼만 낸다. tile job이 worker를 모두 쥔 동안 GC 병렬 표식은 시작하지 못한 참여자를 기다리지 않고 회수해 소유 스레드가 혼자 한다(GC 설계 GC-S4 개정 17 — 그 전에는 끝 판정이 모든 참여자를 기다려 STW가 job 길이만큼 늘고 job이 GC를 기다리면 교착이었다, 리뷰 M1). 그래서 STW가 job 길이만큼 늘지는 않고 그 동안의 표식 병렬도만 줄어든다(UE도 TaskGraph를 GC와 나눠 쓴다). agent는 Tick마다 시작 agent를 하나씩 돌려 차례로 채운다(한 agent의 독점 방지).
  - 형상이 없는 좌표(모은 형상에 삼각형이 없음 — UE `HasDataToBuild` 거짓, 교차검증 L7)는 job 없이 그 자리에서 짓고(빈 tile — 바로 끝난다) 그 agent의 내기 끝에 한 묶음으로 commit한다. 칸을 쓰지 않는다. 경계에서 빠졌지만 형상이 있는 좌표(`BoundsChangedTiles`의 이전 목록에만 있는 것, 상한 32)는 job으로 나가 빈 tile을 돌려받는다(결과는 같다 — 리뷰 L4).
  - 형상 모으기의 `OutOfMemory`는 동기 경로와 같다(그 좌표부터 남기고 다음 Tick, Warning).
  - `Submit`이 `CapacityExceeded`이면(scheduler 동시 작업 한도 — 다른 사용자와 공유) 그 Tick 내기를 멈추고 좌표는 대기에 남긴다(정상 역압력). 짓는 중 job이 하나도 없는데 `NavSubmitStallWarningTicks`(60) Tick 이어지면 Warning 한 번이고, 다시 내면 Info 한 번이다(교차검증 L4 — 굶음이 보이게). 그렇지 않은 Tick(대기가 비었거나 짓는 중 job이 있음)은 세기를 0으로 되돌린다(리뷰 L5 — 누적이 아니라 이어짐).
  - 다른 `Submit` 실패(정지 중 등)는 Warning 한 번(이어지는 동안 되풀이 않음) 뒤 그 Tick은 동기 경로다.
- 버림(UE `DiscardCurrentBuildingTasks`): 전체 다시 짓기·`OnWorldEndPlay`·`Deinitialize`에서 한다.
  - 모든 agent 대기를 비운다.
  - 짓는 중 job은 시작 전이면 회수하고(`TryRevoke`), 아니면 끝나기를 기다린 뒤 결과를 버린다(기다림은 job 하나 길이 — UE `EnsureCompletion`).
  - 버린 job은 판·`TileRebuildCount`를 바꾸지 않는다.
- seed 순서(UE `SortPendingBuildTiles`):
  - `SetNavigationSeedLocations(Span<const Vec3d>)`(subsystem 공개, 사본 — 빈 목록은 seed 없음)가 seed다. UE는 player pawn 위치이고, Rocks에서는 게임 코드가 준다. NV4c invoker 위치도 seed가 된다. `Initialize`·`OnWorldEndPlay`가 비운다.
  - seed가 없으면 지금 경계 합 상자 중심(문맥의 경계 목록 — UE `TotalNavBounds` 중심, 교차검증 L6)이다.
  - 새 좌표가 대기에 들어간 Tick에 그 agent 대기열 전체를 정렬한다. 키는 tile 중심 XY(`TileInputBounds` 중심)와 가장 가까운 seed의 거리 제곱이다. 오름차순이고, 같으면 들어온 차례다(대기 항목마다 도착 번호). UE 정렬은 안정이 아니다 — 차이.
  - seed만 바뀌면 다시 정렬하지 않는다(UE와 같다 — 다음 새 좌표 때).
- 설정: `NavigationSettings::maxSimultaneousTileJobs`(int32, 기본 1024 — UE `MaxSimultaneousTileGenerationJobsCount`). 1 미만이면 Validate가 Warning과 함께 그 설정 층을 거부한다(다른 설정 칸 검사와 같다).
- 경계 바뀜과 짓는 중 job(교차검증 L1): 이전 경계 사본으로 지은 job이 `UpdateBounds` 뒤에 끝나면 빌드 번호가 같아 commit된다(새 경계 밖이 된 tile이 한 Tick 다시 생긴다). 그 좌표는 `BoundsChangedTiles`가 대기에 넣었고 짓는 중이라 남았다가 다음에 다시 지어지므로 수렴한다. 고르지 않은 좌표는 byte가 같다. UE도 같다(`RemoveTiles`가 짓는 중 결과를 막지 않는다 — TODO 6076).
- 진단·도구:
  - `RunningTileJobCount()`: 모든 agent의 짓는 중 job 합.
  - `IsTilePending(agent, coord)`: 대기 중인지(짓는 중은 아님). `IsTileBuilding(agent, coord)`: 짓는 중인지.
  - `WaitForTileJobs()`: 짓는 중 job이 모두 끝나기를 기다린다. 거두지는 않고 다음 Tick이 거둔다. 게임 스레드에서 부르고, 시험·도구용이다.
  - `PendingTileCount()`(대기만)·`TileRebuildCount()`는 그대로다. 다 지었는지는 대기 + 짓는 중 = 0이다(UE `HasDirtyTiles`도 짓는 중을 센다 — 교차검증 L3). 시험 도우미는 `WaitForTileJobs` → Tick을 그때까지 되풀이한다.
- 시험(시간·경쟁 운 없이 — 막는 task로 worker를 붙잡아 job을 시작 전에 두거나, 시험 접점 `navigation::SetTileJobHooksForTesting`(공개 `NavTileJobTestHooks.h` — job 몸체가 짓기 전에 worker에서 부르는 `beforeBuild`와 `Submit` 실패 주입 `failSubmit`, 교차검증 L2)으로 job을 실행 중에 두고, 풀고 `WaitForTileJobs` 뒤 Tick. gate를 기다리기 전에 job을 냈는지 먼저 단언한다 — 회귀로 job이 없으면 멈추지 않고 실패한다, 리뷰 L1):
  - 빌더:
    - 문맥 사본으로 worker에서 지은 바뀐 tile은 navmesh 판 `BuildTile`과 같은 크기이고, commit하면 바뀐 형상의 전체 빌드와 byte가 같다. 사본·결과의 빌드 번호는 navmesh의 것이다.
    - 사본은 잡은 뒤 `UpdateBounds`를 해도 이전 경계로 짓는다(빠진 경계 tile도 짓는다). 경계 합 중심은 잡은 경계의 것이다.
    - 같은 입력으로 다시 지은 navmesh는 사본이 지은 tile commit을 거부한다.
    - 빈 navmesh의 사본 잡기와 빈 사본의 `BuildTile`은 NotReady다.
  - subsystem:
    - 넓은 바뀜은 합 상한 min(worker 수, 설정)만큼 내고(worker 1·2, 설정 1), 막힌 동안 Tick해도 더 내지 않는다. 끝까지 돌리면 `MatchesFullBuild`다.
    - 두 agent는 합 상한을 나눠 쓰고, 그 job을 거둔 다음 Tick은 다른 agent가 채운다.
    - 짓는 중 좌표가 다시 바뀌면 짓는 중이면서 대기에도 서고, job이 끝난 뒤 다시 짓는다. 빈 칸에서 `Submit`이 실패해 동기 경로로 넘어가도 짓는 중 좌표는 건너뛴다(그 Tick에 다른 좌표 8개). 둘 다 끝까지 돌리면 `MatchesFullBuild`다(M1).
    - 짓는 중 `Rebuild`는 결과를 버린다(다시 지은 수 그대로, 대기·짓는 중 비움) — 시작 전(회수, 몸체가 돌지 않음)·실행에 들어간 job(회수 못 함 — 기다려 버린다) 둘 다. 게임 스레드가 기다리는 동안 job이 정말 실행 중인지는 보지 않는다(gate를 연 뒤라 이미 끝났을 수 있다 — 리뷰 L2).
    - 짓는 중 게임 끝·정리는 기다려 버린다.
    - 짓는 중 좌표의 경계가 빠져도(가운데 경계를 합 상자 안에서 옮김) 그 좌표가 대기에 서고, 끝까지 돌리면 `MatchesFullBuild`다(L1).
    - 형상 없는 좌표는 job 없이 빈 tile이다(Tick당 8개, gate를 지나는 job 없음).
    - seed 순서(동기 경로): 첫 Tick에 지은 8개는 대기에 남은 어느 tile보다 seed에 가깝다. seed가 없으면 경계 합 중심이 기준이다.
    - Validate: `maxSimultaneousTileJobs` 0은 거부한다.
- 리뷰 반영(개정 29): 시험 접점은 낼 때 job에 담아 몸체가 그것을 쓴다(끄기는 다음 `Submit`부터 — 리뷰 L3). 첫 빌드 뒤 직접 부른 `Rebuild`가 실패하면(수집·색인 채우기) 어느 단계든 Warning 뒤 다음 Tick 전체 다시 짓기다(버린 대기·job과 색인 채우기가 비운 dirty 영역을 잃지 않는다 — 리뷰 L6·재확인 L2, Tick 경로는 이미 다시 시도한다). GC 합류 거절(표식이 끝난 뒤 시작한 참여자) 경로는 시간 창이라 시험하지 않는다(재확인 L1 — 추론으로 확인).
- 구현 반영: 시험 접점은 공개 헤더 `NavTileJobTestHooks.h`(`SetTileJobHooksForTesting`·`TileJobHooksForTesting`)다 — 시험 실행 파일이 모듈 비공개 헤더를 보지 못한다(`NavMeshTileBytes.h`와 같은 시험용 공개 함수). 설정 1 미만은 다른 설정 칸처럼 층 거부다. 상한이 찬 agent는 형상 없는 좌표도 그 Tick에 보지 않는다(다음 Tick).

**NV4c invoker 입력·활성 tile**

- 범위: subsystem의 invoker 입력 접점과 활성 tile 생성이다(UE `UNavigationSystemV1::RegisterInvoker`·`UpdateInvokers`, `ARecastNavMesh::UpdateActiveTiles`, 생성기 `IsInActiveSet`·`RemoveTiles`·`ReAddTiles`). 컴포넌트 `NavigationInvokerComponent`는 CM16이고 이 접점을 부른다(1장).
  - UE `INavigationInvokerInterface`(객체 대신 interface 위치), 실험 기능 `Priority`(`SortByPriority`), `InvokersMaximumDistanceFromSeed`, `InvokerTilePriorityBump*`는 없다(차이 23).
- 입력 값 `NavInvokerSettings`(Navigation 공개, 한 파일 — UE `FNavigationInvoker`):
  - `generationRadius`(cm, 기본 `NavInvokerDefaultGenerationRadius` 3000)
  - `removalRadius`(cm, 기본 `NavInvokerDefaultRemovalRadius` 5000)
  - `supportedAgents`(uint32 bit 마스크 — bit i는 설정 agent i, 기본 `NavInvokerAllAgents` 모든 bit — UE `FNavAgentSelector` 기본과 같다)
  - 반경 상한은 `NavInvokerMaxRadius`(6 400 000 cm — UE 컴포넌트 `ClampMax`)다.
  - 설정 agent 수 상한은 `NavMaxSupportedAgents`(32 — 마스크 bit 수)이고 `NavigationSettings::Validate`가 넘으면 거부한다(차이 23).
- 등록(subsystem 공개, 게임 스레드):
  - `Result<void> RegisterNavigationInvoker(ObjectHandle actor, const NavInvokerSettings& settings)`: 같은 actor를 다시 부르면 값을 바꾼다(UE `FindOrAdd`). 다음 갱신부터 쓴다.
    - 오류: null handle, 비유한·음수·상한 초과 반경은 `InvalidArgument`(Warning — UE는 clamp로 고친다, 차이 23). 할당 실패는 `OutOfMemory`.
    - `removalRadius`가 `generationRadius`보다 작으면 `generationRadius`로 올린다(UE `Clamp(TileRemovalRadius, TileGenerationRadius, BIG_NUMBER)` 규칙 — 계약에 적힌 정규화다. Verbose 로그를 남기고 공개 주석에 예를 둔다 — 리뷰 L3).
    - 활성 tile 모드가 아니면 subsystem마다 처음 한 번 로그를 남기고 "invoker는 대기 정렬 seed로만 쓴다"(차이 23)는 뜻을 밝힌다. 이유별 문구다: 설정 꺼짐·`Static`은 Warning(UE도 경고한다), Editor World는 의도한 차이 24라 Info다.
  - `void UnregisterNavigationInvoker(ObjectHandle actor)`: 없으면 아무것도 하지 않는다. 다음 갱신이 그 invoker 없이 활성 집합을 다시 센다(UE와 같다 — 바로 지우지 않는다).
  - 진단: `InvokerCount()`, `IsTileActive(agent, coord)`, `ActiveTileCount(agent)`.
  - 수명: `Initialize`·`OnWorldEndPlay`·`Deinitialize`가 등록을 비운다(UE 컴포넌트는 EndPlay의 `Deactivate`로 푼다). 활성 집합도 같이 비운다.
- 활성 tile 모드(UE `IsUsingActiveTilesGeneration`):
  - 조건은 설정 `generateOnlyAroundInvokers`(bool, 기본 거짓 — UE `bGenerateNavigationOnlyAroundNavigationInvokers`)가 참이고, 갱신 방식이 `Static`이 아니며(UE `SupportsRuntimeGeneration`), Game·Tryout World인 것이다.
  - 설정이 참인데 `Static`이면 `Initialize`에 Warning 한 번 뒤 전체 빌드다(설정을 조용히 버리지 않는다).
  - Editor World는 제한 없이 전체를 짓는다(차이 24 — UE는 편집기에서도 활성 집합만 지어 invoker가 없으면 빈 navmesh다. Rocks는 배치 중 navmesh를 본다).
- 갱신(UE `UpdateInvokers` — 활성 모드가 아니어도 seed를 위해 한다, 차이 23):
  - 설정 `activeTilesUpdateInterval`(초, 기본 1, 0 이상 유한 — 0이면 Tick마다, UE `ActiveTilesUpdateInterval`). World 시간(Tick `deltaSeconds` 합 — 일시정지·시간 배율을 따른다, UE `GetTimeSeconds`)이 다음 갱신 시각 이상이면 한다. 첫 갱신은 첫 빌드 뒤 첫 Tick이다(UE `NextInvokersUpdateTime` 0).
  - Tick 순서: 지연·전체 다시 짓기 → invoker 갱신 → 거두기 → `QueueDirtyTiles` → 정렬 → 내기·동기 다시 짓기 → 색인 유지보수.
  - invoker 위치는 actor root component의 `WorldLocation()`이다(UE actor 위치). actor가 없거나(파괴 요청·회수) root가 없으면 등록에서 뺀다(UE `GetLocation` 거짓 → `RemoveCurrent`, 로그 없음).
  - 정렬 seed는 `SetNavigationSeedLocations` 목록에 마지막 갱신의 invoker 위치(그 agent bit가 있는 것)를 더한 것이다. seed가 바뀌어도 다시 정렬하지 않는다(NV4b와 같다 — 다음 새 좌표 때).
- 활성 집합(활성 모드, agent마다 `HashSet<uint64>` 좌표 — UE `ActiveTileSet`, `UpdateActiveTiles`):
  - 그 agent bit가 있는 invoker마다 tile 폭 w로 생성 범위(tile 중심과 invoker의 XY 거리 제곱 < (w·√2/2 + generationRadius)²)와 유지 범위(< (w·√2/2 + removalRadius)²)를 센다(엄격한 `<`).
  - 살피는 좌표는 UE 식 그대로다(`RecastNavMesh.cpp:4683–4686`): rel = (원점.x − invoker.x, 원점.y − invoker.y), tx는 Floor((rel.x − removalRadius)/w)부터 Ceil((rel.x + removalRadius)/w)까지, ty도 같다. tile 중심은 rel 공간에서 (t·w + w/2)다. Rocks tile 축(world X = 원점.x − (tx + 0.5)·w)이 rel과 같은 방향이라 그대로 옮겨진다(리뷰 M3).
  - 그 범위는 먼저 경계 tile 외접 범위(문맥의 새 공개 `NavTileBuildContext::BoundsTileRange()` — 비면 집합 없음)와 교집합한 뒤 돈다. 반경 상한이어도 비용이 경계 tile 수로 묶이고 좌표 계산이 int를 넘지 않는다(리뷰 M4 — 계산은 double로 하고 교집합 뒤 int로 바꾼다).
  - 새 집합 = 생성 범위 ∪ (이전 집합 ∩ 유지 범위). 빠진 좌표 = 이전 − 유지 범위. 더한 좌표 = 생성 범위 − 이전 집합(UE와 같다 — 생성·지움 반경 사이는 그대로 둔다).
  - 경계 tile 범위 밖 좌표는 집합에 넣지 않는다(차이 23 — UE는 넣고 빈 tile을 짓는다). 판정은 문맥의 `NavTileBuildContext::IsBoundsTile(coord)`(새 공개 — `BuildTile`이 빈 tile을 내는 판정과 같다)다.
  - 빠진 좌표는 대기에서 빼고, 그 자리 tile을 빈 tile 묶음 commit으로 지운다(UE `RemoveTiles` — 판 + 1, 없는 tile만이면 그대로, `TileRebuildCount`에 센다).
  - 짓는 중 job의 좌표가 빠지면 거둘 때 활성 집합에 없는 결과를 버린다(차이 23 — UE는 TODO 6076으로 다시 붙는다).
  - 더한 좌표는 대기에 넣는다(정렬 — UE `ReAddTiles`).
  - navmesh가 없으면(경계 없음) 집합을 비운다.
- 활성 모드의 다른 경로:
  - 전체 빌드(`Rebuild`): 빈 형상으로 navmesh(문맥·tile pool — tile 없음)만 짓는다. 색인·고정 형상은 그대로 채운다. 활성 집합은 비우고 다음 갱신 시각을 지금으로 당긴다 — 다음 Tick 갱신이 이전 집합 없이 생성 범위만 대기에 넣는다(리뷰 M1 — 지연 전체 다시 짓기는 원점을 새로 정해 옛 좌표가 다른 땅을 가리킨다).
  - dirty 영역 좌표는 활성 집합에 있는 것만 대기에 넣는다(UE `IsInActiveSet`).
  - 경계 바뀜 좌표(`BoundsChangedTiles`)는 바꾸기 전 활성 집합으로 거른 뒤 상한 `NavMaxBoundsTileRebuilds`를 센다(리뷰 L5 — invoker와 먼 경계 변경은 전체 다시 짓기로 가지 않는다). 거른 좌표는 모두 대기에 넣는다 — 새 경계 밖 좌표는 `BuildTile`이 빈 tile을 내 지운다(리뷰 M2).
  - 경계를 바꾸면(`ApplyBoundsChange`) 다음 갱신 시각을 지금으로 당긴다. 다음 Tick 갱신이 새 경계 밖 좌표를 집합에서 빼고(그 tile은 이미 지웠거나 지우는 중 — 빈 tile commit은 바뀐 것이 없으면 판을 올리지 않는다), 넓어진 경계의 생성 범위 좌표를 더한다(리뷰 L6).
- 시험:
  - 등록 규칙: 반경 오류, 지움 반경 올림, 같은 actor 다시 등록, 해제, 활성 모드 아님 Warning 한 번, Static 설정 Warning.
  - 활성 모드: BeginPlay 뒤 navmesh에 tile이 없다. 첫 갱신 Tick 뒤 끝까지 돌리면 활성 좌표 tile만 있고, 전체 빌드에서 활성 밖 tile을 지운 것과 byte가 같다.
  - invoker를 옮기면 갱신 주기가 지나야 바뀐다(간격 0.5초·deltaSeconds 1/16 — 2의 거듭제곱 분수라 누적이 정확하다: 7 Tick 뒤 그대로, 8 Tick 뒤 바뀜). 생성 반경에 새로 든 tile은 짓고, 지움 반경 밖 tile은 지우고, 그 사이 tile은 둔다.
  - 정확한 집합: tile 경계에 걸친 invoker 위치에서 기대 집합을 UE 식으로 만들어 `IsTileActive`·`ActiveTileCount`로 단언한다.
  - 간격 0은 Tick마다 갱신한다.
  - 해제·actor 파괴 뒤 갱신에서 모든 tile이 지워진다.
  - agent 마스크: agent 둘 중 하나만 지원하는 invoker는 그 agent만 짓는다.
  - 활성 밖 dirty는 짓지 않는다.
  - 짓는 중 좌표가 빠지면 결과를 버린다: gate로 job을 쥔 채 invoker를 옮기고 간격 0으로 Tick → gate 열고 `WaitForTileJobs` → Tick → 그 좌표 tile 없음.
  - 원점이 바뀌는 경계 이동(지연 전체 다시 짓기) 뒤 끝까지 돌리면 invoker 주변 tile만 있고, 전체 빌드에서 활성 밖을 지운 것과 byte가 같다(M1).
  - invoker가 덮던 가운데 경계를 합 상자 안에서 옮긴 뒤 끝까지 돌리면 같은 비교가 맞다(M2). 경계를 넓히면 다음 Tick에 새 경계 좌표를 짓는다(L6).
  - `DynamicModifiersOnly` 활성 모드는 고정 형상으로 짓는다(전체 빌드 비교).
  - 설정에 없는 agent bit만 가진 invoker는 아무 tile도 만들지 않는다.
  - 활성 모드 아님: invoker 위치가 seed다(동기 경로 순서). Editor World는 전체다.
  - 설정 Validate(`activeTilesUpdateInterval` 음수·비유한 거부, agent 33개 거부).
- 구현 반영(개정 32):
  - 지움 반경 올림 로그는 Debug다(Rocks 로그에 Verbose 단계가 없다 — UE Verbose 대응).
  - `RegisterNavigationInvoker`는 Initialize 전·Deinitialize 뒤 `NotReady`다. 진단 `UsesActiveTiles()`를 더했다.
  - 문맥 공개 함수는 `TileWidth()`·`Origin()`·`IsBoundsTile(coord)`·`BoundsTileRange(NavTileRange&)`(새 공개 값 `NavTileRange`)다. 빌드와 같은 판정을 쓰도록 경계 tile 계산(`NavBoundsTiles`·`TilesOf`·`InBoundsTiles`)을 비공개 헤더 `NavBoundsTiles.h`로 옮겼다.
  - 위치가 비유한인 invoker는 그 갱신에서 건너뛴다(등록은 둔다). 빠진 좌표의 빈 tile은 빈 형상 `BuildTile`로 만든다.
  - 빠진·더한 좌표는 (y, x) 순으로 다룬다(대기 도착 차례가 결정적이다).
  - 경계를 바꾼 Tick은 갱신 뒤라, 넓어진 경계 좌표는 그다음 Tick 갱신이 더한다.
- 리뷰 반영(개정 33):
  - 전체 빌드는 navmesh를 새로 바꾼 agent만 활성 집합을 비운다(M1). Build가 실패해 이전 navmesh를 둔 agent는 집합이 그대로 맞으므로 두고, 이 빌드가 비운 대기·dirty 영역 대신 활성 좌표를 모두 다시 짓는다(할당 실패면 다음 Tick 전체 다시 짓기).
  - 등록은 이 World의 살아 있는 Actor만 받는다(null·component·회수·파괴 요청은 `InvalidArgument` Warning — L2).
  - 위치가 비유한인 invoker는 invoker마다 처음 한 번 Warning이다(다시 등록하면 다시 알린다 — L3).
  - 미룸: `ScanInvoker`가 좌표마다 모든 경계의 tile 범위를 다시 센다(L4). 성능만의 문제라 측정 뒤 경계별 범위 캐시를 정한다.
  - 시험 보강(L1·L5): 원점이 바뀌는 전체 다시 짓기, Build 실패 뒤 이전 navmesh 유지, 짓는 중 빠졌다 다시 드는 좌표.
- 재확인 반영(개정 34):
  - Build 실패 시험은 집합이 생성 범위보다 큰 상태(생성·지움 반경 사이 tile)에서 집합 유지·다시 지은 수·옛 tile 지움을 본다(M1 — 옛 동작이면 실패).
  - 다시 넣기 할당 실패 Warning은 재시도 중 되풀이하지 않는다(L2).
  - 일부 agent만 새 navmesh인 경우는 시험하지 않는다(L1 — 추론 확인: 둔 agent는 옛 문맥·집합, 바꾼 agent는 새 문맥으로 다시 셈). 그 상태의 경계 바뀜은 모든 agent 검사라 둔 agent가 고정 범위에 걸리면 매번 전체 다시 짓기다(맞지만 비싸다).
  - 활성 모드가 아닐 때 Build가 실패해 이전 navmesh를 두면, 그 빌드가 비운 대기·dirty 영역은 다음 바뀜이나 성공한 전체 빌드까지 옛 tile로 남는다(NV4a3a부터의 동작 — L3). 고칠지는 NV5 전에 정한다.

### 4.11 개정 이력

- 개정 1(2026-12-10): 처음 설계 — 범위·모듈·좌표(1장), 생성 설정과 tile 빌드(2장), 질의(3장), 단계 NV1–NV8·NV1 세부·결정 ND1–ND6(4장). 리뷰어 1명 교차 검증 반영(끝점 밖 부분 경로 Detour 수정, 빌드 경로 하나 ND6, 감김·거울·범위 축 규칙, 시작점 밖 `Error`·같은 점·한 poly 끝점, 경로 버퍼 `truncated`, 점을 품는 poly 찾기, 임의 점은 원 밖일 수 있음, 값 범위 정정, 시험 보강).
- 개정 2(2026-12-10): NV1 구현 반영 — agent 이름은 NV2로, `maxSearchNodes` 하한 4(Detour node hash), 할당 hook은 Core `LibraryHeap`·처음 지을 때 한 번, `truncated`는 방어 표지(시험 없음), 경로 비용 정의(구간 거리 × area 비용), raycast 결과 상태, 질의 오류 코드, 모듈 의존(ObjectRuntime·CoreTypeBindings).
- 개정 3(2026-12-10): NV1 리뷰 반영 — 경계 밖 voxel 거르기(UE `ApplyVoxelFilter`), Recast 한도 거부(span 높이 8191·heightfield 16381·경계 높이 — 4.4절 차이 7), raycast buffer 모자랄 때 `hitPoly` 다시 찾기, 임의 점 Detour 실패 Warning, 삼각형 훑기 O(tile × 삼각형)은 NV2·섞인 area 경로 비용은 NV3, 시험 보강.
- 개정 4(2026-12-10): NV2 설계 세부(4.6·4.7절) — 질의 값 형식 World로(ND7), convex·쿠킹 표면은 Physics(ND8), 경계 여럿·tile별 삼각형 분배·병렬 tile, 수집 원소 규칙(UE `ExportRigidBodySetup`), `NavMeshBoundsVolume`, `NavigationSettings`·`NavAgentConfig`, subsystem·agent 고르기. 정적 메시 수집 원천 대신 `BuildBodyGeometry`(1.2·2.4절), 이름 대응 정정(1.4절). 리뷰어 교차 검증 반영(UE 기본 도형 감김은 반대로, Jolt 삼각형 꺼내기 질량 중심, 늦게 읽힌 메시는 형상 바뀜 통지로 다시 짓기, Pawn 관여 규칙, 결과 할당기는 `NavigationAllocator`, `dynamicObstacle` 형상 제외, agent 고르기 세부, 차이 9–11).
- 개정 5(2026-12-11): NV2 구현 반영(NV2a–NV2e) — tile 범위 float 정밀도 한도 2^22 cm(차이 12), 수집 원소의 비유한 값·파괴 요청 제외, NV4로 미룬 것(경계 안만 수집·경계 바뀜 통지·표면 cache), 설정 검사는 설정 문맥 `Validate` 훅, `SelectNavAgent`의 navmesh 있음 배열, Sandbox·쿠커 등록. 리뷰 반영 — 설정된 agent 모두 후보(UE), 고르기 Warning 한 번, 빈 subsystem 질의, 실패 시 이전 navmesh 유지·다음 Tick 재시도, 경계 수집의 파괴 요청 제외.
- 개정 6(2026-12-11): NV3 설계 세부(2.6·3.6·4.8·4.9절) — area 정의 표·기본 area 값(ND9), Rocks Detour filter·누적 경로 비용(ND10), area 이름 참조(ND11), modifier 모양·칠하기·순서(UE `MarkDynamicArea`·`SortAreasForGenerator`), 장애물 Shape·`NavModifierVolume` 수집, 차이 13–17.
- 개정 7(2026-12-11): NV3 설계 교차 검증 반영 — 칠하기 판정은 UE `dtMark*`·`dtReplace*` 이식(floor·cell 중심·r + ½cell), Convex 점 합치기·3점 미만은 modifier 없음, `GrowConvexHull` miter 제한, Null 바꾸기 거부, name pool 검사(`ConfigContext::Names()`), `DT_VIRTUAL_QUERYFILTER` 가드·성능 측정·sliced 경로 주의, heuristic lowest 이력, filter Warning 한 번, volume은 Convex, 아래 원기둥 고침, 차이 15·17–19.
- 개정 8(2026-12-11): NV3a 구현 반영 — 모양 도우미는 `NavGeometry::Add*Modifier` 멤버, tile 선택은 tile 범위 훑기(분배 표 없음), `NavMesh::PolyArea`·`PolyFlags` 추가, cell 단위 판정 시험은 모양 단위로 갈음, 기본 표는 `NavAreaTable()`.
- 개정 9(2026-12-11): NV3a 리뷰 반영 — 배열 성장은 `TryEnsureCapacity`(제곱 복사 없앰), double Recast 변환 공용(`NavCoordinates.h`), 거울 scale.z 원기둥, pool 없는 project 표 거부, Convex 점 전제, tile 고르기 문장·NV4 메모, NV3c 수집이 빌드 검사 조건을 모두 거름, 시험 보강.
- 개정 10(2026-12-11): NV3b 구현 반영 — 가상 filter 측정(+4%), 경로 비용은 node(변 중점) 사이 거리, 잘못된 filter 결과 상태, `NavigationSystem` filter 인자 위치, `NavQueryFilter` 할당기 생성자, 시험 기대 정정.
- 개정 11(2026-12-11): NV3c 구현 반영 — 원소 modifier 공개 함수, transform 합성, 등록 안 된 상자 제외, subsystem `Areas()`·표 실패 시 기본 area, 시험 범위.
- 개정 12(2026-12-11): NV3b 리뷰 반영 — corridor 하나 경로 비용(UE `PostProcessPath` — 투영 점 사이, 부분 경로 포함), 이름 없는 filter 항목 건너뜀, 같은 점 경로는 filter 앞, lowest 0 주의·NV6 질의 filter 저장소·잘린 경로 비용 메모, 시험 보강.
- 개정 13(2026-12-11): NV3c 리뷰 반영 — pool이 다를 때 project area 이름 다시 넣기, `ConfigContext::Names()` 소유 스레드 검사, 쿠킹 convex 중복 점 제거, 차이 20(Convex 원소 transform)·차이 15 순서 보강, 수집 Warning 대상 식별은 NV4, 시험 보강.
- 개정 14(2026-12-11): NV4 설계 — `runtimeGeneration`·Editor는 늘 Dynamic, World 통지 `OnNavigationElementChanged`, nav element 색인(ND13), dirty 영역 표지·tile 고르기·tile 다시 짓기와 commit·판(ND12), worker job·버림·seed 순서, invoker, 차이 21, 세부 단계 NV4a–NV4c. 교차검증 반영: 경계 바뀜도 tile 단위(원점·높이·pool 고정, 넘으면 지연 전체 다시 짓기), handle 순 수집(증분 = 전체 byte 완료 조건), 원천 설정자(volume·`SetCanEverAffectNavigation`·충돌), `navigationTracked` 이동 거르기, Static Game은 색인 없음, `UseAgentHeight`는 원천 없음, UE 넓힘 식, `DiscardCurrentBuildingTasks`·세대 검사, 동시 job 상한, NV4a 순서·한도, Tick 묶기, 큰 영역 Warning, tile pool 상한, 수집 Warning 대상별 한 번.
- 개정 15(2026-12-11): NV4a1 구현 — `NavElementChange`·`OnNavigationElementChanged`, `NotifyNavigationDataChanged`, 보내는 자리(OnRegister 끝·OnUnregister 처음·OnTransformUpdated·충돌 설정자 공통 `UpdateBodyCollision`), `navigationTracked`, NV4a3 전 subsystem 임시 처리, 시험(4.10절).
- 개정 16(2026-12-11): NV4a1 리뷰 반영 — `runtimeGeneration` 설정(기본 Static, Editor는 Dynamic)을 NV4a1에 당겨 Game World 이동·충돌 바뀜 전체 빌드를 막음, volume 상자·장애물 종류 따라가기(`IsNavigationObstacle`), 받는 종류만 다시 짓기, navigation system 꽂는 때 계약, 편집기 속성 편집은 Strata 때, `NavModifierVolume` 알림 실패 Warning, 차이 22, NV2a 통지 줄 대체 표시, 시험 보강. 2차 반영: 표지를 종류 `uint8`(`NavigationTrackTag`)로 — 장애물 끔·해제를 이전 종류로 봄, `DynamicModifiersOnly`는 형상을 따라가지 않음, `Static`이 빌드 뒤 버린 바뀜은 처음 한 번 Info.
- 개정 17(2026-12-11): NV4a2 — 빌드 문맥을 navmesh에 두기, `BuildTile`·`CommitTiles`·`AppendBoundsTiles`, `NavTileCoord`·`NavTileData`(빌드 번호), tile 자리 × 2(`TilePoolSize`), tile byte 좌표 순·link 제외, 수집 handle 순(`CollectNavElements`), 시험(4.10절).
- 개정 18(2026-12-11): NV4a2 리뷰 반영 — `TileInputBounds`, 부분 형상·겹친 같은 비용 modifier·바뀐 tile만 다시 짓기 시험, 판은 navmesh가 바뀔 때만, tile byte `CorruptData`, `BuildTile` 소유 스레드 전용(문맥 사본은 NV4b), 경계 바뀜 문맥 갱신 메모(NV4a3).
- 개정 19(2026-12-11): NV4a3a 설계 — NV4a3을 a3a·a3b로 나눔, 색인(`NavElementIndex`)·채우기·표지와 색인 분리, 통지 처리·dirty 영역 표지, `AppendDirtyTiles`, agent별 대기열·Tick당 8개 동기 다시 짓기·실패 처리, 진단 계수(4.10절).
- 개정 20(2026-12-11): NV4a3a 리뷰 반영 — 색인 상자는 navigation 입력 범위(render bounds 아님)·Moved는 `localBounds` 옮기기, 입력 범위·dirty tile 넓힘에 agent 반경 × 2(miter), `DynamicModifiersOnly` 고정 형상, 전체 빌드 `OutOfMemory` 재시도, 경계 바뀜 전체 다시 짓기는 NV4a3b 전 임시, 시험 보강(OOM 주입 시험은 전역 `NavigationAllocator`라 없음).
- 개정 21(2026-12-11): NV4a3a 리뷰 재확인 반영 — 장애물·modifier volume은 Moved에도 다시 모음(원기둥 modifier 수직), `DynamicModifiersOnly`의 버린 형상 바뀜 Info 한 번, 전체 빌드 `OutOfMemory` 재시도의 Warning은 들어갈 때 한 번·끝날 때 Info.
- 개정 22(2026-12-11): NV4a3b 상세 — 경계 영역과 `UpdateBounds`(고정 원점·높이·tile 자리 안이면 경계만 바꿈)·`AppendBoundsAreaTiles`·경계 밖 `BuildTile`은 빈 tile, 지연 전체 다시 짓기(`NavBoundsRebuildDelay` 0.5초, unscaled delta, 다시 오면 다시 셈), `NavCollectWarnings`로 수집 Warning 대상별 한 번, 설정 `dirtyAreaWarningSizeThreshold`(0 끔, Game·Tryout만).
- 개정 23(2026-12-11): NV4a3b 구현 반영 — EndPlay 정리 중 통지 버림·`OnWorldEndPlay`가 실행 중 갱신을 멈춤, 큰 영역 Warning은 통지마다, 시험 목록.
- 개정 24(2026-12-11): NV4a3b 리뷰 반영 — 경계 영역 대신 `BoundsChangedTiles`(소속·바뀐 거르기 상자 겹침, 남은 상자가 덮는 tile 제외)·좌표 수 상한 `NavMaxBoundsTileRebuilds`(32) 넘으면 지연 전체 다시 짓기, 모든 agent 검사 뒤 원자 적용, 수집 Warning은 (대상, 종류)별·전체 빌드마다 비움, 큰 영역 Warning 빈도 제한 없음 결정, 경계를 모두 지운 지연 동안의 질의.
- 개정 25(2026-12-11): NV4a3b 재확인 반영 — `BoundsChangedTiles` 덮음 예외를 이전·새 경계 모두 덮음으로 넓힘(경계 하나를 옮기거나 키워도 둘레 띠만), navmesh 없는 agent는 지연 전체 다시 짓기로 문구 정정.
- 개정 26(2026-12-11): NV4b 상세 — `NavTileBuildContext`·`CaptureTileContext`·문맥 판 `BuildTile`, job 수명, Tick 순서(거두기를 내기 앞에), 세대 검사·버림, agent별 동시 job 상한·`maxSimultaneousTileJobs`, `Submit` 역압력, seed 정렬(`SetNavigationSeedLocations`, 없으면 원점), 진단·`WaitForTileJobs`, 결정적 시험.
- 개정 27(2026-12-11): NV4b 교차검증 반영 — 동기 경로도 짓는 중 좌표를 건너뜀(M1), 공유 scheduler라 모든 agent 짓는 중 합 상한 min(worker 수, 설정)·시작 agent 돌림(M2), 경계 바뀜 한 Tick 옛 tile 수렴(L1), 실행 중 시험 접점(L2), 다 지음 = 대기 + 짓는 중(L3), `Submit` 굶음 Warning(L4), 문맥 캐시·사본 OOM(L5), seed 없음은 경계 합 중심·seed 비움(L6), 형상 없는 좌표는 job 없이(L7).
- 개정 28(2026-12-11): NV4b 구현 반영 — 시험 접점 공개 헤더 `NavTileJobTestHooks.h`(`beforeBuild`·`failSubmit`), `maxSimultaneousTileJobs` 1 미만은 층 거부, 상한이 찬 agent는 형상 없는 좌표도 다음 Tick, 시험 목록(막힌 worker 동안 파괴 금지).
- 개정 29(2026-12-11): NV4b 리뷰 반영 — GC 병렬 표식 참여자 합류·회수(GC 설계 개정 17)로 tile job이 STW를 늘리지 않음(M1), gate 기다리기 전 job 단언(L1), 실행 중 버림 시험 문구(L2), 시험 접점은 job에 담음(L3), 경계에서 빠진 좌표는 job(L4), 굶음은 이어진 Tick(L5), 버린 뒤 직접 `Rebuild` 실패는 다음 Tick 다시 짓기(L6).
- 개정 30(2026-12-11): NV4c 상세 — invoker 입력 접점(`NavInvokerSettings`·`RegisterNavigationInvoker`), 활성 tile 모드 조건(Static·Editor 제외), 갱신 주기·순서, 활성 집합 생성·유지 범위(UE `UpdateActiveTiles`), 경계 밖 좌표 제외, 빠진 좌표 지움·짓는 중 결과 버림, 활성 모드 전체 빌드, invoker seed, 차이 23·24, 시험.
- 개정 31(2026-12-11): NV4c 교차검증 반영 — 활성 모드 전체 빌드는 집합을 비우고 바로 갱신(M1 — 원점이 바뀜), 경계 바뀜 좌표는 바꾸기 전 집합으로 거른 뒤 상한을 셈·경계 바뀜 뒤 바로 갱신(M2·L5·L6), 살피는 범위는 UE 식(M3)·경계 tile 외접 범위와 교집합(M4), invoker seed·갱신·WP 차이 23에(L1), 활성 모드 아님 로그 이유별(L2), 지움 반경 올림 Verbose(L3), agent 상한 32(L4), 시험 보강(L7).
- 개정 32(2026-12-11): NV4c 구현 반영 — Debug 로그, `NotReady`·`UsesActiveTiles`, 문맥 `TileWidth`·`Origin`·`IsBoundsTile`·`BoundsTileRange`와 비공개 `NavBoundsTiles.h`, 비유한 위치 건너뜀, 좌표 순 처리, 경계 바뀜 다음 Tick 더함.
- 개정 33(2026-12-11): NV4c 리뷰 반영 — 이전 navmesh를 둔 agent는 활성 집합 유지·다시 짓기(M1), 등록은 살아 있는 Actor만(L2), 비유한 위치 Warning(L3), 경계 범위 캐시 미룸(L4), 시험 보강(L1·L5).
- 개정 34(2026-12-11): NV4c 재확인 반영 — Build 실패 시험 판별력(M1), 다시 넣기 Warning 한 번(L2), 일부 agent·전체 모드 빈칸 기록(L1·L3), 개정 이력 순서(L4).
- 개정 35(2026-12-11): NV5 상세(5장) — 레벨 데이터 자리 `LevelAsset.navigationData`(ND14), 편집기 저장이 만듦(ND15), 레벨 경계 tile(ND16), 빌드 지문(ND17), 원점 재배치(ND18), Static만·ModifiersOnly는 NV5d(ND19), 시작 빌드 생략(ND20), 겹친 tile 쌓기(ND21), 미상주 tile(ND22), 실패 빌드 대기 되돌리기(ND23 — L3), World 접점, 단계 NV5a0–NV5d, 차이 25–28.
- 개정 36(2026-12-11): NV5 교차검증 반영 — 짓지 않은 편집 세션 저장은 byte 옮김(M1·ND15), Detour tile 내부 색인 검사 목록(M2), 형식에 높이 범위·레벨 상자와 데이터만 있는 navmesh 규칙(M3), World 접점 자리(RecordActorBatch 뒤·DestroyLevel 첫 요청)와 통지 억제는 소속 판정·NV5d(M4), 재배치 식(L1), 데이터 붙은 뒤 `Rebuild` 거부·BeginPlay 뒤 편입(L2), 데이터 없는 패키지 레벨 Warning(L3), UE 5.8 서술 정정(L4), 자리 키우기 원자성(L5), 붙이기 실패 포기(L6), layoutKey 구조체 크기(L7), needsStreaming 시작점·거짓 양성(L8), ND23은 둔 navmesh 경계 tile 다시 넣기(L9), tile 고르기는 `TilesOf`(L10), 차이 29–33. NV5a0 구현(`RequeueKeptTiles`, 시험 `NavDynamic_FailedBuildRequeuesKeptTiles`).
- 개정 37(2026-12-11): NV5a1 구현(5.11절) — NV5a를 a1(형식·NavMesh 수준)·a2(World·subsystem)로 나눔, 판 불일치는 `Unsupported`, layer 0만, `NavBuildFingerprint`가 이름 pool을 받음, `NavMeshBuilder` 레벨 데이터 함수, `InitDetour` 공유.
- 개정 38(2026-12-11): NV5a1 리뷰 반영(5.11절) — 읽기 검사 확대(빈 tile·off-mesh 거부·양자화·퇴화 변·같은 이름), 같은 상자 하나로, 지문은 이름 pool 필수·빌드 고정 값 포함, 원점 차이 한도.
- 개정 39(2026-12-11): NV5a2 구현(5.11절) — `navigationData`는 `Span`(호출 동안), World 호출 자리, subsystem 붙이기·쌓기·떼기·자리 키우기·시작 빌드·`Rebuild` 거부, `NavMeshBuilder::RemoveTile`.
- 개정 40(2026-12-11): NV5a2 리뷰 반영(BV 상한 65534, 이름 먼저 맞춤, 걷는 영역 없음 표지, 첫 빌드 뒤 패키지 레벨 Warning, 지문 오류 분리)과 `ExportLevelData`·`CollectLevelNavBounds`(5.11절).
- 개정 41(2026-12-11): NV5b1 구현(5.11절) — `LevelAsset` navigation 필드, 저장 내보내기·옮기기, 쿠킹 옮기기(NV5b2에서 당김), 로더 읽기·넘기기.
- 개정 42(2026-12-11): NV5b2 구현(5.6·5.11절) — 쿠킹 지문 Warning, Navigation 모듈 설정 등록, 개정 41 리뷰 반영(영역 없음 레벨 BeginPlay 무경고, 빠진 지원 agent Warning).
- 개정 43(2026-12-11): NV5c 상세(5.7절) — 미상주 집합을 NavMesh 상태로, 경로 시작·끝점·닫힌 node 바깥 변, raycast 나가는 변 판정.
- 개정 44(2026-12-11): NV5c 구현(5.11절)과 상세 교차검증 반영(쪽 0xff, 집합 수명 서술, 열린 node, buffer 모자란 raycast).
- 개정 45(2026-12-11): NV5d 상세(5.5절) — ModifiersOnly 데이터 붙이기, 형상 없는 색인 채우기, 첫 다시 짓기 때 형상 고정, 편입·내림 통지 억제 집합, 살아 있는 좌표·붙이기 세대, 전체 다시 짓기 요청을 좌표 다시 넣기로.
- 개정 46(2026-12-11): NV5d 상세 교차검증 반영 — 소속은 편입 창 레벨 집합(배치 펼침 포함), 고정 형상 레벨 소속·떼기 때 바로 빼기, 해제 억제 없음, 억제는 그 레벨이 맨 위인 좌표만, commit 자리 부족은 자리 키우기, 전체 다시 짓기 대체가 색인도 다시 채움.
- 개정 47(2026-12-11): NV5d 구현(5.11절) — 경계 Info 갈래 없앰(ModifiersOnly는 경계를 받지 않음), 편입 창은 등록·값 바뀜·이동, commit 실패 시험 접점, gate 시험 도우미 공용 헤더.
- 개정 48(2026-12-11): NV5d 리뷰 반영(5.5·5.11절) — 편입 창은 `OnLevelAdopted`에서 닫음, 살아 있는 좌표는 navmesh 경계 안, 고정 뒤 편입 형상은 데이터 레벨만, 전체 다시 짓기 대체는 데이터 모드 agent 기준, 상한에서 새 좌표만 버림.
- 개정 49(2026-12-11): NV5d 재확인 반영 — 레벨 떼기 때 다시 지어 생긴 쌓기 밖 tile을 지우고 미상주로, 데이터 없는 레벨 형상·`Rebuild` 전환·자리 상한 규칙 서술.
- 개정 50(2026-12-11): NV6 상세(6장) — off-mesh link(ND24–ND29), 경로 관찰·무효화(ND30), 비동기 경로 찾기(ND31), sliced 질의는 NV7로(ND32), `RandomPointInNavigableRadius`(ND33), 단계 NV6a1–NV6d, 차이 34–39. 개정 이력 39·40 자리를 바로잡음
- 개정 51(2026-12-11): NV6 상세 교차검증 반영 — 자리 키우기의 salt 보존과 질의 문맥 다시 init, link 투영을 다음 Tick으로 미루고 link 표에 둠, UE 비동기 서술 정정과 중단 표지·남은 질의 되돌리기, 조용히 빠지는 link Warning, `AppendTileBytes` 정규형, 관찰 첫 확인과 모든 `OnTick` 경로, 멈춤 자리를 변경 함수 단위로, 차이 36–39 고침
- 개정 52(2026-12-11): NV6a1 구현(6.10절) — `NavOffMeshLink`·`NavGeometry::links`, 빌드 agent 번호, 저장되지 않은 link 보고(`NavDroppedLink`), 정규형 tile 정점, 레벨 데이터 off-mesh 검사
- 개정 53(2026-12-11): NV6a1 리뷰 반영(6.10절) — 저장 안 된 link는 담은 tile 표시로 판정, off-mesh 다각형 정점 배치·이웃 없음 검사, 6.3.1절 link 고르기·빌더가 알리지 않는 것
- 개정 54(2026-12-11): NV6a2 설계 보강(6.3절) — tile 범위 초과와 시작점 미연결 판정을 빌더로(사유 있는 `NavDroppedLink`), link 표를 요소 색인과 따로 두고 시작 빌드가 표를 새로 만듦
- 개정 55(2026-12-11): NV6a2 리뷰 반영(6.3·6.8·6.10절) — 값이 같은 다시 투영은 owner·Warning 표지 이어받기, 높이 범위 밖 시작점 link 빌더 제외, 물리 장면 없는 투영 Warning, 시험 보강
- 개정 56(2026-12-11): NV6b 세부·구현(6.4·6.8·6.10절) — `Invalidated` 뒤 다시 찾기 사건, 상한 넘김은 다음 Tick·시험 접점, 자리 키우기는 빈 자리 salt도 옮김, `IsValidPolyRef`
- 개정 57(2026-12-11): NV6b 리뷰 반영(6.4·6.8·6.10절) — `Invalidated`는 상한과 관계없이 바로, 다시 찾기만 FIFO 대기 줄, 할당 실패로 사건을 잃지 않음, 자리는 키우기만, 빈 통로 거절, delegate 안 EndPlay·끝난 id
- 개정 58(2026-12-11): NV6c 세부(6.5절) — 요청 id·delegate 형식, 요청 때 agent 고르기, 작업 몸체 hook·중단 확인 차례와 멈춤 hook, 문맥·넘기기 실패는 게임 스레드에서 돌림, 전달 중 abort
- 개정 59(2026-12-11): NV6c 리뷰 반영(6.5·6.10절) — 회수 없이 기다리고 작업의 첫 질의는 늘 끝냄(진전), 넘기기 실패 시험 접점·Debug 수, 공개 주석 전달 시점, 시험 gate 중단 표지, agent 둘·navmesh 없음·동시 질의 시험
- 개정 60(2026-12-11): NV6d 세부(6.6절) — 난수 차례·투영(`findNearestPoly`, 차이 40)·대체 경로 수집기(상한 없음, 차이 41)·swap 지우기, 오류, `NavigationSystem` 접점, 시험(대체 경로를 시험이 첫 후보로 확인). NV1 바로잡음: `ProjectPoint`는 결과 점이 범위 상자 밖이면 NotFound(3.3절 — UE 마지막 확인)
- 개정 61(2026-12-12): NV6d 리뷰 반영(3.3·6.6·6.8·6.10절) — 고르기 난수는 UE와 다른 함수(같은 구조만), 첫 투영 Detour 실패·반경 상한 주의·난수 소비 횟수, CapacityExceeded, `ProjectPoint` 버림 Debug 로그, BV 부정확 원인 문구, 시험 보강(겹친 층·후보 투영 실패·navmesh 위)
- 개정 62(2026-12-12): NV7 상세(7장 07-Crowd.ko.md) — UE crowd 구조 조사, DetourCrowd 반입·UE 기능 patch(ND34·ND35), World 접점 `NavCrowd`·`NavCrowdAgent`(ND36), 기본 agent navmesh(ND37), Tick 자리(ND38), navmesh 교체 뒤 요청 다시 걸기(ND39), agent id(ND40), 설정(ND41), 사용자 link 미룸(ND42), sliced 공개 API 없음(ND43), 단계 NV7a1·a2·a3·b, 차이 42–45
- 개정 63(2026-12-12): NV7 상세 교차검증 반영(7장) — UE fork 차이 전부(공유 경계·core `findWallsInNeighbourhood`·sliced heuristic 배율·회피·경계·통로·대기열) patch 범위로, filter 칸 포인터화(ND38), Detour navmesh 판으로 교체 즉시 반영·자리 키우기는 통로 유지·`Rebuild`는 다시 넣고 `OnCrowdReset`(ND39 — 요청 다시 걸기 철회), 등록·용량·`OnCrowdRejected`(ND40), 설정 바로 반영(ND41), link 속도 통과(ND42), Tick 자리·일시정지(ND44), 호출 시점(ND45), 움직이는 목표, 접점 보강, 단계 NV7a4·b1·b2, 시험은 UE 식 손계산 값
- 개정 64(2026-12-12): NV7a1 세부(7.6절) — DetourCrowd 6쌍 반입(고치지 않음), 공개 경계, 시험의 Recast 헤더 접근(BD29 Monolithic 시험 예외), upstream crowd 시험(긴 복도 — 대기열이 세 Tick 이상, 목표 도착)
- 개정 65(2026-12-12): NV7a2 세부(7.6절) — core diff 결과(결과를 바꾸는 차이 없음, `findWallsInNeighbourhood`는 공유 경계와 함께 NV7a4), sliced heuristic 배율·비용 상한 겹쳐 쓰기, filter 칸 = 포인터·배율 짝(칸 번호는 crowd 소유 — UE 덮어쓰기 결함 따르지 않음), 단계 함수 분할, 대기·link 복귀·속도 0·상태 갱신·통로 밖·통로 지정 접점, `checkPathValidity` UE 차례, 시험
- 개정 66(2026-12-12): NV7a2 리뷰 반영(7장) — 대기열 요청 취소(`dtPathQueue::cancel` — agent 빼기·filter·이동 요청 바꿈, 차이 48), filter 수명·칸 배율 다시 부르기(ND38), `findNearestPoly`·`getPolyHeight` upstream 규칙(차이 47), `FindEdges` 범위는 NV7a4, 0-agent `update`·NONE 건너뛰기 주의, `// ROCKS:` 표지 철자, 시험 보강(배율·상한 판별, 대기열 경유, 시계 0, NONE 건너뛰기, NV7a1 궤적 golden, 시험 점 줄)
- 개정 67(2026-12-12): NV7a3 세부(7.6절) — UE 회피·경로 diff 결과, NV7a3a(회피 질의 UE 매개변수·사용자 패턴·적응 패턴 차례·범위 배수·오른쪽 치우침·선분 무시와 0.1초 표본 버림, 회피 group, `initAvoidance`, 경계 선분 높이·표지·진행 방향 점수)와 NV7a3b(모퉁이 offset·이른 도착·가시 목표 거리·`OPTIMIZE_VIS_MULTI`·단일 area 가시·off-mesh 남기기와 속도 통과·감속 표지·분리 거름·`movePosition` 실패)로 나눔, 차이 49
- 개정 68(2026-12-12): NV7a3 세부 교차검증 반영 — group 판정 주체(나의 무시·피함 × 이웃 group), 분리 거름은 정규화하지 않은 내적(−1은 꺼짐 아님, Validate 범위 없음), 매개변수 복사 차례, 표본 없는 깊이의 멈춤, `sideBiasThreshold` 기본은 Rocks 선택, 이른 도착 켜짐·기억 수명, off-mesh 속도 세부, 단일 area filter flags, `resetMoveTarget` `dvel`, upstream 궤적 시험 재기준 방침, 결함 목록(차이 49) 보강. NV7a3a 구현 교차검증 반영 — `initAvoidance` 실패 시 옛 질의 유지, 회피 설정 번호 거부, 질의 없을 때 설정 함수 거짓, dtCrowd 수준 차이(`init`의 회피 질의·`sideBiasThreshold` 기본·빈 패턴 배열)를 49에, crowd 단계 배선 시험
- 개정 69(2026-12-12): NV7a3b 구현 세부 — 통로 자르기의 마지막 칸은 그대로, 분리 거름·off-mesh 속도의 0 벡터 보호, 설정 함수 검사(bool), UE 구간 link 끝점 인자·`moveTargetPosition` 상태 무시는 들이지 않음, 리뷰 반영 — 이른 도착 켜짐은 `addAgent`만 끄고 `setCorridor`·`reset`은 기억만 지움(UE와 같게), 7.8절 49에 offset·이른 도착·단일 area의 실패 처리와 설정 검사 추가, 띄우기 배수 Validate는 유한 ≥ 0
- 개정 70(2026-12-12): NV7a4 세부(7.6절) — Detour core `findWallsInNeighbourhood`(UE 규칙, 벽 상한 초과는 `DT_BUFFER_TOO_SMALL`), 공유 경계 `dtSharedBoundary`(반경 × 1.5, 재사용 조건, 무효 자리 바로 비움, 2초 청소, filter·단일 area 키 분리), 경계 공유 update(통로 양쪽 벽 빼기), crowd 근접 단계는 매 Tick 공유 자리로 경계를 고름(UE 결과와 같게), 공개 벽 질의는 들이지 않음, 리뷰 반영 — 칸에 filter를 넣을 때 그 키 자리를 비움(`forgetFilter`), 무효 자리 즉시 비움·자리 찾기 차례의 반경 끝 벽 차이와 49항 보강
- 개정 71(2026-12-12): NV7b1 세부(7.6절) — Detour navmesh 판 `detourMeshSerial`, World crowd 접점 형식(`NavCrowdAgentParams` 기본은 UE 순수 접점, follower 기본 상수, `NavCrowdAvoidanceConfig`는 World로), 추가 조회 3개의 오류 규칙과 연결 끝점 차례(7.8절 50), `NavCrowdSettings` 칸·Validate(`maxAgents` 상한 16383, 회피 설정 기본은 번호의 기본(코드 — 0–3 UE 품질) — Navigation을 링크하지 않는 프로그램도 `Engine.json5`를 읽게, 간격 0 허용, 적응 표본·UE ClampMin·Max 검사)
- 개정 72(2026-12-12): NV7b2 세부(7.6절) — a·b로 나눔, crowd Tick 자리는 World 엔진 단계 `CrowdUpdate`(PrePhysics 시작 — 엔진 런타임 ERD121), 관리자 수명·만들기 차례(회피 설정은 `initAvoidance` 뒤)·agent 거부 조건·Tick 안 등록 미룸·설정 바뀜 반영(구조 칸은 다시 만들기, setter 값 유지)·`Rocks.patch` 6(읽기 함수, b의 `rebindNavMesh`·`releaseFilter`). 교차검증 반영: 해제는 접점을 바로 끊고 Detour 빼기만 Tick 끝, 다시 만들기·알림은 crowd Tick 처음뿐(낡은 crowd에 요청은 거짓, Tick 도중 `Rebuild`는 `Busy`, 콜백 뒤 낡으면 남은 단계 멈춤), filter 사본은 dtCrowd 칸 번호 고정 16칸, `PostMovePointUpdate`·`ApplyVelocity` 대상 UE대로, 다시 넣을 때 앞 다각형 유지, 매 Tick 비유한 입력 거름, Editor World crowd 없음, 7.8절 51. 코드 리뷰 반영: 조회 콜백 안 NavCrowd 변경 거부(Error)·`Rebuild` `Busy`, 알림 id 차례·같은 id 마지막만·낡은 거부 안 보냄, 움직이는 목표 Warning 따로, 미룬 등록 자리 미리 잡기, 만들기 실패 시험은 시험 접점 `failCrowdCreation`
- 개정 73(2026-12-12): NV7b2b를 b1(이동 요청·filter 칸·`releaseFilter`)과 b2(`rebindNavMesh`·자리 키우기와 tile·link 장면 시험)로 나눔. 요청 세부(UE 차례·검사 — 시작 > 끝·투영 실패는 거짓, Clear·Pause는 참·거짓, Detour 목표는 투영 전 target), filter 칸 고르기(같은 비용 사본 다시 쓰기·빈 칸 `releaseFilter`), `dtPathQueue::rebind`, 낡은 동안 등록한 기록은 다시 묶은 뒤 넣기. 교차검증 반영: 칸 판단은 Detour 활성 표지·칸 번호 확인 Error, 배율 검사를 칸 비우기 앞에, SetAgentMoveTarget은 UE 차례(투영 실패도 filter·상태 바꿈), 옛 NV7b2b 블록 지움, b2 다시 묶기는 Tick 밖 첫 사용에도·pathq handle 유지, 7.8절 52.
- 개정 74(2026-12-12): NV7b2b2를 a(`rebindNavMesh`·`dtPathQueue::rebind` — handle 유지, Tick 밖 등록·요청·갱신은 먼저 다시 묶기, 자리 키우기·충돌 해소 시험)와 b(장애물·link·tile 장면 시험)로 나눔. 낡은 동안 등록 기록 표지는 두지 않음(Tick 밖 다시 묶기로 필요 없음).
- 개정 75(2026-12-12): NV7b2b2a 리뷰 반영 — Tick 끝 늦은 등록 넣기도 먼저 다시 묶음(Tick 콜백 안 자리 키우기 뒤 같은 Tick 등록이 crowd에 들어가지 않던 것), 찾는 중(`WAITING_FOR_PATH`) 요청 되돌리기 시험은 장면이 필요해 b2b로 옮김, ND39 판 견주기 자리를 navmesh를 읽는 함수로 좁힘.
- 개정 76(2026-12-12): NV7b2b2b 시험 설계 — 상태를 봐야 하는 셋(다시 묶기 되돌리기·칸 바꿔 쓰기 취소·옛 벽)은 Detour 시험, 여섯은 관리자 장면 시험(벽 틈 둘·작은 tile·Dynamic·link). 다시 묶기 되돌리기가 없어도 낡은 ref가 실패해 REQUESTING으로 다시 찾으므로 도착으로는 구분되지 않아 Detour 상태로 본다(개정 75의 "구분된다" 정정). tile 바뀜 다시 찾기는 확인 간격 뒤가 아니라 다음 경로 확인(매 Tick — UE와 같다)으로 정정. 교차검증 반영: handle은 "크다"로 단언, 칸 바꿔 쓰기·Resume 장면 조건, Dynamic 시험은 Pause·판 gate·긴 확인 간격으로 결정적으로.
- 개정 77(2026-12-12): CR39(AI 컨트롤러 — [엔진 런타임](../EngineRuntime/39-AiController.ko.md) 39장) 요청으로 World 접점 둘을 더한다 — `SetWatchedPathEnd`(다시 찾기 끝점), `HeuristicScale(agent)`(6.4절). NV8(디버그 표시)은 렌더 RS13이 없어 미룬다.
- 개정 78(2026-12-14): NV7b2b2b 리뷰 반영 — link 시험은 link 다각형이 양 끝 바닥 다각형과 다르고 통로에서 그 사이임을 단언(통로에 있다만으로는 바닥 다각형도 통과), Resume(false) 뒤 다시 가속(Pause 중 속도 0)을 단언, Dynamic 시험 gate에 대기·실행 tile 0을 더함(worker 나눠 반영에도 결정적), 작은 tile 실제 폭 285 cm 기록.
- 개정 79(2026-12-15): AI 런타임 AI6a(smart link) Navigation 몫(6.11절) — custom link 표(ND46), 다시 짓지 않는 area 바꾸기(ND47), tile 붙이기 칠하기(ND48), smart link 정규형 Null(ND49), 경로 점 link id·crowd link 시작·복귀(ND50 — ND42를 풂), 차이 53–55.
- 개정 80(2026-12-15): 개정 79 교차검증 반영(6.11절) — 칠하기로 닫힌 link는 관찰이 off-mesh flags로 죽은 경로로 봄(ND47, 차이 57), tile 붙이기 길 전부(실패 되돌리기·레벨 떼기 다시 붙이기 포함)와 subsystem이 builder 호출 뒤 칠함(ND48), 모르는 area는 Null로 닫음, 정규형 writer 둘, crowd 알림 UE 차례·사이 다시 확인, 죽은 handle 칸 지움·성공한 등록만 해제, 주의 둘, 차이 56·57.
- 개정 81(2026-12-15): AI6a 구현 반영(6.11.5절) — `NavLinkSourceComponent` 공통 부모, 붙이는 길 호출 자리, `CanonicalTilePoly`, proxy subobject 기본값, 시험·미룸.
- 개정 86(2026-12-15): 3.7절 리뷰 반영(3.7.6절) — HasNavMesh(ND55), 펼치지 않은 node 위치, 규칙 대조 시험.
- 개정 85(2026-12-15): 3.7절 구현 반영(3.7.5절) — World 결과 형식, Detour patch 읽기 규칙, 시험 조정.
- 개정 84(2026-12-15): 3.7절 설계 리뷰 반영 — 열리기 전 node는 시도마다 위치를 다시 씀(UE), 거절 거리는 cost 칸, 시험 보강.
- 개정 83(2026-12-15): AI 런타임 AI8b EQS 질의 보조(3.7절) — raycast 시작 표지, batch 투영, 여러 높이 투영, 경로 거리 검색(ND51–ND54).
- 개정 82(2026-12-15): AI6a 구현 리뷰 반영(6.11.6절) — 등록·해제 칠하기 모음, 바꿀 것 없으면 질의 안 멈춤, 편입 끝 Warning, commit 일부 실패 칠하기, crowd hook 맡음 여부(차이 58), 레벨 인스턴스 한계(차이 59), 시험 보강.
- 개정 87(2026-12-15): CM16a2 비Primitive nav 요소(2.7절) — `ComponentModifier` 종류·subsystem 접점 셋(ND56)·Tick 처음 묶기(ND57)·주인 Primitive 따라가기(ND58)·`includeAgentHeight`와 `UseAgentHeight`(ND59)·World `SceneComponent::transformUpdated`(ND60), 차이 17 갱신·25–27.
- 개정 88(2026-12-15): 개정 87 설계 리뷰 반영 — 주인 따라가기 범위를 줄임(표지 0 상대 이동은 UE와 같은 한계), 통지 안 const 판정 `FollowsChangeOf`·모든 출구·대기 넣기만, 해제 관문, ND57 이유, 구독자 계약, Tick 처음 구독 맞추기, 표지 OR, spline 통지 이름 `NotifyNavigationDataChanged`, 시험 보강.
- 개정 93(2026-12-18): crowd agent 접점 `NavCrowdAgent`를 반사 interface `INavCrowdAgent`(`ROCKS_INTERFACE(NativeOnly)`, protected 비가상 소멸자)로 바꿈(7.3절) — `CrowdFollowingComponent`가 접점 멤버 대신 직접 상속한다. 접점 멤버가 소유 컴포넌트를 참조로 쥐어 shadow 대조의 RMC2205였다.
- 개정 91(2026-12-15): CM16b `NavPathQuery::skipStringPulling`(3.2절).
- 개정 90(2026-12-15): CM16a2b 세부 — 수집 Warning 종류 `OwnerElement`·`Source`(2.7.1절), spline 통지 자리 `FinishEdit(false)`(2.7.3절).
- 개정 89(2026-12-15): CM16a2a 구현 리뷰 반영 — 전체 빌드 뒤 구독 맞추기, component 안 주인 Primitive·원소 실패 격리와 Warning(문맥 `warnings`), 수집 거부는 OutOfMemory 아닌 모든 오류, 차이 28(agent 높이 넓힘 순서).
- 개정 95(2026-12-23): NV9 상세(8장 08-StreamingCells.ko.md) — 월드 스트리밍 셀의 navigation 데이터. tile 묶음을 쿠킹이 셀에 나눠 실음(ND61–ND63), 주 데이터는 좌표 목록만(ND64), 셀 오르내림 통지(ND68), 층에 든 Actor(ND69), Tryout(ND70), 차이 60–63.
- 개정 96(2026-12-23): NV9 설계 리뷰 반영 — 8.7절을 "바뀐 좌표" 집합으로 다시 씀(셀 재로드 뒤에도 실행 중 바뀜 유지, 옆 셀 형상이 나중에 오면 다시 짓기), 저장 셀 표지 `baseNavigation`을 쿠킹이 계산, 주 맵 교체와 좌표별 job 버리기(8.6절), 나눠 싣는 쿠킹과 셀 읽기를 NV9b에 함께 둠, 층 판정은 묶음이 확정한 층 가운데 하나라도.
- 개정 97(2026-12-23): NV9b 구현 반영 — 주 Level을 뗄 때 유령 tile은 있는 tile을 훑어 지우고 미상주로 두지 않음, job 버림 표지, 처음 tile 자리 상한 16,384(8.6절), 할당 실패는 스트리밍하지 않는 레벨의 쿠킹도 멈춤, 클라이언트 전용 격자 알림은 로그만(8.4절). 리뷰 반영 — 셀 알림에 셀 번호, 미상주로 막는 좌표의 범위(8.6절), 붙이는 시간은 NV9c와 함께 처음 빌드할 때 잼.
- 개정 98(2026-12-23): NV9c 구현 반영(8.7절) — 해제 통지는 파괴 이유로 가름, 앞 맵의 레벨에서 온 통지와 새 주 데이터가 붙기 전에 쌓인 통지는 새 맵의 바뀜이 아님, 전체 다시 짓기는 처리하지 않은 실행 중 바뀜을 먼저 적음(링크와 nav 관여 Component의 대기 포함), 시작 전 편입 규칙이 영구 Level과 nav 관여 Component를 덮음.
- 개정 99(2026-12-23): NV9d 상세(8.8절) — 뺄 Actor는 셀 나누기 함수로 정함, `ExportLevelData`가 뺄 Actor 목록을 받아 그 Actor가 닿는 좌표만 `BuildSubset`으로 다시 지음, 경계 volume은 층과 무관, 층 종류 읽기 실패와 옛 데이터의 규칙. 8.10절의 `Editor` 층 문장을 바로잡음(그 층에만 든 벽은 막는다).
- 개정 100(2026-12-24): NV9 붙이기·떼기·자리 키우기 시간을 재서 적음(8.6절 비용), 기본 묶음이 한 프레임을 넘어 NV9e 추가(여러 프레임에 나눠 붙이기 ND71, 다시 잇지 않는 자리 키우기 ND72)
- 개정 101(2026-12-24): NV9e 상세와 구현(8.6.1·8.6.2절) — 셀 tile의 붙이기·떼기를 줄 하나에 쌓아 Tick마다 `maxStreamedTilesPerTick`개씩, 편입 데이터는 byte를 옮겨 받을 수 있는 `LevelNavigationData`, `HasPendingLevelTiles`·`OnStreamingBlocked`, 자리 키우기는 Detour navmesh를 바꾸지 않아 crowd 다시 묶기를 거둠(5.5·6.4·6.5·6.11·7.6절), 비용을 다시 재서 표를 새로 씀(8.6절)
- 개정 102(2026-12-24): 9장 디버그 표시 설계(NV8a·b·c, ND73–ND78). 렌더 RS13이 끝나 NV8을 시작한다
- 개정 103(2026-12-24): NV8b 상세(9.6절, ND79·ND80)
- 개정 106(2026-12-24): `NavigationSystem::AgentStepHeight` 질의(3.7.6절) — Smart Object 입구 찾기가 쓴다.

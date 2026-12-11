# 내비게이션 — 3. 질의

[목차](README.ko.md)

## 3. 질의

### 3.1 공통

- 위치 인자·결과는 Rocks 월드 좌표(double, cm)다. 비유한 인자는 `NavQueryResult::Invalid`(UE `Invalid`)다.
- **경로 버퍼**: poly 통로 버퍼는 `maxSearchNodes`개다(통로는 방문 node 수를 넘지 않는다). straight path 점 버퍼는 통로 길이 + 2다. 두 버퍼는 지을 때 한 번 잡는다. 이 크기면 넘칠 수 없으므로(통로 ≤ node pool, 꺾이는 점 ≤ 통로 + 1) Detour가 버퍼가 모자란다고 할 때(`DT_BUFFER_TOO_SMALL`) 세우는 결과 표지 `truncated`는 방어 표지다(NV6 off-mesh link가 점을 더할 때 다시 본다 — UE는 Detour를 동적 배열로 고쳐 쓴다).
- **질의 범위**(UE `GetModifiedQueryExtent` — `NS/Public/NavMesh/RecastNavMesh.h:1284–1288`): 인자로 범위를 주지 않으면 agent `defaultQueryExtent`이고, 높이 성분에 `verticalDeviationFromGroundCompensation`을 더한다. 범위는 점을 중심으로 한 반 크기 상자다(Rocks X·Y는 수평, Z는 높이).
- **결과 상태** `NavQueryResult`(UE `ENavigationQueryResult` — `E/Classes/AI/Navigation/NavigationTypes.h:638–647`): `Invalid`(인자 잘못), `Error`(navmesh 없음·내부 오류 — 원인 Warning), `Fail`(찾지 못함), `Success`. 미상주 tile·부분 경로는 결과 struct의 표지(`partial`)로 따로 알린다(EIP 19절 NeedsStreaming·Blocked는 NV5 스트리밍 때).
- **query context**: Detour `dtNavMeshQuery`는 스레드 안전하지 않다. NV1은 navmesh가 게임 스레드 질의 context 하나를 가진다(node pool 크기 `maxSearchNodes`). 비동기 질의(NV6)는 worker별 context를 대여하고 질의 동안 navmesh 판 lease를 쥔다(EIP 19절).
- poly 식별자 `NavPolyRef`(uint64 — Detour `dtPolyRef`, `DT_POLYREF64`)는 navmesh 판이 바뀌면 무효일 수 있다(tile 다시 짓기 — Detour salt가 잡는다).

### 3.2 경로 찾기

`FindPath(const NavPathQuery&) → NavPathResult`(UE `ARecastNavMesh::FindPath`·`FPImplRecastNavMesh::FindPath`).

`NavPathQuery`(UE `FPathFindingQueryData` — `NS/Public/NavigationSystemTypes.h:36–47`): `start`·`end`, `filter`(`const NavQueryFilter*` — null이면 navmesh 기본 filter, 3.6절), `costLimit`(기본 최대 — UE `TNumericLimits::Max`), `allowPartialPaths`(참), `requireNavigableEndLocation`(참), `queryExtent`(없으면 3.1절).

순서(UE `RecastNavMesh.cpp:3870–3884`, `PImplRecastNavMesh.cpp:1326–1354`·`1465–1504`):
0. 시작점과 끝점이 거의 같으면(UE `IsNearlyZero` — 성분 1e-4) 끝점 하나짜리 경로로 `Success`다.
1. 시작점을 범위 안 가장 가까운 poly에 투영한다(`findNearestPoly`). 없으면 `Error`이고 결과 표지 `startNotNavigable`을 세운다(UE `ErrorStartLocationNonNavigable`).
2. 끝점도 투영한다. 없을 때 `requireNavigableEndLocation`이면 `Fail`, 아니면 끝 poly 없이(`endRef` 0) 투영하지 않은 끝점을 heuristic 목표로 갈 수 있는 데까지 부분 경로를 찾는다(UE가 고친 Detour 동작 — ND4 수정에 넣는다).
3. `findPath`(heuristicScale, costLimit) → poly 통로. 끝에 닿지 못하면(Detour `DT_PARTIAL_RESULT`) 부분 경로다. `allowPartialPaths`가 거짓이면 `Fail`. node pool이 모자라면(`DT_OUT_OF_NODES`) 부분 경로이고 결과 표지 `outOfNodes`를 세운다(EIP 19절 — 한도 초과를 명시 결과로).
4. `findStraightPath`(string pulling — UE 기본 `bWantsStringPulling`) → 경로 점. 부분 경로의 끝점은 마지막 poly 위 끝점에 가장 가까운 점이고(`closestPointOnPoly`), 통로가 poly 하나뿐이면 그 poly 경계 위 가장 가까운 점이다(UE `closestPointOnPolyBoundary` — `PImplRecastNavMesh.cpp:1347–1354`).

`NavPath`: 점 배열 `NavPathPoint{location, polyRef, flags(Start·End·OffMeshLink)}`, `cost`(UE `FNavMeshPath::GetCost` — A* corridor의 누적 비용: 다각형 사이 이동 거리 × area 이동 비용 + area 진입 비용, 끝점 구간 포함. 이동 거리는 Detour node 위치(공유 변의 중점) 사이라 꺾이는 점 길이 `Length()` 이상이다(UE와 같다). corridor가 다각형 하나면(같은 다각형, 또는 시작 다각형에서 멈춘 부분 경로 — 끝에 닿지 못함·비용 상한·끝 poly 없음) 투영한 시작점과 끝점(끝 poly가 없으면 투영하지 않은 끝점)의 직선 거리 × 시작 area 이동 비용 — UE `PostProcessPath`의 `CalcSegmentCostOnPoly`(`PImplRecastNavMesh.cpp:1547–1551`). 그 밖의 부분 경로는 마지막 다각형까지의 누적 비용. 점 버퍼 때문에 `truncated`인 경로도 비용은 잘리기 전 corridor 기준이다. NV1·NV2는 꺾이는 점 구간 식이었다), `Length()`(점 사이 3차원 거리 합), `partial`, 지은 navmesh 판(`navMeshVersion`). 비유한 위치·음수 범위·음수(NaN) 비용 상한은 `Invalid`, 빈 navmesh·Detour 내부 실패는 `Error`(Warning)다. 경로 무효화 통지(UE `FNavigationPath` 관찰자)는 NV6이다.

### 3.3 점 투영

`ProjectPoint(point, extent = 기본) → Result<NavLocation>`(UE `ProjectPointToNavigation`): 범위 안 가장 가까운 poly 위 가장 가까운 점과 poly ref. 없으면 `NotFound`. 그 점이 범위 상자(수직 보정 포함) 밖이면 `NotFound`다 — Detour BV 질의는 상자 밖 poly를 낼 수 있다(BV 질의 부정확 — UE 주석 "BVTree imprecision". 질의 상자를 tile header 경계로 자르는 것이 원인으로 보이나 재지 않았다)(UE `ProjectPointToNavMesh`의 마지막 확인과 같다, 개정 60). 경로 끝점·임의 점 origin 투영은 이 확인이 없다(UE `InitPathfinding`·`GetRandomReachablePointInRadius`와 같다).

### 3.4 raycast

`Raycast(start, end, filter = 기본) → NavRaycastResult{result, hit, hitLocation, hitPoly}`(비유한 위치는 `Invalid`, 빈 navmesh는 `Error`)(UE `ARecastNavMesh::NavMeshRaycast`·`FPImplRecastNavMesh::Raycast` — `NS/Private/NavMesh/RecastNavMesh.cpp:3981–3995`, `PImplRecastNavMesh.cpp:1244–1290`):
- 시작점을 기본 범위 안에서 그 점을 수평으로 품는 poly에 놓는다(UE `findNearestContainingPoly` — `NM/Private/Detour/DetourNavMeshQuery.cpp:1348–1405`: `queryPolygons`로 범위와 겹치는 poly를 모으고, 점을 수평으로 품는 poly 가운데 poly 위 가장 가까운 점까지 거리가 가장 짧고 그 차이가 범위 안인 것). upstream에는 이 함수가 없어 Rocks 쪽에서 `queryPolygons`(callback `dtPolyQuery` — 후보 수 제한 없음)·`closestPointOnPoly`의 `posOverPoly`(수평으로 품음)로 같게 짠다(`findNearestPoly`는 수평으로 더 가까운 이웃 poly를 고를 수 있어 쓰지 않는다). 없으면 `hit` 참·`hitLocation` = 시작점이다(UE hit 시간 0).
- 그 poly에서 끝점 방향으로 navmesh 위를 걸어(`dtNavMeshQuery::raycast`) 경계에 막히면 `hit` 참이고 `hitLocation` = start + (end − start) × t(3차원 선분 보간 — UE와 같다), `hitPoly`는 마지막 poly다(지난 poly buffer가 모자라 `DT_BUFFER_TOO_SMALL`이면 마지막 칸이 멈춘 poly가 아니므로 멈춘 점을 품는 poly를 다시 찾는다).
- 막히지 않으면 `hit` 거짓·`hitLocation` = 끝점이다.

### 3.5 임의 점

- `RandomReachablePointInRadius(origin, radius, RandomStream&) → Result<NavLocation>`(UE `GetRandomReachablePointInRadius` — `RecastNavMesh.cpp:1922–1966`): origin을 수평 기본 범위·높이 무제한으로 투영한 poly에서 시작해, 원과 닿는 이어진 poly 가운데 면적 비례로 하나를 고르고 그 poly 안 임의 점이다(`findRandomPointAroundCircle`). 점은 원 밖일 수 있다(고른 poly가 원과 닿기만 하면 된다 — UE와 같다). 반경이 음수면 `InvalidArgument`, 투영 실패·Detour 실패면 `NotFound`다.
- `RandomPointInNavigableRadius`(UE — 이어지지 않아도 되는 navmesh 위 점)는 NV6이다.
- 난수원은 호출자가 넘기고 [0, 1) 값을 낸다(같은 seed면 같은 점 — 결정성 시험).

### 3.6 area·filter(NV3)

- area(UE `UNavArea` — `NS/Public/NavAreas/NavArea.h`, `NS/Private/NavAreas/NavArea*.cpp`): `NavAreaDefinition{name, defaultCost(1, 0 이상), fixedAreaEnteringCost(0, 0 이상), drawColor, areaFlags(uint16, 1 — 0이면 걸을 수 없음)}`.
- 기본 area 넷(값 UE와 같다): Null(번호 0, 비용 FLT_MAX, flag 0, 색 (38, 38, 38, 64)), Obstacle(1, 1000000, flag 1, 색 (127, 51, 0)), LowHeight(62, `BIG_NUMBER` 3.4e38, flag 0, 색 (0, 0, 128)), Default(63, 1, flag 1, 색 (140, 255, 0, 164)). Default·Null 색은 `BaseEngine.ini`(3068–3072), 나머지는 생성자다. 기본 걷기 area는 Default, 기본 장애물 area는 Obstacle이다(UE `SetDefaultWalkableArea`·`SetDefaultObstacleArea` — `NavigationSystem.cpp:966–967`).
- 프로젝트 area는 `NavigationSettings::areas`에 더한다(UE는 `UNavArea` 하위 클래스 — ND9). 번호는 설정 순서로 2부터 61까지다(UE `GetNewAreaID`는 빈 번호를 차례로 주고 0·62·63을 건너뛴다 — `RecastNavMesh.cpp:1109–1134`). 60개를 넘거나, 이름이 비거나 겹치거나(기본 이름 포함), 비용이 음수·비유한이면 설정 검사 실패다.
- area 표 `NavAreaTable`(번호 → 정의, 이름 → 번호): 빌드가 받아 navmesh가 사본을 쥔다(기본 filter·filter 이름 해석). 이름 비교는 `Name` 같음(pool domain 포함)이라 프로젝트 area 이름(설정 문맥 Registry pool)·modifier·filter 이름(World·레벨 객체 pool)·기본 area 이름(표를 만들 때 넘긴 pool에 넣는다)이 한 pool이어야 한다. subsystem은 Initialize에서 설정 문맥 pool(`ConfigContext::Names()`)과 World registry pool이 같은지 보고, 다르거나 World pool이 없으면 Warning이다(agent·area 이름이 맞지 않는다 — 엔진은 한 pool을 쓴다).
- filter `NavQueryFilter`(World 값 형식 — UE `UNavigationQueryFilter`·`FRecastQueryFilter`): `areas`(`NavFilterArea{area, excluded, overrideTravelCost·travelCostOverride, overrideEnteringCost·enteringCostOverride}`), `includeFlags`(0xffff), `excludeFlags`(0).
- 적용(UE `InitializeFilter` — `NS/Private/NavFilters/NavigationQueryFilter.cpp:58–92`): navmesh 기본 filter(area마다 defaultCost·fixedAreaEnteringCost, Null 제외 — UE `FRecastQueryFilter::Reset`)에서 시작해 차례로 적용한다. 제외는 이동 비용 FLT_MAX, 덮어쓰기는 이동 비용 max(1, 값)·진입 비용 max(0, 값)이다. 같은 area가 여러 번이면 뒤의 것이 이긴다. 이름 없는 항목은 건너뛴다(UE AreaClass 없음과 같다 — 에디터에서 막 더한 항목이 질의를 막지 않게). 모르는 area 이름·비유한 덮어쓰기 값은 질의 `Invalid`다(UE는 모르는 이름을 건너뛴다 — 4.4절 차이 14). 시작·끝이 같은 점인 경로는 filter를 보기 전에 끝난다(UE와 같다). Warning은 navmesh마다 한 번이다(AI가 프레임마다 질의한다). 이름 해석은 질의마다 한다(area 수가 적다 — UE는 navdata마다 filter 클래스별 사본을 둔다, `NavigationQueryFilter.cpp:50`).
- 통과(UE Detour `passInlineFilter` — `Navmesh/Public/Detour/DetourNavMeshQuery.h:109–118`): poly flag & include ≠ 0, flag & exclude = 0, area 이동·진입 비용 < FLT_MAX. 비용(UE `getInlineCost`): 거리 × 현재 poly area 이동 비용 + (다음 poly area가 다르면 그 area 진입 비용). heuristic 배율 = `heuristicScale` × (lowest > 0이면 lowest, 아니면 1)(UE `getModifiedHeuristicScale`). lowest는 UE `lowestAreaCost` 이력 그대로다: 1에서 시작해 filter에 이동 비용을 넣을 때마다(기본 filter의 area 기본 비용, 덮어쓰기, 제외의 FLT_MAX) 최솟값을 남긴다 — 나중에 덮어쓰거나 제외한 area의 낮은 기본 비용도 남는다. 경로 비용·다각형 하나 경로 비용은 Rocks filter 표에서 읽는다(Detour 기본 `getAreaCost` 표와 같게 둔다). 주의: 이동 비용 0인 area(`defaultCost` 0 허용)가 있으면 lowest가 0이라 배율이 1로 돌아가 heuristic이 과대 추정되고 경로가 최적이 아닐 수 있다(UE와 같다). 진입 비용은 area 번호가 바뀔 때마다 붙는다(Mud → Gate → Mud면 Gate·Mud 진입 비용이 한 번씩 — UE와 같다).
- 질의 filter 인자: `NavPathQuery::filter`, `ProjectPoint`·`Raycast`·`RandomReachablePointInRadius`의 마지막 인자 `filter`(`const NavQueryFilter*` — null이면 기본 filter, 호출 동안 살아 있어야 한다. UE 질의도 filter를 받는다). `NavigationSystem` 질의도 같은 인자를 agent 뒤에 넘긴다. 잘못된 filter는 결과 상태가 있는 질의(경로·raycast)는 `Invalid`, `Result` 질의(투영·임의 점)는 `InvalidArgument`다. `NavQueryFilter`는 `areas` 배열 할당기를 받는 생성자만 있다(filter를 쥔 객체의 할당기 — 리플렉션 struct의 `Array` 규칙). 질의 filter 자리·Warning 표지는 navmesh에 하나뿐이다(질의는 한 스레드 계약) — NV6 비동기·동시 질의는 질의마다 filter 저장소를 따로 둔다.

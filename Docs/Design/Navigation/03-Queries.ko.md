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

`NavPathQuery`(UE `FPathFindingQueryData` — `NS/Public/NavigationSystemTypes.h:36–47`): `start`·`end`, `filter`(없으면 기본 filter — NV3), `costLimit`(기본 최대 — UE `TNumericLimits::Max`), `allowPartialPaths`(참), `requireNavigableEndLocation`(참), `queryExtent`(없으면 3.1절).

순서(UE `RecastNavMesh.cpp:3870–3884`, `PImplRecastNavMesh.cpp:1326–1354`·`1465–1504`):
0. 시작점과 끝점이 거의 같으면(UE `IsNearlyZero` — 성분 1e-4) 끝점 하나짜리 경로로 `Success`다.
1. 시작점을 범위 안 가장 가까운 poly에 투영한다(`findNearestPoly`). 없으면 `Error`이고 결과 표지 `startNotNavigable`을 세운다(UE `ErrorStartLocationNonNavigable`).
2. 끝점도 투영한다. 없을 때 `requireNavigableEndLocation`이면 `Fail`, 아니면 끝 poly 없이(`endRef` 0) 투영하지 않은 끝점을 heuristic 목표로 갈 수 있는 데까지 부분 경로를 찾는다(UE가 고친 Detour 동작 — ND4 수정에 넣는다).
3. `findPath`(heuristicScale, costLimit) → poly 통로. 끝에 닿지 못하면(Detour `DT_PARTIAL_RESULT`) 부분 경로다. `allowPartialPaths`가 거짓이면 `Fail`. node pool이 모자라면(`DT_OUT_OF_NODES`) 부분 경로이고 결과 표지 `outOfNodes`를 세운다(EIP 19절 — 한도 초과를 명시 결과로).
4. `findStraightPath`(string pulling — UE 기본 `bWantsStringPulling`) → 경로 점. 부분 경로의 끝점은 마지막 poly 위 끝점에 가장 가까운 점이고(`closestPointOnPoly`), 통로가 poly 하나뿐이면 그 poly 경계 위 가장 가까운 점이다(UE `closestPointOnPolyBoundary` — `PImplRecastNavMesh.cpp:1347–1354`).

`NavPath`: 점 배열 `NavPathPoint{location, polyRef, flags(Start·End·OffMeshLink)}`, `cost`(꺾이는 점 구간마다 거리 × 구간 시작 다각형의 area 비용 — filter `getCost`, NV1 기본 filter면 길이와 같다. area가 섞이면 UE 경로 비용과 다를 수 있어 NV3 area 비용 때 UE 정의로 맞춘다), `Length()`(점 사이 3차원 거리 합), `partial`, 지은 navmesh 판(`navMeshVersion`). 비유한 위치·음수 범위·음수(NaN) 비용 상한은 `Invalid`, 빈 navmesh·Detour 내부 실패는 `Error`(Warning)다. 경로 무효화 통지(UE `FNavigationPath` 관찰자)는 NV6이다.

### 3.3 점 투영

`ProjectPoint(point, extent = 기본) → Result<NavLocation>`(UE `ProjectPointToNavigation`): 범위 안 가장 가까운 poly 위 가장 가까운 점과 poly ref. 없으면 `NotFound`.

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

- `NavArea`(UE `UNavArea`): `defaultCost`(1), `fixedAreaEnteringCost`(0), 표시 색, 지원 agent. 기본 area: Null(Recast 0 — 걸을 수 없음), LowHeight(62), Default(63), Obstacle. area 번호 64개(`RECAST_MAX_AREAS`)를 navmesh가 나눠 준다.
- `NavQueryFilter`(UE `FRecastQueryFilter`): area별 비용·진입 비용 덮어쓰기, 제외 area, 포함·제외 poly flag. 기본 filter는 area 기본 비용이다.
- area 값·filter 기본값은 NV3 설계에서 UE 줄로 확인한다.

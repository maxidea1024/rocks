# 6. off-mesh link·경로 관찰·비동기 질의·임의 점(NV6)

[목차로](README.ko.md)

NV6은 off-mesh link(UE `ANavLinkProxy`·`UNavLinkComponent`·`FNavigationLink`), 경로 무효화 통지(UE `FNavigationPath::Invalidate`·`ENavPathEvent`), 비동기 경로 찾기(UE `FindPathAsync`), `RandomPointInNavigableRadius`(UE `GetRandomPointInNavigableRadius`)다. sliced 질의는 crowd의 경로 대기열과 같이 NV7로 옮긴다(ND32).

## 6.1 UE 동작

- **link 데이터**(`E/Classes/AI/Navigation/NavLinkDefinition.h`, 기본값 `E/Private/AI/Navigation/NavigationModifier.cpp`):
  - `FNavigationLinkBase`:
    - `LeftProjectHeight` 0, `MaxFallDownLength` 1000, `SnapRadius` 30, `SnapHeight` 50.
    - `Direction` `BothWays`(그 밖 `LeftToRight`·`RightToLeft`).
    - `bUseSnapHeight` false, `bSnapToCheapestArea` true.
    - `AreaClass` null(기본 area), `SupportedAgents` 전부.
  - 점 link `FNavigationLink`는 `Left`·`Right` 두 점이다. segment link `FNavigationSegmentLink`는 네 점이다.
  - 점은 link 주인(Actor)의 공간 값이다.
- **주인**: `ANavLinkProxy`(Actor — `PointLinks`·`SegmentLinks` 배열, smart link 컴포넌트)와 `UNavLinkComponent`(PrimitiveComponent — `Links` 배열)가 link를 navigation 관여 데이터로 낸다. link는 modifier다(`FCompositeNavModifier`에 들어간다). 그래서 `DynamicModifiersOnly`에서도 바뀌면 tile을 다시 짓는다.
- **처리**(`NS/Private/NavigationSystemTypes.cpp` `DefaultNavLinkProcessorImpl`):
  - `RightToLeft`면 `Left`·`Right`를 바꾼다.
  - `MaxFallDownLength > 0`이면 월드 `Right` 점에서 아래로 그 길이만큼 `ECC_WorldStatic` trace(복잡 형상, 주인 Actor 무시)를 쏜다. 맞힌 것이 `UStaticMeshComponent`면 `Right.Z`를 맞힌 점 높이로 내린다(`RawGeometryFall`).
  - `LeftProjectHeight > 0`이면 `Left`도 같다.
  - 처리는 관여 데이터를 모을 때(등록·갱신) 한 번이다. 땅이 나중에 바뀌어도 다시 하지 않는다.
- **생성**(`NS/Private/NavMesh/RecastNavMeshGenerator.cpp` `FOffMeshData::AddLink`):
  - agent가 `SupportedAgents`에 없으면 뺀다.
  - Detour off-mesh 연결의 표지는 `POINT`, `BothWays`면 `BIDIR`, `bSnapToCheapestArea`면 `CHEAPAREA`다.
  - `snapRadius`, `snapHeight`(`bUseSnapHeight`가 아니면 tile 기본 높이), `userID`(smart link id)를 넣는다.
  - area는 `AreaClass`의 번호다. 모르는 class면 Warning이고 area는 0이다.
  - UE는 Detour를 고쳐 끝점 반경·높이를 따로 받고, 가장 싼 area 다각형에 붙인다. upstream Detour는 반경 `rad` 하나와 tile `walkableClimb` 높이다.
- **tile 배치**(Detour `dtCreateNavMeshData`·`connectExtOffMeshLinks` — UE도 같다):
  - 연결은 시작점을 품는 tile에만 담긴다. 시작점 높이가 tile 높이 범위 밖이면 버린다.
  - 끝점은 같은 tile이거나 이웃 tile(8방향 하나)이어야 이어진다. 그보다 멀면 조용히 이어지지 않는다.
  - Detour는 tile을 붙일 때 off-mesh 다각형 정점을 붙은 다각형 위 가까운 점으로 고쳐 쓴다(`connectIntOffMeshLinks`·`connectExtOffMeshLinks`). 연결의 원래 끝점(`dtOffMeshConnection::pos`)은 고치지 않는다.
- **경로 무효화**:
  - `ARecastNavMesh::InvalidateAffectedPaths`: tile이 바뀌면 활성 경로마다 통로 다각형의 tile을 바뀐 tile과 견준다. 걸리면 `FNavigationPath::Invalidate`를 부르고 활성 목록에서 뺀다.
  - `Invalidate`는 `bUpToDate`를 끄고 `ENavPathEvent::Invalidated`를 알린다. `bDoAutoUpdateOnInvalidation`이면 `RequestRePath`를 넣는다.
  - 다시 찾기는 navigation data의 다음 `TickActor`다(`NS/Private/NavigationData.cpp`, 한 Tick 1000개 상한 — 넘으면 Error 로그 뒤 나머지는 다음 Tick). 성공·부분이면 `UpdatedDueToNavigationChanged`를 알리고 활성 목록에 다시 넣는다. 실패면 `RePathFailed`다.
  - 사건 값: `Cleared`, `NewPath`, `UpdatedDueToGoalMoved`, `UpdatedDueToNavigationChanged`, `Invalidated`, `RePathFailed`, `MetaPathUpdate`, `Custom`. 목표 Actor 관찰(`GoalMoved`)은 경로 따라가기 몫이다.
- **비동기 경로 찾기**(`NS/Private/NavigationSystem.cpp`):
  - `FindPathAsync`는 질의 id를 돌려주고 대기열에 넣는다.
  - navigation system Tick이 `TriggerAsyncQueries`로 대기열 전체를 worker 작업 하나에 넘긴다. 작업은 질의마다 `FindPath`를 부른다(`PerformAsyncQueries`).
  - 끝나면 게임 스레드 작업으로 결과 delegate를 부른다(`DispatchAsyncQueriesResults`).
  - `AbortAsyncFindPathRequest`는 아직 넘기지 않은 질의를 뺀다.
  - navmesh를 바꾸기 전에 진행 중인 작업을 기다린다(`PostponeAsyncQueries`).
- **`GetRandomPointInNavigableRadius`**(`NS/Private/NavMesh/RecastNavMesh.cpp`):
  - 각도 2π·u, 반경 r × (U > 1 ? 2 − U : U)(U = u₁ + u₂)로 원 안 임의 점을 고른다. 그 점을 범위 (기본 질의 범위 X, Y, 아주 큰 값)로 투영한다.
  - 실패하면 반경 상자(높이 무제한)의 다각형을 모두 모은다. 무작위로 하나씩 꺼내, 그 다각형 위 origin에 가장 가까운 점이 반경 안(거리² < r²)이면 고른다.
  - 이어짐은 보지 않는다(`GetRandomReachablePointInRadius`와 다른 점).

## 6.2 결정

| 번호 | 항목 | 결정 | 근거 |
|---|---|---|---|
| ND24 | link 데이터 | 점 link만 둔다. 리플렉션 struct `NavLink`의 필드와 기본값:<br>- `left`·`right`(주인 컴포넌트 공간, cm)<br>- `direction`(`NavLinkDirection::BothWays`·`LeftToRight`·`RightToLeft`)<br>- `leftProjectHeight` 0, `maxFallDownLength` 1000, `snapRadius` 30<br>- `area`(Name — 비면 기본 area)<br>- `supportedAgents`(`uint32` 마스크 — 기본 전부, invoker와 같은 bit 뜻)<br>snap 높이·가장 싼 area·segment link는 두지 않는다 | upstream Detour가 받는 것만 둔다(차이 34·35). 이름과 기본값은 UE |
| ND25 | 끝점 붙이기 | Detour 연결 반경 `rad`는 `snapRadius`, 높이는 tile `walkableClimb`(upstream)이다. 가까운 다각형에 붙는다 | upstream에 끝점별 높이·가장 싼 area 붙이기가 없다 |
| ND26 | tile 범위 | 끝점 tile이 시작점 tile과 같거나 이웃이 아니면, 그 agent의 빌드에서 link를 빼고 link마다 agent마다 Warning을 한 번 낸다("navigation link … spans more than one tile for agent …; it is not built"). agent마다 tile 크기가 달라 판정은 agent별이다 | UE는 조용히 이어지지 않는다. 조용한 실패를 알린다 |
| ND27 | 떨어짐 투영 | UE 규칙이다(6.1절): `RightToLeft` 교환 뒤 `right`는 `maxFallDownLength`, `left`는 `leftProjectHeight`만큼 아래로 `WorldStatic` 막음 trace를 쏜다(주인 Actor 무시). 맞힌 점 높이로 내린다. 맞힌 컴포넌트 종류는 보지 않는다.<br>투영은 link를 모을 때(Registered·DataChanged·Moved와 전체 빌드의 수집)다. 땅이 바뀌어도 다시 하지 않는다 | UE는 `UStaticMeshComponent`만 센다. Rocks 수집 원천에는 형상 컴포넌트가 있다(차이 36). 다시 하지 않는 것은 UE와 같은 한계다 |
| ND28 | 모드·레벨 데이터 | link는 modifier다(`NavElementKind::Link`):<br>- `Static`: 시작 빌드에만 든다.<br>- `DynamicModifiersOnly`·`Dynamic`: 등록·바뀜·이동이 dirty 영역을 낸다. 고정 형상(NV5d)에도 live로 든다.<br>저장 tile은 off-mesh 연결을 담을 수 있다. 검사를 넓히고, 내보내기는 off-mesh 다각형 정점을 연결 원래 끝점으로 되돌려 쓴다(정규형 — 붙은 이웃과 관계없이 결정적) | UE와 같다. 정규형은 5장 tile 형식의 결정성 규칙(5.3절)을 지킨다 |
| ND29 | 주인 | NV6a가 `NavLinkComponent`(PrimitiveComponent — `links` 배열)와 `NavLinkProxy`(Actor — 뿌리 `NavLinkComponent`)를 만든다. smart link(`NavLinkCustomComponent`)는 CR31이다 | World 통지가 Primitive 단위다. `NavModifierVolume`(NV3) 선례. CM16은 이 컴포넌트를 카탈로그 확인만 한다 |
| ND30 | 경로 관찰 | 경로를 관찰 목록에 올리면, navmesh가 바뀐 Tick 끝에 통로 다각형이 모두 살아 있는지 본다(Detour poly ref salt — tile을 바꾸면 그 tile ref가 죽는다. navmesh 빌드 번호가 다르면 모두 죽은 것):<br>- 죽은 것이 있으면 `Invalidated`를 알린다.<br>- 다시 찾기 질의가 있으면 같은 Tick에 다시 찾고 `Repathed`(성공·부분)나 `RepathFailed`를 알린다.<br>- `Repathed`면 새 통로로 관찰을 잇는다. 그 밖에는 관찰이 끝난다.<br>한 Tick 다시 찾기 상한은 `NavMaxRepathsPerTick`(1000 — UE)이다. 넘으면 Warning 뒤 나머지는 다음 Tick이다 | UE `InvalidateAffectedPaths`는 바뀐 tile 목록과 견준다. ref 생존은 같은 뜻이고 바뀐 tile 목록을 들고 다니지 않는다. 다시 찾기 시점은 차이 37 |
| ND31 | 비동기 경로 찾기 | `FindPathAsync`는 질의(filter 복사)를 대기열에 넣고 id를 돌려준다:<br>- navigation Tick이 commit 뒤 대기열 전체를 worker 작업 하나로 넘긴다(scheduler가 없으면 그 자리에서 돈다).<br>- 다음 navigation Tick 처음(commit 전)에 거둬 요청 차례로 게임 스레드에서 delegate를 부른다.<br>- navmesh를 바꾸는 모든 길(Tick commit·레벨 붙이기·떼기·`Rebuild`·전체 빌드 교체·EndPlay·Deinitialize) 앞에서 진행 중인 작업을 기다린다.<br>- `AbortFindPathAsync`는 넘기기 전이면 빼고, 진행 중이면 결과를 버린다(delegate를 부르지 않는다).<br>- EndPlay·Deinitialize는 남은 질의의 delegate를 부르지 않는다(Debug 로그로 수) | UE 구조(작업 하나·게임 스레드 전달·바꾸기 전 대기). 전달 시점이 Tick에 묶여 시험이 결정적이다 |
| ND32 | sliced 질의 | NV7로 옮긴다(crowd `dtPathQueue`와 같은 몫) | UE도 sliced 경로는 crowd 경로 대기열에서만 쓴다. 4.1절 단계 표를 바꾼다 |
| ND33 | `RandomPointInNavigableRadius` | UE 알고리즘이다(6.1절). 난수는 인자 `RandomStream`이다(`RandomReachablePointInRadius`와 같다). 투영 범위는 (agent 기본 질의 범위 x, y, 높이 무제한 `NavUnlimitedQueryHeight`)다. 다각형 모으기는 할당하는 수집기로 다 모은다(상한 없음 — UE `GetPolysInBox`) | UE와 같다 |

## 6.3 off-mesh link(NV6a)

### 6.3.1 NavMesh 수준(NV6a1)

- 입력: `NavGeometry::links`(`Array<NavOffMeshLink>`) — 월드 좌표 `start`·`end`, `radius`, `bidirectional`, `area`(area 번호), `agentMask`. 투영과 `RightToLeft` 교환이 끝난 값이다. `AddLink`가 비유한 점·음수 반경을 거부한다(InvalidArgument).
- tile 빌드:
  - tile 경계와 끝점 상자(반경)가 겹치는 link를 그 agent 마스크로 골라 `dtNavMeshCreateParams`의 `offMeshCon*`에 넣는다.
  - 표지는 `BIDIR`, area는 link area, 다각형 flags는 area 표의 flags(다각형과 같은 규칙)다. `userID`는 0이다(CR31 smart link가 쓴다).
  - 시작점을 품지 않는 tile은 Detour가 버린다.
  - ND26 범위 밖 link는 수집 쪽이 빼므로 빌드에는 오지 않는다. 빌드는 다시 보지 않는다.
  - 다각형이 없는 tile은 지금처럼 만들지 않는다(link만으로 tile을 만들지 않는다 — Detour 규칙).
- 질의: 경로 점의 `NavPathPointOffMeshLink`는 지금 표지다(3.2절). straight path 점 버퍼(통로 + 2)는 off-mesh 다각형도 통로 원소라 넘치지 않는다(`truncated`는 방어 표지 그대로).
- 레벨 데이터(5.3절 개정):
  - 검사: off-mesh 연결 수는 0 이상이다. 다음을 본다.
    - 연결마다 `poly == offMeshBase + i`, `side`가 0–7 또는 0xff, `rad`가 유한한 0 이상, 끝점 6 float가 유한한지.
    - off-mesh 다각형(`offMeshBase` 이후)의 종류가 `DT_POLYTYPE_OFFMESH_CONNECTION`, 정점이 둘이고 정점 색인이 범위 안인지.
    - `offMeshBase + offMeshConCount == polyCount`, `detailMeshCount == offMeshBase`인지.
    - BV leaf 색인이 `offMeshBase` 미만인지(지금 규칙).
  - 내보내기: off-mesh 다각형의 두 정점을 연결의 `pos`로 쓴다. 나머지 정규형 규칙(link 영역 0·`firstLink` 0)은 지금과 같다.
  - 재배치는 지금도 연결 끝점을 옮긴다(`MovePoints`). 다각형 정점은 정점 배열과 함께 옮겨진다.
  - 판과 지문은 바꾸지 않는다(off-mesh가 없는 tile의 byte는 같다).

### 6.3.2 World 수준(NV6a2)

- `NavLinkComponent`(Navigation 모듈, PrimitiveComponent):
  - `ROCKS_PROPERTY(Edit) Array<NavLink> links` — UE `UNavLinkComponent::Links`. 기본은 link 하나(`left` (0, −50, 0)·`right` (0, 50, 0)) — UE `FNavigationLink` 기본.
  - `canEverAffectNavigation` 참, 충돌 없음. 경계는 link 점 상자(+ `snapRadius`)다.
  - link를 바꾸는 API(`SetLinks`·`SetLink`)가 DataChanged를 알린다.
- `NavLinkProxy`(Actor): 뿌리 `NavLinkComponent` subobject다. UE `PointLinks`의 자리다. smart link는 CR31이다.
- 수집(`NavElementKind::Link`):
  - Registered·DataChanged·Moved가 컴포넌트 transform으로 월드 점을 만들고 ND27 투영을 한다. Moved는 다른 종류처럼 `localBounds`를 옮기지 않고 다시 모은다(투영이 바뀐다).
  - agent마다 ND26을 판정한다. 넘는 link는 그 agent 마스크에서 뺀다.
  - 색인 원소 경계는 두 끝점 상자 + (`snapRadius`, `snapRadius`, agent 가운데 가장 큰 `maxStepHeight`)다. dirty 영역은 옛 경계와 새 경계다(다른 modifier와 같다).
  - `ModifiersOnly`·`Dynamic`이 받는다(ND28). `Static`은 시작 빌드 뒤 받지 않는다(지금 규칙).
  - 고정 형상(NV5d)은 link를 담지 않는다. link는 modifier 색인에서 tile 빌드 때 모은다.
- 모르는 area 이름: 기본 area로 짓고 컴포넌트마다 Warning을 한 번 낸다(UE는 area 0과 Warning).

## 6.4 경로 관찰·무효화(NV6b)

- `NavPath`에 더하는 필드:
  - `corridor`(`Array<NavPolyRef>` — Detour 다각형 통로, 부분 경로 포함)
  - `agentIndex`(`uint32` — 찾은 지원 agent 번호)
  - `navMeshBuildSerial`(`uint64` — `NavMesh::BuildSerial`, 전체 빌드마다 바뀐다. `navMeshVersion`은 빌드마다 1부터라 navmesh를 가리지 못한다)
- 사건 `NavPathEvent`(World 모듈): `Invalidated`, `Repathed`, `RepathFailed`. UE 이름 대응은 차이 37.
- `NavigationSystem` 접점:
  - `NavPathWatchId WatchPath(const NavPath& path, Delegate<void(NavPathWatchId, NavPathEvent, const NavPathResult*)> onEvent, const NavPathQuery* repath = nullptr)`:
    - 통로·빌드 번호·agent를 복사한다. `repath`가 있으면 질의와 filter를 복사해 다시 찾기에 쓴다.
    - 결과 인자는 `Repathed`·`RepathFailed`일 때만 null이 아니다(호출 동안만 산다).
    - 실패(0 — Warning): 경로 agent의 navmesh가 없거나, 할당 실패다.
    - 이미 죽은 경로는 다음 Tick에 `Invalidated`다.
  - `bool UnwatchPath(NavPathWatchId id)` — 끝난 id는 false다.
  - `bool SetWatchedPathStart(NavPathWatchId id, const Vec3d& start)` — 다시 찾기 질의의 시작점을 바꾼다(경로를 따라가는 쪽이 지금 위치를 넣는다). 다시 찾기 질의가 없는 관찰이면 false다.
- 처리(navigation `OnTick` 끝 — commit 뒤, 비동기 넘기기 앞):
  - agent마다 navmesh 판·빌드 번호가 지난 확인과 같으면 그 agent 관찰은 건너뛴다.
  - 사건을 먼저 모두 모으고 그 뒤 delegate를 부른다. 부르는 동안 `UnwatchPath`·`WatchPath`·동기 질의를 불러도 된다. 끝낸 관찰의 남은 사건은 부르지 않는다. 새 관찰은 다음 Tick부터 본다.
- 레벨 붙이기·떼기는 Tick 밖에서 navmesh를 바꾼다. 관찰 확인은 다음 Tick이다.
- EndPlay·Deinitialize는 관찰을 사건 없이 지운다(Debug 로그로 수).

## 6.5 비동기 경로 찾기(NV6c)

- `NavigationSystem` 접점:
  - `NavPathRequestId FindPathAsync(const NavPathQuery& query, Delegate<void(NavPathRequestId, NavPathResult&)> onDone, const NavAgentProperties& agent = {})`
    - 질의와 filter를 복사한다. 인자 검사와 agent 고르기는 동기 `FindPath`와 같고, 실패도 결과로 전달한다(Invalid·Error).
    - 0은 할당 실패다(Warning).
  - `bool AbortFindPathAsync(NavPathRequestId id)` — 전달 전이면 참이다.
- 질의 문맥:
  - Detour 질의 상태(`dtNavMeshQuery`·통로·점 버퍼·질의 filter 자리·filter Warning 표지)를 navmesh 상태에서 떼어 `NavQueryContext`로 묶는다.
  - navmesh는 게임 스레드 문맥 하나와 비동기 문맥 하나를 가진다. 비동기 문맥은 첫 비동기 질의 때 만든다.
  - worker 작업이 도는 동안 게임 스레드 동기 질의는 게임 스레드 문맥으로 돈다. Detour navmesh 읽기는 동시에 해도 된다. navmesh를 바꾸는 길은 ND31대로 먼저 기다린다.
- 작업: navigation `OnTick` 끝(관찰 처리 뒤)에 대기열을 넘긴다. 결과는 요청마다 담아 두고 다음 `OnTick` 처음에 전달한다.
- 시험 hook: 비동기 작업 시작 gate(NV4 tile 작업 gate와 같은 꼴)로 진행 중 상태를 만든다.

## 6.6 `RandomPointInNavigableRadius`(NV6d)

- `NavMesh`와 `NavigationSystem`에 `Result<NavLocation> RandomPointInNavigableRadius(const Vec3d& origin, double radius, RandomStream& random, ...)` — 인자 꼴과 오류는 `RandomReachablePointInRadius`와 같다.
- 알고리즘은 ND33이다. 난수 순서는 각도, u₁, u₂다. 대체 경로의 다각형 고르기는 `random`의 정수 범위다.
- 결과 점은 반경 밖일 수 있다(첫 투영이 가장 가까운 다각형으로 옮긴다 — UE와 같다). 대체 경로의 점은 반경 안이다.
- 찾지 못하면 NotFound다.

## 6.7 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| NV6a1 | NavMesh 수준 link 입력·빌드, 레벨 데이터 검사·정규 내보내기 | NV5 |
| NV6a2 | `NavLink`·`NavLinkComponent`·`NavLinkProxy`, `NavElementKind::Link`, 투영·tile 범위 Warning·dirty | NV6a1 |
| NV6b | `NavPath` 통로·agent·빌드 번호, 관찰·무효화·다시 찾기 | NV6a2 |
| NV6c | `NavQueryContext`, `FindPathAsync`·`AbortFindPathAsync` | NV6b |
| NV6d | `RandomPointInNavigableRadius` | NV6c |

## 6.8 시험

- **NV6a1**:
  - 두 층 사이 link가 있으면 경로가 link를 지나고 그 점에 `OffMeshLink` 표지가 있다. 없으면 경로가 없다.
  - 한 방향 link는 거꾸로 경로가 없다.
  - agent 마스크에서 뺀 agent는 link가 없다.
  - 이웃 tile 끝점은 이어진다. tile 경계 양쪽 link.
  - area 비용이 경로 비용에 든다.
  - 레벨 데이터: link가 든 tile의 쓰기 → 열기 왕복이 같다. 이웃을 붙인 뒤 내보낸 byte가 붙이기 전과 같다(정규형). 재배치 뒤 경로가 link를 지난다. off-mesh 칸 변이(`poly`·`side`·`rad`·비유한 끝점·다각형 종류·정점 수)는 `CorruptData`다.
- **NV6a2**:
  - `NavLinkProxy`를 놓으면 Static 시작 빌드에 든다. ModifiersOnly·Dynamic에서 놓기·옮기기·지우기·`SetLinks`가 경로를 바꾼다.
  - 떨어짐 투영: 땅 위 `right`가 땅 높이로 내려간다. 투영 길이 0이면 그대로다. 주인 Actor 충돌은 무시한다.
  - `RightToLeft`는 거꾸로 방향만 이어진다.
  - tile 둘을 건너는 link는 Warning 한 번이고 그 agent에 없다. 큰 tile agent에는 있다.
  - 모르는 area Warning 한 번.
  - ModifiersOnly 레벨 데이터 tile(NV5d)에 link를 놓으면 그 tile을 고정 형상으로 다시 짓고 link가 든다.
- **NV6b**:
  - 경로 위 장애물로 tile이 바뀌면 `Invalidated`다. 경로 밖 tile이 바뀌면 사건이 없다.
  - 다시 찾기 질의가 있으면 같은 Tick에 `Repathed`, 새 경로는 장애물을 돌아간다. 막히면 `RepathFailed`이고 관찰이 끝난다.
  - `SetWatchedPathStart`가 다시 찾기 시작점을 바꾼다.
  - 레벨 떼기, `Rebuild`(빌드 번호)도 무효화한다.
  - delegate 안에서 `UnwatchPath`·`WatchPath`를 불러도 된다.
  - 상한을 넘으면 Warning 뒤 다음 Tick에 나머지다(상한은 시험 hook으로 줄인다).
- **NV6c**:
  - 요청한 Tick에는 전달이 없고 다음 Tick 처음에 요청 차례로 전달한다. 결과가 동기 `FindPath`와 같다. scheduler 유무 둘 다.
  - 넘기기 전 abort는 전달이 없다. 진행 중(gate로 잡음) abort도 전달이 없다.
  - 진행 중 작업이 있을 때 레벨 붙이기·떼기, `Rebuild`, EndPlay가 기다린다. gate를 열기 전에는 navmesh가 바뀌지 않는다.
  - 진행 중 게임 스레드 동기 질의가 결과를 낸다.
  - 잘못된 인자는 Invalid로 전달한다. filter는 복사본을 쓴다(요청 뒤 원본을 바꿔도 결과가 같다).
- **NV6d**:
  - 같은 난수 상태면 같은 점이다.
  - 섬(이어지지 않은 다각형)의 점도 나온다(Reachable과 다름).
  - 첫 투영이 실패하는 장면(원 안이 모두 구멍이고 가장자리만 navmesh)에서 대체 경로가 반경 안 점을 낸다.
  - 반경 안에 navmesh가 없으면 NotFound다. 잘못된 인자.

## 6.9 UE와 다른 점(5.10절에서 이어짐)

34. 끝점별 snap 높이와 가장 싼 area 붙이기가 없다(upstream Detour). link는 끝점 가까운 다각형에 반경 `snapRadius`, 높이 tile `walkableClimb`로 붙는다.
35. segment link가 없다(UE `WITH_NAVMESH_SEGMENT_LINKS`). 자동 jump link 생성(`bGenerateNavLinks`)도 없다(1.1절).
36. 떨어짐 투영은 막는 `WorldStatic` hit면 컴포넌트 종류를 보지 않는다. UE는 `UStaticMeshComponent` hit만 센다.
37. 다시 찾기는 무효화와 같은 Tick이다. UE는 다음 navigation data Tick이다. 사건 이름: `Repathed` = UE `UpdatedDueToNavigationChanged`, `RepathFailed` = `RePathFailed`. 목표 이동 관찰(`GoalMoved`)은 CR39·CR31이다.
38. tile 하나를 넘는 link는 Warning을 낸다(ND26). UE는 조용히 이어지지 않는다.
39. 비동기 결과 전달은 다음 navigation Tick 처음이다. UE는 작업이 끝난 뒤 게임 스레드 작업으로 전달한다(Tick 안 아무 때).

## 6.10 구현 반영

(구현하며 채운다.)

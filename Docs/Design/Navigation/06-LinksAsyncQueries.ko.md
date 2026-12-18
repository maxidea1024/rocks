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
  - 점 link `FNavigationLink`는 `Left`·`Right` 두 점이다(기본 (0, −50, 0)·(0, 50, 0)). segment link `FNavigationSegmentLink`는 네 점이다.
  - 점은 link 주인의 공간 값이다.
- **주인**: `ANavLinkProxy`(Actor — `PointLinks`·`SegmentLinks` 배열, smart link 컴포넌트)와 `UNavLinkComponent`(PrimitiveComponent — `Links` 배열, 기본 link 하나)가 link를 navigation 관여 데이터로 낸다. link는 modifier다(`FCompositeNavModifier`에 들어간다). 그래서 `DynamicModifiersOnly`에서도 바뀌면 tile을 다시 짓는다.
- **처리**(`NS/Private/NavigationSystemTypes.cpp` `DefaultNavLinkProcessorImpl`):
  - `RightToLeft`면 `Left`·`Right`를 바꾼다.
  - `MaxFallDownLength > 0`이면 월드 `Right` 점에서 아래로 그 길이만큼 `ECC_WorldStatic` trace(복잡 형상, 주인 Actor 무시)를 쏜다. 맞힌 것이 `UStaticMeshComponent`면 맞힌 깊이를 link 공간 `Right.Z`에서 뺀다(`RawGeometryFall`).
  - `LeftProjectHeight > 0`이면 `Left`도 같다.
  - 관여 데이터는 navigation Tick의 `ProcessPendingOctreeUpdates`에서 모은다(등록을 `PendingUpdates`에 모았다가 — 그 프레임 등록이 다 끝난 뒤). 땅이 나중에 바뀌어도 다시 하지 않는다.
- **생성**(`NS/Private/NavMesh/RecastNavMeshGenerator.cpp` `FOffMeshData::AddLink`):
  - agent가 `SupportedAgents`에 없으면 뺀다.
  - Detour off-mesh 연결 표지는 `POINT`, `BothWays`면 `BIDIR`, `bSnapToCheapestArea`면 `CHEAPAREA`, `RightToLeft`면 `REVERSED`다. UE가 고친 Detour는 `REVERSED` 연결의 통과 방향과 착지 정점을 바꾼다(`NM/Private/Detour/DetourNavMesh.cpp`). 처리기의 교환과 겹친다.
  - `snapRadius`, `snapHeight`(`bUseSnapHeight`가 아니면 tile 기본 높이), `userID`(smart link id)를 넣는다.
  - area는 `AreaClass`의 번호다. 모르는 class면 Warning이고 area·다각형 flags가 0이다(기본 filter를 지나지 못해 link를 쓸 수 없다).
  - UE는 Detour를 고쳐 끝점 반경·높이를 따로 받고, 가장 싼 area 다각형에 붙인다. upstream Detour는 반경 `rad` 하나와 tile `walkableClimb` 높이다.
- **tile 배치**(upstream Detour `dtCreateNavMeshData`·`baseOffMeshLinks`·`connectExtOffMeshLinks` — UE도 같은 구조):
  - 연결은 시작점을 품는(XZ) tile에만 담긴다. 시작점 높이가 그 tile의 detail 높이 범위 ± `walkableClimb` 밖이면 조용히 버린다.
  - 끝점만 든 tile도 그 연결을 빌드 입력으로 받아야 link 자리를 예약한다(`offMeshConLinkCount`).
  - 끝점은 같은 tile이거나 이웃 tile(8방향 하나)이어야 이어진다. 그보다 멀면 조용히 이어지지 않는다. 끝점 반경·높이 안에 다각형이 없어도 조용히 이어지지 않는다.
  - Detour는 tile을 붙일 때 off-mesh 다각형 정점을 붙은 다각형 위 가까운 점으로 고쳐 쓴다. 연결의 원래 끝점(`dtOffMeshConnection::pos`)은 고치지 않는다.
- **경로 무효화**:
  - `ARecastNavMesh::InvalidateAffectedPaths`: tile이 바뀌면 활성 경로마다 통로 다각형의 tile을 바뀐 tile과 견준다. 걸리면 `FNavigationPath::Invalidate`를 부르고 활성 목록에서 뺀다.
  - `Invalidate`는 `bUpToDate`를 끄고 `ENavPathEvent::Invalidated`를 알린다. `bDoAutoUpdateOnInvalidation`이면 `RequestRePath`를 넣는다.
  - 다시 찾기는 navigation data의 다음 `TickActor`다(`NS/Private/NavigationData.cpp`, 한 Tick 1000개 상한 — 넘으면 Error 로그 뒤 나머지는 다음 Tick). 성공·부분이면 `UpdatedDueToNavigationChanged`를 알리고 활성 목록에 다시 넣는다. 실패면 `RePathFailed`다.
  - 사건 값: `Cleared`, `NewPath`, `UpdatedDueToGoalMoved`, `UpdatedDueToNavigationChanged`, `Invalidated`, `RePathFailed`, `MetaPathUpdate`, `Custom`. 목표 Actor 관찰(`GoalMoved`)은 경로 따라가기 몫이다.
- **비동기 경로 찾기**(`NS/Private/NavigationSystem.cpp`):
  - `FindPathAsync`는 질의 id를 돌려주고 대기열에 넣는다.
  - navigation system Tick이 끝난 결과 목록을 받아 두고, 대기열 전체를 worker 작업 하나로 넘긴 뒤(`TriggerAsyncQueries`), 지난 프레임 결과의 delegate를 게임 스레드에서 부른다(`DispatchAsyncQueriesResults`). 작업은 질의마다 `FindPath`를 부른다(`PerformAsyncQueries`).
  - 매 프레임 Actor Tick 뒤(`OnWorldPostActorTick`)와 navmesh를 바꾸기 전에 `PostponeAsyncQueries`가 중단 표지를 켜고 작업을 기다린다. 작업은 지금 질의만 끝내고 남은 질의를 다음 프레임 대기열로 되돌린다.
  - `AbortAsyncFindPathRequest`는 아직 넘기지 않은 질의를 뺀다.
- **`GetRandomPointInNavigableRadius`**(`NS/Private/NavMesh/RecastNavMesh.cpp`):
  - 각도 2π·u, 반경 r × (U > 1 ? 2 − U : U)(U = u₁ + u₂)로 원 안 임의 점을 고른다. 그 점을 범위 (기본 질의 범위 X, Y, 아주 큰 값)로 투영한다.
  - 실패하면 반경 상자(높이 무제한)의 다각형을 모두 모은다. 무작위로 하나씩 꺼내, 그 다각형 위 origin에 가장 가까운 점이 반경 안(3차원 거리² < r²)이면 고른다.
  - 이어짐은 보지 않는다(`GetRandomReachablePointInRadius`와 다른 점).

## 6.2 결정

| 번호 | 항목 | 결정 | 근거 |
|---|---|---|---|
| ND24 | link 데이터 | 점 link만 둔다. 리플렉션 struct `NavLink`의 필드와 기본값:<br>- `left` (0, −50, 0)·`right` (0, 50, 0)(주인 컴포넌트 공간, cm)<br>- `direction`(`NavLinkDirection::BothWays`·`LeftToRight`·`RightToLeft` — 이름 뜻대로 통과한다. `RightToLeft`는 `right`에서 `left`로 간다)<br>- `leftProjectHeight` 0, `maxFallDownLength` 1000, `snapRadius` 30<br>- `area`(Name — 비면 기본 area)<br>- `supportedAgents`(`uint32` 마스크 — 기본 전부, invoker와 같은 bit 뜻)<br>snap 높이·가장 싼 area·segment link는 두지 않는다 | upstream Detour가 받는 것만 둔다(차이 34·35). 이름과 기본값은 UE. 방향은 UE 교환·`REVERSED` 겹침을 따르지 않고 이름 뜻으로 정한다(차이 39) |
| ND25 | 끝점 붙이기 | Detour 연결 반경 `rad`는 `snapRadius`, 높이는 tile `walkableClimb`(upstream)이다. 가까운 다각형에 붙는다 | upstream에 끝점별 높이·가장 싼 area 붙이기가 없다 |
| ND26 | 조용히 빠지는 link 알림 | link마다 agent마다 Warning을 한 번 낸다:<br>- 끝점 tile이 시작점 tile과 같거나 이웃이 아니다("navigation link … spans more than one tile for agent …; it is not built"). 그 agent 빌드에서 뺀다. agent마다 원점·tile 크기가 달라 빌더가 agent별로 판정한다(개정 54).<br>- 시작 tile 빌드가 넣은 시작 link 수보다 tile header `offMeshConCount`가 작다(시작점 높이가 tile 범위 밖 — "start point is not near the navmesh").<br>- commit 뒤 off-mesh 다각형의 link가 없다(시작점 반경·높이 안에 다각형 없음).<br>끝점 쪽 붙지 못함은 이웃 tile이 나중에 붙을 수 있어 알리지 않는다 | UE는 모두 조용하다. 조용한 실패를 알린다 |
| ND27 | 떨어짐 투영 | UE 규칙이다(6.1절): `RightToLeft` 교환 뒤 `right`는 `maxFallDownLength`, `left`는 `leftProjectHeight`만큼 월드 아래로 `WorldStatic` 막음 trace를 쏜다(주인 Actor 무시). 맞힌 점 높이로 월드 점을 내린다. 맞힌 컴포넌트 종류는 보지 않는다.<br>시점: Registered·DataChanged·Moved는 link를 투영 대기에 넣는다. navigation이 link를 쓰기 전(다음 `OnTick` 처음 — dirty 처리 앞, 그리고 시작 빌드·`Rebuild` 수집 앞)에 대기를 모두 투영한다. 그 프레임 등록이 다 끝난 뒤라 편입 순서와 관계없다.<br>투영한 월드 점은 subsystem link 표에 둔다(ND26 판정은 빌더가 agent마다 한다 — 개정 54). tile 빌드는 표를 읽고 다시 trace하지 않는다. 땅이 바뀌어도 다시 하지 않는다 | UE `ProcessPendingOctreeUpdates`와 같은 때다. UE는 `UStaticMeshComponent`만 센다. Rocks 수집 원천에는 형상 컴포넌트가 있다(차이 36). 다시 하지 않는 것은 UE와 같은 한계다 |
| ND28 | 모드·레벨 데이터 | link는 modifier다(`NavElementKind::Link`):<br>- `Static`: 시작 빌드에만 든다.<br>- `DynamicModifiersOnly`·`Dynamic`: 등록·바뀜·이동이 dirty 영역을 낸다. NV5d 고정 형상은 삼각형만 담고, 다시 짓는 tile은 link 표의 지금 link를 더한다.<br>저장 tile은 off-mesh 연결을 담을 수 있다. tile byte를 내보내는 모든 길(레벨 데이터 쓰기, `AppendTileBytes`)은 off-mesh 다각형 정점을 연결 원래 끝점으로 되돌려 쓴다(정규형 — 붙은 이웃과 관계없이 결정적) | UE와 같다. 정규형은 5장 tile 형식의 결정성 규칙(5.3절)과 증분 = 전체 byte 시험(NV4)을 지킨다 |
| ND29 | 주인 | NV6a가 `NavLinkComponent`(PrimitiveComponent — `links` 배열)와 `NavLinkProxy`(Actor — 뿌리 `NavLinkComponent`)를 만든다. smart link(`NavLinkCustomComponent`)는 CR31 AI6a다(6.11절) | World 통지가 Primitive 단위다. `NavModifierVolume`(NV3) 선례. CM16은 이 컴포넌트를 카탈로그 확인만 한다 |
| ND30 | 경로 관찰 | 경로를 관찰 목록에 올리면, `OnTick`마다(모든 경로의 끝) 통로 다각형이 모두 살아 있는지 본다. Detour poly ref salt가 판정한다: tile을 바꾸면 그 tile ref가 죽는다. navmesh 빌드 번호가 다르면 모두 죽은 것이다.<br>- 죽은 것이 있으면 `Invalidated`를 알린다.<br>- 다시 찾기 질의가 있으면 같은 Tick에 다시 찾고 `Repathed`(성공·부분)나 `RepathFailed`를 알린다.<br>- `Repathed`면 새 통로로 관찰을 잇는다. 그 밖에는 관찰이 끝난다.<br>판·빌드 번호가 지난 확인과 같은 agent는 건너뛴다. 새 관찰은 첫 확인에서 판과 관계없이 본다.<br>tile 자리 키우기(`ResizeTilePool`)는 옛 tile ref를 `addTile`의 `lastRef`로 넘겨 자리와 salt를 그대로 둔다. 그래야 자리 키우기 뒤에도 ref 판정이 맞다(자리는 늘기만 하므로 옛 자리가 있다).<br>한 Tick 다시 찾기 상한은 `NavMaxRepathsPerTick`(1000 — UE)이다. 넘으면 Warning 뒤 나머지는 다음 Tick이다 | UE `InvalidateAffectedPaths`는 바뀐 tile 목록과 견준다. ref 생존은 같은 뜻이고 바뀐 tile 목록을 들고 다니지 않는다. 다시 찾기 시점은 차이 37 |
| ND31 | 비동기 경로 찾기 | `FindPathAsync`는 질의(filter 복사)를 대기열에 넣고 id를 돌려준다:<br>- navigation `OnTick` 맨 처음(invoker tile 제거·commit보다 앞)에 진행 중 작업을 멈추고 기다린다: 중단 표지를 켜면 작업은 지금 질의만 끝내고 남은 질의를 대기열 앞으로 되돌린다(기다림 상한은 질의 하나, 작업의 첫 질의는 중단 표지와 관계없이 끝낸다 — 개정 59). 끝난 결과는 요청 차례로 게임 스레드에서 delegate를 부른다.<br>- `OnTick`의 모든 경로의 끝에서 대기열 전체를 worker 작업 하나로 넘긴다(scheduler가 없으면 그 자리에서 다 돈다).<br>- navmesh 상태를 바꾸는 모든 함수 앞에서도 같은 멈춤·기다림을 한다(6.5절 목록).<br>- `AbortFindPathAsync`는 전달 전이면 빼거나 결과를 버린다(delegate를 부르지 않는다).<br>- EndPlay·Deinitialize는 남은 질의의 delegate를 부르지 않는다(Debug 로그로 수) | UE 구조(작업 하나·중단 표지·남은 질의 되돌리기·다음 navigation Tick 전달) |
| ND32 | sliced 질의 | NV7로 옮긴다(crowd `dtPathQueue`와 같은 몫) | UE도 sliced 경로는 crowd 경로 대기열에서만 쓴다. 4.1절 단계 표를 바꾼다 |
| ND33 | `RandomPointInNavigableRadius` | UE 알고리즘이다(6.1절). 난수는 인자 `RandomStream`이다(`RandomReachablePointInRadius`와 같다). 투영 범위는 (agent 기본 질의 범위 x, y, 높이 무제한 `NavUnlimitedQueryHeight`)다. 다각형 모으기는 할당하는 수집기로 다 모은다(상한 없음 — UE `GetPolysInBox`는 256) | UE 구조(차이 40·41) |

## 6.3 off-mesh link(NV6a)

### 6.3.1 NavMesh 수준(NV6a1)

- 입력: `NavGeometry::links`(`Array<NavOffMeshLink>`) — 월드 좌표 `start`·`end`, `radius`, `bidirectional`, `area`(area 번호), `agentMask`, 호출자 표지 `owner`(Warning 대상 — subsystem link 표 번호). 투영과 `RightToLeft` 교환이 끝난 값이다. `AddLink`가 비유한 점·음수 반경을 거부한다(InvalidArgument).
- tile 빌드:
  - 시작점이나 끝점이 짓는 tile의 heightfield 범위(가장자리 포함) 안인 link를 그 agent 마스크로 골라 `dtNavMeshCreateParams`의 `offMeshCon*`에 넣는다(끝점 tile은 link 자리 예약 몫. Detour가 점 포함만 보므로 반경은 쓰지 않는다).
  - 표지는 `BIDIR`, area는 link area, 다각형 flags는 area 표의 flags(다각형과 같은 규칙)다. `userID`는 0이다(smart link는 link id — 6.11절).
  - 넣은 link 가운데 시작점이 이 tile인 수와 header `offMeshConCount`를 견준다. 모자라면 빠진 link를 tile 결과에 담아 subsystem이 ND26 Warning을 낸다.
  - ND26 tile 범위 판정(시작점·끝점의 내림 tile이 같거나 8방향 이웃인지)은 빌더가 agent 원점·tile 폭으로 한다(개정 54 — 수집 쪽은 빌드 전 navmesh 원점을 모른다). 넘는 link는 어느 tile에도 넣지 않고 보고한다. 판정은 내림 tile 차이만 본다. Detour는 끝점이 이웃 tile 가장자리에서 반경 안이면 tile 차 2도 붙이지만, Rocks는 빼고 알린다(결정적 — 개정 55).
  - 시작점 높이가 빌드 높이 범위(경계 Z) ± (agent `maxStepHeight` + 2 × `cellHeight`) 밖인 link도 어느 tile에도 넣지 않고 `StartOffNavmesh`로 보고한다(개정 55). Detour는 끝점 tile의 link 자리 예약에서 높이를 보지 않으므로, 높이로 거르는 tile 수집(6.3.2절)과 전체 빌드의 byte가 달라지기 때문이다. 그런 link는 Detour도 담지 못한다(tile header 높이 범위는 다각형 높이 ± `walkableClimb` 안).
  - 시작점 미연결은 빌더가 tile을 navmesh에 더한 뒤(전체 빌드의 더하기, `CommitTiles`) 본다. tile 빌드가 담긴 연결의 주인 목록(입력 차례)을 tile 결과에 남기고, off-mesh 다각형에 시작 쪽 link(Detour edge 0)가 없으면 보고한다. 시작 쪽 link는 그 tile 안에서만 생기므로 tile 하나만 본다. 주인 목록이 없는 tile(레벨 데이터)은 보지 않는다. 끝점 미연결은 알리지 않는다(이웃 tile이 나중에 붙을 수 있다).
  - 보고 `NavDroppedLink`에 사유 `NavDroppedLinkReason`(`StartOffNavmesh`·`SpansTiles`·`NoPolygonAtStart`)을 둔다.
  - area 표에 없는 area는 빌드 거부이므로 수집이 모르는 area를 기본 area로 바꿔 넣는다(6.3.2절).
  - 다각형이 없는 tile은 지금처럼 만들지 않는다(link만으로 tile을 만들지 않는다 — Detour 규칙).
- 질의: 경로 점의 `NavPathPointOffMeshLink`는 지금 표지다(3.2절). straight path 점 버퍼(통로 + 2)는 off-mesh 다각형도 통로 원소라 넘치지 않는다(`truncated`는 방어 표지 그대로). 미상주 판정(5.7절)은 지면 다각형 변만 본다. link 끝이 미상주 tile이어도 표지가 없다(한계).
- 정규형: off-mesh 다각형의 두 정점을 연결의 `pos`로 쓴다. 레벨 데이터 쓰기와 `AppendTileBytes`가 같은 규칙이다. 나머지 정규형 규칙(link 영역 0·`firstLink` 0)은 지금과 같다.
- 레벨 데이터(5.3절 개정):
  - 검사: off-mesh 연결 수는 0 이상이다. 다음을 본다.
    - 연결마다 `poly == offMeshBase + i`, `side`가 0–7 또는 0xff, `rad`가 유한한 0 이상, 끝점 6 float가 유한한지.
    - off-mesh 다각형(`offMeshBase` 이후)의 종류가 `DT_POLYTYPE_OFFMESH_CONNECTION`, 정점이 둘이고 정점 색인이 범위 안인지.
    - `offMeshBase + offMeshConCount == polyCount`, `detailMeshCount == offMeshBase`인지.
    - BV leaf 색인이 `offMeshBase` 미만인지(지금 규칙).
  - 재배치는 지금도 연결 끝점과 모든 정점을 옮긴다(`MovePoints`).
  - 판과 지문은 바꾸지 않는다(off-mesh가 없는 tile의 byte는 같다).
  - 다른 레벨이 저장한 끝 tile에는 link 자리 예약이 없을 수 있다. 바깥 변 몫의 남는 link 자리를 쓰고, 모자라면 BIDIR 돌아오는 link가 빠진다(Detour 한계 — 레벨을 함께 지으면 없다, 차이 32와 같은 뿌리).

### 6.3.2 World 수준(NV6a2)

- `NavLinkComponent`(Navigation 모듈, PrimitiveComponent):
  - `ROCKS_PROPERTY(Edit) Array<NavLink> links` — UE `UNavLinkComponent::Links`. 기본은 link 하나다(`NavLink` 기본 — UE와 같다).
  - `canEverAffectNavigation` 참, 충돌 없음. 경계는 link 점 상자(+ `snapRadius`)다.
  - link를 바꾸는 API(`SetLinks`·`SetLink`)가 DataChanged를 알린다.
- `NavLinkProxy`(Actor): 뿌리 `NavLinkComponent` subobject다. UE `PointLinks`의 자리다. smart link는 CR31 AI6a다(6.11절).
- 수집(`NavElementKind::Link` — 분류와 이동 표지에만 쓴다. link는 요소 색인에 넣지 않는다, 개정 54):
  - link 표(`navigation::NavLinkTable`)는 컴포넌트 handle 순 배열이다. 원소는 투영한 월드 link(`NavOffMeshLink` — `owner`는 표가 매기는 번호), 투영한 컴포넌트 link 값(원본), link 자리마다 Warning을 낸 agent bit와 값 Warning 표지, 컴포넌트 area Warning 표지, dirty 경계다. 경계는 두 끝점 상자 + (`snapRadius`, `snapRadius`, agent 가운데 가장 큰 `maxStepHeight` + 2 × `cellHeight`)의 합이다(개정 55 — 빌더 높이 제외 범위 밖 link도 dirty·tile 수집이 덮는다).
  - 투영: 컴포넌트 월드 transform으로 `left`·`right`를 월드 점으로 바꾸고, 방향에 따라 시작·끝을 정한 뒤 trace한다(ND27 — `WorldStatic` channel, complex, 주인 Actor 무시). 맞힌 점 높이로 내린다.
  - 시작 빌드·`Rebuild`·레벨 데이터 BeginPlay(색인 채우기)는 수집 전에 모든 link 컴포넌트를 투영해 표를 새로 만든다(`Static`은 통지를 받지 않는다).
  - 다시 투영(이동·전체 다시 짓기 포함)에서 같은 컴포넌트의 link 값이 투영 때 원본과 bit까지 같으면 owner 번호와 Warning 표지를 이어받는다(개정 55). 값이 다르면 새 번호이고 표지가 비워진다. owner 번호는 값이 바뀔 때만 쓰므로 `uint32`가 되돌지 않는다고 본다(되돌면 1부터 다시 쓴다).
  - `ModifiersOnly`·`Dynamic`(ND28): Registered·DataChanged·Moved가 컴포넌트를 투영 대기에 넣는다(편입 창이면 그 레벨도 — dirty 영역의 `dataLevel`, 5.5절). 다음 `OnTick` 처음(dirty 처리 앞)에 handle 순으로 투영하고 옛 경계와 새 경계를 dirty 영역으로 쌓는다(다른 modifier와 같다). Unregistered는 표에서 바로 빼고 옛 경계를 쌓는다.
  - tile 빌드 수집은 tile 입력 범위와 경계가 겹치는 표 원소의 link를 handle 순으로 `NavGeometry::links`에 더한다. 전체 빌드는 모든 원소다(같은 차례 — 증분 = 전체 byte).
- 모르는 area 이름: 기본 area로 짓고 컴포넌트마다 Warning을 한 번 낸다(차이 38).
- 잘못된 값(비유한 점·투영 길이, 음수·비유한 `snapRadius`)이나 월드 점이 비유한인 link는 뺀다. Warning은 link마다 한 번이다.
- 빌더 보고(6.3.1절)는 owner로 표 원소를 찾아 link마다 agent마다 Warning을 한 번 낸다. 표지는 link 값이 바뀔 때만 비워진다(위 이어받기).
- 떨어짐·시작 투영 길이가 0보다 큰데 World에 물리 장면이 없으면 점을 그대로 두고 subsystem마다 Warning을 한 번 낸다(개정 55). trace가 아무것도 맞히지 못하면 그대로다(UE와 같다).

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
    - 실패(0 — Warning): 경로 agent의 navmesh가 없거나, 통로가 비었거나(실패한 `FindPath` 결과 — 그 관찰은 빌드 번호가 바뀌기 전에는 무효화되지 않는다, 개정 57), 할당 실패다.
    - 이미 죽은 경로는 다음 Tick에 `Invalidated`다(새 관찰은 첫 확인에서 판과 관계없이 본다).
  - `bool UnwatchPath(NavPathWatchId id)` — 끝난 id는 false다(사건을 부르는 중이어도 — 그 Tick에 끝난 관찰 포함, 개정 57).
  - `bool SetWatchedPathStart(NavPathWatchId id, const Vec3d& start)` — 다시 찾기 질의의 시작점을 바꾼다(경로를 따라가는 쪽이 지금 위치를 넣는다). 다시 찾기 질의가 없는 관찰이면 false다.
  - `bool SetWatchedPathEnd(NavPathWatchId id, const Vec3d& end)` — 다시 찾기 질의의 끝점을 바꾼다(움직이는 목표 Actor를 따르는 쪽이 넣는다 — UE 다시 찾기의 끝점 갱신 `NavigationData.cpp:82–89`, 개정 77·[엔진 런타임](../EngineRuntime/39-AiController.ko.md) 39.5절). 규칙은 `SetWatchedPathStart`와 같다.
  - `Result<double> HeuristicScale(const NavAgentProperties& agent)` — 고른 agent의 `heuristicScale`(2.2절)이다. 경로 비용 상한을 heuristic으로 정하는 쪽이 쓴다(UE `ComputeCostLimitFromHeuristic`의 filter 배율 — Rocks 배율은 navmesh 설정이다). navmesh가 없으면 `NotReady`(Warning).
- 처리: `OnTick`의 모든 경로의 끝(이른 return 포함 — 전체 다시 짓기, 데이터 모드 대체, 색인 비활성, 고정 실패, 아직 짓지 않음)에서 관찰을 본 뒤 비동기 질의를 넘긴다.
  - 죽은 관찰은 그 Tick에 늘 `Invalidated`를 알린다(상한과 관계없다 — UE `Invalidate`와 같다, 개정 57). 다시 찾기 질의가 없으면 관찰이 끝난다.
  - 다시 찾기 질의가 있으면 다시 찾기 대기 줄 뒤에 넣는다(FIFO — UE `RepathRequests`). 대기 중에는 다시 무효화를 알리지 않는다.
  - 다시 찾기는 대기 줄 앞에서부터 Tick마다 상한 `NavMaxRepathsPerTick`개까지다. 그 Tick에 무효화한 관찰도 상한 안이면 같은 Tick에 다시 찾으므로 `Invalidated` 뒤 `Repathed`·`RepathFailed`가 같은 Tick이다(UE도 `Invalidated` 방송 뒤 다시 찾기 결과를 알린다, 개정 56). 상한을 넘어 남은 관찰은 다음 Tick 앞자리다(그 Tick에 Warning 한 번). 시험은 공개 시험 접점(`NavTileJobTestHooks::maxRepathsPerTick` — 0이면 상수)으로 상한을 줄인다.
  - 다시 찾기는 관찰의 agent navmesh에서 복사한 질의(filter 사본)로 한다. 부분 경로도 성공이라 `Repathed`다(UE `IsPartial`과 같다). `Repathed`는 새 통로·빌드 번호로 관찰을 잇는다. `RepathFailed`는 관찰을 끝낸다.
  - 할당 실패로 사건을 잃지 않는다(개정 57): 사건·대기 줄 자리를 확인 전에 미리 잡고, 못 잡으면 이번 Tick 확인을 건너뛴다(Warning — 다음 Tick에 다시). 다시 찾기 결과·통로 사본 할당이 실패하면 그 관찰은 대기 줄에 남아 다음 Tick에 다시 찾는다(Warning).
  - 사건을 먼저 모두 모으고(다시 찾기도 끝낸 뒤) delegate를 부른다. 부르는 동안 `UnwatchPath`·`WatchPath`·`SetWatchedPathStart`·`SetWatchedPathEnd`·동기 질의·`FindPathAsync`·`AbortFindPathAsync`를 불러도 된다. 끝낸 관찰의 남은 사건은 부르지 않는다. 새 관찰은 다음 Tick부터 본다. 그 Tick에 이미 다시 찾은 관찰의 `Invalidated` 안에서 부른 `SetWatchedPathStart`는 다음 다시 찾기부터다.
- 레벨 붙이기·떼기는 Tick 밖에서 navmesh를 바꾼다. 관찰 확인은 다음 Tick이다.
- 자리 키우기(`ResizeTilePool`)는 tile 있는 자리를 옛 tile ref(`lastRef`)로 같은 자리·salt에 붙이고, 빈 자리의 salt도 옛 값으로 옮긴다(개정 56 — 새 Detour navmesh의 빈 자리 salt는 1이라, 그 자리에 새 tile이 붙으면 그 전에 죽은 ref가 되살아날 수 있다). 자리는 키우기만 한다(지금 자리 수보다 작으면 InvalidArgument — 줄이면 옛 자리가 새 navmesh 밖이다, 개정 57).
- EndPlay·Deinitialize가 delegate 안에서 오면 관찰을 표지로만 끝내고 목록은 부르기가 끝난 뒤 지운다.
- 통로 생존은 `NavMesh::IsValidPolyRef`(Detour `isValidPolyRef`)로 본다.
- EndPlay·Deinitialize는 관찰을 사건 없이 지운다(Debug 로그로 수).

## 6.5 비동기 경로 찾기(NV6c)

- `NavigationSystem` 접점:
  - `NavPathRequestId FindPathAsync(const NavPathQuery& query, Delegate<void(NavPathRequestId, NavPathResult&)> onDone, const NavAgentProperties& agent = {})`
    - 질의와 filter를 복사한다. 인자 검사와 agent 고르기는 동기 `FindPath`와 같고, 실패도 결과로 전달한다(Invalid·Error).
    - 0은 할당 실패다(Warning).
  - `bool AbortFindPathAsync(NavPathRequestId id)` — 전달 전이면 참이다.
- 질의 문맥:
  - Detour 질의 상태(`dtNavMeshQuery`·통로·점 버퍼·질의 filter 자리)를 navmesh 상태에서 떼어 `NavQueryContext`로 묶는다. filter Warning 표지는 navmesh에 하나로 두고 원자 값이다(두 문맥이 같은 Warning을 두 번 내지 않는다).
  - navmesh는 게임 스레드 문맥 하나와 비동기 문맥 하나를 가진다. 비동기 문맥은 첫 비동기 질의 때 만든다.
  - Detour navmesh를 바꿔 끼우는 모든 길(`ResizeTilePool` 등)은 그 navmesh의 모든 문맥을 새 navmesh로 다시 init한다(`dtNavMeshQuery`는 navmesh 포인터를 쥔다).
  - worker 작업이 도는 동안 게임 스레드 동기 질의는 게임 스레드 문맥으로 돈다. Detour navmesh 읽기는 동시에 해도 된다.
- 멈추고 기다리는 자리(ND31 — 변경 함수 단위):
  - `NavMeshBuilder::CommitTiles`·`RemoveTile`·`TakeTile`·`ResizeTilePool`·`SetLevelBounds`·`UpdateBounds`
  - 미상주 집합(`unloadedTiles`) 쓰기
  - `NavMesh` 객체 교체(전체 빌드 결과, 첫 붙이기의 `CreateForLevelData`, `Rebuild`, 레벨 agent 초기화)
  - EndPlay·Deinitialize
  - 구현은 subsystem이 이 함수들을 부르는 자리를 한 helper(`StopAsyncQueries`) 뒤로 모으고, `OnTick`은 맨 처음에 부른다. area 표와 기본 filter는 `Initialize`에서만 바뀐다.
- 전달 시점: scheduler가 없거나 넘기지 못하면 요청 다음 `OnTick` 처음이다. scheduler가 있으면 그 `OnTick`이나 그 뒤다(작업이 끝내지 못한 질의는 되돌아간다 — UE와 같다). 작업마다 첫 질의는 끝내므로 멈춤이 매 Tick 와도 요청이 굶지 않는다(개정 59).
- 시험 hook: 비동기 작업의 질의마다 gate(NV4 tile 작업 gate와 같은 꼴)로 진행 중 상태와 끝낸 수를 정한다.
- 세부(개정 58):
  - 형식(World 모듈): `NavPathRequestId`(`uint64`, 0은 무효), `NavPathRequestDelegate` = `Delegate<void(NavPathRequestId, NavPathResult&)>`(결과는 호출 동안 받는 쪽이 옮겨 가져도 된다).
  - agent는 요청 때 고른다(동기와 같은 `SelectAgent` — Warning도 같다). 실행 때 그 agent navmesh가 없으면(EndPlay 뒤 등) 빈 navmesh 질의와 같은 Error다.
  - 작업 몸체는 질의마다 시험 hook → 중단 표지 확인(첫 질의는 건너뜀) → 질의 차례다. 중단 표지를 켠 뒤 기다리기 앞에 게임 스레드 시험 hook을 부른다(`NavTileJobTestHooks::beforeQuery`·`onQueryStop` — gate가 중단을 보고 연다). 시작 전 작업도 회수하지 않고 기다린다(개정 59 — 회수하면 멈춤이 잦을 때 진전이 없다. UE `PostponeAsyncQueries`도 작업이 끝나기를 기다리고 첫 질의 뒤에 중단을 본다).
  - 비동기 문맥은 넘기기 직전 게임 스레드가 만든다. 문맥을 못 만들거나 작업을 넘기지 못하면(할당 실패·scheduler 거절) 그 묶음을 그 자리에서 게임 스레드 문맥으로 돈다(Warning — world마다 한 번, 그 뒤는 Debug로 수. 결과와 전달 시점은 scheduler 없을 때와 같다). 시험 접점 `failSubmit`은 이 넘기기에도 쓴다(어떤 오류든 이 대체 경로).
  - 전달 중 `AbortFindPathAsync`는 표지만 남긴다. 전달은 결과 차례가 아니라 요청 차례다. 전달 중 `FindPathAsync`는 그 Tick 끝에 넘긴다.
  - `PendingPathRequestCount()`(공개 — 전달 전 요청 수)로 시험이 본다.

## 6.6 `RandomPointInNavigableRadius`(NV6d)

- `NavMesh`와 `NavigationSystem`에 `Result<NavLocation> RandomPointInNavigableRadius(const Vec3d& origin, double radius, RandomStream& random, ...)` — 인자 꼴과 오류는 `RandomReachablePointInRadius`와 같다.
- 알고리즘은 ND33이다. 난수 순서는 각도, u₁, u₂다. 대체 경로의 다각형 고르기는 `random`의 정수 범위다. 대체 경로의 거리는 3차원이다(UE `DistSquared`).
- 결과 점은 반경 밖일 수 있다(첫 투영이 가장 가까운 다각형으로 옮긴다 — UE와 같다). 대체 경로의 점은 반경 안이다.
- 찾지 못하면 NotFound다.
- 세부(개정 60):
  - 난수: `random.NextFloat01()` 셋을 각도(2π·u₀), u₁, u₂ 차례로 뽑는다(UE `FRand` 셋과 같은 차례). 계산은 double이고 후보 점의 높이는 `origin.z`다.
  - 첫 투영은 `ProjectPoint`와 같은 Detour `findNearestPoly`(3차원으로 가장 가까운 다각형)다. 범위는 (agent `defaultQueryExtent` x, y, 높이 무제한)이고 높이 보정은 더하지 않는다(무제한이라 뜻이 없다). 투영 점이 후보에서 수평 범위 밖이면 버린다(`ProjectPoint`와 같은 마지막 확인 — UE는 `ProjectPoint`를 부른다). 투영 점이 원 밖이어도 그대로 돌려준다.
  - 대체 경로: 중심 (origin.x, origin.y, 0)·반 크기 (r, r, 높이 무제한)의 상자와 겹치는 다각형을 Detour `queryPolygons` 수집기(`dtPolyQuery` — 할당하는 배열, 상한 없음)로 모은다. off-mesh 연결 다각형은 Detour가 넣지 않는다(UE의 "ground type만"과 같다). 남은 다각형이 있는 동안 `random.NextUInt32Below(수)`로 하나 골라 `closestPointOnPoly(origin)`이 3차원 거리² < r²(엄격)이면 그 점이다. 아니면 마지막 다각형과 바꿔 지운다(UE `RemoveAtSwap`과 같은 구조 — 난수 함수는 다르다: UE `RandHelper`는 `FRand() × N`을 자르고 Rocks는 32bit 거절 표본이라 같은 seed라도 고르는 차례는 UE와 다르다).
  - 오류: 비유한 origin·비유한·음수 반경은 InvalidArgument, 빈 navmesh는 NotReady(Warning), 잘못된 filter는 InvalidArgument(Warning은 navmesh마다 한 번), 수집 배열 할당 실패는 OutOfMemory(Warning), 후보 다각형이 2^32개 이상이면 CapacityExceeded(Warning — 고르기 난수가 32bit 범위), 그 밖에 못 찾으면 NotFound다. 첫 투영에서 Detour가 실패 상태를 내면 대체 경로 없이 NotFound다(UE는 대체 경로로 가지만 Detour 실패는 비유한 인자뿐이라 대체 상자도 무효 — 결과가 같다, 개정 61). 반경 0은 대체 경로가 고르지 못하므로 첫 투영이 실패하면 NotFound다(UE와 같다).
  - 반경 상한이 없다: 반경이 아주 크면 Detour `queryPolygons`가 tile 격자 (2r/tile)²칸을 돌고, tile 좌표가 int 범위를 넘으면 조용히 못 찾는다(UE Detour와 같다 — 주의만, 개정 61).
  - 난수를 뽑는 횟수는 navmesh에 따라 다르다(오류 0번, 첫 투영 3번, 대체 경로는 고른 수만큼 더 — 공개 주석에 적는다).
  - `NavigationSystem::RandomPointInNavigableRadius(origin, radius, random, agent = {}, filter = nullptr)` — agent 고르기와 navmesh 없음(NotReady)은 `RandomReachablePointInRadius`와 같다. 게임 스레드 질의 문맥을 쓴다.

## 6.7 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| NV6a1 | NavMesh 수준 link 입력·빌드·저장 안 된 link 보고, 정규형(레벨 데이터·`AppendTileBytes`), 레벨 데이터 검사 | NV5 |
| NV6a2 | `NavLink`·`NavLinkComponent`·`NavLinkProxy`, `NavElementKind::Link`, link 표·투영 대기, ND26 Warning·dirty | NV6a1 |
| NV6b | `NavPath` 통로·agent·빌드 번호, `ResizeTilePool` salt 보존, 관찰·무효화·다시 찾기 | NV6a2 |
| NV6c | `NavQueryContext`(문맥 다시 init), `FindPathAsync`·`AbortFindPathAsync`, 멈춤·기다림 | NV6b |
| NV6d | `RandomPointInNavigableRadius` | NV6c |

## 6.8 시험

- **NV6a1**:
  - 두 층 사이 link가 있으면 경로가 link를 지나고 그 점에 `OffMeshLink` 표지가 있다. 없으면 경로가 없다.
  - 한 방향 link는 거꾸로 경로가 없다.
  - agent 마스크에서 뺀 agent는 link가 없다.
  - 이웃 tile 끝점은 이어진다. tile 경계 양쪽 link. 끝 tile만 다시 짓거나 시작 tile만 다시 지은 뒤에도 이어진다.
  - area 비용이 경로 비용에 든다.
  - 시작점이 바닥보다 climb 넘게 높은 link는 저장되지 않고 결과에 보고된다.
  - tile을 건너는 link가 있을 때 증분 다시 짓기 byte가 전체 빌드 byte와 같다(정규형).
  - 레벨 데이터: link가 든 tile의 쓰기 → 열기 왕복이 같다. 이웃을 붙인 뒤 내보낸 byte가 붙이기 전과 같다. 재배치 뒤 경로가 link를 지난다. off-mesh 칸 변이(`poly`·`side`·`rad`·비유한 끝점·다각형 종류·정점 수)는 `CorruptData`다.
- **NV6a2**:
  - `NavLinkProxy`를 놓으면 Static 시작 빌드에 든다. ModifiersOnly·Dynamic에서 놓기·옮기기·지우기·`SetLinks`가 경로를 바꾼다.
  - 떨어짐 투영: 땅 위 `right`가 땅 높이로 내려간다. 투영 길이 0이면 그대로다. 주인 Actor 충돌은 무시한다. link Actor를 땅보다 먼저 편입해도 결과가 같다.
  - `RightToLeft`는 `right` → `left`만 이어진다.
  - tile 둘을 건너는 link는 Warning 한 번이고 그 agent에 없다. 큰 tile agent에는 있다.
  - 시작점이 navmesh에서 먼 link Warning 한 번, 모르는 area Warning 한 번(link는 기본 area로 쓴다).
  - 관계없는 형상 바뀜으로 모든 tile을 다시 지어도, 문제 있는 link를 여러 Tick 옮겨도 다시 알리지 않는다. `SetLinks`로 값을 바꾸면 다시 알린다.
  - 큰 tile agent는 작은 tile agent에서 tile을 넘는 link로 건넌다.
  - `RightToLeft`의 끝점(`left`)이 `maxFallDownLength`로 내려간다.
  - Dynamic: 같은 프레임에 link proxy를 바닥보다 먼저 놓아도 결과가 같다.
  - 관여를 끄면(`SetCanEverAffectNavigation(false)`) 표에서 빠지고 켜면 돌아온다. 대기가 있는 채 `Rebuild`·EndPlay는 대기를 비운다.
  - 시작점·끝점이 빌드 높이 범위 훨씬 위인 link: 끝 tile을 다시 지어도 `Rebuild` byte와 같다.
  - 증분 tile byte가 `Rebuild` 뒤 tile byte와 같다.
  - ModifiersOnly 레벨 데이터 tile(NV5d)에 link를 놓으면 그 tile을 고정 형상으로 다시 짓고 link가 든다.
  - NavMesh 수준: 보고 까닭이 셋으로 나뉜다(높은 시작점 `StartOffNavmesh`, tile 넘김 `SpansTiles`, 바닥 옆 빈 곳 `NoPolygonAtStart`). tile 다시 짓기는 `CommitTiles` 뒤에야 `NoPolygonAtStart`를 더한다. tile 넘김 link와 높이 범위 밖 link는 어느 tile에도 자리를 잡지 않는다(그 link가 없는 빌드와 tile byte가 같다).
- **NV6b**:
  - 경로 위 장애물로 tile이 바뀌면 `Invalidated`다. 경로 밖 tile이 바뀌면 사건이 없다.
  - 다시 찾기 질의가 있으면 같은 Tick에 `Repathed`, 새 경로는 장애물을 돌아간다. 막히면 `RepathFailed`이고 관찰이 끝난다.
  - `SetWatchedPathStart`가 다시 찾기 시작점을 바꾼다.
  - 레벨 떼기, `Rebuild`(빌드 번호)도 무효화한다.
  - 자리 키우기(NavMesh 수준): 키운 뒤에도 남은 tile의 ref는 살고, 뗀 tile의 ref는 죽은 채다. 그 자리에 같은 tile을 다시 붙여도 옛 ref는 죽은 채다(같은 자리, salt만 다르다).
  - navmesh가 바뀌지 않는 동안 올린 죽은 경로도 다음 Tick에 `Invalidated`다.
  - 전체 다시 짓기로 이른 return하는 Tick에도 관찰을 본다.
  - delegate 안에서 `UnwatchPath`·`WatchPath`를 불러도 된다.
  - 상한을 넘으면 모두 그 Tick에 `Invalidated`이고 다시 찾기만 Warning 뒤 다음 Tick이다. 밀린 관찰이 다음 Tick에 새로 죽은 관찰보다 먼저다(FIFO). 대기 줄이 비면 Warning이 없다(상한은 시험 hook으로 줄인다).
  - 부분 경로를 받는 다시 찾기는 막혀도 부분 경로로 `Repathed`다.
  - 레벨 붙이기(World 수준): 경로 밖 레벨 붙이기가 자리를 키워도 사건이 없고, 경로 위 tile을 쌓아 덮으면 다음 Tick에 `Invalidated`다.
  - agent 둘: 한 agent navmesh만 바뀌면 그 agent 관찰만 `Invalidated`다.
  - 통로가 빈 경로와 자리 줄이기는 거부한다.
- **NV6c**(전달 Tick을 단언하는 시험은 scheduler 없이, 또는 gate로 끝낸 수를 정한다):
  - 요청한 Tick에는 전달이 없고 다음 Tick 처음에 요청 차례로 전달한다. 결과가 동기 `FindPath`와 같다.
  - scheduler 있음: gate로 첫 질의 뒤 멈추면 다음 Tick에 하나만 전달되고 나머지는 되돌아가 그다음 Tick에 전달된다.
  - 넘기기 전 abort, 진행 중(gate로 잡음) abort 모두 전달이 없다. delegate 안의 `FindPathAsync`·`AbortFindPathAsync`.
  - 진행 중 작업이 있을 때 레벨 붙이기·떼기, `Rebuild`, EndPlay가 멈추고 기다린다(gate를 열기 전에는 navmesh가 바뀌지 않는다).
  - 비동기 문맥이 있는 상태에서 자리 키우기 뒤 비동기 질의가 맞는 결과를 낸다.
  - 진행 중 게임 스레드 동기 질의가 결과를 낸다.
  - 이른 return Tick에도 넘기고 전달한다.
  - 넘기기 실패(시험 접점)는 게임 스레드에서 돌아 다음 Tick에 전달하고 Warning은 한 번이다. 실패가 풀리면 다시 worker로 넘긴다.
  - agent 둘: 요청마다 고른 agent navmesh로 돌아 그 agent 동기 결과와 같다. 경계가 없어 navmesh가 비면 Error로 전달한다.
  - 작업이 도는 동안 게임 스레드 동기 질의가 겹쳐도 두 쪽 결과가 같다(끝에 선 질의로 앞 질의가 끝났음을 안다).
  - 잘못된 인자는 Invalid로 전달한다. filter는 복사본을 쓴다(요청 뒤 원본을 바꿔도 결과가 같다).
- **NV6d**:
  - 같은 난수 상태면 같은 점이다.
  - origin이 섬 사이 틈 위여도 섬 위 점이 나온다. 한 섬 위 origin에서 이어지지 않은 다른 섬 점도 고른다(Reachable은 이어진 섬만).
  - 첫 투영이 실패하는 장면(원 안이 모두 구멍이고 가장자리만 navmesh)에서 대체 경로가 반경 안 점을 낸다.
  - 반경 안에 navmesh가 없으면 NotFound다. 잘못된 인자.
  - 대체 경로 시험은 같은 씨앗 난수로 첫 후보 점을 시험에서 다시 계산해, 그 점이 기본 수평 범위로 투영되지 않음을 먼저 단언한다(시간·운 없이 대체 경로를 탄다). 고른 점은 반경 안이고 navmesh 위이며 후보에서 기본 수평 범위보다 멀다(대체 경로 점은 다각형 변 위라 작은 범위 투영이 이웃 다각형 ref를 낼 수 있어 ref 같음은 첫 투영 점만 본다).
  - 겹친 층: 후보 높이에 가까운 층 점이다(차이 40).
  - filter: 모든 flag를 빼는 filter면 NotFound다(첫 투영과 대체 경로 모두 filter를 쓴다). `NavigationSystem` 경유 결과가 그 agent navmesh 결과와 같다.

## 6.9 UE와 다른 점(5.10절에서 이어짐)

34. 끝점별 snap 높이와 가장 싼 area 붙이기가 없다(upstream Detour). link는 끝점 가까운 다각형에 반경 `snapRadius`, 높이 tile `walkableClimb`로 붙는다.
35. segment link가 없다(UE `WITH_NAVMESH_SEGMENT_LINKS`). 자동 jump link 생성(`bGenerateNavLinks`)도 없다(1.1절).
36. 떨어짐 투영은 막는 `WorldStatic` hit면 컴포넌트 종류를 보지 않고, 맞힌 높이로 월드 점을 내린다. UE는 `UStaticMeshComponent` hit만 세고, 깊이를 link 공간 Z에서 뺀다(회전·배율 있는 주인에서 결과가 다르다).
37. 다시 찾기는 상한 안이면 무효화와 같은 Tick이다. UE는 다음 navigation data Tick이다. 다시 찾기를 미루는 agent 접점(UE `INavAgentInterface::ShouldPostponePathUpdates`)은 아직 없다(따라가는 쪽 — CR39·CR31). 사건 이름: `Repathed` = UE `UpdatedDueToNavigationChanged`, `RepathFailed` = `RePathFailed`. 목표 이동 관찰(`GoalMoved`)은 CR39·CR31이다.
38. 조용히 빠지는 link를 알린다(ND26). 모르는 area는 기본 area로 짓는다. UE는 모두 조용하고, 모르는 area link는 area·flags 0이라 쓸 수 없다.
39. `RightToLeft`는 이름 뜻대로 `right` → `left`다. UE 5.8은 처리기 교환 뒤 `REVERSED` 표지도 넣고, UE Detour가 그 표지로 통과 방향을 다시 바꾼다(겹친 결과를 따르지 않는다).
40. `ProjectPoint`와 `RandomPointInNavigableRadius`의 첫 투영은 3차원으로 가장 가까운 다각형(`findNearestPoly`)이다. UE `ProjectPointToNavMesh`는 `findNearestPoly2D`(수평 거리)다 — 높이 무제한 범위에서 층이 여럿이면 UE는 수평으로 가까운 다각형, Rocks는 후보 높이(`origin.z`)에 가까운 층을 고른다.
41. `RandomPointInNavigableRadius` 대체 경로의 다각형 모으기에 상한이 없다. UE `GetPolysInBox`는 256개까지만 모은다(반경이 크면 일부 다각형만 후보다).

## 6.10 구현 반영

- NV6a1(개정 52):
  - 공개 형식:
    - `NavOffMeshLink`(`Navigation/NavOffMeshLink.h` — `owner`는 보고 표지, `NavAllAgentsMask`)
    - `NavGeometry::links`·`AddLink`
    - `NavDroppedLink`(`owner`·시작 tile)
  - agent 번호: `NavMeshBuilder::Build`·`CreateForLevelData`의 마지막 인자 `agentIndex`(기본 0)를 navmesh가 쥔다(`NavMesh::AgentIndex`). tile 다시 짓기와 문맥 사본도 같은 번호로 link 마스크를 거른다. subsystem은 설정 agent 번호를 넘긴다.
  - 보고: 전체 빌드는 `NavMesh::DroppedLinks`, tile 다시 짓기는 `NavTileData::DroppedLinks`다. link는 시작점 tile(내림)로 나눈다. 다각형 있는 tile은 tile header 범위로 Detour와 같이 분류한 link를 담긴 연결(입력 차례, 시작점 값)과 견준다. 빈 tile은 그 tile에서 시작하는 link 모두다. 전체 빌드는 경계 tile 밖 시작점도 넣는다. tile 다시 짓기는 경계 밖 좌표를 보고하지 않는다(짓지 않는 좌표).
  - 빌드는 area 표에 없는 link area를 거부한다(InvalidArgument — modifier와 같다).
  - 정규형은 `navigation::CanonicalTileVerts`(`Private/NavTileCanonical.h`) 하나를 `AppendTileBytes`와 레벨 데이터 쓰기가 같이 쓴다.
  - 레벨 데이터 검사: 지면 다각형 1개 이상(`offMeshBase ≥ 1`), off-mesh 다각형·연결 칸(6.3.1절). 판은 그대로다.
- NV6a1 리뷰 반영(개정 53):
  - 저장 안 된 link 판정은 모든 tile의 담긴 연결을 link 번호에 표시한 뒤 표시되지 않은 것을 보고한다(내림 tile과 header 범위의 float 경계 차이가 없다). tile 다시 짓기는 그 tile에서 시작하는 것만이다(다각형 있는 tile은 header 범위, 빈 tile은 내림 tile).
  - 레벨 데이터 검사: off-mesh 다각형 정점은 `dtCreateNavMeshData` 배치 그대로(지면 정점 뒤 연결마다 둘 — 붙이기가 고쳐 쓰는 정점이 지면 정점이면 안 된다)이고 이웃이 없다(질의가 안쪽 이웃 색인을 범위 검사 없이 읽는다). 지면 정점은 3개 이상이다.
  - link agent 마스크는 32 bit이고 지원 agent 상한(`NavMaxSupportedAgents`)이 그 안이다(static_assert).
- NV6a2(개정 54):
  - 공개 형식: `NavLink`·`NavLinkDirection`(`Navigation/NavLink.h`), `NavLinkComponent`(PrimitiveComponent — 클래스 기본 profile `NoCollision`, 생성자가 기본 link 하나·navigation 관여·겹침 없음), `NavLinkProxy`(선언 root `linkComponent`), `NavDroppedLinkReason`·`NavDroppedLink::reason`.
  - 빌더: link마다 `linkSpans`(시작·끝 내림 tile이 같지도 이웃도 아님)를 수집 때 정하고 tile 고르기에서 뺀다. tile마다 담긴 연결의 owner 목록(`NavTileData`·빌드 tile 목록, 연결 차례)을 두고 `addTile`·`CommitTiles` 뒤 시작 쪽 link(edge 0)가 없는 연결을 `NoPolygonAtStart`로 더한다(Detour 연결 정보는 byte에 넣지 않는다 — 정규형 그대로).
  - subsystem: link 표(`Private/NavLinkTable.h` — handle 순 원소, 투영 대기, owner 번호)는 요소 색인과 따로다. `NavLinkCount`·`PendingNavLinkCount`로 본다. 해제는 표에서 바로 빼고 옛 경계를 dirty로 쌓는다. 파괴 해제 통지는 파괴 요청을 처리하는 Tick 끝에 오므로 tile 반영은 그다음 Tick이다.
  - 경계 높이는 agent 가운데 가장 큰 `maxStepHeight`다(`LinkStepHeight`).
  - 시험 World는 물리 장면(`PhysicsWorldSubsystem`)과 충돌 profile 표가 있어야 한다. profile 표가 없으면 `NoCollision` 경계 volume이 사용자 지정 막음 값으로 풀려 떨어짐 trace가 시작점에서 맞는다.
- NV6a2 리뷰 반영(개정 55):
  - Warning 표지와 owner 번호 이어받기(6.3.2절): 원소가 원본 `NavLink` 값을 쥐고, `ProjectLinkComponent`가 이전 원소와 bit까지 같은 값이면 번호·표지를 옮긴다. 움직이는 link와 전체 다시 짓기가 Warning을 되풀이하지 않는다. 표지는 link 자리마다(뺀 link 포함)라 보고 번호로 바로 찾는다.
  - 빌더 높이 제외(6.3.1절): `ConvertLinks`가 시작점 Recast 높이를 plan 높이 범위 ± (`maxStepHeight` + 2 × `ch`)와 견준다. 제외 사유는 tile 넘김과 같은 칸(`linkSkips`)에 둔다. subsystem link 경계 높이 여유는 agent마다 `maxStepHeight` + 2 × `cellHeight`의 가장 큰 값이다.
  - 물리 장면 없는 투영은 Warning 한 번(표 표지). 빌더가 tile owner 목록과 연결 수가 어긋난 것을 보면 Error 로그 뒤 그 tile 미연결 판정을 건너뛴다(내부 불일치).
  - 미룸: 편입 창 link 시험(`NavLevelAttach_ModifiersOnlyAdoptionNotices`의 link판), 대기 처리 O(n²)(정렬 병합), `ExportLevelData`의 대기 수가 link 대기·tile로 안 바꾼 dirty를 세지 않음, 리플렉션 편집이 `NotifyLinksChanged`를 거치는지(편집기 통지 길 — Strata 때 확인).
- NV6b(개정 56):
  - 공개 형식: `NavPathEvent`·`NavPathWatchId`(`World/Navigation/` — 0은 무효 id), `NavPathWatchDelegate`(`NavigationSystem.h`), `NavPath::corridor`·`agentIndex`·`navMeshBuildSerial`(`FindPath`가 string pulling 뒤 채운다), `NavMesh::IsValidPolyRef`, `NavigationWorldSubsystem::WatchedPathCount`.
  - 관찰 목록(`Private/NavPathWatchList.h`)은 id 오름차순이다(id는 1부터 늘기만 한다 — 이분 탐색). 관찰마다 질의·filter 사본, 마지막으로 본 판·빌드 번호를 쥔다. 판과 빌드 번호가 그대로면 통로를 다시 보지 않는다.
  - `OnTick`은 navmesh 갱신(`TickNavMeshes` — 이른 return은 이 함수 안)을 부른 뒤 늘 `CheckWatchedPaths`를 부른다.
  - delegate를 부르는 동안의 `UnwatchPath`는 표지만 남기고, 부르기가 끝난 뒤 끝난·뗀 관찰을 지운다.
  - 시험 장면 주의: 새 component는 먼저 원점에 등록되므로 같은 Tick에 원점 tile도 dirty다. 경로 밖 바뀜 시험은 미리 놓은 상자를 같은 tile 안에서 옮긴다.
- NV6b 리뷰 반영(개정 57):
  - 확인은 두 단계다: 죽은 관찰을 모두 `Invalidated`로 모으고 다시 찾기 관찰은 대기 줄(`NavPathWatchList::repathQueue`, `NavPathWatch::repathPending`)에 넣은 뒤, 줄 앞에서부터 상한까지 다시 찾는다. 사건 배열과 대기 줄은 확인 앞에 자리를 잡는다.
  - `ResizeTilePool`은 지금 자리 수보다 작으면 InvalidArgument다(빈 자리 salt 복사가 새 navmesh 밖을 쓰지 않는다). Detour non-const `getTile`은 private라 const 판을 쓴다.
  - 미룸: 비동기 tile job 거두기 뒤 같은 Tick 확인 시험(NV6c gate 시험과 같이), 바뀐 tile만 보는 확인(지금은 판이 바뀌면 관찰마다 통로 전체 — 관찰 수천·매 Tick 장애물이면 잰다), 자리 키우기의 `addTile(lastRef)` free list 훑기(O(빈 자리 × tile) — `NavMaxTiles`에서 잰다). 모든 `FindPath` 결과가 통로를 담는다(UE `PathCorridor`와 같다).
- NV6c(개정 58):
  - 공개 형식: `NavPathRequestId`(`World/Navigation/NavPathRequestId.h`), `NavPathRequestDelegate`(`NavigationSystem.h`), `NavigationWorldSubsystem::PendingPathRequestCount`, 시험 접점 `NavTileJobTestHooks::beforeQuery`·`onQueryStop`.
  - 질의 문맥 `navigation::NavQueryContext`(`Private/NavQueryContext.h`)가 Detour 질의·버퍼·질의 filter 자리를 묶는다. `NavMesh::State`는 게임 스레드 `context`와 비동기 `asyncContext`(첫 넘기기 때 만든다)를 쥐고, filter Warning 표지는 원자 값이다. `ResizeTilePool`은 새 Detour navmesh만 짓고 두 문맥을 같은 node 수로 다시 묶는다(할당 없음 — 실패하면 옛 navmesh로 되돌려 묶는다).
  - 비동기 접점 `EnsureAsyncQueryContext`·`FindPathAsyncContext`(`Private/NavMeshAsyncQuery.h` — Detour 헤더 없음, 시험이 쓴다).
  - 요청 목록(`Private/NavAsyncPathList.h`)은 id 오름차순이고 요청마다 단계(Queued·Running·Done)와 끝남 표지를 둔다. 작업은 요청 포인터와 navmesh 포인터 목록을 쥐고, 중단 뒤 끝낸 수(`completed`)로 단계를 정한다. 지우기는 작업이 없을 때만 한다.
  - 멈춤 자리: `OnTick` 처음, `Rebuild`, `OnLevelAdopting`·`OnLevelRemoving`, EndPlay·Deinitialize. 그 밖의 navmesh 변경은 모두 `OnTick` 안이다.
  - 시험 gate(`Tests/NavTileJobGate.h` `QueryGate`)는 허용 수까지 질의를 지나게 하고 그 뒤 질의는 중단 hook이 풀 때까지 세운다. 그래서 끝낸 질의 수가 시간과 관계없이 정해진다. 중단이 worker가 gate에 닿기 전에 와도 막히지 않도록 중단은 표지를 남기고, 기다리는 쪽과 중단 쪽 가운데 표지를 먼저 가져간 쪽만 풀기를 정한다(개정 59). `Allow`가 표지를 지운다.
- NV6c 리뷰 반영(개정 59):
  - 진전: 회수 없이 기다리고 작업의 첫 질의는 늘 끝낸다(위 6.5절). 서 있던 첫 질의는 멈춤을 부른 변경 전 navmesh로 끝나 다음 Tick에 전달된다 — 결과 경로의 빌드 번호는 옛 것이다(UE와 같다. 바뀐 navmesh를 따라가려면 `WatchPath`).
  - 넘기기 실패 대체는 `failSubmit`으로 시험하고, 두 번째부터는 Debug로 수를 남긴다.
  - EndPlay는 Tick·hook 안에서 Busy이므로 전달 delegate 안의 EndPlay 경로는 없다(전달 중 표지만 남기는 정리는 Deinitialize용으로 남긴다).
  - 주의(미룸): `AgentNavMesh`는 바꿀 수 있는 참조를 돌려준다 — 바깥에서 navmesh를 직접 바꾸는 시험 접점은 멈춤 자리를 거치지 않으므로 진행 중 작업이 없을 때만 쓴다. 작업이 쥔 시험 hook 포인터는 작업이 끝날 때까지 살아 있어야 한다(시험 scope 차례). subsystem은 소멸 전에 Deinitialize가 작업을 멈추므로 작업이 남은 채 소멸하지 않는다(World 계약).
  - 미룸: 자리 키우기 직후 World 수준 넘기기 시험(NavMesh 수준 시험이 문맥 다시 묶기를 본다).
- NV6d(개정 60):
  - `NavMesh`·`NavigationSystem`·`NavigationWorldSubsystem`에 `RandomPointInNavigableRadius`. 수집기는 `NavMeshQueries.cpp`의 `NavPolyRefCollector`(Navigation 할당기 배열).
  - NV1 바로잡음: `ProjectPoint`가 결과 점이 범위 상자 밖이면 `NotFound`다(3.3절). 틈 위 점이 범위 밖 섬 가장자리로 투영되던 것을 시험에서 찾았다(Detour BV 질의 부정확 — 상자 밖 다각형을 낼 수 있다. 원인은 tile header 경계로 자른 질의 상자로 보이나 재지 않았다). 구멍 가운데 투영 시험은 `NotFound`로, 겹친 층 raycast 시험의 투영은 넓은 범위로 바꿨다.
  - 시험은 `NavMeshQueryTests.cpp`(섬·첫 투영·대체 경로·겹친 층·오류·filter — 첫 후보를 시험이 같은 난수 차례로 계산해 seed를 고른다, 투영 안쪽 여유는 기본 agent 반경·cell 크기에서 계산)와 `NavSubsystem_TwoAgentsBuildDifferently`(고른 agent navmesh와 같은 결과)다.
- NV6d 리뷰 반영(개정 61):
  - `ProjectPoint`가 범위 밖 결과를 버릴 때 Debug 로그(UE는 visual log). 후보 2^32개 이상은 CapacityExceeded.
  - 시험 한계: 첫 투영의 마지막 확인은 `ProjectPoint`와 같은 판정이고 그 판별은 `NavArea_NullModifierMakesHole`이 한다. 이 질의 시험만으로는 확인을 지워도 결과가 섬·조각 위라 구별되지 않는다.
  - 미룸: 수집기 OutOfMemory 경로(할당 실패 주입 접점 없음), 32개 넘는 다각형·여러 tile 수집 단언, 일부 area만 빼는 filter 결과 단언.

## 6.11 smart link(AI6a — 개정 79–82)

[AI 런타임](../AiRuntime/10-SmartLinkAvoidance.ko.md) 10.3절의 Navigation 몫이다. World 접점(`NavLinkId`·`INavLinkCustom`·`NavPathPoint::customLinkId`·`NavigationSystem::CustomLink`)과 `NavLinkCustomComponent`·`NavLinkProxy` smart link는 AI 런타임 10.2·10.4·10.5절이다. UE 원본은 `NS/Private/NavigationSystem.cpp`(`RegisterCustomLink`·`UpdateCustomLink`), `NS/Private/NavMesh/RecastNavMesh.cpp`(`UpdateCustomLink`·`UpdateNavigationLinkArea`), `PImplRecastNavMesh.cpp`(경로 점 `CustomNavLinkId`·`FRecastSpeciaLinkFilter`), `AIModule/Private/Navigation/CrowdManager.cpp`(`UpdateAgentPaths`·`OnAgentFinishedCustomLink`)다.

### 6.11.1 결정

| 번호 | 항목 | 결정 | 근거 |
|---|---|---|---|
| ND46 | custom link 표 | subsystem이 id 오름차순 표(id·객체 handle)를 쥔다(UE `CustomNavLinksMap`).<br>- `RegisterCustomLink(ObjectHandle)`: `INavLinkCustom`이 아니거나 이미 등록한 객체면 InvalidArgument. id가 0이면 InvalidArgument.<br>- 등록·찾기 전에 표의 죽은 handle 칸을 지운다(죽은 handle은 없는 것과 같다 — 같은 id의 새 객체가 충돌로 새 id를 받지 않는다, 개정 80).<br>- 살아 있는 다른 객체가 쓰는 id면 Warning `Navigation link id {Id} is already used by #{Slot}; generated {NewId}` 뒤 쓰지 않는 0 아닌 id를 `NavLinkId::Generate`로 정해 `UpdateLinkId`로 되돌려 쓴다. 객체는 그 안에서 DataChanged를 내 둘레 tile을 다시 짓게 한다. `Static` navmesh·구운 tile은 다시 짓지 않으므로 Warning에 "navigation that is not rebuilt keeps the old id"를 더한다.<br>- 등록·해제의 칠하기는 다음 `OnTick` 처음(비동기 질의를 멈춘 뒤)에 모아 모든 agent navmesh를 한 번 훑는다(개정 82 — 레벨 편입이 link마다 질의를 멈추고 tile을 훑지 않게). 그 사이 `CustomLink`는 이미 바뀐 표를 답하고, 붙는 tile은 ND48이 칠한다. 모르는 area Warning은 등록 때 낸다.<br>- `UnregisterCustomLink(ObjectHandle)`: 표에서 빼고 올라온 tile의 그 id link 다각형을 Null(flags 0)로 칠한다. 등록하지 않은 객체는 InvalidArgument. 등록에 성공한 쪽만 해제한다(component는 성공 표지를 쥔다 — AI 런타임 10.4절). subsystem이 먼저 정리되면(Deinitialize가 표를 비움) 해제는 navigation 없음으로 건너뛴다.<br>- `CustomLink(id)`: 이분 탐색, 없거나 죽은 handle이면 null | UE 구조. 두 번 등록은 UE가 덮어쓰나 Rocks는 계약 위반으로 크게 알린다 |
| ND47 | area 바꾸기 | `UpdateCustomLink(id)`는 다시 짓지 않고 모든 agent navmesh의 올라온 tile에서 `userId`가 그 id인 off-mesh 칸 다각형의 area와 flags(area 표의 flags — 6.3.1절)를 바꾼다. area는 `INavLinkCustom::LinkAreaName()`이다. 등록되지 않은 id는 Null(flags 0)로 칠한다. area 이름이 표에 없으면 Warning `Navigation link {Id} area {Area} is not in the area table; the link was closed` 뒤 Null(flags 0)로 칠한다(개정 80 — 닫는 쪽이 안전하고 붙는 길과 관계없이 결과가 같다. UE는 그대로 둔다). 바꿀 다각형이 없으면 비동기 질의를 멈추지 않고 돌아간다(개정 82). 바꾼 tile이 있으면 navmesh 판을 올린다. 판이 바뀐 경로 관찰은 통로의 off-mesh 다각형 flags도 보아 0이면 죽은 경로로 본다(개정 80 — 6.4절 `PathWatchAlive`, ref는 그대로라 salt만으로는 모른다) | UE `updateOffMeshConnectionByUserId`를 upstream Detour 공개 함수(`getTileAt`·`getPolyRefBase`·`setPolyArea`·`setPolyFlags`)로 같은 결과를 낸다 |
| ND48 | tile 붙이기 칠하기 | tile을 붙이는 모든 길이 붙인 뒤 그 tile의 `userId != 0` off-mesh 칸을 표와 대조한다: 등록돼 있으면 지금 area, 없으면 Null(flags 0). 길(개정 80 — 호출 자리 전부):<br>- 전체 빌드(`NavMeshBuilder::Build` 결과를 들일 때)<br>- tile 다시 짓기 commit(`CommitTiles`)<br>- 자리 키우기(`ResizeTilePool` — subsystem과 레벨 데이터 쪽 둘)<br>- 레벨 데이터 붙이기<br>- 실패한 붙이기 뒤 되돌리기<br>- 레벨 떼기 뒤 아래 층 tile 다시 붙이기<br>편입을 마치면(`OnLevelAdopted`) 그 레벨 tile에 표에 없는 smart link id가 있으면 id마다 Warning `Navigation data of level #{Level} has smart link {Id} with no registered link; it stays closed (a level instance needs its navigation rebuilt)`다(개정 82 — 조용히 닫지 않는다). tile 다시 짓기 commit이 일부 붙인 뒤 실패해도 그 agent를 모두 칠한 뒤 돌아간다. builder 함수는 link 표를 모르므로 subsystem이 builder 호출 바로 뒤에 `PaintCustomLinks(agent navmesh, 붙인 tile 목록 — 전체 빌드·자리 키우기는 모든 tile)`를 부른다. 쌓기 층에 보관한 byte는 실행 중 byte라 옛 칠하기를 담으므로 다시 붙일 때도 칠한다 | 주인 없이 올라온 smart link를 막고(UE 질의 filter `FRecastSpeciaLinkFilter`와 같은 결과), 끈 뒤 올라온 tile이 끈 상태다(AI 런타임 AID61) |
| ND49 | smart link 정규형 | tile byte를 내보내는 모든 길(ND28 — `AppendTileBytes`와 레벨 데이터 쓰기 둘)은 `userId != 0` off-mesh 다각형을 area Null·flags 0으로 쓴다 | 칠한 상태는 실행 중 값이다. 붙일 때 ND48이 다시 칠하므로 저장 값은 쓰이지 않고, byte가 실행 상태와 관계없이 결정적이다(증분 = 전체 byte 시험) |
| ND50 | 경로 점 link id·crowd link 시작(ND42를 푼다) | `FindPath`가 string pulling 뒤 off-mesh 점(`NavPathPointOffMeshLink`)에 그 연결의 `userId`를 `customLinkId`로 둔다. navmesh는 `CustomLinkIdOf(NavPolyRef)`(off-mesh 다각형이 아니면 0 — UE `GetNavLinkUserId`)를 둔다.<br>crowd `UpdateAgentPaths`: agent마다 UE 차례로 link 시작을 먼저 본다 — link 애니메이션이 막 시작한(`t == 0`) agent의 link 다각형 id로 `CustomLink`를 찾고, 있으면 `setAgentWaiting`·`resetAgentVelocity` 뒤 `INavCrowdAgent::OnCrowdCustomLinkStarted(link, link 끝 점) → bool`을 부른다. 거짓(맡지 않음 — 기본)이면 `setAgentBackOnLink`로 바로 link 이동을 잇는다(개정 82, 차이 58). 그 뒤 다각형 바뀜(`OnCrowdPolyChanged`)이다. 첫 알림 안에서 agent가 해제될 수 있어 두 번째 전에 기록의 접점을 다시 본다. `NavCrowd::OnAgentFinishedCustomLink(id)`는 `setAgentBackOnLink`로 link 이동을 되살린다(모르는 id는 거짓) | UE `CrowdManager` 그대로. Detour 함수는 `Rocks.patch`에 있다 |

### 6.11.2 세부

- **표 위치**: `Private/NavCustomLinkTable.h`(정렬 배열 — link 표·관찰 목록과 같은 꼴). 객체 handle은 World에서 빌려 `INavLinkCustom`을 얻는다. 죽은 handle은 다음 `UpdateCustomLink`·`CustomLink`에서 없는 것과 같다(등록 해제는 객체 수명이 맡는다).
- **칠하기 범위**: agent navmesh마다 그 navmesh에 있는 link만 칠한다(`supportedAgents`가 다른 agent의 tile에는 그 link가 없다). Tick 밖에서도 부를 수 있다 — 진행 중 비동기 경로 작업을 먼저 멈춘다(6.5절 멈춤 자리에 더한다).
- **Null 칠하기의 결과**: flags 0 다각형은 모든 filter가 거른다(기본 filter 포함 flags 마스크 — `NavFilterCosts::Passes`, crowd 단일 area filter). 그 link를 이미 지나는 관찰 경로는 판 바뀜 확인에서 off-mesh 다각형 flags 0으로 죽은 경로가 된다(ND47 — `Invalidated`, 다시 찾기 질의가 있으면 다시 찾는다).
- **주의(UE와 같음)**: dt가 0인 crowd Tick(멈춤 중)에는 `t`가 0으로 남아 대기 agent에 시작 알림이 Tick마다 다시 온다. 알림만 하는 link(`OnLinkMoveStarted` 거짓)에서는 crowd agent가 대기에 남는다 — 처리기가 `OnAgentFinishedCustomLink`로 끝내야 한다.
- **crowd 끝 점**: 애니메이션 끝 점(`endPos`)을 World 좌표로 바꿔 넘긴다(`NavCoordinates.h`).

### 6.11.3 시험

AI 런타임 10.12절이 목록이다. Navigation 몫:

- `NavCustomLink_RegisterAndArea`: 등록·두 번 등록 거부·죽은 handle 칸 지움·id 충돌 새 id와 Warning(다시 지은 tile의 경로 점 id가 새 id)·`UpdateCustomLink` 켬·끔은 flags만이 아니라 `FindPath`가 link를 지나는지로 단언·모르는 area Warning과 Null·해제 뒤 Null·주인 없이 붙은 tile Null·끈 link의 다시 지은 tile이 끈 area·자리 키우기와 레벨 떼기 다시 붙이기 뒤 칠한 상태(실패 되돌리기는 주입 접점이 있으면)·정규형 byte가 칠하기와 관계없음(`AppendTileBytes`와 레벨 데이터 쓰기 둘)·칠하기만 바꾼 뒤 관찰 경로 `Invalidated`.
- `NavCustomLink_PathPointIds`: link를 지나는 경로의 off-mesh 점만 id를 갖고, 일반 link(`userId` 0)는 0이다. `CustomLinkIdOf`가 link 다각형에서 id, 지면 다각형에서 0이다.
- `NavCrowd_CustomLink`: crowd agent가 smart link에 닿으면 `OnCrowdCustomLinkStarted`가 한 번 오고 WAITING에서 움직이지 않으며, `OnAgentFinishedCustomLink` 뒤 link를 지나 끝에 닿는다. 등록 없는 link id는 알림 없이 막힌다.

### 6.11.4 UE와 다른 점

53. link id는 32비트다(UE는 Detour를 고쳐 64비트). 충돌 확률은 AI 런타임 10.11절 차이 2다.
54. 주인 없는 smart link와 끈 link는 tile을 칠해 막는다(UE는 질의마다 `FRecastSpeciaLinkFilter`로 거른다 — 결과는 같다). 같은 객체 두 번 등록은 InvalidArgument다(UE는 덮어쓴다).
55. 저장 tile의 smart link 다각형은 Null로 쓴다(ND49 — UE는 지은 area를 그대로 쓴다). 붙일 때 칠하므로 결과는 같다.
56. 칠하기는 area 표 flags만 쓴다(UE는 link flag `GetNavLinkFlag()`를 더한다 — Rocks link 다각형은 그 표지 없이 다각형 종류로 가른다, 6.3.1절). 모르는 area는 Null로 닫는다(UE는 그대로 둔다).
57. 칠하기로 닫힌 link를 지나는 관찰 경로는 죽은 경로다(ND47 — UE `UpdateCustomLink`는 경로를 무효로 하지 않고, 다시 짓기가 따르는 `SetEnabled`만 ref가 바뀌어 무효가 된다).
58. crowd agent가 smart link를 맡지 않으면(`OnCrowdCustomLinkStarted` 거짓) 기다리지 않고 지난다(UE는 crowd 따라가기가 늘 `StartUsingCustomLink`를 받고, 알림만 하는 link에서도 WAITING에 남는다).
59. 레벨 인스턴스(같은 레벨 패키지를 여러 번 편입)의 구운 smart link는 실행 id(`Derive(auxiliaryId, 인스턴스 Entity ID)`)가 구운 id와 달라 닫힌 채다(편입 끝 Warning). UE도 실행 중 레벨 인스턴스의 구운 smart link는 navigation을 다시 지어야 한다(UE `OnRegister` 주석 — 같은 한계).

### 6.11.5 구현 반영(AI6a — 개정 81)

- **link 내는 컴포넌트 공통 부모** `NavLinkSourceComponent`(Abstract, `Navigation/NavLinkSourceComponent.h`): 충돌 없음·관여 기본값, virtual `AppendNavigationLinks(Array<NavLink>&)`·`NavigationLinkUserId()`(기본 0)·`NavigationLinkObstacle(Box&, Name&)`(기본 없음), 경계 도우미 `LinkLocalBounds`. `NavLinkComponent`와 `NavLinkCustomComponent`가 잇는다. subsystem 분류·link 표 투영은 이 부모로 본다(link 표 원소가 상자 obstacle을 쥐고 `AppendTableLinks`가 `AddBoxModifier`로 더한다 — 모르는 obstacle area는 Warning 뒤 내지 않는다).
- 경로 점 id는 `NavMeshQueries.cpp`의 string pulling 뒤 `getOffMeshConnectionByRef`로 채운다. `NavMesh::CustomLinkIdOf`·`IsClosedLinkPoly`를 둔다(관찰 `PathWatchAlive`가 쓴다).
- 표·칠하기: `Private/NavCustomLinkTable.h`(정렬 배열·`PaintTileCustomLinks` 틀 — 값이 같으면 건드리지 않는다), `Private/NavigationCustomLinks.cpp`(등록·해제·`UpdateCustomLink`·`ResolveLinkPaint`·`PaintCustomLinks`). 붙이는 길 여섯 곳은 builder 호출 바로 뒤에 `PaintCustomLinks`를 부른다(전체 빌드·자리 키우기는 모든 tile, commit·붙이기·되돌리기·떼기 다시 붙이기는 그 좌표).
- 정규형: `NavTileCanonical.h` `CanonicalTilePoly` 하나를 `AppendTileBytes`와 레벨 데이터 쓰기가 같이 쓴다.
- crowd: `UpdateAgentPaths`가 agent마다 link 시작(`t == 0`) → 다각형 바뀜 차례로 부르고 사이에서 접점을 다시 본다. `OnAgentFinishedCustomLink`는 `RequestTarget`(시뮬레이션 agent) 뒤 `setAgentBackOnLink`다.
- `NavLinkProxy::InitSubobjectDefaults`가 smart link 관여를 등록 전에 끈다(관여 바뀜이 등록 직후 투영 대기에 들어가 일반 link 대기 수를 바꾸지 않게 — NV6a2 시험 그대로).
- 시험: `NavCustomLinkTests.cpp`(`NavCustomLink_RegisterAndArea`·`IdCollision`·`TileAttachPaints`·`PathPointIds`, `NavLinkCustomComponent_Properties`, `NavLinkProxy_SmartLink`, `NavCrowd_CustomLink`), `NavLinkComponentTests.cpp` `NavLinkCustomComponent_Broadcast`, Gameplay `PathFollowing_CustomLinkMove`. id 충돌은 시험 파생 컴포넌트가 등록 id를 내세워 만든다.
- 미룸(시험)은 6.11.6절이 잇는다.

### 6.11.6 리뷰 반영(개정 82)

- 등록·해제 칠하기를 다음 Tick 처음에 모은다(ND46). `UpdateCustomLink`는 바꿀 다각형이 없으면 질의를 멈추지 않는다(ND47).
- 편입 끝 Warning(ND48), commit 일부 실패 뒤 칠하기, crowd hook 맡음 여부(ND50·차이 58), 레벨 인스턴스 한계(차이 59).
- 저장 id(`auxiliaryId`)는 비었으면 객체 이름의 결정적 hash다(AI 런타임 10.4절 — 저장하지 않은 레벨·prefab template도 구운 tile id와 맞는다).
- 시험 보강: `NavLevelAttach_SmartLinkPaints`(레벨 데이터 byte가 켬·끔과 같음, 주인 없는 데이터 닫힘·Warning, 같은 Entity ID World에서 열림, 떼고 켠 뒤 다시 붙이면 붙이는 자리에서 열림), `NavCrowd_CustomLinkNotHandledAndClosed`, Broadcast 반경 0·중점 갈래, Gameplay `PathFollowing_CustomLinkSwitching`(link 바꾸기·null link·알림만·처리기 안 재진입). 해제 칠하기는 다음 Tick이다(`NavCustomLink_RegisterAndArea`).
- 미룸(시험): 자리 키우기·실패 되돌리기·떼기 뒤 아래 층 다시 붙이기의 칠하기(같은 `PaintCustomLinks` 길), link 끝 점 없는 사용자 도착 조건 Error.

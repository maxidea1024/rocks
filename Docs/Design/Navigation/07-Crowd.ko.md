## 7. crowd와 sliced 경로 질의(NV7)

NV7은 crowd(UE `UCrowdManager` — DetourCrowd 기반 군중 회피·경로 따라가기 계산)와 그 경로 대기열의 sliced 경로 질의(ND32)다. crowd를 쓰는 쪽(UE `UCrowdFollowingComponent` — 경로 따라가기 컴포넌트)은 AI 컨트롤러(CR39)·AI 런타임(CR31) 몫이고, NV7은 crowd 계산과 그 접점, 시험용 agent까지다. 목표는 같은 입력에서 UE와 같은 결과다.

### 7.1 UE 5.8 구조(조사)

- **`UCrowdManagerBase`**(`NS/Public/CrowdManagerBase.h`): 추상 — `Tick`, `OnNavDataRegistered`·`OnNavDataUnregistered`, `CleanUp`. 내비 시스템이 `CrowdManagerClass`로 만들어 쥐고, 내비 시스템 Tick의 맨 끝(비동기 질의 넘기기·전달 뒤 — `NS/Private/NavigationSystem.cpp:1831–1834`)에 `Tick`을 부른다. 내비 시스템 Tick은 actor `TG_PrePhysics`보다 먼저 돈다(`Engine/Private/LevelTick.cpp:1647` 대 `:1750`) — crowd 속도가 같은 프레임 이동에 쓰인다.
- **`UCrowdManager`**(`AIModule/Classes/Navigation/CrowdManager.h`, `Private/Navigation/CrowdManager.cpp`):
  - nav data 하나만 쓴다: 기본 agent를 지원하는 `ARecastNavMesh`(`IsSuitableNavData :1364`). Detour navmesh가 바뀌면 `FPImplRecastNavMesh::SetRecastMesh`(`PImplRecastNavMesh.cpp:1224–1241`)가 그 자리에서 알려 `OnNavMeshUpdate`(`:1356`)가 `dtCrowd`를 지우고 다시 만들어 agent를 다시 넣는다(`CreateCrowdManager :897` — 이동 요청은 다시 넣지 않는다. 따라가기 컴포넌트가 경로 무효화로 다시 찾는다).
  - 설정(config Engine, 생성자 `:168–180` — `BaseEngine.ini` 덮어쓰기 없음): `MaxAgents` 50, `MaxAgentRadius` 100, `MaxAvoidedAgents` 6, `MaxAvoidedWalls` 8, `NavmeshCheckInterval` 1초, `PathOptimizationInterval` 0.5초, `SeparationDirClamp` −1, `PathOffsetRadiusMultiplier` 1, `bSingleAreaVisibilityOptimization` 참, `bPruneStartedOffmeshConnections`·`bEarlyReachTestOptimization`·`bResolveCollisions` 거짓, `bAllowPathReplan` 참. 회피 설정 4개(Low 11·Medium 22·Good 45·High 66 표본)와 사용자 표본 패턴.
  - `FCrowdAvoidanceConfig`(`CrowdManager.h:73–119`) 칸과 기본: VelocityBias 0.4, DesiredVelocityWeight 2, CurrentVelocityWeight 0.75, SideBiasWeight 0.75, ImpactTimeWeight 2.5, ImpactTimeRange 2.5, SideBiasThreshold 0.01, RightSideBias 0, CustomPatternIdx 0xff(적응 표본), AdaptiveDivisions 7, AdaptiveRings 2, AdaptiveDepth 5.
  - agent 접점 `ICrowdAgentInterface`(`CrowdAgentInterface.h`): 위치, 속도, 충돌 원기둥(반경·반 높이), 최대 속력, 회피 group(기본 1), 피할 group(기본 `MAX_int32`), 무시할 group(기본 0 — 무시가 우선).
  - Tick(`:231`): `cacheActiveAgents` → agent마다 위치·속도·최대 속력 넣기(`PrepareAgentStep :772` — 경로 최적화 간격 타이머) → `updateStepCorridor` → (`bAllowPathReplan`) `updateStepPaths` → `updateStepProximityData`(+ 빈 `PostProximityUpdate`) → `updateStepNextMovePoint` → `PostMovePointUpdate`(`:1430–1481` — 움직이는 목표 따라가기) → `updateStepSteering` → `updateStepAvoidance` → (`bResolveCollisions`) `updateStepMove` → `UpdateAgentPaths`(`:819` — 다각형 바뀜·사용자 link 시작 알림) → `updateStepOffMeshVelocity` → 시뮬레이션 agent에 `ApplyVelocity`(`:798` — 새 속도, 다음 꺾이는 점, link 위인지, 경로 끝 가까운지. 충돌 해소면 위치도). `updateStepOffMeshAnim`은 부르지 않는다(link는 속도로 지난다).
  - 이동 요청: `SetAgentMovePath`(`:476` — 경로 filter로 agent filter를 바꾸고, 통로 구간을 `setAgentCorridor`, 목표는 구간 끝 점 또는 다음 다각형 중심), `SetAgentMoveTarget`(`:430` — 목표 투영 뒤 `requestMoveTarget`: crowd 경로 대기열이 sliced로 찾는다), `SetAgentMoveDirection`(`:456`), `ClearAgentMoveTarget`, `PauseAgent`(대기·속도 0)·`ResumeAgent`(다시 갱신, 선택적 다시 찾기). 실행 중 setter `SetAvoidanceConfig`·`SetOffmeshConnectionPruning`·`SetSingleAreaVisibilityOptimization`은 다시 만들지 않고 바로 반영한다(다시 만들기는 편집기 `PostEditChangeProperty`뿐).
  - agent 매개변수(`GetAgentParams :729`): 반경·높이, 회피 group 셋, 충돌 질의 범위, 경로 최적화 범위, 분리 가중치, 회피 품질, 회피 범위 배수, 갱신 표지(시뮬레이션 Enabled일 때만 — ObstacleOnly면 0, `:760`). 충돌 질의 범위가 0이면 시뮬레이션하지 않는다(`AddAgent :691`). 따라가기 컴포넌트 기본(`CrowdFollowingComponent.cpp:35–47`): 표지 AnticipateTurns 거짓·ObstacleAvoidance 참·Separation 거짓·OptimizeVisibility 참(VIS·VIS_MULTI)·OptimizeTopology 참·PathOffset 거짓·SlowdownAtGoal 참, SeparationWeight 2, CollisionQueryRange 400, PathOptimizationRange 1000, 품질 Low, 범위 배수 1. 시뮬레이션 상태는 Enabled·ObstacleOnly·Disabled(등록 안 함)다.
  - 등록은 crowd가 아직 없어도 받고(`:339–359`) 만들 때 넣는다(`:944–947`).
- **UE DetourCrowd**(`Runtime/Navmesh/.../DetourCrowd`, Detour core 일부): upstream 1.6.0과 다른 fork다. upstream과 diff한 UE 차이(결과를 바꾸는 것):
  - `dtCrowd`: 갱신을 `cacheActiveAgents`와 `updateStep*` 9개로 나눔. `setAgentCorridor`(밖에서 찾은 통로 — 이른 도착 확인은 여기서만 켠다 `:1857`), `updateAgentState(repath)`, `requestMoveTargetReplan`, `setAgentWaiting`·`setAgentBackOnLink`·`resetAgentVelocity`, 대기 상태, `isOutsideCorridor`, `checkPathValidity`의 navmesh 위로 되돌리기·다시 찾기 타이머(`:1102`, `:1156`), agent별 filter 16칸 + raycast filter·`updateAgentFilter`, 회피 group(`:212`)·회피 범위 배수, 갱신 표지 `OPTIMIZE_VIS_MULTI`·`SLOWDOWN_AT_GOAL`(`:1461` — 감속 반경 = 반경 × 2), 경로 띄우기(`findCorners`에 늘 반경 × 배수 — `OFFSET_PATH` 표지는 어디서도 읽지 않는다 `:1337`), 단일 area 가시 최적화(`:1270`), 시작한 off-mesh 연결 남기기(`:1406`), 분리 방향 거름(`:1500`), agent 상태 확인 간격, off-mesh link 속도 통과(`updateStepOffMeshVelocity :1739–1799` — 끝점 5 cm 안이거나 지나쳤고 높이 차 < height/2면 끝), 공유 경계(`dtSharedBoundary` — 벽 수집의 유일한 경로: 반경 × 1.5, 벽·이웃 각 64 상한, 다른 agent 캐시 재사용(중심 거리 ≤ r/2, 반경 차 < 50, 다각형 포함), 단일 area 모드에서 다른 area 경계를 벽으로·양쪽이 경로 위인 벽 제외 — `DetourSharedBoundary.cpp`, `DetourLocalBoundary.cpp:173–247`), 사용자 표본 패턴, link filter.
  - `dtObstacleAvoidance`: `sideBiasThreshold`·오른쪽 지나가기 벌점(`:300`, `:331–435`), 벽에 너무 가까운 표본 끄기(`:408`), 비교 `>`→`>=`(`:272`), 원 장애물 `canIgnore`, grid 표본 제거, `initAvoidance(maxNeighbors, maxWalls, maxPatterns)`(upstream은 6·8 고정).
  - `dtLocalBoundary`: 이동 방향 점수(`:131`, `:161`), 높이 차 큰 벽 제외(`:151`), 끝 근처 벽 표지(`:158`), `update` 인자(끝 무시·끝점·경로·이동 방향).
  - `dtPathCorridor`: 고정 모퉁이·각도 기반 동적 도착 반경(이른 도착 — `:296`, `:396`), 띄우기 양 `min(거리, 포털 길이 × 0.75)` 같은 tile만(`:346–384`), `optimizePathVisibility` ray 길이(`:481`), 다시 짓기 대비 상태 확인(`:674`), `canMoveOverOffmeshConnection`·`pruneOffmeshConenction`.
  - `dtPathQueue`·sliced: `costLimit`·`requireNavigableEndLocation`·link filter. Detour core `initSlicedFindPath`가 filter heuristic 배율을 쓴다(UE `DetourNavMeshQuery.cpp:2102`, `:2138`). Detour core `findWallsInNeighbourhood`(UE `DetourNavMeshQuery.h:564`)는 UE에만 있다.
- **sliced 경로 질의**는 crowd 경로 대기열·통로 위상 최적화·통로 다시 찾기에서만 쓴다(ND32).

### 7.2 결정

| 번호 | 항목 | 결정 | 근거 |
|---|---|---|---|
| ND34 | DetourCrowd 반입 | upstream 1.6.0 `DetourCrowd/`(Include·Source 6쌍)를 Recast 묶음에 더한다(`ThirdParty.json` translation unit·hash·가져온 파일 문구). UE fork 코드는 가져오지 않는다 | 라이선스(zlib) |
| ND35 | UE 차이 구현 | 7.1절 UE 차이 전부(공유 경계·Detour core `findWallsInNeighbourhood`·sliced heuristic 배율 포함)를 `Rocks.patch`에 넣는다. 방침은 NV1 `findPath` heuristic과 같다: UE 동작을 판정 식 수준으로 적고 Rocks가 새로 쓴다(UE 코드를 옮겨 붙이지 않는다 — 바꾼 줄·새 함수 머리마다 `// ROCKS:` 주석, NV1부터 쓰는 철자) | 결과가 UE와 같아야 한다 |
| ND36 | 자리 | 계산은 Navigation 모듈 `NavCrowdManager`(비공개, subsystem이 쥔다). 접점은 World 모듈 추상 `NavCrowd`(`NavigationSystem::Crowd()` — 설정 끔이면 null)와 agent 접점 `NavCrowdAgent`. 따라가기 컴포넌트에 필요한 navmesh 조회(다각형 중심, link 끝점·link 다각형인지, 다각형 위 가장 가까운 점)는 World `NavigationSystem`에 더한다 | Rocks 계층(AI는 World 접점만 — CR39) |
| ND37 | navmesh | 기본 agent(번호 0) navmesh 하나다. `NavCrowd::AgentIndex()`·`BuildSerial()`로 경로가 crowd navmesh 것인지 견준다(UE `GetNavData()` 비교) | UE와 같다 |
| ND38 | filter | crowd는 filter를 값으로 복사하지 않는다(Rocks `NavDetourFilter`는 virtual override라 복사하면 잘린다). crowd filter 칸은 `NavCrowdManager`가 쥔 `NavDetourFilter` 사본을 가리키고, 같은 filter(area 비용·flags 같음)는 한 칸을 나눠 쓴다. 칸이 모자라면 요청 실패와 Warning이다. raycast filter(단일 area 가시)도 같은 꼴이다. 수명: 칸 포인터는 그 filter를 쓰는 활성 agent가 있는 동안 살아 있으면 된다 — crowd는 agent를 빼거나 filter·이동 요청을 바꿀 때 그 agent의 대기열 요청을 취소한다(개정 66). 칸 배율은 `updateAgentFilter` 때의 값이라 filter 비용(최저 이동 비용)이 바뀌면 관리자가 다시 부른다(NV7b2) | 동기 질의와 같은 비용·통과 |
| ND39 | navmesh 교체 | `NavMesh::State`에 Detour navmesh 판(`detourMeshSerial`)을 두고, Detour navmesh 포인터를 바꾸는 모든 자리에서 올린다. crowd는 공개 함수 진입과 Tick 처음에 판을 견준다(교체 뒤 첫 사용 전에 반영 — 옛 navmesh를 읽지 않는다). 빌드 번호가 같은 교체(자리 키우기 — salt 보존)는 Detour 질의 객체만 다시 묶고 진행 중 sliced 요청을 다시 건다(통로 유지). 빌드 번호가 바뀌면 `dtCrowd`를 다시 만들고 agent를 다시 넣은 뒤 `OnCrowdReset()`으로 알린다(요청은 다시 걸지 않는다 — UE와 같다, 따라가기 쪽이 다시 건다) | UE와 같은 결과, 자리 키우기는 Rocks에만 있는 사건 |
| ND40 | agent 식별·용량 | `NavCrowdAgentId RegisterAgent(NavCrowdAgent&)`(0 무효). crowd가 아직 없어도 id를 주고 만들 때 넣는다. 넣을 자리가 없으면(등록 때·다시 만들 때 `maxAgents` 초과) 그 agent는 계산에서 빠지고 `OnCrowdRejected()`와 Warning이다(UE는 조용히 빠진다). 다시 넣는 차례는 id 오름차순이다. 접점 객체는 `UnregisterAgent`까지 살아야 한다(UE와 같은 계약 — 어기면 해제된 메모리) | 조용한 대체 금지, 결정성 |
| ND41 | 설정 | `NavCrowdSettings`(Navigation 설정의 `crowd` 칸). 구조 값(`maxAgents`·`maxAgentRadius`·`maxAvoidedAgents`·`maxAvoidedWalls`·표본 패턴)이 바뀌면 다음 Tick에 다시 만든다. 나머지(회피 설정, 단일 area 가시, off-mesh 남기기, 이른 도착, 분리 거름, 띄우기 배수, 확인 간격, 다시 찾기 허용, 충돌 해소)는 다시 만들지 않고 바로 반영한다. 실행 중 setter도 같다 | UE 실행 중 동작과 같다 |
| ND42 | off-mesh link·사용자 link | link는 UE와 같이 속도로 지난다(`updateStepOffMeshVelocity` — `traversingLink` 참). UE의 사용자 link 시작 알림·link filter·`setAgentBackOnLink` 알림은 Rocks 사용자 link(아직 없음)와 같이 미룬다 | Rocks에 사용자 link가 없다 |
| ND43 | sliced 질의 | 공개 sliced API는 두지 않는다. crowd 경로 대기열·통로 최적화가 Detour sliced 함수를 쓰고, `initSlicedFindPath`도 `findPath`와 같은 heuristic 배율·비용 상한을 쓴다(Rocks.patch) | UE와 같다 |
| ND44 | Tick 자리·시간 | crowd 갱신은 actor 이동 단계보다 먼저 돈다(UE 프레임 차례 — World tick 단계 접점은 NV7b 세부에서 정한다). 시간은 navigation과 같은 scaled delta이고, 일시정지 중에는 돌지 않는다(UE `bTickWhilePaused` 기본과 같다). 비동기 경로 작업과 같은 때 도는 것은 읽기끼리다(crowd는 자기 Detour 질의 객체를 쓴다) | UE와 같다 |
| ND45 | 호출 시점 | 이동 요청·Pause·Resume·매개변수 갱신은 호출 즉시 반영하고 성공 여부를 돌려준다(Tick 안 접점 호출 포함 — UE `OnNavNodeChanged` 안 `SetAgentMovePath`와 같다). 등록·해제는 Tick 안이면 Tick 끝에 반영한다(활성 목록을 바꾸므로) | UE와 같은 결과 |

### 7.3 공개 형식

- World 모듈:
  - `NavCrowdAgentId`(`uint64`, 0 무효).
  - `NavCrowdSimulation`: `Enabled`·`ObstacleOnly`(위치만 알리고 계산 없음, 갱신 표지 0). Disabled는 등록하지 않는 것이다.
  - `NavCrowdAgentParams`: `simulation`, `avoidanceQuality`(`NavCrowdAvoidanceQuality` Low·Medium·Good·High = 회피 설정 0–3), `collisionQueryRange`(0이면 시뮬레이션 안 함), `pathOptimizationRange`, `separationWeight`, `avoidanceRangeMultiplier`, 갱신 표지 `NavCrowdUpdateFlags`(AnticipateTurns·ObstacleAvoidance·Separation·OptimizeVisibility(VIS·VIS_MULTI 함께)·OptimizeTopology·SlowdownAtGoal). 형식 기본은 UE 순수 접점과 같다(범위 0 — 장애물로만). 따라가기 컴포넌트 기본(7.1절 값)은 이름 있는 상수 묶음 `NavCrowdFollowerDefaults`로 둔다(CR39가 쓴다).
  - `NavCrowdAgent`(추상):
    - 읽기: `CrowdLocation()`, `CrowdVelocity()`, `CrowdCollision(radius, halfHeight)`, `CrowdMaxSpeed()`, `CrowdAvoidanceGroup()`(기본 1)·`CrowdGroupsToAvoid()`(기본 0x7fffffff)·`CrowdGroupsToIgnore()`(기본 0), `CrowdParams()`, `CrowdTrackMovingGoal(Vec3d& goal) → bool`(기본 거짓).
    - 받기: `ApplyCrowdVelocity(velocity, nextCorner, traversingLink, nearEndOfPath)`, `ApplyCrowdPosition(position)`(충돌 해소일 때), `OnCrowdPolyChanged(newPoly, previousPoly, corridorCount)`, `OnCrowdMovingGoalUpdated(goal)`, `OnCrowdReset()`(ND39), `OnCrowdRejected()`(ND40).
  - `NavCrowd`(추상):
    - `RegisterAgent`·`UnregisterAgent`·`UpdateAgentParams`·`UpdateAgentState`.
    - 이동 요청(성공 여부 — ND45): `SetAgentMovePath(id, path, sectionStart, sectionEnd, sectionEndLocation, filter = nullptr)`(`NavPath` 통로 구간 — NV6b `corridor`, 경로의 agent·빌드 번호가 crowd navmesh와 다르면 실패), `SetAgentMoveTarget(id, target, filter = nullptr)`, `SetAgentMoveDirection(id, direction)`, `ClearAgentMoveTarget(id)`, `PauseAgent(id)`·`ResumeAgent(id, replan = true)`.
    - 조회·설정: `IsAgentValid(id)`, `NearbyAgentCount(id)`·`NearbyAgentLocations(id, out)`, `AgentCount()`, `AgentIndex()`·`BuildSerial()`(ND37), `SetAvoidanceConfig(index, config)`, `SetOffmeshConnectionPruning(bool)`, `SetSingleAreaVisibilityOptimization(bool)`.
  - `NavigationSystem` 추가 조회(ND36): `PolyCenter(agent, poly)`, `LinkEndPoints(agent, poly, start, end) → bool`(link 다각형인지), `ClosestPointOnPoly(agent, poly, point)`.
- Navigation 모듈: `NavCrowdSettings`(7.4절), `NavCrowdAvoidanceConfig`(7.1절 칸·기본값), `NavCrowdSamplingPattern`(각도·반경 배열). 구현 `NavCrowdManager`는 비공개.

### 7.4 설정·Tick·수명

- `NavCrowdSettings`: `enabled`(기본 참), 그 밖 값은 7.1절 UE 기본, `avoidanceConfigs`(UE 기본 4개), `samplingPatterns`(비어 있음). Validate(층 거부 — 상한은 이름 있는 상수): 회피 설정 ≤ 8(`DT_CROWD_MAX_OBSTAVOIDANCE_PARAMS`), 표본 패턴 하나당 표본 ≤ 16(`DT_MAX_CUSTOM_SAMPLES`), 각도·반경 배열 길이 같고 > 0(UE는 조용히 건너뜀 — Rocks는 거부), `customPatternIndex`는 0xff 또는 있는 패턴, `maxAgents`는 1 이상·proximity grid 상한 이하, 반경·간격·배수는 유한 양수(분리 거름은 [−1, 1]).
- Tick 차례는 7.1절 UE 차례와 같다(`PostMovePointUpdate`: agent가 `CrowdTrackMovingGoal`로 목표를 주면 목표 위치를 바꾸고 `OnCrowdMovingGoalUpdated`, 걷는 중이고 모퉁이 1개·통로 5개 미만이면 첫 모퉁이를 목표로 덮는다). `PostProximityUpdate`는 UE에서도 비어 있어 두지 않는다.
- 모든 계산은 게임 스레드다. 좌표 변환은 질의와 같은 `NavCoordinates.h`다.
- EndPlay·Deinitialize: 등록을 모두 지우고 알리지 않는다(Debug 로그로 수).

### 7.5 `Rocks.patch` 범위(ND35)

하위 단계 세부에서 기능마다 UE 판정 식을 적고, 식으로 손계산한 값을 시험으로 단언한다.

1. Detour core: `initSlicedFindPath`의 heuristic 배율·비용 상한(`findPath`와 같게). crowd가 쓰는 core 함수의 UE 차이는 NV7a2 세부에서 diff해 정리했다(crowd 결과를 바꾸는 것은 sliced 배율·상한뿐이고, `findNearestPoly`·`getPolyHeight`는 upstream 규칙을 지킨다 — 7.8절 47). `findWallsInNeighbourhood`는 crowd 쪽에서 공유 경계만 쓰므로 5로 옮긴다(개정 65). UE `ARecastNavMesh::FindEdges`도 이 함수를 쓴다 — 공개 질의로 들일지는 NV7a4에서 정한다(개정 66).
2. `dtCrowd` 단계 함수·접점: `cacheActiveAgents`와 `updateStep*` 9개(8개는 NV7a2, `OffMeshVelocity`는 NV7a3), `setAgentCorridor`, `updateAgentState`, 대기·link 복귀·속도 0, `isOutsideCorridor`, `checkPathValidity` 바뀜, filter 칸 포인터화(ND38)·`updateAgentFilter`·대기열 요청 취소(개정 66), 확인 간격. raycast filter는 단일 area 가시와 함께 3이다. 범위 확인은 `idx >= m_maxAgents`로 쓴다(UE의 하나 어긋난 `>`를 따르지 않는다).
3. 회피: 회피 group·범위 배수, `dtObstacleAvoidance` 차이 전부(7.1절), `initAvoidance` 크기, 사용자 표본 패턴.
4. 경로: `dtPathCorridor`·`dtLocalBoundary`·`dtPathQueue` 차이 전부, 경로 띄우기(늘 켜짐), 이른 도착, 단일 area 가시, off-mesh 남기기, 분리 거름, `OPTIMIZE_VIS_MULTI`·`SLOWDOWN_AT_GOAL`, off-mesh 속도 통과.
5. 공유 경계(`dtSharedBoundary` 대응)와 그것이 쓰는 Detour core `findWallsInNeighbourhood`.

### 7.6 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| NV7a1 | DetourCrowd 반입(ND34), 빌드, upstream 그대로의 crowd 시험 | NV6 |
| NV7a2 | `Rocks.patch` 1·2(core·단계 함수·접점·filter) | NV7a1 |
| NV7a3 | `Rocks.patch` 3·4(회피·경로) | NV7a2 |
| NV7a4 | `Rocks.patch` 5(공유 경계) | NV7a3 |
| NV7b1 | `detourMeshSerial`, World 접점(`NavCrowd`·`NavCrowdAgent`·추가 조회), `NavCrowdSettings` | NV7a4 |
| NV7b2 | `NavCrowdManager`(Tick·등록·요청·filter 칸·교체·설정) | NV7b1 |

NV7a1 세부(개정 64):

- 반입: NV1과 같은 archive(v1.6.0 tag tarball, SHA-256은 `ThirdParty.json` `source`)에서 `DetourCrowd/Include`·`Source` 6쌍(`DetourCrowd`·`DetourLocalBoundary`·`DetourObstacleAvoidance`·`DetourPathCorridor`·`DetourPathQueue`·`DetourProximityGrid`)을 고치지 않고 `recastnavigation-1.6.0/DetourCrowd`에 둔다. `ThirdParty.json`에 번역 단위·include 경로·adapter 헤더·파일 해시를 더하고 검증 문구를 고친다. 이 단계는 `Rocks.patch`를 바꾸지 않는다(UE 기능은 NV7a2부터).
- 공개 경계: DetourCrowd는 Recast 모듈 안이고 Navigation의 비공개 의존 그대로다. 공개 헤더에 DetourCrowd 타입이 없다(NV7b까지 쓰는 곳은 시험뿐).
- 시험 접근: Recast는 전역 상태(`globalState`)라 직접 소비 모듈이 Navigation 하나다(BuildTargets BD29). 시험은 Jolt 시험과 같은 예외(Monolithic 시험 실행 파일 `GlobalStateTestConsumer`)로 Recast 헤더를 본다: `FoundationTests.Build.cs`의 `EngineThirdPartyHeaders`·`GlobalStateThirdPartyHeaders`에 Recast, `GlobalStateDirectSources`에 시험 파일. Modular 실행 파일은 이 시험을 건너뛴다.
- 시험(`NavCrowdUpstreamTests.cpp`): 60000 × 600 cm 복도를 tile 300 cm(`MinNavTileSize`)로 짓고 patch 없는 `dtCrowd`(agent 1, 반경 34 cm, 초속 600 cm)에 `requestMoveTarget`을 건다. `addAgent` 직후 agent는 WALKING이고, 첫 `update`는 짧은 검색(20회)과 같은 `update`의 대기열 갱신(`MAX_ITERS_PER_UPDATE` 100회)으로 끝나지 않아 목표 상태가 정확히 WAITING_FOR_PATH다(upstream `updateMoveRequest` 순서). 경로는 세 번째 `update` 이상에서 완성된다(`update`는 첫 호출부터 1로 센다 — 측정 네 번째, A* 노드 확장 수라 다각형 수와 같지 않아 측정으로 확인). 처음 VALID가 된 그 `update`에서 `partial`이 거짓이고 통로 끝 다각형이 목표 다각형이며 통로 길이가 upstream 상한 256(`m_maxPathResult`)보다 짧다 — 잘린 경로를 replan으로 이어 간 경우를 가려낸다. agent는 목표 10 cm 안에 닿는다(측정 985번째 `update`, 상한 3000). 시간 간격은 고정 0.1초다.

NV7a2 세부(개정 65):

- core diff 결과(UE 5.8 `DetourNavMeshQuery.cpp`와 upstream 1.6.0): `findStraightPath`·`raycast`·`findLocalNeighbourhood`·`getPolyWallSegments`·`moveAlongSurface`의 UE 표지는 UE navmesh 데이터 기능(segment off-mesh link, link side 표지 `DT_CONNECTION_INTERNAL`·`DT_LINK_FLAG_SIDE_MASK`, 압축 정점 `toWorld`)과 `raycast` 반복 상한(`(노드 수 + 1) × 4` — 깨진 데이터 보호)뿐이다. Rocks navmesh는 upstream 형식이라 앞의 것은 해당 없고, 반복 상한은 정상 데이터에서 결과가 같아 들이지 않는다. sliced 검색의 UE 차이 중 `isValidLinkSide`·`shouldIgnoreClosedNodes`·`DT_UNWALKABLE_POLY_COST` 건너뛰기는 NV1 `findPath`와 같이 들이지 않는다(Rocks filter는 통과를 `passFilter`로 거른다 — 3.6절). 다만 `findNearestPoly`는 고르는 규칙이 다르다(UE: 범위를 epsilon만큼 키우고 3차원 최근접 거리·`h ≤ extent`·xz 안쪽 조건, upstream: 다각형 위 점이면 `|dy| − walkableClimb`로 앞 후보를 고른다). crowd는 `addAgent`·다시 놓기·위치와 목표 복구·`isOutsideCorridor`에서 쓰므로 층·경사에서 고르는 다각형이 UE와 다를 수 있다. Rocks 동기 질의가 NV1부터 upstream 규칙이라 crowd도 같게 둔다(7.8절 47, 개정 66). `getPolyHeight`(upstream: 가장 가까운 detail 변으로 대체, UE: 실패)는 UE 데이터 형식 차이 묶음이다.
- patch 1: `initSlicedFindPath(startRef, endRef, startPos, endPos, heuristicScale, costLimit, filter, options = 0)` 겹쳐 쓰기를 더한다. 질의 상태(`dtQueryData`)에 두 값을 두고, `updateSlicedFindPath`가 시작 노드·이웃 heuristic(any-angle 경로 포함)에 배율을 쓰고, `findPath`와 같은 자리(닫힌 노드 비교 뒤)에서 합이 상한을 넘는 노드를 펼치지 않는다. 기존 겹쳐 쓰기는 `H_SCALE`·`FLT_MAX`로 넘긴다. 끝점 요구(UE `requireNavigableEndLocation`)는 crowd가 늘 참이라 upstream 검사(끝 ref 유효) 그대로다 — sliced에 끝 ref 0은 들이지 않는다.
- patch 2 — filter 칸(ND38): `dtCrowd`의 filter 칸은 `const dtQueryFilter*`와 heuristic 배율(UE `getModifiedHeuristicScale` — Rocks는 `NavDetourFilter::HeuristicScale(navmesh 배율)`을 관리자가 계산해 넘긴다)의 짝 16개다. `updateAgentFilter(idx, filter, heuristicScale)`는 UE 규칙대로 같은 칸(Rocks: 포인터와 배율이 같은 칸 — 관리자가 같은 filter를 한 사본으로 모은다)을 먼저 찾고, 없으면 다른 활성 agent가 쓰지 않는 첫 칸에 넣고, 없으면 거짓이다. `addAgent(pos, params, filter, heuristicScale)`는 칸을 못 얻으면 −1이다(UE). 칸 번호(`queryFilterType`)는 crowd가 정한다 — `addAgent`·`updateAgentParameters`가 넘겨받은 매개변수의 칸 번호로 덮지 않는다(UE `updateAgentParameters`는 0으로 지운 매개변수로 칸을 0으로 덮는 결함이 있다 — 따르지 않는다, 7.8절). `getFilter(i)`는 칸 포인터(쓴 적 없는 칸 null — 마지막 사용자가 빠진 칸은 사라진 filter를 가리킬 수 있어 역참조하지 않는다)이고 `getEditableFilter`는 없앤다. 대기열 요청(`dtPathQueue::request`)·통로 위상 최적화(`dtPathCorridor::optimizePathTopology`)·짧은 검색은 칸의 배율과 비용 상한 `FLT_MAX`(UE `DT_REAL_MAX`)를 넘긴다 — `dtPathQueue`의 비용 상한은 4에서 당겨 온다. raycast filter(단일 area 가시)는 그 기능과 함께 NV7a3(4)이다.
- patch 2 — 대기열 요청 취소(개정 66): `dtPathQueue`는 요청마다 filter 포인터를 쥐고, 끝난 요청도 2 update 동안 남긴다. 칸 filter는 호출자 객체라 agent를 빼거나 filter를 바꾼 뒤 관리자가 푼 filter를 대기열이 읽을 수 있다(활성 agent가 0이면 `update`가 일찍 돌아가 더 오래 남는다). 그래서 `dtPathQueue::cancel(ref)`를 더하고, crowd는 그 agent의 요청을 `removeAgent`, 요청을 버리는 `requestMoveTarget`·`requestMoveTargetReplan`·`requestMoveVelocity`·`resetMoveTarget`, 진행 중 검색의 filter·배율을 바꾸는 `updateAgentFilter`(취소 뒤 WAITING_FOR_QUEUE — 새 filter로 다시 줄 선다)에서 취소한다. UE·upstream은 버린 요청을 끝까지 돌린다(7.8절 48).
- patch 2 — 단계 함수: `cacheActiveAgents`와 `updateStepPaths`·`ProximityData`·`NextMovePoint`·`Steering`·`Avoidance`·`Move`·`Corridor`·`OffMeshAnim`으로 나눈다. 몸통은 upstream 그대로이고(UE 차이는 3·4에서), `update`는 `cacheActiveAgents` 뒤 이 차례로 부른다(활성 agent가 있으면 upstream `update`와 결과가 같다. 0이면 UE처럼 아무것도 하지 않아 대기열 갱신·표본 수 0 초기화가 없다). 표본 수 0 초기화는 `Avoidance`로, debug agent 비교는 활성 목록 순번 대신 agent index(UE)로 옮긴다. `updateStepOffMeshVelocity`는 NV7a3이다.
- patch 2 — 접점: 대기 상태 `DT_CROWDAGENT_STATE_WAITING`, `setAgentWaiting`, `setAgentBackOnLink`(link 이동 중이면 OFFMESH), `resetAgentVelocity`(`nvel`·`vel`·`dvel` 0), `updateAgentState(idx, repath)`(link 이동을 끝내고, 활성 agent면 repath일 때 INVALID·다시 찾기 시계 = 확인 간격, 아니면 WALKING — 시작한 link 남기기는 NV7a3), `isOutsideCorridor`(가장 가까운 다각형이 통로에 없으면 참, WALKING 아니면 거짓), `setAgentCorridor(idx, path, npath)`(REQUESTING이고 끝 다각형이 목표 ref일 때만 — 통로를 바로 VALID로, 이른 도착 표지는 NV7a3. 통로 상한 256 이상은 거부한다 — UE는 `setCorridor`가 버퍼를 넘는다, 7.8절), `setAgentCheckInterval`(기본 1초). 범위 확인은 모두 `idx >= m_maxAgents`다.
- patch 2 — `checkPathValidity`(UE 차례): INVALID agent는 시계가 확인 간격을 넘으면 가장 가까운 다각형에 다시 놓고 WALKING·시계 0·통로 초기화·다시 찾기다. 목표 없음·속도 요청은 위치 확인 전에 건너뛴다(upstream 1.6.0은 위치 확인 뒤). navmesh를 잃어 INVALID가 될 때 시계를 0으로 둔다. 주의(UE와 같은 한계 — 고치지 않는다): 목표 없음·속도 요청 agent는 tile이 빠져도 사라진 다각형 ref로 WALKING이다. 바꾼 줄에는 모두 `// ROCKS:` 표지가 있다(ND35).
- 시험(`NavCrowdPatchTests.cpp`, BD29 예외 — `GlobalStateDirectSources`, 도우미 `NavCrowdTestSupport.h`): `update`와 같은 차례로 단계 함수를 부른 crowd가 마주 오는 agent 둘(회피·분리 켬)에서 같은 위치·속도를 낸다(byte 비교). 관리자 차례(`Corridor`→`Paths`→`ProximityData`→`NextMovePoint`→`Steering`→`Avoidance`)로 직선 복도에서 한 Tick 뒤 상태(VALID, 모퉁이는 끝점 하나, 위치 그대로, 원하는 속도 = Recast −x 600, 회피 끔이면 `nvel` = `dvel`)를 손계산 값으로 본다. `setAgentCorridor` 통로를 대기열 없이 VALID 그대로 따라가 닿고, 요청 없음·끝 다각형 다름·256 이상·빈 경로·범위 밖은 거부한다. 대기 agent는 서고 `updateAgentState(false)`로 다시 간다. navmesh 밖 agent는 확인 간격(0.45초)을 넘는 다섯 번째 update에 다시 놓이고, `updateAgentState(true)`는 다음 update에 다시 놓는다. 긴 복도 가운데 아래 반쪽 Gate 띠(진입 비용 5000 — 가상 `getCost`에만 있다)에서 navmesh 기본 filter 칸의 crowd가 짧은 검색으로 끝내지 않고 대기열에 넘겨(첫 경로 단계 뒤 WAITING_FOR_PATH) 찾은 통로가 `FindPath`처럼 Gate를 돌아가고, 기본 Detour filter는 Gate를 지난다(대조). crowd 통로는 짧은 검색 앞부분에 대기열 결과를 이어 붙인 것이라 다각형 단위로 `FindPath`와 같지는 않다(upstream·UE 같음). filter 칸: 없음·배율 0 거부, 16칸 가득 참, 같은 짝 나눠 쓰기, 매개변수 갱신이 칸을 지키기, 자기만 쓰는 칸은 바꾸고 나눠 쓰는 칸이면 거부. 범위 밖 index 거부, `isOutsideCorridor`, sliced 검색과 `dtPathQueue`가 같은 배율·상한의 `findPath` 겹쳐 쓰기와 같은 통로를 낸다 — 상한 없음, 배율 0.5·상한 20000(부분 경로 끝 다각형 중심 x ≈ 500 + (20000 − 0.5 × 29000) / 0.5 = 11500, ±600 cm), 기본 배율·같은 상한(시작 다각형뿐 — 배율이 상한 판정에 쓰인다). 배율·상한 거부. 칸 배율이 검색에 닿는다(기본 배율은 첫 update에 끝나고 0.01은 여러 update). 대기열 요청 취소: 같은 짝이면 그대로, 다른 filter·새 이동 요청·agent 빼기는 취소. navmesh를 잃으면 시계 0(tile을 빼면 INVALID, 되돌린 뒤 다섯 번째 update에 다시 놓인다 — 시계를 남겼다면 첫 update). 목표 없음·속도 요청 agent는 tile이 빠져도 WALKING이고 목표 이동 agent는 INVALID다. 시험 점은 다각형 변 위에 두지 않는다(y 0은 tile 다각형 변이라 투영이 이웃 다각형으로 갈리고 직선 경로가 꼭짓점에 닿아 모퉁이가 생긴다 — 시험 점은 모두 y −137.3 줄이다). NV7a1 시험은 새 `addAgent`(navmesh 기본 filter 칸)로 고치고, patch 전 궤적 golden(경로 완성 4번째 update, 도착 985번째 update)을 그대로 단언한다(분할·filter 칸이 결과를 바꾸지 않는다). filter는 crowd보다 먼저 선언한다(수명).

### 7.7 시험

결정성: 고정 Tick 간격, 시험 agent는 `ApplyCrowdVelocity`로 위치를 옮긴다. UE와 같은지는 UE 식 손계산 값으로 단언한다(켜고 끈 차이만 보지 않는다).

- **NV7a1**: 바닥 위 agent 하나가 `requestMoveTarget`으로 목표에 닿는다. 긴 경로는 여러 Tick에 걸쳐 sliced로 찾는다(`MAX_ITERS_PER_UPDATE` 넘는 경로).
- **NV7a2**: 관리자 차례(7.1절) 단계 호출이 UE 차례대로 상태를 바꾼다. `setAgentCorridor` 통로를 다시 찾지 않고 따라간다. 대기 agent는 서고 `updateAgentState`로 다시 간다. 들어서는 비용이 있는 filter로 crowd 경로 대기열의 통로가 동기 `FindPath`처럼 비싼 area를 돌아간다(ND38·ND43). agent를 빼거나 filter를 바꾸면 대기열 요청이 취소된다. NV7a1 궤적은 patch 전과 같다. 범위 밖 index는 거부한다.
- **NV7a3**: group(무시·안 피함은 이웃에서 빠짐), 감속(반경 × 2 안 속력 비율), 띄우기(`min(r × 배수, 포털 길이 × 0.75)`), 이른 도착(각도 임계·거리 반경 × 4 — `setAgentCorridor` 경로만), off-mesh 속도 통과(5 cm·height/2 끝 판정, `traversingLink`), 오른쪽 치우침 벌점, 벽 가까운 표본 끄기, 사용자 표본 패턴 — 각각 손계산 값.
- **NV7a4**: 공유 경계 벽이 agent별 수집과 UE 규칙대로 다르다(반경 × 1.5, 캐시 재사용 조건, 단일 area 벽).
- **NV7b**:
  - 마주 오는 agent 둘이 부딪히지 않고 지나간다.
  - `SetAgentMovePath`(FindPath 결과 구간, 다른 agent·빌드 번호 경로는 실패)·`SetAgentMoveTarget`·`SetAgentMoveDirection`·`Pause`·`Resume`, 움직이는 목표.
  - filter 칸 나눠 쓰기·모자람(Warning).
  - 등록: navmesh 없을 때 등록 뒤 생성 때 들어감, 가득 참(`OnCrowdRejected`·Warning), 다시 만들 때 용량 초과, 해제한 id, Tick 안 등록·해제, ObstacleOnly.
  - 교체: 자리 키우기 뒤 통로 유지, Tick 안 자리 키우기 직후 delegate에서 등록(옛 navmesh를 읽지 않는다), `Rebuild` 뒤 다시 넣고 `OnCrowdReset`.
  - 설정: 구조 값은 다시 만들고, 나머지는 통로를 유지한 채 반영한다.
  - 경로 위 tile이 바뀌면 확인 간격 뒤 다시 찾는다. 다각형이 바뀌면 `OnCrowdPolyChanged`.
  - 일시정지 중에는 돌지 않는다. EndPlay 뒤 등록이 없다.

### 7.8 UE와 다른 점(6.9절에서 이어짐)

42. crowd 계산은 Navigation 모듈, 접점은 World 모듈이다(UE는 AIModule). 기능 차이는 없다.
43. 자리 키우기(Rocks에만 있는 사건)는 crowd를 다시 만들지 않고 통로를 유지한다(ND39).
44. agent를 넣지 못하면 `OnCrowdRejected`와 Warning이다(UE는 조용히 빠진다 — ND40). filter 칸이 모자라면 요청 실패와 Warning이다(ND38).
45. 표본 패턴 배열이 어긋나면 설정을 거부한다(UE는 조용히 건너뛴다). DetourCrowd 범위 확인은 `>=`다(UE의 하나 어긋남을 따르지 않는다). agent 매개변수를 바꿔도 filter 칸은 그대로다(UE `updateAgentParameters`는 칸을 0으로 덮는다 — 개정 65). `setAgentCorridor`는 통로 상한 256 이상을 거부한다(UE는 버퍼를 넘는다).
46. 사용자 link 시작 알림·link filter·link 복귀 알림이 없다(ND42).
47. `findNearestPoly`·`getPolyHeight`는 upstream 규칙이다(UE는 범위 epsilon·3차원 최근접 거리·`h ≤ extent` 조건, 높이는 실패). 층·경사에서 crowd가 고르는 다각형이 UE와 다를 수 있다 — 동기 질의와 같은 규칙을 지킨다(개정 66).
48. agent를 빼거나 filter·이동 요청을 바꾸면 그 agent의 대기열 요청을 취소한다(UE·upstream은 버린 요청을 끝까지 돌린다 — 호출자 filter 수명 보호, 개정 66). 그만큼 다른 agent의 요청이 일찍 돌 수 있다.

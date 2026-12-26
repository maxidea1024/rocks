# AI 런타임 — 10. smart link와 RVO 회피

[목차](README.ko.md)

## 10. smart link와 RVO 회피

AI6(1.5절)이다. UE 5.8 원본은 아래와 같다.

- smart link
  - `NavigationSystem/Public/NavLinkCustomInterface.h`, `NavLinkCustomComponent.h`·`Private/NavLinkCustomComponent.cpp`(527줄)
  - `NavigationSystem.cpp`(`RegisterCustomLink`·`GetCustomLink`·`UpdateCustomLink`)
  - `RecastNavMesh.cpp`(`UpdateCustomLink`·`UpdateNavigationLinkArea`)
  - `PImplRecastNavMesh.cpp`(경로 점 `CustomNavLinkId`, `FRecastSpeciaLinkFilter`)
  - `AI/Classes/Navigation/NavLinkProxy.h`·`Private/Navigation/NavLinkProxy.cpp`(smart link 몫)
  - `PathFollowingComponent.cpp`(`StartUsingCustomLink`·`FinishUsingCustomLink`·사용자 도착 조건·`OnPathFinished`)
  - `CrowdManager.cpp`(`UpdateAgentPaths`의 link 시작)
- RVO
  - `Engine/Classes/AI/Navigation/AvoidanceManager.h`·`Private/AI/Navigation/AvoidanceManager.cpp`(668줄)
  - `NavEdgeProviderInterface.h`, `RVOAvoidanceInterface.h`
  - `CharacterMovementComponent.cpp`(RVO 몫 — `CalcAvoidanceVelocity`·`UpdateDefaultAvoidance`·`SetAvoidanceEnabled`·`SetAvoidanceVelocityLock`)

### 10.1 나눔

| 단계 | 내용 | 기반 |
|---|---|---|
| AI6a | smart link — World 접점(10.2절), Navigation custom link 표·area 바꾸기·경로 점 link id(10.3절, Navigation 문서 개정 79), `NavLinkCustomComponent`(10.4절), `NavLinkProxy` smart link(10.5절), 경로 추종·crowd 연동(10.6절) | NV6(link), NV7(crowd), CR39(경로 추종) |
| AI6b | RVO — `AvoidanceManager`(10.7절), 회피 대상 interface(10.8절), `CharacterMovementComponent` 연동(10.9절) | CM13(캐릭터 이동) |

- **들이지 않는 것**:
  - segment link(UE `FNavigationSegmentLink` — UE도 "완성되지 않은 기능"이라 숨김)
  - 질의 주인마다의 link 허락(`IsLinkPathfindingAllowed(Querier)`) — 10.11절 차이 1
  - 회피 디버그 그리기·`AvoidanceDisplayAll` 명령(GPU 디버그 그리기 단계)

### 10.2 World 접점(AI6a)

Gameplay(경로 추종)와 Navigation(crowd)이 smart link를 부르므로 접점은 World에 둔다(AID58).

- **`NavLinkId`**(`World/Navigation/NavLinkId.h`, 값 struct): `uint32 value`이고 0은 무효다(UE `FNavLinkId::Invalid`).
  - Detour off-mesh 칸 `userId`가 32비트라 같은 폭이다(UE는 Detour를 고쳐 64비트 — 10.11절 차이 2).
  - `NavLinkId::Derive(const Guid& auxiliaryId, const Guid& actorEntityId)`: 두 Guid의 hash를 32비트로 접고 0이면 1이다(UE `FNavLinkId::GenerateUniqueId(AuxiliaryId, ActorInstanceGuid)`).
    - Actor Entity ID는 `World::GetEntityId(actor)`다. 레벨 인스턴스·prefab 배치마다 다르므로(Prefab 14.7절) 같은 레벨 패키지를 여러 번 놓아도 id가 다르다(AID59).
  - `NavLinkId::Generate()`: 0이 아닌 난수 32비트다(충돌 때 새로 정하기 — 10.3절).
- **`INavLinkCustom`**(`World/Navigation/INavLinkCustom.h`, ROCKS_INTERFACE NativeOnly — UE `INavLinkCustomInterface`의 경로 추종 몫):
  - `NavLinkCustomId() const → NavLinkId`
  - `OnLinkMoveStarted(ObjectHandle pathFollowing, const Vec3d& destination) → bool`: 참이면 사용자 이동이다(10.6절).
  - `OnLinkMoveFinished(ObjectHandle pathFollowing)`
  - `IsLinkUsingCustomReachCondition(ObjectHandle pathFollowing) const → bool`(기본 거짓)
  - `HasReachedLinkStart(ObjectHandle pathFollowing, const Vec3d& current, const NavPathPoint& linkStart, const NavPathPoint& linkEnd) const → bool`(기본 참)
  - `LinkAreaName() const → Name`: 지금 쓰는 area(켬이면 켠 area — UE `GetLinkAreaClass`). Navigation이 칠할 때 묻는다.
  - `UpdateLinkId(NavLinkId)`: 등록이 id 충돌로 새 id를 정했을 때 되돌려 쓴다(UE `UpdateLinkId`). 구현은 DataChanged를 낸다.
  - 인자의 경로 추종은 handle이다. 구현은 World에서 빌려 쓴다(Gameplay를 모른다).
- **`NavPathPoint::customLinkId`**(`NavLinkId`): link 시작 점에 그 off-mesh 칸 `userId`를 둔다(UE `FNavPathPoint::CustomNavLinkId`). 0이면 smart link가 아니다.
- **`NavigationSystem::CustomLink(NavLinkId) const → ObjectHandle`**(virtual, 기본 null — UE `GetCustomLink`): 등록된 smart link 객체다.
- **경로 추종 찾기**(Navigation이 Gameplay를 모르므로 — AID62, UE `AController::GetPathFollowingAgent`·`ANavLinkProxy`가 AIModule인 자리):
  - `Actor::PathFollowingAgent() const → ObjectHandle`(virtual): 기본은 자기 `PathFollowingAgentComponent`. Gameplay `Pawn`은 자기에게 없으면 Controller의 것, `Controller`는 자기 것을 돌려준다.
  - `PathFollowingAgentComponent`에 virtual `MovingActor() const → ObjectHandle`(기본 주인 — Gameplay 경로 추종은 주인이 Controller면 그 Pawn)과 virtual `FinishUsingCustomLink(ObjectHandle link)`(기본 무동작)를 더한다.

### 10.3 Navigation 몫(AI6a)

Navigation 문서 6.11절(개정 79 — 결정 ND46–ND50)에 옮겨 적었다. ND42(crowd 사용자 link 시작 알림 미룸)를 푼다. 세부가 다르면 Navigation 6.11절이 기준이다(두 번 등록·등록 안 된 해제는 InvalidArgument, 정규형 byte의 smart link는 Null — ND49).

- **custom link 표**(`NavigationWorldSubsystem` — UE `CustomNavLinksMap`):
  - `RegisterCustomLink(ObjectHandle link)`: `INavLinkCustom`이 아니면 InvalidArgument.
  - 이미 다른 객체가 쓰는 id면 Warning `Navigation link id {Id} is already used by #{Slot}; a new id was generated` 뒤 `Generate`로 새 id를 정해 component에 되돌려 쓰고(`UpdateLinkId`) DataChanged로 둘레 tile을 다시 짓게 한다(UE `RequestCustomLinkRegistering` + `AddDirtyArea(ComputeCustomLinkBounds)`). 다시 짓지 않는 navmesh(Static·구운 tile)에서는 고칠 수 없어 Warning에 그 사실을 적는다(UE도 같다).
  - 등록 뒤 `UpdateCustomLink(id)`를 부른다(올라온 tile의 area를 지금 상태로 맞춘다).
  - `UnregisterCustomLink(ObjectHandle link)`: 표에서 빼고 그 link 다각형을 Null area(flags 0)로 둔다 — 주인 없는 smart link는 지나지 못한다(UE `isLinkAllowed`가 못 찾으면 거짓인 것과 같은 결과).
  - `CustomLink(id)`: 표에서 찾는다.
- **link 내보내기**: 관여(relevant) `NavLinkCustomComponent`는 link 하나를 낸다(UE `GetNavigationData`).
  - 값: 시작·끝(component 공간), 방향, 지원 agent, area = 켬이면 `enabledArea`, 끔이면 `disabledArea`, `userId` = link id.
  - UE처럼 `maxFallDownLength = 0`·`leftProjectHeight = 0`이다.
  - `createBoxObstacle`이면 상자 area modifier를 더 낸다(UE `FAreaNavModifier`).
  - 내보내기 경로는 `NavLinkComponent`와 같다(DataChanged → 둘레 tile 다시 짓기, ND27 떨어짐 trace).
- **area 바꾸기**(`UpdateCustomLink(NavLinkId)` — UE `ARecastNavMesh::UpdateCustomLink`):
  - 다시 짓지 않는다. 모든 agent navmesh의 올라온 tile에서 `userId`가 그 id인 off-mesh 칸의 다각형 area·flags를 바꾼다(UE `updateOffMeshConnectionByUserId`).
  - Rocks Detour는 원본이라 그 함수가 없다. Navigation이 tile의 off-mesh 칸 표를 돌며 다각형을 직접 고친다(같은 결과).
  - flags는 area 표의 flags다(Rocks link 다각형 규칙 — Navigation 6장. UE는 area flags에 navlink flag를 더하는데 Rocks link 다각형은 그 표지가 없고 다각형 종류로 가른다).
  - area 이름이 area 표에 없으면 Warning `Navigation link {Id} area {Area} is not in the area table; the link was left unchanged` 뒤 바꾸지 않는다(UE `AreaId < 0`이면 그대로).
  - tile이 붙을 때(새로 지음·레벨 nav 데이터 올림·tile 교체) 그 tile의 off-mesh 칸 중 `userId != 0`인 것을 표와 대조한다: 등록돼 있으면 지금 area로, 없으면 Null(flags 0)로 칠한다. 그래서 주인 없이 올라온 구운 smart link는 늘 막히고(UE `FRecastSpeciaLinkFilter`가 질의마다 거르는 것과 결과가 같다), 끈 뒤 올라온 tile은 끈 상태다(AID61).
- **경로 점 link id**: 경로를 만들 때 off-mesh 칸 시작 점에 그 칸의 `userId`를 `customLinkId`로 둔다(UE `PImplRecastNavMesh.cpp:1684`). crowd agent의 link 애니메이션 다각형에서 id를 찾는 함수 `CustomLinkIdOf(agentIndex, NavPolyRef)`도 둔다(UE `GetNavLinkUserId`).

### 10.4 `NavLinkCustomComponent`(AI6a)

Navigation 모듈, UE `UNavLinkCustomComponent`. `NavLinkSourceComponent`(`PrimitiveComponent` 파생 공통 부모 — `NavLinkComponent`처럼 충돌 없음, 관여 통지가 Primitive 단위, ND29 — Navigation 6.11.5절) + `INavLinkCustom`. area 이름 기본값은 빈 이름이고 쓸 때 World name pool의 "Default"·"Null"로 푼다(생성자에는 pool이 없다).

- **좌표**: 점은 component 공간이다. UE는 주인 Actor 공간이다(UE component가 scene component가 아니다 — 10.11절 차이 3). 기본 component를 Actor root에 붙이면 같다.
- **속성**(ROCKS_PROPERTY, 기본은 UE 생성자):
  - smart link: `linkRelativeStart`(70, 0, 0), `linkRelativeEnd`(−70, 0, 0), `linkDirection`(BothWays), `enabledArea`(비면 Default), `disabledArea`(비면 Null), `supportedAgents`(agent bit 마스크 `uint32` — `NavLink`와 같다, 기본 전부), `linkEnabled`(참)
  - 장애물: `createBoxObstacle`(거짓), `obstacleOffset`(0), `obstacleExtent`(50, 50, 50), `obstacleArea`(비면 Null)
  - 알림: `notifyWhenEnabled`·`notifyWhenDisabled`(거짓), `broadcastRadius`(0), `broadcastInterval`(0 — 한 번), `broadcastChannel`(Pawn)
  - `auxiliaryId`(Guid, 편집 불가 저장 값 — 비어 있으면 등록 때 객체 이름의 결정적 hash(`DeriveGuid`)로 정한다. 저장하지 않은 레벨·prefab template도 실행마다 같다. 이름 없는 실행 중 컴포넌트만 무작위다. UE `AuxiliaryCustomLinkId` = 경로 이름 hash)
  - 실행 값 `linkId_`(저장하지 않음 — 깨어날 때 `Derive(auxiliaryId, Actor Entity ID)`, 충돌 때 등록이 바꾼다)
- **관여**: `SetNavigationRelevancy(bool)`(UE `UNavRelevantComponent`). 끄면 link를 내지 않는다(등록은 남는다 — 경로 추종 hook은 그대로).
- **함수**(UE 같은 이름):
  - `SetLinkData(start, end, direction)` — DataChanged
  - `SetEnabledArea(name)`·`SetDisabledArea(name)` — 관여 중이고 지금 쓰는 쪽이면 `UpdateCustomLink`(UE `IsNavigationRelevant() && …`)
  - `SetSupportedAgents`, `AddNavigationObstacle(area, extent, offset)`·`ClearNavigationObstacle()` — DataChanged
  - `SetEnabled(bool)`: 바뀌면 `UpdateCustomLink`, 알림 예약을 지우고 해당 표지면 `BroadcastStateChange`, DataChanged(UE `RefreshNavigationModifiers`)
  - `IsEnabled`, `HasMovingAgents`, `StartPoint`·`EndPoint`(월드), `LinkAreaName()`(켬·끔 쪽)
  - `SetMoveReachedLink(delegate)`(UE `FOnMoveReachedLink` — `(NavLinkCustomComponent&, ObjectHandle pathFollowing, const Vec3d& destination)`)
  - `SetBroadcastData(radius, channel, interval)`, `SendBroadcastWhenEnabled`·`SendBroadcastWhenDisabled`, `SetBroadcastFilter(delegate)`(UE `FBroadcastFilter` — `(NavLinkCustomComponent&, Array<ObjectHandle>& agents)`)
- **`INavLinkCustom` 구현**(UE 그대로):
  - `OnLinkMoveStarted`: 움직이는 agent 목록에 넣고, delegate가 있으면 부른 뒤 참, 없으면 거짓
  - `OnLinkMoveFinished`: 목록에서 뺀다
  - `HasMovingAgents`: 목록에 살아 있는 agent가 있는지
  - 주의(UE와 같음): delegate가 없으면 agent를 목록에 넣고 거짓을 돌려준다. 경로 추종은 link를 비우므로 `OnLinkMoveFinished`가 오지 않고 `HasMovingAgents`는 그 agent가 사는 동안 참이다.
- **수명**(구현은 등록 hook `OnRegister`·`OnUnregister` — UE와 같다): 등록 때 id를 정하고(위) navigation에 `RegisterCustomLink`. 성공하면 표지를 두고, 잠들 때 표지가 있을 때만 `UnregisterCustomLink`(Navigation 6.11절 ND46 — 실패한 등록은 해제하지 않는다). navigation이 없으면 Info 뒤 hook만 동작한다.
- **알림**(UE `BroadcastStateChange`·`CollectNearbyAgents`):
  - `broadcastRadius`가 작으면(1e-4 미만) 아무도 모으지 않는다.
  - 시작·끝 거리²가 (반경 × 0.25)²보다 크면 두 끝에서, 아니면 중점에서 반경 구 겹침 질의를 `broadcastChannel`로 한다(주인 Actor 무시).
  - 겹친 Actor의 `PathFollowingAgent()`를 목록에 모은다(Pawn이면 자기 것, 없으면 Controller의 것 — UE는 Pawn만 보고 Controller의 것만 모은다, 10.11절 차이 7, AID62). 겹치기 둘에서 같은 agent는 두 번 들어간다(UE 그대로).
  - filter delegate를 부른다. 간격이 0보다 크면 Tick으로 다시 부른다. UE World timer 자리이고, Rocks World에는 timer가 없다 — 10.11절 차이 4.
  - Tick은 간격 대기 중에만 켠다.

### 10.5 `NavLinkProxy` smart link(AI6a)

NV6a의 `NavLinkProxy`에 UE smart link 몫을 더한다.

- subobject `smartLinkComp`(`NavLinkCustomComponent`, root에 붙음)와 `smartLinkIsRelevant`(Edit, 거짓 — UE `bSmartLinkIsRelevant`).
  - 시작할 때(UE `PostRegisterAllComponents`) component 관여를 이 값으로 둔다.
  - component의 `SetMoveReachedLink`에 `NotifySmartLinkReached`를 건다(UE 생성자).
- `NotifySmartLinkReached`: 경로 추종의 `MovingActor()`(Controller 주인이면 그 Pawn)를 agent로 `onSmartLinkReached(agent, destination)`을 알린다(UE `OnSmartLinkReached` — Rocks `MulticastDelegate`).
- `ResumePathFollowing(ObjectHandle agent)`: `agent.PathFollowingAgent()`(Pawn이면 Controller의 것)의 `FinishUsingCustomLink(smartLinkComp)`(UE 그대로 — AID62).
- `IsSmartLinkEnabled`·`SetSmartLinkEnabled`·`HasMovingAgents`는 component에 넘긴다.
- UE `ReceiveSmartLinkReached`(Blueprint 사건)는 AI7d가 Sparks 재정의로 연다(14.15절).

### 10.6 경로 추종·crowd 연동(AI6a)

Gameplay `PathFollowingComponent`(39장)에 UE 몫을 더한다.

- **상태**:
  - `currentCustomLink_`(ObjectHandle, UE `CurrentCustomLinkOb` — 사용자 이동 중인 link)
  - `moveSegmentCustomLink_`·`moveSegmentUsesCustomReach_`(UE 도착 조건 캐시)
- **`SetMoveSegment`**(UE `SetMoveSegment` 끝 부분):
  - 다음 점 `PathPt1`은 같은 점 건너뛰기(끝 번호 +1) **앞의** 점이다(UE PFC:930). 그 점이 smart link면 `CustomLink(id)`를 찾아 캐시하고 `IsLinkUsingCustomReachCondition`을 묻는다. 못 찾으면 캐시를 비운다.
  - 시작 점(`PathPt0`)이 smart link면 `StartUsingCustomLink(CustomLink(id), segmentEnd)`. 찾지 못한 null도 넘긴다 — 이전 link를 강제로 끝낸다(UE PFC:959–963).
- **도착 판정**(UE `HasReachedCurrentTarget`): 캐시가 사용자 조건이면 `HasReachedLinkStart(this, current, linkStart, linkEnd)`가 판정한다. `linkStart`는 건너뛰기 **뒤의** 끝 번호 점, `linkEnd`는 그다음 점이다(UE PFC:1278).
  - link 끝 점이 없으면 Error `Navigation link {Id} has a start but no end; the custom reach condition was skipped` 뒤 기본 판정이다(UE `UE_LOGF Error`).
- **새 요청 시작 점이 smart link**이면 처리기가 `RequestMove` 안에서 새 요청·중단을 할 수 있다 — `SetMoveSegment` 뒤 요청 id를 다시 보고 바뀌었으면 옛 요청 뒤처리(관찰·목표 관찰)를 하지 않는다.
- **`StartUsingCustomLink(link, destination)`**(UE):
  - 이전 link가 있으면 Info `Force finish custom move using navlink #{Slot}` 뒤 `OnLinkMoveFinished`.
  - 새 link를 두고 `OnLinkMoveStarted`가 거짓이면 다시 비운다. Info로 사용자 이동인지 알림인지 적는다.
- **`FinishUsingCustomLink(link)`**: 지금 link와 같을 때만 `OnLinkMoveFinished` 뒤 비운다.
- **`OnPathFinished`**: 지금 link가 있으면 `OnLinkMoveFinished` 뒤 비운다(UE 처음 부분).
- **주의 — 사용자 이동 중 속도**: UE 경로 추종은 사용자 이동 중에도 속도를 따로 멈추지 않는다(interface 주석과 달리 코드는 알림만 한다). Rocks도 같다 — 멈추려면 link 처리기가 `PauseMove`를 부른다.
- **crowd**(UE `CrowdManager::UpdateAgentPaths`): link 애니메이션이 막 시작했으면(`t == 0`) 그 다각형의 `CustomLinkIdOf`로 smart link를 찾는다.
  - 있으면 `setAgentWaiting`·`resetAgentVelocity`(Rocks Detour는 `Rocks.patch`로 이미 있다 — `DetourCrowd.h`, `PauseAgent`가 쓴다) 뒤 crowd 경로 추종 agent의 `StartUsingCustomLink(link, 끝 점)`을 부른다.
  - World `INavCrowdAgent`에 `OnCrowdCustomLinkStarted(ObjectHandle link, const Vec3d& end) → bool` hook을 더한다(기본 거짓 — 맡지 않으면 crowd가 기다리지 않는다, Navigation 6.11.4절 58). crowd 경로 추종(CM16)이 덮어 사용자 이동이면 참을 돌려준다.
- **link 끝**: 사용자 이동을 끝낸 쪽이 `FinishUsingCustomLink`를 부른다(`NavLinkProxy::ResumePathFollowing` 등).
  - crowd: World `NavCrowd::OnAgentFinishedCustomLink(NavCrowdAgentId)`(→ `setAgentBackOnLink`, OFFMESH 상태로 되돌림 — UE `CrowdManager::OnAgentFinishedCustomLink`)를 더한다. crowd 경로 추종의 `FinishUsingCustomLink`는 이전 link가 있다가 없어지면 그것을 부른다(UE `UCrowdFollowingComponent::FinishUsingCustomLink`의 `bPrevCustomLink && !bCurrentCustomLink`).
  - 주의(UE와 같음): 알림만 하는 link(`OnLinkMoveStarted` 거짓)에서는 crowd agent가 WAITING에 남는다 — 처리기가 `FinishUsingCustomLink`를 불러야 한다.

### 10.7 `AvoidanceManager`(AI6b)

UE `UAvoidanceManager`. World가 가진다. UE는 `UWorld::GetAvoidanceManager`이고, Rocks는 World subsystem 자리에 기본으로 만든다(AID60 — `World::AvoidanceManager()`).

- **설정**(AI 설정이 아니라 World 설정 struct `AvoidanceSettings` — Engine 갈래 `Avoidance` 절, UE `config=Engine`):
  - `defaultTimeToLive` 1.5, `lockTimeAfterAvoid` 0.2, `lockTimeAfterClean` 0.001
  - `deltaTimeToPredict` 0.5, `artificialRadiusExpansion` 1.5, `heightCheckMargin` 10
  - manager 값 `autoPurgeOutdatedObjects`(참 — UE `bAutoPurgeOutdatedObjects`). 거짓이면 묵은 자료 정리를 하지 않고 해제는 `RemoveAvoidanceObject`로만 한다.
- **`NavAvoidanceData`**(UE `FNavAvoidanceData`):
  - 필드: `center`, `velocity`(z는 0), `remainingTimeToLive`, `radius`(× 확장), `halfHeight`, `weight`(0–1로 자름), `overrideWeightTime`, `groupMask`, `groupsToAvoid`, `groupsToIgnore`, `testRadius2D`
  - `Init(manager, …)`: 기본값은 UE(weight 0.5, 그룹 1, 피할 그룹 전부, 무시 0, 시험 반경 500)
  - `ShouldBeIgnored`(TTL ≤ 0), `ShouldIgnoreGroup`
- **id 관리**:
  - `NewAvoidanceUid()`: 표 크기, 재사용 풀이 있으면 그 끝
  - `RegisterMovementComponent(ObjectHandle, weight)`: 회피 대상 interface(10.8절)가 아니면 거짓. id·weight를 대상에 쓰고 첫 자료를 넣는다.
  - `RemoveAvoidanceObject(uid)`: TTL 0, 풀에 넣는다(중복 없이)
  - 묵은 자료 정리(UE `RemoveOutdatedObjects`): TTL 절반 주기로 TTL > 절반이면 절반을 빼고, 아니면 TTL 0·풀에 넣는다. 활성 자료가 있는 동안만 다시 예약한다. Rocks는 World Tick 단계(PrePhysics 앞)에서 시각을 보고 부른다(timer 자리).
- **`UpdateRvo(uid, data)`**: 있으면 `overrideWeightTime`만 지키고 덮는다, 없으면 넣는다.
- **`OverrideToMaxWeight(uid, duration)`**: `overrideWeightTime = World 시각 + duration`.
- **`AvoidanceVelocity(data, deltaTime, ignoreUid = 없음)`**(UE `GetAvoidanceVelocity_Internal` 그대로):
  - 시스템 꺼짐·`deltaTime ≤ 0`·속도 2D < 0.01이면 원래 속도
  - 다른 자료마다 거른다: 자기 id, 만료, 그룹, 2D 거리 > 시험 반경, 높이 차 > 두 halfHeight + 여유, 멀어지는 쪽(`(v·dt)·(B−A) ≤ 0`)
  - 남은 것으로 속도 원뿔(평면 둘)을 만든다. 상대가 max weight가 아니고 다가오면 RVO(가중 평균 속도), 아니면 VO
  - 원뿔에 하나도 막히지 않으면 원래 속도
  - 막히면 edge 제공자의 edge를 모으고, 좌우 23°·40°·55°·85° 여덟 방향을 점수(앞 성분 × 길이²)로 고른다(`AvoidCones` 재귀 — 고른 원뿔은 뒤로 보낸다, edge를 가로지르면 건너뜀)
  - `/ deltaTime`로 되돌린다
- **edge 제공자**(UE `INavEdgeProviderInterface`): `SetNavEdgeProvider(ObjectHandle)`. 기본 제공자는 없다(UE도 거는 코드가 없다). `INavEdgeProvider::Edges(center, range, Array<NavEdgeSegment>&) → bool`.
- **켜고 끄기**: 실효 = CVar `ai.avoidance.enabled`(전역, 기본 참 — UE `AvoidanceSystemToggle` 명령 자리) && manager 값 `SetSystemActive(bool)`(기본 참). UE는 정적 표지 하나다(10.11절 차이 6).

### 10.8 회피 대상 interface(AI6b)

`IRvoAvoidance`(World, ROCKS_INTERFACE NativeOnly — UE `IRVOAvoidanceInterface`).

- 설정: `SetRvoAvoidanceUid(int32)`, `SetRvoAvoidanceWeight(float)`
- 읽기: `RvoAvoidanceUid()`, `RvoAvoidanceWeight()`, `RvoAvoidanceOrigin()`, `RvoAvoidanceRadius()`, `RvoAvoidanceHeight()`, `RvoAvoidanceConsiderationRadius()`, `VelocityForRvoConsideration()`
- 그룹: `AvoidanceGroupMask()`, `GroupsToAvoidMask()`, `GroupsToIgnoreMask()`

`NavAvoidanceMask`(UE `FNavAvoidanceMask` — 그룹 32개 bit)는 World 값 struct다(편집은 bit 표지 32개가 아니라 `uint32` bit 집합 — EditorMetadata bitmask 표시).

### 10.9 `CharacterMovementComponent` 연동(AI6b)

Gameplay CMC에 UE RVO 몫을 더한다. CMC가 `IRvoAvoidance`를 구현한다.

- **속성**(UE 기본):
  - `useRvoAvoidance`(거짓), `useRvoPostProcess`(거짓), `avoidanceConsiderationRadius`(500), `avoidanceWeight`(0.5)
  - `avoidanceGroup`(그룹 0), `groupsToAvoid`(전부), `groupsToIgnore`(없음)
  - 실행 값: `avoidanceUid`, `avoidanceLockVelocity`, `avoidanceLockTimer`, `wasAvoidanceUpdated`
- **등록**: 이동 대상 component가 정해질 때(UE `SetUpdatedComponent`) 켜져 있으면 `RegisterMovementComponent`. `SetAvoidanceEnabled(bool)`(UE CMC:11750): 바뀌면 id를 0으로 두고 켜면 등록, 끄면 manager가 자동 정리가 아닐 때만 `RemoveAvoidanceObject(옛 id)`(자동 정리면 TTL 동안 남는다 — UE 그대로).
- **Tick**(UE 순서):
  - 맨 앞(이동 전): `avoidanceLockTimer -= dt`(UE CMC:1729)
  - 이동(걷기·`CalcVelocity` 안의 `CalcAvoidanceVelocity`)
  - 맨 끝(이동 뒤): 켜져 있으면 `UpdateDefaultAvoidance`(이번 frame에 갱신하지 않았으면 `UpdateRvo` 뒤 clean 잠금, 표지 내림 — UE CMC:1798). 이동 앞에 두면 이번 frame 계산 전에 clean 잠금이 걸려 낡은 잠금 속도를 쓴다.
- **`CalcAvoidanceVelocity(dt)`**: UE `CalcVelocity` 끝(요청 가속 적용 뒤), 켜져 있을 때.
  - weight ≥ 1·manager 없음·Character 아님이면 무동작.
  - 속도가 0이 아니고 땅 위(`IsMovingOnGround`)이며 capsule이 있을 때만 한다.
  - 잠금 중이면 잠금 속도. 아니면 manager 회피 속도 — 시간 인자는 frame dt가 아니라 `deltaTimeToPredict`다(UE `GetAvoidanceVelocityForComponent` → `GetAvoidanceVelocityIgnoringUID(…, DeltaTimeToPredict, UID)`). `useRvoPostProcess`면 virtual `PostProcessAvoidanceVelocity`.
  - 바뀌었으면 그 속도로 `lockTimeAfterAvoid` 잠금, 아니면 `lockTimeAfterClean` 잠금(잠금은 `OverrideToMaxWeight`·잠금 속도·타이머).
  - 그 뒤 `UpdateRvo`·갱신 표지를 켠다.
  - 네트워크 역할 검사(UE `ROLE_Authority`·client에서 끔)는 CR28 때다.
- **interface 값**: 원점 = 발 위치, 반경·높이 = capsule 반경·halfHeight, 속도 = `Velocity`.

### 10.10 결정

| 번호 | 결정 | 까닭 |
|---|---|---|
| AID58 | smart link 경로 추종 접점(`INavLinkCustom`·`NavLinkId`·경로 점 link id·`CustomLink`)은 World에 둔다. link 모양·area는 Navigation `NavLinkCustomComponent`만 낸다 | Gameplay는 Navigation을 모른다(ERD122). UE interface의 모양 함수는 구현이 component 하나뿐이다 |
| AID59 | link id는 32비트이고 저장한 `auxiliaryId`와 Actor의 World Entity ID로 정한다. 등록이 충돌을 새 id + tile 다시 짓기로 바꾼다 | Detour 원본 `userId`가 32비트다. 레벨 인스턴스·prefab 배치마다 다른 id(UE `AuxiliaryId + ActorInstanceGuid`) |
| AID60 | `AvoidanceManager`는 World가 기본으로 가지고 설정은 Engine 갈래 `Avoidance` 절이다 | UE `UWorld::AvoidanceManager`(config=Engine). AI 설정이 아니다(CMC가 쓴다) |
| AID61 | 질의 주인마다의 link 허락(`IsLinkPathfindingAllowed`)은 들이지 않는다. 주인 없는 smart link는 tile을 붙일 때·해제 때 Null로 칠한다 | Rocks 경로 질의는 worker에서 돈다(비동기) — 게임 객체를 부를 수 없다. UE 기본 구현도 늘 참이다 |
| AID62 | Navigation(smart link·`NavLinkProxy`)은 Gameplay를 모르므로 경로 추종 찾기는 World `Actor::PathFollowingAgent()`(Pawn·Controller가 덮음)와 `PathFollowingAgentComponent::MovingActor`·`FinishUsingCustomLink` virtual로 한다 | UE는 `ANavLinkProxy`가 AIModule이라 Controller·Pawn을 직접 쓴다. Rocks `NavLinkProxy`는 NV6a에서 Navigation에 있다 |

### 10.11 UE와 다른 점

1. 질의 주인마다의 link 허락이 없다(AID61). 주인 없는 smart link는 tile을 붙일 때·해제 때 Null로 칠한다(UE는 질의마다 거른다 — 결과가 같다).
2. link id가 32비트다(AID59). UE 5.3+는 Detour를 고친 64비트 hash다. 따로 구운 레벨 사이에서도 hash 충돌이 날 수 있고, 다시 짓지 않는 navmesh에서는 등록이 고칠 수 없다(Warning).
3. `NavLinkCustomComponent`는 Primitive 파생이고 점이 component 공간이다(UE는 주인 Actor 공간).
4. 알림 간격 반복은 component Tick이다(UE World timer).
5. smart link를 받는 `NavLinkProxy`가 Navigation 모듈이라 Controller·Pawn을 World virtual로 찾는다(AID62 — 결과는 UE와 같다).
6. 회피 켜고 끄기는 전역 CVar와 manager 값의 논리곱이다(UE 정적 `bSystemActive` 하나). 디버그 그리기·명령이 없다.
7. 알림 대상은 겹친 Actor의 `PathFollowingAgent()`다 — Pawn이 아닌 Actor와 Pawn 자기 경로 추종도 든다(UE는 Pawn의 Controller 것만).
8. crowd가 맡지 않은 smart link에서 기다리지 않는다(Navigation 6.11.4절 58). 레벨 인스턴스의 구운 smart link는 닫힌 채다(59 — UE와 같은 한계).

### 10.12 시험

- **AI6a**
  - `NavCustomLink_RegisterAndArea`: 등록, area 바꾸기가 다시 짓지 않고 경로를 막고 연다(Null ↔ Default), 모르는 area는 그대로(Warning), 해제 뒤 Null, 주인 없이 올라온 tile은 막힘, 끈 뒤 올라온 tile은 끈 상태, 충돌 id가 새 id로 바뀌고 다시 지은 tile·경로 점에 반영(Warning), 같은 레벨 두 번 편입·prefab 두 배치의 id가 다름.
  - `NavCustomLink_PathPointIds`: 경로의 link 시작 점 `customLinkId`, 보통 link는 0.
  - `NavLinkCustomComponent_Properties`: 기본값, SetLinkData·장애물(상자 area가 다각형을 지움)·관여 끄기.
  - `NavLinkCustomComponent_Broadcast`: 반경 0 무동작, 두 끝·중점 겹침, filter delegate 목록, 간격 반복과 끄기.
  - `PathFollowing_CustomLinkMove`: 경로 추종이 link 시작에서 `OnLinkMoveStarted`(delegate 없으면 알림만), 사용자 이동이면 `ResumePathFollowing`까지 지금 link, 경로 끝·새 link·찾지 못한(null) link가 강제로 끝냄, 사용자 도착 조건(같은 점 건너뛰기 때 캐시 점과 `linkStart`), link 끝 점 없음 Error.
  - `NavLinkProxy_SmartLink`: 관여 표지, `onSmartLinkReached` agent는 Pawn, `ResumePathFollowing`, 켜고 끄기.
  - `NavCrowd_CustomLink`: crowd agent가 smart link 애니메이션 시작에서 기다림·속도 0·`OnCrowdCustomLinkStarted`, `OnAgentFinishedCustomLink` 뒤 OFFMESH로 돌아가 끝점에 닿음.
- **AI6b**
  - `Avoidance_ManagerIds`: id 풀·TTL 정리 주기·`RemoveAvoidanceObject`·`OverrideToMaxWeight` 보존.
  - `Avoidance_VelocityCones`: 막힘 없음은 그대로, 마주 오는 상대는 옆으로 — RVO 가중식과 VO(max weight) 값이 다른 golden, 멀어지는 상대 무시, 겹친 상대(`TowardB` 0) 건너뜀, 장애물 둘 이상의 `AvoidCones` 재귀, 그룹·높이·시험 반경 거르기, edge 제공자가 막는 방향 건너뜀, CVar·manager 꺼짐.
  - `CharacterMovement_RvoAvoidance`: 마주 걷는 두 Character가 비켜 지나감(충돌 없이), 잠금 시간, 회피 없는 frame 뒤 방향을 바꾸면 다음 frame 속도가 새 방향(Tick 끝 `UpdateDefaultAvoidance`), 시간 인자 `deltaTimeToPredict`, 공중에선 안 함, `SetAvoidanceEnabled`(자동 정리면 TTL 동안 남음), weight 1 무동작.

### 10.13 AI6b 구현 반영(개정 40)

- **관리자 자리**: `AvoidanceManager`(`World/Navigation/AvoidanceManager.h`)는 World Subsystem이고 World 모듈이 Subsystem catalog에 올린다(`LineBatchSubsystem`과 같다 — 모듈 catalog를 받는 Game World는 기본으로 갖는다, 시험·도구 World는 목록에 넣는다). `World::AvoidanceManager()` 대신 `world.GetSubsystem<AvoidanceManager>()`이고 없으면 캐릭터 회피는 무동작이다(UE 관리자 없음과 같다). AID60의 "World가 기본으로 가진다"를 이렇게 이룬다.
- **설정·CVar**: `AvoidanceSettings`(Engine 갈래 `Avoidance`, Validate — 비유한·음수 거부)와 CVar `ai.avoidance.enabled`를 World 모듈 `RegisterSettings`가 올린다. CVar 이름 영역 `ai`는 기본 표에 없어 `RegisterConsoleRegion("ai")`로 더한다(EngineAssets `asset`과 같은 방식). CVar는 그 World 범위 값(`Get(world.CVarScope())`)이고, 설정 문맥이 없는 World(시험·도구)는 CVar가 없어 기본값(켬)이다. 실행 중 설정은 `SetSettings`(UE 속성 대입 자리)다.
- **자료 차례**: UE `TMap<int32, FNavAvoidanceData>`는 키를 지우지 않아 넣은 차례가 계산 차례다 — Rocks는 넣은 차례 배열이고 id가 자리 번호와 같으면 바로 찾는다(원뿔 차례가 `AvoidCones` 결과를 정하므로 차례를 지킨다).
- **정리 시계**: UE timer 대신 Subsystem `OnTick`(LateUpdate TickableSubsystems — 일시정지 중 멈춤)이 World 게임 시각이 예약 시각을 넘었는지 본다. 시각은 `Clock().GameTimeSeconds()`(UE `TimeSeconds`)다 — `OverrideToMaxWeight`와 RVO 판정도 같은 시각이다.
- **그룹**: `NavAvoidanceMask`는 Flags enum(그룹 32개 bit — EditorMetadata 2장 체크 목록)이다. 10.8절의 "World 값 struct"를 Flags enum으로 바꿨다(UE bool 32개와 같은 편집, `uint32` 하나).
- **캐릭터 이동**: 회피 속성 일곱은 `CharacterMovementSettings`에 든다(UE 이름·기본값, 범주 "Character Movement: Avoidance"). `SetSettings`로 `useRvoAvoidance`를 바꾸면 `SetAvoidanceEnabled`를 거친다(등록·해제). 회피 몫은 `CharacterMovementAvoidance.cpp`다.
- **들이지 않은 것**: 부딪힌 Pawn 알림의 잠금 풀기(UE `NotifyBumpedPawn` — Rocks 캐릭터 이동에 그 알림이 아직 없다, 생기면 `avoidanceLockTimer_ = 0`), 네트워크 역할 검사(CR28).
- **시험**: `Avoidance_ManagerIds`, `Avoidance_VelocityCones`(손계산 golden — 정지 상대 −40°, RVO 상대 무게 0 −23°, max weight −55°, 오른쪽 둘째 상대로 재귀 +40°, 경계 선분 +40°), `CharacterMovement_RvoAvoidance`(마주 걷기 통과·잠금, 회피 없음·무게 1·짧은 예측은 막힘, 끄기와 자동 정리). 시험 fixture `AvoidanceAgentFixture`·`EdgeProviderFixture`(WorldTestFixtures).
- **미룸(시험)**: CVar 끄기(설정 문맥 World), 공중에서 회피 안 함, 회피 없는 frame 뒤 방향 바꾸기. 원뿔의 "겹친 상대(TowardB 0)" 갈래는 속도 z가 0이라 앞선 멀어짐 거르기에서 이미 빠져 닿지 않는다(UE도 같다).

### 10.14 AI6b 리뷰 반영(개정 41)

- **등록 표지**(Rocks 개선): 캐릭터 이동은 관리자가 id를 넣었을 때만 등록된 것으로 보고, 등록 전에는 자료 갱신·max weight를 하지 않는다(UE는 기본 id 0이라 등록 전 캐릭터가 남의 0번 자료를 덮는다). 켜져 있는데 등록되지 않았으면 갱신 대상이 있을 때 회피 계산·기본 갱신이 등록한다(원점 없는 자료를 넣지 않는다). 관리자가 없는 World에서 회피를 켜면 component마다 Warning 한 번이다.
- **다시 등록**(Rocks 개선): 갱신 대상을 다시 정하면 옛 id 자료를 지운 뒤 등록한다(UE는 옛 자료가 수명 동안 유령으로 남아 다른 캐릭터가 그 자리를 피한다). 지운 id는 풀에서 바로 되받는다.
- **주의(UE와 같음)**: Tick이 꺼진 캐릭터는 자료를 갱신하지 않아 정리가 만료시키고 id를 풀에 넣는다. 다른 캐릭터가 그 id를 받은 뒤 원래 캐릭터가 Tick을 재개하면 한 자료를 나눠 쓴다.
- **시험 보강**: 여덟 방향이 모두 원뿔에 걸려 잘린 점이 답인 golden(가까이 앞서 멀어지는 상대 — −85°가 0.5219배로 잘린 (4.5485, −51.9898), `AvoidCones` 가중 판별), 잠금 중 속도가 잠금 속도로 유지됨, 서로 피할 그룹이 아니면 막힘, 다시 등록 뒤 살아 있는 자료 수 그대로.
- **미룸(시험)**: 10.13절에 더해 원뿔 둘을 거치는 잘림 재귀와 swap이 다음 후보를 바꾸는 경우, `useRvoPostProcess` hook(캐릭터 이동 파생 시험 타입이 필요), 관리자 없음 Warning.

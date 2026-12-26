# 엔진 런타임 — 42. AI·내비 컴포넌트(CM16)

[목차](README.ko.md)

## 42. AI·내비 컴포넌트(CM16)

[컴포넌트 도입](../ComponentCatalog/08-OutsideFolder.ko.md) 8.5절 CM16 묶음의 상세다. 선행 CR30(내비게이션)·CR39(AI 컨트롤러)·CR31(AI 런타임)은 끝났다. 구조와 기본값은 UE 5.8 `NavigationSystem/Private/{NavRelevantComponent,NavModifierComponent,SplineNavModifierComponent,NavigationInvokerComponent}.cpp`, `AIModule/Private/Navigation/CrowdFollowingComponent.cpp`를 따른다.

### 42.1 나눔

| 단계 | 내용 | 선행 |
|---|---|---|
| CM16a1 | `NavigationInvokerComponent`(42.3절) | NV4c invoker 표 |
| CM16a2a | `NavRelevantComponent`·`NavModifierComponent`(42.4.1·42.4.2절), Navigation 2.7절(비Primitive 요소·`includeAgentHeight`), World `SceneComponent::transformUpdated` | NV4 dynamic 갱신 |
| CM16a2b | `SplineNavModifierComponent`(42.4.3절), Core `CubicBezierTessellate`, World `SplineComponent` 값 바뀜 통지 | CM16a2a, CM5 `SplineComponent` |
| CM16b | `CrowdFollowingComponent`(42.5절 — 상세는 착수 전에) | NV crowd(`NavCrowdManager`·World `INavCrowdAgent`), CR39 경로 추종 |
| CM16c | 디버그 그리기. navmesh([내비게이션 9장](../Navigation/09-DebugDrawing.ko.md) NV8), 게임플레이 디버거([GameplayDebugger](../GameplayDebugger/README.ko.md)), `EqsDrawComponent`([AI 런타임](../AiRuntime/README.ko.md) 16장)는 끝났다. 남은 것은 시험용 Actor와 링크 정의([내비게이션 10장](../Navigation/10-TestActorLinkDrawing.ko.md) NV10)다 | CR23(렌더 RS13 — 끝) |

이미 있는 컴포넌트는 CM16에서 확인만 한다(42.2절).

### 42.2 이미 있는 컴포넌트

| UE | Rocks | 자리 |
|---|---|---|
| `UBrainComponent` | `BrainComponent` | Gameplay — ER 39.3절 |
| `UBehaviorTreeComponent`·`UBlackboardComponent` | 같은 이름 | Ai — AiRuntime 2·4장 |
| `UAIPerceptionComponent`·`UAIPerceptionStimuliSourceComponent` | `AiPerceptionComponent`·`AiPerceptionStimuliSourceComponent` | Ai — AiRuntime 9장 |
| `UPathFollowingComponent` | `PathFollowingComponent` | Gameplay — ER 39.4절 |
| `UGameplayTasksComponent` | 같은 이름 | GameplayTasks — AiRuntime 7장 |
| `UNavLinkComponent`·`UNavLinkCustomComponent` | 같은 이름 | Navigation — Navigation 6장·AiRuntime 10장 |

### 42.3 `NavigationInvokerComponent`(CM16a1)

`Navigation` 모듈 `Navigation/NavigationInvokerComponent.h`(UE `UNavigationInvokerComponent`). 켜져 있는 동안 주인 Actor를 navigation invoker로 등록한다(Navigation 4.10절 NV4c — 활성 tile 모드면 그 둘레 tile을 짓는다).

| 필드 | 기본 | UE |
|---|---|---|
| `tileGenerationRadius`(float, cm, Min 0.1, Max 6400000) | 3000 | `TileGenerationRadius` |
| `tileRemovalRadius`(float, cm, Min 0.1, Max 6400000) | 5000 | `TileRemovalRadius` |
| `supportedAgents`(uint32 bit 마스크 — bit i가 설정 agent i) | `NavInvokerAllAgents` | `SupportedAgents` |

- UE `Priority`(실험)는 없다(Navigation 4.4절 차이 23).
- **활성**: UE `bAutoActivate`·`Activate`·`Deactivate`는 Rocks `enabled`다(ER 23장). `OnEnable`이 주인 Actor를 `NavigationWorldSubsystem::RegisterNavigationInvoker(owner, {생성 반경, 제거 반경, agent})`로 등록하고 `OnDisable`이 `UnregisterNavigationInvoker(owner)`다. 등록 오류는 subsystem이 Warning을 남긴다(반경·Actor 검사). World에 navigation subsystem이 없으면 Game·Tryout World일 때만 Warning `NavigationInvokerComponent has no navigation system to register with (World {World})`을 component마다 한 번 남긴다(UE는 조용히 아무것도 하지 않는다). Preview·Inactive World는 navigation이 원래 없어 조용하다.
- **`SetGenerationRadii(generation, removal) → Result<void>`**(UE): 반경이 유한한 0 이상 `NavInvokerMaxRadius` 이하가 아니면 Warning 뒤 값을 그대로 두고 InvalidArgument다(UE는 clamp — Navigation 4.4절 차이 23, 검사는 공용 `NavInvokerRadiusValid`). 맞으면 두 필드를 바꾸고, `OnEnable`의 등록이 성공해 `OnDisable` 전이면(`invokerRegistered_` — 꺼진 Actor·Editor World처럼 OnEnable이 오지 않은 동안 풀 쪽 없는 등록을 남기지 않는다) 다시 등록한다(같은 Actor 등록은 값을 바꾼다 — 다음 갱신부터). UE는 등록 때 반경을 복사해 두므로 다시 켜기 전까지 새 값이 쓰이지 않는다(차이 1).
- **navigation 다시 시작**: UE는 navigation init마다 다시 등록한다(`OnNavigationInitStart`). Rocks subsystem은 `OnWorldEndPlay`·`Deinitialize`에서만 표를 비우고 그 뒤 component는 다시 켜질 때 등록한다 — 따로 구독하지 않는다.
- 같은 Actor에 invoker component가 둘이면 Actor 하나로 등록되어 나중에 켜진 값이 이긴다(UE와 같다 — 표 열쇠가 Actor다). 하나를 끄면 Actor 등록이 풀린다(UE와 같다).
- 게터 `GenerationRadius()`·`RemovalRadius()`(UE `GetGenerationRadius`·`GetRemovalRadius`).

### 42.4 nav 관여 컴포넌트(CM16a2)

Navigation 몫은 [Navigation](../Navigation/02-Generation.ko.md) 2.7절(개정 87 — `ComponentModifier` 종류, subsystem 접점 `RegisterNavRelevant`·`UpdateNavRelevant`·`UnregisterNavRelevant`, Tick 처음 묶기, 주인 Primitive 따라가기, `includeAgentHeight`, World `SceneComponent::transformUpdated`)이다. 42.10절에 적은 개정 범위 넷 가운데 셋째(body 형상 읽기)는 이미 있는 `PrimitiveComponent::BuildBodyGeometry`(Navigation 수집과 같은 원소)로 덮는다.

#### 42.4.1 `NavRelevantComponent`(CM16a2a)

`Navigation/NavRelevantComponent.h`(UE `UNavRelevantComponent`) — `Component`를 잇는 기반이다. 직접 붙여도 navmesh에 내는 것이 없다(UE와 같다 — 기반 `GetNavigationData`가 비었다).

| 필드 | 기본 | UE |
|---|---|---|
| `navigationRelevant`(bool) | 참 | `bNavigationRelevant`(UE 생성자 참, `bCanEverAffectNavigation` 참은 고정이라 Rocks 필드 없음) |

- **수명**: `OnRegister`가 World의 `NavigationWorldSubsystem`에 `RegisterNavRelevant`, `OnUnregister`가 `UnregisterNavRelevant`다(UE `OnRegister`·`OnUnregister` — 활성 `enabled`와 무관, UE `NavModifierComponent`도 Activation을 숨긴다). Editor World도 등록한다(UE와 같다 — Editor World는 늘 `Dynamic`, Navigation 2.5절). subsystem이 없는 World(Preview·Inactive, navigation 없는 게임)는 조용하다(UE와 같다 — modifier만 있고 navmesh가 없는 것은 오류가 아니다).
- `SetNavigationRelevancy(bool)`(UE): 바뀌면 `RefreshNavigationModifiers`.
- `RefreshNavigationModifiers()`(UE): 등록 중이면 변환 구독을 지금 대상에 다시 맞추고 `UpdateNavRelevant`(UE `UpdateComponentData`). 등록 전·해제 뒤는 아무것도 하지 않는다(UE와 같다).
- virtual `AppendNavigationModifiers(const NavModifierCollectContext&, NavGeometry& out) const → Result<void>`(UE `GetNavigationData`): 기본은 낼 것 없음. 오류는 Navigation 2.7.1절 규칙(`NotFound`·`InvalidArgument`는 그 component를 빼고 Warning, `OutOfMemory`는 빌드 재시도).
- const virtual `FollowsChangeOf(ObjectHandle source) const → bool`: 주인 Primitive 통지·변환 사건(Navigation ND58·2.7.3절)을 따를지다(기본 참). 상태를 바꾸지 않는 판정만 한다 — 참이면 subsystem이 갱신 대기에 넣고 다시 모으기는 Tick 처음이다.
- virtual `TransformSource() const → ObjectHandle`: 변환 사건을 구독할 SceneComponent다(기본 없음). 등록 때, `RefreshNavigationModifiers` 때, Tick 처음 대기 처리 때 그 component의 `transformUpdated`를 구독한다(대상이 바뀌었으면 옛 구독을 푼다 — root 바꾸기는 다음 대기 처리에 맞춰진다. 일반 SceneComponent로 root만 바꾸고 다른 바뀜이 없으면 `RefreshNavigationModifiers`를 부른다). 사건이 오면 `FollowsChangeOf(사건 원천)`이 참일 때 `UpdateNavRelevant`(대기 넣기만 — Navigation 2.7.3절 구독자 계약)다. 해제 때 구독을 푼다. 재생성(ER 41.6절)은 구독 대상 handle을 다시 맞추고 구독을 다시 건다(AiController `claimedSubscription_`과 같은 방식).
- UE `bAttachToOwnersRoot`·`ForceNavigationRelevancy`·`GetNavigationParent`·`GetNavigationBounds`·`CalcAndCacheBounds`는 없다 — 요소는 component마다 따로이고 상자는 낸 modifier의 AABB다(Navigation 차이 26).

#### 42.4.2 `NavModifierComponent`(CM16a2a)

`Navigation/NavModifierComponent.h`(UE `UNavModifierComponent`) — `NavRelevantComponent`를 잇는다. 주인 Actor 둘레에 area modifier를 낸다.

| 필드 | 기본 | UE |
|---|---|---|
| `area`(Name — Navigation area 표 이름, 비면 Null) | 빈 이름(Null) | `AreaClass`(기본 `UNavArea_Null`) |
| `areaToReplace`(Name — 비면 바꾸기 없음) | 빈 이름 | `AreaClassToReplace`(기본 None) |
| `failsafeExtent`(Vec3d, cm, 성분 유한 ≥ 0) | (100, 100, 100) | `FailsafeExtent` |
| `includeAgentHeight`(bool) | 참 | `bIncludeAgentHeight`(config — Rocks는 component 값만) |

- UE `NavMeshResolution`(실험)은 없다(Navigation 차이 3 — 해상도별 tile 없음).
- `SetArea(Name)`·`SetAreaToReplace(Name)`(UE `SetAreaClass`·`SetAreaClassToReplace`): 바뀌면 `RefreshNavigationModifiers`. 다른 필드를 직접 고치면 `RefreshNavigationModifiers`를 부른다(UE와 같다 — 쓰기 hook 없음).
- `TransformSource`는 주인 root다(UE `CalcAndCacheBounds`가 root `TransformUpdated`를 구독 — root가 관여가 아닐 때를 위해).
- **모양**(UE `CalculateBounds`·`PopulateComponentBounds`): 주인 Actor의 component 차례로, 등록되고 `IsCollisionEnabled()`·`CanEverAffectNavigation()`인 Primitive마다 `BuildBodyGeometry` 원소 하나가 돌린 상자 하나다. 컴포넌트 월드 transform을 회전 q·위치 p·scale s, 원소 center c·rotation r이라 하면:
  - 상자 중심 = p + q · (s ⊙ c)(UE `ScaleTranslation` 뒤 부모 곱), 회전 = q · r.
  - 반크기(⊙ |s| — 크기는 절댓값, Navigation 장애물 수집과 같다): Sphere (R, R, R), Box `halfExtent`, Capsule (R, R, 원통 길이 max(0, 2 · (halfHeight − R)))(UE `(Radius, Radius, Length)` — 반높이가 아니라 원통 길이, UE 그대로), Cylinder(Rocks) (R, R, halfHeight).
  - Convex: 원소 공간 점(쿠킹 convex는 물리 표면 정점 — `ExtractBodyElementSurface`)의 AABB 중심 b·반크기 e. 상자 중심 = p + q · (s ⊙ (c + r · b)), 반크기 e ⊙ |s|, 회전 q · r(UE는 원소 위치를 빼먹는다 — 차이 7).
  - TriangleMesh·TaperedCapsule은 내지 않는다(UE `AggGeom` 순회에 없다).
  - 상자 하나는 `NavGeometry::AddBoxModifier(중심 0 ± 반크기, Transform(회전, 중심, 1), area, replace)` — Navigation 2.6절 규칙(회전이 90° 배수에서 1° 안이면 AABB, 아니면 8점 Convex). 각 modifier의 `includeAgentHeight`는 필드 값이다.
  - 원소가 하나도 없으면 failsafe 상자 하나: 주인 Actor 위치 ± `failsafeExtent`, 회전은 주인 Actor 회전(UE `GetActorQuat`). 주인이 없으면 낼 것 없음.
  - area·바꾸기는 `ResolveNavModifierAreas`(Navigation 2.7.1절)다 — 모르는 이름 `NotFound`, 바꾸기 Null·LowHeight `InvalidArgument`(그 component를 빼고 Warning), Default이고 바꾸기 없음이면 낼 것 없음. 비유한 transform·크기는 `InvalidArgument`.

#### 42.4.3 `SplineNavModifierComponent`(CM16a2b)

`Navigation/SplineNavModifierComponent.h`(UE `USplineNavModifierComponent`) — `NavModifierComponent`를 잇는다. spline을 감싼 관(tube)으로 area를 칠한다.

| 필드 | 기본 | UE |
|---|---|---|
| `updateNavDataOnSplineChange`(bool) | 참 | `bUpdateNavDataOnSplineChange` |
| `attachedSpline`(`WeakObjectRef<SplineComponent>` — 같은 주인의 spline, 비면 주인 root) | null | `AttachedSpline`(`FComponentReference` — 다른 Actor·property 이름·경로, 없으면 root — 차이 12) |
| `strokeWidth`(double, cm, Min 10) | 500 | `StrokeWidth` |
| `strokeHeight`(double, cm, Min 10) | 500 | `StrokeHeight` |
| `subdivisionLod`(`NavSplineSubdivisionLod` — Low·Medium·High·Ultra) | Medium | `SubdivisionLOD`(`ESubdivisionLOD`) |

- 분할 문턱(cm, UE `GetSubdivisionThreshold`): Low 500, Medium 250, High 100, Ultra 10.
- setter(값이 바뀌면 `RefreshNavigationModifiers`): `SetAttachedSpline(WeakObjectRef<SplineComponent>)`, `SetStrokeSize(width, height)`(비유한·10 미만이면 `InvalidArgument` — 값 그대로), `SetSubdivisionLod`, `SetUpdateNavDataOnSplineChange`. 필드를 직접 고치면 `RefreshNavigationModifiers`를 부른다. 저장된 stroke가 비유한·10 미만이면 수집이 `InvalidArgument`(component 수집 거부 Warning — Navigation 2.7.1절)다.
- `UpdateNavigationWithComponentData()`(UE): `RefreshNavigationModifiers`와 같다(UE는 편집기 빌드에서만 한다 — 차이 9).
- `TransformSource`는 찾은 spline이다(spline이 root이거나 그 자손이면 root 이동도 전해진다).
- **모양**(UE `GetNavigationData`·`SubdivideSpline`): spline을 찾지 못하면(참조가 null이고 root가 `SplineComponent`가 아님, 참조한 component가 죽었거나 주인이 다름) 낼 것 없음 + Warning `SplineNavModifierComponent #{Slot} found no spline component on its owner; it marks nothing`(수집 Warning 표 `Source` 칸 — component마다 다음 전체 빌드까지 한 번, 표가 없으면 매번. UE는 조용하다 — 차이 10). spline 월드 transform·점·접선이 비유한이거나 월드 scale X·Y가 0이면(모든 조각의 수평 hull이 퇴화한다) `InvalidArgument`(수집 거부 Warning — 42.15절)다. 점이 2개 미만이면 낼 것 없음(UE는 `Max(점 수, 2)`로 없는 점을 읽는다 — 차이 11).
  1. 분할(spline local 공간): 닫힌 loop면 (마지막 → 0) 구간부터, 열리면 (0 → 1)부터 차례로 구간 (a → b)마다 점 a 위치를 넣고 `CubicBezierTessellate(out, Pa, Pa + leave_a / 3, Pb − arrive_b / 3, Pb, 문턱)`(Hermite → Bezier, UE `HermiteToBezierFactor` 3). 점 유형(Linear 등)과 상관없이 저장한 접선을 쓴다(UE와 같다).
  2. 이웃 점 (i − 1, i)마다 관 조각 하나: 방향 d = Pi − Pi−1의 heading θ = atan2(d.y, d.x), 단면 사각형 (0, ±strokeWidth / 2, ±strokeHeight / 2)을 Z축으로 θ 돌린 4점을 두 끝에 놓은 8점 → `AddConvexModifier(8점, spline 월드 transform(scale 포함), area, replace)`. 길이 0 조각(UE는 구간 경계 점을 두 번 넣는다)은 건너뛴다. 수평 길이가 거의 0인 조각(수직 조각 — 합친 hull 점이 3개 미만)도 `AddConvexModifier`의 `InvalidArgument`를 받아 그 조각만 건너뛴다(입력 유한은 위에서 확인했으므로 이 오류는 퇴화 hull뿐이다). UE는 hull 3점 미만 modifier를 만들어 칠하지 않는다 — 결과가 같다. 할당 실패(`OutOfMemory`·`Overflow`)는 수집 실패다.
  3. `includeAgentHeight`는 쓰지 않고(UE와 같다 — 상속 필드지만 spline 조각에 넣지 않는다), failsafe 상자도 없다.
- **따라가기**: spline 변환(`transformUpdated`)과 spline 값 바뀜(World `SplineComponent`가 `UpdateSpline`·편집 뒤 처리 끝에 `NotifyNavigationDataChanged()`를 부른다 → 주인 따라가기)이 다시 모은다. `FollowsChangeOf(source)`는 찾은 spline에서 온 바뀜이면 `updateNavDataOnSplineChange`이고, spline을 찾지 못한 상태면 참(주인 바뀜으로 spline이 생겼을 수 있다), 그 밖의 주인 Primitive 바뀜은 거짓이다(관 모양은 spline에만 달렸다 — UE도 따르지 않는다, 42.15절). spline이 해제·파괴되면 찾은 spline이 달라져 따른다. 플래그가 거짓이면 `UpdateNavigationWithComponentData`와 설정 setter만 다시 모은다(플래그 거짓 중 나중에 생긴 spline은 따르지 않는다 — 차이 13). UE는 편집기 World Tick에서만 spline 판(version)·transform을 비교한다(차이 9).
- **Core**: `Core/Math/CubicBezier.h` `CubicBezierTessellate(Array<Vec3d>& out, p0, p1, p2, p3, double tolerance, int32 maxLevel = CubicBezierMaxTessellateLevel(6)) → Result<void>`(UE `UE::CubicBezier::Tessellate` — 첫 점은 넣지 않는다): 단계 ≥ maxLevel이면 p3, |p3 − p0|가 거의 0(성분 ≤ 1e-4 — UE `IsNearlyZero`)이면 p3, p1·p2의 p0–p3 직선까지 거리 제곱이 둘 다 tolerance² 미만이면 p3, 아니면 반으로 나눠(de Casteljau) 앞·뒤 차례로. 오류: 비유한 점·비유한 tolerance·음수 tolerance·maxLevel < 0·maxLevel > `CubicBezierTessellateLevelLimit`(20 — 재귀 깊이와 구간당 점 수 2^20 상한, UE는 상한이 없다)(`InvalidArgument`), 할당 실패(`OutOfMemory` — out은 부르기 전 크기). UE는 float 계산이고 Rocks는 double이다.

### 42.5 crowd 따라가기(CM16b)

`Gameplay/Ai/CrowdFollowingComponent.h`(UE `UCrowdFollowingComponent` — `AIModule/Private/Navigation/CrowdFollowingComponent.cpp`, 약어 `CFC:`)는 `PathFollowingComponent`(39.4절)와 World `INavCrowdAgent`(Navigation 7장)를 잇는다. crowd가 구간 따라가기·회피를 계산해 속도를 주고, 이 컴포넌트는 경로 통로를 조각(15 poly)으로 crowd에 넘기며 끝을 판정한다. crowd 시뮬레이션이 `Disabled`면 부모 경로 추종 그대로다.

#### 42.5.1 나눔

- CM16b1: `PathFollowingComponent` 이음새(42.5.2), World `IRvoAvoidance` 그룹 setter, Navigation `NavPathQuery::skipStringPulling`([Navigation](../Navigation/03-Queries.ko.md) 3.2절 개정 91).
- CM16b2: `CrowdFollowingComponent`(42.5.3–42.5.6).
- CM16b3: crowd AI 컨트롤러(UE `ADetourCrowdAIController` — 경로 추종 subobject 형을 crowd로 바꾼 AiController). Object subobject 형 바꾸기(UE `SetDefaultSubobjectClass` — [Prefab](../Prefab/07-Pf1ClassSubobjects.ko.md) 7장 후속)를 기다린다(ERD145). b2가 끝나도 AI 이동(`AiController::MoveTo`·BT `MoveTo`·`AiTaskMoveTo` — 모두 컨트롤러의 `pathFollowing`)은 crowd로 가지 않는다. b2의 쓰임은 직접 `RequestMove`(AI가 아닌 Pawn 이동·시험·도구)다: Pawn이 소유한 `CrowdFollowingComponent`는 UE처럼 소유 코드가 `Initialize`·`Cleanup`을 부른다(경로 추종은 소유가 Pawn이면 그 Pawn을 움직인다 — 39.4절, 컴포넌트 해제는 `Cleanup`을 부른다). AiController가 빙의한 Pawn에 붙이면 두 경로 추종이 이동 하나를 나눠 갖는다 — b1의 `SetNavMovement` 충돌 Warning이 알린다(42.5.2절).

#### 42.5.2 PathFollowingComponent 이음새(CM16b1)

UE virtual과 같은 자리를 virtual로 연다. 부모 동작은 바꾸지 않는다.

- public virtual: `Initialize`·`Cleanup`·`UpdateMovementComponent(force)`·`AbortMove`·`PauseMove`·`ResumeMove`·`MoveFocus(allowStrafe)`·`IsOnPath`.
- protected virtual: `Reset`, `DetermineStartingPathPoint(const NavPath* path)`(null이면 지금 경로에서 다음 조각 시작 — UE `SwitchToNextPathPart`가 쓴다), `SetMoveSegment(start)`, `ShouldCheckPathOnResume()`(UE — 지금 `ResumeMove` 안의 "멈춘 뒤 움직였는지"를 뽑는다: 2D 이동 ≥ agent 반경이거나 Z 차 ≥ 반 높이 × 0.5).
- 이미 virtual: `OnLanded`·`OnStartedFalling`·`FinishUsingCustomLink`·`IsFollowingNavLink`(`PathFollowingAgentComponent`), `OnPathFinished`·`OnPathUpdated`·`OnPathfindingQuery`·`UpdatePathSegment`·`FollowPathSegment`·`OnSegmentFinished`·`StartUsingCustomLink`.
- 파생용 protected 접근: 지금 목적지 쓰기(`SetCurrentTargetLocation`)·구간 방향 읽기·쓰기(`SetCurrentDirection`), 목표 Actor 위치(`GoalObservedLocation` — Pawn이면 nav agent 위치, 없으면 비었다), 원래 목표 위치, 목표 충돌 표지, `UpdateBlockDetection()`(새 표본이면 참), `HasReachedInternal`·`FinalAcceptanceRadius(goal)`·`ReachTestIncludesAgentRadius`, `UpdateMoveFocus`, 이동 연결 읽기(`AgentFeetLocation`·`AgentCylinder`, 그 밖의 이동 값과 `RequestDirectMove`·`RequestPathMove`는 공개 `NavMovement()` handle을 `World::With<NavMovementComponent>`로 빌린다 — 헤더에 World 정의를 끌어오지 않는다).
- `OnNavigationInitDone`·`GetCurrentPathElement`는 두지 않는다(차이 14).
- 지금 경로 filter 읽기 `PathFilter() → const NavQueryFilter*`(protected — 다시 찾기 질의의 filter, 기본 filter면 null). crowd에 경로를 넘길 때 함께 넘긴다(42.5.5절).
- `SetNavMovement(movement)`: 그 이동의 경로 추종이 이미 다른 살아 있는 경로 추종 컴포넌트면 Warning `PathFollowingComponent #{Slot} takes over nav movement #{Movement} from path following #{Previous}`을 남기고 바꾼다(UE는 조용히 나중 것이 이긴다 — 차이 21). 옛 쪽은 자기 연결을 끊는다(연결 표지 거짓 — 정지·착지·link 통지를 더 받지 않는다). 옛 쪽이 진행 중이었으면 다음 Tick에 `Aborted`·`InvalidPath`로 끝나고, 옛 쪽이 다시 요청하면(`RequestMove`의 `UpdateMovementComponent(false)`) 이동을 다시 찾아 되가져간다 — 그때마다 Warning이다. 옛 agent가 경로 추종 컴포넌트가 아니면(`PathFollowingAgentComponent` 파생) 끊을 연결이 없어 Warning만 남긴다.
- World `IRvoAvoidance`에 `SetAvoidanceGroupMask`·`SetGroupsToAvoidMask`·`SetGroupsToIgnoreMask`(UE `IRVOAvoidanceInterface`)를 더한다 — `CharacterMovementComponent`는 이미 있는 setter로 구현한다.

#### 42.5.3 데이터(CM16b2)

형식 `CrowdSimulationState`(`Gameplay/Ai/CrowdSimulationState.h`, 반사 enum — UE `ECrowdSimulationState`): `Enabled`(따라가기·회피 계산), `ObstacleOnly`(다른 agent가 피하는 장애물 — 따라가기는 부모), `Disabled`(crowd 밖 — 부모).

| 필드(편집, Category `Crowd`) | 기본 | UE |
|---|---|---|
| `simulationState` | Enabled | `SimulationState` |
| `affectFallingVelocity`·`rotateToVelocity` | 거짓·참 | `bAffectFallingVelocity`·`bRotateToVelocity` |
| `replanOnResume` | 참 | `bEnableSimulationReplanOnResume` |
| `anticipateTurns`·`obstacleAvoidance`·`separation` | 거짓·참·거짓 | `bEnable…` |
| `optimizeVisibility`·`optimizeTopology`·`slowdownAtGoal` | 참·참·참 | `bEnable…` |
| `separationWeight`·`collisionQueryRange`·`pathOptimizationRange` | 2·400 cm·1000 cm | 같은 이름 |
| `avoidanceQuality`(`NavCrowdAvoidanceQuality`)·`avoidanceRangeMultiplier` | Low·1 | `AvoidanceQuality`·`AvoidanceRangeMultiplier` |

기본값은 World `NavCrowdFollowerDefaults`(Navigation 7장)를 쓴다. 회피 그룹은 연결된 이동이 `IRvoAvoidance`면 그 bit이고 아니면 0·0·0이다(UE `GetAvoidanceGroup` 등 — 피할 그룹이 0이라 crowd는 그 agent의 이웃을 피하지 않는다, 옛 자기 mask는 deprecated라 없다). 이동의 접점은 쓸 때마다 이동 handle에서 다시 찾는다(UE는 `UpdateMovementComponent`에서 약한 접점을 기억한다 — Rocks는 handle 재정의에 따로 칸을 두지 않는다).

상수: 조각 크기 15 poly(`CrowdPathPartSize`), 다음 조각 전환 반경 배수 4(`CrowdNextPartRadiusMultiplier`), 방향 갱신 최소 거리 10 cm, 이동 중이 아닐 때 속도 배수 0.25.

실행 상태(native): crowd agent id·등록 표지, 조향 멈춤(`SuspendCrowdSteering`), 마지막 조각·넘어감 검사 가능(참)·이동 방향 검사·직접 속도 갱신·link 지나는 중 표지, 조각 시작·마지막 지난 poly 번호, crowd 이동 방향(`CrowdAgentMoveDirection()` 읽기 — UE 공개 필드).

setter(값을 넣고 `updateAgent`면 crowd 매개변수 갱신 — UE): `SetCrowdAnticipateTurns`·`SetCrowdObstacleAvoidance`·`SetCrowdSeparation`·`SetCrowdOptimizeVisibility`·`SetCrowdOptimizeTopology`·`SetCrowdSlowdownAtGoal`·`SetCrowdAvoidanceQuality`(bool·enum), `SetCrowdSeparationWeight`·`SetCrowdCollisionQueryRange`·`SetCrowdPathOptimizationRange`·`SetCrowdAvoidanceRangeMultiplier`(비유한·음수 `InvalidArgument` — 차이 16), `SetCrowdAffectFallingVelocity`·`SetCrowdRotateToVelocity`, `SetAvoidanceGroup`·`SetGroupsToAvoid`·`SetGroupsToIgnore`(이동의 `IRvoAvoidance`에 넘김 — 없으면 아무것도), `SuspendCrowdSteering(bool)`.

#### 42.5.4 crowd 등록·매개변수

- `INavCrowdAgent` 구현: 위치 = 이동 발 위치, 속도 = 이동 속도 × (Moving이면 1, 아니면 0.25), 충돌 = 이동이 움직이는 SceneComponent의 `CalcBoundingCylinder`, 최대 속도 = 이동 최대 속도(이동 연결이 없으면 0 — UE), 그룹 = 위. `CrowdParams()`: 필드 → `NavCrowdAgentParams`(`simulation` = Enabled·ObstacleOnly, 갱신 표지는 Enabled일 때만 — AnticipateTurns·ObstacleAvoidance·Separation·OptimizeTopology는 조향 멈춤이면 뺀다, OptimizeVisibility·SlowdownAtGoal은 멈춤과 무관, `CFC` 헤더·`CrowdManager.cpp:758–767`).
- `Initialize()`: 부모 → `Disabled`가 아니면 등록: World navigation의 `Crowd()`에 `RegisterAgent`. crowd가 없거나(navigation 없음·crowd 꺼짐) 거부되면(`OnCrowdRejected`·무효 id) `Disabled`이고 Game·Tryout World면 컴포넌트마다 한 번 Warning `CrowdFollowingComponent #{Slot} found no navigation crowd; crowd simulation is disabled`(UE는 Log — 차이 15). `Cleanup()`: 부모 → 등록돼 있으면 `UnregisterAgent`. 필드 `simulationState`(원하는 상태)는 그대로 두고 실행 상태(등록·id)만 내린다 — 다시 빙의(`Initialize`)하면 필드대로 다시 등록한다(UE는 `Disabled`로 바꿔 다시 빙의해도 crowd가 꺼진 채다 — 차이 22). crowd가 없거나 거부되어 꺼진 것도 실행 상태이고 필드는 그대로다(실효 상태 `EffectiveSimulationState()` — 등록 실패면 Disabled). 컴포넌트 해제(`OnUnregister`)도 등록을 푼다(UE `BeginDestroy`).
- `SetCrowdSimulationState(state)` → `Result<void>`: 같으면 성공. Idle이 아니면 `Busy`(UE는 Warning만 — 차이 17). 필드를 바꾸고, 초기화된 뒤면 등록 필요(Disabled 아님)가 바뀔 때 등록·해제한다(등록 실패는 `Initialize`와 같다 — 실효 Disabled·Warning). 같은 등록 안 Enabled ↔ ObstacleOnly는 매개변수 갱신(`UpdateAgentParams`). 아래 "Enabled"는 모두 실효 상태다.
- crowd hook: `ApplyCrowdVelocity(velocity, corner, traversingLink, nearEnd)`(넘어감 검사 가능 = link 아님 && 끝 근처 → Enabled·Moving·이동 연결이면, 떨어지지 않거나 `affectFallingVelocity`일 때 방향 갱신 뒤 가속 추종이면 입력 = 방향 × clamp(속력 / 최대 속도, 0, 1)(최대 속도 ≤ 0이거나 속력이 거의 0이면 입력 0 — UE는 0으로 나눈다) `RequestPathMove`, 아니면 `RequestDirectMove(velocity, false)`), `ApplyCrowdPosition`(아무것도 — 파생용 virtual), `OnCrowdPolyChanged`(42.5.5), `OnCrowdCustomLinkStarted(link, end)`(= `StartUsingCustomLink` 뒤 지금 link가 그것이면 참 — AiRuntime 10장), `CrowdTrackMovingGoal(goal)`(마지막 조각이고 직접 속도가 아니며 부분 경로가 아니고 목표 Actor가 있으면 그 목표 위치 — 39.4절 견주는 위치 규칙과 같은 `GoalObservedLocation`, Pawn이면 nav agent 위치. UE `Path->GetGoalLocation`), `OnCrowdMovingGoalUpdated(goal)`(지금 목적지 = goal), `OnCrowdReset`(이동 중이면 지금 조각을 다시 건다 — `SetMoveSegment(조각 시작)`, ND39), `OnCrowdRejected`(거부 표지 — 등록은 남고(crowd가 주소를 쥔다) 실효 Disabled, crowd가 Warning을 남긴다. 진행 중 이동은 Warning 뒤 `Aborted`·`InvalidPath`로 끝낸다 — crowd 질의 경로는 점이 둘이라 부모 경로 추종은 통로를 무시하고 직선으로 걷는다(42.20절). 다음 crowd 다시 만들기가 agent를 넣으면 `OnCrowdReset`이 표지를 내린다).
- 방향 갱신(UE `UpdateCachedDirections`): 모서리까지 10 cm 넘으면 구간 방향 = 정규화(모서리 − 발), link 표지 기억, 떨어지지 않으면 crowd 이동 방향 = 직접 속도면 정규화(목표 − 발), 아니면 (`rotateToVelocity` 또는 link)이고 속도가 있으면 정규화(속도), 아니면 구간 방향.

#### 42.5.5 이동

Enabled가 아니면 아래 재정의는 모두 부모 그대로다(`IsOnPath`·`ShouldCheckPathOnResume`·`IsFollowingNavLink`·`DetermineStartingPathPoint` 포함).

- `OnPathfindingQuery(query)`: Enabled면 `skipStringPulling` 참(crowd가 통로로 따라가고 점 최적화가 조각 나누기를 방해한다 — UE).
- `SetMoveSegment(start)`(`CFC:783`): 조각 시작·마지막 poly = start. 경로가 없으면 끝. 통로가 있는 경로: crowd가 없거나 경로 `agentIndex`가 crowd `AgentIndex()`와 다르면 `OnPathFinished(Aborted, InvalidPath)`(UE 다른 nav data). start를 통로 범위로 자른다. 끝 = min(start + 15, 마지막). 마지막 조각 = 끝이 마지막. 시작 poly가 link면 시작 − 1. 마지막 조각이 아니면 원래 끝 번호로 두 판정을 먼저 하고(끝 poly가 link, 그 앞 poly가 link) 차례로 뺀다 — 끝이면 − 1, 앞이면 − 2, 둘 다면 − 3(0 아래로는 가지 않는다, UE), 목적지 = `PolyCenter(끝)`. 마지막이고 부분 경로면 목적지 = `ClosestPointOnPoly(끝, 경로 끝점)`, 아니면 경로 끝점. 방향 둘을 0으로, 지금 목적지 설정 → `SetAgentMovePath(id, path, 시작, 끝, 목적지, PathFilter())`(경로를 찾은 filter — 없으면 crowd 최적화가 기본 filter로 다시 계획해 뺀 area를 지난다, UE는 경로가 filter를 쥔다). 직접 경로(통로 빈 — 39.5절): 마지막 조각·이동 방향 검사·직접 속도 참, 목적지 = 끝점, 방향 = 정규화(목적지 − 발) → `SetAgentMoveDirection`. 질의 실패(PolyCenter·ClosestPointOnPoly)와 crowd 넘기기 실패(`SetAgentMovePath`·`SetAgentMoveDirection` 거짓 — 다른 navmesh 빌드의 경로, 거부된 agent)는 Warning 뒤, 경로가 다시 찾기 대기면 그대로 두고(새 경로가 `OnPathUpdated`·조각을 다시 건다) 아니면 `OnPathFinished(Aborted, InvalidPath)`(UE는 실패를 보지 않는다 — 차이 18).
- `UpdatePathSegment()`(`CFC:923`): 경로·이동 연결이 없으면 `OnPathFinished(Aborted, InvalidPath)`, 경로가 무효이고 다시 찾기 대기가 아니면 같다(대기면 계속). 권한이 있고 Moving이면: 목표 충돌 → `OnSegmentFinished` → `Success`. 마지막 조각이면 넘어감 = (이동 방향 검사 || 넘어감 검사 가능) && 이동 방향 있음 && (목적지 − 발)·이동 방향 < 0, 넘어감이거나 `HasReachedInternal(목적지, 0, 0, 발, FinalAcceptanceRadius, agent 반경 포함이면 minAgentRadiusPct 아니면 0)`이면 `Success`. 아니면 `HasReachedInternal(목적지, 0, 0, 발, 0, 4)`면 다음 조각. 그 뒤 권한·Moving이면 막힘 표본 → 막혔으면 `Blocked`.
- `FollowPathSegment(dt)`: 직접 속도면 목표(목표 Actor 위치, 없으면 지금 목적지)로 방향을 다시 재서 바뀌었으면 목적지·방향 갱신 → `SetAgentMoveDirection`. 끝에 `UpdateMoveFocus`.
- `MoveFocus(allowStrafe)`: strafe가 아니고 이동 연결·Enabled면 위치 + 전방(Moving이 아니거나 떨어지거나 이동 방향이 없으면 이동의 전방, 아니면 이동 방향 2D 정규화) × 500, 아니면 부모.
- `OnCrowdPolyChanged(new, prev, corridorCount)`(UE `OnNavNodeChanged`): Enabled이고 Idle이 아니면 마지막 poly 번호부터 통로에서 new를 찾아 갱신, 통로 길이 ≤ 2이고 마지막 조각이 아니면 다음 조각.
- 다음 조각 = `SetMoveSegment(DetermineStartingPathPoint(null))` — Enabled면 시작 = 조각 시작, null이면 마지막 지난 poly.
- `AbortMove`·`OnPathFinished`: Enabled면(Abort는 Idle이 아니고 id가 맞을 때) `ClearAgentMoveTarget` 뒤 부모. `PauseMove`: Enabled이고 Paused가 아니고 id가 맞으면 `PauseAgent` 뒤 부모. `ResumeMove`: Enabled이고 Paused이고 id가 맞으면 `ResumeAgent(id, replanOnResume && 멈춘 뒤 움직임)`·이동 방향 0 뒤 부모.
- `ShouldCheckPathOnResume`: Enabled면 거짓(조각을 다시 걸지 않는다). `IsOnPath`: Enabled면 참(회피로 통로를 벗어날 수 있다). `IsFollowingNavLink`: Enabled면 link 지나는 중 표지.
- `Reset`: 부모 → 조각 시작·마지막 poly 0, 마지막 조각·이동 방향 검사·직접 속도·link 거짓, 넘어감 검사 가능 참. `OnPathUpdated`: 조각 시작·마지막 poly 0.
- `UpdateMovementComponent(force)`: 부모 → 이동의 `IRvoAvoidance`를 기억. `OnLanded`: 넘어감 검사 가능 거짓(착지 프레임은 돌아설 수 있다) → Enabled면 `UpdateAgentState`. `FinishUsingCustomLink(link)`: 앞에 link가 있었고 부모 뒤 없어졌으며 Enabled면 `OnAgentFinishedCustomLink`.

#### 42.5.6 crowd와 Tick

crowd 계산은 엔진 단계 `CrowdUpdate`(ERD121 — PrePhysics 시작)에서 hook을 부른다. 경로 추종 Tick(`UpdatePathSegment`·`FollowPathSegment`)은 그대로 컴포넌트 Tick이다(ERD127 — 이동 컴포넌트 Tick 앞). 같은 프레임 안 차례는 UE와 같다(crowd 속도 → 이동 Tick).

### 42.6 결정

| 번호 | 결정 | 이유 |
|---|---|---|
| ERD140 | CM16을 a1(invoker)·a2(nav 관여·modifier)·b(crowd)·c(디버그 그리기 — CR23 대기)로 나눈다 | 선행이 다르다. a2는 Navigation 개정, c는 렌더 RS13을 기다린다 |
| ERD141 | invoker 활성은 `enabled`다(OnEnable 등록·OnDisable 해제) | ER 23장 — UE `Activate`·`Deactivate` 대응 |
| ERD142 | nav 관여 component 수명은 등록(`OnRegister`·`OnUnregister`)이다 — `enabled`와 무관 | UE도 등록 수명이고 Activation을 숨긴다. Editor World에서도 modifier가 navmesh에 보인다 |
| ERD143 | modifier 모양은 주인 body 원소에서 오고 주인 Primitive 바뀜·root 변환 사건으로 다시 모은다 | UE 모양 규칙 그대로, 따라가기는 Navigation ND58·ND60 |
| ERD144 | spline modifier는 World 종류와 상관없이 spline 바뀜을 따른다(`updateNavDataOnSplineChange`) | UE는 편집기 Tick만 — 게임 중 spline 바꾸기가 navmesh에 닿지 않는다 |
| ERD145 | crowd AI 컨트롤러(CM16b3)는 Object subobject 형 바꾸기를 기다린다. 그 전 crowd 따라가기는 Pawn 소유 컴포넌트로 쓴다 | 컨트롤러 subobject 형을 바꾸는 길은 UE `SetDefaultSubobjectClass`이고 Rocks Prefab 7장 후속이다. 우회(두 번째 경로 추종 필드·교체 API)는 기반이 생기면 버릴 코드다 |
| ERD146 | 회피 그룹은 이동의 `IRvoAvoidance`만 쓴다(자기 mask 없음) | UE도 자기 mask는 deprecated다 |
| ERD147 | crowd가 없는 Game·Tryout World는 `Disabled`·Warning 한 번 | 게임 World에서 crowd 설정을 빠뜨린 것은 설정 문제다(42.7절 차이 2와 같은 규칙) |

### 42.7 UE와 다른 점

| 번호 | UE | Rocks | 이유 |
|---|---|---|---|
| 1 | `SetGenerationRadii`가 등록된 값을 바꾸지 않음(다시 켤 때까지 옛 값) | 켜져 있으면 다시 등록 | 주석 약속(다음 갱신에 쓴다)과 다른 결함(AiRuntime AID78) |
| 2 | navigation 없는 World에서 조용히 아무것도 하지 않음 | Game·Tryout World면 component마다 한 번 Warning(Preview·Inactive는 조용) | 게임 World에 없는 것은 설정 문제다 |
| 3 | `Priority` | 없음 | Navigation 4.4절 차이 23 |
| 4 | 게임이 아닌 World에서도 등록 때 자동 활성(Editor World에서 등록) | Editor World는 `OnEnable`이 오지 않아 등록하지 않음 | ER 23장 활성 규칙. Editor World는 invoker와 상관없이 전체를 짓는다(Navigation 차이 24) — 대기 정렬만 다르다 |
| 5 | 잘못된 반경을 clamp | Warning 뒤 거부(값 그대로) | Navigation 4.4절 차이 23 |
| 6 | nav 관여 component가 root octree 항목에 붙어 root 갱신을 따름(`bAttachToOwnersRoot`), bounds를 따로 계산 | component마다 요소, 상자는 낸 modifier AABB, root 변환과 주인 Primitive 등록·해제·값 바뀜·표지 켜진 Moved를 따름(표지 0 상대 이동은 UE와 같은 한계) | Navigation 차이 25·26 |
| 7 | Convex 원소 상자 중심이 원소 위치를 빼먹고 회전이 원소·부모 거꾸로 곱(`ElemTM.GetRotation() * Parent`) | 원소 center·rotation을 적용하고 회전은 q · r(다른 원소와 같다) | 물리 body·Navigation 장애물 수집과 같은 원소 규칙(Navigation 차이 20) |
| 8 | scale 음수면 상자 반크기가 음수 | 절댓값 | 뒤집힌 상자가 칠하지 않는다 |
| 9 | spline 바뀜은 편집기 World Tick에서만 따르고 `UpdateNavigationWithComponentData`는 편집기 빌드에서만 동작, 게임 빌드 bounds는 identity spline transform | 늘 따르고 늘 동작, 상자는 낸 modifier AABB | ERD144 |
| 10 | spline을 찾지 못하면 조용히 없음 | component마다 한 번 Warning | 설정 오류다 |
| 11 | 점 1개 spline은 없는 점(색인 1)을 읽음 | 2개 미만이면 없음 | 범위 밖 읽기 |
| 12 | `AttachedSpline`은 `FComponentReference`(다른 Actor·property 이름·경로) | 같은 주인 component 직접 참조(`WeakObjectRef` — 다른 주인이면 찾지 못함) | 주인 따라가기(ND58)가 주인 Actor 통지만 본다. 형제 참조는 SceneComponent 부모 참조와 같은 저장이다 |
| 14 | `OnNavigationInitDone`(navigation 초기화 전 등록을 미룸)·`GetCurrentPathElement`·meta 경로 | 없음 | World subsystem은 BeginPlay 전에 초기화된다. meta 경로가 없다 |
| 15 | crowd가 없으면 Log 뒤 Disabled | Game·Tryout World면 Warning 한 번 | ERD147 |
| 16 | crowd 수치 setter가 값을 검사하지 않음 | 비유한·음수 `InvalidArgument` | 잘못된 값이 crowd 등록 거부(ND40)로 늦게 드러난다 |
| 17 | Idle이 아닐 때 `SetCrowdSimulationState`는 Warning만 | `Busy` 결과 | 호출자가 실패를 안다 |
| 18 | 조각 목적지 질의(`GetPolyCenter`·`GetClosestPointOnPoly`) 실패를 보지 않음 | `Aborted`·`InvalidPath` | 원점으로 걷지 않는다 |
| 19 | `bEnablePathOffset`(`DT_CROWD_OFFSET_PATH`) | 없음 | Navigation crowd 갱신 표지에 없다(7장) |
| 20 | crowd 설정은 UPROPERTY가 아니라 setter로만 바꿈 | 편집 필드(Category `Crowd`). 직접 고친 값은 다음 등록·`UpdateCrowdAgentParams()`(공개 — UE와 같은 이름)에 반영 | 레벨·Blueprint 대응 편집에서 설정한다 |
| 21 | 같은 이동에 경로 추종을 다시 걸면 조용히 나중 것이 이김 | Warning, 옛 쪽 연결을 끊음(옛 쪽이 다시 요청하면 되가져가고 다시 Warning) | 두 경로 추종이 정지·착지·link 통지를 나눠 갖는 것을 알린다 |
| 22 | `Cleanup`이 `SimulationState`를 Disabled로 바꿈(다시 빙의해도 꺼짐) | 원하는 상태(필드)와 실행 상태를 나눔 | UE 결함 |
| 23 | 거부가 없다(crowd 크기를 넘으면 agent를 넣지 못한 채 이동이 멈춤) | 거부(`OnCrowdRejected`)는 진행 중 이동을 Warning 뒤 `Aborted`·`InvalidPath`로 끝냄 | crowd 질의 경로를 부모 경로 추종으로 넘기면 직선으로 걷는다(42.20절) |
| 13 | `bUpdateNavDataOnSplineChange` 거짓이어도 spline이 새로 유효해지면 다시 모음(편집기 Tick) | 플래그 거짓 중 나중에 등록된 spline은 `UpdateNavigationWithComponentData`까지 따르지 않음(플래그 참이면 따름) | 통지 판정 `FollowsChangeOf`는 원천만 보고 등록·값 바뀜을 가르지 않는다 |

### 42.8 시험

`Navigation/Tests/NavigationSubsystemTests.cpp`(CM16a1 — subsystem 시험 fixture를 쓴다): 켜면 등록(`InvokerCount` 1, 반경·agent 값), 끄면 해제, 켜진 채 `SetGenerationRadii`면 새 값으로 다시 등록, 꺼진 채면 값만(다시 켜면 새 값), 잘못된 반경은 Warning 뒤 InvalidArgument·getter·등록 그대로, agent 마스크 전달, component 파괴 → 해제, 같은 Actor component 둘(어느 쪽을 꺼도 해제, 남은 쪽은 다시 켤 때 등록), Actor 끄기·켜기 → 해제·재등록, 꺼진 Actor에서 반경 바꾸기·파괴 → 등록 없음, 처음부터 꺼진 component → 등록 없음, navigation 없는 게임 World Warning 한 번, Preview World는 조용.

`Navigation/Tests/NavModifierComponentTests.cpp`(CM16a2a — navmesh 장면, Dynamic): 주인 상자 Primitive 둘레 Null modifier → 그 자리 투영 실패·경로 우회, 45° 돌린 주인 → Convex(축 정렬이면 AABB), 충돌 없는 주인 → failsafe 상자(Actor 회전), area Obstacle·바꾸기, 모르는 area 이름·바꾸기 Null → Warning 한 번·없음, Default·바꾸기 없음 → 없음, 일반 SceneComponent root 주인 이동 → 칠한 자리가 따라감, 주인 상자 크기 바뀜·충돌 끔 → 따라감, `SetNavigationRelevancy(false)`·component 파괴 → 지워짐, `SetArea` → 비용 바뀜, 한 프레임 여러 이동 → 수집 한 번(dirty 영역 수), `includeAgentHeight` 참·거짓(바닥 위 agent 높이 안 주인), `DynamicModifiersOnly`는 따르고 `Static`은 빌드 뒤 Info 한 번, Editor World 등록, 처음 빌드 훑기에 든 modifier, 원소 종류별 반크기(구·상자·캡슐 원통 길이·퇴화 캡슐 0·원기둥·convex 원소 위치), 음수 scale, root 아닌 주인 Primitive 상대 이동(Dynamic 형상 Primitive는 표지가 켜져 따름, `DynamicModifiersOnly`는 따르지 않음 — 한계 단언, `RefreshNavigationModifiers`로 반영), `EndingPlay` 중 해제 → dirty·Warning 없음, 같은 프레임 등록 → 해제 → 수집·dirty 없음, 색인 채우기 전 등록 → 첫 빌드 훑기에 듦·대기 버림, 한 프레임 `RefreshNavigationModifiers` 여러 번 → 수집 한 번, link 주인 Primitive 통지에서도 따라감, 수집 오류 격리(한 component `NotFound`여도 다른 component는 칠함), root 바꾸기 → 다음 대기 처리에서 새 root 구독.

CM16b1: 이음새 재정의 시험 도우미로 부모 동작이 그대로임(기존 PathFollowing 시험 전부), `ShouldCheckPathOnResume` 판정 경계, `skipStringPulling`(점 둘·통로 그대로·부분 경로 끝점·link id 없음), `IRvoAvoidance` setter.

CM16b2(`Gameplay/Tests/CrowdFollowingComponentTests.cpp` — crowd 장면): 등록·해제(Initialize·Cleanup·컴포넌트 파괴), crowd 없는 Game World Warning 한 번·Preview 조용, 상태 전환(Idle에서 Enabled ↔ ObstacleOnly ↔ Disabled 등록·해제, 이동 중 `Busy`), 매개변수 표지(조향 멈춤이면 넷 빠짐·둘 남음, ObstacleOnly면 표지 0), setter 검사, 긴 경로 조각 나누기(15 poly·link 앞뒤 조정·마지막 조각 표지)와 끝 도착 `Success`, 부분 경로 마지막 조각 목적지, 넘어감 끝(이동 방향 반대), 직접 경로(이동 방향 갱신·움직이는 목표), 두 agent 마주 보기 회피(서로 지나 도착), Pause·Resume(멈춘 뒤 움직이면 다시 계획), Abort → crowd 목표 지움, 가속 추종 입력 크기, 떨어지는 중 속도 무시·`affectFallingVelocity`, `MoveFocus`(이동 방향 2D), custom link 시작·끝(`OnAgentFinishedCustomLink`), crowd 다시 만듦(`OnCrowdReset`) 뒤 조각 다시 걸기, 다른 agent 번호 경로 `InvalidPath`, Disabled면 부모와 같은 결과, Pawn 소유 컴포넌트 Initialize·Cleanup 등록, 빙의한 Pawn에 붙임 → `SetNavMovement` Warning·옛 연결 끊김, 다시 빙의 → 다시 등록(차이 22), 제외 area filter 이동이 crowd 최적화 뒤에도 그 area를 지나지 않음, navmesh 다시 짓기 뒤 옛 경로 조각 → Warning·다시 찾기 대기 유지 또는 `InvalidPath`, `OnCrowdRejected` → 실효 Disabled, 통로 ≤ 2 → 다음 조각, 막힘 `Blocked`, `IsOnPath` 참(회피로 통로 밖), 최대 속도 0 → 입력 0, 연달은 두 link → 끝 − 3, navmesh 경로 마지막 조각의 움직이는 목표 Actor 따라가기.

CM16a2b: Core `CubicBezierTessellate`(직선 → 끝점 하나, 곡선 → 문턱별 점 수, maxLevel 상한 2^maxLevel, 퇴화, 오류), `SplineNavModifierComponent`(직선 spline 띠 칠함·띠 밖 그대로, 닫힌 loop, 점 2개 미만 없음, spline 못 찾음 Warning 한 번, 이름으로 찾기·root 기본, spline 점 바꿈·spline 이동 → 따라감, `updateNavDataOnSplineChange` 거짓 → 무시·`UpdateNavigationWithComponentData`로 반영, LOD별 조각 수, 길이 0 조각 건너뜀, 수직 조각 건너뜀, 다른 주인 spline 참조 → Warning·없음, stroke 오류 → setter `InvalidArgument`·저장 값 수집 거부, `FinishEdit(false)` 통지).

### 42.9 CM16a1 구현 반영

- 파일: `Navigation/NavigationInvokerComponent.h`·`Private/NavigationInvokerComponent.cpp`. 반경 기본값은 `NavInvokerSettings.h`의 `NavInvokerDefaultGenerationRadius`·`NavInvokerDefaultRemovalRadius`를 float로 쓴다.
- 시험이 등록 값을 보도록 `NavigationWorldSubsystem::FindNavigationInvoker(actor) → const NavInvokerSettings*`(없으면 null — 다음 등록·해제까지 유효)를 더했다.

### 42.10 CM16a1 리뷰 반영

- 반경 바꾸기는 `invokerRegistered_`(OnEnable 등록 성공 ~ OnDisable)일 때만 다시 등록한다 — `IsEnabled()`는 요청 표지라 꺼진 Actor·Editor World·생성 중에 풀 쪽 없는 등록이 남았다.
- navigation 없음 Warning은 Game·Tryout World만(차이 2).
- `SetGenerationRadii`는 먼저 검사해 거부하면 값을 그대로 둔다(공용 `NavInvokerRadiusValid` — subsystem 검사와 같은 함수). `Result<void>`를 돌려준다.
- 42.4절에 CM16a2의 Navigation 개정 범위 넷을 적었다. `FindNavigationInvoker` 주석의 수명을 고쳤다(다음 navigation 변경 또는 Tick까지).
- 시험 보강(42.8절).

### 42.11 CM16a2 설계 리뷰 반영

- 주인 따라가기 범위를 root 변환·주인 Primitive 등록·해제·값 바뀜·표지 켜진 Moved로 줄였다(표지 0 상대 이동은 UE와 같은 한계 — 차이 6).
- 통지·사건 안에서는 const 판정 `FollowsChangeOf`와 대기 넣기만 한다(재진입 없음 — `OnOwnerNavigationChanged`·`OnTransformSourceUpdated` virtual을 없앴다). 주인 통지는 `OnNavigationElementChanged`의 모든 출구에서 넣는다.
- 해제는 Primitive 통지와 같은 관문(`EndingPlay`·`Static`·색인)을 지난다. 구독은 Tick 처음 대기 처리에서도 맞춘다(root 바꾸기).
- 퇴화 캡슐 원통 길이 0, Convex 회전 순서 차이(차이 7), spline 통지는 `NotifyNavigationDataChanged()`, 시험 보강(42.8절).

### 42.12 CM16a2a 구현 반영

- 파일: Navigation `NavRelevantComponent.h`·`NavModifierComponent.h`·`NavModifierAreas.h`(공용 area 규칙 — `NavModifierVolume` 수집도 쓴다)·`NavModifierCollectContext.h`, Private `NavRelevantComponent.cpp`·`NavModifierComponent.cpp`·`NavModifierAreas.cpp`. World `SceneComponent::transformUpdated`(Broadcast는 `PropagateTransformUpdated`의 `OnTransformUpdated` 뒤).
- subsystem: `RegisterNavRelevant`·`UpdateNavRelevant`·`UnregisterNavRelevant`, 진단 `PendingNavRelevantCount`·`NavRelevantCollectCount`. 대기 처리는 Tick의 link 투영 바로 뒤다. 파괴 요청된 컴포넌트는 대기 처리가 건너뛴다(같은 프레임 등록 → 파괴는 수집 없음 — 정리 단계의 `OnUnregister`가 장부를 푼다).
- 주인 따라가기는 `OnNavigationElementChanged`의 세 관문 바로 뒤 한 번(모든 갈래 앞)이라 어느 출구든 따른다.
- 수집 거부 Warning은 수집 Warning 형식 그대로다(`Navigation area modifier of component #{Slot} skipped: the nav relevant component names an area that is not in the navigation area table` 또는 `... modifiers were rejected` — 대상마다 한 번, 다음 전체 빌드까지).
- `NavAreaMarking`의 원기둥은 agent 높이 포함이면 UE 식대로 밑면을 그 반만큼 내리고 위를 그 반만큼 올린다(지금 원천 없음).
- 시험 `Navigation/Tests/NavModifierComponentTests.cpp` 10개(42.8절 CM16a2a 가운데): 상자 주인 구멍 따라가기·증분 = 전체, 일반 root failsafe 따라가기·한 프레임 묶기, area·관여·여러 Refresh 한 번·파괴, 같은 프레임 등록 → 파괴, 거부 area Warning 두 번(대상마다 한 번), agent 높이 포함 참·거짓과 옮김, 주인 상자 크기 따라가기, `DynamicModifiersOnly`·`Static`(Info), 원소 상자(캡슐 원통 길이·반구 캡슐 0·45° Convex), `transformUpdated` 루트·자손.
- 미룬 시험(42.8절 나머지): Editor World 등록, `EndingPlay` 중 해제, 색인 채우기 전 등록, link 주인 통지, 수집 OutOfMemory 재시도, 높이 다른 agent 둘, root 바꾸기, 음수 scale·convex 원소 위치, 미루는 이동 범위 안 사건.

### 42.13 CM16a2a 구현 리뷰 반영

- M-1 늦은 root: component 등록 뒤 root를 정하면 대기가 없을 때(`Static`·색인 전) 구독이 없었다. navmesh 전체 빌드(`FillIndex`) 뒤 주인 표의 모든 component 구독을 맞춘다([Navigation](../Navigation/02-Generation.ko.md) 2.7.1절, 개정 89).
- M-2 실패 격리: `NavModifierComponent`는 주인 Primitive 하나·원소 하나의 실패를 그것만 건너뛰고 Warning을 component마다 한 번 낸다(문맥 `NavModifierCollectContext::warnings`). `OutOfMemory`·`Overflow`만 수집을 실패시킨다.
- L-1 주인 component 훑기는 공용 helper 하나(stack 16개, 넘으면 heap)로 주인 따라가기·구독 맞추기가 함께 쓴다. L-2 수집 거부 Warning 이유는 일반 문장(`the nav relevant component's modifiers were rejected`)이고 OutOfMemory 아닌 모든 오류에 쓴다. L-3 handle 재정의 remap은 구독만 풀고 갱신 대기에 넣는다(다음 Tick이 새 handle로 다시 구독). L-4 agent 높이 넓힘 순서는 Navigation 차이 28로 적었다.
- L-5 시험 셋 더함(13개): 등록 뒤 root 정하기 → 구독, 형상이 실패하는 주인 Primitive는 건너뛰고 나머지 구멍 유지·Warning 한 번, failsafe 상자는 root 회전(45° — x 범위 100√2).

### 42.14 CM16a2b 구현 반영

- 파일: Core `Core/Math/CubicBezier.h`·`Private/Math/CubicBezier.cpp`(`CubicBezierTessellate`, 상수 `CubicBezierMaxTessellateLevel` 6·`CubicBezierTessellateLevelLimit` 20), Navigation `NavSplineSubdivisionLod.h`(반사 enum)·`SplineNavModifierComponent.h`·Private `SplineNavModifierComponent.cpp`, World `SplineComponent`(`UpdateSpline`·`FinishEdit(false)` 끝의 `NotifyNavigationDataChanged`).
- 수집 Warning 표 `NavCollectWarningKind`에 `OwnerElement`(주인 원소 건너뜀 — 42.13절 리뷰 L-a, `NavModifierComponent`가 Geometry 칸 대신 쓴다)와 `Source`(spline 못 찾음)를 더했다. 문맥 주석에 표가 null이면 매번 Warning임을 적었다(L-c).
- `FindSpline`: 참조(또는 주인 root)가 이 World의 등록된 `SplineComponent`이고 주인이 같고 파괴 요청 전이면 그 handle이다. `FollowsChangeOf`는 `updateNavDataOnSplineChange`가 거짓이면 찾은 spline에서 온 바뀜만 거른다 — spline이 파괴되거나 바뀌면 찾은 spline이 달라져 따른다(UE도 spline이 무효가 되면 플래그와 상관없이 다시 모은다).
- 조각 수집: stroke 검사 → area 해석(Default·바꾸기 없음이면 끝) → spline 찾기(없으면 Warning) → 점 2개 미만이면 끝 → spline 월드 transform 검사 → 펴기 → 조각마다 비유한 점 거부, 길이 0 건너뜀, `AddConvexModifier`의 `InvalidArgument`(퇴화 hull)는 그 조각만 건너뜀.
- 시험: Core `Core/Tests/MathCubicBezierTests.cpp` 6개(직선 → 끝점 하나, 앞 내용 뒤에 붙임·첫 점 없음·2^maxLevel·가운데 점, 문턱별 점 수·상한 20, 퇴화, 오류 여덟, 할당 실패 되돌림). Navigation `NavModifierComponentTests.cpp`에 `SplineNavModifier_*` 10개(직선 관 칠함·관 밖 그대로·증분 = 전체, 닫힌 loop 닫는 구간·닫기 따라감, 점 1개 없음·Warning 없음, 못 찾음·다른 주인 Warning 컴포넌트마다 한 번, 일반 root 자식 spline 참조·root 이동 따라감, 점 바꿈·`FinishEdit(false)`·spline 이동 따라감, 플래그 거짓 무시·`UpdateNavigationWithComponentData` 반영, LOD별 조각 수·직선 1·닫힌 직선 2, 길이 0·수직 조각 건너뜀, stroke 검사). World `Spline_ReflectionAndSaveRoundTrip` 필드 수 82(CM16a2a `transformUpdated` 반영 누락을 고침).
- 미룬 시험: spline modifier Editor World, spline 파괴 → 다시 모음, 음수 scale spline.

### 42.15 CM16a2b 구현 리뷰 반영

- L-1: spline 월드 scale X·Y가 0이면 모든 조각의 수평 hull이 퇴화해 조용히 아무것도 칠하지 않았다 — 수집이 `InvalidArgument`로 거부한다(수집 거부 Warning, 42.4.3절).
- L-2: `FollowsChangeOf`가 플래그 참이면 주인의 모든 Primitive 바뀜을 따랐다(관 모양은 spline에만 달렸다) — 찾은 spline에서 온 바뀜은 플래그대로, spline을 못 찾은 상태면 참, 그 밖은 거짓이다(42.4.3절, 차이 13).
- L-3: Core 펴기의 퇴화 기준은 공용 `math::KindaSmallNumber<double>`을 쓴다.
- L-4: 시험 둘을 더했다(scale X·Y 0 거부·Z 0은 칠함, 주인의 다른 상자 이동은 수집 횟수 그대로·spline 이동은 따름 — `SplineNavModifier_*` 12개).
- 같은 원인 시험 수정: World `Movement_ReflectionAndSaveRoundTrip`의 SpringArm 32(CM16a2a `transformUpdated`)·Projectile 37(물리 PH12b `simulationUseScopedMovement`), `WorldTests` 주석의 SceneComponent 15.

### 42.16 CM16b 설계 리뷰 반영

- H-1: Pawn 소유 crowd 컴포넌트는 `Initialize`가 오지 않고(컨트롤러가 자기 `pathFollowing`에만 부른다) 컨트롤러 경로 추종과 이동을 나눠 가진다 — b2의 쓰임을 직접 `RequestMove`로 좁히고(소유 코드가 `Initialize`·`Cleanup`, UE와 같다), AI 이동은 b3부터라고 적었다. b1 `SetNavMovement`가 다른 경로 추종을 밀어내면 Warning·옛 연결 끊음(차이 21).
- M-1: crowd에 경로 filter를 넘긴다(`PathFilter()` — 42.5.2·42.5.5절). M-2: 원하는 상태(필드)와 실행 상태를 나눠 다시 빙의하면 다시 등록한다(차이 22). M-3: crowd 넘기기 실패는 Warning 뒤 다시 찾기 대기면 유지, 아니면 `InvalidPath`.
- L-1 최대 속도 0이면 입력 0, L-2 움직이는 목표 위치는 `GoalActorLocation`, L-3 link 조정은 원래 끝 번호로 판정(둘 다면 − 3), L-4 `skipStringPulling` 경로의 link 무효화는 통로 기준(Navigation 3.2절), L-5 편집 필드 노출(차이 20), L-6 시험 보강(42.8절).

### 42.17 CM16b1 구현 반영

- Gameplay `PathFollowingComponent`: `Initialize`·`Cleanup`·`UpdateMovementComponent`·`AbortMove`·`PauseMove`·`ResumeMove`·`MoveFocus`·`IsOnPath`(public)과 `Reset`·`DetermineStartingPathPoint(const NavPath*)`·`SetMoveSegment`·`ShouldCheckPathOnResume`(protected)를 virtual로 열었다. `ResumeMove`의 "멈춘 뒤 움직였는지"를 `ShouldCheckPathOnResume`으로 뽑았다(이동 연결·발 위치가 없으면 참 — 이전 동작 그대로). 파생용 protected: `SetCurrentTargetLocation`·`SetCurrentDirection`·`OriginalGoalLocation`·`HasCollidedWithGoal`·`ReachTestIncludesAgentRadius`·`PathFilter`·`AgentFeetLocation`·`AgentCylinder`·`GoalObservedLocation`.
- `SetNavMovement`: 이동이 다른 살아 있는 `PathFollowingComponent`를 쓰고 있었으면 그 쪽 연결을 끊고 Warning `PathFollowingComponent #{Slot} takes over nav movement #{Movement} from path following #{Previous}`(차이 21).
- World `IRvoAvoidance`: `SetAvoidanceGroupMask`·`SetGroupsToAvoidMask`·`SetGroupsToIgnoreMask(uint32)` — `CharacterMovementComponent`·시험 `AvoidanceAgentFixture`가 구현한다.
- World `NavPathQuery::skipStringPulling`, Navigation `NavMeshQueries.cpp` FindPath 4단계 갈래(점 둘·통로 그대로 — Navigation 3.2절).
- 시험: Navigation `Navigation_SkipStringPullingKeepsCorridor`·`Navigation_SkipStringPullingPartialEnd`, Gameplay `CharacterMovement_RvoInterfaceGroupSetters`·`PathFollowing_SecondFollowerTakesOverMovement`, 기존 PathFollowing 시험 전부(부모 동작 그대로).

### 42.18 CM16b1 구현 리뷰 반영

- M-1: `FinalAcceptanceRadius(const Vec3d* pathEnd = nullptr)` — 부분 경로의 경로 끝을 대신할 점(UE `PathEndOverride`). crowd 마지막 조각은 조각 목적지(`ClosestPointOnPoly`로 당긴 점)를 넘긴다(42.5.5절 — string pulling 생략 경로의 마지막 점은 요청 끝점이라 반경이 줄지 않았다).
- L-1: 넘겨받기 뒤 옛 쪽의 진행 중 이동은 `InvalidPath`로 끝나고 옛 쪽이 다시 요청하면 되가져간다(그때마다 Warning — 42.5.2절, 차이 21). 시험이 둘을 본다.
- L-2: Warning은 옛 쪽 연결을 실제로 끊었을 때와 옛 agent가 경로 추종 컴포넌트가 아닐 때만이다(이미 다른 이동으로 옮긴 쪽은 조용).
- L-3: 이동 값 읽기는 공개 `NavMovement()` handle을 빌린다(42.5.2절 — 따로 도우미를 두지 않는다).
- L-4: `NavMeshQueries.cpp` 4단계 주석을 다시 접었다. 시험 `NavOffMeshLink_SkipStringPullingKeepsLinkPoly`(link 다각형이 통로에 남고 점은 둘·link 표지 없음).

### 42.19 CM16b2 구현 반영

- 파일: Gameplay `Ai/CrowdSimulationState.h`(반사 enum), `Ai/CrowdFollowingComponent.h`·`Private/Ai/CrowdFollowingComponent.cpp`. World `NavCrowdAvoidanceQuality`를 반사 enum으로 했다(편집 필드). 기반에 protected `IsPathInvalid()`를 더했다(다시 찾지 못한 죽은 경로 — 다시 찾기 대기와 가른다).
- crowd agent는 컴포넌트가 World 반사 interface `INavCrowdAgent`(`ROCKS_INTERFACE(NativeOnly)`, Navigation 7.3절)를 데이터 기반 뒤에 함께 상속해 구현한다(UE `UCrowdFollowingComponent`가 UInterface `ICrowdAgentInterface`를 구현하는 것과 같다 — 같은 모양은 `CharacterMovementComponent`의 `IRvoAvoidance`). crowd에는 `RegisterAgent(*this)`로 넘긴다(등록은 `Initialize`·`SetCrowdSimulationState`만 한다). 회피 그룹 hook 셋(`CrowdAvoidanceGroup`·`CrowdGroupsToAvoid`·`CrowdGroupsToIgnore`)은 `AvoidanceGroup()`·`GroupsToAvoid()`·`GroupsToIgnore()`를 돌려준다. 파생이 재정의할 수 있는 hook은 `ApplyCrowdPosition`뿐이고 나머지는 `final`이다(컴포넌트 불변식). 처음엔 소유 컴포넌트를 참조로 쥔 접점 `CrowdFollowingAgent`를 native 멤버로 뒀으나, native 멤버가 Object 파생 날 참조를 값으로 담는 RMC2205(clang 레코드 닫힘 — shadow 대조에서 발견)라 2026-12-18 없앴다.
- 등록 표지는 crowd id다. 거부(`OnCrowdRejected`)는 따로 표지를 두고 등록을 남긴다 — crowd가 agent 주소를 쥐므로 풀기 전에 표지를 지우면 해제를 빠뜨린다(42.5.4절). 소멸자도 등록이 남았으면 푼다.
- `SetCrowdSimulationState`는 `Initialize` 전이면 필드만 바꾼다(등록은 다음 `Initialize`).
- 회피 그룹은 UE대로 이동 접점이 없으면 0이다(42.5.3절 정정 — 설계의 1·전부·0은 UE 5.8과 달랐다). `UpdateMovementComponent`는 재정의하지 않는다(접점을 쓸 때마다 찾는다).
- 수치 setter의 검사·갱신은 private `ApplyCrowdSetting` 하나로 모았다.
- 이동 쪽 주의: Floating(Pawn 이동)은 로컬 Controller가 조종하고 그 Controller가 `IsFollowingAPath()`일 때만 받은 속도를 그대로 쓴다(UE와 같다 — 아니면 입력 없는 감속이 속도를 지운다). AiController의 `IsFollowingAPath`는 자기 `pathFollowing`만 보므로 Pawn 소유 crowd 컴포넌트는 그 Controller가 경로 추종을 알리는 경우(b3 crowd AI 컨트롤러)에 맞다. 시험은 crowd 컴포넌트 상태를 알리는 시험 Controller를 쓴다.
- 시험 `Gameplay/Tests/CrowdFollowingComponentTests.cpp` 18개: 기본값 = `NavCrowdFollowerDefaults`, Initialize·Cleanup·다시 Initialize·파괴 등록 수, crowd 없는 Game World Warning 한 번, 상태 전환·ObstacleOnly 표지 0·이동 중 Busy, 조향 멈춤 표지, setter 검사, 질의 `skipStringPulling`, navmesh 경로 끝 Success(`RequestDirectMove`), 직선 경로 방향, Disabled = 부모, Pause·Resume·Abort, 가속 추종 입력 크기·최대 속력 0 → 입력 0, 두 agent 마주 걷기(이동 접점 없는 그룹 0 — 각자 도착), move focus = 위치 + 이동 방향 2D × 500, 부분 경로 마지막 조각 목적지(끝 다각형 위 가까운 점)·Success, 긴 통로 조각 나누기(조각 시작 번호가 늘고 마지막 조각에서 Success), 다른 nav agent·옛 navmesh 빌드 경로 → Warning·`InvalidPath`, 빙의한 Pawn에서 Initialize → 넘겨받기 Warning·옛 연결 끊김.
- 미룬 시험(42.8절 나머지): `CharacterMovementComponent` 장면의 두 agent 회피(그룹 bit), 제외 area filter가 crowd 최적화 뒤에도 지켜짐, 다시 찾기 대기 중 조각 실패 유지, crowd 다시 만들기(`OnCrowdReset`) 뒤 조각 다시 걸기, `OnCrowdRejected`(crowd 크기 설정) → 부모 경로 추종, link 앞뒤 조각 끝 조정(연달은 두 link → 끝 − 3), custom link 시작·끝(`OnAgentFinishedCustomLink`), 막힘 `Blocked`, 통로 ≤ 2 → 다음 조각, 떨어지는 중 속도 무시·`affectFallingVelocity`, 다시 빙의 → 다시 등록(AiController 경로 — b3), navmesh 경로 마지막 조각의 움직이는 목표 Actor, Preview World 조용.

### 42.20 CM16b2 구현 리뷰 반영

- H-1: 이동 중 crowd 거부(`OnCrowdRejected` — 다시 만들 때 자리·반경 상한 초과)는 진행 중 이동을 Warning `CrowdFollowingComponent #{Slot} was rejected by the navigation crowd; the move is aborted` 뒤 `Aborted`·`InvalidPath`로 끝낸다. 부모 경로 추종으로 넘기면 string pulling을 생략한 점 둘 경로를 직선으로 걸어 벽을 지난다(UE에는 거부가 없다 — 차이 23).
- M-1: 시험 넷을 더했다(22개): 이동 중 거부 → Aborted·Warning 한 번, 다시 찾기 질의가 있는 이동은 navmesh 다시 짓기 뒤 끝에 닿음(`OnCrowdReset`·다시 찾기), 최대 속력 0 → `Blocked`, Initialize 전 이동 Warning 한 번. 두 agent 마주 걷기는 회피를 보지 않는다(그룹 0 — 회피 판별은 미룬 CMC 장면 시험). 남은 미룬 시험은 42.19절 목록에서 위 넷을 뺀 것이다(link 조각 끝 조정, 제외 area filter, 멈춤 중 crowd 다시 만들기, 통로 ≤ 2 다음 조각 등).
- L-1: 소멸자는 World를 부르지 않는다 — 등록이 남았으면 Error만 낸다(`OnUnregister`·`Cleanup`이 풀었어야 한다).
- L-2: 파괴 요청 뒤(정리 단계 `OnUnregister` 전) crowd hook(`ApplyCrowdVelocity`·`OnCrowdPolyChanged`·`OnCrowdCustomLinkStarted`·`OnCrowdReset`·`OnCrowdRejected`의 끝내기)은 무시한다.
- L-3: 이동이 `IRvoAvoidance`가 아니면 그룹이 0이라 crowd 안에서 아무도 피하지 않는다(UE와 같은 한계 — 42.5.3절).
- 시험 중 찾음: navmesh 다시 짓기 직후 crowd 넘기기 실패를 `InvalidPath`로 끝내 다시 찾기 질의가 있는 이동도 끊겼다. crowd 넘기기 실패가 잠깐의 대기면 이동을 남긴다 — crowd를 다시 만드는 중(`NavCrowd::IsRebuildPending()` — [Navigation](../Navigation/07-Crowd.ko.md) 7.3절 개정 92, `OnCrowdReset`이 조각을 다시 건다)이거나, 옛 navmesh 빌드 경로를 관찰 중(다시 찾은 경로가 조각을 다시 건다)이면. 그 밖은 42.5.5절 그대로 Warning 뒤 다시 찾기 대기면 유지, 아니면 `InvalidPath`다.
- L-4: Initialize 없이 받은 이동(재생성 뒤 다시 Initialize하지 않음 등)은 crowd 밖이고 컴포넌트마다 한 번 Warning `CrowdFollowingComponent #{Slot} moves before Initialize; crowd simulation is off until Initialize`.
- 재확인 L-a·L-b·L-c: crowd를 만들지 못하는 동안(만들기 실패 다시 시도)은 넘기기가 대기라 이동은 속도 없이 기다리다 막힘 감지가 `Blocked`로 끝낸다(Navigation 7.3절). 거부는 표지만 세우고 끝내기는 다음 경로 추종 Tick(`UpdatePathSegment` 처음)이 한다 — crowd Tick 안에서 게임 hook(`requestFinished`·brain 메시지)을 부르지 않는다. 등록이 남은 채 소멸하면 `platform::Fatal`이다(다음 crowd Tick이 풀린 주소를 부른다 — 계약 위반).

### 42.21 CM16b2 미룬 시험 보강

- 더한 시험 넷(26개): 떨어지는 중 crowd 속도 무시·`affectFallingVelocity`면 넣음·move focus는 이동 대상 전방(시험 이동의 `IsFalling` 흉내), navmesh 경로 마지막 조각의 움직이는 목표 Actor(`CrowdTrackMovingGoal`이 목표 이동만큼 옮고 `OnCrowdMovingGoalUpdated`가 목적지, 직선 경로는 쓰지 않음), 멈춘 동안 navmesh 다시 짓기(다시 찾기 질의 — 멈춘 채 남고 재개하면 새 경로로 도착), 제외 area filter로 찾은 경로(가운데 Obstacle volume을 지나지 않고 도착).
- 제외 area 시험은 처음 장면에서 filter를 crowd에 넘기지 않아도 통과했다. 원인은 crowd 가시 최적화가 기본으로 통로 시작 poly의 area 안에서만 raycast한다는 것이다(UE `bSingleAreaVisibilityOptimization` — agent filter 대신 그 area만 지나는 filter). 그래서 Obstacle area로는 filter와 상관없이 질러가지 않는다(추적 빌드로 raycast가 영역 경계에서 멈춤을 확인). 시험은 `SetSingleAreaVisibilityOptimization(false)`로 끄고 agent 둘을 차례로 걷게 한다 — filter 없이 넘긴 대조 agent는 기본 filter(Obstacle 통과)로 영역을 질러가고, 제외 filter를 넘긴 agent는 지나지 않는다. filter 전달을 빼면 실패함을 확인했다. crowd가 받은 filter로 비용·제외를 적용하는 것은 Navigation `NavCrowdManagerTests`의 filter 칸 시험이 본다.
- 더한 시험(2026-12-16): crowd 없는 Preview World는 조용하다(`CrowdFollowing_NoCrowdWarnsOnce`의 Preview 갈래 — 등록 없음·실효 Disabled·Warning 늘지 않음). 다시 빙의 → 다시 등록은 CM16b3 시험(42.23절)이 본다.
- 더한 시험(통로 ≤ 2 → 다음 조각): 긴 경로 요청 직후 crowd hook `OnCrowdPolyChanged`를 직접 부른다 — 남은 통로 셋이면 마지막 poly 번호만 옮기고, 둘이면 다음 조각(그 poly에서 시작), 조각마다 끝 근처 poly를 알리면 시작이 늘며 마지막 조각에 닿고, 마지막 조각 안 더 뒤 poly를 알려도 조각을 다시 걸지 않는다. 판정 논리만 본다(남은 통로 수는 시험이 준다). 첫 넘김 뒤에도 조각이 남도록 긴 경로 시험의 두 배 바닥을 쓴다. 경계를 `< 2`로 바꾸거나 마지막 조각 관문을 빼면 실패함을 확인했다(리뷰 M-1·M-2). Preview 갈래 시험은 Game World fixture를 블록으로 끝낸 뒤 시작한다(engine 하나씩 — 리뷰 L-1).
- 더한 시험(link 앞뒤 조각 조정): 긴 왼쪽·오른쪽 바닥 사이 틈을 link가 건너 통로 L번이 link인 장면에서 hook으로 조각 시작을 L − 15(끝이 link → 끝 − 1), L − 14(끝 바로 앞이 link → 끝 − 2), L(시작이 link → 시작 − 1)로 옮긴다 — 앞 둘은 조각 목표가 L − 1 poly 중심, 마지막은 조각 시작 L − 1. 세 조정을 빼면 세 확인이 모두 실패함을 확인했다. 연달은 두 link(끝 − 3)는 Detour 통로에 생기지 않는다(아래).
- 더한 시험(custom link 시작·끝): 틈을 건너는 smart link(처리기 `SetMoveReachedLink`를 묶어 이동을 맡음)를 crowd로 지난다 — 닿으면 처리기가 한 번(그 경로 추종으로) 불리고 지금 custom link가 그 link, 맡은 동안 움직이지 않고 끝나지 않음, `FinishUsingCustomLink` 뒤 link를 지나 Success로 도착. crowd 끝 알림(`OnAgentFinishedCustomLink`)을 빼면 도착하지 못해 실패함을 확인했다.
- 더한 시험(Character 회피 그룹 — `CrowdCharacterAvoidanceTests.cpp`): 물리 바닥 위 navmesh에서 `CrowdAiController`가 조종하는 Character 둘이 같은 줄을 마주 걷는다(캐릭터 이동 시험 Fixture에 navigation 선택지를 더함). 기본 그룹(Group0, 모든 그룹을 피함)이 crowd agent에 가고 둘이 각각 약 35 cm 비켜 닿지 않고 Success로 도착한다. b를 Group1에 두고 둘 다 Group0만 피하면 a는 b를 이웃으로 보지 않아 곧게(옆 0) 걷고 b만 비킨다 — Detour 회피는 상대도 절반을 비킨다고 보므로 한쪽만 피하면 더 가까워진다(UE와 같다). 피할 그룹을 0으로 넘기면 두 시험이, Detour 이웃 목록의 그룹 거르기를 빼면 한쪽 회피 시험이 실패함을 확인했다. 설정 문맥 없는 시험 World엔 충돌 profile 표가 없어 경계 volume의 'NoCollision'이 custom 값(막음)으로 남는다(CollisionData 5절) — 그대로면 Character가 volume 윗면에 서서 도착 판정의 높이 차로 Blocked가 된다. 그래서 navigation을 쓰는 캐릭터 Fixture는 엔진 기본과 같은 'NoCollision' profile 층을 얹은 설정 문맥을 Engine에 넘긴다(나머지 profile은 custom 값 — 리뷰 M-1).
- 연달은 두 link(끝 − 3)는 시험하지 않는다: 둘 다면 통로 끝과 그 앞 poly가 모두 off-mesh 연결이어야 하는데, Detour off-mesh 연결 poly는 끝점에서 바닥 poly에만 이어지고(`baseOffMeshLinks`·`connectExtOffMeshLinks`가 찾는 `findNearestPolyInTile`·`queryPolygonsInTile`에 off-mesh poly가 걸리지 않음 — BV tree는 바닥 poly만 담고 없을 때는 off-mesh poly를 건너뜀) Rocks port엔 segment link가 없어 그런 통로가 생기지 않는다. 판정 코드는 UE 차례대로 둔다(두 판정은 앞 시험이 따로 본다). CM16b2 미룬 시험은 끝났다.

### 42.22 CM16a2 미룬 시험 보강

- 더한 시험 다섯(Navigation `NavModifierComponentTests.cpp`): Editor World 등록(첫 `Rebuild` 훑기에 듦)·주인 이동 따라감·증분 = 전체, 주인 scale 음수(−1, −1, 1)도 칠한 자리가 같음, `EndPlay` 뒤 nav 관여 대기·tile 대기 0(게임을 끝내는 중 통지는 버림 — 해제가 정리 중에 오는지는 보지 않는다), spline(주인 root) 파괴 → 다시 모아 관이 지워지고 못 찾음 Warning은 컴포넌트마다 한 번(다시 모아도 그대로), spline scale 음수도 관을 칠함.
- 시험에서 본 것: 시험 도우미의 전체 빌드 비교(`CollectNavGeometry` — 수집 Warning 표 없음)는 못 찾은 spline마다 Warning을 또 낸다(42.14절 — 표가 null이면 매번). Warning 수는 그 비교 전에 센다.
- 더한 시험 넷: 색인 채우기 전(BeginPlay 전) 등록 — 첫 빌드에 들고 대기 0·다음 Tick 다시 모으지 않음, 키가 다른 agent 둘 — 바닥 위 140–160 cm 상자는 키 200 agent navmesh만 칠함(agent마다 자기 키로 넓힌다), 미루는 이동 범위(`ScopedMovementUpdate`) — 범위 안 두 번 이동은 끝날 때 한 번 따르고 되돌린 범위는 따르지 않음, spline modifier Editor World — 첫 `Rebuild`에 들고 점 바꿈을 따름(시험 NavModifierComponent 19·SplineNavModifier 15).
- 더한 시험(convex 원소 위치): 시험용 Primitive가 원소 하나를 convex로 낸다 — 점 x 0–20·y ±5·z ±3(AABB 중심 (10, 0, 0)), 원소 center (40, 0, 0)·yaw 90°. 칠한 상자는 center + rotation · AABB 중심 = (40, 10, 0)이고 축 정렬 AABB 반크기 (5, 10, 3)이다 — center나 AABB 중심 어느 쪽을 빼먹어도(UE는 원소 위치를 빼먹는다 — 차이 7) 실패한다.
- 더한 시험(`EndingPlay` 중 해제): 정리 hook에서 살아 있는 modifier를 새로 고치고 그 주인을 파괴하는 시험 Actor로 게임을 끝낸다 — 파괴 성공, Dynamic은 nav 관여 대기·tile 대기 0. 끝난 뒤 상태는 `OnWorldEndPlay`가 Actor 정리 뒤 dirty 영역·대기를 비워 관문이 없어도 같으므로, 끝내는 동안 나온 로그로 두 관문을 가린다: Dynamic은 과대 dirty 영역 Warning(설정 `dirtyAreaWarningSizeThreshold` 1 — `PushElementDirty`가 영역을 쌓기 전에 낸다) 0번, Static은 "빌드 뒤 바뀜" Info(`AcceptsRelevantChange`) 0번. 해제·바뀜의 `EndingPlay` 관문을 빼면 두 갈래가 모두 실패함을 확인했다.
- 더한 시험(link 주인 통지): 주인 root가 `NavLinkComponent`인 Actor의 modifier — `SetLink`(값 바뀜, 이동 아님 — root 변환 구독이 끼지 않음) 뒤 수집이 한 번 는다. 주인 따라가기(`QueueOwnerRelevant`)를 link 갈래 뒤로 옮기면 실패함을 확인했다.
- 더한 시험(수집 OutOfMemory 재시도): 첫 수집만 `OutOfMemory`인 시험 modifier를 게임 중 등록 — Warning "nav relevant collection" 한 번, 다음 Tick 전체 다시 짓기의 두 번째 수집이 칠한다. 다시 짓기 요청을 빼면 실패함을 확인했다.
- CM16a2 미룬 시험은 끝났다.

### 42.23 CM16b3 crowd AI 컨트롤러

Prefab 16.40절(PF1f — 상속 subobject 형 교체, `SubobjectClass` 지정자)이 끝나 ERD145의 대기가 풀렸다.

- **형**: `Gameplay/Ai/CrowdAiController.h` `CrowdAiController : AiController`(UE `ADetourCrowdAIController` —
  생성자의 `SetDefaultSubobjectClass<UCrowdFollowingComponent>(TEXT("PathFollowingComponent"))`가 전부다).
  선언은 `ROCKS_CLASS(WorldOnly, SubobjectClass(pathFollowing = "::rocks::CrowdFollowingComponent"))`이고
  `CrowdFollowingComponent.h`를 클래스보다 먼저 include한다(16.40절 철자 규칙). 파생을 막지 않는다(UE도 Blueprint
  파생을 받는다). 형 id는 `ids add --type rocks::CrowdAiController`.
- **동작**: 새 코드는 없다. `AiController`는 빙의 때 자기 `pathFollowing`에 `Initialize`, 빙의 해제 때 `Cleanup`을
  부르고(둘 다 virtual) 이동(`MoveTo`·`MoveToLocation`·`MoveToActor`, BT `MoveTo`, `AiTaskMoveTo`)과
  `IsFollowingAPath`를 그 필드로 한다. 생성 형이 `CrowdFollowingComponent`이므로 빙의하면 crowd에 등록하고 이동은
  crowd 조향으로, 빙의 해제는 crowd에서 뺀다. 다시 빙의하면 다시 등록한다(42.19절 미룬 시험 "다시 빙의 → 다시
  등록"). Pawn 이동 하나를 경로 추종 하나가 가지므로 b1의 `SetNavMovement` 넘겨받기 Warning은 나지 않는다.
- **42.5절 b2 쓰임 정리**: AI 이동을 crowd로 보내려면 `CrowdAiController`(또는 그 파생)를 쓴다. Pawn 소유
  `CrowdFollowingComponent`(b2)는 AI가 아닌 이동·시험·도구용으로 남는다.
- **시험**(`Gameplay/Tests/CrowdFollowingComponentTests.cpp` — 같은 navmesh 장면):
  - 생성한 컨트롤러의 `pathFollowing` 실제 형이 `CrowdFollowingComponent`다.
  - 빙의 → crowd agent 하나 늚, `MoveToLocation`이 crowd로 목표에 닿는다(crowd 시뮬레이션 상태 `Enabled`·
    넘겨받기 Warning 0번).
  - 빙의 해제 → agent 줄어듦, 다시 빙의 → 다시 늚.
- **리뷰 반영**:
  - crowd를 거쳤다는 관찰은 이동 중 crowd 이동 방향(`CrowdAgentMoveDirection` — crowd 갱신 hook `UpdateCachedDirections`만 정한다)이 목표 쪽인지로 한다. 직접 이동 속도 수는 부모 경로 추종도 쓰므로 증거가 아니다.
  - BT `MoveTo`(→ `AiTaskMoveTo`) 시험(`Ai/Tests/BtMoveNodeTests.cpp` `BtTaskMoveTo_CrowdAiController` — `SpawnMoveAgent<CrowdAiController>`): crowd 등록·이동 중 crowd 방향·목표 도착·task 끝. crowd는 navmesh를 지은 다음 Tick에 생기므로 빙의 전에 frame을 흘린다.
  - 바꾼 subobject의 저장·다시 읽기는 이 클래스로 따로 시험하지 않는다. 메커니즘은 World 시험(`SubobjectClass_LevelRoundTripKeepsTypeAndDerivedValues` 등)이 덮고, 이 클래스만의 위험(교체 형 철자·include 순서)은 빌드 검사와 생성 형 확인(위 시험의 crowd 형 변환)이 잡는다.
- ERD145는 풀렸다(대기 끝).

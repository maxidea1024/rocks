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
| CM16b | `CrowdFollowingComponent`(42.5절 — 상세는 착수 전에) | NV crowd(`NavCrowdManager`·World `NavCrowdAgent`), CR39 경로 추종 |
| CM16c | 디버그 그리기 `NavMeshDrawComponent`·`NavLinkDrawComponent`·`NavTestDrawComponent`·`GameplayDebugDrawComponent`·`EqsDrawComponent` | CR23(렌더 RS13) — 막힘 |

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

### 42.5 crowd 따라가기(CM16b 개요)

`CrowdFollowingComponent : PathFollowingComponent`(UE `UCrowdFollowingComponent`) — 경로 추종 대신 Navigation crowd가 속도를 정한다. World `NavCrowdAgent` 구현(crowd 등록·매개변수·상태·custom link 시작 hook `OnCrowdCustomLinkStarted` — AiRuntime 10장), 회피 무게·분리·경로 최적화 설정, crowd 시뮬레이션 상태(`ECrowdSimulationState`). 상세는 착수 전에.

### 42.6 결정

| 번호 | 결정 | 이유 |
|---|---|---|
| ERD140 | CM16을 a1(invoker)·a2(nav 관여·modifier)·b(crowd)·c(디버그 그리기 — CR23 대기)로 나눈다 | 선행이 다르다. a2는 Navigation 개정, c는 렌더 RS13을 기다린다 |
| ERD141 | invoker 활성은 `enabled`다(OnEnable 등록·OnDisable 해제) | ER 23장 — UE `Activate`·`Deactivate` 대응 |
| ERD142 | nav 관여 component 수명은 등록(`OnRegister`·`OnUnregister`)이다 — `enabled`와 무관 | UE도 등록 수명이고 Activation을 숨긴다. Editor World에서도 modifier가 navmesh에 보인다 |
| ERD143 | modifier 모양은 주인 body 원소에서 오고 주인 Primitive 바뀜·root 변환 사건으로 다시 모은다 | UE 모양 규칙 그대로, 따라가기는 Navigation ND58·ND60 |
| ERD144 | spline modifier는 World 종류와 상관없이 spline 바뀜을 따른다(`updateNavDataOnSplineChange`) | UE는 편집기 Tick만 — 게임 중 spline 바꾸기가 navmesh에 닿지 않는다 |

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
| 13 | `bUpdateNavDataOnSplineChange` 거짓이어도 spline이 새로 유효해지면 다시 모음(편집기 Tick) | 플래그 거짓 중 나중에 등록된 spline은 `UpdateNavigationWithComponentData`까지 따르지 않음(플래그 참이면 따름) | 통지 판정 `FollowsChangeOf`는 원천만 보고 등록·값 바뀜을 가르지 않는다 |

### 42.8 시험

`Navigation/Tests/NavigationSubsystemTests.cpp`(CM16a1 — subsystem 시험 fixture를 쓴다): 켜면 등록(`InvokerCount` 1, 반경·agent 값), 끄면 해제, 켜진 채 `SetGenerationRadii`면 새 값으로 다시 등록, 꺼진 채면 값만(다시 켜면 새 값), 잘못된 반경은 Warning 뒤 InvalidArgument·getter·등록 그대로, agent 마스크 전달, component 파괴 → 해제, 같은 Actor component 둘(어느 쪽을 꺼도 해제, 남은 쪽은 다시 켤 때 등록), Actor 끄기·켜기 → 해제·재등록, 꺼진 Actor에서 반경 바꾸기·파괴 → 등록 없음, 처음부터 꺼진 component → 등록 없음, navigation 없는 게임 World Warning 한 번, Preview World는 조용.

`Navigation/Tests/NavModifierComponentTests.cpp`(CM16a2a — navmesh 장면, Dynamic): 주인 상자 Primitive 둘레 Null modifier → 그 자리 투영 실패·경로 우회, 45° 돌린 주인 → Convex(축 정렬이면 AABB), 충돌 없는 주인 → failsafe 상자(Actor 회전), area Obstacle·바꾸기, 모르는 area 이름·바꾸기 Null → Warning 한 번·없음, Default·바꾸기 없음 → 없음, 일반 SceneComponent root 주인 이동 → 칠한 자리가 따라감, 주인 상자 크기 바뀜·충돌 끔 → 따라감, `SetNavigationRelevancy(false)`·component 파괴 → 지워짐, `SetArea` → 비용 바뀜, 한 프레임 여러 이동 → 수집 한 번(dirty 영역 수), `includeAgentHeight` 참·거짓(바닥 위 agent 높이 안 주인), `DynamicModifiersOnly`는 따르고 `Static`은 빌드 뒤 Info 한 번, Editor World 등록, 처음 빌드 훑기에 든 modifier, 원소 종류별 반크기(구·상자·캡슐 원통 길이·퇴화 캡슐 0·원기둥·convex 원소 위치), 음수 scale, root 아닌 주인 Primitive 상대 이동(Dynamic 형상 Primitive는 표지가 켜져 따름, `DynamicModifiersOnly`는 따르지 않음 — 한계 단언, `RefreshNavigationModifiers`로 반영), `EndingPlay` 중 해제 → dirty·Warning 없음, 같은 프레임 등록 → 해제 → 수집·dirty 없음, 색인 채우기 전 등록 → 첫 빌드 훑기에 듦·대기 버림, 한 프레임 `RefreshNavigationModifiers` 여러 번 → 수집 한 번, link 주인 Primitive 통지에서도 따라감, 수집 오류 격리(한 component `NotFound`여도 다른 component는 칠함), root 바꾸기 → 다음 대기 처리에서 새 root 구독.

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

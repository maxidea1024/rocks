# 엔진 런타임 — 42. AI·내비 컴포넌트(CM16)

[목차](README.ko.md)

## 42. AI·내비 컴포넌트(CM16)

[컴포넌트 도입](../ComponentCatalog/08-OutsideFolder.ko.md) 8.5절 CM16 묶음의 상세다. 선행 CR30(내비게이션)·CR39(AI 컨트롤러)·CR31(AI 런타임)은 끝났다. 구조와 기본값은 UE 5.8 `NavigationSystem/Private/{NavRelevantComponent,NavModifierComponent,SplineNavModifierComponent,NavigationInvokerComponent}.cpp`, `AIModule/Private/Navigation/CrowdFollowingComponent.cpp`를 따른다.

### 42.1 나눔

| 단계 | 내용 | 선행 |
|---|---|---|
| CM16a1 | `NavigationInvokerComponent`(42.3절) | NV4c invoker 표 |
| CM16a2 | `NavRelevantComponent`·`NavModifierComponent`·`SplineNavModifierComponent`(42.4절 — 상세는 착수 전에) | Navigation 비Primitive nav 요소(Navigation 개정), CM5 `SplineComponent` |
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

### 42.4 nav 관여 컴포넌트(CM16a2 개요)

- `NavRelevantComponent`(UE `UNavRelevantComponent`): Primitive가 아닌 nav 입력의 기반이다. `navigationRelevant`, 경계 계산(기본은 주인 위치 둘레 100 cm 상자), `SetNavigationRelevancy`·`ForceNavigationRelevancy`·`RefreshNavigationModifiers`.
- `NavModifierComponent`(UE `UNavModifierComponent`): `area`(Name — 비면 Null)·`areaToReplace`·`failsafeExtent`(100,100,100)·`includeAgentHeight`(참). 주인의 충돌 켬·nav 관여 Primitive의 body 원소마다 돌린 상자 modifier, 없으면 failsafe 상자. 주인 root가 움직이면 다시 계산한다.
- `SplineNavModifierComponent`(UE `USplineNavModifierComponent`): 주인의 `SplineComponent`를 따라 띠 모양 modifier.
- Navigation 쪽 몫(Navigation 개정으로 먼저 정한다): `NavElementIndex`는 component handle을 열쇠로 써서 종류와 무관하다. Primitive에 묶인 것은 World → Navigation 통지 `NavigationSystem::OnNavigationElementChanged(PrimitiveComponent&, …)`·보내는 쪽 `PrimitiveComponent::SendNavigationElementChange`와 분류·수집(Primitive body 읽기)이다. 그래서
  1. `NavRelevantComponent`가 Navigation 모듈에 있으므로 World virtual은 바꾸지 않고 Navigation 안에 비Primitive 요소 경로를 둔다 — subsystem `RegisterNavRelevant`·`UpdateNavRelevant`·`UnregisterNavRelevant`(component가 직접 부름), 새 `NavElementKind`(component modifier), 수집이 component에 modifier 상자·area를 묻는 갈래.
  2. 주인 root 이동 감지는 World 변경이 필요하다 — `SceneComponent`에는 가상 `OnTransformUpdated`만 있고 다른 객체가 구독할 사건이 없다(UE는 `USceneComponent::TransformUpdated` delegate를 구독한다). World에 `transformUpdated` Event를 두거나 navigation 추적 표지를 비Primitive로 넓힌다.
  3. body 원소마다 상자를 만들 주인 Primitive body 형상 읽기 API.
  4. modifier `includeAgentHeight`(Navigation 4.4절 차이 17 — "필요해지면 더한다")를 받는다.

### 42.5 crowd 따라가기(CM16b 개요)

`CrowdFollowingComponent : PathFollowingComponent`(UE `UCrowdFollowingComponent`) — 경로 추종 대신 Navigation crowd가 속도를 정한다. World `NavCrowdAgent` 구현(crowd 등록·매개변수·상태·custom link 시작 hook `OnCrowdCustomLinkStarted` — AiRuntime 10장), 회피 무게·분리·경로 최적화 설정, crowd 시뮬레이션 상태(`ECrowdSimulationState`). 상세는 착수 전에.

### 42.6 결정

| 번호 | 결정 | 이유 |
|---|---|---|
| ERD140 | CM16을 a1(invoker)·a2(nav 관여·modifier)·b(crowd)·c(디버그 그리기 — CR23 대기)로 나눈다 | 선행이 다르다. a2는 Navigation 개정, c는 렌더 RS13을 기다린다 |
| ERD141 | invoker 활성은 `enabled`다(OnEnable 등록·OnDisable 해제) | ER 23장 — UE `Activate`·`Deactivate` 대응 |

### 42.7 UE와 다른 점

| 번호 | UE | Rocks | 이유 |
|---|---|---|---|
| 1 | `SetGenerationRadii`가 등록된 값을 바꾸지 않음(다시 켤 때까지 옛 값) | 켜져 있으면 다시 등록 | 주석 약속(다음 갱신에 쓴다)과 다른 결함(AiRuntime AID78) |
| 2 | navigation 없는 World에서 조용히 아무것도 하지 않음 | Game·Tryout World면 component마다 한 번 Warning(Preview·Inactive는 조용) | 게임 World에 없는 것은 설정 문제다 |
| 3 | `Priority` | 없음 | Navigation 4.4절 차이 23 |
| 4 | 게임이 아닌 World에서도 등록 때 자동 활성(Editor World에서 등록) | Editor World는 `OnEnable`이 오지 않아 등록하지 않음 | ER 23장 활성 규칙. Editor World는 invoker와 상관없이 전체를 짓는다(Navigation 차이 24) — 대기 정렬만 다르다 |
| 5 | 잘못된 반경을 clamp | Warning 뒤 거부(값 그대로) | Navigation 4.4절 차이 23 |

### 42.8 시험

`Navigation/Tests/NavigationSubsystemTests.cpp`(CM16a1 — subsystem 시험 fixture를 쓴다): 켜면 등록(`InvokerCount` 1, 반경·agent 값), 끄면 해제, 켜진 채 `SetGenerationRadii`면 새 값으로 다시 등록, 꺼진 채면 값만(다시 켜면 새 값), 잘못된 반경은 Warning 뒤 InvalidArgument·getter·등록 그대로, agent 마스크 전달, component 파괴 → 해제, 같은 Actor component 둘(어느 쪽을 꺼도 해제, 남은 쪽은 다시 켤 때 등록), Actor 끄기·켜기 → 해제·재등록, 꺼진 Actor에서 반경 바꾸기·파괴 → 등록 없음, 처음부터 꺼진 component → 등록 없음, navigation 없는 게임 World Warning 한 번, Preview World는 조용.

### 42.9 CM16a1 구현 반영

- 파일: `Navigation/NavigationInvokerComponent.h`·`Private/NavigationInvokerComponent.cpp`. 반경 기본값은 `NavInvokerSettings.h`의 `NavInvokerDefaultGenerationRadius`·`NavInvokerDefaultRemovalRadius`를 float로 쓴다.
- 시험이 등록 값을 보도록 `NavigationWorldSubsystem::FindNavigationInvoker(actor) → const NavInvokerSettings*`(없으면 null — 다음 등록·해제까지 유효)를 더했다.

### 42.10 CM16a1 리뷰 반영

- 반경 바꾸기는 `invokerRegistered_`(OnEnable 등록 성공 ~ OnDisable)일 때만 다시 등록한다 — `IsEnabled()`는 요청 표지라 꺼진 Actor·Editor World·생성 중에 풀 쪽 없는 등록이 남았다.
- navigation 없음 Warning은 Game·Tryout World만(차이 2).
- `SetGenerationRadii`는 먼저 검사해 거부하면 값을 그대로 둔다(공용 `NavInvokerRadiusValid` — subsystem 검사와 같은 함수). `Result<void>`를 돌려준다.
- 42.4절에 CM16a2의 Navigation 개정 범위 넷을 적었다. `FindNavigationInvoker` 주석의 수명을 고쳤다(다음 navigation 변경 또는 Tick까지).
- 시험 보강(42.8절).

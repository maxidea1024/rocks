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
- **활성**: UE `bAutoActivate`·`Activate`·`Deactivate`는 Rocks `enabled`다(ER 23장). `OnEnable`이 주인 Actor를 `NavigationWorldSubsystem::RegisterNavigationInvoker(owner, {생성 반경, 제거 반경, agent})`로 등록하고 `OnDisable`이 `UnregisterNavigationInvoker(owner)`다. 등록 오류는 subsystem이 Warning을 남긴다(반경·Actor 검사). World에 navigation subsystem이 없으면 Warning `NavigationInvokerComponent has no navigation system to register with (World {World})`을 component마다 한 번 남긴다(UE는 조용히 아무것도 하지 않는다).
- **`SetGenerationRadii(generation, removal)`**(UE): 두 필드를 바꾸고, 켜져 있으면 다시 등록한다(같은 Actor 등록은 값을 바꾼다 — 다음 갱신부터). UE는 등록 때 반경을 복사해 두므로 다시 켜기 전까지 새 값이 쓰이지 않는다(차이 1).
- **navigation 다시 시작**: UE는 navigation init마다 다시 등록한다(`OnNavigationInitStart`). Rocks subsystem은 `OnWorldEndPlay`·`Deinitialize`에서만 표를 비우고 그 뒤 component는 다시 켜질 때 등록한다 — 따로 구독하지 않는다.
- 같은 Actor에 invoker component가 둘이면 Actor 하나로 등록되어 나중에 켜진 값이 이긴다(UE와 같다 — 표 열쇠가 Actor다). 하나를 끄면 Actor 등록이 풀린다(UE와 같다).
- 게터 `GenerationRadius()`·`RemovalRadius()`(UE `GetGenerationRadius`·`GetRemovalRadius`).

### 42.4 nav 관여 컴포넌트(CM16a2 개요)

- `NavRelevantComponent`(UE `UNavRelevantComponent`): Primitive가 아닌 nav 입력의 기반이다. `navigationRelevant`, 경계 계산(기본은 주인 위치 둘레 100 cm 상자), `SetNavigationRelevancy`·`ForceNavigationRelevancy`·`RefreshNavigationModifiers`.
- `NavModifierComponent`(UE `UNavModifierComponent`): `area`(Name — 비면 Null)·`areaToReplace`·`failsafeExtent`(100,100,100)·`includeAgentHeight`(참). 주인의 충돌 켬·nav 관여 Primitive의 body 원소마다 돌린 상자 modifier, 없으면 failsafe 상자. 주인 root가 움직이면 다시 계산한다.
- `SplineNavModifierComponent`(UE `USplineNavModifierComponent`): 주인의 `SplineComponent`를 따라 띠 모양 modifier.
- Navigation 쪽 몫: nav 요소 색인과 수집이 Primitive만 받는다(Navigation 2.4·4.4절 ND13). 비Primitive 요소 종류(통지·AABB·modifier 수집)와 modifier `includeAgentHeight`(Navigation 4.4절 차이 17 — "필요해지면 더한다")를 Navigation 개정으로 먼저 정한다.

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
| 2 | navigation 없는 World에서 조용히 아무것도 하지 않음 | component마다 한 번 Warning | 원인을 남긴다 |
| 3 | `Priority` | 없음 | Navigation 4.4절 차이 23 |

### 42.8 시험

`Navigation/Tests/NavigationSubsystemTests.cpp`(CM16a1 — subsystem 시험 fixture를 쓴다): 켜면 등록(`InvokerCount` 1, 반경·agent 값), 끄면 해제, 켜진 채 `SetGenerationRadii`면 새 값으로 다시 등록, 꺼진 채면 값만(다시 켜면 새 값), navigation 없는 World Warning 한 번, 잘못된 반경은 subsystem Warning 뒤 옛 등록 그대로, 같은 Actor component 둘.

### 42.9 CM16a1 구현 반영

- 파일: `Navigation/NavigationInvokerComponent.h`·`Private/NavigationInvokerComponent.cpp`. 반경 기본값은 `NavInvokerSettings.h`의 `NavInvokerDefaultGenerationRadius`·`NavInvokerDefaultRemovalRadius`를 float로 쓴다.
- 시험이 등록 값을 보도록 `NavigationWorldSubsystem::FindNavigationInvoker(actor) → const NavInvokerSettings*`(없으면 null — 다음 등록·해제까지 유효)를 더했다.

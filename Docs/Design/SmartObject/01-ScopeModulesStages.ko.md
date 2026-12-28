# Smart Object — 1. 범위·모듈·단계·결정

[목차](README.ko.md)

## 1. 범위와 구조

### 1.1 하는 것

- 자리(slot)와 쓰는 방법을 데이터로 적은 에셋 `SmartObjectDefinition`.
- 자리를 찾고 예약하고 비우는 World subsystem `SmartObjectSubsystem`.
- 자리를 골라도 되는지 보는 조건 식(`WorldConditions` 모듈). Smart Object 밖에서도 쓴다.
- 자리로 가는 입구를 고르고 navmesh·바닥·겹침으로 확인하기.
- 예약한 자리를 AI가 쓰는 AI task, behavior tree task, StateTree 스키마와 노드, EQS 생성기.
- 레벨 에디터의 자리 표시와 시험용 Actor, 콘솔 명령(8장).

### 1.2 하지 않는 것

| 항목 | 까닭 |
|---|---|
| UE `GameplayBehaviors` 플러그인(행동 객체를 돌리는 옛 방식) | 실험 플러그인이고 UE도 StateTree 상호작용으로 옮겼다. 같은 일을 6장이 한다(SMOD2) |
| Targeting System으로 찾기(`FindSmartObjectsInTargetingRequest`) | Rocks에 Targeting System이 없다. Actor 목록으로 찾기(4.7절)가 같은 결과를 낸다 |
| Mass 사용자(`FSmartObjectMassHandle` 등) | 군중 기반 CR52를 기다린다 |
| 에디터 정의 편집기 | Strata 몫이다. 편집에 쓸 데이터와 검사는 이 묶음이 준다 |
| 네트워크 복제 | 네트워킹 단계 몫이다. subsystem은 서버와 싱글 플레이에만 있고, 클라이언트 World에는 만들지 않는다(UE와 같다). 정의 참조와 handle의 복제는 그때 더한다 |
| 비운 Actor를 다시 만들기(`ETrySpawnActorIfDehydrated`·`FSmartObjectActorOwnerData`) | Mass 군중의 기능이라 CR52를 기다린다 |
| 전용 클라이언트 쿠킹에서 객체 조건을 빼기(`bShouldExcludePreConditionsOnDedicatedClient`) | 네트워킹 단계에서 클라이언트 쿠킹과 같이 한다 |
| 에디터 미리보기 값(정의의 `PreviewData`) | 정의 편집기를 만들 때 Strata와 같이 더한다 |
| montage 재생·contextual animation 노드 | 애니메이션 기반(CR42)을 기다린다 |

### 1.3 모듈

| 모듈(`Engine/Source/Runtime/`) | 하는 일 | 의존 |
|---|---|---|
| `WorldConditions` | 조건 식(UE `WorldConditions`) | ObjectRuntime |
| `SmartObjects` | 정의·subsystem·컴포넌트·입구·EQS(UE `SmartObjectsModule`) | WorldConditions, World, Tags, Gameplay, Ai, SpatialIndex, AssetRuntime, EngineAssets, PropertyBinding, ObjectSerialization, ContentHashing |
| `GameplayInteractions` | StateTree로 상호작용하기(UE `GameplayInteractionsModule`과 `GameplayBehaviorSmartObjectsModule`의 task), 스크립트 함수와 스크립트 조건(7.2절) | SmartObjects, StateTree, GameplayStateTree, Ai, ScriptRuntime |

스크립트 묶음은 `GameplayInteractions`에 둔다. `UseSmartObject`가 이 모듈의 AI task를 쓰므로 `SmartObjects`에 두면 순환이 된다. `WorldConditions`도 스크립트를 모른다.

`WorldConditions`는 World를 모른다. World·subsystem은 쓰는 쪽이 서비스로 준다(2.4절). StateTree의 객체 접근과 같은 길이다.

에셋과 실행 사본을 나눈다. 정의 에셋은 편집 데이터만 저장하고, 로드 쪽이 불변 사본 `SmartObjectTemplate`을 만든다. behavior tree(AID)·StateTree(SRD2)와 같다.

### 1.4 이름 대응

| UE | Rocks |
|---|---|
| `FWorldConditionBase` | `WorldCondition`(에셋 하위 객체) + `WorldRuntimeCondition`(실행) |
| `FWorldConditionQueryDefinition` | `WorldConditionQuery` |
| `FWorldConditionQuerySharedDefinition` | `WorldConditionTemplate` |
| `FWorldConditionQueryState` + `FWorldConditionContext` | `WorldConditionState` |
| `FWorldConditionContextData` | `WorldConditionContext` |
| `FWorldConditionResultInvalidationHandle` | `WorldConditionInvalidator` |
| `USmartObjectDefinition` | `SmartObjectDefinition` |
| `FSmartObjectHandle`·`FSmartObjectSlotHandle`·`FSmartObjectClaimHandle` | `SmartObjectHandle`·`SmartObjectSlotHandle`·`SmartObjectClaimHandle` |
| `MarkSlotAsClaimed`·`MarkSlotAsOccupied`·`MarkSlotAsFree` | `ClaimSlot`·`OccupySlot`·`ReleaseSlot` |
| `USmartObjectSubsystem` | `SmartObjectSubsystem` |
| `USmartObjectComponent`·`USmartObjectUserComponent` | `SmartObjectComponent`·`SmartObjectUserComponent` |
| `USmartObjectSlotValidationFilter` | `SmartObjectSlotValidationFilter` |
| `FSmartObjectSlotEntranceAnnotation` | `SmartObjectSlotEntrance` |
| `FSmartObjectSlotLinkAnnotation` | `SmartObjectSlotLink` |
| `FSmartObjectAnnotation_SlotUserCollision` | `SmartObjectSlotUserCollision` |
| `UGameplayInteractionSmartObjectBehaviorDefinition` | `StateTreeInteractionBehavior` |
| `UGameplayInteractionStateTreeSchema` | `InteractionStateTreeSchema` |
| `UAITask_UseGameplayInteraction` | `AiTaskUseSmartObject` |
| `UBTTask_FindAndUseGameplayBehaviorSmartObject` | `BtTaskFindAndUseSmartObject` |
| `ASmartObjectPersistentCollection` | `SmartObjectCollection` |
| `USmartObjectRenderingComponent` | `SmartObjectDrawComponent` |
| `ASmartObjectTestingActor`·`USmartObjectTest`·`USmartObjectSimpleQueryTest` | `SmartObjectTestActor`·`SmartObjectTest`·`SmartObjectQueryTest` |

### 1.5 단계

| 단계 | 내용 | 장 | 선행 |
|---|---|---|---|
| SMO0 | 이 설계 | 전체 | — |
| SMO1 | `WorldConditions` 모듈 | 2 | — |
| SMO2 | `SmartObjects` 모듈 골격, 정의 에셋, 실행 사본, 검사 | 3 | SMO1 |
| SMO3 | subsystem(등록·예약·점유·해제·켜고 끄기·태그·event·자리 값·찾기), `SmartObjectComponent` | 4.1–4.9 | SMO2 |
| SMO4 | 선택 조건 연결: 조건 스키마, 태그 조건 셋 | 4.10 | SMO3 |
| SMO5 | 입구·검증 filter·`SmartObjectUserComponent` | 5 | SMO3 |
| SMO6 | `GameplayInteractions`: 행동 정의, 스키마, 노드, AI task, behavior tree task | 6 | SMO3, SMO5 |
| SMO7 | EQS 생성기, Sparks 함수와 event | 7.1·7.2 | SMO4, SMO6 |
| SMO8a | 정의 매개변수와 컴포넌트마다 바꾸는 값 | 7.3 | SMO3 |
| SMO8b | 모음(언로드돼도 남는 객체) | 7.4 | SMO3 |
| SMO9 | 그리기, 편집 World에서 돌리기, 콘솔 명령, 시험용 Actor | 8 | SMO8b, CR23 |

### 1.6 결정

| ID | 결정 | 까닭 |
|---|---|---|
| SMOD1 | 조건은 에셋 하위 객체이고 동작은 실행 객체가 가진다. UE처럼 가상 함수를 가진 struct로 하지 않는다 | behavior tree·StateTree·EQS 노드와 같은 모양이라 에디터·쿠킹·Sparks가 그대로 쓴다. Rocks 리플렉션 struct는 가상 함수를 두지 않는다 |
| SMOD2 | 행동은 StateTree 상호작용 하나로 돌린다. 다른 방식은 `SmartObjectBehaviorDefinition`을 파생해 더한다 | 1.2절 |
| SMOD3 | 실행 handle은 번호와 세대다(UE는 GUID). 언로드돼도 남는 객체만 고정 id를 따로 가진다(7.4절) | 찾기·예약마다 GUID 해시를 하지 않는다. 옛 handle을 세대로 바로 안다 |
| SMOD4 | event를 보낸 뒤에는 객체·자리를 handle로 다시 찾는다. 부르는 동안 참조를 쥐지 않는다 | 받는 쪽이 그 객체를 없애거나 다시 예약할 수 있다. UE는 참조를 쥔 채 보낸다 |
| SMOD5 | 조건 활성화가 실패하면 식은 거짓이고 다음 평가 때 다시 시도한다 | UE는 실패한 상태를 비워 조건 수가 0이 되고, 그 뒤로 조건이 없는 것처럼 통과한다 |
| SMOD6 | 공간 색인은 `SpatialIndex`의 `LooseOctree`를 쓴다. UE의 선택 가능한 분할 클래스는 두지 않는다 | 이미 있는 모듈이다. 색인을 바꿔 끼울 요구가 없다 |
| SMOD7 | 찾은 결과의 순서는 등록 순서, 그다음 자리 번호다. 하나만 찾기는 첫 결과다 | UE는 격자 순서이고 마지막 것을 준다. 실행마다 같은 결과가 나와야 한다 |
| SMOD8 | 끄는 까닭 태그의 테이블은 World마다 둔다. 16개를 넘으면 오류다 | UE는 전역 테이블이다. 17번째 까닭은 mask가 0이 되어 조용히 무시되고 18번째에서 멈춘다 |
| SMOD9 | AI task는 자리에 입구가 있으면 입구로 간다. 없으면 자리로 간다 | UE는 자리 위치로만 가서, 입구는 노드가 따로 찾아야 한다. EIP 24.3절이 접근 경로를 정의에 넣으라고 한다 |
| SMOD10 | 모음 객체의 레벨이 언로드되면 점유한 자리는 중단하고 예약만 한 자리는 남긴다 | EIP 24.3절은 언로드 때 예약을 취소하라고 한다. 모음은 언로드된 객체를 미리 예약하려고 두는 것이라 예약만 예외로 한다. 상대 Actor가 없는 상호작용은 이어 갈 수 없다 |
| SMOD11 | 자리는 struct가 아니라 정의의 하위 객체다 | 자리마다 조건과 행동의 참조 배열이 있다. Rocks 리플렉션은 참조 배열을 든 struct의 배열을 받지 않는다(RMC2304) |

### 1.7 개정 이력

| 개정 | 내용 |
|---|---|
| 1 | 첫 설계(2026-12-23) |
| 2 | 독립 검토와 SMO1 구현 준비를 반영했다(2026-12-23). 조건의 연산·깊이·뒤집기를 조건 객체로 옮김(2.1절), 문맥 layout(2.2절), 평가 중 무효화(2.6절). 자리는 하위 객체(3.2절, SMOD11). 없애기·중단·점유의 순서와 되부르기 규칙(4.3–4.8절), World 시작과 끝(4.2절), 묶음이 바뀔 때의 조건(4.10절), 캡슐 규칙(5.4절), AI task가 끝나는 순서(6.3절), 노드 규칙(6.5절), 언로드·파괴·World 끝의 구분(7.4절, SMOD10), 스크립트 모듈(1.3절) |
| 3 | SMO1·SMO2 코드 리뷰를 반영했다(2026-12-23). 콜백 안의 되부르기와 서비스 형식 키(2.4·2.5절), 스키마를 하위 객체로 하고 새 정의를 채우는 함수(3.1절), 사라진 태그(3.4절), 만들기 오류의 목록과 알리는 규칙(3.6절), handle을 저장하지 않음(4.1절), 미루는 항목 둘(1.2절) |
| 4 | SMO3 구현에서 정했다(2026-12-23). World의 실제 정리 순서와 시작 실패, 네트워크 클라이언트(4.2절), 없앨 때 묶음을 푸는 자리(4.3절), 빼앗은 뒤의 재확인(4.4절), 이미 풀린 예약(4.5절), 알린 값으로 켜짐 event를 정함(4.6절), 컴포넌트의 정의 함수와 event 인자 이름(4.9절) |
| 5 | SMO3 코드 리뷰와 SMO4 구현을 반영했다(2026-12-23). 없애는 동안의 마지막 위치와 조건을 끝내는 때(4.3절), 꺼진 객체는 늘 거름과 색인 이동의 재시도(4.7절), 안쪽 event가 먼저 가는 규칙(4.8절), 등록한 동안 바뀐 에셋(4.9절), 사용자 값 짝짓기와 태그 구독, 빈 질의(4.10절). SMO4 코드 리뷰: 사용자 값은 Persistent data를 덮지 않음, 이동 실패는 한 번만 알림, 할당 실패와 짝 맞춤 시험(4.11절) |
| 6 | SMO5 구현에서 정했다(2026-12-23). filter 값은 생성자만 실행한 인스턴스에서 읽고 `profile`은 `String`이다(5.2절). 준비의 세부와 오류, `keepUpright`·`UpdateEntrance`·`QueryEntrances`의 규칙(5.4절), 입구·충돌·연결의 검사(3.6절), 음수 scale의 자리 위치(5.1절) |
| 7 | SMO6 구현에서 정했다(2026-12-23). 문맥 data `AiController`와 노드가 요구하는 스키마(6.1절), `InteractionRunner`의 미룬 멈춤과 없어지는 Actor(6.2절), 가까운 입구 고르기, 멈춘 동안의 이동, 끝내기를 미룬 task의 수명(6.3절), 질의 결과의 확인과 중단한 질의, 늘 기다리는 노드(6.4절), 노드의 시점과 태그 규칙(6.5절). Smart Object EQS item은 SMO6에서 먼저 만들었다(7.1절) |
| 8 | SMO7 구현에서 정했다(2026-12-23). 생성기의 사용자 규칙과 실패(7.1절), `World.System<T>()`로 얻는 `SmartObjectSystem`의 함수 목록, 끝을 알리는 `SmartObjectUse`, 스크립트 조건과 `ScriptWorldAccess`(7.2절) |
| 9 | SMO8a를 설계하고 구현했다(2026-12-23). 매개변수의 저장·적용·나눠 쓰기와 잘못된 binding의 목록(7.3절), StateTree와 같이 쓰는 경로·복사·바꾼 값의 규칙을 `PropertyBinding`으로 옮김. SMO8을 a·b로 나눔(1.5절). 스크립트의 `FindInActors`를 `FindInActor`로 바꿈(7.2절) |
| 10 | SMO8b를 설계하고 구현했다(2026-12-23). 모음은 쿠킹이 아니라 레벨 저장이 채운다. 이를 위해 컴포넌트에 저장 알림 `OnLevelSaving`을 더함(7.4절, LevelPackage 6.3절). 묶이지 않은 모음 객체의 점유는 `NotReady`, 정의가 다르면 새로 만듦, `WorldStreaming`에 기대지 않음(1.3절). SMO8a 코드 리뷰: 해시와 값을 모두 비교해 나눠 씀, `RejectedBindingValue`, 조건 스키마도 고정, 자리가 많은 정의, 정의에 없는 형식의 값(7.3절) |
| 11 | 정의가 다시 저장됐을 때를 정했다(2026-12-25). 등록한 객체는 쓰던 정의를 지키고 다음 등록이 새 정의를 쓴다(4.9절) |
| 12 | 편집기와 디버거가 읽는 함수를 더했다(2026-12-26). 객체 목록, 객체의 태그, 끈 까닭, 모음과 컴포넌트의 수(4.12절) |
| 13 | SMO9를 설계했다(2026-12-26). 자리의 표시 값, 그리기, 편집 World에서 돌리기, 콘솔 명령, 시험용 Actor(8장, SMOD12–SMOD14) |
| 14 | SMO9를 구현하고 코드 리뷰를 반영했다(2026-12-26). 고른 Actor의 모든 컴포넌트에 표시(8.3절), 도는 편집 World에서 지운 Actor와 알림 안의 등록·멈추기(8.5절), 명령을 받는 World(8.6절) |

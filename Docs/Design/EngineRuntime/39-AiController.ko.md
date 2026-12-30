# 엔진 런타임 — 39. AI 컨트롤러·경로 추종(CR39)

[목차](README.ko.md)

## 39. AI 컨트롤러·경로 추종(CR39)

설계일 2026-12-12. [컴포넌트 도입](../ComponentCatalog/08-OutsideFolder.ko.md) 선행 CR39(AI 컨트롤러 — UE `AAIController`)다. 20.7절 `AiController`(최소)를 넓히고, 경로를 따라 Pawn을 움직이는 `PathFollowingComponent`와 AI 판단 컴포넌트의 기반 `BrainComponent`를 함께 들인다(ERD122). 내비게이션 질의는 World 접점 `NavigationSystem`([내비게이션](../Navigation/README.ko.md) 3·6장)만 쓴다.

UE 기준은 5.8이다. 경로 약어: `AIC` = `Engine/Source/Runtime/AIModule/Private/AIController.cpp`, `PFC` = `…/AIModule/Private/Navigation/PathFollowingComponent.cpp`, `AIT` = `…/AIModule/Private/AITypes.cpp`, `NMI` = `Engine/Source/Runtime/Engine/Private/NavMovementInterface.cpp`, `NMC` = `…/Engine/Private/Components/NavMovementComponent.cpp`, `CMC` = `…/Engine/Private/Components/CharacterMovementComponent.cpp`, `PwN` = `…/Engine/Private/Pawn.cpp`, `Chr` = `…/Engine/Private/Character.cpp`, `ND` = `Engine/Source/Runtime/NavigationSystem/Private/NavigationData.cpp`.

**범위 밖(다른 선행·묶음).** behavior tree·blackboard·perception·gameplay task·AI 메시지(이동 끝 `AIMessage_MoveFinished`)·자원 잠금(`IAIResourceInterface`)·smart link(`INavLinkCustomInterface`)·team(`IGenericTeamAgentInterface`)·시야 검사(`LineOfSightTo`)는 CR31이다. crowd 따라가기(`UCrowdFollowingComponent`)와 NavWalking 이동 모드는 CM16이다. 시각 로그·디버그 표시는 CR23 뒤다. meta 경로(`FMetaNavMeshPath`)·`SuggestTossVelocity`·`Reset`(GameMode 레벨 초기화)은 들이지 않는다(쓰는 곳이 생길 때).

### 39.1 단계

| 단계 | 내용 | 모듈 |
|---|---|---|
| CR39a | 이동 쪽 경로 추종 접점(39.2절): `PathFollowingAgentComponent`, `NavMovementComponent`의 발 위치·충돌 원기둥·agent 크기·제동 거리·멈춤, `Actor::SimpleCollisionCylinder`·`ActorLocation`, `Pawn` 눈 높이·view 위치·nav agent 위치·목표 도착 값, `CharacterMovementComponent` 재정의·떨어짐·착지 알림, Pawn 이동 Tick 간선 — 구현 완료(2026-12-12) | World, Gameplay |
| CR39b | `AiController` 핵심(39.3절): 파일 옮기기, focus 우선순위, control rotation 갱신(Core `Rotator::FromDirection`), `BrainComponent` 기반과 논리 시작·멈춤, `StopMovement`·`IsFollowingAPath`. `PathFollowingComponent` 골격을 당겨 온다(39.4절 형식·이동 연결·요청 id·`AbortMove`·`RequestMoveWithImmediateFinish`·`OnPathFinished`·`Reset`·Tick 켜고 끄기·move focus·이동 hook 둘·Tick 간선) — Possess·`StopMovement`를 시험하려면 필요하다 — 구현 완료(2026-12-12) | Core, Gameplay |
| CR39c | `PathFollowingComponent`(39.4절) 나머지: `RequestMove`, 구간 따라가기, 도착 판정, 감속, 막힘 감지, 멈춤·재개, 목표 충돌(`actorHit` 구독 포함), AiController 이동 읽기·멈춤·재개 전달. `AiMoveRequest` 형식(39.5절)을 당겨 온다(`RequestMove`·`HasReached(request)` 인자). `RequestMove`의 다시 찾기 질의 인자와 관찰은 CR39d가 더한다. Component `IsTickEnabled()` 읽기를 더한다 — 구현 완료(2026-12-12) | Gameplay, World |
| CR39d | `AiController` 이동 요청(39.5절): `AiMoveRequest`, `MoveTo`·`MoveToActor`·`MoveToLocation`, 경로 찾기 질의, 이전 경로 합치기, 경로 관찰(내비 바뀜 다시 찾기·목표 Actor 이동 다시 찾기·link 위 미룸). `NavPath`·`NavQueryFilter` `TryCopyFrom`을 더한다 — 구현 완료(2026-12-12, 시험 `AiMoveRequestTests.cpp`) | Gameplay, World 접점 두 함수 |

단계마다 스펙 반영 → 구현 → 리뷰어 1명 → 커밋·push다. 파일은 `Gameplay/Ai/` 폴더에 클래스당 하나다.

### 39.2 이동 쪽 접점(CR39a)

**`PathFollowingAgentComponent`**(World `World/Movement/PathFollowingAgentComponent.h`, abstract Component — UE `IPathFollowingAgentInterface`). 이동 컴포넌트가 경로 추종에게 알리는 hook이다. World는 Gameplay를 모르므로 경로 추종 컴포넌트는 이 클래스를 잇는다.

| hook | 기본 | UE |
|---|---|---|
| `OnUnableToMove(ObjectHandle instigator)` | 없음 | `PFC:1926`(경로 추종은 `AbortMove(MovementStop)`) |
| `OnStartedFalling()` | 없음 | `PFC:1931` |
| `OnLanded()` | 없음 | `PFC` 빈 함수 |
| `IsFollowingNavLink()` | 거짓 | 경로 추종은 지금 구간 시작점이 off-mesh link인지 |

**`NavMovementComponent` 보강**(UE `NMC`·`NMI`, 34.7절에서 CR30으로 미룬 몫):

- `PathFollowingAgent()`·`SetPathFollowingAgent(ObjectHandle)`: 알릴 경로 추종 컴포넌트(handle — 어느 쪽이 먼저 파괴돼도 매달리지 않는다). 풀 때는 경로 추종이 자기일 때만 푼다(UE `PFC:692–697`).
- `NavAgentPropertiesForPaths()` → `NavAgentProperties`(UE `GetNavAgentPropertiesRef`): 저장 값(`navAgentProperties` 속성 — 반경·높이·선호 agent)에, `updateNavAgentWithOwnersCollision`이 켜져 있으면 반경·높이를 읽는 때 소유 Actor 충돌에서 덮는다(뿌리가 `CapsuleComponent`면 scale 적용 반경·반 높이 × 2, 아니면 `Actor::SimpleCollisionCylinder` — UE `NMC:106–130` `UpdateNavAgent`). UE는 등록·capsule 크기 바뀜 때 갱신한다. Rocks는 읽을 때 계산해 통지 없이 같은 값을 낸다(ERD129).
- `FeetLocation()` → `Optional<Vec3d>`(virtual, UE `GetActorFeetLocation`): 대상 위치 − (0, 0, 대상 bounds 상자 Z 반 크기). 대상이 없으면 비었다(UE `InvalidLocation`).
- `SimpleCollisionCylinder(radius&, halfHeight&)`: 소유 Actor 값(`NMC:152`).
- `MaxSpeedForNavMovement()`: `MaxSpeed()`(`NMC` 머리 93).
- `PathFollowingBrakingDistance(maxSpeed)`(virtual): `useFixedBrakingDistanceForPaths`면 `fixedPathBrakingDistance`, 아니면 maxSpeed(`NMI:37`).
- `SetFixedBrakingDistance(d)`: d > 1e-4(UE `UE_KINDA_SMALL_NUMBER`)일 때만 켜고 값을 둔다(`NMI:43`).
- `UseAccelerationForPathFollowing()`: `useAccelerationForPaths`(`NMI:53`).
- `StopMovementImmediately` 재정의: 기반(속도 0) → `StopActiveMovement()`(virtual — `stopMovementAbortPaths`면 경로 추종 `OnUnableToMove(this)` — `NMI:9`). `CharacterMovementComponent`는 기반 뒤 가속·요청 속도를 지운다(UE `CMC:6363` — 같은 프레임에 남은 경로 추종 요청 속도로 더 움직이지 않는다).
- `StopMovementKeepPathing()`: `stopMovementAbortPaths`를 잠시 끄고 `StopMovementImmediately` 뒤 되켠다(`NMI:23` — 경로 추종을 끝내지 않고 속도만 0).
- `SetNavAgentProperties(properties)`: 반경·높이가 유한하고 0 이상이거나 −1(모름)이어야 한다(아니면 `InvalidArgument`).
- 파생 이동이 부르는 protected `NotifyPathFollowingStartedFalling()`·`NotifyPathFollowingLanded()`(UE `GetPathFollowingAgent()->OnStartedFalling`·`OnLanded`).

**`Actor::SimpleCollisionCylinder(radius&, halfHeight&)`**(UE `AActor:2176`): 뿌리가 등록됐고 충돌이 켜진 Primitive면 그 경계 원기둥, 아니면 충돌이 켜진 Primitive 전부의 경계 원기둥(Actor 위치 기준 — UE `GetComponentsBoundingCylinder(false)`). 컴포넌트 경계 원기둥(`SceneComponent::CalcBoundingCylinder` virtual)은 기본이 bounds 상자에서 반경 = √(x² + y²), 반 높이 = z다. `CapsuleComponent`는 축 = 회전 × (0, 0, max(반 높이 − 반경, 0) × scale.z), 반경 = 반지름 × max(scale.x, scale.y) + 축의 수평 길이, 반 높이 = 반지름 × max(scale.x, scale.y) + 축 z다(UE `CapsuleComponent.cpp:110–120`). 충돌 켬은 `SceneComponent::IsCollisionEnabled`(virtual, 기본 거짓 — Primitive는 해석한 충돌 값이 `NoCollision`이 아님)다. 없으면 둘 다 0이다.

**`Actor::ActorLocation()`**(UE `GetActorLocation`): 뿌리 SceneComponent의 월드 위치, 뿌리가 없거나 World 밖이면 0 벡터다.

**`Pawn`**(UE `APawn` — `INavAgentInterface` 몫):

- 속성 `baseEyeHeight` 64 cm(`PwN:90`, 상수 `DefaultBaseEyeHeight`, `SetBaseEyeHeight`는 비유한을 거절). `EyeHeight()`(virtual): 기본은 `baseEyeHeight`, `Character`는 웅크렸으면 `crouchedEyeHeight`(UE `RecalculateBaseEyeHeight`가 값을 바꾸는 대신 읽을 때 고른다 — 같은 값). `Character::CrouchedEyeHeight()` = 이동 컴포넌트 `crouchedHalfHeight` × 0.8(UE `Chr:533–541`, 이름 있는 상수 `CrouchedEyeHeightRatio`)을 읽을 때 계산하므로 웅크림 반 높이를 바꾸면 따라간다(이동 컴포넌트가 없으면 `baseEyeHeight`).
- `PawnViewLocation()` = Actor 위치 + (0, 0, `EyeHeight()`)(`PwN:355`).
- `NavAgentLocation()`(virtual) = Actor 위치 − (0, 0, `EyeHeight()`)(UE `Pawn.h:336`). `Character`는 이동 컴포넌트의 `FeetLocation()`, 없으면 capsule 바닥(`Chr:1337`).
- `MoveGoalOffset(movingActor)`(virtual) = 0, `MoveGoalReachTest(movingActor, moveOffset, goalOffset&, goalRadius&, goalHalfHeight&)`(virtual): offset 0, 반경·반 높이는 `SimpleCollisionCylinder`(`PwN:1203`).
- 목표가 Pawn이 아닌 Actor면 위치는 Actor 위치, 반경·반 높이 0이다(UE `INavAgentInterface`가 아닌 Actor).

**`CharacterMovementComponent` 재정의**: `FeetLocation()` = 대상 위치 + capsule(소유 Character의 capsule, 없으면 대상이 capsule일 때) scale 적용 반 높이 × `GravityDirection()`, capsule이 없으면 기반 값(`CMC:4012`), `PathFollowingBrakingDistance(maxSpeed)` = 고정이면 그 값, 아니면 |`MaxBrakingDeceleration()`| < 1e-8(UE `UE_SMALL_NUMBER`)이면 maxSpeed, 아니면 maxSpeed² / (2 × 감속)(`CMC:4091`), `CanStopPathFollowing()` = 떨어지는 중이 아님(`CMC:4086`). 이동 모드가 Falling으로 바뀌면(이전이 Falling이 아닐 때) 경로 추종 `OnStartedFalling`(`CMC:1483`), 착지 처리 끝(다음 물리 시작 전)에 `OnLanded`(`CMC:6403`).

**Pawn 이동 Tick 간선(ERD127).** `Controller::SetPawn`은 지금 Pawn `OnTick` → Controller `OnTick` 간선만 건다. UE `AddPawnTickDependency`(`Controller.cpp:495–517`)처럼 Pawn의 `PawnMovementComponent`가 Tick하면(World가 간선을 받으면) 그 Tick에 Controller Tick 선행을 건다. Pawn Tick 간선은 이동 간선을 걸었고 이동 컴포넌트가 소유보다 먼저 Tick하면(`TicksBeforeOwner` — Rocks에서 Pawn Tick이 이동 Tick을 기다리는 유일한 경로) 생략하고, 그 밖에는 건다(UE와 같다). 바꿀 때 옛 두 간선을 뗀다(UE `RemovePawnTickDependency` — 없는 간선의 `NotFound`는 무시). Controller가 Tick하지 않으면 World가 두 간선을 모두 거절한다(20.8절 — `AiController` Tick은 CR39b).

### 39.3 AiController 핵심(CR39b)

`AiController`는 `Controller.h`에서 `Gameplay/Ai/AiController.h`로 옮긴다(클래스당 파일). Pawn 자동 Possess 기본 타입이라 Gameplay에 둔다(ERD122).

**데이터**(UE `AIC:40–56`, 머리 97–154):

| 이름 | 기본 | 뜻 |
|---|---|---|
| `startAiLogicOnPossess` | 거짓 | Possess 때 brain 시작 |
| `stopAiLogicOnUnpossess` | 참 | UnPossess 때 brain 정리 |
| `allowStrafe` | 거짓 | 이동 중 focus를 목표 Actor에 둔다(MoveTo가 요청 값으로 바꾼다) |
| `setControlRotationFromPawnOrientation` | 참 | focus가 없으면 Pawn 회전을 control rotation으로 |
| `skipRootComponentUpdate` | 거짓 | control rotation을 절대 회전 뿌리에 옮기지 않는다 |
| `wantsPlayerState` | 거짓 | (기존) |
| `pathFollowing` | 생성자 subobject | `PathFollowingComponent`(UE `CreateOptionalDefaultSubobject` — Rocks는 늘 있다) |
| `brain` | 없음 | `BrainComponent` handle. `OnFrameworkPostAwake`에서 비었으면 소유 Component 중 첫 `BrainComponent`(UE `FindComponentByClass`) |

**focus**(UE `AIC:174–298`). 우선순위는 `uint8`(`AiFocusPriority::Default` 0·`Move` 1·`Gameplay` 2 — 게임이 더 높은 값을 써도 된다). 칸마다 `{WeakObjectRef<Actor> actor, Optional<Vec3d> position}`이고 배열은 필요한 만큼 늘린다.

- `SetFocalPoint(point, priority = Gameplay)`: 그 칸을 비우고 위치를 둔다. 비유한 점은 `InvalidArgument`.
- `SetFocus(actor, priority = Gameplay)`: 그 칸을 비우고 actor가 있으면 둔다.
- `ClearFocus(priority)`: 그 칸의 actor·위치를 비운다.
- `FocalPoint()` → `Optional<Vec3d>`: 높은 칸부터 살아 있는 actor가 있으면 `FocalPointOnActor(actor)`(virtual — Actor 위치), 아니면 위치가 있으면 그 값. `FocalPointForPriority(p)`·`FocusActor()`(같은 차례 — 위치 칸을 만나면 멈추고 null)·`FocusActorForPriority(p)`.

**Tick.** 생성자에서 `tick`을 켠다(pause 중 Tick 없음 — UE 기본). `OnTick`은 닫고(`final`) 사용자 hook `OnControllerTick(ctx)` → `UpdateControlRotation(dt, true)` 순이다(UE `AIC:58` — Super Tick 뒤).

**`UpdateControlRotation(dt, updatePawn)`**(virtual, `AIC:445–481`): Pawn이 없으면 아무것도. 새 값 = 지금 control rotation. focus 점이 있으면 (점 − `PawnViewLocation()`)의 회전(Core 새 `Rotator::FromDirection` — UE `ToOrientationRotator`: yaw = atan2(y, x), pitch = atan2(z, √(x² + y²)), roll 0, 0 벡터는 0 회전), 없고 `setControlRotationFromPawnOrientation`이면 Pawn Actor 회전. pitch가 0이 아니고 focus Actor가 Pawn이 아니면 pitch 0. `SetControlRotation(새 값)`. updatePawn이고 Pawn 회전이 새 값과 1e-3 안에서 같지 않으면 `Pawn::FaceRotation(새 값, dt)`.

**`SetControlRotation`**(Controller에서 virtual로, `AIC:426–443`): 비유한이면 Warning 뒤 무시(UE `logOrEnsureNanError`). 1e-3 안에서 같지 않을 때만 바꾸고, `skipRootComponentUpdate`가 거짓이고 Controller 뿌리가 있고 뿌리가 `absoluteRotation`이면 뿌리 월드 회전을 바꾼다(Controller는 기본 뿌리가 없다 — 20.8절).

**Possess**(`AIC:484–572`):

- `OnPossess(pawn)`: pawn이 파괴 대기면 아무것도 → `Controller::OnPossess` → Pawn이 없으면 끝 → `pathFollowing.Initialize()`(이동 컴포넌트 다시 찾기) → `wantsPlayerState`면 `state = Playing` → `startAiLogicOnPossess`이고 brain이 있으면 `brain.StartLogic()`.
- `OnUnPossess()`: `Controller::OnUnPossess` → `pathFollowing.Cleanup()`(이동 연결 해제·초기화 — 진행 중 요청은 알림 없이 버린다, UE와 같다) → `stopAiLogicOnUnpossess`면 `CleanupBrainComponent()`(virtual — brain이 있으면 `Cleanup()`).
- Pawn이 바뀌면(`OnPossessedPawnChanged` 자리 전에) `pathFollowing.OnNewPawn(pawn)`(UE Controller `OnNewPawn` 알림 — `PFC:659`). Controller에 protected virtual `OnNewPawn(pawn)`(기본 없음)을 두고 `Possess`·`UnPossess`가 Pawn이 바뀌었을 때 `OnPossessedPawnChanged` 앞에 부른다(UE `Controller.cpp:349·403` `OnNewPawn.Broadcast`). `AiController` 재정의는 경로 추종에 전한다.
- Controller `AddPawnTickDependency`·`RemovePawnTickDependency`는 protected virtual이다(UE와 같다). `AiController`는 기반 간선 뒤 이동 컴포넌트 → 경로 추종 간선을 더하고 뗀다.

**이동 쪽 접점**: `StopMovement()`(Controller virtual, 기본 없음 — UE `AController::StopMovement`) 재정의 = `pathFollowing.AbortMove(this, MovementStop | ForcedScript)`(`AIC:817`). `IsFollowingAPath()` = 상태가 Idle이 아님(`AIC:962`). `MoveStatus()`·`HasPartialPath()`·`ImmediateMoveDestination()`(지금 구간 끝, 요청 없으면 0 — `AIC:972`)·`SetMoveBlockDetection(enable)`·`CurrentMoveRequestId()`·`PauseMove(id)`·`ResumeMove(id)`(id가 지금 요청과 같을 때만 — `AIC:797–815`, 멈춤은 속도 Reset).

**`PathFollowingComponent` Tick 간선(ERD127).** AiController의 `SetPawn`은 Pawn 이동 컴포넌트 Tick에 `pathFollowing` Tick 선행도 건다(Framework 출처). 경로 추종이 이번 프레임에 넣은 속도·입력을 같은 프레임 이동이 쓴다.

**`BrainComponent`**(`Gameplay/Ai/BrainComponent.h`, abstract Component — UE `UBrainComponent` 중 Controller가 부르는 몫). virtual `StartLogic()`·`RestartLogic()`·`StopLogic(reason)`·`Cleanup()`·`PauseLogic(reason)`·`ResumeLogic(reason)`·`IsRunning()`·`IsPaused()`. 기본은 아무것도 하지 않고 거짓이다. 메시지·자원 잠금·blackboard는 CR31(behavior tree가 첫 구현)이다. CR31 AI1이 더하는 것([AI 런타임](../AiRuntime/02-Blackboard.ko.md) 2.5절): `AiOwner() → ObjectHandle`(UE `GetAIOwner` — 주인이 `AiController`면 그것, Pawn이면 그 Controller가 `AiController`일 때 그것. 부를 때 계산한다), `AiController::ShouldSyncBlackboardWith(const Component&) const`(virtual, 기본 true — 동기 blackboard key, 인자는 Gameplay가 Ai를 몰라 Component 기반). CR31 AI2d가 더하는 것([AI 런타임](../AiRuntime/06-SubtreesPauseController.ko.md) 6.4·6.5·6.7절): `ResumeLogic`이 `AiLogicResuming`을 돌려준다, 자원 잠금(`AiRequestPriority`·`AiResourceLock`, `LockResource`·`ClearResourceLock`·`ForceUnlockResource`·`IsResourceLocked`·`RequestLogicRestartOnUnlock`), abstract `AiBlackboardBase`, `AiController::Blackboard`·`SetBlackboard`·`OnUsingBlackboard`와 Possess 때 `SelfActor`.

### 39.4 PathFollowingComponent(CR39c)

`Gameplay/Ai/PathFollowingComponent.h`(`PathFollowingAgentComponent`를 잇는다). 형식 파일은 `Ai/AiRequestId.h`, `Ai/PathFollowingTypes.h`(열거 다섯과 결과 표지 상수), `Ai/PathFollowingResult.h`(`PathFollowingResult`·`PathFollowingRequestResult`)다. 이벤트 인자인 `AiRequestId`·`PathFollowingResult`는 리플렉션 struct다.

**형식**(UE `PathFollowingComponent.h` 33–210, `PFC:51–82`):

- `PathFollowingStatus`: `Idle`·`Paused`·`Moving`. UE `Waiting`은 없다(ERD123).
- `PathFollowingResultCode`: `Success`·`Blocked`·`OffPath`·`Aborted`·`Invalid`.
- `PathFollowingResultFlags`(uint16 상수): `Success` 1<<0, `Blocked` 1<<1, `OffPath` 1<<2, `UserAbort` 1<<3, `OwnerFinished` 1<<4, `InvalidPath` 1<<5, `MovementStop` 1<<6, `NewRequest` 1<<7, `ForcedScript` 1<<8, `AlreadyAtGoal` 1<<9, `FirstGameplayFlagShift` 10, `UserAbortFlagMask` = ~(Success | Blocked | OffPath).
- `PathFollowingResult{flags, code}`: (code, extra) 생성은 flags = 코드 표지(Success·Blocked·OffPath·UserAbort, Invalid는 0) | extra. (flags) 생성은 코드를 표지에서 고른다(넷 중 하나만 있으면 그 코드, 아니면 Invalid — `PFC:51–60`). `IsSuccess`·`IsFailure`·`IsInterrupted`(UserAbort | NewRequest).
- `PathFollowingRequestResultCode`: `Failed`·`AlreadyAtGoal`·`RequestSuccessful`. `PathFollowingRequestResult{moveId, code}`.
- `PathFollowingVelocityMode`: `Reset`·`Keep`. `PathFollowingReachMode`: `ExactLocation`·`OverlapAgent`·`OverlapGoal`·`OverlapAgentAndGoal`.
- `AiRequestId{uint32}`(ERD128): `Current`(0 — UE `AnyRequest`·`CurrentRequest`), `Invalid`(최댓값). `IsValid`(Invalid가 아님), `IsEquivalent(other)`(어느 쪽이 Current이거나 값이 같음).

**데이터와 기본값**(`PFC:127–170`, 이름 있는 상수):

| 이름 | 기본 | UE |
|---|---|---|
| `minAgentRadiusPct`·`minAgentHalfHeightPct` | 1.1·1.05 | 정밀 도착 배수(`SetPreciseReachThreshold`) |
| `blockDetectionDistance`·`Interval`·`SampleCount`, `useBlockDetection` | 10 cm·0.5초·10·참 | 막힘 감지(`SetBlockDetection`·`SetBlockDetectionState`) |
| `stopMovementOnFinish` | 참 | 끝날 때 속도 0 |
| `moveToGoalOnLastSegment`·`moveToGoalClampedToNavigation` | 참·거짓 | 마지막 구간에서 목표 Actor로 |
| `pathPointAcceptanceRadius`·`navLinkAcceptanceRadius` | 0·0 | UE `AISystem` 전역 설정(기본 0 — ERD130) |
| 이동 focus 거리 | 500 cm | UE `FAIConfig::Navigation::FocalPointDistance` |
| 처음 제동 거리 | 100 cm | `CachedBrakingDistance` |

기본 도착 반경 `DefaultAcceptanceRadius()` = agent 반경 × 0.1(이동 연결 때 — `PFC:705`). 요청 반경 −1(`AiMoveRequest::DefaultAcceptanceRadius`)은 이 값이다.

설정 값(위 표의 앞 다섯 줄)은 편집 속성(`ROCKS_PROPERTY(Edit)`, Category `AI`)이다. 코드 쓰기는 검사하는 setter로 한다: `SetPreciseReachThreshold(radiusPct, halfHeightPct)`·`SetBlockDetection(distance, interval, samples)`(음수·비유한 `InvalidArgument`), `SetMoveToGoalOnLastSegment`·`SetMoveToGoalClampedToNavigation`, `SetPathPointAcceptanceRadius`·`SetNavLinkAcceptanceRadius`(음수·비유한 `InvalidArgument`). 표본 수는 `uint32`다(UE int32 음수 없음).

**정밀 판정 시작 점.** 값은 셋이다: `Reset` 뒤 −1(UE `INDEX_NONE` — 구간마다 `HasReachedDestination`을 본다), 경로 점 수 이상의 값(점 하나 이하 — 보지 않는다, UE `MAX_int32`), 그 사이의 점 번호. `SetAcceptanceRadius`가 경로와 원래 목표가 있을 때 다시 계산한다(`PFC:341`). 읽기 `PreciseAcceptanceCheckStartIndex()`(시험·진단).

**Tick.** 상태가 `Moving`일 때만 Tick을 켠다(UE `bTickComponentOnlyWhenMoving` — 상태를 바꾸는 한 곳 `SetStatus`가 켜고 끈다). Tick = `Moving`이면 `UpdatePathSegment()` → 여전히 `Moving`이면 `FollowPathSegment(dt)`(`PFC:675`).

**이동 연결**(`PFC:642–673, 692–726, 1496–1519`):

- `Initialize()` = `UpdateCachedComponents()`, `Cleanup()` = `SetNavMovement(null)` → `Reset()`, `OnNewPawn(pawn)` = `UpdateCachedComponents()`.
- `UpdateMovementComponent(force)`: 연결이 없거나 force면 Pawn(소유가 Pawn이면 그것, 아니면 소유 Controller의 Pawn)을 찾아 그 `actorHit`을 구독하고(옛 Pawn 구독은 푼다) Pawn의 첫 `NavMovementComponent`로 `SetNavMovement`. 연결이 있으면 참.
- `SetNavMovement(movement)`: 옛 연결의 경로 추종이 자기면 푼다 → 바꾼다 → 있으면 기본 도착 반경을 계산하고 경로 추종 = 자기.

**요청**(`PFC:351–493`):

- `RequestMove(request, NavPath&& path, const NavPathQuery* repath)` → `AiRequestId`: 자원 잠금 중이면 Info 뒤 `Invalid`(UE `PFC:356` — Idle에서 잠근 경우 포함). 반경 = 요청 반경이 −1이면 기본 값. 경로 점이 2개 미만이거나 반경 < 0이면 Warning 뒤 `Invalid`. 이동 연결이 없으면 Warning·`Invalid`. 상태가 Idle이 아니면 `stopMovementOnFinish` 거짓으로 `OnPathFinished(Aborted, NewRequest)`(속도 유지). `stopMovementOnFinish` 참 → `Reset()` → 새 id → 경로를 넣고 관찰을 시작한다(39.5절) → 원래 목표 위치 = 목표 Actor 위치 또는 목표 위치 → filter 보관 → `OnPathUpdated()`(virtual hook) → 그 안에서 요청이 바뀌지 않았으면 반경·도착 표지·목표 Actor(`SetDestinationActor` — move offset = Pawn 목표면 `MoveGoalOffset`)·`SetAcceptanceRadius`·`UpdateDecelerationData` → `Moving` → `SetMoveSegment(DetermineStartingPathPoint(path))`. 같은 경로로 다시 요청하면 재개하는 UE 분기(`PFC:379`)는 없다(ERD124).
- `AbortMove(instigator, flags, id = Current, velocityMode = Reset)`: Idle이 아니고 id가 맞으면 `stopMovementOnFinish = (Reset)` → `OnPathFinished(Aborted, flags & UserAbortFlagMask)`.
- `RequestMoveWithImmediateFinish(code, velocityMode = Reset)`: `stopMovementOnFinish = (Reset)` → Idle이 아니면 `OnPathFinished(Aborted, NewRequest)` → 새 id → `OnPathFinished(code, None)` → id.
- `PauseMove(id = Current, velocityMode = Reset)`(`PFC:495`): 이미 멈췄거나 Idle이면 아무것도(UE는 Idle도 Paused로 바꿔 요청 없는 Paused가 생긴다 — Rocks는 막는다). id가 맞으면 Reset이고 이동 권한이 있으면 `StopMovementKeepPathing` → 멈춘 위치·경로 판(`pathUpdateSerial` — UE path time stamp) 기억 → `Paused`(Tick 끔) → `UpdateMoveFocus`.
- `ResumeMove(id = Current)`(`PFC:518`): Idle이 아니고 id가 유효하고 맞을 때만(UE는 Idle에서도 OffPath 끝 알림을 낸다 — Rocks는 막는다). 멈춘 뒤 움직였는지 = 2D 이동 ≥ agent 반경이거나 Z 차 ≥ 반 높이 × 0.5(`PFC:558`). `IsOnPath()`면 `Moving`, 움직였거나 멈춘 뒤 경로가 바뀌었으면 `SetMoveSegment(DetermineStartingPathPoint)`, 아니면 `UpdateMoveFocus`. 경로 위가 아니면 `OnPathFinished(OffPath)`.
- `IsOnPath()`(`PFC:1536`): 직선 경로(통로 빈 — 39.5절)면 참, 아니면 `CurrentNavLocation()`의 다각형이 경로 통로에 있는지. 경로가 없으면 거짓.
- `OnPathFinished(result)`(virtual, `PFC:578`): `lastMoveReachedGoal` = 성공이고 부분 경로 아님 → 끝난 id 기억 → `Reset()` → `UpdateMoveFocus()` → `ShouldStopMovementOnPathFinished()`(`stopMovementOnFinish`, 이동 연결·권한 있음, 가속 추종 아님)면 `StopMovementKeepPathing()` → `requestFinished(id, result)` 이벤트(UE `OnRequestFinished` — 초기화 뒤라 받는 쪽이 새 요청을 해도 된다).
- `Reset()`(`PFC:801`): 구간·감속·막힘 표본·경로·관찰·목표 Actor·지금 목적지를 비우고, 반경 = 기본, 도착 표지 둘 참, 목표 충돌·link 걷기 거짓, 정밀 판정 시작 = 없음, 원래 목표 = 없음, id = Invalid, `Idle`.

**구간**(`PFC:836–975`):

- `DetermineStartingPathPoint(path)`: 이전 구간의 시작·끝 다각형이 새 경로에서 이어진 두 점이면 그 점. 아니면 점이 셋 이상일 때 발 위치가 점 0·1 중 2D로 가까운 쪽(거의 같으면 Z 차가 작은 쪽), 둘이면 0.
- `SetMoveSegment(start)`: 끝 = start + 1(virtual `DetermineCurrentTargetPathPoint`). 둘 다 유효할 때만: 시작·끝 다각형 기억, 목적지 = 끝 점. 시작과 끝 점이 같고 다음 점이 있으면 끝을 하나 넘긴다. 구간 반경 = 끝이 마지막 점이면 `FinalAcceptanceRadius`, 아니면 끝 점이 off-mesh link면 `navLinkAcceptanceRadius`, 아니면 `pathPointAcceptanceRadius`. 방향 = 정규화(끝 − 시작). link 걷기 = 시작 점이 off-mesh link. → `UpdateMoveFocus` → `UpdateDecelerationData`.
- `UpdatePathSegment()`(`PFC:977–1114`): 경로·이동 연결이 없거나 이동 컴포넌트가 사라져 발 위치가 없으면 `OnPathFinished(Aborted, InvalidPath)`(발 위치를 원점으로 대신하지 않는다 — Warning). 경로가 무효(39.5절 — 다시 찾기 실패)면 같다. 다시 찾기 대기 중이면 옛 점을 계속 따르고, link 걷기 중 지금 목표에 닿으면 다음 구간. 권한(`HasMovementAuthority` = 이동 연결이 없거나 연결된 이동의 `CanStopPathFollowing` — 캐릭터 이동은 떨어지는 중 거짓, UE `PathFollowingComponent.h:372`; 멈출 때 속도 지우기도 이 권한을 본다)이 있고 `Moving`일 때: 목표와 부딪혔으면 성공 → 끝 > 정밀 판정 시작이고 `HasReachedDestination`이면 성공 → 마지막 구간이고 `moveToGoalOnLastSegment`면, 목표 Actor가 살아 있고 부분 경로가 아니면 목적지 = 목표(nav agent 위치를 목표 회전으로 move offset만큼 — clamp가 켜져 있으면 `Raycast`의 hit 점) → `UpdateMoveFocus` → 그 밖엔 `HasReachedCurrentTarget`이면 다음 구간. 그 뒤 같은 요청이고 `Moving`이면 막힘 표본을 넣고(새 표본일 때) 막혔으면 `OnPathFinished(Blocked)`.
- `FollowPathSegment(dt)`(`PFC:1116`): 가속 추종이면 입력 = 정규화(목적지 − 발), `stopMovementOnFinish`이고 구간 시작 ≥ 감속 구간이고 경로 끝까지 거리 < 제동 거리면 감속 중 표지·입력 × clamp(거리 / 제동, 0, 1) → `postProcessMove` delegate → `RequestPathMove`. 아니면 dt ≠ 0일 때 속도 = (목적지 − 발) / dt → delegate → `RequestDirectMove(속도, 마지막 구간이 아님)`.
- `UpdateDecelerationData()`(`PFC:1636`): `stopMovementOnFinish`이고 이동 연결이 있을 때, 최대 속도가 바뀌면 제동 거리를 다시 받고, 처음이거나 제동 거리가 바뀌었으면 끝에서부터 길이를 더해 제동 거리를 넘는 구간 시작을 감속 구간으로(못 넘으면 0).

**도착 판정**(`PFC:1163–1391`):

- `HasReachedInternal(goal, goalRadius, goalHalfHeight, agent, threshold, agentRadiusMul)`: 2D 거리 ≤ threshold + goalRadius + agent 반경 × mul이고 |Z 차| ≤ goalHalfHeight + agent 반 높이 × `minAgentHalfHeightPct`.
- `HasReached(point, mode, radius = −1)`·`HasReached(actor, mode, radius, useNavAgentGoalLocation = true)`·`HasReached(request)`: 멈춘 agent의 이른 판정(UE 그대로 — Pawn 목표는 `MoveGoalReachTest` 값, ExactLocation·OverlapAgent면 목표 반경 0, agent 배수는 ExactLocation·OverlapGoal이면 0 아니면 `minAgentRadiusPct`).
- `HasReachedDestination(loc)`: 목표 = 마지막 점. 부분 경로가 아니고 `moveToGoalOnLastSegment`면 지금 목적지(아직 없고 목표 Actor가 있으며 clamp가 꺼져 있으면 목표 Actor의 도착 값 — UE는 "목적지가 0 벡터"로 없음을 판정한다, Rocks는 `Optional`로 본다). 반경 = `FinalAcceptanceRadius`, 목표 반경은 `reachTestIncludesGoalRadius`일 때, agent 배수는 `reachTestIncludesAgentRadius`면 `minAgentRadiusPct`.
- `HasReachedCurrentTarget(loc)`: (목적지 − 발)·방향 < 0이면 참, 아니면 구간 반경·agent 배수 0.05로 `HasReachedInternal`.
- `FinalAcceptanceRadius(path, goal)`: 부분 경로면 max(요청 반경 − |경로 끝 − 원래 목표|, 기본 반경), 아니면 요청 반경. `FindPreciseAcceptanceRadiusTestsStartNodeIndex`: 끝에서부터 3D 길이를 더해 그 반경을 넘는 첫 점(못 넘으면 0, 점 하나 이하면 없음 — 판정 안 함).

**막힘**(`PFC:1556–1634`): 게임 시간(`World` 누적 시간)이 마지막 표본 + 간격보다 크면 발 위치를 고리 배열에 넣는다. 표본이 꽉 차면 중심에서 모든 표본이 거리 이하일 때 막힘이다. `SetBlockDetection(distance, interval, samples)`(음수·비유한 `InvalidArgument`)·`SetBlockDetectionState(enable)`는 표본을 비운다.

**focus·기타**: `UpdateMoveFocus()`(소유가 `AiController`일 때 — `Moving`이면 `SetFocalPoint(MoveFocus(allowStrafe), Move)`, `Idle`이면 `ClearFocus(Move)`), `MoveFocus(allowStrafe)`(strafe이고 목표 Actor가 있으면 그 위치, 아니면 목적지 + 방향 × 500). `actorHit`에서 상대가 목표 Actor면 목표 충돌(`PFC:1521`). `OnUnableToMove` → `AbortMove(MovementStop)`, `OnStartedFalling` → link 걷기 거짓. 읽기: `Status`·`AcceptanceRadius`·`DefaultAcceptanceRadius`·`MoveGoal`·`HasPartialPath`·`DidMoveReachGoal`(마지막이 목표 도달이고 Idle)·`CurrentRequestId`·`CurrentPathIndex`·`NextPathIndex`·`CurrentTargetLocation`·`CurrentDirection`·`CurrentMoveInput`·`IsDecelerating`·`HasStartedNavLinkMove`·`IsCurrentSegmentNavigationLink`·`Path`·`HasValidPath`·`HasDirectPath`·`CurrentNavLocation`(이동 소유 Pawn의 `NavAgentLocation()`이 1 cm 넘게 움직였을 때만 충돌 원기둥 반 크기(반경·반경·반 높이)로 다시 투영 — `PFC:1719`, UE `GetNavLocation`). 쓰기: `SetAcceptanceRadius`·`SetStopMovementOnFinish`·`SetPreciseReachThreshold`·`SetLastMoveAtGoal`(Idle일 때만). UE `GetRemainingPathCost`는 없다(Rocks `NavPath`에 점마다 비용이 없다). 그 밖의 읽기: 감속 구간 `DecelerationSegmentIndex()`·정밀 판정 시작 점(시험·진단), 설정 값 읽기. 이동 컴포넌트에 넘기기 직전 속도·입력을 고치는 `SetPostProcessMove(delegate)`(UE `PostProcessMove`). `actorHit` 구독은 Pawn이 바뀌거나 `Cleanup`·등록 해제 때 푼다(UE는 남긴다).

**AiController 이동 전달**(UE `AIC:797–977`): `PauseMove(id = Current)`·`ResumeMove(id = Current)`(id가 지금 요청과 같으면 경로 추종에 넘기고 참), `HasPartialPath()`, `ImmediateMoveDestination()`(지금 목적지 — 이동 중이 아니면 비었다, UE는 0 벡터), `SetMoveBlockDetection(enable)`.

**파생 이음새(CM16b1).** crowd 따라가기를 위해 UE virtual 자리를 연다 — [42.5.2절](42-AiNavComponents.ko.md).

### 39.5 이동 요청과 경로 관찰(CR39d)

**`AiMoveRequest`**(UE `FAIMoveRequest` — `AIT:167–232`): 목표는 `goalActor`(`ObjectHandle` — 세대 handle이라 파괴되면 죽은 것으로 본다) 또는 `goalLocation`(`Optional<Vec3d>`) 하나다(만든 쪽이 정한다 — 둘 다 없으면 무효). 표지 기본: `usePathfinding` 참, `allowPartialPath` 참, `requireNavigableEndLocation` 참, `projectGoalLocation` 참, `applyCostLimitFromHeuristic` 거짓(`costLimitFactor` 무한·`minimumCostLimit` 0), `startFromPreviousPath` 거짓, `reachTestIncludesAgentRadius`·`reachTestIncludesGoalRadius` 참, `canStrafe` 거짓, `acceptanceRadius` −1, `filter`(`const NavQueryFilter*` — 빌린 포인터, 받는 함수가 끝날 때까지만 살아 있으면 되고 경로 추종은 사본을 둔다. null이면 navmesh 기본 — Controller `defaultNavigationFilter`는 `MoveToActor`·`MoveToLocation`이 filter 인자가 없을 때 채운다, UE `SetNavigationFilter(*FilterClass ? FilterClass : DefaultNavigationFilterClass)`와 같다).

**`MoveToActor(goal, acceptanceRadius = −1, stopOnOverlap = true, usePathfinding = true, canStrafe = true, filter = 없음, allowPartialPath = true)`·`MoveToLocation(dest, acceptanceRadius = −1, stopOnOverlap = true, usePathfinding = true, projectDestination = false, canStrafe = true, filter = 없음, allowPartialPath = true)`**(`AIC:592–631`): 진행 중이면 `AbortMove(ForcedScript | NewRequest, Current, Keep)` → 요청을 채워 `MoveTo`. stopOnOverlap은 `reachTestIncludesAgentRadius`다. filter 인자가 null이면 `defaultNavigationFilter`(없으면 null)다.

**`MoveTo(request, NavPath* outPath = nullptr)`**(virtual, `AIC:664–784`) → `PathFollowingRequestResult`:

1. 요청이 무효(목표 Actor가 사라짐·목표 없음)면 Error 로그·`Failed`(id 없음 — 즉시 끝내기도 하지 않는다, UE와 같다).
2. 위치 요청: 비유한이면 Error·요청 불가. `projectGoalLocation`이면 `ProjectPoint(목표, 기본 범위, agent)` — 실패하면 Error·요청 불가, 성공하면 목표 = 투영 점. 요청 가능하면 `HasReached(request)`. Actor 요청은 `HasReached(request)`.
3. 이미 도착이면 `RequestMoveWithImmediateFinish(Success)`·`AlreadyAtGoal`.
4. 요청 가능하면 시작 = Pawn `NavAgentLocation()`. `startFromPreviousPath`이고 지금 경로가 있으면 시작 = 그 마지막 점, 합치기 표지. `BuildPathfindingQuery`가 성공하면 `FindPathForMoveRequest` → 경로가 있으면(합치기면 `MergePaths`) `RequestMove(request, 경로, 다시 찾기 질의)` → id가 유효하면 `allowStrafe = canStrafe`·`RequestSuccessful`·outPath에 사본.
5. `Failed`면 `RequestMoveWithImmediateFinish(Invalid)`의 id를 담는다.

**`BuildPathfindingQuery(request, start, NavPathQuery& out)`**(`AIC:841–897`): World `NavigationSystem`이 없으면 Warning·거짓(직선 이동도 접점이 있어야 한다 — UE와 같다). 끝 = Actor 요청이면 목표가 Pawn일 때 그 `NavAgentLocation()`을 목표 회전으로 `MoveGoalOffset`만큼, 아니면 Actor 위치. filter·`allowPartialPaths`·`requireNavigableEndLocation`. `applyCostLimitFromHeuristic`이면 비용 상한 = 인자가 무한이면 무한, 아니면 clamp(배수 × heuristic 배율 × |시작 − 끝|, 최소, 최대)(UE `ND:102` — 배율은 `NavigationSystem::HeuristicScale(agent, request.filter)` = 생성 `heuristicScale` × 요청 filter(없으면 기본 filter)의 가장 낮은 이동 비용, UE `NavFilter->GetHeuristicScale`·`getModifiedHeuristicScale`). `pathFollowing.OnPathfindingQuery(query)`(virtual hook).

**`FindPathForMoveRequest(request, query, NavPath& out)`** → bool(virtual, `AIC:899–928` — 참이면 out이 경로): `usePathfinding`이면 `FindPath(query, agent)`. `Error`면 Error 로그. 성공(부분 포함)이고 점이 둘 이상이면 경로. `usePathfinding`이 거짓이면 직선 경로 {시작, 끝}(통로 빈 — UE `AAbstractNavData::FindPathAbstract`, 내비 바뀜은 관찰하지 않는다). `MoveToActor`·`MoveToLocation`은 `MoveTo` 결과(id와 코드)를 그대로 돌려준다(UE는 코드만).

**`MergePaths(current, currentPathIndex, inOut)`**(`AIC:633–662`): 두 경로가 점 둘 이상이고 현재 마지막 점 = 새 첫 점일 때만(아니면 Error 뒤 그대로), 현재 경로의 `currentPathIndex`(지금 구간 시작)부터 마지막 앞까지를 새 경로 앞에 넣는다. 통로는 그 시작 점 다각형부터(찾지 못하면 통로 전체) 새 통로 앞에 잇는다(이어지는 중복 다각형 하나는 뺀다. 새 경로가 직선이면 통로는 빈 채다). `MoveTo`는 경로 추종 밖에서 합치려고 지금 경로 사본과 구간 번호를 받는다(UE는 경로 추종의 `GetCurrentPathIndex`를 읽는다). `NavPath::TryCopyFrom`·`NavQueryFilter::TryCopyFrom`(World — 사본 할당 실패는 `OutOfMemory`)을 더한다.

**경로 관찰**(ERD125·ERD126 — UE는 `FNavigationPath` 관찰자와 navigation data Tick이 한다, `ND:286–404`):

- **`RequestMove(request, path, const NavPathQuery* repath = nullptr)`.** CR39c 인자에 다시 찾기 질의를 더한다. 질의는 사본을 두고(목표 이동 다시 찾기가 쓴다) filter 사본은 질의 filter가 있으면 그것, 없으면 `request.filter`다(질의 사본의 filter는 그 사본을 가리킨다).
- **내비 바뀜.** `RequestMove`가 받은 다시 찾기 질의가 있으면(직선 경로가 아니면) `NavigationSystem::WatchPath(경로, delegate, &질의)`. 매 Tick `UpdatePathSegment` 앞에 `SetWatchedPathStart(id, NavAgentLocation())`를 넣고, Actor 목표면 새 `SetWatchedPathEnd(id, 목표 위치)`도 넣는다(UE 다시 찾기의 시작점·끝점 갱신 — `ND:69–89`). 사건: `Invalidated` → 다시 찾기 대기 표지(옛 점을 계속 따른다 — UE `IsWaitingForRepath`). `Repathed` → 경로를 새 결과로 바꾸고 `HandlePathUpdateEvent()`. `RepathFailed` → 경로 무효 표지(다음 Tick `UpdatePathSegment`가 `Aborted | InvalidPath`). 다시 찾기 질의가 없는 관찰의 `Invalidated`도 무효 표지다.
- **목표 Actor 이동.** Actor 요청이면 마지막 경로 때 목표 위치를 기억하고, `Moving` Tick마다 dt를 쌓아 0.5초(UE `ObservedPathsTickInterval`)가 되면 목표 위치가 100 cm(UE `SetGoalActorObservation(…, 100)`) 넘게 움직였는지 본다. 넘으면 시작 = `NavAgentLocation()`, 끝 = 목표 위치로 `FindPath`(질의 사본). 성공·부분이면 관찰을 옮기고(`UnwatchPath` → 새 `WatchPath`) 목표 위치를 기억한 뒤 `HandlePathUpdateEvent()`, 실패면 무효 표지. 다시 찾기 질의가 없는 요청은 보지 않는다. 직선 경로(통로 빈)는 새 직선 경로 {시작, 끝}이다(UE `AAbstractNavData` 다시 찾기). 목표 Actor가 사라지면 관찰을 그친다(UE `NoLongerObserving`). 견주는 위치는 목표가 Pawn이면 `NavAgentLocation()`, 아니면 Actor 위치다(UE `TickPathObservation`).
- **link 위 미룸.** link 시작 구간을 걷는 중(`HasStartedNavLinkMove` — UE `ShouldPostponePathUpdates`)에 온 `Repathed` 결과는 들고 있다가 그 구간을 마치고 다음 구간으로 넘어갈 때 적용한다. 목표 이동 다시 찾기도 그동안 미룬다(다음 Tick에 다시 본다).
- **`HandlePathUpdateEvent()`** → bool(`PFC:296–339`): Idle이거나 경로가 무효면 받지 않고 거짓 — 부른 쪽이 무효 표지를 켜고 다음 `UpdatePathSegment`가 `Aborted | InvalidPath`로 끝낸다(UE는 그 자리에서 `OnPathFinished` — 아래 지연 규칙). 받으면 목표 Actor가 있을 때 원래 목표 위치를 그 위치로, 정밀 판정 시작을 다시 계산 → `OnPathUpdated()` → 감속 구간을 비우고 `UpdateDecelerationData()`(UE는 비우지 않아 옛 경로 점 번호가 남는다 — 새 경로로 다시 센다) → `Moving`이면 `SetMoveSegment(DetermineStartingPathPoint)`. `pathUpdateSerial`은 경로를 바꿀 때 는다.
- 관찰은 `Reset()`(요청 끝·새 요청·Cleanup)과 컴포넌트 `EndPlay`에서 `UnwatchPath`로 끝낸다. 사건 delegate는 Navigation Tick 끝(Tick 밖 — 7.4절 콜백 창)에 온다. delegate 안에서는 상태 표지·경로 바꾸기만 하고 요청 끝 알림은 다음 경로 추종 Tick이 낸다(UE와 같은 지연 — 끝 알림이 Navigation 콜백 안에서 새 요청을 부르지 않게).

**World 접점 추가**([내비게이션](../Navigation/06-LinksAsyncQueries.ko.md) 6.4절): `NavigationSystem::SetWatchedPathEnd(id, end)`(다시 찾기 질의의 끝점 — 끝난 id·질의 없는 관찰은 거짓), `NavigationSystem::HeuristicScale(agent)` → `Result<double>`(고른 agent의 `NavMeshGenerationSettings::heuristicScale` — navmesh 없음은 `NotReady`).

**Controller 데이터**: `defaultNavigationFilter`(사본 — UE `DefaultNavigationFilterClass`. `SetDefaultNavigationFilter(const NavQueryFilter*)` → `Result<void>`, null은 지움, 사본 할당 실패는 `OutOfMemory`이고 그대로 둔다. `DefaultNavigationFilter()`는 없으면 null), 이벤트 `moveCompleted`(`Event<AiRequestId, PathFollowingResultCode>` — UE `ReceiveMoveCompleted`), virtual hook `OnMoveCompleted(id, const PathFollowingResult&)`. 생성자에서 `pathFollowing.requestFinished`를 구독해 이벤트 → hook 순으로 부른다(`AIC:985–989`).

### 39.6 결정

| ID | 결정 | 근거 |
|---|---|---|
| ERD122 | `PathFollowingComponent`·`BrainComponent` 기반을 CR39가 들인다. CM16은 카탈로그 확인만 한다(NavLinkComponent ND29 선례). Gameplay 모듈 `Gameplay/Ai/`에 둔다 | `MoveTo`는 경로 추종 없이 동작·시험할 수 없다. `AiController`는 Pawn 자동 Possess 기본 타입이라 Gameplay에 있다. behavior tree·perception의 AI 모듈(UE AIModule 대응)은 CR31이 만든다 |
| ERD123 | `Waiting` 상태가 없다 | Rocks `MoveTo`는 동기로 경로를 찾고 `NavPath`에 준비 안 된 상태가 없다. UE `Waiting`은 비동기·meta 경로 전용이다. 다시 찾기 대기 중은 UE처럼 `Moving`으로 옛 점을 따른다 |
| ERD124 | 경로는 컴포넌트가 값으로 가진다. 같은 경로 재요청 재개 분기는 없다 | UE는 공유 포인터로 Controller·관찰자와 경로를 나눈다. Rocks는 관찰을 `NavigationSystem`이 사본으로 한다(NV6b) |
| ERD125 | 목표 Actor 이동 관찰은 경로 추종 컴포넌트가 이동 중 Tick에서 0.5초·100 cm로 한다 | Rocks `NavigationSystem`은 Actor를 모른다. 간격·거리는 UE와 같다. 멈춤 중에는 재지 않는다(UE는 멈춤 중에도 다시 찾는다 — 재개 뒤 첫 간격에 따라잡는다) |
| ERD126 | 내비 바뀜 다시 찾기는 `WatchPath`(다시 찾기 질의)를 쓰고 시작·끝점을 매 Tick 넣는다. link 걷기 중 결과는 구간을 마칠 때 적용한다 | UE 다시 찾기 질의의 시작·끝 갱신(`ND:69–89`)과 `ShouldPostponePathUpdates`의 Rocks 대응이다 |
| ERD127 | Pawn 이동 컴포넌트 Tick은 Controller Tick 뒤(UE `AddPawnTickDependency`), AiController면 경로 추종 Tick 뒤 | 앞은 S12에서 빠진 UE 계약이다. 뒤는 Rocks가 더한다 — UE는 순서를 정하지 않아 한 프레임 늦을 수 있다 |
| ERD128 | request id는 컴포넌트마다 1부터 센다. 0 = Current, 최댓값 = Invalid, 넘치면 1로 | UE는 전역 static이다. id 비교는 한 컴포넌트 안에서만 쓴다. 전역 상태를 두지 않는다 |
| ERD129 | agent 반경·높이는 읽을 때 소유 충돌에서 계산한다 | UE는 등록·capsule 크기 바뀜 때 갱신한다. 같은 값을 통지 없이 낸다 |
| ERD130 | 경로점·link 도착 반경은 컴포넌트 속성(기본 0)이다. `Engine.json5` 섹션을 만들지 않는다 | UE `AISystem` 전역 설정의 기본이 0이다. Navigation을 링크하지 않는 프로그램이 설정 섹션을 못 읽는 문제(NV7b1 리뷰 H)를 피한다 |

### 39.7 시험(완료 조건)

- **CR39a**: 발 위치(대상 bounds·capsule·중력 방향), 충돌 원기둥(capsule·상자·뿌리 충돌 꺼짐 → 전체), agent 크기 덮기 켬·끔, 제동 거리(고정·속도·캐릭터 감속 0), `StopMovementImmediately`가 경로 추종 `OnUnableToMove`를 부름·`StopMovementKeepPathing`은 부르지 않음·`stopMovementAbortPaths` 끔, 떨어짐 시작·착지 알림 한 번씩, 눈 높이·웅크림 눈 높이·view·nav agent 위치, Tick 간선(이동 컴포넌트가 Controller 뒤·Pawn 교체 때 옮김·이동 컴포넌트 없는 Pawn).
- **CR39b**: focus 우선순위(높은 칸 우선·위치 칸에서 Actor 찾기 멈춤·Actor 파괴), control rotation(focus 점·Pawn 회전·pitch 0 규칙·Pawn이 목표면 pitch 유지), `FaceRotation` 부름, 절대 회전 뿌리 갱신·skip, 비유한 거부, Possess·UnPossess의 brain 시작·정리 표지 넷, `StopMovement`·`IsFollowingAPath`, Pawn 교체 때 경로 추종 이동 연결.
- **CR39c**(Floating Pawn — 손으로 만든 경로, navmesh가 필요한 경로 위 판정은 평평한 바닥 navmesh): 요청 → 구간마다 도착 → 성공 이벤트·`DidMoveReachGoal`, 가속 추종의 감속 구간·입력 크기, 직접 속도 추종의 마지막 구간 force 표지, 부분 경로의 최종 반경, 정밀 판정 시작 점, 막힘(움직이지 못하는 agent — 간격 표본 10개), 멈춤·재개(제자리·옮긴 뒤 구간 다시 고르기·navmesh 밖 OffPath·id 불일치 무시), 새 요청이 옛 요청을 `NewRequest`로 끝냄(속도 유지), 즉시 끝내기, `AbortMove` id 불일치 무시, 목표 Actor 충돌 성공, Tick이 Moving일 때만 켜짐, move focus 설정·해제.
- **CR39d**: `MoveToLocation`(투영 실패 Failed + Invalid 즉시 끝, 이미 도착 AlreadyAtGoal, 직선 이동), `MoveToActor`(마지막 구간 목표 추적, 목표 0.5초·100 cm 다시 찾기 — 99 cm는 안 함), 비용 상한 heuristic, 이전 경로 합치기(점·통로), tile 바뀜 다시 찾기(옛 점을 따르다 새 경로로 — 판 gate로 결정적), 다시 찾기 실패 → InvalidPath, link 걷기 중 다시 찾기 미룸, `moveCompleted` 이벤트·hook 순서, 끝 알림 안에서 새 `MoveTo`. 다시 찾기 대기는 다시 찾기 상한 1(Navigation 시험 접점)과 앞 관찰로, link 걷기는 손으로 표시한 link 시작 점으로 결정적으로 만든다. navmesh 바뀜은 Static World `Rebuild`(빌드 번호)다.

### 39.8 리뷰 반영(2026-12-14)

밀린 단계 리뷰(CR39a–d)에서 고친 것과 UE와 다르게 남긴 것이다.

- **고침**: 이동 권한은 `CanStopPathFollowing`(39.4절 — 떨어지는 중 도착 판정·멈출 때 속도 지우기 안 함), 잠금 중 `RequestMove` 거절, 요청 거절 원인 Warning, 이동 컴포넌트가 사라지면 InvalidPath로 끝냄, 캐릭터 `StopActiveMovement`의 가속·요청 속도 지우기(39.2절), heuristic 배율에 filter의 가장 낮은 이동 비용(39.5절). 시험 `PathFollowing_MovementAuthority`·`PathFollowing_LostMovementComponentAborts`, `PathFollowing_ResourceLock`(잠금 중 요청), `AiMove_BuildQueryAndCostLimit`(filter 배율·잘못된 filter). 기본 area 표의 가장 낮은 비용은 1이라 배율 차이는 비용 1 미만 area가 있는 표에서만 드러난다.
- **UE와 다르게 남긴 것**: 다시 찾기 끝점(`UpdateWatchedPathEnds`)에 목표 Pawn의 `MoveGoalOffset`을 더한다(UE `FNavigationPath::GetGoalLocation`은 nav agent 위치만 — offset이 0이 아닐 때만 다르다). `SetMoveSegment`는 같은 점을 넘긴 뒤의 끝 점 표지로 link 반경을 고른다(UE는 넘기기 전 점 표지 — 같은 점 다음이 link인 드문 경우만 다르다).

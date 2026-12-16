# 엔진 런타임 — 34. 이동 컴포넌트 충돌과 Pawn 이동(CM12)

[목차](README.ko.md)

## 34. 이동 컴포넌트 충돌과 Pawn 이동(CM12)

설계일 2026-12-04. [컴포넌트 도입](../ComponentCatalog/08-OutsideFolder.ko.md) 8.4·8.6절 묶음 CM12다. [26장](26-MovementComponents.ko.md) D4 이동 컴포넌트에 충돌 sweep을 붙이고 Pawn 이동 계열을 넣는다. 선행 CM0·CM3·CR16(물리 PH0–PH7)·CR17·CR26은 갖춰졌다. CR27(이동 공통) 중 sweep 이동·겹침 해소는 물리 PH4a·PH4d([물리 모듈](../PhysicsModule/07b-StageDetailsPH4.ko.md) 7.1.10·7.1.13절)가 넣었고, 이 장이 미끄러짐 도우미를 더한다. 바닥 찾기·step up·경사 한계·이동 기반·물리 볼륨은 캐릭터 이동(CM13)과 함께 한다.

UE 기준은 5.8.4(`f45729c0b6`)다. 경로 약어(`RE` = `Engine/Source/Runtime/Engine`): `MC` = `RE/Private/Components/MovementComponent.cpp`, `PMC` = `…/ProjectileMovementComponent.cpp`, `IT` = `…/InterpToMovementComponent.cpp`, `PwMC` = `…/PawnMovementComponent.cpp`, `NMC` = `…/NavMovementComponent.cpp`, `SA` = `RE/Private/GameFramework/SpringArmComponent.cpp`, `FPM` = `RE/Private/FloatingPawnMovement.cpp`, `SPM` = `RE/Private/SpectatorPawnMovement.cpp`, `PW` = `RE/Private/Pawn.cpp`, `CT` = `RE/Private/Controller.cpp`.

### 34.1 단계

| 단계 | 내용 | 모듈 |
|---|---|---|
| CM12a | 기반: 월드 중력, 미끄러짐 도우미(`ComputeSlideVector`·`SlideAlongSurface`·`TwoWallAdjust`), `HandleImpact` hook, 이동 경로 통일(34.2절). 발사체 충돌(sweep·bounce·deflection·sliding·멈춤)과 `projectileBounced` 이벤트(34.3절) | World, Physics(중력 접점) |
| CM12b | PathMover 충돌(`pauseOnImpact`·대기 이벤트·`teleportType`, 34.4절), SpringArm probe sweep(34.5절) | World |
| CM12c | Pawn 이동 입력·Controller 이동 입력 무시(34.6절), `NavMovementComponent`(World), `PawnMovementComponent`·`FloatingPawnMovement`·`SpectatorPawnMovement`(Gameplay — 34.7절) | World, Gameplay |

단계마다 스펙 반영 → 구현 → 리뷰어 1명 → 커밋·push다.

### 34.2 MovementComponent 보강(CM12a)

**월드 중력.** UE `UMovementComponent::GetGravityZ`는 physics volume의 `GetGravityZ`이고(`MC:371`), 기본 volume은 `UWorld::GetGravityZ` → `AWorldSettings::GetGravityZ`(설정이 없으면 `UPhysicsSettings::DefaultGravityZ`)다. Rocks는 World 설정 중력 override와 physics volume이 아직 없다. 그래서:

- `PhysicsScene::GravityZ()`(순수 virtual, cm/s²)를 더한다. Jolt 장면은 자기가 Jolt에 넣은 값(`PhysicsSettings::defaultGravityZ`)을 돌려준다. 시뮬레이션 body와 이동 컴포넌트가 같은 중력을 본다.
- `World::GravityZ()`(UE `UWorld::GetGravityZ`): 물리 장면이 있으면 그 값, 없으면 `DefaultGravityZ`(−980).
- `MovementComponent::GravityZ()`는 World가 있으면 `World::GravityZ()`, 없으면 `DefaultGravityZ`다. World 설정 override(UE `bGlobalGravitySet`·`WorldGravityZ`)는 World 설정이 생길 때, volume별 중력은 CM13 물리 볼륨 때 더한다.

**이동 경로 통일.** sweep 없는 2인자 `MoveUpdatedComponent(delta, rotation)`(D4)을 지운다. UE에는 그런 경로가 없고, sweep을 끈 이동도 `MoveComponent`를 지난다(`MC:526` — 겹침 갱신·body teleport·자식 이동). 회전 이동은 UE처럼 sweep 거짓으로 5인자 판을 부른다(`RotatingMovementComponent.cpp:49–50` `bEnableCollision = false`). 대상이 Primitive가 아니면 지금처럼 sweep 없이 옮긴다.

**충돌 응답 도우미**(모두 protected가 아닌 public virtual — UE와 같다):

- `HandleImpact(hit, timeSlice, moveDelta)`: 기본 빈 hook(UE `MC:377`). 파생이 재정의한다.
- `ComputeSlideVector(delta, time, normal, hit)`(`MC:711`): 평면 제약이 꺼져 있으면 `VectorPlaneProject(delta, normal) × time`, 켜져 있으면 `ConstrainNormalToPlane(normal)`에 투영한다.
- `SlideAlongSurface(delta, time, normal, hit&, handleImpact) → double`(`MC:725–776`): 막는 hit가 아니면 0. slide = `ComputeSlideVector`, slide·delta > 0일 때만 지금 회전으로 `SafeMoveUpdatedComponent`(sweep) → 첫 비율 = hit.time. 막는 hit(시작 겹침 아님)면 `HandleImpact`(첫 비율 × time) → `TwoWallAdjust` → 조정한 slide가 1e-3 이상이고 delta와 같은 쪽이면 두 번째 `SafeMove`, 비율 += hit.time × (1 − 첫 비율), 막혔으면 `HandleImpact`. 반환은 clamp(비율, 0, 1)다. 대상이 없거나 첫 이동이 오류면 0, 두 번째 이동이 오류이거나 첫 `HandleImpact`가 대상을 풀었으면 그때까지의 비율이다(UE는 대상을 역참조하고 bool 결과를 버린다).
- `TwoWallAdjust(delta&, hit, oldNormal)`(`MC:778–811`): oldNormal·hit.normal ≤ 0(90° 이하 모서리)이면 방향 = 정규화(hit.normal × oldNormal), delta = (delta·방향)(1 − hit.time)·방향, 원래와 반대쪽이면 뒤집는다. 아니면 delta = `ComputeSlideVector(delta, 1 − hit.time, hit.normal, hit)`, 원래와 같은 쪽이 아니면 0, 같은 벽(|n·n' − 1| < 1e-4)이면 법선 쪽으로 0.01 cm 민다.
- 상수(이름 있는 상수): `SlideMinDelta` 1e-3(세 성분 모두 이하면 0 — UE `IsNearlyZero(1e-3f)`), `SameWallTolerance` 1e-4(`UE_KINDA_SMALL_NUMBER`), `SameWallNudge` 0.01 cm.

### 34.3 ProjectileMovementComponent 충돌(CM12a)

D4가 데이터만 둔 충돌 칸(`shouldBounce`·`bounciness`·`friction`·`bounceVelocityStopSimulatingThreshold`·`minFrictionFraction`·`bounceAngleAffectsFriction`·`sweepCollision`·`bounceAdditionalIterations`)을 쓴다. setter 범위는 UE ClampMin·Max다(`bounciness`·`friction`·임계 0 이상, `minFrictionFraction` [0, 1], `bounceAdditionalIterations` [0, 4]).

**Tick**(`PMC:141–334`):

1. 이번 갱신 힘을 옮기고 쌓인 힘을 비운다. 기반 Tick(사라진 대상 해제) 뒤 정지했거나 skip이거나 `simulationEnabled`가 거짓이면 끝.
2. 대상의 소유 Actor가 없으면 끝(UE `ActorOwner`·`IsValid` 검사 — 대상 컴포넌트나 소유 Actor가 파괴 대기면 없는 것으로 본다. Rocks 파괴는 프레임 끝이라 이벤트 핸들러가 소유를 파괴하면 같은 Tick의 다음 검사가 이것으로 멈춘다). 대상이 물리 시뮬레이션 중이면 끝(UE `IsSimulatingPhysics` — Rocks는 Primitive의 body 운동 종류가 Dynamic인지).
3. 반복(남은 시간 ≥ `MinTickTime`, 반복 < 최대, 정지 아님): 단계 시간·이동량·회전은 D4와 같다. 이동은 `shouldBounce`면 `SafeMoveUpdatedComponent(sweepCollision)`(박힌 데서 빠져나와도 된다), 아니면 `neverIgnoreBlockingOverlaps` 표지로 `MoveUpdatedComponentWith`(시작 겹침도 막는 hit — 멈춤 이벤트가 난다). 이동 뒤 정지했으면 끝(trigger가 파괴했을 수 있다).
4. 막는 hit가 없으면 `previousHitTime` = 1, `isSliding` 거짓, 속도가 그대로면 `ComputeVelocity(v, 단계)`.
5. 막는 hit면: 속도가 그대로면 hit.time > 1e-4일 때 `ComputeVelocity(옛 v, 단계 × time)`, 아니면 옛 v. 충돌 수 + 1, 남은 몫 = 단계 × (1 − time), `HandleBlockingHit` 결과에 따라 Abort·정지면 반복을 끝내고, Deflect면 bounce 수 + 1 → `HandleDeflection` → `previousHitTime` = time, `previousHitNormal` = 평면 제약 법선, AdvanceNextSubstep이면 `previousHitTime` = 1. 남은 몫 ≥ `MinTickTime`이면 남은 시간에 더하고, 충돌 수 ≤ `bounceAdditionalIterations`면 반복 수를 하나 돌려준다.
6. 끝에 `UpdateComponentVelocity`.

**hook·도우미**(`HandleImpact` 재정의·`LimitVelocity`·`IsVelocityUnderSimulationThreshold`·`StopSimulating`은 public — UE와 같다, 나머지는 protected virtual):

- `HandleBlockingHit(hit, timeTick, moveDelta, subTickRemaining&) → ProjectileHitHandling { Deflect, AdvanceNextSubstep, Abort }`(`PMC:551`): 소유 Actor가 없으면 Abort, `HandleImpact`, 정지했으면 Abort, 시작 겹침이면 Abort(UE Verbose 로그 — Rocks는 Debug), 남은 몫을 다시 계산해 Deflect.
- `HandleImpact` 재정의(`PMC:605`): `shouldBounce`면 v = `ComputeBounceResult`, hook `OnProjectileBounce(hit, 옛 v)` 뒤 이벤트 `projectileBounced`(hit, 옛 v — UE `OnProjectileBounce` delegate 인자 `ImpactResult`·`ImpactVelocity`), 그다음 `LimitVelocity`(이벤트가 속도를 바꿨을 수 있다) → 임계 미만이면 멈춘다. bounce가 아니면 멈춘다. 멈춤은 `StopSimulating(hit)`.
- `ComputeBounceResult(hit, timeSlice, moveDelta)`(`PMC:576`): n = 평면 제약 법선, d = v·n ≤ 0일 때만: 투영 = n × (−d), v += 투영, 마찰 배율 = (`bounceAngleAffectsFriction` 또는 `isSliding`)이면 clamp(−d/|v|, `minFrictionFraction`, 1) × `friction`, 아니면 `friction`, v ×= clamp(1 − 배율, 0, 1), v += 투영 × max(`bounciness`, 0), `LimitVelocity`.
- `HandleDeflection(hit, oldVelocity, numBounces, subTickRemaining&) → bool`(`PMC:336`): 다중 hit = `previousHitTime` < 1이고 hit.time ≤ 1e-4. 미끄러짐 = (다중 hit이고 이전 법선과 같은 방향 — UE `FVector::Coincident`, 내적 ≥ cos 1°에 해당하는 0.999845) 또는 정규화(v)·n ≤ 0.01. 미끄러지면: 다중 hit이고 이전 법선·n ≤ 0이면 v를 정규화(n × 이전 법선) 축에 투영(옛 v와 반대면 뒤집음)하고 평면 제약, 아니면 v = `ComputeSlideVector(v, 1, n, hit)`. 임계 미만이면 `StopSimulating(hit)` 거짓. 남은 몫 > 1e-4면 `HandleSliding`.
- `HandleSliding(hit&, subTickRemaining&) → bool`(`PMC:389`): 이전 법선을 평면 제약한 값을 두고 v × 남은 몫을 지금 회전으로 `SafeMove`(sweep 설정). 정지면 거짓. 다시 막히면 남은 몫을 갱신하고 `HandleBlockingHit`이 Abort·정지면 거짓. 안 막혔으면 적분 뒤 속도의 변화(힘)가 면 안쪽(힘·n < 0)이면 면에 투영한 힘을 더하고 마찰(−정규화(v') × min(−힘·n × `friction`, |v'|))을 빼서 평면 제약, 아니면 적분 속도 그대로. 임계 미만이면 처음 hit로 멈추고 거짓, 남은 몫 0.
- `LimitVelocity(v)`(public — UE와 같다), `IsVelocityUnderSimulationThreshold()`(|v|² < 임계²), `StopSimulating(hit)`(인자가 생긴다 — hook `OnProjectileStop(hit)`·이벤트 `projectileStopped(hit)`).
- 상태(영속하지 않음): `isSliding`, `previousHitTime`(1), `previousHitNormal`(+Z — UE `FVector::UpVector`).

### 34.4 PathMoverComponent 충돌(CM12b)

- 새 칸: `teleportType`(`TeleportMode`, 기본 None — UE `TeleportType`), `checkIfStillInWorld`(참 — UE `bCheckIfStillInWorld`, KillZ 검사가 생길 때 쓴다). 상태 `waiting`(영속하지 않음, `IsWaiting()`).
- Tick(`IT:47–188`): 기반 Tick, 대상·소유 Actor·skip·물리 시뮬레이션·정지·제어점 없음 검사(D4 + 소유 Actor·시뮬레이션). 반복마다 목표 시간·이동량·velocity는 D4와 같고, 이동은 `pauseOnImpact`가 거짓이고 동작이 OneShot이 아니면 `SafeMoveUpdatedComponent(sweep, teleportType)`, 아니면 `neverIgnoreBlockingOverlaps` 표지 이동이다. 대기 중이 아니면 시간 = `CalculateNewTime(지금, 단계 × hit.time, hit)`(끝 이벤트가 이 hit를 받는다 — 방향 반전만 빈 hit, UE `DummyHit`). 막히지 않았고 대기 중이었으면 hook `OnPathWaitEnd(hit, 시간)` → 이벤트 `pathWaitEnded`, 대기 해제(UE는 hit.time ≠ 0 — 34.10절 8). 막는 hit가 없으면 D4와 같다(정지·끝 반사 몫). 막는 hit면 `HandleHitWall`(소유 Actor 없음·대상 사라짐이면 반복 끝) → bounce 수 + 1, 남은 몫 = 단계 × (1 − time). 반사 2번까지 남은 몫을 더 돈다.
- 대기 중에는 시간이 나아가지 않고 같은 목표로 매 Tick 다시 움직여 본다(UE 그대로 — 막은 것이 비키면 이어 간다).
- `HandleImpact` 재정의(`IT:321`): `pauseOnImpact`면 대기 중이 아닐 때 hook `OnPathWaitBegin(hit, 시간)` → 이벤트 `pathWaitBegan`, 대기 시작. 아니면 OneShot은 정지 + `StopSimulating(hit)`, OneShotReverse는 역방향 중이면 같은 정지, 아니면 방향 반전(hit), LoopReset은 시간 0 + reset 이벤트(hit), PingPong은 방향 반전(hit).
- `StopSimulating(hit)`(public, UE `IT:297`): 대상 해제(Tick 꺼짐), velocity 0, 정지 이벤트(hit, 지금 시간).

### 34.5 SpringArmComponent probe(CM12b)

- 새 칸 `probeChannel`(`CollisionChannel`, 기본 Camera — UE `SA:35` `ECC_Camera`). 상태 `cameraFixed`·`unfixedCameraPosition`(영속하지 않음 — UE `bIsCameraFixed`·`UnfixedCameraPosition`), 조회 `IsCollisionFixApplied()`·`UnfixedCameraPosition()`.
- `UpdateDesiredArmLocation`의 끝(`SA:189–212`): `doCollisionTest`이고 `targetArmLength` ≠ 0이면 팔 시작 → 원하는 끝을 반경 `probeSize` 구로 `ShapeTraceFirst`(채널 `probeChannel`, 응답 기본, 단위 회전, 소유 Actor 무시, complex 아님 — UE `SweepSingleByChannel`). `unfixedCameraPosition` = 원하는 끝, 결과 = `BlendLocations(원하는 끝, hit.location, 막혔는지, dt)`(protected virtual, 기본은 막혔으면 hit 위치 — `SA:227`), 같으면 `cameraFixed` 거짓. 시험하지 않으면 결과 = 원하는 끝, `cameraFixed` 거짓.
- `OnRegister`의 첫 갱신은 UE처럼 trace 없이(`UpdateDesiredArmLocation(false, …)` — `SA:239`) 한다. 물리 장면이 없는 World에서 trace는 hit 없음이다.

### 34.6 Pawn 이동 입력과 Controller(CM12c)

**Pawn**(UE `PW:810–872`):
- `AddMovementInput(worldDirection, scale = 1, force = false)`: 이동 컴포넌트가 있으면 `AddInputVector(방향 × scale, force)`, 없으면 내부 더하기.
- 내부 더하기(UE `Internal_AddMovementInput` — Gameplay 안에서만, `PawnMovementComponent`가 friend): force거나 이동 입력이 무시되지 않으면 `controlInputVector` += 값.
- `PendingMovementInputVector()`, `LastMovementInputVector()`, `ConsumeMovementInputVector()`(이동 컴포넌트가 있으면 그쪽, 없으면 내부 소비: last = 대기 값, 대기 값 0, last 반환).
- `IsMoveInputIgnored()`: Controller가 있고 그 Controller가 무시하면 참(`PW:810`).
- `MovementComponentHandle()`(UE `GetMovementComponent` — `FindComponentByClass<UPawnMovementComponent>`): 컴포넌트 순서로 처음 `PawnMovementComponent`다.
- 상태 `controlInputVector`·`lastControlInputVector`는 영속하지 않는다(UE Transient).
- 조종이 바뀔 때 정리(UE `Pawn.cpp:737`·`:906–912`): `UnPossessed` 끝에 쌓인 입력을 소비하고, `Restart`는 이동 컴포넌트를 `StopMovementImmediately`한 뒤 입력을 소비하고 `OnRestart`를 부른다. 옛 Controller의 입력·속도가 새 조종으로 넘어가지 않는다.
- 비유한 입력은 모든 입력 경로가 지나는 내부 더하기에서 Warning과 함께 버린다(34.10절 11).

**Controller**(UE `CT:90–188`):
- `SetIgnoreMoveInput(ignore)`(수 세기: 참 +1, 거짓 −1, 0 아래로 가지 않음, 255에서 멈춤 — UE uint8은 256번째에 0으로 넘친다), `ResetIgnoreMoveInput()`, `IsMoveInputIgnored()`(수 > 0).
- `PlayerController::OnPossess`는 무시 수를 0으로 되돌린다(UE `ClientRestart` — `PlayerController.cpp:820` `ResetIgnoreInputFlags`).
- `IsLocalController()`: 네트워크 단계 전에는 참이다(UE standalone 분기 `CT:94` — 복제·역할 판정은 CR24·CR28). `IsLocalPlayerController()`: `PlayerController`이고 `IsLocalController()`다(UE `Controller.h:420` inline — `IsPlayerController() && IsLocalController()`).
- `IsFollowingAPath()`: 거짓(UE는 navigation system 경로 추종 — CR30 때 바꾼다).

### 34.7 Pawn 이동 컴포넌트(CM12c)

| Rocks | UE | 부모 | 모듈 |
|---|---|---|---|
| `NavMovementComponent` | `UNavMovementComponent`(abstract) | `MovementComponent` | World |
| `PawnMovementComponent` | `UPawnMovementComponent`(abstract) | `NavMovementComponent` | Gameplay |
| `FloatingPawnMovement` | `UFloatingPawnMovement` | `PawnMovementComponent` | Gameplay |
| `SpectatorPawnMovement` | `USpectatorPawnMovement` | `FloatingPawnMovement` | Gameplay |

UE처럼 `NavMovementComponent`·`PawnMovementComponent`는 그 자체로는 움직이지 않는다(Tick은 기반 그대로). Pawn을 아는 클래스는 Gameplay에 둔다(World는 Gameplay를 모른다 — ERD49와 같은 이유).

**NavMovementComponent**(UE `NMC`, 경로 추종 연동은 CR30):
- 데이터 `NavMovementProperties`(UE `FNavMovementProperties` — `NavigationTypes.h:418–441`): `fixedPathBrakingDistance` 0, `updateNavAgentWithOwnersCollision` 참, `useAccelerationForPaths` 거짓, `useFixedBrakingDistanceForPaths` 거짓, `stopMovementAbortPaths` 참. agent 속성(`FNavAgentProperties` 반경·높이·step 높이·이동 능력)은 내비게이션 데이터라 CR30·CM13 때 더한다.
- `RequestDirectMove(velocity, forceMaxSpeed)`(UE `NMC:132` — velocity = 값, 비유한이면 Warning과 함께 버림 — 34.10절 11), `RequestPathMove(moveInput)`(기반은 아무것도 하지 않는다 — UE `NMC:137`), `CanStopPathFollowing()`(참), `ClearFixedBrakingDistance()`(`useFixedBrakingDistanceForPaths` 거짓 — UE `NMC:147`), 상태 질의 `IsFalling`·`IsMovingOnGround`·`IsSwimming`·`IsFlying`·`IsCrouching`(기반 거짓, 캐릭터 이동이 재정의).
- `StopMovementImmediately`는 기반 그대로다(UE는 `stopMovementAbortPaths`면 경로 추종 agent도 멈춘다 — CR30).

**PawnMovementComponent**(UE `PwMC:18–110`):
- `SetUpdatedComponent` 재정의(기반의 `SetUpdatedComponent`를 virtual로 바꾼다): 대상의 소유가 `Pawn`이 아니면 `TypeMismatch`(UE `ensureMsgf` 뒤 무시 — Rocks는 오류로 알린다), 성공하면 `PawnOwner()` = 소유 Pawn(대상 해제면 null).
- `AddInputVector(worldAccel, force)`·`PendingInputVector()`·`LastInputVector()`·`ConsumeInputVector()`는 소유 Pawn의 내부 값으로 위임한다(Pawn이 없으면 0·무시). `IsMoveInputIgnored()`: 대상과 Pawn이 있으면 Pawn 값, 없으면 참(`PwMC:50`). `RequestPathMove(input)`: Pawn 내부 더하기(UE `PwMC:87` — force 거짓). `ControllerHandle()`: Pawn의 Controller.
- UE `OnTeleported`·`MarkForClientCameraUpdate`·비동기 물리 상태 RPC는 네트워크 단계(CR28)다.

**FloatingPawnMovement**(UE `FPM`):
- 데이터: `maxSpeed` 1200, `acceleration` 4000, `deceleration` 8000(cm/s, cm/s²), `turningBoost` 8(0 이상 — UE ClampMin). setter: `maxSpeed`는 0 이상(UE는 범위가 없다 — 34.10절 12), `acceleration`·`deceleration`은 유한하면 받고 절댓값을 쓴다(UE와 같다). `MaxSpeed()`가 `maxSpeed`다. 상태 `positionCorrected`(영속하지 않음).
- Tick(`FPM:23–81`): 기반 Tick(사라진 대상 해제 — UE는 파괴 대기 대상이 skip을 통과해 Super가 푼다, 회전·발사체와 같은 순서) → skip이거나 Pawn·대상이 없으면 끝 → Controller가 있고 `IsLocalController`일 때만: (`IsLocalPlayerController`이거나 `IsFollowingAPath`가 거짓이거나 `useAccelerationForPaths`)면 `ApplyControlInputToVelocity(dt)`, 아니면 최대 속도를 넘을 때 속도를 최대 속도로 자른다. `positionCorrected` 거짓, Δ = v·dt가 1e-6보다 크면 지금 회전으로 `SafeMoveUpdatedComponent`(sweep), 막는 hit면 `HandleImpact` 뒤 `SlideAlongSurface(Δ, 1 − time, normal, hit, true)`, 위치가 보정되지 않았으면 v = (새 위치 − 옛 위치)/dt. 끝에 `UpdateComponentVelocity`. 입력 적용 뒤·이동 전에 KillZ 보정 `LimitWorldBounds`(WT5c — [WorldSettings](../WorldSettings/03-Fields.ko.md) 3.4.4절).
- `ApplyControlInputToVelocity(dt)`(`FPM:103–145`): 입력 = clamp(대기 입력, 1), 아날로그 = |입력|, 최대 = `MaxSpeed()` × 아날로그, 넘침 = `IsExceedingMaxSpeed(최대)`. 아날로그 > 0이고 넘치지 않으면 v ≠ 0일 때 v += (입력 × |v| − v) × clamp(dt × `turningBoost`, 0, 1). 아니면 v ≠ 0일 때 |v| = max(|v| − |`deceleration`| × dt, 0)로 줄이고, 넘치던 중 최대 아래로 내려가면 옛 방향 × 최대로 둔다. 그다음 새 상한 = 넘치면 |v|, 아니면 최대, v += 입력 × |`acceleration`| × dt, 상한으로 자르고 입력을 소비한다.
- `ResolvePenetration` 재정의: 기반 결과를 `positionCorrected`에 OR한다(`FPM:147`).

**SpectatorPawnMovement**(UE `SPM`): `deceleration` 기본 12000, 데이터 `ignoreTimeDilation`(거짓). Tick: `ignoreTimeDilation`이면 dt 대신 `unscaledDeltaSeconds`로 Floating Tick을 부른다(UE `FApp::GetDeltaTime`).

UE `ADefaultPawn`·`ASpectatorPawn` Actor(구 충돌 + 이 이동 + 기본 입력 바인딩)는 게임 프레임워크 Actor라 이 묶음에 넣지 않는다(CR26 후속).

### 34.8 이벤트

26.1절 표에 더한다(hook → 이벤트 순서, World 장부 밖에서는 hook만):

| Rocks 이벤트 | UE delegate | 인자 | 발행 |
|---|---|---|---|
| `ProjectileMovementComponent::projectileBounced` | `OnProjectileBounce`(`RE/Classes/GameFramework/ProjectileMovementComponent.h:208`) | `impactResult`(`const HitResult&`), `impactVelocity`(`Vec3d` 값) | bounce 계산 뒤 — hook `OnProjectileBounce` 뒤 |
| `PathMoverComponent::pathWaitBegan` | `OnWaitBeginDelegate`(`RE/Classes/Components/InterpToMovementComponent.h:115`) | `impactResult`, `time` | `pauseOnImpact` 충돌 — hook `OnPathWaitBegin` 뒤 |
| `PathMoverComponent::pathWaitEnded` | `OnWaitEndDelegate`(같은 헤더 `:119`) | `impactResult`, `time` | 대기 뒤 다시 움직임 — hook `OnPathWaitEnd` 뒤 |

기존 `projectileStopped`·`pathStopped`·`pathReset`·`pathReversed`는 충돌로 나면 그 hit를 받는다(끝 도달·`StopMovementImmediately`는 빈 hit 또는 이동 hit — UE와 같다).

### 34.9 결정

| ID | 항목 | 결정 | 근거 |
|---|---|---|---|
| ERD82 | 월드 중력 | 유효 WorldSettings `overrideWorldGravity` ? `globalGravityZ` : 프로젝트 기본(물리 장면이 있으면 `PhysicsScene::DefaultGravityZ` — 프로젝트 물리 설정, 없으면 −980). 물리 장면은 이 값을 `SetGravityZ`로 받는다(WT5b 개정 — [WorldSettings](../WorldSettings/03-Fields.ko.md) 3.4.3절) | UE `AWorldSettings::GetGravityZ`. 장면의 적용 값을 읽지 않아 순환이 없다 |
| ERD83 | 이동 경로 | sweep 없는 2인자 `MoveUpdatedComponent` 삭제, 모두 `MoveComponent` | UE 경로 하나(겹침 갱신·body teleport가 빠지지 않게) |
| ERD84 | PathMover 충돌 이벤트 | time은 경로 시간, OneShot 충돌 정지는 한 번 발행 | UE는 단계 초를 넘기고(`IT:328`) 정지를 두 번 발행한다(`HandleImpact`·`StopSimulating`) — 26.1절 인자 정의와 맞춘다 |
| ERD85 | 모듈 | `NavMovementComponent`는 World, Pawn 이동 계열은 Gameplay | World는 Pawn을 모른다(ERD49) |
| ERD86 | 네트워크 전 Controller | `IsLocalController` 참, `IsFollowingAPath` 거짓 | UE standalone 동작, 경로 추종은 CR30 |
| ERD87 | Pawn 아닌 소유 | `PawnMovementComponent::SetUpdatedComponent`가 `TypeMismatch` | UE ensure 뒤 조용히 무시 — 실패는 알린다(조용한 대체 금지) |

### 34.10 UE와 다른 점

1. KillZ·월드 경계 검사(`CheckStillInWorld`·`LimitWorldBounds`·`FellOutOfWorld`·`OutsideWorldBounds`)는 WT5c가 넣는다([WorldSettings](../WorldSettings/03-Fields.ko.md) 3.4.4절 — 호출 자리·발사체와 경로 이동의 자기 판정은 UE와 같다). 권한 판정(복제 프록시 제외)은 네트워크 단계가 더한다.
2. physics volume(`GetPhysicsVolume`·`IsInWater`·`PhysicsVolumeChanged`)은 CM13이다. 중력은 ERD82다.
3. 발사체 네트워크 보간(`SetInterpolatedComponent`·`MoveInterpolationTarget`·throttle)은 CR28이다. 지연 이동 갱신(`FScopedMovementUpdate`·`bSimulationUseScopedMovement`)은 Rocks에 아직 없어 이동마다 바로 갱신한다.
4. `bUpdateOnlyIfRendered`(렌더 시간 기반 skip)는 렌더 단계다.
5. `AddRadialForce`·`AddRadialImpulse`(기반 빈 virtual)는 CM14a에서 `RadialForceComponent`와 함께 들였다([36.5절](36-PhysicsHelpers.ko.md)).
6. ERD84의 PathMover 이벤트 time·발행 횟수.
7. 발사체 속도 허용 오차는 UE 복제 양자화 기본(`RoundWholeNumber` — 1 cm/s) 고정이다(D4 `RotationVelocityTolerance`).
8. PathMover 대기는 막히지 않은 이동에서 끝난다. UE는 hit.time ≠ 0이면 끝내므로(`IT:140`), 막힌 채 pullback·float 오차로 조금 움직인 프레임마다 대기 끝과 시작이 번갈아 발행된다.
9. 정지·처음으로 알림은 한 번이다: 발사체 bounce hook·이벤트가 멈췄으면 `HandleImpact`가 다시 멈추지 않고, PathMover는 같은 이동에서 끝 도달이 이미 멈췄으면(OneShot·OneShotReverse) 대상만 풀고, LoopReset은 시간이 이미 0이면 reset을 다시 알리지 않는다. UE는 이 경우들에 두 번 발행한다.
10. 상태 초기화: 발사체 `StopSimulating`은 미끄러짐 상태(`isSliding`·이전 hit)를, PathMover `RestartMovement`·`StopSimulating`은 대기 상태를 지운다. UE는 남겨 다시 쓸 때 첫 bounce 마찰·경로 시간에 옛 상태가 섞인다.
11. 비유한 이동 입력(Pawn·이동 컴포넌트·경로 추종 입력 모두)과 비유한 `RequestDirectMove` 속도는 Warning과 함께 버린다(UE는 그대로 더하거나 대입해 속도가 NaN이 된다).
12. `FloatingPawnMovement::SetMaxSpeed`는 음수를 거부한다(UE `MaxSpeed`는 범위가 없다). Pawn이 아닌 소유 경고는 컴포넌트마다 한 번이다(자동 등록 재시도마다 내지 않는다 — UE ensure도 한 번).

### 34.11 시험

- CM12a — `Physics/Tests/PhysicsMovementCollisionTests.cpp`(`MovementCollision_` 접두, Jolt World — `PhysicsBodyFixture`): 월드 중력(물리 장면 값·장면 없음 −980·발사체 scale), `ComputeSlideVector`(평면 제약 유무), `TwoWallAdjust`(90° 모서리 방향·같은 벽 nudge·반대쪽 0), `SlideAlongSurface`(벽 비스듬 이동 비율·두 벽 모서리·handleImpact 횟수), 발사체: bounce 없는 벽 충돌 정지(정지 위치·hit·이벤트 1회), bounce(반사 속도 = 손계산 `bounciness`·`friction`, `projectileBounced` 인자 옛 속도), 임계 미만 정지, 바닥 미끄러짐(중력 + 마찰로 감속·바닥 위 유지), 90° 모서리 다중 hit, 박힌 채 시작(bounce면 빠져나옴, 아니면 Abort·정지), `bounceAdditionalIterations` 남은 시간 소진(좁은 통로에서 한 Tick 여러 bounce), bounce 이벤트가 소유 Actor를 파괴하면 그 Tick 시뮬레이션 멈춤, 바닥 미끄러짐 중 `IsSliding`, 물리 시뮬레이션 대상 skip, 회전 이동이 sweep 없이 지남. World 시험(`WorldMovementComponentTests`)은 2인자 삭제에 맞춰 고친다.
- CM12b — 같은 파일: PathMover 벽 충돌 네 동작(OneShot 정지 1회·OneShotReverse 귀환 중 막혀 정지 1회·LoopReset·PingPong 반전 hit), 끝 도달 알림의 이동 hit와 반전 끝 도달의 빈 hit, `pauseOnImpact` 대기 시작·끝 이벤트(막는 상자를 치우면 이어 감)와 대기 중 시간 고정, 끝 이벤트의 이동 hit; SpringArm probe(벽 사이 팔 끝 = hit 위치, `IsCollisionFixApplied`·`UnfixedCameraPosition`, 소유 Actor 무시, `doCollisionTest` 끔·길이 0이면 trace 없음(socketOffset이 벽 너머여도), 채널 응답 Ignore면 통과).
- CM12c — `Gameplay/Tests/PawnMovementTests.cpp`(`PawnMovement_` 접두, 물리 장면 없는 World): Pawn 입력 더하기·소비·마지막 값, 이동 컴포넌트 위임, Controller 무시 수 세기·force, Pawn 아닌 소유 거부, Floating 가속·감속·turning boost·최대 속도·아날로그 배율·최대 넘친 상태 감속, AI Controller(`IsLocalPlayerController` 거짓) 입력 적용과 최대 속도 자르기, Controller 없으면 정지, Spectator 시간 배율 무시(unscaled delta). AI 경로 추종 중 최대 속도 자르기와 `useAccelerationForPaths`, 넘치던 속도가 최대 아래로 내려가지 않음, 무시 수 255 포화, Pawn 소비의 컴포넌트 위임, possess·Restart 정리, 갱신 대상 파괴 뒤 해제. 충돌 미끄러짐은 CM12a 기반 시험(`SlideAlongSurface`)이 덮는다. `positionCorrected` 누적은 물리 장면과 Gameplay가 함께 있는 시험이 필요해(Physics 시험은 World·Collision만 의존 — Modular 시험) 캐릭터 이동(CM13) 시험과 함께 넣는다.

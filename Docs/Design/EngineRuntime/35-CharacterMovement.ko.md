# 엔진 런타임 — 35. 캐릭터 이동(CM13)

[목차](README.ko.md)

## 35. 캐릭터 이동(CM13)

설계일 2026-12-04. [컴포넌트 도입](../ComponentCatalog/08-OutsideFolder.ko.md) 8.4·8.6절 묶음 CM13과 결정 CD15(UE 안정판 `UCharacterMovementComponent` 구조, Mover는 참고만, 단독 실행 먼저)다. CM12([34장](34-MovementCollision.ko.md))의 sweep 이동·미끄러짐·Pawn 이동 위에 선다. 선행 CR19(root motion)·CR28(네트워크 예측)·CR30(내비 walking)·CR31(회피)은 아직 없어 그 부분을 빼고 들인다(35.9절).

UE 기준은 5.8.4(`f45729c0b6`)다. 경로 약어: `CMC` = `Engine/Source/Runtime/Engine/Private/Components/CharacterMovementComponent.cpp`, `CMH` = `…/Classes/GameFramework/CharacterMovementComponent.h`, `CH` = `…/Private/Character.cpp`.

### 35.1 단계

| 단계 | 내용 |
|---|---|
| CM13a | `Character` 액터, `CharacterMovementComponent` 핵심: 데이터, 이동 모드 상태 머신, 중력 방향, 입력 → 가속, 속도·제동, 회전, 힘·충격량·launch, 바닥 찾기(perch 포함), walking(경사·step up·난간), falling(air control·착지·꼭대기 substep), flying, 점프. 이 단계 끝에 걷고 뛰고 떨어지는 캐릭터가 동작한다 |
| CM13b | 웅크리기(capsule 높이 변경·겹침 검사), 움직이는 바닥(based movement — 바닥 이동·회전 따라가기, 점프 때 바닥 속도 물려받기), 물리 상호작용(밀기·서 있는 무게·반발) |
| CM13c | swimming과 물리 볼륨(CR27 나머지 — 물·유체 마찰·종단 속도 영역) |

### 35.2 Character(Gameplay)

UE `ACharacter`(`CH`). `Pawn` 파생, Gameplay 모듈.

- 구성: root `CapsuleComponent`(반지름 34, 반 높이 88, 충돌 profile `Pawn`, `canCharacterStepUpOn` No — UE `CH` 생성자), `CharacterMovementComponent`(갱신 대상 = capsule). skeletal `Mesh`는 CM7, 편집 화살표는 편집기 단계다.
- `CapsuleComponentHandle()`·`CharacterMovementHandle()`.
- 점프 상태(영속 칸 `jumpMaxHoldTime` 0·`jumpMaxCount` 1, 나머지는 영속하지 않음): `pressedJump`·`jumpKeyHoldTime`·`jumpForceTimeRemaining`·`jumpCurrentCount`·`jumpCurrentCountPreJump`·`wasJumping`. 함수는 UE와 같다: `Jump`·`StopJumping`·`CanJump`(웅크림 아님 + `JumpIsAllowedInternal`)·`CheckJumpInput`·`ClearJumpInput`·`ResetJumpState`·`IsJumpProvidingForce`·`CanJumpWhileFalling`(기본 거짓, virtual).
- `LaunchCharacter(velocity, xyOverride, zOverride)`(UE — 덮어쓰지 않는 성분은 root 컴포넌트 속도를 더한다, 축은 월드 XY·Z 그대로 UE와 같다).
- 시작(`OnStart` — UE `PostInitializeComponents`): Controller가 없고 `runPhysicsWithNoController`면 기본 이동 모드로 둔다. 조종되면 `OnRestart`(UE `Restart`)가 점프 상태를 비우고 기본 이동 모드로 둔다.
- hook(protected virtual)과 이벤트 필드(26.1절과 같은 꼴): `OnLanded(hit)` → `landed`, `OnJumped()` → `jumped`, `OnJumpApex()` → `jumpApexReached`(UE `NotifyJumpApex`·`OnReachedJumpApex`), `OnMovementModeChanged(이전 모드, 이전 custom)` → `movementModeChanged`(UE는 jump 상태 정리를 이 함수에서 한다 — Rocks는 정리 뒤 hook), `OnWalkingOffLedge(바닥 법선, 접촉 법선, 위치, dt)`, `OnFalling()`(UE `Falling`), `OnLaunched(velocity, xy, z)`.
- `CanBeBaseForCharacter`(UE `APawn::CanBeBaseForCharacter` — root Primitive의 `canCharacterStepUpOn`이 Owner가 아니면 그 값, 아니면 참): World `Actor`에 virtual `CanBeBaseForCharacter(pawn)`(기본 참)을 더하고 Pawn이 재정의한다. `PrimitiveComponent::CanCharacterStepUp(pawn)`(UE `PrimitiveComponent.cpp:5287`)도 더한다.
- 조종 회전(UE `APawn::FaceRotation`·`bUseControllerRotationYaw` 등): `Pawn`에 `useControllerRotationPitch`·`Yaw`(Character 기본 참)·`Roll` 데이터와 `FaceRotation(rotation)`을 더하고, `PlayerController`가 control rotation을 정한 뒤 조종 Pawn의 `FaceRotation`을 부른다(UE `APlayerController::UpdateRotation`). Pawn 기본값은 셋 다 거짓이다(UE `APawn`).

### 35.3 CharacterMovementComponent 데이터

UE `CMH` 속성 가운데 단독 실행에 쓰는 것을 같은 이름·기본값(`CMC:653–829`)으로 들인다(영속): `gravityScale` 1, `maxStepHeight` 45, `jumpZVelocity` 420, `jumpOffJumpZFactor` 0.5, `walkableFloorAngle`/`walkableFloorZ`(0.71 — setter가 서로 맞춘다), `groundFriction` 8, `maxWalkSpeed` 600, `maxWalkSpeedCrouched` 300, `maxSwimSpeed` 300, `maxFlySpeed` 600, `maxCustomMovementSpeed` 600, `maxAcceleration` 2048, `minAnalogWalkSpeed` 0, `brakingFrictionFactor` 2, `brakingFriction` 0, `brakingSubStepTime` 1/33, `brakingDecelerationWalking` 2048·`Falling` 0·`Swimming` 0·`Flying` 0, `airControl` 0.05, `airControlBoostMultiplier` 2, `airControlBoostVelocityThreshold` 25, `fallingLateralFriction` 0, `crouchedHalfHeight` 40, `buoyancy` 1, `perchRadiusThreshold` 0, `perchAdditionalHeight` 40, `rotationRate` (0, 360, 0), `useSeparateBrakingFriction` 거짓, `dontFallBelowJumpZVelocityDuringJump` 참, `applyGravityWhileJumping` 참, `useControllerDesiredRotation`·`orientRotationToMovement` 거짓, `forceMaxAccel` 거짓, `runPhysicsWithNoController` 거짓, `canWalkOffLedges` 참, `canWalkOffLedgesWhenCrouching` 거짓, `maxOutOfWaterStepHeight` 40, `outOfWaterZ` 420, `mass` 100, `maxSimulationTimeStep` 0.05 [0.0166, 0.5], `maxSimulationIterations` 8 [1, 25], `maxJumpApexAttemptsPerSimulation` 2, `maxDepenetrationWithGeometry` 500, `maxDepenetrationWithPawn` 100, `ledgeCheckThreshold` 4, `jumpOutOfWaterPitch` 11.25, `defaultLandMovementMode` Walking, `defaultWaterMovementMode` Swimming, `maintainHorizontalGroundVelocity` 참, `impartBaseVelocityX`·`Y`·`Z`·`impartBaseAngularVelocity` 참, `alwaysCheckFloor` 참, `useFlatBaseForFloorChecks` 거짓, `requestedMoveUseAcceleration` 참, `gravityDirection` (0, 0, −1), 물리 상호작용 데이터(`enablePhysicsInteraction` 참 등 — 쓰임은 CM13b). 범위·setter 검증은 UE ClampMin·Max다.

상태(영속하지 않음): `movementMode`(`MovementMode { None, Walking, NavWalking, Falling, Swimming, Flying, Custom }` — 영속 칸은 기본 모드 둘뿐이다), `customMovementMode`, `groundMovementMode`, `acceleration`, `analogInputModifier`, `currentFloor`(`FindFloorResult`), `pendingImpulseToApply`·`pendingForceToApply`·`pendingLaunchVelocity`, `requestedVelocity`·`hasRequestedVelocity`·`requestedMoveWithMaxSpeed`, `justTeleported`·`forceNextFloorCheck`·`movementInProgress`·`notifyApex`, `numJumpApexAttempts`, `lastUpdateLocation`·`Rotation`·`Velocity`, 중력 변환 `worldToGravity`·`gravityToWorld`·`hasCustomGravity`, 바닥 base(`movementBase` — CM13a는 바닥 컴포넌트 handle만 기록, 따라 움직이기는 CM13b).

`FindFloorResult`(UE `FFindFloorResult`): `blockingHit`·`walkableFloor`·`lineTrace`·`floorDist`·`lineDist`·`hitResult`, `SetFromSweep`·`SetFromLineTrace`·`Clear`·`IsWalkableFloor`·`GetDistanceToFloor`(line이면 lineDist).

상수(UE 그대로, 이름 있는 상수): `MinTickTime` 1e-6, `MinFloorDist` 1.9, `MaxFloorDist` 2.4, `BrakeToStopVelocity` 10, `SweepEdgeRejectDistance` 0.15, `MaxStepSideZ` 0.08, `VerticalSlopeNormalZ` 0.001, 꼭대기 substep 최소 시간 1e-4, 회전 허용 오차 1e-3.

### 35.4 Tick과 이동 흐름

- Tick 단계는 PrePhysics(기반과 같다). 순서(UE `TickComponent` `CMC:1650` 단독 실행 분기): 입력 소비 → 대상·Character 없거나 skip이면 끝 → 기반 Tick → 대상이 물리 시뮬레이션 중이면 쌓인 힘을 비우고 끝 → 로컬 조종이거나(Controller의 `IsLocalController`) Controller 없이 `runPhysicsWithNoController`면 `ControlledCharacterMove`(점프 입력 확인 → 가속 = `ScaleInputAcceleration(ConstrainInputAcceleration(입력))` → 아날로그 배율 → `PerformMovement`). 물리 상호작용(CM13b)은 그 뒤다.
- `PerformMovement`(`CMC:2772–3170`, root motion·네트워크 분기 제외): 모드 None이거나 대상이 Movable이 아니거나 시뮬레이션 중이면 힘을 비우고 끝. 걷는 중 밖에서 옮겨졌으면 다음 바닥 검사 강제. 쌓인 힘 적용 → 이동 전 상태 갱신(웅크림 — CM13b) → 대기 launch 처리 → 힘 비움 → 점프 입력 정리 → `StartNewPhysics(dt, 0)` → 이동 뒤 상태 갱신 → `PhysicsRotation` → 요청 속도 소비 → `OnMovementUpdated` hook → `UpdateComponentVelocity` → 이벤트 `movementUpdated`(UE `OnCharacterMovementUpdated` — dt, 옛 위치, 옛 속도) → `UpdateComponentVelocity`(이벤트가 속도를 바꿨을 수 있다) → last 값 저장(UE `CallMovementUpdateDelegate` 순서).
- 이동 중(`StartNewPhysics` 안) 갱신 대상을 바꾸면 이동 끝에 적용한다(UE `bDeferUpdateMoveComponent`).
- `OnRegister`는 저장·편집으로 들어온 설정을 검사하고(범위 밖이면 Warning 뒤 기본값) 저장된 `gravityDirection`에서 중력 변환을 다시 만든다(setter를 거치지 않은 값).
- `StartNewPhysics(dt, iterations)`(`CMC:3531`): 모드별 `PhysWalking`·`PhysFalling`·`PhysFlying`·`PhysSwimming`(CM13c)·`PhysCustom`(빈 virtual). NavWalking은 내비(CR30) 전에는 Walking으로 바꾼다(UE `SetMovementMode`가 navmesh가 없으면 Walking).
- `SetMovementMode`·`OnMovementModeChanged`·`SetDefaultMovementMode`(`CMC:1319–1450`): Walking 진입은 속도를 바닥 평면에 투영하고 바닥을 찾아 높이를 맞추고 base를 정한다. 그 밖은 바닥을 비우고, Falling이면 바닥 속도 물려받기(CM13b) 뒤 Character `OnFalling`, base 해제, None이면 정지·점프 정리·힘 비움. 끝에 Character `OnMovementModeChanged`.

### 35.5 속도·회전·힘

UE와 같다: `CalcVelocity`(`CMC:3863`, 회피 제외), `ApplyRequestedMove`·`RequestDirectMove`·`RequestPathMove`(경로 추종 요청 — 34.7절 기반 위), `ApplyVelocityBraking`(`CMC:4377`), `GetMaxSpeed`·`GetMinAnalogSpeed`·`GetMaxBrakingDeceleration`·`GetMaxAcceleration`, `ConstrainInputAcceleration`·`ScaleInputAcceleration`·`ComputeAnalogInputModifier`(`CMC:8121–8155`), `PhysicsRotation`·`ComputeOrientToMovementRotation`·`GetDeltaRotation`·`ShouldRemainVertical`(`CMC:6601–6755` — CVar `bPreventNonVerticalOrientationBlock` 기본 1 동작), 회전 Controller 경로는 `Controller::DesiredRotation()`(UE `GetDesiredRotation` — 기본 control rotation, virtual), `AddImpulse`·`AddForce`·`Launch`·`HandlePendingLaunch`·`ApplyAccumulatedForces`·`ClearAccumulatedForces`(`CMC:1229`·`6862`·`11899`), `GravityZ`(= 기반 × `gravityScale`), 중력 방향 `SetGravityDirection`과 변환 도우미 `ProjectToGravityFloor`·`GravitySpaceZ`·`SetGravitySpaceZ`·`GravitySpaceComponentZ`·`RotateGravityToWorld`·`RotateWorldToGravity`(`CMH:1728–1743`, `CMC:4859`).

`Core/Math`에 UE `FMath::FixedTurn`(`Core/Private/Math/UnrealMath.cpp` — 결과는 [0, 360)로 감는다)과 `FQuat::FindBetweenNormals`(같은 파일 `FindBetween_Helper` — 반대 방향이면 직교 축)를 더한다([Math 구현](../../Implementation/Math.ko.md)에 기록).

### 35.6 바닥

UE와 같다: `FindFloor`(`CMC` — 캐시 바닥은 `alwaysCheckFloor` 거짓일 때만, Rocks 기본 참), `ComputeFloorDist`(capsule sweep 두 번 + line trace, 0.9·0.1 축소, 음수 거리로 침투 탈출), `FloorSweepTest`(`useFlatBaseForFloorChecks`면 45° 돌린 상자와 바로 놓은 상자), `IsWalkable`(시작 겹침 아닌 막는 hit, 법선 Z ≥ `walkableFloorZ`, 맞은 Primitive의 `bodySettings.walkableSlope` 덮어쓰기 — UE `ModifyWalkableFloorZ`, `Unwalkable`은 2), `IsWithinEdgeTolerance`, perch(`ShouldComputePerchResult`·`ComputePerchResult`·`GetPerchRadiusThreshold`·`GetValidPerchRadius`), `AdjustFloorHeight`, `SetBaseFromFloor`(CM13a는 base handle 기록만). 질의 채널·응답은 갱신 대상의 것이고 소유 Actor를 무시한다(UE `InitCollisionParams`).

### 35.7 Walking·Falling·Flying

- Walking(UE `PhysWalking`·`MoveAlongFloor`·`ComputeGroundMovementDelta`·`MaintainHorizontalGroundVelocity`·`StepUp`·`CanStepUp`·`CheckFall`·`StartFalling`·`HandleWalkingOffLedge`·`GetLedgeMove`·`CheckLedgeDirection`·`CanWalkOffLedges`·`ShouldCatchAir`·`RevertMove`·`OnCharacterStuckInGeometry`): UE와 같다. CVar 기본(`bLedgeMovementDetectEdgeNormal`·`bLedgeMovementApplyDirectMove`·`bRestoreFloorWhenMissingBaseComponent` 참)의 동작만 들인다. `StepUp`의 되돌리기는 UE와 같은 `ScopedMovementUpdate::RevertMove`다(PhysicsModule 11.3.7절 — PH12b, 2026-12-15).
- Falling(UE `PhysFalling`·`GetFallingLateralAcceleration`·`GetAirControl`·`BoostAirControl`·`ShouldLimitAirControl`·`LimitAirControl`·`NewFallVelocity`·`IsValidLandingSpot`·`ShouldCheckForValidLandingSpot`·`ProcessLanded`·`SetPostLandedPhysics`·`HandleSlopeBoosting`): UE와 같다(CVar `ForceJumpPeakSubstep` 1). 종단 속도·유체 마찰은 지금 물리 볼륨 값이다(35.14절 — 볼륨 밖은 UE 기본 볼륨 값 4000 cm/s·0.3, UE `UPhysicsSettingsCore::DefaultTerminalVelocity`·`DefaultFluidFriction`). 끼인 자리 탈출의 무작위 속도(UE `RandomStream`)는 컴포넌트마다 고정 seed의 Core 난수다(결정성).
- Flying(UE `PhysFlying`), 점프(UE `DoJump`·`CanAttemptJump`·`NotifyJumpApex`), 충돌 응답 재정의(UE `SlideAlongSurface`·`ComputeSlideVector`·`TwoWallAdjust`·`ResolvePenetrationImpl`·`GetPenetrationAdjustment`)도 UE와 같다. `GetSimulationTimeStep`은 UE와 같다(최대 반복 경고 로그는 Debug).
- `HandleImpact`의 물리 밀기(`ApplyImpactPhysicsForces`)는 CM13b다. CM13a의 착지는 그 호출 없이 모드만 바꾼다.

### 35.8 결정

| ID | 항목 | 결정 | 근거 |
|---|---|---|---|
| ERD88 | 모듈 | `Character`·`CharacterMovementComponent`는 Gameplay | Pawn·Controller를 안다(ERD85) |
| ERD89 | 중력 방향 | 처음부터 UE 5.8 임의 중력 방향(`gravityDirection`)을 따른다 | 모든 Z 계산이 중력 공간을 거쳐 나중에 넣기 어렵다 |
| ERD90 | 실행 범위 | 권한 있는 단독 실행 경로(`ControlledCharacterMove` → `PerformMovement`)만. 저장 이동·서버 보정·시뮬레이션 프록시 smoothing은 CR28 | CD15 |
| ERD91 | 물리 볼륨 | 기본 볼륨은 Actor 없이 null handle + UE 기본 값(종단 4000, 유체 마찰 0.3, 물 아님 — 35.14절), 볼륨은 `PhysicsVolume` Actor | 기본 volume과 같은 동작, Actor 하나를 World마다 만들 이유가 없다 |
| ERD92 | 조종 회전 | Pawn `useControllerRotation*`·`FaceRotation`을 함께 들인다 | Character 기본(yaw 참)이 동작하려면 필요 |
| ERD93 | 조정 값 | UE 속성 이름·기본값 그대로 `CharacterMovementSettings` 구조체 하나에 묶고(`Settings`·`SetSettings` — 범위 검사), 자주 바꾸는 값만 단축 setter. `walkableFloorZ`가 기준이고 각도는 계산 값 | 속성 60여 개의 getter·setter 반복을 피하고 검사를 한곳에 둔다 |

### 35.9 들이지 않는 것

- root motion source(UE `FRootMotionSource` — 힘으로 만드는 이동, `RestorePreAdditiveRootMotionVelocity`). 애니메이션의 root motion은 35.16절에서 들였다(ACM7).
- 네트워크(`FSavedMove`·`ServerMove`·`ClientAdjustPosition`·smoothing·proxy capsule 축소·`Pack/UnpackNetworkMovementMode`) — CR28.
  - CR28에서 이동은 단독 실행까지 고정 스텝 한 경로로 옮긴다([44.8절](44-NetworkWorld.ko.md), NW12). 저장 이동과 `ServerMove` RPC 쌍은 들이지 않고 [게임 네트워킹](../GameNetworking/09-Prediction.ko.md) 9장의 입력 stream과 보정이 그 일을 한다.
- NavWalking(`PhysNavWalking`·navmesh 투영) — CR30. 회피(RVO) — CR31.
- 비동기 캐릭터 이동(CVar `AsyncCharacterMovement`), 지연 이동 갱신(`FScopedMovementUpdate`·`bEnableScopedMovementUpdates`).
- `HandleImpact`의 알림(`MoveBlockedBy`·`NotifyBumpedPawn`)과 물리 밀기는 CM13b, 경로 추종 알림(`OnMoveBlockedBy`·`OnLanded`·`OnStartedFalling`)은 CR30이다.
- `CanAttemptJump`의 `IsJumpAllowed`(내비 agent 이동 능력)는 CR30, `bWantsToCrouch`는 CM13b다.
- KillZ(`CheckStillInWorld`)는 34.10절 1과 같다.

### 35.10 UE와 다른 점

1. 모드 변경 이벤트·hook은 UE처럼 Character에서 내고(`movementModeChanged`), 착지·점프·꼭대기도 Character 이벤트 필드다(UE delegate).
2. `OnTeleported`(밖에서 옮긴 뒤 바닥 다시 찾기)는 SceneComponent teleport 통지가 생길 때 붙인다. 그 전까지는 다음 `PerformMovement`의 "밖에서 옮겨짐 → 바닥 검사 강제"가 같은 일을 한다.
3. (2026-12-15 닫음) `StepUp` 실패의 되돌리기는 UE와 같다 — `ScopedMovementUpdate::RevertMove`로 실패한 오르기의 중간 겹침·hit 통지가 나지 않고, `PerformMovement`는 `MaybeUpdateBasedMovement`부터 `OnMovementUpdated`까지 Deferred 범위다(UE `bEnableScopedMovementUpdates` — `CharacterMovementSettings::enableScopedMovementUpdates`, 기본 참, PhysicsModule 11.3절·11.3.7절).
4. Pawn이 아닌 바닥 판정(`CanStepUp`의 `HitObjectHandle` 없음 = "known good base")은 hit에 컴포넌트가 없을 때다(Rocks hit는 늘 컴포넌트를 가진다 — 같은 결과).

### 35.11 시험

`Gameplay/Tests/CharacterMovementTests.cpp`(`CharacterMovement_` 접두)는 물리 없는 World의 상태·수식 시험이다: 기본값·setter 범위, 모드 상태 머신(전이·hook·이벤트 순서·None 정리), 중력 방향 변환, `CalcVelocity`·제동(손계산 — 마찰·감속·substep·정지 문턱), 입력 제약·배율·아날로그, 회전(orient·controller·수직 유지·회전 속도), 힘·충격량·launch, 점프 상태 머신(`CanJump`·횟수·hold time·`ClearJumpInput`).

지연 갱신 범위(StepUp 되돌리기·Deferred 범위) 시험은 `Gameplay/Tests/CharacterMovementScopedTests.cpp`다(PH12b — 시험 고정 장치는 `CharacterMovementTestSupport.h`). base 따라가기의 base 무시 시험은 `Gameplay/Tests/CharacterMovementBaseTests.cpp`다(PH12c). 충돌 시험은 같은 파일에서 `GameInstanceConfig.worldSubsystems`에 `PhysicsWorldSubsystem`을 넣어 물리 장면이 있는 Game World를 만든다(시험 호스트 FoundationTests가 Gameplay·Physics를 함께 링크 — BuildTargets BD31). 시험 장면: 평지 걷기(가속·최대 속도·제동 정지), 경사(걷기 가능/불가 각도·`walkableSlope` 덮어쓰기), 계단 오르기(높이 45 이하/초과), 난간(걸어 내려감·`canWalkOffLedges` 거짓이면 멈춤·옆 걸음), 떨어짐(포물선 — 손계산·종단 속도), 점프(높이 = v²/2g, 꼭대기 이벤트·hold time·두 번 점프), 착지(경사·가장자리·perch), 벽 미끄러짐(falling 중 slope boosting 없음), 날기, 중력 방향 바꾸기(옆 중력으로 벽 위 걷기), 끼임 탈출, `positionCorrected`(34.11절에서 미룬 Floating 시험).

CM13a에 들어간 시험(2026-12-04): 설정·중력 방향·모드 상태 머신·입력 제약·날기·낙하 포물선·종단 속도·공중 조작·힘·launch·None 모드·회전·Controller 없는 이동·캐릭터 위 오르기 거부, 물리 World의 걷기·제동·계단 경계(44 오름·47 막힘)·난간(떨어짐·멈춤)·점프 높이·이벤트·두 번 점프·hold·옆 중력 착지. 아직 없는 것(CM13b에서 채운다): 경사(걷기 가능·불가 각도, `walkableSlope` 덮어쓰기), perch·가장자리 착지, 떨어지며 벽 미끄러짐과 slope boosting·도랑, 제동 substep 손계산, `useControllerDesiredRotation`·옆 중력 회전, `applyGravityWhileJumping` 거짓, 끼임 탈출, 저장된 중력 방향 로드, 이동 중 갱신 대상 교체, `positionCorrected`.

### 35.12 CM13b — 웅크림·움직이는 바닥·물리 상호작용

설계일 2026-12-04(CM13a 커밋 562c2c74b 뒤).

**이동 능력(UE `FMovementProperties` — `NavAgentProps`).** 설정에 `canCrouch`(거짓 — UE 기본, 켜야 웅크린다)·`canJump`·`canWalk`·`canSwim`(참 — UE CMC 생성자)·`canFly`(거짓)를 더한다. `CanEverCrouch`·`IsJumpAllowed`(UE `CanEverJump && MovementState.bCanJump` — 상태 사본은 CR30 전까지 같은 값)가 읽는다.

**웅크림(UE `Crouch`·`UnCrouch`·`CanCrouchInCurrentState` — CMC, `ACharacter::Crouch`·`UnCrouch`·`CanCrouch`·`OnStartCrouch`·`OnEndCrouch`).**
- Character: `Crouch()`(`CanCrouch`면 이동의 `wantsToCrouch` 참), `UnCrouch()`(거짓), `CanCrouch`(웅크리지 않음 + `canCrouch` + root가 시뮬레이션 아님). hook `OnStartCrouch(halfHeightAdjust, scaledHalfHeightAdjust)` → 이벤트 `crouchStarted`, `OnEndCrouch` → `crouchEnded`. 눈 높이(`BaseEyeHeight`·`CrouchedEyeHeight`)와 메시 상대 위치 보정은 카메라·메시(CM7) 때다.
- "기본 capsule 크기"(UE class default object)는 Character `OnAwake` 때(편집·저장 값이 들어온 뒤)의 capsule 반지름·반 높이(unscaled)를 기억한 값이다(Rocks에는 Actor 클래스 기본 객체가 없다).
- 이동: `PerformMovement`의 이동 전 상태 갱신이 `wantsToCrouch`·`CanCrouchInCurrentState`로 `Crouch`·`UnCrouch`, 이동 뒤 갱신이 더는 못 웅크리면 `UnCrouch`(UE `UpdateCharacterStateBefore/AfterMovement`). `Crouch`는 capsule 반 높이를 max(반지름, `crouchedHalfHeight`)로 줄이고(커지면 겹침 검사), 걷는 중(`crouchMaintainsBaseLocation`)이면 바닥 쪽으로 teleport 이동, `UnCrouch`는 서 있는 capsule이 들어갈 자리를 겹침 검사로 찾고(못 찾으면 그대로 웅크림) 크기를 되돌린다. 계산은 UE와 같다(`SweepInflation` 1e-3, 바닥 거리 보정).
- `CanAttemptJump`는 `IsJumpAllowed && !wantsToCrouch && (땅 || 공중)`, 웅크린 걷기 최대 속도·난간 규칙(`canWalkOffLedgesWhenCrouching`)은 CM13a에 있다.

**움직이는 바닥(UE `SetBase`·`MaybeUpdateBasedMovement`·`UpdateBasedMovement`·`SaveBaseLocation`·`UpdateBasedRotation`·`ApplyImpartedMovementBaseVelocity`·`GetImpartedMovementBaseVelocity`·`JumpOff`·`ACharacter::SetBase`·`BaseChange`, `MovementBaseUtility`).**
- `SetBase(component)`: 바뀌면(자기 자신·자기 위에 선 Pawn 고리는 거부) 옛 base 때 건 Tick 간선을 떼고 새 base가 Movable이면 base 컴포넌트·그 소유 Actor·소유 Actor의 Tick하는 컴포넌트 가운데 이 컴포넌트보다 늦지 않은 단계의 것을 이 컴포넌트 앞에 둔다(`TickEdgeSource::Framework` — UE `MovementBaseUtility::AddTickDependency`, 건 목록을 기억해 그대로 뗀다). 새 base가 있으면 `SaveBaseLocation`, 없으면 바닥을 비운다. 그다음 Character `OnBaseChanged`(UE `BaseChange`): base의 소유 Actor가 `CanBeBaseForCharacter`를 거부하면(다른 캐릭터의 머리 위) `JumpOff`(무작위 방향 × 최대 속도 0.85 + 위로 `jumpOffJumpZFactor × jumpZVelocity` — 방향 난수는 컴포넌트 고정 seed).
- `PerformMovement` 처음에 `MaybeUpdateBasedMovement`: base가 Movable(UE `UseRelativeLocation`)이면 `UpdateBasedMovement` — 지난 base 자세(`oldBaseLocation`·`oldBaseQuat`)와 지금 자세의 차로 캐릭터를 옮기고(capsule 바닥점 기준, 사용자 중력이면 회전 반경 식 — UE 그대로), base가 돌았으면 `ignoreBaseRotation`이 아닐 때 `FaceRotation`·회전 보정과 Controller control rotation 보정(`UpdateBasedRotation`). 이동은 sweep이고(base와 그 사슬·붙은 Actor와의 충돌은 무시 — `MoveOptions::ignoreBases`, UE `MOVECOMP_IgnoreBases`, 35.13절 5) 다 못 가면 hook `OnUnableToFollowBaseMove`. `stayBasedInAir`면 떨어지는 동안 base 아래 `stayBasedInAirHeight` 안에 그 base(attachment root가 같은 것)가 없을 때 속도를 물려받고 base를 푼다. 끝에 `SaveBaseLocation`.
- UE는 시뮬레이션하는 base를 물리 뒤 Tick(`PostPhysicsTickFunction`)에서 따라간다. Rocks는 PrePhysics에서 지난 물리 결과로 따라간다(35.13절 1).
- 떨어지기 시작하면(`OnMovementModeChanged` Falling, `stayBasedInAir` 아님) base 속도를 물려받는다: base가 Movable이면 컴포넌트 속도(없으면 소유 Actor root 속도, 그것도 0이면 body 속도) + `impartBaseAngularVelocity`면 body 각속도 × (발 위치 − base 위치), 축별 `impartBaseVelocityX/Y/Z`(UE `GetMovementBaseVelocity`·`GetMovementBaseTangentialVelocity`). 걷기 진입은 `crouchMaintainsBaseLocation` 참, 그 밖은 거짓.
- `PhysWalking`의 되돌리기(`RevertMove`)는 옛 base가 정적이거나 움직이지 않았으면(위치 같음) base·바닥을 되살리고 아니면 base를 푼다. "반드시 떨어짐" 판정은 옛 base가 없거나 질의 충돌이 꺼진 Movable base다(UE 그대로). 떨어지다 시뮬레이션하는 base에 부딪히면 접촉 속도 기준으로 속도를 고친다(UE CVar `UseTargetVelocityOnImpact` 1).
- `FindFloor`의 캐시 분기는 Movable base면 늘 다시 잰다(UE `IsDynamicBase`).

**물리 상호작용(UE `HandleImpact`·`ApplyImpactPhysicsForces`·`ApplyDownwardForce`·`ApplyRepulsionForce`·`CapsuleTouched`).** `enablePhysicsInteraction`일 때:
- `HandleImpact`: Character hook `OnMoveBlockedBy(hit)`(UE `AActor::MoveBlockedBy`) 뒤 `ApplyImpactPhysicsForces(hit, 가속(+떨어지면 중력), 속도)`. 시뮬레이션하는 body만 민다: 힘 = −impactNormal × 배율(`scalePushForceToVelocity`면 body 속도·가상 속도 내적이 (0, 1)일 때 곱, `pushForceScaledToMass`면 질량(≥1) 곱, `pushForceUsingZOffset`이면 작용점 높이를 body bounds 중심 + 반 높이 × `pushForcePointZOffsetFactor`). body가 멈춰 있으면(|v| ≤ 1) × `initialPushForceFactor` × 30을 힘으로(UE CVar `bApplyCharacterCollisionForceAsImpulse` 거짓), 움직이면 × `pushForceFactor`를 힘으로 `AddForceAtLocation`.
- 착지(`SetPostLandedPhysics`)도 착지 전 가속·속도로 `ApplyImpactPhysicsForces`.
- 매 Tick 이동 뒤 `ApplyDownwardForce`(시뮬레이션하는 바닥에 중력 × mass × `standingDownwardForceScale`을 바닥점에)와 `ApplyRepulsionForce`(겹친 시뮬레이션 body를 반지름 × 1.2 안에서 `repulsionForce × mass` 방사 힘으로 밀거나, 2.5 cm 안으로 다가오면 세운다). 겹친 body에서 캐릭터 축으로 긋는 line trace(UE `LineTraceComponent` — 자기 capsule 하나)는 Rocks에 컴포넌트 단위 trace가 없어 capsule 식으로 직접 푼다(같은 형상 — 35.13절 2).
- 갱신 대상의 `componentOverlapBegan`을 구독해 시뮬레이션하는 상대에 닿을 때 충격량을 준다(UE `CapsuleTouched` — 방향은 (상대 − 나, 위 0.25)와 수평 속도 방향의 평균, 세기 clamp(수평 속력 × `touchForceFactor`(× 질량), min·max)). 대상이 바뀌면 구독을 옮긴다.

**시험(CM13b, 2026-12-04).** `CharacterMovement_` 접두: 웅크림(`canCrouch` 기본 거짓이면 무시, 켜면 반 높이 40·중심 48 내려감·점프 불가·웅크린 최대 속도 300·이벤트 값, `UnCrouch` 복귀), 천장 아래 `UnCrouch` 거부, 공중 `UnCrouch`의 바닥 위 올림(짧은 구 sweep), 움직이는 바닥(옮긴 만큼 따라감·90도 돌면 위치와 yaw가 같이 돎), 바닥 속도 물려받기(점프), 밟기를 거절하는 base에서 `JumpOff`(속도 식 손계산), 시뮬레이션하는 상자 밀기(`enablePhysicsInteraction` 끈 대조군보다 더 밀림), 설정 기본값·`canJump` 거짓, 경사(30도 오름·걷기 각도 20도면 막힘). 35.11절의 나머지 빈틈(`walkableSlope` 덮어쓰기 — 공개 setter가 생길 때, perch·가장자리 착지, 떨어지며 벽 미끄러짐·slope boosting·도랑, 제동 substep 손계산, `useControllerDesiredRotation`·옆 중력 회전, `applyGravityWhileJumping` 거짓, 끼임 탈출, 저장된 중력 방향 로드, 이동 중 갱신 대상 교체, `positionCorrected`)과 `ApplyDownwardForce`·`ApplyRepulsionForce`·`CapsuleTouched`·`stayBasedInAir` 시험은 CM13c에서 채운다.

### 35.13 CM13b UE와 다른 점

1. 시뮬레이션하는 base는 PrePhysics에서 따라간다(UE는 물리 뒤 Tick). 그 base를 따라가는 위치는 한 스텝 늦을 수 있다.
2. (2026-12-15 닫음) `ApplyRepulsionForce`의 자기 capsule line trace는 UE처럼 `UpdatedComponent`의 `LineTraceComponent`다([물리 모듈](../PhysicsModule/11-CharacterMovementHooks.ko.md) 11.2.6절 PH12a — 물리 세션이 바꿈). 처음에는 컴포넌트 단위 trace가 없어 해석 계산이었다.
3. `bFastAttachedMove`·`bBasedMovementIgnorePhysicsBase`·`bBaseOnAttachmentRoot`·`FormerBaseVelocityDecayHalfLife`(기본 0 — 즉시)는 들이지 않는다.
4. `NotifyBumpedPawn`(회피 RVO)은 CR31이다.
5. (2026-12-15 닫음) base를 따라가는 이동의 base 무시는 UE처럼 `MoveOptions::ignoreBases`(UE `MOVECOMP_IgnoreBases`)다 — 이동 sweep이 Actor `IsBasedOnActor`(virtual — Pawn 재정의, `MovementBaseComponent()`로 Character는 CMC base)와 `IsAttachedTo`(Actor·SceneComponent)로 양방향을 거른다([물리 모듈](../PhysicsModule/11-CharacterMovementHooks.ko.md) 11.4.1절 PH12c — 물리 세션이 바꿈, 시험 `CharacterMovement_BaseFollowIgnoresAttachedActor`). 처음에는 직접 base Actor만 이동 무시 목록에 잠시 넣어 흉내 냈다: 캐릭터에 붙은 Actor·캐릭터를 base로 둔 Pawn을 거르지 못했고, base의 겹침까지 걸렀다.

### 35.14 CM13c — 물리 볼륨·헤엄

설계일 2026-12-07(CM13b 커밋 5e8043fde 뒤). CR27의 나머지인 물리 볼륨과 그 위의 헤엄이다. 추가 경로 약어: `PV` = `Engine/Source/Runtime/Engine/Private/PhysicsVolume.cpp`, `SC` = `…/Private/Components/SceneComponent.cpp`, `PC` = `…/Private/Components/PrimitiveComponent.cpp`, `MC` = `…/Private/Components/MovementComponent.cpp`.

**영역 형상 선분 진입(Core — 28.2절에 더한다).** `TrySegmentEntry(shape, start, end) → Result<VolumeSegmentEntry { bool hit; double time; }>`: 선분이 형상에 처음 닿는 비율 time ∈ [0, 1]이다. start가 안(경계 포함)이면 time 0이다(UE 볼록 brush의 `LineTraceComponent` — 안에서 시작하면 시작 hit). 상자는 회전을 푼 slab, 구는 이차식, 캡슐은 축 선분까지의 거리로 원기둥 옆면과 두 반구를 푼다. 비유한 값·잘못된 형상은 `InvalidArgument`다. 길이 0 선분은 start가 안이면 hit time 0, 아니면 hit 없음이다.

**`PhysicsVolume`(World — UE `APhysicsVolume`, `PV`).** 영역 형상 Actor다(`World/Physics/PhysicsVolume.h`). root는 선언 `BoxComponent`(반 크기 100 — UE 기본 brush `UCubeBuilder` 200, Shape 기본 profile `OverlapAllDynamic` — UE 생성자와 같다). UE brush 대신 Shape를 쓰는 것은 CD1이다.
- 영속 필드(UE 이름·기본값): `terminalVelocity` 4000(UE `UPhysicsSettingsCore::DefaultTerminalVelocity`), `priority` 0, `fluidFriction` 0.3(`DefaultFluidFriction`), `waterVolume` 거짓, `physicsOnContact` 거짓. 범주는 UE 그대로(`CharacterMovement`, `physicsOnContact`만 `Volume`).
- `IsOverlapInVolume(scene)`(UE `PV:107`): `physicsOnContact`면 참. 아니면 root가 Shape면 그 형상까지의 거리(`TryDistanceToShape(대상 WorldLocation)`)가 0일 때만 참(거리를 못 재면 거짓), root가 Shape가 아니면 참(UE "root primitive가 없으면 안").
- hook(virtual) `OnActorEnteredVolume(actor)`·`OnActorLeavingVolume(actor)`(UE `ActorEnteredVolume`·`ActorLeavingVolume` — 기본 빈 함수). `GravityZ()`는 World 중력(UE `GetGravityZ`).
- 등록: 프레임워크 PostAwake에서 World 목록에 넣고(UE `PostInitializeComponents` → `AddPhysicsVolume`), EndPlay에서 빼고, 파괴·Level 내림(`Destroyed`·`RemovedFromWorld` — UE `PV:57`, World 전환·종료는 아니다)이면 root와 겹친 컴포넌트 가운데 `shouldUpdatePhysicsVolume`인 것의 볼륨을 다시 고른다(UE `PV:63` — 그 동안 이 볼륨은 후보에서 빠진다. UE는 `generateOverlapEvents`를 잠시 끄고, Rocks는 "떠나는 중" 표지).
- 기본 볼륨: UE는 World마다 `ADefaultPhysicsVolume` Actor(priority −1000000)를 만든다. Rocks는 Actor를 만들지 않고 null handle을 기본 볼륨으로 읽는다. 값은 `PhysicsVolumeProperties DefaultPhysicsVolumeProperties()`(종단 4000·유체 마찰 0.3·물 아님·priority `DefaultPhysicsVolumePriority` −1000000)다. `ResolvePhysicsVolume(world, handle)`이 handle의 값(없거나 사라진 handle은 기본값)을 돌려준다.

**World 목록(UE `UWorld::AddPhysicsVolume`·`RemovePhysicsVolume`·`GetNonDefaultPhysicsVolumeCount`).** `World::AddPhysicsVolume(handle)`·`RemovePhysicsVolume(handle)`·`PhysicsVolumes()`(Span). `PhysicsVolume`만 부른다. 할당 실패면 Warning을 남기고 그 볼륨은 목록 밖이다(겹침 장부 선택은 목록과 무관하게 동작하고, 목록이 비어 보이면 기본 볼륨 지름길을 탄다 — 아래).

**컴포넌트의 볼륨(UE `USceneComponent::PhysicsVolume`·`UpdatePhysicsVolume`·`SetPhysicsVolume`·`PhysicsVolumeChangedDelegate`, `SC:3128–3262`, `PC:4783`).**
- `SceneComponent`: 영속 `shouldUpdatePhysicsVolume`(거짓, `Edit, Advanced, Category = "Physics"` — UE `EditAnywhere, AdvancedDisplay`), 상태 `physicsVolume`(handle, 영속하지 않음 — null은 기본 볼륨), 이벤트 `physicsVolumeChanged(WeakObjectRef<Actor> 새 볼륨)`(UE `PhysicsVolumeChangedDelegate` — 기본 볼륨이면 빈 참조). `PhysicsVolumeHandle()`·`ShouldUpdatePhysicsVolume()`·`SetShouldUpdatePhysicsVolume`·`SetPhysicsVolume(handle, notify)`·`virtual UpdatePhysicsVolume(notify)`.
- `SetPhysicsVolume`: notify이고 바뀌면 옛 볼륨 `OnActorLeavingVolume(owner)` → 이벤트 → 값 → 새 볼륨 `OnActorEnteredVolume(owner)`(UE 순서). notify가 아니면 값만.
- 갱신 조건: 컴포넌트가 World에 있고 소유 Actor가 Playing일 때만(Rocks overlap 규칙과 같다). `UpdateOverlaps` 끝에서는 `shouldUpdatePhysicsVolume`일 때만 부른다.
- `SceneComponent::UpdatePhysicsVolume`(Primitive가 아닌 컴포넌트): UE는 위치의 반지름 0 구로 overlap 질의(채널 `WorldDynamic` — UE `USceneComponent::GetCollisionObjectType`, 응답 기본 모두 Block, 자기 Actor 제외, 막음 무시)를 하고 겹친 볼륨을 모두 받는다(`SC:3142` — 구 질의라 `IsOverlapInVolume`을 보지 않는다). Rocks는 목록 볼륨마다 같은 판정(`PhysicsVolume::OverlapsPointQuery(point, channel)` — 떠나는 중이 아니고, 자기 Actor가 아니고, root Shape의 질의 충돌이 켜져 있고 channel 응답이 Overlap이며 점이 형상 안)을 해 priority 최대를 고른다. 없으면 기본.
- `PrimitiveComponent::UpdatePhysicsVolume`(UE `PC:4783`): 목록이 비면 기본. `generateOverlapEvents`·질의 충돌이 켜져 있으면 겹침 장부의 상대 가운데 `generateOverlapEvents`인 것의 소유 Actor가 `PhysicsVolume`이면 priority 최대 + `IsOverlapInVolume`. 아니면 UE `Super::UpdatePhysicsVolume`의 Primitive 분기: 목록 볼륨 root bounds와 자기 `Bounds()`가 구·상자 모두 겹치는 것이 있을 때만(UE는 볼륨 20개 이하일 때만 미리 거른다 — Rocks는 개수와 상관없이) 자기 형상으로 `ComponentOverlapAllByChannel`(채널 = 자기 object type, 응답 = 자기 응답 묶음 — UE 5.8 `ComponentOverlapMultiByChannel`의 `BodyInstance->GetResponseToChannels()`, 2026-12-11 정정 — 물리 모듈 개정 76. 자기 Actor 제외, 막음 무시. 질의가 할당 실패면 Warning 뒤 지금 볼륨을 둔다) — 결과 Actor가 `PhysicsVolume`이고 priority 최대 + `IsOverlapInVolume`이면 고른다.
- 부르는 곳: `UpdateOverlaps` 끝(UE `UpdateOverlapsImpl` 끝 — 자식 갱신 뒤)이다. transform setter·`MoveComponent`·Actor 시작이 모두 `UpdateOverlaps`를 부르므로 UE `OnUpdateTransform`(`SC:3732`)의 호출도 여기서 덮는다. 볼륨이 움직여 겹침이 바뀌어도 상대의 볼륨은 상대가 움직일 때 고른다(UE와 같다).

**이동 컴포넌트(UE `UMovementComponent` — `MC:52–90`·`285–305`).** 영속 `autoRegisterPhysicsVolumeUpdates`(참)·`componentShouldUpdatePhysicsVolume`(거짓, `NavMovementComponent` 참, `SpectatorPawnMovement` 거짓 — UE 생성자들. `RotatingMovementComponent`·`PathMoverComponent`는 `autoRegisterPhysicsVolumeUpdates` 거짓 — UE `RotatingMovementComponent.cpp:12`·`InterpToMovementComponent.cpp:21`), `Edit, Category = "Movement Component"`(뒤는 `EnableIf = "autoRegisterPhysicsVolumeUpdates"`). `SetUpdatedComponent`: 옛 대상은 (자동이면) `shouldUpdatePhysicsVolume` 거짓 + `SetPhysicsVolume(null, notify)`, 이벤트 구독 해제. 새 대상은 구독(UE `AddUniqueDynamic` — 자동 여부와 무관), 자동이면 `SetShouldUpdatePhysicsVolume(componentShould…)`, 참이면 `UpdatePhysicsVolume(notify)`, 거짓이면 `SetPhysicsVolume(null, notify)`(UE `MC:84–91`. 시작 전이면 Actor 시작의 overlap 갱신이 대신한다). hook `virtual OnPhysicsVolumeChanged(newVolume)`(UE `PhysicsVolumeChanged` — 기본 빈 함수). `PhysicsVolumeHandle()`(대상 것, 대상 없으면 기본)·`PhysicsVolumeValues()`(`ResolvePhysicsVolume`)·`IsInWater()`. `OnUnregister`에서 구독을 푼다. 구독 실패(할당)는 Warning이다. Character capsule도 `shouldUpdatePhysicsVolume` 참이다(UE `Character.cpp:82`).

**캐릭터 이동(UE `CMC:3780–3860`·`4430–4870`·`6764–6880`).** 상수(UE 그대로, 이름 있는 상수): `SwimBobSpeed` −80, 헤엄 위 속도 감쇠 비율 0.33, 위 가속 제한 깊이 0.65·제한 값 0.1, 헤엄 계단 법선 |Z| < 0.2·위아래 (−0.2, 0.5), 수면 조정 0.1 cm, `CheckWaterJump` 벽 거리 1.2 × 반지름·위 검사 3.2 × 반지름.
- 볼륨 값 쓰기: `NewFallVelocity` 종단 속도, `PhysFlying` 유체 마찰(0.5 × `fluidFriction`), `PhysSwimming`이 지금 볼륨 값을 쓴다(ERD91·`DefaultTerminalVelocity`·`DefaultFluidFriction` 상수는 기본 볼륨 값으로 옮긴다).
- `ImmersionDepth`(UE `CMC:3807`): 물 볼륨이 아니면 0. capsule 반 높이 또는 `buoyancy`가 0이면 1. 아니면 capsule 위(중력 반대 쪽 반 높이)에서 아래로 볼륨 root 형상에 `TrySegmentEntry` — 없으면 1, 있으면 1 − time. root가 Shape가 아니면 1(UE brush 없음 = hit 없음).
- `PhysSwimming`·`StartSwimming`·`Swim`·`FindWaterLine`(UE 그대로 — root motion 분기 제외). `FindWaterLine`은 `LineTraceAll`(물 밖 → 물 안, 대상 object type 채널, 소유 Actor 제외)에서 첫 "물 `PhysicsVolume`의 컴포넌트, world geometry 아님(Movable이거나 object type이 `WorldStatic`이 아님 — UE `IsWorldGeometry`)" hit를 찾아 지금 볼륨이면 안쪽으로, 아니면 바깥쪽으로 0.1 cm 민다.
- 진입: `StartNewPhysics`의 Swimming → `PhysSwimming`. `PhysFalling`(이동 hit 뒤)·`PhysWalking`(바닥 이동 뒤, 침투 해소 뒤) "막 물에 들어감" → `StartSwimming`(UE `CMC:5042`·`5746`·`5846`). `SetDefaultMovementMode`·`SetPostLandedPhysics`는 `canSwim && IsInWater`면 헤엄 모드다.
- `OnPhysicsVolumeChanged`(UE `CMC:6764`): 물이고 못 헤엄치면 아무것도(경로 추종 중단은 CR30), 헤엄 중이 아니면 Swimming. 물이 아니고 헤엄 중이면 Falling, 위로 가속 중 + `ShouldJumpOutOfWater`(Controller control rotation pitch > `jumpOutOfWaterPitch`이고 위로 움직임, 방향 = control rotation 방향) + 방향·가속 내적 > 0 + `CheckWaterJump`(capsule을 앞으로 1.2 × 반지름 sweep해 Pawn 아닌 벽을 맞으면 `maxOutOfWaterStepHeight` 위에서 벽 쪽으로 3.2 × 반지름 line trace — 막히지 않거나 걸을 수 있는 면이면 참)이면 `JumpOutOfWater(wallNormal)`(virtual 빈 함수) 뒤 중력 공간 Z 속도 = `outOfWaterZ`.
- `HandleSwimmingWallHit`(virtual 빈 함수)도 UE와 같다.

**시험(CM13c).** `CharacterMovement_` 접두(물리 있는 Game World): 볼륨 고르기(겹치는 두 볼륨의 priority, `physicsOnContact` 거짓이면 원점이 안이어야, 켜면 닿기만 해도, 볼륨 없으면 기본 값), 진입·이탈 hook·이벤트 순서와 대상, 볼륨 파괴 뒤 기본 볼륨으로 돌아감, 비물 볼륨의 종단 속도(1000에서 멈춤)·유체 마찰(날기 감속), 걸어 물에 들어가면 Swimming·떨어져 들어가면 Swimming, 깊은 물에서 `buoyancy` 1이면 뜬 채, 0이면 가라앉음, 수면에서 위로 헤엄치면 물 밖에서 Falling, `ImmersionDepth`(반쯤 잠김 손계산), `canSwim` 거짓이면 물에서도 헤엄 모드가 아님, 볼륨 옮김의 순서(이탈 hook → 이벤트(값은 옛 볼륨) → 진입 hook), 갱신 대상 떼기·다시 걸기·`componentShouldUpdatePhysicsVolume` 거짓의 기본 볼륨과 이동 컴포넌트 종류별 기본값, 고르기 경로 셋(Primitive 아닌 컴포넌트의 WorldDynamic 응답 판정, 겹침 장부, 이벤트 꺼진 capsule의 자기 object type 채널 질의 — 자기 응답 무시), 오류(비유한 setter, 볼륨 아닌 handle). Core 시험(`VolumeShapeTests`)에 `TrySegmentEntry`(세 형상의 밖·안 시작, 빗나감, 길이 0, 회전 상자, 캡슐 옆면·위아래 반구, 접선, 끝이 경계(time 1), 상자 모서리, 비유한).

CM13c 둘째 묶음(같은 장 — 35.12절에서 넘어온 시험 빈틈, `CharacterMovement_` 접두): perch(가장자리 밖 20 cm — 문턱 0이면 걸친 반구로 서고 문턱 20이면 떨어짐, 선 채·떨어져 닿음 둘 다. 30 cm 아래 낮은 바닥이 있으면 문턱 20이어도 perch 질의가 찾아 걸친 채 섬 — 중심이 r − √(r² − d²) 낮음), 떨어지며 벽 미끄러짐(벽 앞 접촉 1 cm 안, 벽 쪽 속도 거의 0, y 속도 그대로, 낙하 ½gt² — sweep 되물림 0.1 cm 안), slope boosting(60° 경사에 닿아 +x 속도가 줄고 높이는 오르지 않음)·도랑(두 경사 사이 손계산 높이 z ≈ −24.4에 끼어 멈추고 착지 이벤트), 제동 substep 손계산(설정 최솟값 0.0166 — 한 프레임 두 substep), `useControllerDesiredRotation`(rotationRate yaw), 옆 중력 회전(위 −X 유지·앞 +Y), `applyGravityWhileJumping` 거짓(hold 동안 위 속도 = jumpZVelocity, hold 뒤 남은 시간만큼 중력), 끼임 탈출(벽에 박혀 생겨도 첫 프레임에 벽 면에 붙어 섬 — 벽과 나란히 미는 입력), 이동 중 갱신 대상 교체(착지 이벤트 안 — 이동 뒤 적용, capsule만), `ApplyDownwardForce`(중력 꺼진 시뮬레이션 바닥이 가라앉음, 배율 0이면 그대로, 배율 2면 1의 두 배), `CapsuleTouched`(걸어 들어가 겹친 body를 밈 — 밀어내기 0)·`ApplyRepulsionForce`(capsule 안쪽에 겹친 body를 서 있는 채 바깥으로 밈 — 닿음 0), `enablePhysicsInteraction` 거짓이면 그대로, `stayBasedInAir`(뛰어도 base 유지, `stayBasedInAirHeight`를 넘으면 풂). 헤엄 쪽: 물 밖으로 뛰기(벽 앞 위로 헤엄 — Controller pitch가 `jumpOutOfWaterPitch` + 1이면 `CheckWaterJump`·`outOfWaterZ`로 수면 위 30 cm 턱에 올라서고, 같으면 못 올라감 — UE 엄격한 >), 옆 중력 `ImmersionDepth` 손계산. 남은 것: `positionCorrected`(Floating 이동 — 물리 있는 Pawn 시험 바탕이 생길 때), 저장된 중력 방향 로드·볼륨 저장 값이 비유한일 때의 PostAwake 보정(저장 왕복 시험 바탕 — JSON5 2단계 뒤), `walkableSlope` 덮어쓰기(`BodySettings` 공개 setter가 생길 때).

### 35.15 CM13c UE와 다른 점

1. 기본 물리 볼륨은 Actor가 아니라 null handle과 고정 값이다(UE `ADefaultPhysicsVolume` — 프로젝트 물리 설정 값). Rocks 물리 설정에 종단 속도·유체 마찰 항목이 생기면 그 값을 읽는다.
2. 볼륨 형상은 brush 대신 `BoxComponent` root다(CD1). 구·캡슐 볼륨은 필요할 때 같은 기반으로 더한다.
3. `ImmersionDepth`의 볼륨 line trace(UE `LineTraceComponent`)는 영역 형상 선분 진입 해석 계산이다(35.13절 2와 같은 이유 — 컴포넌트 단위 trace가 없다). 같은 형상이라 값이 같다.
4. Primitive의 질의 경로에서 bounds 미리 거르기는 볼륨 수와 상관없이 한다(UE는 20개 이하일 때만). 결과는 같고 질의만 줄어든다. Primitive가 아닌 컴포넌트는 반지름 0 구 질의 대신 목록 볼륨마다 충돌 응답·점 포함 판정이다(같은 결과).

### 35.16 애니메이션 root motion(ACM7)

설계일 2026-12-24. 애니메이션이 캐릭터를 움직이는 동안의 이동이다. 움직임을 뽑고 컴포넌트를 고르는 규칙은 [애니메이션 컴포지션](../AnimationComposition/08-EventsRootMotion.ko.md) 8.3절에 있다.

**순서.** `PerformMovement`에서 launch와 힘을 처리한 뒤, `ClearJumpInput` 앞에서 한다(UE `CMC:2917–2990`).

1. `FindRootMotionProvider`로 찾은 컴포넌트에 `AdvanceRootMotion(dt)`를 부른다. dt가 `MinTickTime`보다 작으면 부르지 않는다. 안에서 즉시 이벤트의 처리기가 불리므로, 끝나면 이동 대상과 Character가 남아 있는지 다시 본다.
2. 결과가 있으면 `ModifyRootMotion`으로 고치고 World 공간으로 바꾼다. Actor에 `IRootMotionModifier`가 있으면 그것이 움직임을 정하고([Motion Warping](../MotionWarping/04-Integration.ko.md) 4.1절), 없으면 이동에 `Character::RootMotionTranslationScale()`(기본 1)만 곱한다. 수정자도 게임의 처리기를 부르므로 이동 대상과 Character가 남아 있는지 한 번 더 본다. 처리기가 이동을 멈추게 했으면(모드가 `None`이 되거나 물리가 이동 대상을 움직이게 되면) 이번 움직임을 버린다. 배율은 부르기 전에 읽는다. 처리기가 재생이 끝날 때 배율을 되돌려도 이번 이동에는 앞의 값을 쓴다.
3. 속도를 `이동 / dt`로 바꾼다. 떨어지는 중이면 중력 방향의 속도는 지금 값을 유지한다.
4. `StartNewPhysics`를 거친 뒤 회전을 적용한다. 돌리는 동안 sweep한다.

이동할 수 없으면(모드 `None`, 물리 시뮬레이션 중) 1번만 하고 움직임을 버린다.

**root motion으로 움직이는 동안**(이번 이동에 받은 움직임이 있는 동안)

- `CalcVelocity`와 `ApplyVelocityBraking`은 아무것도 하지 않는다. 가속, 마찰, 최대 속도, 회피가 적용되지 않는다.
- 걷기·떨어짐·날기·헤엄은 나눈 단계마다 속도를 root motion의 속도로 다시 맞춘다(UE `ApplyRootMotionToVelocity`). 벽에 막힌 단계 다음에도 원래 속도로 간다.
- 움직인 거리로 속도를 다시 구하지 않는다. 떨어지다 부딪히면 중력 방향의 속도만 바꾼다. 물에서 위로 튀는 속도를 줄이지 않는다.
- 공중 조작이 없다. 떨어지는 중의 가속은 그대로 두고 배율과 한도만 적용하지 않는다. `CalcVelocity`가 가속을 읽지 않으므로 움직임에는 영향이 없다.
- `PhysicsRotation`을 하지 않는다. `CharacterMovementSettings::allowPhysicsRotationDuringRootMotion`(기본 거짓)을 켜면 한다.
- Controller가 없어도 걷는다.

**Controller가 없는 캐릭터**도 root motion을 재생 중이면 이동을 실행한다(UE `CMC:1753`). 이동 모드는 정해져 있어야 한다. 시작할 때 `runPhysicsWithNoController`가 꺼져 있고 조종된 적도 없으면 모드가 `None`이라 움직이지 않는다. UE와 같다.

**API.** `Character::IsPlayingRootMotion()`, `RootMotionTranslationScale()`, `SetRootMotionTranslationScale(scale)`(유한한 값만), `CharacterMovementComponent::HasRootMotion()`(이동하는 동안만 참). 배율은 저장하지 않는다. `Character::ConsumesRootMotion()`은 이동 컴포넌트가 있으면 참이다.

**Tick 순서.** 움직임을 가져온 컴포넌트가 바뀌면 그 컴포넌트가 이 이동 뒤에 Tick하도록 간선을 건다. 앞 컴포넌트의 간선은 뗀다. 간선이 걸리기 전 프레임에 컴포넌트가 먼저 Tick했으면 컴포넌트가 시간을 다시 진행하지 않는다(애니메이션 컴포지션 8.3.2절).

**들이지 않은 것.** `CanStartPathFollowing`(경로 추종이 root motion 중에 시작하지 않게 하는 것)은 그 함수가 아직 없어 경로 추종 쪽 작업으로 남긴다. 이전 base의 속도를 줄여 가며 더하는 `DecayingFormerBaseVelocity`도 없다.

**시험**(`Gameplay/Tests/CharacterMovementRootMotionTests.cpp`, 메시까지 잇는 것은 `WorldIntegration/Tests`): 걷기의 거리와 속도, 입력을 준 채 재생하기, 배율, 떨어지는 중의 중력, 떨어지며 벽에 부딪힘, 착지, component의 scale, 날기, 벽에 막힘, 여러 단계로 나뉜 긴 프레임, 회전과 `orientRotationToMovement`, Controller가 없을 때, 모드 `None`, 처리기가 Character를 파괴할 때, dt가 0에 가까울 때, 움직임이 없는 프레임의 입력 이동, 컴포넌트가 바뀔 때의 Tick 간선.

### 35.17 게임플레이 컴포넌트 필드 편집(CR8)

[27.9절](27-EnvironmentComponents.ko.md)과 같은 길을 Gameplay의 컴포넌트와 UiWorld의 `WorldWidgetComponent`에 연다. 이동 기반 컴포넌트의 필드는 [26.9절](26-MovementComponents.ko.md)에 있다.

| 컴포넌트 | `Apply`가 있는 필드 | 하는 일 |
|---|---|---|
| `CharacterMovementComponent` | `settings` | `useRvoAvoidance`가 등록과 다르면 회피 등록을 `Rebuild` 효과에서 맞춘다 |
| `PathFollowingComponent` | 막힘 감지의 네 필드 | 모은 막힘 표본을 버린다 |
| `CrowdFollowingComponent` | `simulationState`와 crowd가 읽는 설정 | crowd 등록과 매개변수를 `Rebuild` 효과에서 맞춘다 |
| `WorldWidgetComponent` | `space`, `playerId` | 화면 층에서 떼고 창 root를 다시 정하는 일을 `Rebuild` 효과로 미룬다 |

나머지 필드(`FloatingPawnMovement`와 `CameraShakeSourceComponent` 전부 포함)는 쓸 때 읽으므로 `Apply`가 없다. `CameraShakeSourceComponent`의 흔들림은 다음 시작부터 새 값을 쓴다.

- `CharacterMovementSettings`는 필드 하나로 두고 편집 뒤 전체를 범위에 맞춘다(ERD185와 같다).
- 움직이는 동안 `simulationState`는 편집할 수 없다. 실행 중 API가 `Busy`를 돌려주는 조건과 같다. undo는 막을 수 없다. 움직이는 중이면 crowd에 넣은 상태(`EffectiveSimulationState`)를 그대로 두고, 이동이 끝나거나 멈출 때 되돌린 값을 넣는다.
- `CharacterMovementComponent`의 단축 setter(`SetMaxWalkSpeed`, `SetAvoidanceEnabled` 등)도 `settings`의 변경으로 알린다. 이동 계산이 스스로 바꾸는 `useFlatBaseForFloorChecks`는 알리지 않는다.
- `CameraShakeSourceComponent`의 흔들림 정의는 `SetCameraShake`로 바꾼다. 고칠 수 있는 참조는 주지 않는다. 그 참조로 고치면 변경을 알리지 못한다.
- `WorldWidgetComponent`의 `widget`은 편집할 수 없는 채로 둔다. 객체 참조 필드는 setter를 가질 수 없다(RMC2903). 게임은 `SetWidget`을 쓴다.

**범위.** 실행 중 API가 거부하는 유한한 값은 가까운 끝으로 옮긴다.

| 필드 | 범위 |
|---|---|
| `maxSpeed`, `turningBoost` | 0 이상 |
| `CharacterMovementSettings`의 속도·감속·마찰·거리 | 0 이상 |
| `walkableFloorZ`, 하위 단계 시간, 반복 횟수 | `SetSettings`가 받는 범위 |
| 경로 따라가기의 비율·거리·간격 | 0 이상 |
| crowd의 `separationWeight`, 두 범위, `avoidanceRangeMultiplier` | 0 이상 |
| `drawSize`, `pivot` | 1–16384의 정수, 0–1 |

시험:

| 시험 | 보는 것 |
|---|---|
| `GameplayFieldEdit_EveryEditFieldHasASetter` | 다섯 컴포넌트의 `Edit` 필드가 모두 setter와 통지를 갖는다. 쓸 때 읽는 필드를 빼면 `Apply`도 갖는다 |
| `GameplayFieldEdit_MovementClamps` | 범위 밖 값, 맞춘 설정을 `SetSettings`가 받는지 |
| `CharacterMovement_EditedAvoidanceMovesTheRegistration` | 편집과 undo의 회피 등록이 다음 편집 효과에서 바뀐다 |
| `GameplayFieldEdit_MovementShortcutsNotify` | 단축 setter마다 통지 하나, 같은 값이면 없음 |
| `CrowdFollowing_EditedStateMovesTheRegistration` | 편집과 undo의 crowd 등록, 움직이는 동안 막히는 필드, 움직이는 동안의 undo |
| `UiWorld_WidgetFieldsAcceptEdits` | 창 크기와 pivot의 범위, 화면 공간 편집과 undo에 따라 창과 화면 층을 오가는 것 |

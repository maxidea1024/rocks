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

- Walking(UE `PhysWalking`·`MoveAlongFloor`·`ComputeGroundMovementDelta`·`MaintainHorizontalGroundVelocity`·`StepUp`·`CanStepUp`·`CheckFall`·`StartFalling`·`HandleWalkingOffLedge`·`GetLedgeMove`·`CheckLedgeDirection`·`CanWalkOffLedges`·`ShouldCatchAir`·`RevertMove`·`OnCharacterStuckInGeometry`): UE와 같다. CVar 기본(`bLedgeMovementDetectEdgeNormal`·`bLedgeMovementApplyDirectMove`·`bRestoreFloorWhenMissingBaseComponent` 참)의 동작만 들인다. `StepUp`의 되돌리기는 UE `FScopedCapsuleMovementUpdate::RevertMove` 대신 시작 위치·회전으로 sweep 없는 teleport다(35.10절 3).
- Falling(UE `PhysFalling`·`GetFallingLateralAcceleration`·`GetAirControl`·`BoostAirControl`·`ShouldLimitAirControl`·`LimitAirControl`·`NewFallVelocity`·`IsValidLandingSpot`·`ShouldCheckForValidLandingSpot`·`ProcessLanded`·`SetPostLandedPhysics`·`HandleSlopeBoosting`): UE와 같다(CVar `ForceJumpPeakSubstep` 1). 종단 속도는 물리 볼륨이 생기기 전까지 UE 기본 볼륨 값 4000 cm/s, 유체 마찰 0.3이다(UE `UPhysicsSettingsCore::DefaultTerminalVelocity`·`DefaultFluidFriction`). 끼인 자리 탈출의 무작위 속도(UE `RandomStream`)는 컴포넌트마다 고정 seed의 Core 난수다(결정성).
- Flying(UE `PhysFlying`), 점프(UE `DoJump`·`CanAttemptJump`·`NotifyJumpApex`), 충돌 응답 재정의(UE `SlideAlongSurface`·`ComputeSlideVector`·`TwoWallAdjust`·`ResolvePenetrationImpl`·`GetPenetrationAdjustment`)도 UE와 같다. `GetSimulationTimeStep`은 UE와 같다(최대 반복 경고 로그는 Debug).
- `HandleImpact`의 물리 밀기(`ApplyImpactPhysicsForces`)는 CM13b다. CM13a의 착지는 그 호출 없이 모드만 바꾼다.

### 35.8 결정

| ID | 항목 | 결정 | 근거 |
|---|---|---|---|
| ERD88 | 모듈 | `Character`·`CharacterMovementComponent`는 Gameplay | Pawn·Controller를 안다(ERD85) |
| ERD89 | 중력 방향 | 처음부터 UE 5.8 임의 중력 방향(`gravityDirection`)을 따른다 | 모든 Z 계산이 중력 공간을 거쳐 나중에 넣기 어렵다 |
| ERD90 | 실행 범위 | 권한 있는 단독 실행 경로(`ControlledCharacterMove` → `PerformMovement`)만. 저장 이동·서버 보정·시뮬레이션 프록시 smoothing은 CR28 | CD15 |
| ERD91 | 물리 볼륨 | CM13c 전에는 UE 기본 볼륨 값(종단 4000, 유체 마찰 0.3, 물 아님) | 기본 volume과 같은 동작 |
| ERD92 | 조종 회전 | Pawn `useControllerRotation*`·`FaceRotation`을 함께 들인다 | Character 기본(yaw 참)이 동작하려면 필요 |
| ERD93 | 조정 값 | UE 속성 이름·기본값 그대로 `CharacterMovementSettings` 구조체 하나에 묶고(`Settings`·`SetSettings` — 범위 검사), 자주 바꾸는 값만 단축 setter. `walkableFloorZ`가 기준이고 각도는 계산 값 | 속성 60여 개의 getter·setter 반복을 피하고 검사를 한곳에 둔다 |

### 35.9 들이지 않는 것

- root motion(애니메이션·root motion source, `RestorePreAdditiveRootMotionVelocity`·`ApplyRootMotionToVelocity`) — CR19. 관련 분기는 "root motion 없음"으로 읽는다.
- 네트워크(`FSavedMove`·`ServerMove`·`ClientAdjustPosition`·smoothing·proxy capsule 축소·`Pack/UnpackNetworkMovementMode`) — CR28.
- NavWalking(`PhysNavWalking`·navmesh 투영) — CR30. 회피(RVO) — CR31.
- 비동기 캐릭터 이동(CVar `AsyncCharacterMovement`), 지연 이동 갱신(`FScopedMovementUpdate`·`bEnableScopedMovementUpdates`).
- `HandleImpact`의 알림(`MoveBlockedBy`·`NotifyBumpedPawn`)과 물리 밀기는 CM13b, 경로 추종 알림(`OnMoveBlockedBy`·`OnLanded`·`OnStartedFalling`)은 CR30이다.
- `CanAttemptJump`의 `IsJumpAllowed`(내비 agent 이동 능력)는 CR30, `bWantsToCrouch`는 CM13b다.
- KillZ(`CheckStillInWorld`)는 34.10절 1과 같다.

### 35.10 UE와 다른 점

1. 모드 변경 이벤트·hook은 UE처럼 Character에서 내고(`movementModeChanged`), 착지·점프·꼭대기도 Character 이벤트 필드다(UE delegate).
2. `OnTeleported`(밖에서 옮긴 뒤 바닥 다시 찾기)는 SceneComponent teleport 통지가 생길 때 붙인다. 그 전까지는 다음 `PerformMovement`의 "밖에서 옮겨짐 → 바닥 검사 강제"가 같은 일을 한다.
3. `StepUp` 실패의 되돌리기는 시작 위치·회전으로 sweep 없는 teleport다. UE는 지연 갱신을 버려 중간 겹침 통지가 나지 않지만, Rocks는 지연 갱신이 없어 중간 위치의 겹침이 통지될 수 있다.
4. Pawn이 아닌 바닥 판정(`CanStepUp`의 `HitObjectHandle` 없음 = "known good base")은 hit에 컴포넌트가 없을 때다(Rocks hit는 늘 컴포넌트를 가진다 — 같은 결과).

### 35.11 시험

`Gameplay/Tests/CharacterMovementTests.cpp`(`CharacterMovement_` 접두)는 물리 없는 World의 상태·수식 시험이다: 기본값·setter 범위, 모드 상태 머신(전이·hook·이벤트 순서·None 정리), 중력 방향 변환, `CalcVelocity`·제동(손계산 — 마찰·감속·substep·정지 문턱), 입력 제약·배율·아날로그, 회전(orient·controller·수직 유지·회전 속도), 힘·충격량·launch, 점프 상태 머신(`CanJump`·횟수·hold time·`ClearJumpInput`).

충돌 시험은 같은 파일에서 `GameInstanceConfig.worldSubsystems`에 `PhysicsWorldSubsystem`을 넣어 물리 장면이 있는 Game World를 만든다(시험 호스트 FoundationTests가 Gameplay·Physics를 함께 링크 — BuildTargets BD31). 시험 장면: 평지 걷기(가속·최대 속도·제동 정지), 경사(걷기 가능/불가 각도·`walkableSlope` 덮어쓰기), 계단 오르기(높이 45 이하/초과), 난간(걸어 내려감·`canWalkOffLedges` 거짓이면 멈춤·옆 걸음), 떨어짐(포물선 — 손계산·종단 속도), 점프(높이 = v²/2g, 꼭대기 이벤트·hold time·두 번 점프), 착지(경사·가장자리·perch), 벽 미끄러짐(falling 중 slope boosting 없음), 날기, 중력 방향 바꾸기(옆 중력으로 벽 위 걷기), 끼임 탈출, `positionCorrected`(34.11절에서 미룬 Floating 시험).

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
- `PerformMovement` 처음에 `MaybeUpdateBasedMovement`: base가 Movable(UE `UseRelativeLocation`)이면 `UpdateBasedMovement` — 지난 base 자세(`oldBaseLocation`·`oldBaseQuat`)와 지금 자세의 차로 캐릭터를 옮기고(capsule 바닥점 기준, 사용자 중력이면 회전 반경 식 — UE 그대로), base가 돌았으면 `ignoreBaseRotation`이 아닐 때 `FaceRotation`·회전 보정과 Controller control rotation 보정(`UpdateBasedRotation`). 이동은 sweep이고(base Actor와의 충돌은 무시 — UE `MOVECOMP_IgnoreBases`) 다 못 가면 hook `OnUnableToFollowBaseMove`. `stayBasedInAir`면 떨어지는 동안 base 아래 `stayBasedInAirHeight` 안에 그 base(attachment root가 같은 것)가 없을 때 속도를 물려받고 base를 푼다. 끝에 `SaveBaseLocation`.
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
2. `ApplyRepulsionForce`의 자기 capsule line trace는 해석 계산이다(Rocks에 컴포넌트 단위 trace가 없다). 침투 깊이는 시작 겹침일 때만 있다.
3. `bFastAttachedMove`·`bBasedMovementIgnorePhysicsBase`·`bBaseOnAttachmentRoot`·`FormerBaseVelocityDecayHalfLife`(기본 0 — 즉시)는 들이지 않는다.
4. `NotifyBumpedPawn`(회피 RVO)은 CR31이다.
5. base를 따라가는 이동의 base 무시(UE `MOVECOMP_IgnoreBases` — `IsBasedOnActor` 양방향)는 직접 base Actor만 이동 무시 목록에 잠시 넣어 흉내 낸다. base의 base 사슬과 캐릭터 위에 선 Actor는 보지 않는다.

#pragma once

#include <Base/Compiler.h>
#include <Collision/CollisionShape.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>
#include <Gameplay/Components/MovementMode.h>
#include <Gameplay/Components/PawnMovementComponent.h>
#include <Gameplay/GameplayTypes.h>
#include <Meta/Annotations.h>
#include <Core/Delegate.h>
#include <Object/Event.h>
#include <World/Navigation/IRvoAvoidance.h>
#include <World/Navigation/NavAvoidanceMask.h>
#include <World/Physics/HitResult.h>

namespace rocks {

class AvoidanceManager;
class Character;

// 바닥 찾기 결과다(UE FFindFloorResult — Docs/Design/EngineRuntime 35.3절).
struct FindFloorResult {
    // 막는 hit가 있었는지다(걸을 수 없는 면 포함).
    bool blockingHit = false;
    // 걸을 수 있는 바닥인지다.
    bool walkableFloor = false;
    // 바닥 결과가 line trace에서 왔는지다(lineDist가 유효하다).
    bool lineTrace = false;
    // capsule 바닥에서 sweep으로 잰 바닥까지 거리(cm)다(음수는 침투).
    double floorDist = 0.0;
    // line trace로 잰 거리(cm)다(lineTrace일 때).
    double lineDist = 0.0;
    // 바닥 hit다.
    HitResult hitResult;

    bool IsWalkableFloor() const noexcept {
        return blockingHit && walkableFloor;
    }

    void Clear() noexcept {
        *this = FindFloorResult{};
    }

    // line trace면 lineDist, 아니면 floorDist다(UE GetDistanceToFloor).
    double DistanceToFloor() const noexcept {
        return lineTrace ? lineDist : floorDist;
    }

    void SetFromSweep(const HitResult& hit, double sweepFloorDist, bool isWalkable) noexcept {
        blockingHit = hit.IsValidBlockingHit();
        walkableFloor = isWalkable;
        lineTrace = false;
        floorDist = sweepFloorDist;
        lineDist = 0.0;
        hitResult = hit;
    }

    void SetFromLineTrace(const HitResult& hit, double sweepFloorDist, double lineFloorDist,
                          bool isWalkable) noexcept {
        // UE: sweep 결과가 막는 hit였을 때만 line 결과로 덮는다.
        if (hitResult.blockingHit && hit.blockingHit) {
            const HitResult oldHit = hitResult;
            hitResult = hit;
            // 거리·시간·끝점은 sweep 것을 둔다(UE SetFromLineTrace).
            hitResult.time = oldHit.time;
            hitResult.impactPoint = oldHit.impactPoint;
            hitResult.location = oldHit.location;
            hitResult.traceStart = oldHit.traceStart;
            hitResult.traceEnd = oldHit.traceEnd;
            lineTrace = true;
            floorDist = sweepFloorDist;
            lineDist = lineFloorDist;
            walkableFloor = isWalkable;
        }
    }
};

// step up 결과다(UE FStepDownResult).
struct StepDownResult {
    bool computedFloor = false;
    FindFloorResult floorResult;
};

// 캐릭터 이동 조정 값이다(UE UCharacterMovementComponent 속성 — 이름·기본값·범위는 UE 그대로,
// CharacterMovementComponent.cpp:653–829. Docs/Design/EngineRuntime 35.3절 ERD93). 단위: 거리 cm,
// 속도 cm/s, 가속 cm/s², 각 도.
ROCKS_STRUCT()
struct CharacterMovementSettings {
    ROCKS_GENERATED_BODY()

    // --- 일반 ---
    ROCKS_PROPERTY(Edit, Category = "Character Movement (General Settings)")
    double gravityScale = 1.0;
    ROCKS_PROPERTY(Edit, Category = "Character Movement (General Settings)", Min = 0)
    double maxAcceleration = 2048.0;
    ROCKS_PROPERTY(Edit, Category = "Character Movement (General Settings)", Min = 0)
    double brakingFrictionFactor = 2.0;
    ROCKS_PROPERTY(Edit, Category = "Character Movement (General Settings)", Min = 0,
                   EnableIf = "useSeparateBrakingFriction")
    double brakingFriction = 0.0;
    ROCKS_PROPERTY(Edit, Advanced, Category = "Character Movement (General Settings)", Min = 0.0166,
                   Max = 0.05, Units = "Seconds")
    double brakingSubStepTime = 1.0 / 33.0;
    ROCKS_PROPERTY(Edit, Category = "Character Movement (General Settings)")
    bool useSeparateBrakingFriction = false;
    ROCKS_PROPERTY(Edit, Category = "Character Movement (General Settings)", Min = 0)
    double mass = 100.0;
    ROCKS_PROPERTY() bool forceMaxAccel = false;
    ROCKS_PROPERTY(Edit, Advanced, Category = "Character Movement (General Settings)")
    bool runPhysicsWithNoController = false;
    ROCKS_PROPERTY(Edit, Category = "Character Movement (General Settings)")
    MovementMode defaultLandMovementMode = MovementMode::Walking;
    ROCKS_PROPERTY(Edit, Category = "Character Movement (General Settings)")
    MovementMode defaultWaterMovementMode = MovementMode::Swimming;
    // 회전(도/s — 음수는 즉시)과 그 방식이다.
    ROCKS_PROPERTY(
        Edit, Category = "Character Movement (Rotation Settings)",
        Help = "Rotation speed in degrees per second. A negative axis rotates instantly.")
    Rotator<double> rotationRate = Rotator<double>(0.0, 360.0, 0.0);
    ROCKS_PROPERTY(Edit, Category = "Character Movement (Rotation Settings)")
    bool useControllerDesiredRotation = false;
    ROCKS_PROPERTY(Edit, Category = "Character Movement (Rotation Settings)")
    bool orientRotationToMovement = false;
    // root motion으로 움직이는 동안에도 위의 두 회전을 한다(UE
    // bAllowPhysicsRotationDuringAnimRootMotion — 35.16절).
    ROCKS_PROPERTY(Edit, Advanced, Category = "Character Movement (Rotation Settings)",
                   Help = "Also applies the rotation settings while animation root motion moves "
                          "the character.")
    bool allowPhysicsRotationDuringRootMotion = false;
    ROCKS_PROPERTY(Edit, Advanced, Category = "Character Movement (General Settings)")
    bool requestedMoveUseAcceleration = true;
    // 이동 갱신을 묶은 이동 갱신 범위로 감싼다(UE bEnableScopedMovementUpdates — Docs/Design/
    // PhysicsModule 11.3.7절): 한 갱신 안 여러 이동의 transform 통지·overlap·hit 알림이 갱신 끝에
    // 한 번 나온다.
    ROCKS_PROPERTY(Edit, Advanced, Category = "Character Movement (General Settings)",
                   Help = "Wrap each movement update in a scoped movement update so transform "
                          "propagation, overlap and hit events happen once at the end of the "
                          "update instead of after every move.")
    bool enableScopedMovementUpdates = true;

    // --- 이동 능력(UE FMovementProperties — NavAgentProps, 35.12절) ---
    ROCKS_PROPERTY(Edit, Category = "Nav Movement|Movement Capabilities") bool canCrouch = false;
    ROCKS_PROPERTY(Edit, Category = "Nav Movement|Movement Capabilities") bool canJump = true;
    ROCKS_PROPERTY(Edit, Category = "Nav Movement|Movement Capabilities") bool canWalk = true;
    ROCKS_PROPERTY(Edit, Category = "Nav Movement|Movement Capabilities") bool canSwim = true;
    ROCKS_PROPERTY(Edit, Category = "Nav Movement|Movement Capabilities") bool canFly = false;

    // --- 움직이는 바닥(35.12절) ---
    ROCKS_PROPERTY(Edit, Category = "Character Movement: Walking") bool ignoreBaseRotation = false;
    ROCKS_PROPERTY(Edit, Category = "Character Movement: Jumping / Falling")
    bool stayBasedInAir = false;
    ROCKS_PROPERTY(Edit, Category = "Character Movement: Jumping / Falling",
                   EnableIf = "stayBasedInAir", Units = "Centimeters")
    double stayBasedInAirHeight = 1000.0;

    // --- 걷기 ---
    ROCKS_PROPERTY(Edit, Category = "Character Movement: Walking", Min = 0, Units = "Centimeters")
    double maxStepHeight = 45.0;
    // 걸을 수 있는 바닥 법선 Z 하한이다(UE WalkableFloorZ — 각도는 acos).
    ROCKS_PROPERTY(
        Edit, Category = "Character Movement: Walking", Min = 0, Max = 1,
        Help =
            "Lowest floor normal Z that counts as walkable. The walkable angle is its arc cosine.")
    double walkableFloorZ = 0.71;
    ROCKS_PROPERTY(Edit, Category = "Character Movement: Walking", Min = 0)
    double groundFriction = 8.0;
    ROCKS_PROPERTY(Edit, Category = "Character Movement: Walking", Min = 0,
                   Units = "CentimetersPerSecond")
    double maxWalkSpeed = 600.0;
    ROCKS_PROPERTY(Edit, Category = "Character Movement: Walking", Min = 0,
                   Units = "CentimetersPerSecond")
    double maxWalkSpeedCrouched = 300.0;
    ROCKS_PROPERTY(Edit, Category = "Character Movement: Walking", Min = 0,
                   Units = "CentimetersPerSecond")
    double minAnalogWalkSpeed = 0.0;
    ROCKS_PROPERTY(Edit, Category = "Character Movement: Walking", Min = 0)
    double brakingDecelerationWalking = 2048.0;
    ROCKS_PROPERTY(Edit, Category = "Character Movement: Walking") bool canWalkOffLedges = true;
    ROCKS_PROPERTY(Edit, Category = "Character Movement: Walking")
    bool canWalkOffLedgesWhenCrouching = false;
    ROCKS_PROPERTY(Edit, Advanced, Category = "Character Movement: Walking", Min = 0,
                   Units = "Centimeters")
    double perchRadiusThreshold = 0.0;
    ROCKS_PROPERTY(Edit, Advanced, Category = "Character Movement: Walking", Min = 0,
                   Units = "Centimeters")
    double perchAdditionalHeight = 40.0;
    ROCKS_PROPERTY(Edit, Advanced, Category = "Character Movement: Walking", Min = 0,
                   Units = "Centimeters")
    double ledgeCheckThreshold = 4.0;
    ROCKS_PROPERTY(Edit, Category = "Character Movement: Walking")
    bool maintainHorizontalGroundVelocity = true;
    ROCKS_PROPERTY(Edit, Advanced, Category = "Character Movement: Walking")
    bool alwaysCheckFloor = true;
    ROCKS_PROPERTY(Edit, Advanced, Category = "Character Movement: Walking")
    bool useFlatBaseForFloorChecks = false;
    ROCKS_PROPERTY(Edit, Category = "Character Movement (General Settings)", Min = 0,
                   Units = "Centimeters")
    double crouchedHalfHeight = 40.0;

    // --- 점프·낙하 ---
    ROCKS_PROPERTY(Edit, Category = "Character Movement: Jumping / Falling", Min = 0,
                   Units = "CentimetersPerSecond", DisplayName = "Jump Z Velocity")
    double jumpZVelocity = 420.0;
    ROCKS_PROPERTY(Edit, Advanced, Category = "Character Movement: Jumping / Falling", Min = 0)
    double jumpOffJumpZFactor = 0.5;
    ROCKS_PROPERTY(Edit, Category = "Character Movement: Jumping / Falling", Min = 0)
    double brakingDecelerationFalling = 0.0;
    ROCKS_PROPERTY(Edit, Category = "Character Movement: Jumping / Falling", Min = 0)
    double airControl = 0.05;
    ROCKS_PROPERTY(Edit, Category = "Character Movement: Jumping / Falling", Min = 0)
    double airControlBoostMultiplier = 2.0;
    ROCKS_PROPERTY(Edit, Category = "Character Movement: Jumping / Falling", Min = 0)
    double airControlBoostVelocityThreshold = 25.0;
    ROCKS_PROPERTY(Edit, Category = "Character Movement: Jumping / Falling", Min = 0)
    double fallingLateralFriction = 0.0;
    ROCKS_PROPERTY(Edit, Advanced, Category = "Character Movement: Jumping / Falling")
    bool dontFallBelowJumpZVelocityDuringJump = true;
    ROCKS_PROPERTY(Edit, Advanced, Category = "Character Movement: Jumping / Falling")
    bool applyGravityWhileJumping = true;
    ROCKS_PROPERTY(Edit, Category = "Character Movement: Jumping / Falling")
    bool impartBaseVelocityX = true;
    ROCKS_PROPERTY(Edit, Category = "Character Movement: Jumping / Falling")
    bool impartBaseVelocityY = true;
    ROCKS_PROPERTY(Edit, Category = "Character Movement: Jumping / Falling")
    bool impartBaseVelocityZ = true;
    ROCKS_PROPERTY(Edit, Category = "Character Movement: Jumping / Falling")
    bool impartBaseAngularVelocity = true;

    // --- 헤엄·비행·custom ---
    ROCKS_PROPERTY(Edit, Category = "Character Movement: Swimming", Min = 0,
                   Units = "CentimetersPerSecond")
    double maxSwimSpeed = 300.0;
    ROCKS_PROPERTY(Edit, Category = "Character Movement: Swimming", Min = 0)
    double brakingDecelerationSwimming = 0.0;
    ROCKS_PROPERTY(Edit, Category = "Character Movement: Swimming") double buoyancy = 1.0;
    ROCKS_PROPERTY(Edit, Advanced, Category = "Character Movement: Swimming", Min = 0,
                   Units = "Centimeters")
    double maxOutOfWaterStepHeight = 40.0;
    ROCKS_PROPERTY(Edit, Advanced, Category = "Character Movement: Swimming", Min = 0,
                   Units = "CentimetersPerSecond")
    double outOfWaterZ = 420.0;
    ROCKS_PROPERTY(Edit, Advanced, Category = "Character Movement: Swimming", Units = "Degrees")
    double jumpOutOfWaterPitch = 11.25;
    ROCKS_PROPERTY(Edit, Category = "Character Movement: Flying", Min = 0,
                   Units = "CentimetersPerSecond")
    double maxFlySpeed = 600.0;
    ROCKS_PROPERTY(Edit, Category = "Character Movement: Flying", Min = 0)
    double brakingDecelerationFlying = 0.0;
    ROCKS_PROPERTY(Edit, Category = "Character Movement: Custom Movement", Min = 0,
                   Units = "CentimetersPerSecond")
    double maxCustomMovementSpeed = 600.0;

    // --- 시뮬레이션 ---
    ROCKS_PROPERTY(Edit, Advanced, Category = "Character Movement (General Settings)", Min = 0.0166,
                   Max = 0.5, Units = "Seconds")
    double maxSimulationTimeStep = 0.05;
    ROCKS_PROPERTY(Edit, Advanced, Category = "Character Movement (General Settings)", Min = 1,
                   Max = 25)
    int32 maxSimulationIterations = 8;
    ROCKS_PROPERTY(Edit, Advanced, Category = "Character Movement (General Settings)", Min = 1,
                   Max = 4)
    int32 maxJumpApexAttemptsPerSimulation = 2;
    ROCKS_PROPERTY(Edit, Advanced, Category = "Character Movement (General Settings)", Min = 0,
                   Units = "Centimeters")
    double maxDepenetrationWithGeometry = 500.0;
    ROCKS_PROPERTY(Edit, Advanced, Category = "Character Movement (General Settings)", Min = 0,
                   Units = "Centimeters")
    double maxDepenetrationWithPawn = 100.0;

    // --- 물리 상호작용(CM13b) ---
    ROCKS_PROPERTY(Edit, Category = "Character Movement: Physics Interaction")
    bool enablePhysicsInteraction = true;
    ROCKS_PROPERTY(Edit, Category = "Character Movement: Physics Interaction",
                   EnableIf = "enablePhysicsInteraction")
    bool touchForceScaledToMass = true;
    ROCKS_PROPERTY(Edit, Category = "Character Movement: Physics Interaction",
                   EnableIf = "enablePhysicsInteraction")
    bool pushForceScaledToMass = false;
    ROCKS_PROPERTY(Edit, Category = "Character Movement: Physics Interaction",
                   EnableIf = "enablePhysicsInteraction")
    bool pushForceUsingZOffset = false;
    ROCKS_PROPERTY(Edit, Category = "Character Movement: Physics Interaction",
                   EnableIf = "enablePhysicsInteraction")
    bool scalePushForceToVelocity = true;
    ROCKS_PROPERTY(Edit, Category = "Character Movement: Physics Interaction", Min = 0,
                   EnableIf = "enablePhysicsInteraction")
    double standingDownwardForceScale = 1.0;
    ROCKS_PROPERTY(Edit, Category = "Character Movement: Physics Interaction", Min = 0,
                   EnableIf = "enablePhysicsInteraction")
    double initialPushForceFactor = 500.0;
    ROCKS_PROPERTY(Edit, Category = "Character Movement: Physics Interaction", Min = 0,
                   EnableIf = "enablePhysicsInteraction")
    double pushForceFactor = 750000.0;
    ROCKS_PROPERTY(Edit, Category = "Character Movement: Physics Interaction", SliderMin = -1,
                   SliderMax = 1, EnableIf = "enablePhysicsInteraction")
    double pushForcePointZOffsetFactor = -0.75;
    ROCKS_PROPERTY(Edit, Category = "Character Movement: Physics Interaction", Min = 0,
                   EnableIf = "enablePhysicsInteraction")
    double touchForceFactor = 1.0;
    ROCKS_PROPERTY(Edit, Category = "Character Movement: Physics Interaction",
                   EnableIf = "enablePhysicsInteraction")
    double minTouchForce = -1.0;
    ROCKS_PROPERTY(Edit, Category = "Character Movement: Physics Interaction",
                   EnableIf = "enablePhysicsInteraction")
    double maxTouchForce = 250.0;
    ROCKS_PROPERTY(Edit, Category = "Character Movement: Physics Interaction", Min = 0,
                   EnableIf = "enablePhysicsInteraction")
    double repulsionForce = 2.5;

    // --- RVO 회피(Docs/Design/AiRuntime 10.9절 — UE 기본값) ---
    ROCKS_PROPERTY(Edit, Category = "Character Movement: Avoidance",
                   Help = "Steer around other avoiding characters (reciprocal velocity obstacles).")
    bool useRvoAvoidance = false;
    ROCKS_PROPERTY(Edit, Advanced, Category = "Character Movement: Avoidance",
                   EnableIf = "useRvoAvoidance",
                   Help = "Call PostProcessAvoidanceVelocity on every avoidance velocity.")
    bool useRvoPostProcess = false;
    ROCKS_PROPERTY(Edit, Category = "Character Movement: Avoidance", Min = 0, Units = "Centimeters",
                   EnableIf = "useRvoAvoidance")
    float avoidanceConsiderationRadius = 500.0f;
    ROCKS_PROPERTY(Edit, Category = "Character Movement: Avoidance", Min = 0, Max = 1,
                   EnableIf = "useRvoAvoidance",
                   Help = "0 avoids fully; 1 never avoids and others steer around it.")
    float avoidanceWeight = 0.5f;
    ROCKS_PROPERTY(Edit, Category = "Character Movement: Avoidance", EnableIf = "useRvoAvoidance")
    NavAvoidanceMask avoidanceGroup = NavAvoidanceMask::Group0;
    ROCKS_PROPERTY(Edit, Category = "Character Movement: Avoidance", EnableIf = "useRvoAvoidance")
    NavAvoidanceMask groupsToAvoid = NavAvoidanceAllGroups;
    ROCKS_PROPERTY(Edit, Category = "Character Movement: Avoidance", EnableIf = "useRvoAvoidance")
    NavAvoidanceMask groupsToIgnore = NavAvoidanceMask::None;
};

// Character를 걷고·뛰고·떨어지고·날게 하는 이동이다(UE UCharacterMovementComponent —
// Docs/Design/EngineRuntime 35장, CM13). 갱신 대상은 소유 Character의 capsule이다. 로컬
// Controller가 조종하면(또는 runPhysicsWithNoController) 매 Tick 입력을 가속으로 바꾸고 이동 모드별
// 물리 (PhysWalking·PhysFalling·PhysFlying·PhysCustom)로 움직인 뒤 회전을 맞춘다. 중력 방향을 바꿀
// 수 있고 모든 "위·아래" 계산은 중력 공간에서 한다(ERD89).
//
// 사용 예(Character 파생 OnAwake 뒤):
//   world.With<CharacterMovementComponent>(character.CharacterMovementHandle(), [](auto& move) {
//       (void)move.SetMaxWalkSpeed(450.0);
//       move.SetOrientRotationToMovement(true);
//   });
//   // 입력 바인딩: character.AddMovementInput(forward, axis); character.Jump();
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Character Movement", HiddenInPicker)
class ROCKS_GAMEPLAY_API CharacterMovementComponent : public PawnMovementComponent,
                                                      public IRvoAvoidance {
    ROCKS_GENERATED_BODY()

public:
    // UE 상수(CharacterMovementComponent.cpp:93–101): 최소 시뮬레이션 시간, 바닥 거리 범위(cm),
    // 제동 정지 속도(cm/s), 가장자리 거부 거리(cm), 계단 옆면 법선 Z 상한, 수직 경사 법선 Z.
    static constexpr double MinTickTime = 1.0e-6;
    static constexpr double MinFloorDist = 1.9;
    static constexpr double MaxFloorDist = 2.4;
    static constexpr double BrakeToStopVelocity = 10.0;
    static constexpr double SweepEdgeRejectDistance = 0.15;
    static constexpr double MaxStepSideZ = 0.08;
    static constexpr double VerticalSlopeNormalZ = 0.001;
    // UE 리터럴: 작은 수(UE_KINDA_SMALL_NUMBER·UE_SMALL_NUMBER), 회전 비교 허용 오차(도), 꼭대기
    // substep 최소 시간(초), 제동 substep 범위(초), perch 최소 반지름(cm).
    static constexpr double KindaSmallNumber = 1.0e-4;
    static constexpr double SmallNumber = 1.0e-8;
    static constexpr double RotationAngleTolerance = 1.0e-3;
    static constexpr double ApexTimeMinimum = 1.0e-4;
    static constexpr double MinBrakingSubStepTime = 1.0 / 75.0;
    static constexpr double MaxBrakingSubStepTime = 1.0 / 20.0;
    static constexpr double MinPerchRadius = 0.11;
    // 볼륨 유체 마찰에 곱하는 배율이다(UE PhysFlying·PhysSwimming의 0.5 × FluidFriction).
    static constexpr double FluidFrictionScale = 0.5;
    // 헤엄 상수(UE CharacterMovementConstants::SWIMBOBSPEED cm/s, PhysSwimming·StartSwimming
    // 리터럴 — 35.14절): 수면 출렁임 속도, 위로 가는 속도 감쇠 문턱(최대 헤엄 속도 비율), 위 가속을
    // 제한하는 잠김 깊이와 그 제한 값, 출렁임에서 수평 속력을 빼는 비율, 수면 조정 거리(cm).
    static constexpr double SwimBobSpeed = -80.0;
    static constexpr double SwimUpVelocityFraction = 0.33;
    static constexpr double SwimLimitedUpAccelDepth = 0.65;
    static constexpr double SwimLimitedUpAccelZ = 0.1;
    static constexpr double SwimBobHorizontalFactor = 0.7;
    static constexpr double WaterLineNudge = 0.1;
    // 물 밖으로 뛰기 검사(UE CheckWaterJump): 벽 찾기 거리·위 검사 거리(capsule 반지름 배율).
    static constexpr double WaterJumpWallDistanceScale = 1.2;
    static constexpr double WaterJumpCheckDistanceScale = 3.2;
    // 시뮬레이션 단계 범위(UE ClampMin·Max)다.
    static constexpr double MinSimulationTimeStep = 0.0166;
    static constexpr double MaxSimulationTimeStepLimit = 0.50;
    static constexpr int32 MaxSimulationIterationsLimit = 25;
    // UE ClampMin·Max: 제동 substep 시간(초), 꼭대기 substep 시도 수.
    static constexpr double MinBrakingSubStepSetting = 0.0166;
    static constexpr double MaxBrakingSubStepSetting = 0.05;
    static constexpr int32 MaxJumpApexAttemptsLimit = 4;

    explicit CharacterMovementComponent(Allocator& allocator) noexcept;

    // --- 설정 ---

    const CharacterMovementSettings& Settings() const noexcept {
        return settings_;
    }

    // 범위를 검사해 통째로 바꾼다(UE ClampMin·Max — 음수가 아니어야 하는 값, walkableFloorZ [0, 1],
    // 시뮬레이션 단계·반복 범위). 오류: 범위 밖·비유한(InvalidArgument — 바뀌지 않는다).
    Result<void> SetSettings(const CharacterMovementSettings& settings) noexcept;

    // --- RVO 회피(Docs/Design/AiRuntime 10.9절) ---

    // 회피를 켜고 끈다(UE SetAvoidanceEnabled): 바뀌면 id를 0으로 두고, 켜면 World 회피 관리자에
    // 등록하고, 끄면 관리자가 자동 정리가 아닐 때만 옛 자료를 지운다(자동 정리면 수명 동안 남는다 —
    // UE 그대로).
    void SetAvoidanceEnabled(bool enabled) noexcept;
    // 그룹 bit를 바꾼다(UE SetAvoidanceGroupMask·SetGroupsToAvoidMask·SetGroupsToIgnoreMask).
    void SetAvoidanceGroupMask(NavAvoidanceMask mask) noexcept {
        ChangeSetting(&CharacterMovementSettings::avoidanceGroup, mask);
    }

    void SetGroupsToAvoidMask(NavAvoidanceMask mask) noexcept {
        ChangeSetting(&CharacterMovementSettings::groupsToAvoid, mask);
    }

    void SetGroupsToIgnoreMask(NavAvoidanceMask mask) noexcept {
        ChangeSetting(&CharacterMovementSettings::groupsToIgnore, mask);
    }

    // 회피로 고정한 속도·남은 고정 시간(초)이다(UE AvoidanceLockVelocity·AvoidanceLockTimer).
    const Vec3d& AvoidanceLockVelocity() const noexcept {
        return avoidanceLockVelocity_;
    }

    float AvoidanceLockTimer() const noexcept {
        return avoidanceLockTimer_;
    }

    // IRvoAvoidance(UE IRVOAvoidanceInterface — 원점은 발, 반경·높이는 capsule, 속도는 Velocity).
    // 관리자가 등록하며 부른다 — 이 id로 등록된 것으로 둔다.
    void SetRvoAvoidanceUid(int32 uid) noexcept override {
        avoidanceUid_ = uid;
        avoidanceRegistered_ = true;
    }

    void SetRvoAvoidanceWeight(float weight) noexcept override {
        ChangeSetting(&CharacterMovementSettings::avoidanceWeight, weight);
    }

    int32 RvoAvoidanceUid() const noexcept override {
        return avoidanceUid_;
    }

    float RvoAvoidanceWeight() const noexcept override {
        return settings_.avoidanceWeight;
    }

    Vec3d RvoAvoidanceOrigin() const noexcept override;
    float RvoAvoidanceRadius() const noexcept override;
    float RvoAvoidanceHeight() const noexcept override;
    float RvoAvoidanceConsiderationRadius() const noexcept override {
        return settings_.avoidanceConsiderationRadius;
    }

    Vec3d VelocityForRvoConsideration() const noexcept override {
        return velocity_;
    }

    uint32 AvoidanceGroupMask() const noexcept override {
        return NavAvoidanceBits(settings_.avoidanceGroup);
    }

    uint32 GroupsToAvoidMask() const noexcept override {
        return NavAvoidanceBits(settings_.groupsToAvoid);
    }

    uint32 GroupsToIgnoreMask() const noexcept override {
        return NavAvoidanceBits(settings_.groupsToIgnore);
    }

    void SetAvoidanceGroupMask(uint32 bits) noexcept override {
        ChangeSetting(&CharacterMovementSettings::avoidanceGroup,
                      static_cast<NavAvoidanceMask>(bits));
    }

    void SetGroupsToAvoidMask(uint32 bits) noexcept override {
        ChangeSetting(&CharacterMovementSettings::groupsToAvoid,
                      static_cast<NavAvoidanceMask>(bits));
    }

    void SetGroupsToIgnoreMask(uint32 bits) noexcept override {
        ChangeSetting(&CharacterMovementSettings::groupsToIgnore,
                      static_cast<NavAvoidanceMask>(bits));
    }

    // 걷기 최대 속도(cm/s)다. 아래 setter와 함께 Sparks 계산 속성 MaxWalkSpeed로 보인다.
    ROCKS_FUNCTION(Pure, ScriptGetter = "MaxWalkSpeed") double MaxWalkSpeed() const noexcept {
        return settings_.maxWalkSpeed;
    }

    // 자주 바꾸는 값의 단축 setter다(오류는 SetSettings와 같다).
    ROCKS_FUNCTION(ScriptSetter = "MaxWalkSpeed")
    Result<void> SetMaxWalkSpeed(double speed) noexcept;
    Result<void> SetJumpZVelocity(double velocity) noexcept;
    void SetOrientRotationToMovement(bool orient) noexcept {
        ChangeSetting(&CharacterMovementSettings::orientRotationToMovement, orient);
    }

    // 걸을 수 있는 최대 경사(도, [0, 90])다(UE SetWalkableFloorAngle — walkableFloorZ = cos).
    double WalkableFloorAngle() const noexcept;
    Result<void> SetWalkableFloorAngle(double degrees) noexcept;

    // --- 중력 ---

    // 중력 방향(단위 벡터, 기본 −Z)이다(UE SetGravityDirection). 0 벡터·비유한은 InvalidArgument다.
    const Vec3d& GravityDirection() const noexcept {
        return gravityDirection_;
    }

    Result<void> SetGravityDirection(const Vec3d& direction) noexcept;

    bool HasCustomGravity() const noexcept {
        return hasCustomGravity_;
    }

    // 중력 크기(cm/s²) × gravityScale이다(UE GetGravityZ — 중력 방향으로의 값, 보통 음수).
    double GravityZ() const noexcept override;

    // 중력 공간 도우미다(UE CharacterMovementComponent.h:1728–1743).
    Vec3d ProjectToGravityFloor(const Vec3d& vector) const noexcept;
    double GravitySpaceZ(const Vec3d& vector) const noexcept;
    Vec3d GravitySpaceComponentZ(const Vec3d& vector) const noexcept;
    void SetGravitySpaceZ(Vec3d& vector, double z) const noexcept;
    // 중력 공간 벡터를 월드로(UE RotateGravityToWorld), 월드를 중력 공간으로 돌린다.
    Vec3d RotateGravityToWorld(const Vec3d& vector) const noexcept;
    Vec3d RotateWorldToGravity(const Vec3d& vector) const noexcept;

    // --- 이동 모드 ---

    MovementMode GetMovementMode() const noexcept {
        return movementMode_;
    }

    uint8 CustomMovementMode() const noexcept {
        return customMovementMode_;
    }

    // 모드를 바꾼다(UE SetMovementMode — Custom이 아니면 부 모드는 0, NavWalking은 내비 전까지
    // Walking). 같으면 아무것도 하지 않는다. 대상이 있으면 OnMovementModeChanged를 부른다.
    void SetMovementMode(MovementMode mode, uint8 customMode = 0) noexcept;

    // 물이면 기본 물 모드, 아니면 기본 땅 모드(Walking인데 바닥이 없으면 Falling)다(UE
    // SetDefaultMovementMode).
    void SetDefaultMovementMode() noexcept;

    bool IsMovingOnGround() const noexcept override;
    bool IsFalling() const noexcept override;
    bool IsSwimming() const noexcept override;
    bool IsFlying() const noexcept override;
    bool IsCrouching() const noexcept override;
    bool IsWalking() const noexcept {
        return IsMovingOnGround();
    }

    // 이번 이동에서 애니메이션의 움직임으로 움직이는 중인지다(UE HasAnimRootMotion — 35.16절).
    // 이동하는 동안에만 참이다. 재생 중인지는 Character::IsPlayingRootMotion으로 본다.
    bool HasRootMotion() const noexcept {
        return hasRootMotion_;
    }

    // --- 속도·가속 ---

    double MaxSpeed() const noexcept override;
    double MinAnalogSpeed() const noexcept;
    double MaxAcceleration() const noexcept {
        return settings_.maxAcceleration;
    }

    double MaxBrakingDeceleration() const noexcept;

    // 이번 프레임 가속(cm/s²)이다(입력 × maxAcceleration).
    const Vec3d& CurrentAcceleration() const noexcept {
        return acceleration_;
    }

    double AnalogInputModifier() const noexcept {
        return analogInputModifier_;
    }

    // 걷기·낙하는 위아래 입력을 버린다(UE ConstrainInputAcceleration).
    Vec3d ConstrainInputAcceleration(const Vec3d& inputAcceleration) const noexcept;
    // maxAcceleration × clamp(입력, 1)이다(UE ScaleInputAcceleration).
    Vec3d ScaleInputAcceleration(const Vec3d& inputAcceleration) const noexcept;
    // |가속| / maxAcceleration을 [0, 1]로 자른다(UE ComputeAnalogInputModifier).
    double ComputeAnalogInputModifier() const noexcept;

    // 마찰·제동·입력 가속으로 속도를 갱신한다(UE CalcVelocity — 35.5절).
    virtual void CalcVelocity(double deltaSeconds, double friction, bool fluid,
                              double brakingDeceleration) noexcept;
    // 가속이 없을 때 마찰·감속으로 멈춘다(UE ApplyVelocityBraking).
    virtual void ApplyVelocityBraking(double deltaSeconds, double friction,
                                      double brakingDeceleration) noexcept;

    // 경로 추종 요청(UE RequestDirectMove·RequestPathMove 재정의).
    void RequestDirectMove(const Vec3d& moveVelocity, bool forceMaxSpeed) noexcept override;
    void RequestPathMove(const Vec3d& moveInput) noexcept override;

    // --- 경로 추종 접점(Docs/Design/EngineRuntime 39.2절) ---

    // 대상 위치 + capsule scale 적용 반 높이 × GravityDirection()이다(UE GetActorFeetLocation —
    // CMC:4012). capsule이 없으면 기반 값.
    Optional<Vec3d> FeetLocation() const noexcept override;

    // 고정 제동 거리가 켜져 있으면 그 값, 감속 크기가 1e-8 미만이면 maxSpeed, 아니면 maxSpeed² /
    // (2 × 감속)이다(UE GetPathFollowingBrakingDistance — CMC:4091).
    double PathFollowingBrakingDistance(double maxSpeed) const noexcept override;

    // 기반(경로 추종 알림) 뒤 가속·요청 속도를 지운다(UE StopActiveMovement — CMC:6363). 같은
    // 프레임에 남은 경로 추종 요청 속도로 더 움직이지 않는다.
    void StopActiveMovement() noexcept override;

    // 떨어지는 중이 아닐 때만 참이다(UE CanStopPathFollowing — CMC:4086).
    bool CanStopPathFollowing() const noexcept override {
        return !IsFalling();
    }

    // --- 힘 ---

    // 다음 이동에 더할 충격량(kg·cm/s, velocityChange면 cm/s)·힘(N 대응 kg·cm/s²)이다(UE
    // AddImpulse·AddForce — mass로 나눈다). 모드 None·0 벡터·비유한은 무시한다.
    void AddImpulse(const Vec3d& impulse, bool velocityChange = false) noexcept;
    void AddForce(const Vec3d& force) noexcept;
    // 갱신 대상 위치가 origin에서 radius 밖이면 무시하고, 아니면 바깥 방향(같은 자리면 0)으로
    // Linear 감쇠(× (1 − 거리 / radius))를 한 크기를 AddForce·AddImpulse로 넘긴다(UE
    // CharacterMovementComponent.cpp:11926–11968 — 36.5절).
    void AddRadialForce(const Vec3d& origin, double radius, double strength,
                        RadialFalloff falloff) noexcept override;
    void AddRadialImpulse(const Vec3d& origin, double radius, double strength,
                          RadialFalloff falloff, bool velocityChange) noexcept override;
    // 다음 이동에서 속도를 이 값으로 두고 Falling으로 바꾼다(UE Launch).
    void Launch(const Vec3d& launchVelocity) noexcept;
    void ClearAccumulatedForces() noexcept;

    // --- 바닥 ---

    const FindFloorResult& CurrentFloor() const noexcept {
        return currentFloor_;
    }

    // capsule 위치에서 바닥을 찾는다(UE FindFloor — 35.6절).
    void FindFloor(const Vec3d& capsuleLocation, FindFloorResult& outFloor,
                   bool canUseCachedLocation,
                   const HitResult* downwardSweep = nullptr) const noexcept;
    // sweep·line으로 바닥 거리를 잰다(UE ComputeFloorDist).
    void ComputeFloorDist(const Vec3d& capsuleLocation, double lineDistance, double sweepDistance,
                          FindFloorResult& outFloor, double sweepRadius,
                          const HitResult* downwardSweep = nullptr) const noexcept;
    // 걸을 수 있는 면인지다(UE IsWalkable — walkableSlope 덮어쓰기 포함).
    virtual bool IsWalkable(const HitResult& hit) const noexcept;
    // 착지할 수 있는 자리인지다(UE IsValidLandingSpot).
    virtual bool IsValidLandingSpot(const Vec3d& capsuleLocation,
                                    const HitResult& hit) const noexcept;
    // impactPoint가 capsule 가장자리에서 충분히 안쪽인지다(UE IsWithinEdgeTolerance).
    bool IsWithinEdgeTolerance(const Vec3d& capsuleLocation, const Vec3d& impactPoint,
                               double capsuleRadius) const noexcept;
    // 지금 base(바닥 컴포넌트)다(CM13b가 따라 움직인다).
    ObjectHandle MovementBase() const noexcept {
        return movementBase_;
    }

    // --- 점프 ---

    // Character가 부른다: 점프할 수 있으면 위로 jumpZVelocity를 주고 Falling(UE DoJump).
    virtual bool DoJump(double deltaSeconds) noexcept;
    // 점프를 시도할 수 있는 상태다(UE CanAttemptJump — 점프 능력 + 웅크리려 하지 않음 + 땅·공중).
    bool CanAttemptJump() const noexcept;

    // --- 웅크림(35.12절) ---

    // 웅크리고 싶은지다(UE bWantsToCrouch — Character::Crouch·UnCrouch가 바꾼다).
    bool WantsToCrouch() const noexcept {
        return wantsToCrouch_;
    }

    void SetWantsToCrouch(bool wants) noexcept {
        wantsToCrouch_ = wants;
    }

    bool CanEverCrouch() const noexcept {
        return settings_.canCrouch;
    }

    // 헤엄칠 수 있는지다(UE CanEverSwim — canSwim).
    bool CanEverSwim() const noexcept {
        return settings_.canSwim;
    }

    // 물 볼륨에 잠긴 비율 [0, 1]이다(UE ImmersionDepth — 35.14절). 물 볼륨이 아니면 0, capsule
    // 반 높이나 buoyancy가 0이면 1, 아니면 capsule 위에서 아래로 그은 선분이 볼륨 형상에 들어가는
    // 비율로 1 − time이다(못 들어가면 1).
    double ImmersionDepth() const noexcept;

    // 지금 웅크릴 수 있는 상태다(UE CanCrouchInCurrentState — 땅·공중, 시뮬레이션 아님).
    virtual bool CanCrouchInCurrentState() const noexcept;
    // capsule을 웅크린 높이로 줄인다(UE Crouch — 35.12절). 다음 이동 전에 상태 갱신이 부른다.
    virtual void Crouch() noexcept;
    // 서 있는 capsule이 들어갈 자리가 있으면 되돌린다(UE UnCrouch).
    virtual void UnCrouch() noexcept;

    // --- 움직이는 바닥(35.12절) ---

    // base를 바꾼다(UE SetBase — Tick 간선·지난 자세 저장·Character OnBaseChanged).
    void SetBase(ObjectHandle base) noexcept;
    // base 속도 가운데 물려받을 몫이다(UE GetImpartedMovementBaseVelocity).
    Vec3d GetImpartedMovementBaseVelocity() const noexcept;
    // base를 떠나며 그 속도를 더한다(UE ApplyImpartedMovementBaseVelocity).
    void ApplyImpartedMovementBaseVelocity() noexcept;
    // 밟을 수 없는 base에서 뛰어내린다(UE JumpOff — 무작위 방향).
    void JumpOff(ObjectHandle baseActor) noexcept;
    // 꼭대기 알림을 켠다(UE bNotifyApex — 다음 하강에서 Character OnJumpApex).
    void SetNotifyApex(bool notify) noexcept {
        notifyApex_ = notify;
    }

    // --- 충돌 응답 재정의(UE CharacterMovementComponent 재정의 — 35.7절) ---

    void HandleImpact(const HitResult& hit, double timeSlice,
                      const Vec3d& moveDelta) noexcept override;
    double SlideAlongSurface(const Vec3d& delta, double time, const Vec3d& normal, HitResult& hit,
                             bool handleImpact) noexcept override;
    Vec3d ComputeSlideVector(const Vec3d& delta, double time, const Vec3d& normal,
                             const HitResult& hit) const noexcept override;
    void TwoWallAdjust(Vec3d& delta, const HitResult& hit,
                       const Vec3d& oldHitNormal) const noexcept override;
    Vec3d GetPenetrationAdjustment(const HitResult& hit) const noexcept override;
    Result<bool> ResolvePenetration(const Vec3d& adjustment, const HitResult& hit,
                                    const Quatd& rotation) noexcept override;

    // 대상이 Character capsule이어야 한다(오류: 소유가 Character가 아님 — TypeMismatch).
    Result<void> SetUpdatedComponent(ObjectHandle component) noexcept override;

    // 소유 Character다(대상이 없으면 null).
    ObjectHandle CharacterOwner() const noexcept {
        return PawnOwner();
    }

    // 이동 한 번을 끝낸 뒤 발행한다(UE ACharacter::OnCharacterMovementUpdated — deltaSeconds, 옛
    // 위치, 옛 속도). hook OnMovementUpdated 뒤.
    ROCKS_PROPERTY(Params = "deltaSeconds,oldLocation,oldVelocity")
    Event<double, Vec3d, Vec3d> movementUpdated;

protected:
    // 재생성 뒤 반사 밖 native handle을 새 객체로 옮긴다(Docs/Design/EngineRuntime 41장).
    uint32 RemapRegenerationHandles(ActorRegenerationRemap remap, void* user) noexcept override;

    Result<void> OnRegister() noexcept override;
    void OnUnregister() noexcept override;
    void OnTick(const TickContext& context) noexcept override;

    // --- 상태 갱신·움직이는 바닥·물리 상호작용(35.12절) ---
    virtual void UpdateCharacterStateBeforeMovement(double deltaSeconds) noexcept;
    virtual void UpdateCharacterStateAfterMovement(double deltaSeconds) noexcept;
    void MaybeUpdateBasedMovement(double deltaSeconds) noexcept;
    virtual void UpdateBasedMovement(double deltaSeconds) noexcept;
    void SaveBaseLocation() noexcept;
    void UpdateBasedRotation(Rotator<double>& finalRotation,
                             const Rotator<double>& reducedRotation) noexcept;
    // base를 다 따라가지 못했다(UE OnUnableToFollowBaseMove — 기본 빈).
    virtual void OnUnableToFollowBaseMove(const Vec3d& deltaPosition, const Vec3d& oldLocation,
                                          const HitResult& hit) noexcept;
    virtual void ApplyImpactPhysicsForces(const HitResult& impact, const Vec3d& impactAcceleration,
                                          const Vec3d& impactVelocity) noexcept;
    virtual void ApplyDownwardForce(double deltaSeconds) noexcept;
    virtual void ApplyRepulsionForce(double deltaSeconds) noexcept;
    // 시뮬레이션하는 상대에 닿을 때 충격량을 준다(UE CapsuleTouched).
    virtual void CapsuleTouched(ObjectHandle otherComponent) noexcept;
    // base의 월드 자세다(없거나 빌리지 못하면 거짓).
    bool MovementBaseTransform(ObjectHandle base, Vec3d& location, Quatd& rotation) const noexcept;
    bool IsDynamicBase(ObjectHandle base) const noexcept;
    bool IsSimulatedBase(ObjectHandle base) const noexcept;
    // base가 질의 충돌을 켰는지다(UE CollisionEnabledHasQuery(base)).
    bool BaseHasQueryCollision(ObjectHandle base) const noexcept;
    Vec3d MovementBaseVelocity(ObjectHandle base) const noexcept;
    Vec3d MovementBaseTangentialVelocity(ObjectHandle base,
                                         const Vec3d& worldLocation) const noexcept;
    // capsule 겹침 시험이다(UE OverlapBlockingTestByChannel — 대상 채널·응답, 소유 Actor 무시).
    bool CapsuleOverlapBlocked(const Vec3d& location, double radius, double halfHeight) noexcept;
    // 부모가 없는 조상이다(UE GetAttachmentRoot).
    ObjectHandle AttachmentRootOf(ObjectHandle component) const noexcept;
    // 갱신 대상을 평면 제약 없이 teleport로 옮긴다(UE UpdatedComponent->MoveComponent).
    void MoveCapsuleDirect(const Vec3d& delta, bool sweep) noexcept;
    void AddBaseTickPrerequisites(ObjectHandle base) noexcept;
    void RemoveBaseTickPrerequisites() noexcept;
    void SubscribeCapsuleTouch() noexcept;
    void UnsubscribeCapsuleTouch() noexcept;

    // --- root motion(35.16절) ---
    // 애니메이션의 시간을 진행하고 받은 움직임을 이번 이동의 속도와 회전으로 준비한다. 이벤트
    // 처리기가 갱신 대상이나 Character를 없앴으면 거짓이다.
    bool PrepareRootMotion(double deltaSeconds) noexcept;
    // 이동 모드가 None이거나, 이동이 멈춰 있거나, 물리가 움직이는지다.
    bool IsImmobile() const noexcept;
    // 움직일 수 없을 때다. 애니메이션의 시간만 진행하고 움직임은 버린다.
    void DiscardRootMotion(double deltaSeconds) noexcept;
    // 이번 단계의 속도를 root motion의 속도로 맞춘다(UE ApplyRootMotionToVelocity).
    void ApplyRootMotionToVelocity() noexcept;
    // 이동이 끝난 뒤 root motion의 회전을 적용한다.
    void ApplyRootMotionRotation() noexcept;
    // 떨어지다 부딪힌 뒤의 속도다. root motion이면 중력 방향만 newVelocity를 쓴다.
    Vec3d DeflectedVelocity(const Vec3d& newVelocity) const noexcept;
    // Character가 root motion을 재생 중인지다.
    bool IsCharacterPlayingRootMotion() const noexcept;
    // provider가 이 이동 뒤에 Tick하도록 간선을 걸고 앞 것의 간선을 뗀다. null이면 떼기만 한다.
    void SetRootMotionProvider(ObjectHandle provider) noexcept;

    // --- 흐름(35.4절) ---
    virtual void ControlledCharacterMove(const Vec3d& inputVector, double deltaSeconds) noexcept;
    virtual void PerformMovement(double deltaSeconds) noexcept;
    virtual void StartNewPhysics(double deltaSeconds, int32 iterations) noexcept;
    virtual void PhysWalking(double deltaSeconds, int32 iterations) noexcept;
    virtual void PhysFalling(double deltaSeconds, int32 iterations) noexcept;
    virtual void PhysFlying(double deltaSeconds, int32 iterations) noexcept;

    // --- 헤엄(35.14절 — UE PhysSwimming·StartSwimming·Swim·FindWaterLine·PhysicsVolumeChanged) ---
    virtual void PhysSwimming(double deltaSeconds, int32 iterations) noexcept;
    // 막 물에 들어왔다: 속도를 고치고 수면까지 옮긴 뒤 남은 시간을 헤엄친다.
    void StartSwimming(const Vec3d& oldLocation, const Vec3d& oldVelocity, double timeTick,
                       double remainingTime, int32 iterations) noexcept;
    // delta만큼 헤엄쳐 옮기고 물을 벗어났으면 수면으로 되돌린다. 물 밖에 쓴 시간 비율을 돌려준다.
    double Swim(const Vec3d& delta, HitResult& hit) noexcept;
    // outOfWater → inWater line trace로 물 볼륨의 수면 자리를 찾는다(없으면 outOfWater).
    Vec3d FindWaterLine(const Vec3d& inWater, const Vec3d& outOfWater) noexcept;
    // 헤엄치다 벽에 닿았다(UE HandleSwimmingWallHit — 기본 빈).
    virtual void HandleSwimmingWallHit(const HitResult& hit, double deltaSeconds) noexcept;
    // 물에서 나오며 뛸지다(UE ShouldJumpOutOfWater — control rotation이 위를 보고 위로 움직임).
    virtual bool ShouldJumpOutOfWater(Vec3d& jumpDir) noexcept;
    // 물에서 뛰어나왔다(UE JumpOutOfWater — 기본 빈).
    virtual void JumpOutOfWater(const Vec3d& wallNormal) noexcept;
    // 앞에 낮은 벽(올라설 수 있는 턱)이 있는지다(UE CheckWaterJump).
    bool CheckWaterJump(const Vec3d& checkPoint, Vec3d& wallNormal) noexcept;
    void OnPhysicsVolumeChanged(ObjectHandle newVolume) noexcept override;

    // 기본은 아무것도 하지 않는다(UE PhysCustom).
    virtual void PhysCustom(double deltaSeconds, int32 iterations) noexcept;
    virtual void OnMovementModeChanged(MovementMode previousMode,
                                       uint8 previousCustomMode) noexcept;
    // 이동을 마친 뒤 hook이다(UE OnMovementUpdated — 기본 빈).
    virtual void OnMovementUpdated(double deltaSeconds, const Vec3d& oldLocation,
                                   const Vec3d& oldVelocity) noexcept;
    virtual void PhysicsRotation(double deltaSeconds) noexcept;
    Rotator<double> GetDeltaRotation(double deltaSeconds) const noexcept;
    virtual Rotator<double>
    ComputeOrientToMovementRotation(const Rotator<double>& currentRotation, double deltaSeconds,
                                    Rotator<double>& deltaRotation) const noexcept;
    virtual bool ShouldRemainVertical() const noexcept;
    double SimulationTimeStep(double remainingSeconds, int32 iterations) const noexcept;
    void ApplyAccumulatedForces(double deltaSeconds) noexcept;
    bool HandlePendingLaunch() noexcept;
    bool ApplyRequestedMove(double deltaSeconds, double maxAccel, double maxSpeed, double friction,
                            double brakingDeceleration, Vec3d& outAcceleration,
                            double& outRequestedSpeed) noexcept;

    // --- 바닥·걷기(35.6·35.7절) ---
    void AdjustFloorHeight() noexcept;
    void SetBaseFromFloor(const FindFloorResult& floor) noexcept;
    bool FloorSweepTest(HitResult& outHit, const Vec3d& start, const Vec3d& end,
                        const CollisionShape& shape) const noexcept;
    bool ShouldComputePerchResult(const HitResult& hit, bool checkRadius) const noexcept;
    // 캐시 바닥을 써도 되는 base인지다(UE FindFloor 캐시 분기의 force 조건).
    bool CachedBaseStillBlocks() const noexcept;
    bool ComputePerchResult(double testRadius, const HitResult& hit, double maxFloorDist,
                            FindFloorResult& outPerchFloor) const noexcept;
    double PerchRadiusThreshold() const noexcept;
    double ValidPerchRadius() const noexcept;
    virtual void MoveAlongFloor(const Vec3d& velocity, double deltaSeconds,
                                StepDownResult* outStepDown) noexcept;
    Vec3d ComputeGroundMovementDelta(const Vec3d& delta, const HitResult& rampHit,
                                     bool hitFromLineTrace) const noexcept;
    void MaintainHorizontalGroundVelocity() noexcept;
    virtual bool StepUp(const Vec3d& gravityDirection, const Vec3d& delta, const HitResult& hit,
                        StepDownResult* outStepDown) noexcept;
    virtual bool CanStepUp(const HitResult& hit) const noexcept;
    bool CheckFall(const FindFloorResult& oldFloor, const HitResult& hit, const Vec3d& delta,
                   const Vec3d& oldLocation, double remainingTime, double timeTick,
                   int32 iterations, bool mustJump) noexcept;
    void StartFalling(int32 iterations, double remainingTime, double timeTick, const Vec3d& delta,
                      const Vec3d& subLocation) noexcept;
    virtual void HandleWalkingOffLedge(const Vec3d& previousFloorImpactNormal,
                                       const Vec3d& previousFloorContactNormal,
                                       const Vec3d& previousLocation, double timeDelta) noexcept;
    Vec3d GetLedgeMove(const Vec3d& oldLocation, const Vec3d& delta,
                       const FindFloorResult& oldFloor) noexcept;
    bool CheckLedgeDirection(const Vec3d& oldLocation, const Vec3d& sideStep,
                             const FindFloorResult& oldFloor) const noexcept;
    bool CanWalkOffLedges() const noexcept;
    virtual bool ShouldCatchAir(const FindFloorResult& oldFloor,
                                const FindFloorResult& newFloor) noexcept;
    void RevertMove(const Vec3d& oldLocation, ObjectHandle oldBase,
                    const Vec3d& previousBaseLocation, const FindFloorResult& oldFloor,
                    bool failMove) noexcept;
    virtual void OnCharacterStuckInGeometry(const HitResult* hit) noexcept;

    // --- 낙하(35.7절) ---
    Vec3d GetFallingLateralAcceleration(double deltaSeconds) noexcept;
    Vec3d GetAirControl(double deltaSeconds, double tickAirControl,
                        const Vec3d& fallAcceleration) noexcept;
    double BoostAirControl(double deltaSeconds, double tickAirControl,
                           const Vec3d& fallAcceleration) noexcept;
    bool ShouldLimitAirControl(double deltaSeconds, const Vec3d& fallAcceleration) const noexcept;
    Vec3d LimitAirControl(double deltaSeconds, const Vec3d& fallAcceleration, const HitResult& hit,
                          bool checkForValidLandingSpot) const noexcept;
    Vec3d NewFallVelocity(const Vec3d& initialVelocity, const Vec3d& gravity,
                          double deltaSeconds) const noexcept;
    bool ShouldCheckForValidLandingSpot(double deltaSeconds, const Vec3d& delta,
                                        const HitResult& hit) const noexcept;
    virtual void ProcessLanded(const HitResult& hit, double remainingTime,
                               int32 iterations) noexcept;
    void SetPostLandedPhysics(const HitResult& hit) noexcept;
    Vec3d HandleSlopeBoosting(const Vec3d& slideResult, const Vec3d& delta, double time,
                              const Vec3d& normal, const HitResult& hit) const noexcept;
    void NotifyJumpApex() noexcept;

    // --- 도우미 ---
    // 회피 속도로 velocity를 바꾼다(UE CalcAvoidanceVelocity — CalcVelocity 끝, 켜져 있을 때).
    // weight ≥ 1·관리자 없음·Character 아님이면 무동작, 속도가 있고 땅 위이며 capsule이 있을 때만.
    // 잠금 중이면 잠금 속도, 아니면 관리자 회피 속도(시간 인자 deltaTimeToPredict)이고 바뀌었으면
    // lockTimeAfterAvoid, 아니면 lockTimeAfterClean 동안 잠근다. 그 뒤 자료를 갱신한다.
    void CalcAvoidanceVelocity(double deltaSeconds) noexcept;
    // 회피 속도를 고친다(UE PostProcessAvoidanceVelocity — useRvoPostProcess일 때, 기본 무동작).
    virtual void PostProcessAvoidanceVelocity(Vec3d& velocity) noexcept {
        (void)velocity;
    }

    // 이번 frame에 회피 자료를 갱신하지 않았으면 갱신하고 clean 잠금을 건다(UE
    // UpdateDefaultAvoidance — Tick 끝, 이동 뒤).
    void UpdateDefaultAvoidance() noexcept;
    // 지금 속도를 duration(초) 동안 잠그고 관리자에 max weight로 알린다(UE
    // SetAvoidanceVelocityLock).
    void SetAvoidanceVelocityLock(AvoidanceManager& avoidance, double duration) noexcept;
    // 등록된 관리자다(10.13절 — 등록 전이면 갱신 대상이 있을 때 등록한다). 관리자가 없으면
    // component마다 한 번 Warning 뒤 null, 갱신 대상이 없어 등록하지 못하면 null이다(남의 id 0
    // 자료를 덮지 않는다 — UE는 id 0을 그대로 쓴다).
    AvoidanceManager* RegisteredAvoidance() noexcept;

    // 소유 Character capsule의 크기(cm — scale 적용)다. 없으면 거짓.
    bool CapsuleSize(double& radius, double& halfHeight) const noexcept;
    // capsule 질의 형상과 질의 조건(대상 채널·응답, 소유 Actor 무시)이다.
    CollisionShape PawnCapsuleShape() const noexcept;
    bool SweepCapsule(const Vec3d& start, const Vec3d& end, const Quatd& rotation,
                      const CollisionShape& shape, HitResult& outHit) const noexcept;
    bool LineTraceFloor(const Vec3d& start, const Vec3d& end, HitResult& outHit) const noexcept;
    bool HasValidData() const noexcept;
    bool IsUpdatedQueryCollisionEnabled() const noexcept;
    bool HasController() const noexcept;
    bool IsLocallyControlled() const noexcept;
    // gravityDirection_에서 변환·customGravity를 다시 만든다(SetGravityDirection·OnRegister).
    void RefreshGravityTransforms() noexcept;

    // 편집한 회피 켬을 등록에 옮긴다.
    void ApplyEditEffects(uint16 effects) noexcept override;

#if ROCKS_WITH_EDITOR_DATA
    Result<void> SettleEditedField(Guid field) noexcept override;
#endif

private:
    // settings의 값 하나를 바꾸고 알린다. 단축 setter가 쓴다.
    template <typename Value>
    void ChangeSetting(Value CharacterMovementSettings::* member, Value value) noexcept {
        CharacterMovementSettings settings = settings_;
        settings.*member = value;
        ChangeFieldNow(EditEffect::Rebuild, &CharacterMovementComponent::AssignSettings, settings);
    }

    // ChangeSetting과 같고, 쓸 수 없으면(다른 스레드, 종료한 World) 그 오류를 돌려준다. 쓴 뒤의
    // 통지 실패는 Warning이다.
    template <typename Value>
    Result<void> StoreSetting(Value CharacterMovementSettings::* member, Value value) noexcept {
        if (auto ready = CheckNotifyAccess(); !ready) {
            return ready;
        }

        ChangeSetting(member, value);
        return Result<void>::Success();
    }

    // settings의 Apply다. 회피 등록은 World를 부르므로 미룬다.
    void OnSettingsAssigned() noexcept;
    // 지금 useRvoAvoidance로 등록하거나 뺀다(SetAvoidanceEnabled의 나머지).
    void ApplyAvoidanceEnabled() noexcept;

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnSettingsAssigned", Name = "settings", Edit,
                   Category = "Character Movement (General Settings)", FlattenStruct)
    CharacterMovementSettings settings_;
    ROCKS_SETTER(AssignSettings, settings_)
    ROCKS_PROPERTY(ReadOnly, Name = "gravityDirection", DisplayOnly,
                   Category = "Character Movement: Gravity")
    Vec3d gravityDirection_ = Vec3d(0.0, 0.0, -1.0);

    // 상태(영속하지 않음 — 35.3절).
    ROCKS_NATIVE() MovementMode movementMode_ = MovementMode::None;
    ROCKS_NATIVE() uint8 customMovementMode_ = 0;
    ROCKS_NATIVE() MovementMode groundMovementMode_ = MovementMode::Walking;
    ROCKS_NATIVE() Vec3d acceleration_;
    ROCKS_NATIVE() double analogInputModifier_ = 0.0;
    ROCKS_NATIVE() FindFloorResult currentFloor_;
    ROCKS_NATIVE() Vec3d pendingImpulseToApply_;
    ROCKS_NATIVE() Vec3d pendingForceToApply_;
    ROCKS_NATIVE() Vec3d pendingLaunchVelocity_;
    ROCKS_NATIVE() Vec3d requestedVelocity_;
    ROCKS_NATIVE() bool hasRequestedVelocity_ = false;
    ROCKS_NATIVE() bool requestedMoveWithMaxSpeed_ = false;
    ROCKS_NATIVE() bool justTeleported_ = true;
    ROCKS_NATIVE() bool forceNextFloorCheck_ = true;
    ROCKS_NATIVE() bool movementInProgress_ = false;
    ROCKS_NATIVE() bool notifyApex_ = false;
    ROCKS_NATIVE() int32 numJumpApexAttempts_ = 0;
    ROCKS_NATIVE() Vec3d lastUpdateLocation_;
    ROCKS_NATIVE() Quatd lastUpdateRotation_ = Quatd::Identity();
    ROCKS_NATIVE() Vec3d lastUpdateVelocity_;
    ROCKS_NATIVE() Quatd worldToGravity_ = Quatd::Identity();
    ROCKS_NATIVE() Quatd gravityToWorld_ = Quatd::Identity();
    ROCKS_NATIVE() bool hasCustomGravity_ = false;
    ROCKS_NATIVE() ObjectHandle movementBase_;
    // base의 지난 자세(UE OldBaseLocation·OldBaseQuat)다.
    ROCKS_NATIVE() Vec3d oldBaseLocation_;
    ROCKS_NATIVE() Quatd oldBaseQuat_ = Quatd::Identity();
    ROCKS_NATIVE() bool wantsToCrouch_ = false;
    ROCKS_NATIVE() bool crouchMaintainsBaseLocation_ = false;
    ROCKS_NATIVE() bool performingJumpOff_ = false;
    // 갱신 대상의 componentOverlapBegan 구독이다(대상이 바뀌면 옮긴다).
    ROCKS_NATIVE() ObjectHandle touchSubscribedComponent_;
    ROCKS_NATIVE() DelegateHandle touchSubscription_;
    // FindWaterLine이 재사용하는 line trace hit 목록이다.
    ROCKS_NATIVE() Array<HitResult> waterLineHits_;
    // 이동 중 갱신 대상을 바꾸면 이동 끝에 적용한다(UE bDeferUpdateMoveComponent).
    ROCKS_NATIVE() bool deferUpdateMoveComponent_ = false;
    ROCKS_NATIVE() ObjectHandle deferredUpdatedComponent_;
    // 끼인 자리 탈출의 무작위 속도다(UE RandomStream — 고정 seed, 35.7절).
    ROCKS_NATIVE() RandomStream random_;
    // 반발력 대상 목록 버퍼다(겹침 목록 복사 — 힘을 주는 동안 바뀔 수 있다).
    ROCKS_NATIVE() Array<ObjectHandle> repulsionOverlaps_;
    // 웅크림 겹침 검사의 무시 Actor 목록 버퍼다(이동 무시 목록 + 소유 Actor).
    ROCKS_NATIVE() Array<ObjectHandle> capsuleQueryIgnoreActors_;
    // 이번 이동의 root motion이다(World 공간 — hasRootMotion_인 동안만 뜻이 있다).
    ROCKS_NATIVE() bool hasRootMotion_ = false;
    ROCKS_NATIVE() Vec3d rootMotionVelocity_;
    ROCKS_NATIVE() Quatd rootMotionRotation_ = Quatd::Identity();
    // 이 이동 뒤에 Tick하도록 간선을 건 컴포넌트다.
    ROCKS_NATIVE() ObjectHandle rootMotionProvider_;
    // SetBase가 건 Framework Tick 간선의 선행 목록이다(떼기용).
    ROCKS_NATIVE() Array<ObjectHandle> baseTickPrerequisites_;
    // RVO 회피 상태다(UE
    // AvoidanceUID·AvoidanceLockVelocity·AvoidanceLockTimer·bWasAvoidanceUpdated).
    ROCKS_NATIVE() int32 avoidanceUid_ = 0;
    ROCKS_NATIVE() Vec3d avoidanceLockVelocity_;
    ROCKS_NATIVE() float avoidanceLockTimer_ = 0.0f;
    ROCKS_NATIVE() bool wasAvoidanceUpdated_ = false;
    // 관리자에 지금 id로 등록되었는지·관리자 없음 Warning을 냈는지다.
    ROCKS_NATIVE() bool avoidanceRegistered_ = false;
    ROCKS_NATIVE() bool avoidanceManagerWarned_ = false;
};

} // namespace rocks

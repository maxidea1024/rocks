#pragma once

#include <Base/Compiler.h>
#include <Meta/Annotations.h>
#include <Object/Event.h>
#include <World/Movement/MovementComponent.h>
#include <World/Physics/HitResult.h>
#include <World/Movement/RotatingMovementComponent.h>

namespace rocks {

// 막는 hit 처리 결과다(UE UProjectileMovementComponent::EHandleBlockingHitResult — Docs/Design/
// EngineRuntime 34.3절).
enum class ProjectileHitHandling : uint8 {
    // bounce·미끄러짐으로 속도를 바꾸고 남은 시간을 이어 간다(HandleDeflection).
    Deflect,
    // 이 hit를 무시하고 다음 substep으로 간다.
    AdvanceNextSubstep,
    // 이번 Tick 시뮬레이션을 끝낸다.
    Abort
};

// 발사체 궤적이다(UE UProjectileMovementComponent — Docs/Design/EngineRuntime 26.5절·34.3절).
// 중력(World 중력 × scale)·homing·최대 속도·substep에 충돌 sweep·bounce·미끄러짐이 붙는다. 막는
// hit에 shouldBounce면 튀고(projectileBounced), 아니면 멈춘다(projectileStopped).
//
// 사용 예(Actor OnAwake):
//   auto shot = GetWorld().AddComponent<ProjectileMovementComponent>(Handle());
//   GetWorld().With<ProjectileMovementComponent>(shot.Value(), [](ProjectileMovementComponent& p) {
//       (void)p.SetInitialSpeed(3000.0);   // 30 m/s, root 앞쪽
//       p.SetRotationFollowsVelocity(true);
//   });
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Projectile Movement", Category = "Movement")
class ROCKS_WORLD_API ProjectileMovementComponent : public MovementComponent {
    ROCKS_GENERATED_BODY()

public:
    // UE 생성자 기본값·범위다(ProjectileMovementComponent.cpp:18–64, 헤더 ClampMin·Max).
    static constexpr double DefaultBounciness = 0.6;
    static constexpr double DefaultFriction = 0.2;
    static constexpr double DefaultBounceStopThreshold = 5.0;
    static constexpr double DefaultMaxSimulationTimeStep = 0.05;
    static constexpr double MinSimulationTimeStep = 0.0166;
    static constexpr double MaxSimulationTimeStepLimit = 0.50;
    static constexpr int32 DefaultMaxSimulationIterations = 4;
    static constexpr int32 MaxSimulationIterationsLimit = 25;
    static constexpr int32 DefaultBounceAdditionalIterations = 1;
    static constexpr int32 MaxBounceAdditionalIterations = 4;
    // 시뮬레이션 단계의 최소 시간(UE MIN_TICK_TIME 1e-6)과 회전을 속도에 맞추는 최소 속도
    // 성분(cm/s, UE FRepMovement 양자화 1)이다.
    static constexpr double MinTickTime = 1.0e-6;
    static constexpr double RotationVelocityTolerance = 1.0;
    // 충돌 판정 상수(34.3절 — UE 리터럴): 이 hit time 이하는 같은 자리 다중 hit·재적분 생략
    // (UE_KINDA_SMALL_NUMBER), 미끄러짐으로 보는 속도·법선 내적 상한(0.01), 같은 면으로 보는 법선
    // 내적 하한(UE FVector::Coincident 기본 THRESH_NORMALS_ARE_PARALLEL — cos 1°)이다.
    static constexpr double HitTimeTolerance = 1.0e-4;
    static constexpr double SlidingDotTolerance = 0.01;
    static constexpr double CoincidentNormalCosine = 0.999845;

    explicit ProjectileMovementComponent(Allocator& allocator) noexcept;

    // --- 데이터 ---

    double InitialSpeed() const noexcept {
        return initialSpeed_;
    }

    // 오류: 음수·비유한. 아래 속도·크기 setter도 같다.
    Result<void> SetInitialSpeed(double speed) noexcept;

    double MaxSpeed() const noexcept override {
        return maxSpeed_;
    }

    // 0은 제한 없음이다.
    Result<void> SetMaxSpeed(double speed) noexcept;

    bool RotationFollowsVelocity() const noexcept {
        return rotationFollowsVelocity_;
    }

    void SetRotationFollowsVelocity(bool follows) noexcept {
        ChangeField(&ProjectileMovementComponent::AssignRotationFollowsVelocity, follows);
    }

    bool RotationRemainsVertical() const noexcept {
        return rotationRemainsVertical_;
    }

    void SetRotationRemainsVertical(bool vertical) noexcept {
        ChangeField(&ProjectileMovementComponent::AssignRotationRemainsVertical, vertical);
    }

    bool InitialVelocityInLocalSpace() const noexcept {
        return initialVelocityInLocalSpace_;
    }

    void SetInitialVelocityInLocalSpace(bool local) noexcept {
        ChangeField(&ProjectileMovementComponent::AssignInitialVelocityInLocalSpace, local);
    }

    bool ForcesSubStepping() const noexcept {
        return forceSubStepping_;
    }

    void SetForceSubStepping(bool force) noexcept {
        ChangeField(&ProjectileMovementComponent::AssignForceSubStepping, force);
    }

    bool IsSimulationEnabled() const noexcept {
        return simulationEnabled_;
    }

    void SetSimulationEnabled(bool enabled) noexcept {
        ChangeField(&ProjectileMovementComponent::AssignSimulationEnabled, enabled);
    }

    // 시뮬레이션 반복 전체를 묶은 이동 갱신 범위로 감싸는지다(UE bSimulationUseScopedMovement —
    // 기본 거짓, Docs/Design/PhysicsModule 11.3.1절): 참이면 한 Tick 안 여러 이동의 transform
    // 통지·overlap·일부 hit 알림이 시뮬레이션 끝에 한 번 나온다(중요한 알림이 늦어질 수 있다).
    bool SimulationUsesScopedMovement() const noexcept {
        return simulationUseScopedMovement_;
    }

    void SetSimulationUseScopedMovement(bool scoped) noexcept {
        ChangeField(&ProjectileMovementComponent::AssignSimulationUseScopedMovement, scoped);
    }

    double ProjectileGravityScale() const noexcept {
        return projectileGravityScale_;
    }

    // 오류: 비유한.
    Result<void> SetProjectileGravityScale(double scale) noexcept;

    bool IsHomingProjectile() const noexcept {
        return homing_;
    }

    void SetHomingProjectile(bool homing) noexcept {
        ChangeField(&ProjectileMovementComponent::AssignHoming, homing);
    }

    double HomingAccelerationMagnitude() const noexcept {
        return homingAccelerationMagnitude_;
    }

    Result<void> SetHomingAccelerationMagnitude(double magnitude) noexcept;

    // homing 대상(SceneComponent, 영속하지 않음 — UE TWeakObjectPtr)이다.
    ObjectHandle HomingTargetComponent() const noexcept {
        return homingTarget_;
    }

    void SetHomingTargetComponent(ObjectHandle target) noexcept {
        homingTarget_ = target;
    }

    double MaxSimulationTimeStep() const noexcept {
        return maxSimulationTimeStep_;
    }

    // 오류: [MinSimulationTimeStep, MaxSimulationTimeStepLimit] 밖.
    Result<void> SetMaxSimulationTimeStep(double seconds) noexcept;

    int32 MaxSimulationIterations() const noexcept {
        return maxSimulationIterations_;
    }

    // 오류: [1, MaxSimulationIterationsLimit] 밖.
    Result<void> SetMaxSimulationIterations(int32 iterations) noexcept;

    // --- 충돌(34.3절) ---

    bool ShouldBounce() const noexcept {
        return shouldBounce_;
    }

    void SetShouldBounce(bool bounce) noexcept {
        ChangeField(&ProjectileMovementComponent::AssignShouldBounce, bounce);
    }

    double Bounciness() const noexcept {
        return bounciness_;
    }

    Result<void> SetBounciness(double bounciness) noexcept;

    double Friction() const noexcept {
        return friction_;
    }

    Result<void> SetFriction(double friction) noexcept;

    // 이 속도(cm/s) 아래로 튀면 멈춘다.
    double BounceVelocityStopSimulatingThreshold() const noexcept {
        return bounceVelocityStopSimulatingThreshold_;
    }

    Result<void> SetBounceVelocityStopSimulatingThreshold(double speed) noexcept;

    // 입사각으로 줄인 마찰의 하한 비율이다(bounceAngleAffectsFriction일 때).
    double MinFrictionFraction() const noexcept {
        return minFrictionFraction_;
    }

    // 오류: [0, 1] 밖·비유한.
    Result<void> SetMinFrictionFraction(double fraction) noexcept;

    bool BounceAngleAffectsFriction() const noexcept {
        return bounceAngleAffectsFriction_;
    }

    void SetBounceAngleAffectsFriction(bool affects) noexcept {
        ChangeField(&ProjectileMovementComponent::AssignBounceAngleAffectsFriction, affects);
    }

    // 이동을 sweep하는지다(끄면 겹침 갱신만 하고 벽을 지난다).
    bool SweepsCollision() const noexcept {
        return sweepCollision_;
    }

    void SetSweepCollision(bool sweep) noexcept {
        ChangeField(&ProjectileMovementComponent::AssignSweepCollision, sweep);
    }

    // 처음 몇 번의 충돌까지 반복 수를 늘려 남은 시간을 쓰는지다.
    int32 BounceAdditionalIterations() const noexcept {
        return bounceAdditionalIterations_;
    }

    // 오류: [0, MaxBounceAdditionalIterations] 밖.
    Result<void> SetBounceAdditionalIterations(int32 iterations) noexcept;

    // 지금 면을 따라 미끄러지는 중인지다(UE bIsSliding — 영속하지 않음).
    bool IsSliding() const noexcept {
        return sliding_;
    }

    // --- 동작 ---

    // 중력 Z = 기본 × projectileGravityScale(scale 0이면 0 — UE GetGravityZ)다.
    double GravityZ() const noexcept override;

    // 이번 갱신에 더할 힘(가속도, cm/s²)이다(UE AddForce·ClearPendingForce).
    void AddForce(const Vec3d& force) noexcept;
    void ClearPendingForce(bool clearImmediateForce = false) noexcept;

    // v + a·t를 최대 속도·평면 제약으로 자른다(UE ComputeVelocity).
    Vec3d ComputeVelocity(const Vec3d& initialVelocity, double deltaSeconds) const noexcept;

    // 최대 속도(> 0일 때)로 자르고 평면 제약한다(UE LimitVelocity).
    Vec3d LimitVelocity(const Vec3d& velocity) const noexcept;

    // |velocity| < bounceVelocityStopSimulatingThreshold다(UE IsVelocityUnderSimulationThreshold).
    bool IsVelocityUnderSimulationThreshold() const noexcept;

    // velocity Verlet 이동량 v0·t + (v1 − v0)·t/2다(UE ComputeMoveDelta).
    Vec3d ComputeMoveDelta(const Vec3d& initialVelocity, double deltaSeconds) const noexcept;

    // 다음 시뮬레이션 단계 시간이다(UE GetSimulationTimeStep).
    double SimulationTimeStep(double remainingSeconds, int32 iteration) const noexcept;

    // 중력·forceSubStepping·homing 대상이 있으면 참이다(UE ShouldUseSubStepping).
    bool ShouldUseSubStepping() const noexcept;

    // 대상이 없거나 컴포넌트가 꺼져 있다(UE HasStoppedSimulation).
    bool HasStoppedSimulation() const noexcept;

    // velocity·힘을 0으로, 대상 해제(Tick 꺼짐), OnProjectileStop(hit) 뒤 projectileStopped(UE
    // StopSimulating). hit는 멈춘 충돌이다(충돌 없이 멈추면 빈 HitResult).
    void StopSimulating(const HitResult& hit) noexcept;

    // KillZ·월드 경계 판정이다(UE CheckStillInWorld — Docs/Design/WorldSettings 3.4.4절). 대상·소유
    // 없음은 거짓, 경계 검사 끔은 참, 소유 Actor가 KillZ 아래면 그 FellOutOfWorld 뒤 거짓, 대상
    // 경계 밖이면 소유 Actor OutsideWorldBounds·충돌 끔·StopSimulating(빈 hit) 뒤 거짓이다. Tick
    // 시작과 막는 hit 처리 시작이 부른다. 파생이 판정을 바꿀 수 있다(UE virtual).
    virtual bool CheckStillInWorld() noexcept;

    // 막는 hit 응답이다(UE HandleImpact — 34.3절): shouldBounce면 ComputeBounceResult →
    // OnProjectileBounce·projectileBounced → LimitVelocity, 임계 아래면 멈춘다. bounce가 아니면
    // 멈춘다.
    void HandleImpact(const HitResult& hit, double timeSlice,
                      const Vec3d& moveDelta) noexcept override;

    // 투사체가 멈췄다(UE OnProjectileStop — 26.1절·34.8절). impactResult는 멈춘 충돌이다. hook
    // OnProjectileStop 바로 뒤에 발행한다.
    ROCKS_PROPERTY(Params = "impactResult") Event<const HitResult&> projectileStopped;

    // 투사체가 튀었다(UE OnProjectileBounce — 34.8절). impactVelocity는 튀기 전 속도(cm/s)다. 받는
    // 쪽이 velocity를 바꿀 수 있다(그 뒤 LimitVelocity·멈춤 판정). hook OnProjectileBounce 바로
    // 뒤에 발행한다.
    ROCKS_PROPERTY(Params = "impactResult,impactVelocity")
    Event<const HitResult&, Vec3d> projectileBounced;

protected:
    // 재생성 뒤 native handle 옮기기(ScriptRuntime 31장 32.65절 c5d2-D2 표).
    uint32 RemapRegenerationHandles(ActorRegenerationRemap remap, void* user) noexcept override;

    // 초기 속도·회전을 정한다(UE InitializeComponent — 26.5절).
    Result<void> OnAwake() noexcept override;
    void OnTick(const TickContext& context) noexcept override;

    // StopSimulating 뒤 불린다(UE OnProjectileStop delegate 자리 — 26.1절).
    virtual void OnProjectileStop(const HitResult& hit) noexcept {
        (void)hit;
    }

    // bounce 속도를 정한 뒤 불린다(UE OnProjectileBounce delegate 자리 — 34.8절).
    virtual void OnProjectileBounce(const HitResult& hit, const Vec3d& impactVelocity) noexcept {
        (void)hit;
        (void)impactVelocity;
    }

    // 막는 hit를 처리한다(UE HandleBlockingHit — 34.3절): 소유 Actor 없음·HandleImpact 뒤 정지·시작
    // 겹침이면 Abort, 아니면 subTickRemaining = timeTick × (1 − time)으로 두고 Deflect.
    virtual ProjectileHitHandling HandleBlockingHit(const HitResult& hit, double timeTick,
                                                    const Vec3d& moveDelta,
                                                    double& subTickRemaining) noexcept;

    // 튄 속도다(UE ComputeBounceResult — 34.3절): 면으로 들어가는 성분을 bounciness로 되돌리고 접선
    // 성분에 마찰을 준다.
    virtual Vec3d ComputeBounceResult(const HitResult& hit, double timeSlice,
                                      const Vec3d& moveDelta) noexcept;

    // 튄 뒤에도 면으로 들어가면 면을 따라 미끄러진다(UE HandleDeflection — 34.3절). 거짓이면
    // 멈췄다.
    virtual bool HandleDeflection(HitResult& hit, const Vec3d& oldVelocity, int32 numBounces,
                                  double& subTickRemaining) noexcept;

    // 면에 평행한 속도로 남은 시간을 간다(UE HandleSliding — 34.3절). 거짓이면 멈췄다.
    virtual bool HandleSliding(HitResult& hit, double& subTickRemaining) noexcept;

#if ROCKS_WITH_EDITOR_DATA
    Result<void> SettleEditedField(Guid field) noexcept override;
#endif

private:
    Vec3d ComputeAcceleration(const Vec3d& velocity) const noexcept;

    ROCKS_PROPERTY(ReadOnly, Notify, Name = "initialSpeed", Edit, Category = "Projectile", Min = 0,
                   Units = "CentimetersPerSecond",
                   Help = "Speed at spawn. Zero uses the velocity length.")
    double initialSpeed_ = 0.0;
    ROCKS_SETTER(AssignInitialSpeed, initialSpeed_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "maxSpeed", Edit, Category = "Projectile", Min = 0,
                   Units = "CentimetersPerSecond", Help = "Speed limit. Zero means no limit.")
    double maxSpeed_ = 0.0;
    ROCKS_SETTER(AssignMaxSpeed, maxSpeed_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "rotationFollowsVelocity", Edit,
                   Category = "Projectile", Help = "Rotate to face the direction of travel.")
    bool rotationFollowsVelocity_ = false;
    ROCKS_SETTER(AssignRotationFollowsVelocity, rotationFollowsVelocity_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "rotationRemainsVertical", Edit,
                   Category = "Projectile", EnableIf = "rotationFollowsVelocity",
                   Help = "Keep pitch at zero while following the velocity.")
    bool rotationRemainsVertical_ = false;
    ROCKS_SETTER(AssignRotationRemainsVertical, rotationRemainsVertical_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "initialVelocityInLocalSpace", Edit,
                   Category = "Projectile",
                   Help = "Treat the initial velocity as local to the component.")
    bool initialVelocityInLocalSpace_ = true;
    ROCKS_SETTER(AssignInitialVelocityInLocalSpace, initialVelocityInLocalSpace_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "forceSubStepping", Edit,
                   Category = "Projectile Simulation",
                   Help = "Always split the simulation into substeps.")
    bool forceSubStepping_ = false;
    ROCKS_SETTER(AssignForceSubStepping, forceSubStepping_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "simulationEnabled", Edit,
                   Category = "Projectile Simulation", Help = "Run the projectile simulation.")
    bool simulationEnabled_ = true;
    ROCKS_SETTER(AssignSimulationEnabled, simulationEnabled_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "simulationUseScopedMovement", Edit, Advanced,
                   Category = "Projectile Interpolation",
                   Help = "Defer transform propagation, overlap and some impact events until the "
                          "simulation update of a tick completes. Use with caution: important "
                          "events arrive later.")
    bool simulationUseScopedMovement_ = false;
    ROCKS_SETTER(AssignSimulationUseScopedMovement, simulationUseScopedMovement_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "projectileGravityScale", Edit, Category = "Projectile",
                   Help = "Scale applied to world gravity.")
    double projectileGravityScale_ = 1.0;
    ROCKS_SETTER(AssignProjectileGravityScale, projectileGravityScale_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "homing", Edit, Category = "Homing",
                   DisplayName = "Is Homing Projectile",
                   Help = "Accelerate toward the homing target.")
    bool homing_ = false;
    ROCKS_SETTER(AssignHoming, homing_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "homingAccelerationMagnitude", Edit,
                   Category = "Homing", Units = "CentimetersPerSecondSquared",
                   Help = "Acceleration toward the homing target.")
    double homingAccelerationMagnitude_ = 0.0;
    ROCKS_SETTER(AssignHomingAccelerationMagnitude, homingAccelerationMagnitude_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "maxSimulationTimeStep", Edit,
                   Category = "Projectile Simulation", Min = 0.0166, Max = 0.5, Units = "Seconds",
                   Help = "Largest time step of one substep.")
    double maxSimulationTimeStep_ = DefaultMaxSimulationTimeStep;
    ROCKS_SETTER(AssignMaxSimulationTimeStep, maxSimulationTimeStep_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "maxSimulationIterations", Edit,
                   Category = "Projectile Simulation", Min = 1, Max = 25,
                   Help = "Largest number of substeps per tick.")
    int32 maxSimulationIterations_ = DefaultMaxSimulationIterations;
    ROCKS_SETTER(AssignMaxSimulationIterations, maxSimulationIterations_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "shouldBounce", Edit, Category = "Projectile Bounces",
                   Help = "Bounce on blocking hits instead of stopping.")
    bool shouldBounce_ = false;
    ROCKS_SETTER(AssignShouldBounce, shouldBounce_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "bounciness", Edit, Category = "Projectile Bounces",
                   Min = 0, Help = "Share of velocity kept along the hit normal.")
    double bounciness_ = DefaultBounciness;
    ROCKS_SETTER(AssignBounciness, bounciness_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "friction", Edit, Category = "Projectile Bounces",
                   Min = 0, Help = "Velocity lost along the surface on bounces.")
    double friction_ = DefaultFriction;
    ROCKS_SETTER(AssignFriction, friction_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "bounceVelocityStopSimulatingThreshold", Edit,
                   Category = "Projectile Bounces", Units = "CentimetersPerSecond",
                   Help = "Speed below which bouncing stops the simulation.")
    double bounceVelocityStopSimulatingThreshold_ = DefaultBounceStopThreshold;
    ROCKS_SETTER(AssignBounceVelocityStopSimulatingThreshold,
                 bounceVelocityStopSimulatingThreshold_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "minFrictionFraction", Edit, Advanced,
                   Category = "Projectile Bounces", Min = 0, Max = 1,
                   Help = "Smallest friction applied when the bounce angle affects friction.")
    double minFrictionFraction_ = 0.0;
    ROCKS_SETTER(AssignMinFrictionFraction, minFrictionFraction_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "bounceAngleAffectsFriction", Edit,
                   Category = "Projectile Bounces",
                   Help = "Scale friction by the angle of the bounce.")
    bool bounceAngleAffectsFriction_ = false;
    ROCKS_SETTER(AssignBounceAngleAffectsFriction, bounceAngleAffectsFriction_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "sweepCollision", Edit,
                   Category = "Projectile Simulation",
                   Help = "Sweep against the world while moving.")
    bool sweepCollision_ = true;
    ROCKS_SETTER(AssignSweepCollision, sweepCollision_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "bounceAdditionalIterations", Edit,
                   Category = "Projectile Simulation", Min = 0, Max = 4,
                   Help = "Extra substeps allowed in a tick after bounces.")
    int32 bounceAdditionalIterations_ = DefaultBounceAdditionalIterations;
    ROCKS_SETTER(AssignBounceAdditionalIterations, bounceAdditionalIterations_)
    ROCKS_NATIVE() ObjectHandle homingTarget_;
    ROCKS_NATIVE() Vec3d pendingForce_;
    ROCKS_NATIVE() Vec3d pendingForceThisUpdate_;
    // 미끄러짐 상태다(UE bIsSliding·PreviousHitTime·PreviousHitNormal — 영속하지 않음).
    ROCKS_NATIVE() bool sliding_ = false;
    ROCKS_NATIVE() double previousHitTime_ = 1.0;
    ROCKS_NATIVE() Vec3d previousHitNormal_ = Vec3d(0.0, 0.0, 1.0);
};

} // namespace rocks

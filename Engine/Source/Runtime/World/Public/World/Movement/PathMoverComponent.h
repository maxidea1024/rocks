#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Meta/Annotations.h>
#include <Object/Event.h>
#include <World/Movement/MovementComponent.h>
#include <World/Physics/HitResult.h>
#include <World/Physics/TeleportMode.h>
#include <World/Movement/RotatingMovementComponent.h>

namespace rocks {

// PathMover의 끝 동작이다(UE EInterpToBehaviourType).
ROCKS_ENUM()
enum class PathMoverBehaviour : uint8 {
    // 끝에서 멈춘다.
    OneShot,
    // 끝에서 돌아와 시작에서 멈춘다.
    OneShotReverse,
    // 끝에서 시작으로 돌아가 다시 간다.
    LoopReset,
    // 끝과 시작 사이를 오간다.
    PingPong
};

// PathMover 제어점이다(UE FInterpControlPoint). 상대면 시작 위치 기준이다(cm).
ROCKS_STRUCT()
struct PathControlPoint {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Location", Units = "Centimeters",
                   DisplayName = "Position Control Point")
    Vec3d position;
    ROCKS_PROPERTY(Edit, Category = "Location",
                   Help = "Treat the position as relative to the start location.")
    bool positionIsRelative = true;
};

// 제어점 사이를 일정 시간에 선형으로 오가는 이동이다(UE UInterpToMovementComponent — 이름은
// Docs/Design/ComponentCatalog CD6, 동작은 Docs/Design/EngineRuntime 26.6절·34.4절). sweep이면 막는
// 것에 닿아 동작에 따라 멈추거나 되돌아가고, pauseOnImpact면 막힌 동안 기다렸다가(pathWaitBegan)
// 비키면 이어 간다(pathWaitEnded).
//
// 경로의 어디까지 갔는지는 복제하지 않는다. 서버가 위치를 정하는 동안(IsUpdatedMovedByServer)에는
// 옮기지 않고, 서버가 놓으면 이쪽은 그 자리를 시작으로 경로를 처음부터 간다. 이어서 움직이게 하려면
// 게임이 진행을 복제하거나 놓기 전에 멈춘다.
//
// 사용 예(Actor OnAwake):
//   auto mover = GetWorld().AddComponent<PathMoverComponent>(Handle());
//   GetWorld().With<PathMoverComponent>(mover.Value(), [](PathMoverComponent& path) noexcept {
//       (void)path.AddControlPoint(Vec3d(), true);
//       (void)path.AddControlPoint(Vec3d(0.0, 0.0, 300.0), true);   // 위로 3 m
//       (void)path.SetBehaviour(PathMoverBehaviour::PingPong);
//       return path.SetDuration(2.0f);
//   });
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Path Mover", Category = "Movement")
class ROCKS_WORLD_API PathMoverComponent : public MovementComponent {
    ROCKS_GENERATED_BODY()

public:
    // UE 생성자 기본값·범위다(InterpToMovementComponent.cpp:14–34, 헤더 ClampMin).
    static constexpr float DefaultDuration = 1.0f;
    static constexpr float MinDuration = 0.1f;
    static constexpr double DefaultMaxSimulationTimeStep = 0.05;
    static constexpr double MinSimulationTimeStep = 0.0166;
    static constexpr double MaxSimulationTimeStepLimit = 0.50;
    static constexpr int32 DefaultMaxSimulationIterations = 8;
    static constexpr int32 MaxSimulationIterationsLimit = 25;
    // 시뮬레이션 단계의 최소 시간(UE MIN_TICK_TIME 0.0002)과 끝 반사 재시도 상한(2)이다.
    static constexpr double MinTickTime = 0.0002;
    static constexpr int32 MaxBounces = 2;

    explicit PathMoverComponent(Allocator& allocator) noexcept;

    // --- 제어점 ---

    Span<const PathControlPoint> ControlPoints() const noexcept {
        return controlPoints_.View();
    }

    // 오류: 비유한 위치, 할당 실패(UE AddControlPointPosition).
    Result<void> AddControlPoint(const Vec3d& position, bool positionIsRelative = true) noexcept;

    // 멈추고 제어점을 비운다(UE ResetControlPoints).
    void ResetControlPoints() noexcept;

    // 제어점 캐시를 만들고 대상을 점 0으로 옮긴다(UE FinaliseControlPoints — OnStart가 부른다, 이미
    // 했으면 아무것도 하지 않는다).
    void FinaliseControlPoints() noexcept;

    // --- 설정 ---

    float Duration() const noexcept {
        return duration_;
    }

    // 오류: MinDuration 미만·비유한. 시간 배율은 다음 FinaliseControlPoints부터다(UE와 같다).
    Result<void> SetDuration(float seconds) noexcept;

    PathMoverBehaviour Behaviour() const noexcept {
        return behaviour_;
    }

    // 오류: 범위 밖 enum.
    Result<void> SetBehaviour(PathMoverBehaviour behaviour) noexcept;

    float SpeedMultiplier() const noexcept {
        return speedMultiplier_;
    }

    // 0 이하는 곱하지 않는다(UE와 같다). 오류: 비유한.
    Result<void> SetSpeedMultiplier(float multiplier) noexcept;

    bool ForcesSubStepping() const noexcept {
        return forceSubStepping_;
    }

    void SetForceSubStepping(bool force) noexcept {
        ChangeField(&PathMoverComponent::AssignForceSubStepping, force);
    }

    double MaxSimulationTimeStep() const noexcept {
        return maxSimulationTimeStep_;
    }

    Result<void> SetMaxSimulationTimeStep(double seconds) noexcept;

    int32 MaxSimulationIterations() const noexcept {
        return maxSimulationIterations_;
    }

    Result<void> SetMaxSimulationIterations(int32 iterations) noexcept;

    // 막히면 기다리는지다(거짓이면 동작에 따라 멈춤·반전·처음으로).
    bool PausesOnImpact() const noexcept {
        return pauseOnImpact_;
    }

    void SetPauseOnImpact(bool pause) noexcept {
        ChangeField(&PathMoverComponent::AssignPauseOnImpact, pause);
    }

    // 이동을 sweep하는지다(끄면 겹침 갱신만 하고 지난다).
    bool Sweeps() const noexcept {
        return sweep_;
    }

    void SetSweep(bool sweep) noexcept {
        ChangeField(&PathMoverComponent::AssignSweep, sweep);
    }

    // 대상 body를 옮기는 방식이다(UE TeleportType — 기본 None).
    TeleportMode TeleportType() const noexcept {
        return teleportType_;
    }

    // 오류: 범위 밖 enum.
    Result<void> SetTeleportType(TeleportMode mode) noexcept;

    // KillZ·월드 경계 검사를 할지다(UE bCheckIfStillInWorld — CheckStillInWorld가 쓴다).
    bool ChecksIfStillInWorld() const noexcept {
        return checkIfStillInWorld_;
    }

    void SetCheckIfStillInWorld(bool check) noexcept {
        ChangeField(&PathMoverComponent::AssignCheckIfStillInWorld, check);
    }

    // --- 상태 ---

    // 경로 위 시간 비율 [0, 1]이다.
    float CurrentTime() const noexcept {
        return currentTime_;
    }

    // 1(정방향) 또는 −1이다.
    float CurrentDirection() const noexcept {
        return currentDirection_;
    }

    bool IsStopped() const noexcept {
        return stopped_;
    }

    // pauseOnImpact로 막혀 기다리는 중인지다(UE bIsWaiting).
    bool IsWaiting() const noexcept {
        return waiting_;
    }

    // 처음부터 다시 간다(UE RestartMovement — direction 1이 정방향).
    void RestartMovement(float initialDirection = 1.0f) noexcept;

    // 멈추고 OnPathStop(빈 hit, 지금 시간)·pathStopped를 낸다(UE StopMovementImmediately). 대상은
    // 그대로 둔다.
    void StopMovementImmediately() noexcept override;

    // 대상을 풀고(Tick 꺼짐) velocity 0, OnPathStop(hit, 지금 시간)·pathStopped를 낸다(UE
    // StopSimulating).
    void StopSimulating(const HitResult& hit) noexcept;

    // KillZ·월드 경계 판정이다(UE CheckStillInWorld — Docs/Design/WorldSettings 3.4.4절). 발사체와
    // 같고, checkIfStillInWorld가 거짓이면 경계 검사 켬·소유 확인 뒤 참이다. 대상 경계 밖이면
    // StopSimulating(빈 hit)이다. Tick 시작과 벽 충돌 처리 시작이 부른다. 파생이 판정을 바꿀 수
    // 있다(UE virtual).
    virtual bool CheckStillInWorld() noexcept;

    // 막는 hit 응답이다(UE HandleImpact — 34.4절): pauseOnImpact면 대기 시작, 아니면 OneShot 정지,
    // OneShotReverse는 돌아오는 중이면 정지·아니면 반전, LoopReset은 처음으로, PingPong은 반전.
    void HandleImpact(const HitResult& hit, double timeSlice,
                      const Vec3d& moveDelta) noexcept override;

    // UE delegate다(26.1절·34.8절 — OnInterpToReverse·OnInterpToStop·OnResetDelegate·
    // OnWaitBeginDelegate·OnWaitEndDelegate). 같은 자리의 hook 바로 뒤에 발행한다. impactResult는
    // 그 일을 낸 이동 결과(끝 도달은 그 이동의 hit, 방향 반전의 끝 도달과 StopMovementImmediately는
    // 빈 HitResult), time은 경로 시간 [0, 1]이다.
    ROCKS_PROPERTY(Params = "impactResult,time") Event<const HitResult&, float> pathReversed;
    ROCKS_PROPERTY(Params = "impactResult,time") Event<const HitResult&, float> pathStopped;
    ROCKS_PROPERTY(Params = "impactResult,time") Event<const HitResult&, float> pathReset;
    ROCKS_PROPERTY(Params = "impactResult,time") Event<const HitResult&, float> pathWaitBegan;
    ROCKS_PROPERTY(Params = "impactResult,time") Event<const HitResult&, float> pathWaitEnded;

    // 시간 t의 위치까지의 이동량이다(UE ComputeMoveDelta — 점은 지금 월드 회전으로 돌린다).
    Vec3d ComputeMoveDelta(float time) const noexcept;

protected:
    void OnStart() noexcept override;
    void OnTick(const TickContext& context) noexcept override;

    // UE delegate 자리다(26.1절·34.8절): 방향 반전·정지·처음으로 되돌림·대기 시작·대기 끝.
    virtual void OnPathReverse(const HitResult& hit, float time) noexcept {
        (void)hit;
        (void)time;
    }

    virtual void OnPathStop(const HitResult& hit, float time) noexcept {
        (void)hit;
        (void)time;
    }

    virtual void OnPathReset(const HitResult& hit, float time) noexcept {
        (void)hit;
        (void)time;
    }

    virtual void OnPathWaitBegin(const HitResult& hit, float time) noexcept {
        (void)hit;
        (void)time;
    }

    virtual void OnPathWaitEnd(const HitResult& hit, float time) noexcept {
        (void)hit;
        (void)time;
    }

#if ROCKS_WITH_EDITOR_DATA
    Result<void> SettleEditedField(Guid field) noexcept override;
#endif

private:
    // 구간 길이는 대상 위치를 읽으므로 다음 Tick에 다시 잰다(UE PostEditChangeProperty →
    // UpdateControlPoints).
    void OnControlPointsAssigned() noexcept {
        controlPointsEdited_ = true;
    }

    // hook을 부르고 같은 이벤트를 낸다(World 장부 밖이면 이벤트 없음).
    void NotifyPathReverse(const HitResult& hit, float time) noexcept;
    void NotifyPathStop(const HitResult& hit, float time) noexcept;
    void NotifyPathReset(const HitResult& hit, float time) noexcept;
    void NotifyPathWaitBegin(const HitResult& hit, float time) noexcept;
    void NotifyPathWaitEnd(const HitResult& hit, float time) noexcept;

    // 방향을 뒤집고 반전을 알린다(UE ReverseDirection).
    void ReverseDirection(const HitResult& hit, float time) noexcept;

    // 점별 캐시다(UE FInterpControlPoint의 StartTime·DistanceToNext·Percentage).
    struct Segment {
        float startTime = 0.0f;
        double distanceToNext = 0.0;
        float percentage = 0.0f;
    };

    void UpdateControlPoints() noexcept;
    // 서버가 옮기다 놓은 대상이 있는 자리에서 경로를 잇는다.
    void ContinueFromHere() noexcept;
    // 지금 자리에서 가장 가까운 경로 위 점의 시간이다. 같으면 앞의 것이다.
    float NearestPathTime() const noexcept;
    // 구간 index의 두 끝의 월드 위치다. 마지막 점이면 둘이 같다.
    void SegmentEnds(usize index, Vec3d& begin, Vec3d& end) const noexcept;
    float CalculateNewTime(float timeNow, float delta, const HitResult& hit, bool& stopped,
                           float& timeRemainder) noexcept;
    double SimulationTimeStep(double remainingSeconds, int32 iteration) const noexcept;

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnControlPointsAssigned", Name = "controlPoints",
                   Edit, Category = "Control", Help = "Points the component moves through.")
    Array<PathControlPoint> controlPoints_;
    ROCKS_SETTER(AssignControlPoints, controlPoints_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "duration", Edit, Category = "Control", Min = 0.1,
                   Units = "Seconds", Help = "Time to move through all control points.")
    float duration_ = DefaultDuration;
    ROCKS_SETTER(AssignDuration, duration_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "behaviour", Edit, Category = "Behaviour",
                   DisplayName = "Behaviour Type", Help = "What happens at the end of the path.")
    PathMoverBehaviour behaviour_ = PathMoverBehaviour::OneShot;
    ROCKS_SETTER(AssignBehaviour, behaviour_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "pauseOnImpact", Edit, Category = "Behaviour",
                   Help = "Pause when hitting something.")
    bool pauseOnImpact_ = false;
    ROCKS_SETTER(AssignPauseOnImpact, pauseOnImpact_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "sweep", Edit, Category = "Behaviour",
                   Help = "Sweep when moving.")
    bool sweep_ = true;
    ROCKS_SETTER(AssignSweep, sweep_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "teleportType", Edit, Category = "Behaviour",
                   Help = "Teleport mode used when moving.")
    TeleportMode teleportType_ = TeleportMode::None;
    ROCKS_SETTER(AssignTeleportType, teleportType_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "checkIfStillInWorld", Edit, Category = "Behaviour",
                   Help = "Stop when the component leaves the world bounds.")
    bool checkIfStillInWorld_ = true;
    ROCKS_SETTER(AssignCheckIfStillInWorld, checkIfStillInWorld_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "forceSubStepping", Edit, Category = "Simulation",
                   Help = "Always split the movement into substeps.")
    bool forceSubStepping_ = false;
    ROCKS_SETTER(AssignForceSubStepping, forceSubStepping_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "maxSimulationTimeStep", Edit, Category = "Simulation",
                   Min = 0.0166, Max = 0.5, Units = "Seconds",
                   Help = "Largest time step of one substep.")
    double maxSimulationTimeStep_ = DefaultMaxSimulationTimeStep;
    ROCKS_SETTER(AssignMaxSimulationTimeStep, maxSimulationTimeStep_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "maxSimulationIterations", Edit,
                   Category = "Simulation", Min = 1, Max = 25,
                   Help = "Largest number of substeps per tick.")
    int32 maxSimulationIterations_ = DefaultMaxSimulationIterations;
    ROCKS_SETTER(AssignMaxSimulationIterations, maxSimulationIterations_)
    ROCKS_PROPERTY(ReadOnly, Name = "speedMultiplier") float speedMultiplier_ = 0.0f;
    ROCKS_NATIVE() Array<Segment> segments_;
    ROCKS_NATIVE() Vec3d startLocation_;
    ROCKS_NATIVE() double totalDistance_ = 0.0;
    ROCKS_NATIVE() float currentTime_ = 0.0f;
    ROCKS_NATIVE() float timeMultiplier_ = 1.0f;
    ROCKS_NATIVE() float currentDirection_ = 1.0f;
    ROCKS_NATIVE() bool stopped_ = false;
    ROCKS_NATIVE() bool waiting_ = false;
    ROCKS_NATIVE() bool pointsFinalized_ = false;
    // 편집한 점이 다음 Tick의 구간 계산을 기다린다.
    ROCKS_NATIVE() bool controlPointsEdited_ = false;
    // 서버가 대상을 옮기는 동안 경로를 따라가지 못했다.
    ROCKS_NATIVE() bool heldByServer_ = false;
};

} // namespace rocks

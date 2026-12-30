#include <Base/Compiler.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <World/Component.generated.h>
#include <World/Movement/MovementComponent.generated.h>
#include <World/Movement/PathMoverComponent.generated.h>
#include <World/Movement/PathMoverComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>

// PathMoverComponent다(UE UInterpToMovementComponent — Docs/Design/EngineRuntime 26.6절 D4, 34.4절
// CM12 충돌·대기).
namespace rocks {

namespace {

Result<void> InvalidPathValue() noexcept {
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

} // namespace

PathMoverComponent::PathMoverComponent(Allocator& allocator) noexcept
    : MovementComponent(allocator), pathReversed(allocator), pathStopped(allocator),
      pathReset(allocator), pathWaitBegan(allocator), pathWaitEnded(allocator),
      controlPoints_(allocator), segments_(allocator) {
    // UE InterpToMovementComponent.cpp:21 — 물리 볼륨 추적을 대상에 걸지 않는다.
    SetAutoRegisterPhysicsVolumeUpdates(false);
}

Result<void> PathMoverComponent::AddControlPoint(const Vec3d& position,
                                                 bool positionIsRelative) noexcept {
    if (!math::IsFinite(position.x) || !math::IsFinite(position.y) || !math::IsFinite(position.z)) {
        return InvalidPathValue();
    }

    PathControlPoint point;
    point.position = position;
    point.positionIsRelative = positionIsRelative;
    return controlPoints_.TryPushBack(point);
}

void PathMoverComponent::ResetControlPoints() noexcept {
    // UE ResetControlPoints(InterpToMovementComponent.cpp:543).
    stopped_ = true;
    controlPoints_.Clear();
    segments_.Clear();
    pointsFinalized_ = false;
}

Result<void> PathMoverComponent::SetDuration(float seconds) noexcept {
    if (!math::IsFinite(seconds) || seconds < MinDuration) {
        return InvalidPathValue();
    }

    return AssignDuration(seconds);
}

Result<void> PathMoverComponent::SetBehaviour(PathMoverBehaviour behaviour) noexcept {
    if (static_cast<uint8>(behaviour) > static_cast<uint8>(PathMoverBehaviour::PingPong)) {
        return InvalidPathValue();
    }

    return AssignBehaviour(behaviour);
}

Result<void> PathMoverComponent::SetTeleportType(TeleportMode mode) noexcept {
    if (static_cast<uint8>(mode) > static_cast<uint8>(TeleportMode::ResetPhysics)) {
        return InvalidPathValue();
    }

    return AssignTeleportType(mode);
}

Result<void> PathMoverComponent::SetSpeedMultiplier(float multiplier) noexcept {
    if (!math::IsFinite(multiplier)) {
        return InvalidPathValue();
    }

    speedMultiplier_ = multiplier;
    return Result<void>::Success();
}

Result<void> PathMoverComponent::SetMaxSimulationTimeStep(double seconds) noexcept {
    if (!math::IsFinite(seconds) || seconds < MinSimulationTimeStep ||
        seconds > MaxSimulationTimeStepLimit) {
        return InvalidPathValue();
    }

    return AssignMaxSimulationTimeStep(seconds);
}

Result<void> PathMoverComponent::SetMaxSimulationIterations(int32 iterations) noexcept {
    if (iterations < 1 || iterations > MaxSimulationIterationsLimit) {
        return InvalidPathValue();
    }

    return AssignMaxSimulationIterations(iterations);
}

void PathMoverComponent::RestartMovement(float initialDirection) noexcept {
    // UE RestartMovement(:575). 대기도 푼다(UE는 남긴다 — 34.10절).
    currentDirection_ = initialDirection;
    currentTime_ = 0.0f;
    stopped_ = false;
    waiting_ = false;
}

void PathMoverComponent::NotifyPathReverse(const HitResult& hit, float time) noexcept {
    OnPathReverse(hit, time);
    if (HasWorld()) {
        World& world = GetWorld();
        pathReversed.Broadcast({world.Objects(), world.Access(), Handle()}, hit, time);
    }
}

void PathMoverComponent::NotifyPathStop(const HitResult& hit, float time) noexcept {
    OnPathStop(hit, time);
    if (HasWorld()) {
        World& world = GetWorld();
        pathStopped.Broadcast({world.Objects(), world.Access(), Handle()}, hit, time);
    }
}

void PathMoverComponent::NotifyPathReset(const HitResult& hit, float time) noexcept {
    OnPathReset(hit, time);
    if (HasWorld()) {
        World& world = GetWorld();
        pathReset.Broadcast({world.Objects(), world.Access(), Handle()}, hit, time);
    }
}

void PathMoverComponent::NotifyPathWaitBegin(const HitResult& hit, float time) noexcept {
    OnPathWaitBegin(hit, time);
    if (HasWorld()) {
        World& world = GetWorld();
        pathWaitBegan.Broadcast({world.Objects(), world.Access(), Handle()}, hit, time);
    }
}

void PathMoverComponent::NotifyPathWaitEnd(const HitResult& hit, float time) noexcept {
    OnPathWaitEnd(hit, time);
    if (HasWorld()) {
        World& world = GetWorld();
        pathWaitEnded.Broadcast({world.Objects(), world.Access(), Handle()}, hit, time);
    }
}

void PathMoverComponent::ReverseDirection(const HitResult& hit, float time) noexcept {
    // UE ReverseDirection(:525): 알린 뒤 뒤집는다.
    NotifyPathReverse(hit, time);
    currentDirection_ = -currentDirection_;
}

void PathMoverComponent::StopMovementImmediately() noexcept {
    // UE StopMovementImmediately(:36): 정지 + 정지 hook(빈 hit), 그다음 velocity 0. 대상은 둔다.
    stopped_ = true;
    NotifyPathStop(HitResult{}, currentTime_);
    MovementComponent::StopMovementImmediately();
}

void PathMoverComponent::StopSimulating(const HitResult& hit) noexcept {
    // UE StopSimulating(:297): 대상 해제(Tick 꺼짐) → velocity 0 → 정지 알림. 대기도 푼다.
    (void)SetUpdatedComponent({});
    velocity_ = Vec3d();
    waiting_ = false;
    NotifyPathStop(hit, currentTime_);
}

bool PathMoverComponent::CheckStillInWorld() noexcept {
    // UE CheckStillInWorld(InterpToMovementComponent.cpp:366–413).
    switch (UpdatedInWorld(checkIfStillInWorld_)) {
    case UpdatedWorldPresence::Inside:
        return true;
    case UpdatedWorldPresence::OutsideBounds:
        StopSimulating(HitResult{});
        return false;
    case UpdatedWorldPresence::Gone:
    case UpdatedWorldPresence::FellOut:
        break;
    }

    return false;
}

void PathMoverComponent::HandleImpact(const HitResult& hit, double, const Vec3d&) noexcept {
    // UE HandleImpact(:321). 이벤트 time은 경로 시간이고 OneShot 정지는 한 번 알린다(ERD84).
    if (pauseOnImpact_) {
        if (!waiting_) {
            NotifyPathWaitBegin(hit, currentTime_);
            waiting_ = true;
        }

        return;
    }

    // 같은 이동에서 끝 도달이 이미 멈췄거나 처음으로 보냈으면 다시 알리지 않는다(UE는 두 번 —
    // 34.10절).
    const bool alreadyStopped = stopped_;
    switch (behaviour_) {
    case PathMoverBehaviour::OneShot:
        stopped_ = true;
        if (alreadyStopped) {
            (void)SetUpdatedComponent({});
            velocity_ = Vec3d();
            return;
        }

        StopSimulating(hit);
        return;
    case PathMoverBehaviour::OneShotReverse:
        if (currentDirection_ < 0.0f || alreadyStopped) {
            stopped_ = true;
            if (alreadyStopped) {
                (void)SetUpdatedComponent({});
                velocity_ = Vec3d();
                return;
            }

            StopSimulating(hit);
            return;
        }

        ReverseDirection(hit, currentTime_);
        return;
    case PathMoverBehaviour::LoopReset:
        if (currentTime_ != 0.0f) {
            currentTime_ = 0.0f;
            NotifyPathReset(hit, currentTime_);
        }

        return;
    case PathMoverBehaviour::PingPong:
    default:
        ReverseDirection(hit, currentTime_);
        return;
    }
}

void PathMoverComponent::UpdateControlPoints() noexcept {
    // UE UpdateControlPoints(true)(:475–523): 거리는 회전 없이(상대 점은 지금 위치를 더해) 재고,
    // 거리 비율로 시간 몫을 나눈다. 길이 0인 중간 구간은 몫 0(UE는 초기화하지 않는다)이다.
    const usize count = controlPoints_.Size();
    segments_.Clear();
    if (count == 0 || !segments_.TryReserve(count)) {
        return;
    }

    const Vec3d base = UpdatedLocation();
    totalDistance_ = 0.0;
    Vec3d current = controlPoints_[0].position;
    if (controlPoints_[0].positionIsRelative) {
        current = current + base;
    }

    for (usize index = 0; index < count; ++index) {
        Segment segment;
        if (index + 1 < count) {
            Vec3d next = controlPoints_[index + 1].position;
            if (controlPoints_[index + 1].positionIsRelative) {
                next = next + base;
            }

            segment.distanceToNext = (next - current).Length();
            totalDistance_ += segment.distanceToNext;
            current = next;
        } else {
            segment.distanceToNext = 0.0;
            segment.percentage = 1.0f;
            segment.startTime = 1.0f;
        }

        (void)segments_.TryPushBack(segment);
    }

    float percent = 0.0f;
    for (Segment& segment : segments_) {
        segment.startTime = percent;
        if (segment.distanceToNext != 0.0) {
            segment.percentage = static_cast<float>(segment.distanceToNext / totalDistance_);
            percent += segment.percentage;
        }
    }
}

void PathMoverComponent::FinaliseControlPoints() noexcept {
    // UE FinaliseControlPoints(:550).
    if (UpdatedComponent().IsNull() || pointsFinalized_) {
        return;
    }

    startLocation_ = UpdatedLocation();
    // 로드 값이 SetDuration 하한을 거치지 않았을 수 있다(0으로 나누지 않게 하한을 건다).
    timeMultiplier_ = 1.0f / math::Max(duration_, MinDuration);
    if (controlPoints_.IsEmpty()) {
        return;
    }

    UpdateControlPoints();
    pointsFinalized_ = true;
    if (IsUpdatedMovedByServer()) {
        heldByServer_ = true;
        return; // 이미 경로 어딘가에 있다. 자리는 서버가 정한다
    }

    // 대상을 점 0에 맞춘다(UE는 평면 제약 없이 MoveComponent).
    const Vec3d delta = ComputeMoveDelta(0.0f);
    const Vec3d location = UpdatedLocation() + delta;
    const Quatd rotation = UpdatedRotation();
    (void)GetWorld().With<SceneComponent>(UpdatedComponent(), [&](SceneComponent& scene) noexcept {
        return scene.SetWorldLocationAndRotation(location, rotation);
    });
}

void PathMoverComponent::ContinueFromHere() noexcept {
    // 서버가 경로의 어디까지 왔는지와 방향은 복제하지 않는다. 상대 점은 지금 자리를 처음으로 보고,
    // 절대 점은 가장 가까운 점부터 처음 방향으로 간다.
    heldByServer_ = false;
    if (controlPoints_.IsEmpty()) {
        return;
    }

    startLocation_ = UpdatedLocation();
    timeMultiplier_ = 1.0f / math::Max(duration_, MinDuration);
    UpdateControlPoints();
    pointsFinalized_ = true;
    currentTime_ = NearestPathTime();
    currentDirection_ = 1.0f;
    waiting_ = false;
}

float PathMoverComponent::NearestPathTime() const noexcept {
    const Vec3d location = UpdatedLocation();
    float best = 0.0f;
    double nearest = platform::PlatformMath::Infinity<double>();
    for (usize index = 0; index + 1 < segments_.Size(); ++index) {
        Vec3d begin;
        Vec3d end;
        SegmentEnds(index, begin, end);
        const Vec3d along = end - begin;
        const double lengthSquared = along.LengthSquared();
        const double alpha =
            lengthSquared > 0.0
                ? math::Clamp(Dot(location - begin, along) / lengthSquared, 0.0, 1.0)
                : 0.0;
        const double distance = (begin + along * alpha - location).LengthSquared();
        if (distance < nearest) {
            nearest = distance;
            const Segment& segment = segments_[index];
            best = segment.startTime + segment.percentage * static_cast<float>(alpha);
        }
    }

    return math::Clamp(best, 0.0f, 1.0f);
}

void PathMoverComponent::SegmentEnds(usize index, Vec3d& begin, Vec3d& end) const noexcept {
    const Quatd rotation = UpdatedRotation();
    const usize nextIndex = index + 1 < controlPoints_.Size() ? index + 1 : index;
    const PathControlPoint& from = controlPoints_[index];
    const PathControlPoint& to = controlPoints_[nextIndex];
    begin =
        rotation.RotateVector(from.position) + (from.positionIsRelative ? startLocation_ : Vec3d());
    end = rotation.RotateVector(to.position) + (to.positionIsRelative ? startLocation_ : Vec3d());
}

void PathMoverComponent::OnStart() noexcept {
    MovementComponent::OnStart();
    FinaliseControlPoints();
}

Vec3d PathMoverComponent::ComputeMoveDelta(float time) const noexcept {
    // UE ComputeMoveDelta(:248–295).
    const usize count = segments_.Size();
    usize current = count;
    if (count != 0 && time >= 1.0f) {
        current = count - 1;
    } else {
        float accumulated = 0.0f;
        for (usize index = 0; index < count; ++index) {
            const float next = accumulated + segments_[index].percentage;
            if (time < next) {
                current = index;
                break;
            }

            accumulated = next;
        }
    }

    Vec3d newPosition;
    if (current < count && current < controlPoints_.Size()) {
        const Segment& segment = segments_[current];
        const float alpha = (time - segment.startTime) / segment.percentage;
        Vec3d begin;
        Vec3d end;
        SegmentEnds(current, begin, end);
        newPosition = begin + (end - begin) * static_cast<double>(alpha);
    }

    const Vec3d currentPosition = UpdatedLocation();
    return currentPosition == newPosition ? Vec3d() : newPosition - currentPosition;
}

float PathMoverComponent::CalculateNewTime(float timeNow, float delta, const HitResult& hit,
                                           bool& stopped, float& timeRemainder) noexcept {
    // UE CalculateNewTime(:190–246): 정지·처음으로는 이 이동의 hit, 반전은 빈 hit(UE DummyHit).
    timeRemainder = 0.0f;
    stopped = false;
    float newTime = timeNow + delta * timeMultiplier_ * currentDirection_;
    if (newTime >= 1.0f) {
        timeRemainder = newTime - 1.0f;
        if (behaviour_ == PathMoverBehaviour::OneShot) {
            newTime = 1.0f;
            stopped = true;
            NotifyPathStop(hit, newTime);
        } else if (behaviour_ == PathMoverBehaviour::LoopReset) {
            newTime = 0.0f;
            NotifyPathReset(hit, newTime);
        } else {
            newTime = 1.0f;
            ReverseDirection(HitResult{}, newTime);
        }
    } else if (newTime < 0.0f) {
        timeRemainder = -newTime;
        if (behaviour_ == PathMoverBehaviour::OneShotReverse) {
            newTime = 0.0f;
            stopped = true;
            NotifyPathStop(hit, newTime);
        } else if (behaviour_ == PathMoverBehaviour::PingPong) {
            newTime = 0.0f;
            ReverseDirection(HitResult{}, newTime);
        }
    }

    return newTime;
}

double PathMoverComponent::SimulationTimeStep(double remainingSeconds,
                                              int32 iteration) const noexcept {
    // UE GetSimulationTimeStep(:423) — 하한 MIN_TICK_TIME.
    if (remainingSeconds > maxSimulationTimeStep_ && iteration < maxSimulationIterations_) {
        remainingSeconds = math::Min(maxSimulationTimeStep_, remainingSeconds * 0.5);
    }

    return math::Max(MinTickTime, remainingSeconds);
}

void PathMoverComponent::OnTick(const TickContext& context) noexcept {
    // UE TickComponent(:47–188).
    MovementComponent::OnTick(context);
    if (UpdatedComponent().IsNull() || ShouldSkipUpdate()) {
        heldByServer_ = heldByServer_ || IsUpdatedMovedByServer();
        return;
    }

    if (heldByServer_) {
        ContinueFromHere();
    }

    // 소유 Actor가 없거나 월드 밖이거나 물리가 대상을 움직이면 끝이다(UE ActorOwner·
    // CheckStillInWorld·IsSimulatingPhysics — :58).
    if (UpdatedOwner().IsNull() || !CheckStillInWorld() || IsUpdatedSimulatingPhysics() ||
        stopped_ || controlPoints_.IsEmpty()) {
        return;
    }

    if (controlPointsEdited_) {
        controlPointsEdited_ = false;
        if (pointsFinalized_) {
            UpdateControlPoints();
        } else {
            FinaliseControlPoints();
        }
    }

    double remaining = context.deltaSeconds;
    if (speedMultiplier_ > 0.0f) {
        remaining *= static_cast<double>(speedMultiplier_);
    }

    int32 bounces = 0;
    int32 iterations = 0;
    HitResult hit;
    while (remaining >= MinTickTime && iterations < maxSimulationIterations_ &&
           !UpdatedComponent().IsNull() && IsEnabled()) {
        ++iterations;
        const double step =
            forceSubStepping_ ? SimulationTimeStep(remaining, iterations) : remaining;
        remaining -= step;
        const float target = math::Clamp(currentTime_ + static_cast<float>(step) * timeMultiplier_ *
                                                            currentDirection_,
                                         0.0f, 1.0f);
        const Vec3d delta = ComputeMoveDelta(target);
        velocity_ = delta * (1.0 / step);
        const Quatd rotation = UpdatedRotation();
        hit = HitResult{};
        if (!pauseOnImpact_ && behaviour_ != PathMoverBehaviour::OneShot) {
            // 되돌아갈 수 있으면 박힌 데서 빠져나와도 된다.
            (void)SafeMoveUpdatedComponent(delta, rotation, sweep_, hit, teleportType_);
        } else {
            // 멈추거나 기다릴 것이면 시작 겹침도 막는 hit다.
            MoveOptions options;
            options.neverIgnoreBlockingOverlaps = true;
            options.teleport = teleportType_;
            (void)MoveUpdatedComponentWith(delta, rotation, sweep_, &hit, options);
        }

        // trigger가 파괴·정지시켰으면 끝이다.
        if (UpdatedComponent().IsNull() || !IsEnabled() || UpdatedOwner().IsNull()) {
            return;
        }

        float alphaRemainder = 0.0f;
        if (!waiting_) {
            // hit까지 쓴 시간만큼 경로 시간을 나아간다(대기 중에는 멈춰 있다).
            currentTime_ = CalculateNewTime(currentTime_, static_cast<float>(step * hit.time), hit,
                                            stopped_, alphaRemainder);
        }

        // 막히지 않고 움직였으면 대기가 끝났다(UE는 hit.time ≠ 0 — 막힌 채 float 오차로 조금
        // 움직여도 끝나 대기 시작·끝이 매 프레임 번갈아 난다, 34.10절).
        if (!hit.blockingHit && waiting_) {
            NotifyPathWaitEnd(hit, currentTime_);
            waiting_ = false;
        }

        double subTickRemaining = 0.0;
        if (!hit.blockingHit) {
            if (stopped_) {
                velocity_ = Vec3d();
                break;
            }

            // 끝을 지나친 몫은 반사처럼 반대 방향으로 더 간다.
            if (alphaRemainder != 0.0f) {
                ++bounces;
                subTickRemaining = static_cast<double>(alphaRemainder * duration_);
            }
        } else {
            // UE HandleHitWall(:304): 월드 밖이거나 소유가 사라졌거나 응답이 대상을 풀었으면
            // 끝이다.
            if (!CheckStillInWorld() || UpdatedOwner().IsNull()) {
                break;
            }

            HandleImpact(hit, step, delta);
            if (UpdatedComponent().IsNull() || UpdatedOwner().IsNull()) {
                break;
            }

            ++bounces;
            subTickRemaining = step * (1.0 - hit.time);
        }

        // 처음 몇 번의 반사는 시간과 반복을 더 준다.
        if (bounces <= MaxBounces && subTickRemaining >= MinTickTime) {
            remaining += subTickRemaining;
            --iterations;
        }
    }

    UpdateComponentVelocity();
}

#if ROCKS_WITH_EDITOR_DATA
Result<void> PathMoverComponent::SettleEditedField(Guid field) noexcept {
    using Type = GeneratedType<PathMoverComponent>;
    if (field == Type::NotifyId<&PathMoverComponent::duration_>()) {
        return AssignDuration(math::Max(duration_, MinDuration));
    }

    if (field == Type::NotifyId<&PathMoverComponent::maxSimulationTimeStep_>()) {
        return AssignMaxSimulationTimeStep(
            math::Clamp(maxSimulationTimeStep_, MinSimulationTimeStep, MaxSimulationTimeStepLimit));
    }

    if (field == Type::NotifyId<&PathMoverComponent::maxSimulationIterations_>()) {
        return AssignMaxSimulationIterations(
            math::Clamp(maxSimulationIterations_, 1, MaxSimulationIterationsLimit));
    }

    return MovementComponent::SettleEditedField(field);
}
#endif

} // namespace rocks

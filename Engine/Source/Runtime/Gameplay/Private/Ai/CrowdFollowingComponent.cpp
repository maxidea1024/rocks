#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Gameplay/Ai/CrowdFollowingComponent.generated.h>
#include <Gameplay/Ai/CrowdFollowingComponent.h>
#include <Gameplay/Ai/PathFollowingComponent.generated.h>
#include <Gameplay/GameplayTypes.h>
#include <Object/Interface.h>
#include <Platform/Fatal.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/ComponentValueChecks.h>
#include <World/Movement/MovementComponent.generated.h>
#include <World/Movement/NavMovementComponent.generated.h>
#include <World/Movement/NavMovementComponent.h>
#include <World/Movement/PathFollowingAgentComponent.generated.h>
#include <World/Navigation/IRvoAvoidance.generated.h>
#include <World/Navigation/IRvoAvoidance.h>
#include <World/Navigation/NavCrowd.h>
#include <World/Navigation/NavigationSystem.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>

// crowd 따라가기 컴포넌트다(UE UCrowdFollowingComponent — Docs/Design/EngineRuntime 42.5절,
// AIModule/Private/Navigation/CrowdFollowingComponent.cpp 약어 CFC).
namespace rocks {

namespace {

bool CrowdFollowingFiniteNonNegative(float value) noexcept {
    return math::IsFinite(value) && value >= 0.0f;
}

// 수평 방향 단위 벡터다(UE GetSafeNormal2D — 정규화할 수 없으면 0).
Vec3d CrowdFollowingSafeNormal2D(const Vec3d& value) noexcept {
    return component_checks::SafeNormal(Vec3d(value.x, value.y, 0.0));
}

// movement의 IRvoAvoidance로 function을 부른다. 이동이 그 접점이 아니면 거짓이다.
template <class Function>
bool WithCrowdAvoidance(World& world, ObjectHandle movement, Function&& function) noexcept {
    if (movement.IsNull()) {
        return false;
    }

    auto borrow = world.Resolve<Object>(movement);
    if (!borrow) {
        return false;
    }

    auto cast = ObjectCast<IRvoAvoidance>(borrow.Value());
    if (!cast || cast.Value() == nullptr) {
        return false;
    }

    function(*cast.Value());
    return true;
}

} // namespace

// --- crowd 회피 그룹 ---

uint32 CrowdFollowingComponent::CrowdAvoidanceGroup() const noexcept {
    return AvoidanceGroup();
}

uint32 CrowdFollowingComponent::CrowdGroupsToAvoid() const noexcept {
    return GroupsToAvoid();
}

uint32 CrowdFollowingComponent::CrowdGroupsToIgnore() const noexcept {
    return GroupsToIgnore();
}

// --- 등록 ---

CrowdFollowingComponent::CrowdFollowingComponent(Allocator& allocator) noexcept
    : PathFollowingComponent(allocator) {
}

CrowdFollowingComponent::~CrowdFollowingComponent() noexcept {
    // 등록은 OnUnregister·Cleanup이 풀었어야 한다(소멸자는 World를 부르지 않는다 — Component 계약).
    if (IsCrowdRegistered()) {
        // 다음 crowd Tick이 풀린 주소의 hook을 부르게 된다(계약 위반).
        platform::Fatal("CrowdFollowingComponent destroyed while its crowd agent is still "
                        "registered; OnUnregister or Cleanup must unregister it first");
    }
}

void CrowdFollowingComponent::OnUnregister() noexcept {
    // UE BeginDestroy → Cleanup.
    UnregisterCrowdAgent();
    crowdInitialized_ = false;
    PathFollowingComponent::OnUnregister();
}

void CrowdFollowingComponent::Initialize() noexcept {
    // UE Initialize(CFC:468). 등록 전 navigation 초기화 대기(OnNavigationInitDone)는 없다 — World
    // subsystem은 BeginPlay 전에 초기화된다(차이 14).
    PathFollowingComponent::Initialize();
    crowdInitialized_ = true;
    RefreshCrowdRegistration();
}

void CrowdFollowingComponent::Cleanup() noexcept {
    // UE Cleanup(CFC:493). 필드(원하는 상태)는 그대로다(차이 22). 기반의 Cleanup이 부르는 Reset이
    // 등록을 다시 맞추지 않게 먼저 뺀다.
    UnregisterCrowdAgent();
    crowdInitialized_ = false;
    PathFollowingComponent::Cleanup();
}

NavCrowd* CrowdFollowingComponent::CurrentCrowd() const noexcept {
    if (!HasWorld()) {
        return nullptr;
    }

    NavigationSystem* const navigation = GetWorld().GetNavigationSystem();
    return navigation != nullptr ? navigation->Crowd() : nullptr;
}

void CrowdFollowingComponent::RegisterCrowdAgent() noexcept {
    // UE RegisterCrowdAgent(CFC:1115).
    if (IsCrowdRegistered()) {
        return;
    }

    crowdRejected_ = false;
    NavCrowd* const crowd = CurrentCrowd();
    if (crowd == nullptr) {
        WarnCrowdUnavailable();
        return;
    }

    // 등록 안에서 OnCrowdRejected가 올 수 있다(crowdRejected_ 표지 — 등록은 남는다).
    const NavCrowdAgentId id = crowd->RegisterAgent(*this);
    if (id == InvalidNavCrowdAgentId) {
        // 원인(할당 실패 등)은 crowd가 남겼다.
        WarnCrowdUnavailable();
        return;
    }

    crowdAgentId_ = id;
}

void CrowdFollowingComponent::UnregisterCrowdAgent() noexcept {
    if (!IsCrowdRegistered()) {
        return;
    }

    if (NavCrowd* const crowd = CurrentCrowd()) {
        (void)crowd->UnregisterAgent(crowdAgentId_);
    }

    crowdAgentId_ = InvalidNavCrowdAgentId;
    crowdRejected_ = false;
}

void CrowdFollowingComponent::WarnCrowdUnavailable() noexcept {
    // UE는 Log 뒤 Disabled다(차이 15 — 게임 World에서 crowd를 빠뜨린 것은 설정 문제, ERD147).
    if (crowdUnavailableWarned_ || !HasWorld()) {
        return;
    }

    const WorldKind kind = GetWorld().Kind();
    if (kind != WorldKind::Game && kind != WorldKind::Tryout) {
        return;
    }

    crowdUnavailableWarned_ = true;
    Log::Warning(LogGameplay,
                 "CrowdFollowingComponent #{Slot} found no navigation crowd; crowd simulation is "
                 "disabled",
                 Handle().slot);
}

bool CrowdFollowingComponent::IsCrowdHookIgnored() const noexcept {
    // 파괴 요청 뒤(정리 단계 OnUnregister 전) crowd hook은 이동을 몰지 않는다.
    return !HasWorld() || GetWorld().IsPendingDestroy(Handle());
}

CrowdSimulationState CrowdFollowingComponent::EffectiveSimulationState() const noexcept {
    if (crowdState_ == CrowdSimulationState::Disabled || !IsCrowdRegistered() || crowdRejected_) {
        return CrowdSimulationState::Disabled;
    }

    return crowdState_;
}

Result<void> CrowdFollowingComponent::SetCrowdSimulationState(CrowdSimulationState state) noexcept {
    // UE SetCrowdSimulationState(CFC:423).
    if (state == simulationState_ && (!crowdInitialized_ || state == crowdState_)) {
        return Result<void>::Success();
    }

    if (Status() != PathFollowingStatus::Idle) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    ChangeFieldNow(EditEffect::Rebuild, &CrowdFollowingComponent::AssignSimulationState, state);
    RefreshCrowdRegistration();
    return Result<void>::Success();
}

void CrowdFollowingComponent::RefreshCrowdRegistration() noexcept {
    if (!crowdInitialized_) {
        return;
    }

    crowdState_ = simulationState_;
    const bool registered = IsCrowdRegistered();
    const bool needsRegistration = crowdState_ != CrowdSimulationState::Disabled;
    if (needsRegistration && !registered) {
        RegisterCrowdAgent();
    } else if (!needsRegistration && registered) {
        UnregisterCrowdAgent();
    } else if (needsRegistration) {
        // Enabled ↔ ObstacleOnly — 매개변수(갱신 표지)만 바뀐다.
        UpdateCrowdAgentParams();
    }
}

void CrowdFollowingComponent::ApplyEditEffects(uint16 effects) noexcept {
    PathFollowingComponent::ApplyEditEffects(effects);
    if ((effects & EditEffectBit(EditEffect::Rebuild)) == 0) {
        return;
    }

    if (crowdInitialized_ && Status() != PathFollowingStatus::Idle) {
        // 움직이는 동안에는 등록을 바꾸지 않는다. undo로 바뀐 상태는 이동이 끝나면 Reset이
        // 넣는다(편집은 CanEditField가 막는다).
        UpdateCrowdAgentParams();
        return;
    }

    RefreshCrowdRegistration();
}

void CrowdFollowingComponent::UpdateCrowdAgentParams() const noexcept {
    // UE UpdateCrowdAgentParams(CFC:322).
    if (!IsCrowdRegistered()) {
        return;
    }

    if (NavCrowd* const crowd = CurrentCrowd()) {
        (void)crowd->UpdateAgentParams(crowdAgentId_);
    }
}

// --- 설정 ---

Result<void> CrowdFollowingComponent::ApplyCrowdSetting(
    Result<void> (CrowdFollowingComponent::*assign)(float) noexcept, float current, float value,
    bool updateAgent) noexcept {
    // UE는 검사하지 않는다(차이 16 — 잘못된 값이 crowd 등록 거부로 늦게 드러난다).
    if (!CrowdFollowingFiniteNonNegative(value)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ApplyCrowdSetting<float>(assign, current, value, updateAgent);
    return Result<void>::Success();
}

void CrowdFollowingComponent::OnCrowdFieldAssigned() noexcept {
    DeferEditEffect(EditEffect::Rebuild);
}

void CrowdFollowingComponent::SetCrowdAnticipateTurns(bool enable, bool updateAgent) noexcept {
    ApplyCrowdSetting(&CrowdFollowingComponent::AssignAnticipateTurns, anticipateTurns_, enable,
                      updateAgent);
}

void CrowdFollowingComponent::SetCrowdObstacleAvoidance(bool enable, bool updateAgent) noexcept {
    ApplyCrowdSetting(&CrowdFollowingComponent::AssignObstacleAvoidance, obstacleAvoidance_, enable,
                      updateAgent);
}

void CrowdFollowingComponent::SetCrowdSeparation(bool enable, bool updateAgent) noexcept {
    ApplyCrowdSetting(&CrowdFollowingComponent::AssignSeparation, separation_, enable, updateAgent);
}

void CrowdFollowingComponent::SetCrowdOptimizeVisibility(bool enable, bool updateAgent) noexcept {
    ApplyCrowdSetting(&CrowdFollowingComponent::AssignOptimizeVisibility, optimizeVisibility_,
                      enable, updateAgent);
}

void CrowdFollowingComponent::SetCrowdOptimizeTopology(bool enable, bool updateAgent) noexcept {
    ApplyCrowdSetting(&CrowdFollowingComponent::AssignOptimizeTopology, optimizeTopology_, enable,
                      updateAgent);
}

void CrowdFollowingComponent::SetCrowdSlowdownAtGoal(bool enable, bool updateAgent) noexcept {
    ApplyCrowdSetting(&CrowdFollowingComponent::AssignSlowdownAtGoal, slowdownAtGoal_, enable,
                      updateAgent);
}

void CrowdFollowingComponent::SetCrowdAvoidanceQuality(NavCrowdAvoidanceQuality quality,
                                                       bool updateAgent) noexcept {
    ApplyCrowdSetting(&CrowdFollowingComponent::AssignAvoidanceQuality, avoidanceQuality_, quality,
                      updateAgent);
}

Result<void> CrowdFollowingComponent::SetCrowdSeparationWeight(float weight,
                                                               bool updateAgent) noexcept {
    return ApplyCrowdSetting(&CrowdFollowingComponent::AssignSeparationWeight, separationWeight_,
                             weight, updateAgent);
}

Result<void> CrowdFollowingComponent::SetCrowdCollisionQueryRange(float range,
                                                                  bool updateAgent) noexcept {
    return ApplyCrowdSetting(&CrowdFollowingComponent::AssignCollisionQueryRange,
                             collisionQueryRange_, range, updateAgent);
}

Result<void> CrowdFollowingComponent::SetCrowdPathOptimizationRange(float range,
                                                                    bool updateAgent) noexcept {
    return ApplyCrowdSetting(&CrowdFollowingComponent::AssignPathOptimizationRange,
                             pathOptimizationRange_, range, updateAgent);
}

Result<void> CrowdFollowingComponent::SetCrowdAvoidanceRangeMultiplier(float multiplier,
                                                                       bool updateAgent) noexcept {
    return ApplyCrowdSetting(&CrowdFollowingComponent::AssignAvoidanceRangeMultiplier,
                             avoidanceRangeMultiplier_, multiplier, updateAgent);
}

void CrowdFollowingComponent::SetAvoidanceGroup(uint32 groupFlags, bool updateAgent) noexcept {
    // UE SetAvoidanceGroup(CFC:259).
    bool changed = false;
    if (HasWorld()) {
        (void)WithCrowdAvoidance(GetWorld(), NavMovement(), [&](IRvoAvoidance& avoidance) noexcept {
            if (avoidance.AvoidanceGroupMask() != groupFlags) {
                avoidance.SetAvoidanceGroupMask(groupFlags);
                changed = true;
            }
        });
    }

    if (changed && updateAgent) {
        UpdateCrowdAgentParams();
    }
}

void CrowdFollowingComponent::SetGroupsToAvoid(uint32 groupFlags, bool updateAgent) noexcept {
    bool changed = false;
    if (HasWorld()) {
        (void)WithCrowdAvoidance(GetWorld(), NavMovement(), [&](IRvoAvoidance& avoidance) noexcept {
            if (avoidance.GroupsToAvoidMask() != groupFlags) {
                avoidance.SetGroupsToAvoidMask(groupFlags);
                changed = true;
            }
        });
    }

    if (changed && updateAgent) {
        UpdateCrowdAgentParams();
    }
}

void CrowdFollowingComponent::SetGroupsToIgnore(uint32 groupFlags, bool updateAgent) noexcept {
    bool changed = false;
    if (HasWorld()) {
        (void)WithCrowdAvoidance(GetWorld(), NavMovement(), [&](IRvoAvoidance& avoidance) noexcept {
            if (avoidance.GroupsToIgnoreMask() != groupFlags) {
                avoidance.SetGroupsToIgnoreMask(groupFlags);
                changed = true;
            }
        });
    }

    if (changed && updateAgent) {
        UpdateCrowdAgentParams();
    }
}

uint32 CrowdFollowingComponent::AvoidanceGroup() const noexcept {
    // UE GetAvoidanceGroup(CFC:298) — 이동이 IRvoAvoidance가 아니면 0.
    uint32 bits = 0;
    if (HasWorld()) {
        (void)WithCrowdAvoidance(GetWorld(), NavMovement(), [&](IRvoAvoidance& avoidance) noexcept {
            bits = avoidance.AvoidanceGroupMask();
        });
    }

    return bits;
}

uint32 CrowdFollowingComponent::GroupsToAvoid() const noexcept {
    uint32 bits = 0;
    if (HasWorld()) {
        (void)WithCrowdAvoidance(GetWorld(), NavMovement(), [&](IRvoAvoidance& avoidance) noexcept {
            bits = avoidance.GroupsToAvoidMask();
        });
    }

    return bits;
}

uint32 CrowdFollowingComponent::GroupsToIgnore() const noexcept {
    uint32 bits = 0;
    if (HasWorld()) {
        (void)WithCrowdAvoidance(GetWorld(), NavMovement(), [&](IRvoAvoidance& avoidance) noexcept {
            bits = avoidance.GroupsToIgnoreMask();
        });
    }

    return bits;
}

void CrowdFollowingComponent::SuspendCrowdSteering(bool suspend) noexcept {
    // UE SuspendCrowdSteering(CFC:313).
    if (suspendCrowdSteering_ != suspend) {
        suspendCrowdSteering_ = suspend;
        UpdateCrowdAgentParams();
    }
}

// --- crowd agent hook ---

Vec3d CrowdFollowingComponent::CrowdLocation() const noexcept {
    // UE GetCrowdAgentLocation(CFC:50).
    const Optional<Vec3d> feet = AgentFeetLocation();
    return feet.HasValue() ? feet.Value() : Vec3d();
}

Vec3d CrowdFollowingComponent::CrowdVelocity() const noexcept {
    // UE GetCrowdAgentVelocity(CFC:55).
    if (NavMovement().IsNull() || !HasWorld()) {
        return Vec3d();
    }

    auto velocity = GetWorld().With<NavMovementComponent>(
        NavMovement(), [](NavMovementComponent& movement) noexcept { return movement.Velocity(); });
    if (!velocity) {
        return Vec3d();
    }

    const double scale = Status() == PathFollowingStatus::Moving ? 1.0 : CrowdIdleVelocityScale;
    return velocity.Value() * scale;
}

void CrowdFollowingComponent::CrowdCollision(float& radius, float& halfHeight) const noexcept {
    // UE GetCrowdAgentCollisions(CFC:62) — 이동 대상이 없으면 값을 바꾸지 않는다.
    if (NavMovement().IsNull() || !HasWorld()) {
        return;
    }

    World& world = GetWorld();
    auto updated = world.With<NavMovementComponent>(
        NavMovement(),
        [](NavMovementComponent& movement) noexcept { return movement.UpdatedComponent(); });
    if (!updated || updated.Value().IsNull()) {
        return;
    }

    (void)world.With<SceneComponent>(updated.Value(), [&](SceneComponent& scene) noexcept {
        double cylinderRadius = 0.0;
        double cylinderHalfHeight = 0.0;
        scene.CalcBoundingCylinder(cylinderRadius, cylinderHalfHeight);
        radius = static_cast<float>(cylinderRadius);
        halfHeight = static_cast<float>(cylinderHalfHeight);
    });
}

float CrowdFollowingComponent::CrowdMaxSpeed() const noexcept {
    // UE GetCrowdAgentMaxSpeed(CFC:73).
    if (NavMovement().IsNull() || !HasWorld()) {
        return 0.0f;
    }

    auto speed = GetWorld().With<NavMovementComponent>(
        NavMovement(),
        [](NavMovementComponent& movement) noexcept { return movement.MaxSpeedForNavMovement(); });
    return speed ? static_cast<float>(speed.Value()) : 0.0f;
}

NavCrowdAgentParams CrowdFollowingComponent::CrowdParams() const noexcept {
    // UE UCrowdManager::GetAgentParams(CrowdManager.cpp:749–767). 등록 전이면 원하는 상태로 만든다.
    const CrowdSimulationState state = IsCrowdRegistered() ? crowdState_ : simulationState_;
    NavCrowdAgentParams params;
    params.simulation = state == CrowdSimulationState::ObstacleOnly
                            ? NavCrowdSimulation::ObstacleOnly
                            : NavCrowdSimulation::Enabled;
    params.avoidanceQuality = avoidanceQuality_;
    params.collisionQueryRange = collisionQueryRange_;
    params.pathOptimizationRange = pathOptimizationRange_;
    params.separationWeight = separationWeight_;
    params.avoidanceRangeMultiplier = avoidanceRangeMultiplier_;
    if (state == CrowdSimulationState::Enabled) {
        // 조향 넷은 멈춤이면 뺀다(UE Is…Active). 가시 최적화·목표 감속은 멈춤과 무관하다.
        const bool steering = !suspendCrowdSteering_;
        NavCrowdUpdateFlags flags = NavCrowdUpdateFlags::None;
        if (anticipateTurns_ && steering) {
            flags = flags | NavCrowdUpdateFlags::AnticipateTurns;
        }

        if (obstacleAvoidance_ && steering) {
            flags = flags | NavCrowdUpdateFlags::ObstacleAvoidance;
        }

        if (separation_ && steering) {
            flags = flags | NavCrowdUpdateFlags::Separation;
        }

        if (optimizeVisibility_) {
            flags = flags | NavCrowdUpdateFlags::OptimizeVisibility;
        }

        if (optimizeTopology_ && steering) {
            flags = flags | NavCrowdUpdateFlags::OptimizeTopology;
        }

        if (slowdownAtGoal_) {
            flags = flags | NavCrowdUpdateFlags::SlowdownAtGoal;
        }

        params.updateFlags = flags;
    }

    return params;
}

bool CrowdFollowingComponent::CrowdTrackMovingGoal(Vec3d& goal) const noexcept {
    // UE ShouldTrackMovingGoal(CFC:361) — 목표 위치는 경로 추종이 견주는 위치와 같다(39.4절).
    if (!IsCrowdSimulationEnabled() || !finalPathPart_ || updateDirectMoveVelocity_ ||
        !HasValidPath() || HasPartialPath() || MoveGoal().IsNull()) {
        return false;
    }

    const Optional<Vec3d> observed = GoalObservedLocation();
    if (!observed.HasValue()) {
        return false;
    }

    goal = observed.Value();
    return true;
}

void CrowdFollowingComponent::OnCrowdMovingGoalUpdated(const Vec3d& goal) noexcept {
    // UE UpdateDestinationForMovingGoal(CFC:382).
    if (HasValidPath()) {
        SetCurrentTargetLocation(goal);
    }
}

bool CrowdFollowingComponent::IsMovementFalling() const noexcept {
    if (NavMovement().IsNull() || !HasWorld()) {
        return false;
    }

    auto falling = GetWorld().With<NavMovementComponent>(
        NavMovement(),
        [](NavMovementComponent& movement) noexcept { return movement.IsFalling(); });
    return falling && falling.Value();
}

Vec3d CrowdFollowingComponent::DirectMoveTarget() const noexcept {
    // UE: DestinationActor가 있으면 그 Actor 위치, 아니면 지금 목적지.
    const ObjectHandle goal = MoveGoal();
    if (!goal.IsNull() && HasWorld() && !GetWorld().IsPendingDestroy(goal)) {
        auto location = GetWorld().With<Actor>(
            goal, [](Actor& actor) noexcept { return actor.ActorLocation(); });
        if (location) {
            return location.Value();
        }
    }

    const Optional<Vec3d>& destination = CurrentTargetLocation();
    return destination.HasValue() ? destination.Value() : CrowdLocation();
}

void CrowdFollowingComponent::UpdateCachedDirections(const Vec3d& velocity, const Vec3d& nextCorner,
                                                     bool traversingLink) noexcept {
    // UE UpdateCachedDirections(CFC:332).
    const Vec3d agent = CrowdLocation();
    const Vec3d toCorner = nextCorner - agent;
    if (toCorner.LengthSquared() > CrowdDirectionMinDistance * CrowdDirectionMinDistance) {
        SetCurrentDirection(component_checks::SafeNormal(toCorner));
    }

    traversingLink_ = traversingLink;
    if (IsMovementFalling()) {
        return;
    }

    if (updateDirectMoveVelocity_) {
        crowdMoveDirection_ = component_checks::SafeNormal(DirectMoveTarget() - agent);
    } else if ((rotateToVelocity_ || traversingLink) &&
               velocity.LengthSquared() > CrowdVelocitySquaredTolerance) {
        crowdMoveDirection_ = component_checks::SafeNormal(velocity);
    } else {
        crowdMoveDirection_ = CurrentDirection();
    }
}

void CrowdFollowingComponent::ApplyCrowdVelocity(const Vec3d& velocity, const Vec3d& nextCorner,
                                                 bool traversingLink, bool nearEndOfPath) noexcept {
    // UE ApplyCrowdAgentVelocity(CFC:387).
    canCheckMovingTooFar_ = !traversingLink && nearEndOfPath;
    if (!IsCrowdSimulationEnabled() || Status() != PathFollowingStatus::Moving ||
        NavMovement().IsNull() || IsCrowdHookIgnored()) {
        return;
    }

    if (!affectFallingVelocity_ && IsMovementFalling()) {
        return;
    }

    UpdateCachedDirections(velocity, nextCorner, traversingLink);
    // 최대 속력은 이동을 빌리기 전에 읽는다(같은 이동을 겹쳐 빌리지 않는다).
    const double maxSpeed = static_cast<double>(CrowdMaxSpeed());
    (void)GetWorld().With<NavMovementComponent>(
        NavMovement(), [&](NavMovementComponent& movement) noexcept {
            if (movement.UseAccelerationForPathFollowing()) {
                // 최대 속력 ≤ 0이면 입력 0이다(UE는 0으로 나눈다 — 42.5.4절).
                const double speed = velocity.Length();
                Vec3d input;
                if (maxSpeed > 0.0 && speed > math::SmallNumber<double>) {
                    input = velocity / speed * math::Clamp(speed / maxSpeed, 0.0, 1.0);
                }

                movement.RequestPathMove(input);
            } else {
                movement.RequestDirectMove(velocity, false);
            }
        });
}

void CrowdFollowingComponent::ApplyCrowdPosition(const Vec3d& position) noexcept {
    // UE ApplyCrowdAgentPosition(CFC:418) — 기본은 아무것도 하지 않는다.
    (void)position;
}

void CrowdFollowingComponent::OnCrowdPolyChanged(NavPolyRef newPoly, NavPolyRef previousPoly,
                                                 int32 corridorCount) noexcept {
    // UE OnNavNodeChanged(CFC:1076).
    (void)previousPoly;
    if (!IsCrowdSimulationEnabled() || Status() == PathFollowingStatus::Idle ||
        IsCrowdHookIgnored()) {
        return;
    }

    if (const NavPath* path = Path()) {
        const int64 count = static_cast<int64>(path->corridor.Size());
        for (int64 index = lastPathPolyIndex_ < 0 ? 0 : lastPathPolyIndex_; index < count;
             ++index) {
            if (path->corridor[static_cast<usize>(index)] == newPoly) {
                lastPathPolyIndex_ = index;
                break;
            }
        }
    }

    // UE ShouldSwitchPathPart — 남은 통로가 둘 이하면 다음 조각이다.
    if (corridorCount <= 2 && !finalPathPart_) {
        SwitchToNextPathPart();
    }
}

bool CrowdFollowingComponent::OnCrowdCustomLinkStarted(ObjectHandle link,
                                                       const Vec3d& end) noexcept {
    // UE CrowdManager UpdateAgentPaths의 StartUsingCustomLink(AiRuntime 10장).
    if (!IsCrowdSimulationEnabled() || Status() == PathFollowingStatus::Idle ||
        IsCrowdHookIgnored()) {
        return false;
    }

    StartUsingCustomLink(link, end);
    return !link.IsNull() && CurrentCustomLink() == link;
}

void CrowdFollowingComponent::OnCrowdReset() noexcept {
    // crowd가 다시 만들어져 이 agent를 넣었다(ND39) — 이동 중이면 지금 조각을 다시 건다.
    crowdRejected_ = false;
    if (!IsCrowdSimulationEnabled() || Status() == PathFollowingStatus::Idle || !HasValidPath() ||
        IsCrowdHookIgnored()) {
        return;
    }

    const PathFollowingStatus status = Status();
    SetMoveSegment(pathStartIndex_);
    if (status == PathFollowingStatus::Paused && Status() == PathFollowingStatus::Paused) {
        if (NavCrowd* const crowd = CurrentCrowd()) {
            (void)crowd->PauseAgent(crowdAgentId_);
        }
    }
}

void CrowdFollowingComponent::OnCrowdRejected() noexcept {
    // crowd가 받지 못했다(원인 Warning은 crowd가 남겼다) — 실효 Disabled. 진행 중 이동은 끝낸다:
    // crowd 질의 경로는 string pulling을 생략해 점이 시작·끝 둘뿐이라 부모 경로 추종으로 넘기면
    // 통로를 무시하고 직선으로 걷는다(42.20절 H-1 — UE에는 거부가 없다).
    // 끝내기(게임 hook)는 crowd Tick 밖 — 다음 경로 추종 Tick에서 한다(42.20절 L-b).
    crowdRejected_ = true;
    if (Status() != PathFollowingStatus::Idle && !IsCrowdHookIgnored()) {
        rejectedMovePending_ = true;
    }
}

// --- 경로 추종 재정의 ---

void CrowdFollowingComponent::AbortMove(ObjectHandle instigator, uint16 flags, AiRequestId id,
                                        PathFollowingVelocityMode velocityMode) noexcept {
    // UE AbortMove(CFC:519).
    if (IsCrowdSimulationEnabled() && Status() != PathFollowingStatus::Idle &&
        id.IsEquivalent(CurrentRequestId())) {
        if (NavCrowd* const crowd = CurrentCrowd()) {
            (void)crowd->ClearAgentMoveTarget(crowdAgentId_);
        }
    }

    PathFollowingComponent::AbortMove(instigator, flags, id, velocityMode);
}

void CrowdFollowingComponent::PauseMove(AiRequestId id,
                                        PathFollowingVelocityMode velocityMode) noexcept {
    // UE PauseMove(CFC:533).
    if (IsCrowdSimulationEnabled() && Status() != PathFollowingStatus::Paused &&
        id.IsEquivalent(CurrentRequestId())) {
        if (NavCrowd* const crowd = CurrentCrowd()) {
            (void)crowd->PauseAgent(crowdAgentId_);
        }
    }

    PathFollowingComponent::PauseMove(id, velocityMode);
}

void CrowdFollowingComponent::ResumeMove(AiRequestId id) noexcept {
    // UE ResumeMove(CFC:547) — 다시 계획은 멈춘 뒤 움직였을 때만(UE HasMovedDuringPause).
    if (IsCrowdSimulationEnabled() && Status() == PathFollowingStatus::Paused &&
        id.IsEquivalent(CurrentRequestId())) {
        if (NavCrowd* const crowd = CurrentCrowd()) {
            const bool replan =
                replanOnResume_ && PathFollowingComponent::ShouldCheckPathOnResume();
            (void)crowd->ResumeAgent(crowdAgentId_, replan);
        }

        // 속도 갱신 전까지 focus(회전)를 바꾸지 않게 방향을 비운다.
        crowdMoveDirection_ = Vec3d();
    }

    PathFollowingComponent::ResumeMove(id);
}

bool CrowdFollowingComponent::IsOnPath() const noexcept {
    // UE IsOnPath(CFC:677) — 회피로 통로를 벗어날 수 있다.
    return IsCrowdSimulationEnabled() ? true : PathFollowingComponent::IsOnPath();
}

bool CrowdFollowingComponent::ShouldCheckPathOnResume() const noexcept {
    // UE ShouldCheckPathOnResume(CFC:661) — 재개 때 조각을 다시 걸지 않는다.
    return IsCrowdSimulationEnabled() ? false : PathFollowingComponent::ShouldCheckPathOnResume();
}

bool CrowdFollowingComponent::IsFollowingNavLink() const noexcept {
    // UE IsFollowingNavLink(CFC:579).
    return IsCrowdSimulationEnabled() ? traversingLink_
                                      : PathFollowingComponent::IsFollowingNavLink();
}

void CrowdFollowingComponent::OnPathfindingQuery(NavPathQuery& query) noexcept {
    // UE OnPathfindingQuery(CFC:650) — 점 최적화가 조각 나누기를 방해한다.
    PathFollowingComponent::OnPathfindingQuery(query);
    // 이동이 시작될 때 crowd에서 빠질 상태면 점 최적화가 필요하다(점만 따라 걷는다).
    if (IsCrowdSimulationEnabled() && simulationState_ == CrowdSimulationState::Enabled) {
        query.skipStringPulling = true;
    }
}

void CrowdFollowingComponent::OnLanded() noexcept {
    // UE OnLanded(CFC:600) — 착지 프레임은 돌아설 수 있어 넘어감을 보지 않는다.
    PathFollowingComponent::OnLanded();
    canCheckMovingTooFar_ = false;
    if (IsCrowdSimulationEnabled()) {
        if (NavCrowd* const crowd = CurrentCrowd()) {
            (void)crowd->UpdateAgentState(crowdAgentId_);
        }
    }
}

void CrowdFollowingComponent::FinishUsingCustomLink(ObjectHandle link) noexcept {
    // UE FinishUsingCustomLink(CFC:616).
    const bool hadCustomLink = !CurrentCustomLink().IsNull();
    PathFollowingComponent::FinishUsingCustomLink(link);
    if (IsCrowdSimulationEnabled() && hadCustomLink && CurrentCustomLink().IsNull()) {
        if (NavCrowd* const crowd = CurrentCrowd()) {
            (void)crowd->OnAgentFinishedCustomLink(crowdAgentId_);
        }
    }
}

void CrowdFollowingComponent::OnPathFinished(const PathFollowingResult& result) noexcept {
    // UE OnPathFinished(CFC:633).
    if (IsCrowdSimulationEnabled()) {
        if (NavCrowd* const crowd = CurrentCrowd()) {
            (void)crowd->ClearAgentMoveTarget(crowdAgentId_);
        }
    }

    PathFollowingComponent::OnPathFinished(result);
}

void CrowdFollowingComponent::OnPathUpdated() noexcept {
    // UE OnPathUpdated(CFC:644). Initialize 없이 받은 이동은 crowd 밖이다 — 재생성된 컴포넌트를
    // 소유 코드가 다시 Initialize하지 않은 경우 등(41.2절), 컴포넌트마다 한 번 알린다.
    if (!crowdInitialized_ && simulationState_ != CrowdSimulationState::Disabled &&
        !uninitializedMoveWarned_) {
        uninitializedMoveWarned_ = true;
        Log::Warning(LogGameplay,
                     "CrowdFollowingComponent #{Slot} moves before Initialize; crowd simulation "
                     "is off until Initialize",
                     Handle().slot);
    }

    PathFollowingComponent::OnPathUpdated();
    pathStartIndex_ = 0;
    lastPathPolyIndex_ = 0;
}

void CrowdFollowingComponent::Reset() noexcept {
    // UE Reset(CFC:566).
    PathFollowingComponent::Reset();
    rejectedMovePending_ = false;
    pathStartIndex_ = 0;
    lastPathPolyIndex_ = 0;
    finalPathPart_ = false;
    canCheckMovingTooFar_ = true;
    checkMovementAngle_ = false;
    updateDirectMoveVelocity_ = false;
    traversingLink_ = false;
    // 움직이는 동안 undo로 바뀐 상태를 이제 넣는다.
    if (simulationState_ != crowdState_) {
        RefreshCrowdRegistration();
    }
}

int64 CrowdFollowingComponent::DetermineStartingPathPoint(
    const NavPath* considered) const noexcept {
    // UE DetermineStartingPathPoint(CFC:689) — null은 다음 조각(SwitchToNextPathPart)이다.
    if (!IsCrowdSimulationEnabled()) {
        return PathFollowingComponent::DetermineStartingPathPoint(considered);
    }

    return considered == nullptr && Path() != nullptr ? lastPathPolyIndex_ : pathStartIndex_;
}

void CrowdFollowingComponent::SwitchToNextPathPart() noexcept {
    // UE SwitchToNextPathPart(CFC:1109).
    SetMoveSegment(DetermineStartingPathPoint(nullptr));
}

bool CrowdFollowingComponent::IsCrowdHandOffDeferred(const NavCrowd& crowd) const noexcept {
    // crowd를 다시 만드는 중이면 OnCrowdReset이 조각을 다시 건다. 옛 navmesh 빌드의 경로이고 관찰
    // 중이면 다시 찾은 경로가 조각을 다시 건다(42.20절).
    if (crowd.IsRebuildPending()) {
        return true;
    }

    const NavPath* const path = Path();
    return path != nullptr && path->navMeshBuildSerial != crowd.BuildSerial() &&
           PathWatchId() != InvalidNavPathWatchId;
}

void CrowdFollowingComponent::FailCrowdSegment() noexcept {
    // 차이 18·42.16절 M-3: 다시 찾기 대기면 새 경로가 조각을 다시 건다.
    if (IsWaitingForRepath()) {
        return;
    }

    OnPathFinished(PathFollowingResult::FromCode(PathFollowingResultCode::Aborted,
                                                 PathFollowingResultFlags::InvalidPath));
}

void CrowdFollowingComponent::SetMoveSegment(int64 start) noexcept {
    // UE SetMoveSegment(CFC:783).
    if (!IsCrowdSimulationEnabled()) {
        PathFollowingComponent::SetMoveSegment(start);
        return;
    }

    pathStartIndex_ = start;
    lastPathPolyIndex_ = start;
    const NavPath* const path = Path();
    if (path == nullptr || path->points.Size() < 2 || !HasWorld()) {
        return;
    }

    World& world = GetWorld();
    NavigationSystem* const navigation = world.GetNavigationSystem();
    NavCrowd* const crowd = navigation != nullptr ? navigation->Crowd() : nullptr;
    const ObjectHandle self = Handle();
    Vec3d target = path->points[path->points.Size() - 1].location;
    if (path->corridor.IsEmpty()) {
        // 직선 경로(39.5절): 조향·회피 없이 방향만 준다.
        finalPathPart_ = true;
        checkMovementAngle_ = true;
        updateDirectMoveVelocity_ = true;
        SetCurrentTargetLocation(target);
        crowdMoveDirection_ = component_checks::SafeNormal(target - CrowdLocation());
        SetCurrentDirection(crowdMoveDirection_);
        if (crowd == nullptr || !crowd->SetAgentMoveDirection(crowdAgentId_, crowdMoveDirection_)) {
            if (crowd != nullptr && crowd->IsRebuildPending()) {
                return;
            }

            Log::Warning(LogGameplay,
                         "CrowdFollowingComponent #{Slot} direct move was not accepted by the "
                         "navigation crowd",
                         self.slot);
            FailCrowdSegment();
        }

        return;
    }

    if (navigation == nullptr || crowd == nullptr) {
        Log::Warning(LogGameplay,
                     "CrowdFollowingComponent #{Slot} can't switch path parts: no navigation crowd",
                     self.slot);
        OnPathFinished(PathFollowingResult::FromCode(PathFollowingResultCode::Aborted,
                                                     PathFollowingResultFlags::InvalidPath));
        return;
    }

    const uint32 agentIndex = crowd->AgentIndex();
    if (path->agentIndex != agentIndex) {
        Log::Warning(LogGameplay,
                     "CrowdFollowingComponent #{Slot} can't follow a path of nav agent {Agent}: "
                     "the crowd uses nav agent {CrowdAgent}",
                     self.slot, path->agentIndex, agentIndex);
        OnPathFinished(PathFollowingResult::FromCode(PathFollowingResultCode::Aborted,
                                                     PathFollowingResultFlags::InvalidPath));
        return;
    }

    // 조각으로 나눈다(crowd 경로 찾기는 A* 앞 몇 걸음만 보아 긴 경로에서 국소 최소에 빠진다 — UE).
    const int64 lastPoly = static_cast<int64>(path->corridor.Size()) - 1;
    int64 partStart = math::Clamp(pathStartIndex_, static_cast<int64>(0), lastPoly);
    int64 partEnd = math::Min(partStart + CrowdPathPartSize, lastPoly);
    finalPathPart_ = partEnd == lastPoly;
    const auto isLink = [&](int64 index) noexcept {
        Vec3d linkStart;
        Vec3d linkEnd;
        return navigation->LinkEndPoints(agentIndex, path->corridor[static_cast<usize>(index)],
                                         linkStart, linkEnd);
    };

    if (isLink(partStart)) {
        partStart = math::Max(static_cast<int64>(0), partStart - 1);
    }

    pathStartIndex_ = partStart;
    if (!finalPathPart_) {
        // 두 판정은 원래 끝 번호로 먼저 한다(둘 다면 − 3 — UE).
        const bool endIsLink = isLink(partEnd);
        const bool switchIsLink = partEnd > 0 && isLink(partEnd - 1);
        if (endIsLink) {
            partEnd = math::Max(static_cast<int64>(0), partEnd - 1);
        }

        if (switchIsLink) {
            partEnd = math::Max(static_cast<int64>(0), partEnd - 2);
        }

        Result<Vec3d> center =
            navigation->PolyCenter(agentIndex, path->corridor[static_cast<usize>(partEnd)]);
        if (!center) {
            Log::Warning(LogGameplay,
                         "CrowdFollowingComponent #{Slot} can't find the destination of path part "
                         "{Start}-{End}: {Error}",
                         self.slot, partStart, partEnd, ErrorCodeName(center.Error()));
            FailCrowdSegment();
            return;
        }

        target = center.Value();
    } else if (path->partial) {
        Result<Vec3d> closest = navigation->ClosestPointOnPoly(
            agentIndex, path->corridor[static_cast<usize>(partEnd)], target);
        if (!closest) {
            Log::Warning(LogGameplay,
                         "CrowdFollowingComponent #{Slot} can't find the destination of path part "
                         "{Start}-{End}: {Error}",
                         self.slot, partStart, partEnd, ErrorCodeName(closest.Error()));
            FailCrowdSegment();
            return;
        }

        target = closest.Value();
    }

    // crowd가 다음 모서리를 줄 때까지 방향은 읽지 않는다(UE).
    crowdMoveDirection_ = Vec3d();
    SetCurrentDirection(Vec3d());
    SetCurrentTargetLocation(target);
    // 경로를 찾은 filter를 함께 넘긴다(42.16절 M-1 — 없으면 crowd가 기본 filter로 다시 계획한다).
    if (!crowd->SetAgentMovePath(crowdAgentId_, *path, static_cast<int32>(partStart),
                                 static_cast<int32>(partEnd), target, PathFilter())) {
        if (IsCrowdHandOffDeferred(*crowd)) {
            return;
        }

        Log::Warning(LogGameplay,
                     "CrowdFollowingComponent #{Slot} path part {Start}-{End} was not accepted by "
                     "the navigation crowd (another navmesh build or a rejected agent)",
                     self.slot, partStart, partEnd);
        FailCrowdSegment();
    }
}

void CrowdFollowingComponent::UpdatePathSegment() noexcept {
    // UE UpdatePathSegment(CFC:923). 다시 찾기 대기 중이면 옛 조각을 계속 따른다.
    if (rejectedMovePending_) {
        rejectedMovePending_ = false;
        Log::Warning(LogGameplay,
                     "CrowdFollowingComponent #{Slot} was rejected by the navigation crowd; the "
                     "move is aborted",
                     Handle().slot);
        OnPathFinished(PathFollowingResult::FromCode(PathFollowingResultCode::Aborted,
                                                     PathFollowingResultFlags::InvalidPath));
        return;
    }

    if (!IsCrowdSimulationEnabled()) {
        PathFollowingComponent::UpdatePathSegment();
        return;
    }

    if (!HasValidPath() || NavMovement().IsNull() || IsPathInvalid()) {
        OnPathFinished(PathFollowingResult::FromCode(PathFollowingResultCode::Aborted,
                                                     PathFollowingResultFlags::InvalidPath));
        return;
    }

    const Optional<Vec3d> feet = AgentFeetLocation();
    if (!feet.HasValue()) {
        Log::Warning(LogGameplay, "Path following lost its movement component");
        OnPathFinished(PathFollowingResult::FromCode(PathFollowingResultCode::Aborted,
                                                     PathFollowingResultFlags::InvalidPath));
        return;
    }

    const Vec3d current = feet.Value();
    const bool canUpdateState = HasMovementAuthority();
    const AiRequestId requestId = CurrentRequestId();
    if (canUpdateState && Status() == PathFollowingStatus::Moving) {
        const Optional<Vec3d>& destination = CurrentTargetLocation();
        const Vec3d goal = destination.HasValue() ? destination.Value() : current;
        if (HasCollidedWithGoal()) {
            OnSegmentFinished();
            OnPathFinished(PathFollowingResult::FromCode(PathFollowingResultCode::Success,
                                                         PathFollowingResultFlags::None));
        } else if (finalPathPart_) {
            // 넘어감: 이동 방향과 목표 쪽이 반대다(마지막 점을 놓쳤다).
            const bool movedTooFar =
                (checkMovementAngle_ || canCheckMovingTooFar_) &&
                !crowdMoveDirection_.IsNearlyZero(math::KindaSmallNumber<double>) &&
                Dot(goal - current, crowdMoveDirection_) < 0.0;
            // 부분 경로의 경로 끝은 조각 목적지다(string pulling을 생략한 경로의 마지막 점은 요청
            // 끝점 — UE GetFinalAcceptanceRadius(…, &GoalLocation)).
            const double radius = FinalAcceptanceRadius(&goal);
            const double agentRadiusMul =
                ReachTestIncludesAgentRadius() ? MinAgentRadiusPct() : 0.0;
            if (movedTooFar ||
                HasReachedInternal(goal, 0.0, 0.0, current, radius, agentRadiusMul)) {
                OnPathFinished(PathFollowingResult::FromCode(PathFollowingResultCode::Success,
                                                             PathFollowingResultFlags::None));
            }
        } else if (HasReachedInternal(goal, 0.0, 0.0, current, 0.0,
                                      CrowdNextPartRadiusMultiplier)) {
            SwitchToNextPathPart();
        }
    }

    if (canUpdateState && Status() == PathFollowingStatus::Moving &&
        requestId == CurrentRequestId()) {
        if (UpdateBlockDetection() && IsBlocked()) {
            OnPathFinished(PathFollowingResult::FromCode(PathFollowingResultCode::Blocked,
                                                         PathFollowingResultFlags::None));
        }
    }
}

void CrowdFollowingComponent::FollowPathSegment(double deltaSeconds) noexcept {
    // UE FollowPathSegment(CFC:1026) — 속도는 crowd가 넣는다(ApplyCrowdVelocity).
    if (!IsCrowdSimulationEnabled()) {
        PathFollowingComponent::FollowPathSegment(deltaSeconds);
        return;
    }

    if (updateDirectMoveVelocity_) {
        const Vec3d target = DirectMoveTarget();
        const Vec3d direction = component_checks::SafeNormal(target - CrowdLocation());
        if (!direction.Equals(crowdMoveDirection_, math::KindaSmallNumber<double>)) {
            SetCurrentTargetLocation(target);
            crowdMoveDirection_ = direction;
            SetCurrentDirection(direction);
            NavCrowd* const crowd = CurrentCrowd();
            if (crowd == nullptr || !crowd->SetAgentMoveDirection(crowdAgentId_, direction)) {
                Log::Warning(LogGameplay,
                             "CrowdFollowingComponent #{Slot} direct move was not accepted by the "
                             "navigation crowd",
                             Handle().slot);
            }
        }
    }

    UpdateMoveFocus();
}

Optional<Vec3d> CrowdFollowingComponent::MoveFocus(bool allowStrafe) const noexcept {
    // UE GetMoveFocus(CFC:1055) — 지금 목적지는 조각 끝이라 agent 앞을 본다.
    if (allowStrafe || NavMovement().IsNull() || !IsCrowdSimulationEnabled() || !HasWorld()) {
        return PathFollowingComponent::MoveFocus(allowStrafe);
    }

    World& world = GetWorld();
    auto updated = world.With<NavMovementComponent>(
        NavMovement(),
        [](NavMovementComponent& movement) noexcept { return movement.UpdatedComponent(); });
    if (!updated || updated.Value().IsNull()) {
        return PathFollowingComponent::MoveFocus(allowStrafe);
    }

    struct Pose {
        Vec3d location;
        Vec3d forward;
    };

    auto pose = world.With<SceneComponent>(updated.Value(), [](SceneComponent& scene) noexcept {
        return Pose{scene.WorldLocation(),
                    scene.WorldQuaternion().RotateVector(Vec3d(1.0, 0.0, 0.0))};
    });
    if (!pose) {
        return PathFollowingComponent::MoveFocus(allowStrafe);
    }

    const bool useComponentForward =
        Status() != PathFollowingStatus::Moving || IsMovementFalling() ||
        crowdMoveDirection_.IsNearlyZero(math::KindaSmallNumber<double>);
    const Vec3d forward = useComponentForward ? pose.Value().forward
                                              : CrowdFollowingSafeNormal2D(crowdMoveDirection_);
    return pose.Value().location + forward * MoveFocusDistance;
}

#if ROCKS_WITH_EDITOR_DATA
bool CrowdFollowingComponent::CanEditField(const EditQuery& query) const noexcept {
    using Type = GeneratedType<CrowdFollowingComponent>;
    if (query.memberField == Type::NotifyId<&CrowdFollowingComponent::simulationState_>() &&
        Status() != PathFollowingStatus::Idle) {
        return false;
    }

    return PathFollowingComponent::CanEditField(query);
}

Result<void> CrowdFollowingComponent::SettleEditedField(Guid field) noexcept {
    using Type = GeneratedType<CrowdFollowingComponent>;
    if (field == Type::NotifyId<&CrowdFollowingComponent::separationWeight_>()) {
        return AssignSeparationWeight(math::Max(separationWeight_, 0.0f));
    }

    if (field == Type::NotifyId<&CrowdFollowingComponent::collisionQueryRange_>()) {
        return AssignCollisionQueryRange(math::Max(collisionQueryRange_, 0.0f));
    }

    if (field == Type::NotifyId<&CrowdFollowingComponent::pathOptimizationRange_>()) {
        return AssignPathOptimizationRange(math::Max(pathOptimizationRange_, 0.0f));
    }

    if (field == Type::NotifyId<&CrowdFollowingComponent::avoidanceRangeMultiplier_>()) {
        return AssignAvoidanceRangeMultiplier(math::Max(avoidanceRangeMultiplier_, 0.0f));
    }

    return PathFollowingComponent::SettleEditedField(field);
}
#endif

} // namespace rocks

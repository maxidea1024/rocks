#include <Base/Compiler.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Component.generated.h>
#include <World/Movement/MovementComponent.generated.h>
#include <World/Movement/MovementComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/ComponentValueChecks.h>
#include <World/Physics/WorldCollision.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <World/World.h>
#include <World/WorldLog.h>
#include <World/WorldSettingsValues.h>
#include <Core/Diagnostics/Log.h>

// 이동 컴포넌트 기반이다(Docs/Design/EngineRuntime 26.3절 D4, 34.2절 CM12). sweep 이동·침투 해소
// 도우미는 Docs/Design/PhysicsModule 7.1.13절, 미끄러짐·월드 중력은 34.2절이다.
namespace rocks {

namespace {

// UE FQuat::Equals(Quat.h:994): q와 −q를 같은 회전으로 본다.
bool SameRotation(const Quatd& a, const Quatd& b, double tolerance) noexcept {
    const bool same = math::Abs(a.x - b.x) <= tolerance && math::Abs(a.y - b.y) <= tolerance &&
                      math::Abs(a.z - b.z) <= tolerance && math::Abs(a.w - b.w) <= tolerance;
    const bool opposite = math::Abs(a.x + b.x) <= tolerance && math::Abs(a.y + b.y) <= tolerance &&
                          math::Abs(a.z + b.z) <= tolerance && math::Abs(a.w + b.w) <= tolerance;
    return same || opposite;
}

} // namespace

MovementComponent::MovementComponent(Allocator& allocator) noexcept
    : Component(allocator), overlapIgnoreActors_(allocator) {
    // UE TG_PrePhysics(MovementComponent.cpp:25).
    TickSettings& tick = PrimaryTick();
    tick.tick = true;
    tick.phase = TickPhase::PrePhysics;
}

Result<void> MovementComponent::SetUpdatedComponent(ObjectHandle component) noexcept {
    if (!component.IsNull()) {
        if (!HasWorld()) {
            return component_checks::Invalid();
        }

        // UE IsValid(MovementComponent.cpp:70): 파괴 대기 대상은 받지 않는다.
        auto scene = GetWorld().With<SceneComponent>(component, [](SceneComponent& value) noexcept {
            return value.GetState() != ComponentState::PendingDestroy;
        });
        if (!scene) {
            return Result<void>::Failure(scene.Error());
        }

        if (!scene.Value()) {
            return component_checks::Invalid();
        }
    }

    // UE SetUpdatedComponent(MovementComponent.cpp:52): 옛 대상의 물리 볼륨 추적을 끄고(바뀔 때만)
    // 구독·간선을 떼고 새 대상에 건다.
    if (HasWorld() && !updatedComponent_.IsNull()) {
        if (updatedComponent_ != component && autoRegisterPhysicsVolumeUpdates_) {
            (void)GetWorld().With<SceneComponent>(
                updatedComponent_, [](SceneComponent& old) noexcept {
                    old.SetShouldUpdatePhysicsVolume(false);
                    if (old.GetState() != ComponentState::PendingDestroy) {
                        (void)old.SetPhysicsVolume({}, true);
                    }
                });
        }

        (void)GetWorld().RemoveTickPrerequisite({updatedComponent_}, {Handle()},
                                                TickEdgeSource::Framework);
    }

    if (updatedComponent_ != component) {
        UnsubscribePhysicsVolume();
    }

    updatedComponent_ = component;
    if (HasWorld() && !component.IsNull()) {
        // 대상이 OnTick을 켜지 않았으면 InvalidArgument다 — 간선이 필요 없다.
        (void)GetWorld().AddTickPrerequisite({component}, {Handle()}, TickEdgeSource::Framework);
        // 자동 등록 여부와 상관없이 구독한다(UE — 나중에 켜질 수 있다). 시작 전이면
        // UpdatePhysicsVolume은 아무것도 하지 않고 Actor 시작의 overlap 갱신이 고른다.
        SubscribePhysicsVolume();
        if (autoRegisterPhysicsVolumeUpdates_) {
            const bool track = componentShouldUpdatePhysicsVolume_;
            (void)GetWorld().With<SceneComponent>(component,
                                                  [track](SceneComponent& scene) noexcept {
                                                      scene.SetShouldUpdatePhysicsVolume(track);
                                                      // UE MovementComponent.cpp:84–91.
                                                      if (track) {
                                                          scene.UpdatePhysicsVolume(true);
                                                      } else {
                                                          (void)scene.SetPhysicsVolume({}, true);
                                                      }
                                                  });
        }
    }

    if (autoUpdateTickRegistration_) {
        (void)SetTickEnabled(!updatedComponent_.IsNull());
    }

    if (snapToPlaneAtStart_ && !updatedComponent_.IsNull()) {
        (void)SnapUpdatedComponentToPlane();
    }

    return Result<void>::Success();
}

void MovementComponent::AutoRegisterUpdatedComponent() noexcept {
    if (!updatedComponent_.IsNull() || !autoRegisterUpdatedComponent_ || !HasWorld()) {
        return;
    }

    auto root = GetWorld().With<Actor>(GetOwner(),
                                       [](Actor& owner) noexcept { return owner.RootComponent(); });
    if (root && !root.Value().IsNull()) {
        (void)SetUpdatedComponent(root.Value());
    }
}

Result<void> MovementComponent::OnRegister() noexcept {
    // UE OnRegister·RegisterComponentTickFunctions: 소유 root를 대상으로, 소유 Actor Tick을 뒤로.
    AutoRegisterUpdatedComponent();
    if (tickBeforeOwner_) {
        (void)GetWorld().AddTickPrerequisite({GetOwner()}, {Handle()}, TickEdgeSource::Framework);
    }

    if (autoUpdateTickRegistration_ && updatedComponent_.IsNull()) {
        (void)SetTickEnabled(false);
    }

    return Result<void>::Success();
}

void MovementComponent::OnUnregister() noexcept {
    UnsubscribePhysicsVolume();
    Component::OnUnregister();
}

void MovementComponent::SubscribePhysicsVolume() noexcept {
    const ObjectHandle target = updatedComponent_;
    if (target == volumeSubscribedComponent_ || !HasWorld()) {
        return;
    }

    UnsubscribePhysicsVolume();
    if (target.IsNull()) {
        return;
    }

    World* world = &GetWorld();
    const ObjectHandle self = Handle();
    auto added = world->With<SceneComponent>(target, [&](SceneComponent& scene) noexcept {
        return scene.physicsVolumeChanged.TryAddLambda(
            [world, self](WeakObjectRef<Actor> newVolume) noexcept {
                const ObjectHandle volume = newVolume.Handle();
                (void)world->With<MovementComponent>(
                    self, [volume](MovementComponent& movement) noexcept {
                        movement.OnPhysicsVolumeChanged(volume);
                    });
            });
    });
    if (!added) {
        // 구독이 없으면 물·종단 속도 같은 볼륨 변화가 이동에 닿지 않는다.
        Log::Warning(LogWorld, "Movement component could not subscribe to physics volume changes");
        return;
    }

    volumeSubscription_ = added.Value();
    volumeSubscribedComponent_ = target;
}

void MovementComponent::UnsubscribePhysicsVolume() noexcept {
    if (!volumeSubscribedComponent_.IsNull() && HasWorld()) {
        const DelegateHandle subscription = volumeSubscription_;
        (void)GetWorld().With<SceneComponent>(
            volumeSubscribedComponent_, [subscription](SceneComponent& scene) noexcept {
                (void)scene.physicsVolumeChanged.Remove(subscription);
            });
    }

    volumeSubscribedComponent_ = {};
    volumeSubscription_ = {};
}

Result<void> MovementComponent::OnAwake() noexcept {
    // UE InitializeComponent: root가 늦게 생겼으면 다시 본다, 그다음 평면에 붙인다.
    AutoRegisterUpdatedComponent();
    if (snapToPlaneAtStart_) {
        (void)SnapUpdatedComponentToPlane();
    }

    return Result<void>::Success();
}

void MovementComponent::OnStart() noexcept {
    // PreAwake 뒤 root가 정해지는 Actor를 위해 시작 때도 본다(26.3절).
    AutoRegisterUpdatedComponent();
}

void MovementComponent::OnTick(const TickContext&) noexcept {
    // UE TickComponent: 대상이 사라졌으면 해제한다.
    if (!updatedComponent_.IsNull() &&
        !GetWorld().With<SceneComponent>(updatedComponent_, [](SceneComponent&) noexcept {})) {
        (void)SetUpdatedComponent({});
    }
}

Result<void> MovementComponent::SetVelocity(const Vec3d& velocity) noexcept {
    if (!component_checks::FiniteVector(velocity)) {
        return component_checks::Invalid();
    }

    // 움직이는 동안 매 Tick 바뀌는 값이라 통지하지 않는다.
    velocity_ = velocity;
    return Result<void>::Success();
}

void MovementComponent::UpdateComponentVelocity() noexcept {
    if (updatedComponent_.IsNull() || !HasWorld()) {
        return;
    }

    const Vec3d velocity = velocity_;
    (void)GetWorld().With<SceneComponent>(updatedComponent_,
                                          [velocity](SceneComponent& scene) noexcept {
                                              if (!scene.IsMovedByServer()) {
                                                  scene.SetComponentVelocity(velocity);
                                              }
                                          });
}

void MovementComponent::StopMovementImmediately() noexcept {
    velocity_ = Vec3d();
    UpdateComponentVelocity();
}

bool MovementComponent::IsExceedingMaxSpeed(double maxSpeed) const noexcept {
    const double limit = math::Max(0.0, maxSpeed);
    return velocity_.LengthSquared() > limit * limit * MaxSpeedSlack;
}

Result<void> MovementComponent::SetPlaneConstraintAxisSetting(PlaneConstraintAxis axis) noexcept {
    if (static_cast<uint8>(axis) >
        static_cast<uint8>(PlaneConstraintAxis::UseGlobalPhysicsSetting)) {
        return component_checks::Invalid();
    }

    return AssignPlaneConstraintAxis(axis);
}

Vec3d MovementComponent::PlaneConstraintNormal() const noexcept {
    switch (planeConstraintAxis_) {
    case PlaneConstraintAxis::X:
        return Vec3d(1.0, 0.0, 0.0);
    case PlaneConstraintAxis::Y:
        return Vec3d(0.0, 1.0, 0.0);
    case PlaneConstraintAxis::Z:
        return Vec3d(0.0, 0.0, 1.0);
    case PlaneConstraintAxis::Custom:
        // 로드·편집 값도 단위 법선으로 쓴다(UE OnRegister 정규화 — MovementComponent.cpp:155).
        return component_checks::SafeNormal(planeConstraintNormal_);
    case PlaneConstraintAxis::UseGlobalPhysicsSetting:
    default:
        // 전역 자유도 설정이 없다 — 제약 없음(26.3절).
        return Vec3d();
    }
}

Result<void> MovementComponent::SetPlaneConstraintNormal(const Vec3d& normal) noexcept {
    if (!component_checks::FiniteVector(normal)) {
        return component_checks::Invalid();
    }

    auto assigned = AssignPlaneConstraintNormal(component_checks::SafeNormal(normal));
    ChangeField(&MovementComponent::AssignPlaneConstraintAxis, PlaneConstraintAxis::Custom);
    return assigned;
}

Result<void> MovementComponent::SetPlaneConstraintFromVectors(const Vec3d& forward,
                                                              const Vec3d& up) noexcept {
    return SetPlaneConstraintNormal(Cross(up, forward));
}

Result<void> MovementComponent::SetPlaneConstraintOrigin(const Vec3d& origin) noexcept {
    if (!component_checks::FiniteVector(origin)) {
        return component_checks::Invalid();
    }

    return AssignPlaneConstraintOrigin(origin);
}

Vec3d MovementComponent::ConstrainDirectionToPlane(const Vec3d& direction) const noexcept {
    return constrainToPlane_ ? math::VectorPlaneProject(direction, PlaneConstraintNormal())
                             : direction;
}

Vec3d MovementComponent::ConstrainLocationToPlane(const Vec3d& location) const noexcept {
    return constrainToPlane_
               ? math::PointPlaneProject(location, planeConstraintOrigin_, PlaneConstraintNormal())
               : location;
}

Vec3d MovementComponent::ConstrainNormalToPlane(const Vec3d& normal) const noexcept {
    return constrainToPlane_ ? component_checks::SafeNormal(
                                   math::VectorPlaneProject(normal, PlaneConstraintNormal()))
                             : normal;
}

Result<void> MovementComponent::SnapUpdatedComponentToPlane() noexcept {
    if (!constrainToPlane_ || updatedComponent_.IsNull() || !HasWorld() ||
        IsUpdatedMovedByServer()) {
        return Result<void>::Success();
    }

    const Vec3d target = ConstrainLocationToPlane(UpdatedLocation());
    const Quatd rotation = UpdatedRotation();
    return GetWorld().With<SceneComponent>(updatedComponent_, [&](SceneComponent& scene) noexcept {
        return scene.SetWorldLocationAndRotation(target, rotation);
    });
}

Vec3d MovementComponent::UpdatedLocation() const noexcept {
    if (updatedComponent_.IsNull() || !HasWorld()) {
        return Vec3d();
    }

    auto location = GetWorld().With<SceneComponent>(
        updatedComponent_, [](SceneComponent& scene) noexcept { return scene.WorldLocation(); });
    return location ? location.Value() : Vec3d();
}

Quatd MovementComponent::UpdatedRotation() const noexcept {
    if (updatedComponent_.IsNull() || !HasWorld()) {
        return Quatd::Identity();
    }

    auto rotation = GetWorld().With<SceneComponent>(
        updatedComponent_, [](SceneComponent& scene) noexcept { return scene.WorldQuaternion(); });
    return rotation ? rotation.Value() : Quatd::Identity();
}

MovementComponent::UpdatedWorldPresence
MovementComponent::UpdatedInWorld(bool checkPosition) noexcept {
    // UE UProjectileMovementComponent·UInterpToMovementComponent::CheckStillInWorld 공통 몸통.
    const ObjectHandle updated = UpdatedComponent();
    if (updated.IsNull() || !HasWorld()) {
        return UpdatedWorldPresence::Gone;
    }

    World& world = GetWorld();
    if (!world.AreWorldBoundsChecksEnabled()) {
        return UpdatedWorldPresence::Inside;
    }

    const ObjectHandle owner = UpdatedOwner();
    if (owner.IsNull() || world.IsPendingDestroy(owner)) {
        return UpdatedWorldPresence::Gone;
    }

    // 서버가 살려 둔 Actor는 서버가 없앤다(Actor::CheckStillInWorld와 같다).
    if (!checkPosition || world.IsActorHeldByServer(owner)) {
        return UpdatedWorldPresence::Inside;
    }

    // 소유 Actor 위치(root)로 KillZ를 본다. root가 없으면 위치가 없어 건너뛴다(Actor 판정과 같다).
    struct OwnerView {
        bool hasRoot = false;
        double z = 0.0;
    };

    auto view = world.With<Actor>(owner, [](Actor& actor) noexcept {
        return OwnerView{!actor.RootComponent().IsNull(), actor.ActorLocation().z};
    });
    if (view && view.Value().hasRoot && view.Value().z < world.SettingsValues().killZ) {
        (void)world.With<Actor>(owner, [](Actor& actor) noexcept { actor.FellOutOfWorld(); });
        return UpdatedWorldPresence::FellOut;
    }

    // 대상 경계가 월드 밖이다.
    auto bounds = world.With<SceneComponent>(
        updated, [](SceneComponent& scene) noexcept { return scene.Bounds(); });
    if (bounds && IsOutsideWorldBounds(bounds.Value())) {
        Log::Warning(LogWorld, "Actor #{Actor} is outside the world bounds", owner.slot);
        (void)world.With<Actor>(owner, [](Actor& actor) noexcept {
            actor.OutsideWorldBounds();
            // 이 뒤로는 충돌을 쓰지 않는다(UE와 같다).
            (void)actor.SetActorEnableCollision(false);
        });
        return UpdatedWorldPresence::OutsideBounds;
    }

    return UpdatedWorldPresence::Inside;
}

ObjectHandle MovementComponent::UpdatedOwner() const noexcept {
    if (updatedComponent_.IsNull() || !HasWorld()) {
        return {};
    }

    // UE IsValid(ActorOwner): 파괴를 요청한 대상·소유는 없는 것으로 본다(Rocks는 파괴가 프레임
    // 끝이라 그 사이 이벤트 핸들러가 파괴해도 With가 성공한다 — 34.3절).
    World& world = GetWorld();
    auto owner = world.With<SceneComponent>(updatedComponent_, [](SceneComponent& scene) noexcept {
        return scene.GetState() == ComponentState::PendingDestroy ? ObjectHandle{}
                                                                  : scene.GetOwner();
    });
    if (!owner || owner.Value().IsNull()) {
        return {};
    }

    auto live = world.With<Actor>(owner.Value(), [](Actor& actor) noexcept {
        return actor.GetState() != ActorState::PendingDestroy;
    });
    return live && live.Value() ? owner.Value() : ObjectHandle{};
}

bool MovementComponent::IsUpdatedSimulatingPhysics() const noexcept {
    if (updatedComponent_.IsNull() || !HasWorld()) {
        return false;
    }

    auto simulating = GetWorld().With<PrimitiveComponent>(
        updatedComponent_,
        [](PrimitiveComponent& primitive) noexcept { return primitive.IsSimulatingPhysics(); });
    return simulating && simulating.Value();
}

double MovementComponent::GravityZ() const noexcept {
    // UE GetGravityZ(MovementComponent.cpp:371) — physics volume 대신 World 중력(34.2절 ERD82).
    return HasWorld() ? GetWorld().GravityZ() : DefaultGravityZ;
}

ObjectHandle MovementComponent::PhysicsVolumeHandle() const noexcept {
    if (updatedComponent_.IsNull() || !HasWorld()) {
        return ObjectHandle{};
    }

    auto volume =
        GetWorld().With<SceneComponent>(updatedComponent_, [](SceneComponent& scene) noexcept {
            return scene.PhysicsVolumeHandle();
        });
    return volume ? volume.Value() : ObjectHandle{};
}

PhysicsVolumeProperties MovementComponent::PhysicsVolumeValues() const noexcept {
    return HasWorld() ? ResolvePhysicsVolume(GetWorld(), PhysicsVolumeHandle())
                      : DefaultPhysicsVolumeProperties();
}

bool MovementComponent::IsInWater() const noexcept {
    return PhysicsVolumeValues().waterVolume;
}

void MovementComponent::HandleImpact(const HitResult&, double, const Vec3d&) noexcept {
    // UE HandleImpact(:377): 기본 응답은 없다.
}

Vec3d MovementComponent::ComputeSlideVector(const Vec3d& delta, double time, const Vec3d& normal,
                                            const HitResult&) const noexcept {
    // UE ComputeSlideVector(:711).
    const Vec3d planeNormal = constrainToPlane_ ? ConstrainNormalToPlane(normal) : normal;
    return math::VectorPlaneProject(delta, planeNormal) * time;
}

double MovementComponent::SlideAlongSurface(const Vec3d& delta, double time, const Vec3d& normal,
                                            HitResult& hit, bool handleImpact) noexcept {
    // UE SlideAlongSurface(:725–776). 대상이 없으면 0이다(UE는 대상을 역참조한다).
    if (!hit.blockingHit || updatedComponent_.IsNull()) {
        return 0.0;
    }

    const Vec3d oldHitNormal = normal;
    Vec3d slide = ComputeSlideVector(delta, time, normal, hit);
    if (Dot(slide, delta) <= 0.0) {
        return 0.0;
    }

    const Quatd rotation = UpdatedRotation();
    if (!SafeMoveUpdatedComponent(slide, rotation, true, hit, TeleportMode::None)) {
        return 0.0;
    }

    const double firstHitPercent = hit.time;
    double applied = firstHitPercent;
    if (hit.IsValidBlockingHit()) {
        if (handleImpact) {
            HandleImpact(hit, firstHitPercent * time, slide);
            // 응답이 대상을 풀었으면(파생의 정지) 더 가지 않는다.
            if (updatedComponent_.IsNull()) {
                return math::Clamp(applied, 0.0, 1.0);
            }
        }

        // 여러 면에 닿았으면 새 미끄러짐 방향을 구한다.
        TwoWallAdjust(slide, hit, oldHitNormal);
        // 의미 있는 길이이고 원래 이동과 반대가 아닐 때만 한 번 더 간다.
        if (!slide.IsNearlyZero(SlideMinDelta) && Dot(slide, delta) > 0.0) {
            if (!SafeMoveUpdatedComponent(slide, rotation, true, hit, TeleportMode::None)) {
                return math::Clamp(applied, 0.0, 1.0);
            }

            const double secondHitPercent = hit.time * (1.0 - firstHitPercent);
            applied += secondHitPercent;
            if (handleImpact && hit.blockingHit) {
                HandleImpact(hit, secondHitPercent * time, slide);
            }
        }
    }

    return math::Clamp(applied, 0.0, 1.0);
}

void MovementComponent::TwoWallAdjust(Vec3d& delta, const HitResult& hit,
                                      const Vec3d& oldHitNormal) const noexcept {
    // UE TwoWallAdjust(:778–811).
    const Vec3d desired = delta;
    const Vec3d hitNormal = hit.normal;
    if (Dot(oldHitNormal, hitNormal) <= 0.0) {
        // 90° 이하 모서리: 두 면이 만나는 선을 따라 간다.
        const Vec3d direction = component_checks::SafeNormal(Cross(hitNormal, oldHitNormal));
        delta = direction * (Dot(delta, direction) * (1.0 - hit.time));
        if (Dot(desired, delta) < 0.0) {
            delta = delta * -1.0;
        }

        return;
    }

    // 새 벽을 따라 간다.
    delta = ComputeSlideVector(delta, 1.0 - hit.time, hitNormal, hit);
    if (Dot(delta, desired) <= 0.0) {
        delta = Vec3d();
    } else if (math::Abs(Dot(hitNormal, oldHitNormal) - 1.0) < SameWallTolerance) {
        // 처음 미끄러진 뒤에도 같은 벽에 또 닿았다(정밀도) — 벽에서 조금 떨어뜨린다.
        delta = delta + hitNormal * SameWallNudge;
    }
}

Result<bool> MovementComponent::MoveUpdatedComponent(const Vec3d& delta, const Quatd& rotation,
                                                     bool sweep, HitResult* outHit,
                                                     TeleportMode teleport) noexcept {
    MoveOptions options;
    options.teleport = teleport;
    return MoveUpdatedComponentWith(delta, rotation, sweep, outHit, options);
}

Result<bool> MovementComponent::MoveUpdatedComponentWith(const Vec3d& delta, const Quatd& rotation,
                                                         bool sweep, HitResult* outHit,
                                                         const MoveOptions& options) noexcept {
    if (updatedComponent_.IsNull() || !HasWorld() || !component_checks::FiniteVector(delta)) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    if (IsUpdatedMovedByServer()) {
        if (outHit != nullptr) {
            *outHit = HitResult{};
            outHit->traceStart = UpdatedLocation();
            outHit->traceEnd = outHit->traceStart;
        }

        return Result<bool>::Success(false);
    }

    // UE MoveUpdatedComponentImpl: 평면 제약한 delta로 대상의 MoveComponent를 부른다.
    const Vec3d constrained = ConstrainDirectionToPlane(delta);
    World& world = GetWorld();
    auto swept = world.With<PrimitiveComponent>(
        updatedComponent_, [&](PrimitiveComponent& primitive) noexcept {
            return primitive.MoveComponent(constrained, rotation, sweep, outHit, options);
        });
    if (swept || swept.Error() != ErrorCode::TypeMismatch) {
        return swept;
    }

    // Primitive가 아닌 대상은 sweep 없이 옮긴다(UE USceneComponent::MoveComponentImpl).
    return world.With<SceneComponent>(
        updatedComponent_, [&](SceneComponent& scene) noexcept -> Result<bool> {
            const Vec3d start = scene.WorldLocation();
            if (outHit != nullptr) {
                *outHit = HitResult{};
                outHit->traceStart = start;
                outHit->traceEnd = start + constrained;
            }

            if (constrained.LengthSquared() == 0.0 &&
                SameRotation(scene.WorldQuaternion(), rotation, QuaternionTolerance)) {
                return Result<bool>::Success(true);
            }

            auto moved = scene.SetWorldLocationAndRotation(start + constrained, rotation);
            if (!moved) {
                return Result<bool>::Failure(moved.Error());
            }

            return Result<bool>::Success(true);
        });
}

Vec3d MovementComponent::GetPenetrationAdjustment(const HitResult& hit) const noexcept {
    if (!hit.startPenetrating) {
        return Vec3d::Zero();
    }

    const double depth =
        hit.penetrationDepth > 0.0 ? hit.penetrationDepth : DefaultPenetrationDepth;
    return ConstrainDirectionToPlane(hit.normal * (depth + math::Abs(PenetrationPullbackDistance)));
}

bool MovementComponent::OverlapTest(const Vec3d& location, const Quatd& rotation,
                                    double inflation) noexcept {
    // 질의를 마치지 못하면(대상을 빌리지 못함·충돌 해석 실패·할당 실패) 막힌 것으로 본다: teleport
    // 대신 sweep으로 가므로 벽 안으로 순간 이동하지 않는다.
    World& world = GetWorld();
    bool blocked = true;
    (void)world.With<PrimitiveComponent>(
        updatedComponent_, [&](PrimitiveComponent& primitive) noexcept {
            auto collision = primitive.TryResolveCollision();
            if (!collision) {
                return;
            }

            // UE InitCollisionParams → InitSweepCollisionParams: 대상 응답, 이동 무시 목록과 소유
            // Actor를 뺀다.
            const ObjectHandle owner = primitive.GetOwner();
            const Span<const ObjectHandle> moveIgnore = primitive.MoveIgnoreActors();
            overlapIgnoreActors_.Clear();
            if (!overlapIgnoreActors_.TryAppend(moveIgnore) ||
                !overlapIgnoreActors_.TryPushBack(owner)) {
                return;
            }

            QueryParams params;
            params.ignoreActors = overlapIgnoreActors_.View();
            params.ignoreComponents = primitive.MoveIgnoreComponents();
            blocked = OverlapBlocking(
                world, location, rotation, primitive.GetCollisionShape(inflation),
                QueryFilter::ByChannel(collision.Value().objectType, collision.Value().responses),
                params);
        });
    return blocked;
}

Result<bool> MovementComponent::ResolvePenetration(const Vec3d& adjustment, const HitResult& hit,
                                                   const Quatd& rotation) noexcept {
    const Vec3d constrained = ConstrainDirectionToPlane(adjustment);
    if (constrained.LengthSquared() == 0.0 || updatedComponent_.IsNull() || !HasWorld()) {
        return Result<bool>::Success(false);
    }

    // SceneComponent는 박힐 수 없다 — Primitive이고 소유 Actor가 있을 때만 한다(UE).
    World& world = GetWorld();
    auto owner = world.With<PrimitiveComponent>(
        updatedComponent_,
        [](PrimitiveComponent& primitive) noexcept { return primitive.GetOwner(); });
    if (!owner || owner.Value().IsNull()) {
        return Result<bool>::Success(false);
    }

    MoveOptions teleport;
    teleport.teleport = TeleportMode::TeleportPhysics;
    // 밀어낸 자리가 비었으면 sweep 없이 옮긴다(겹침 시험은 조금 부풀려 더 엄격히 — UE).
    if (!OverlapTest(hit.traceStart + constrained, rotation, PenetrationOverlapCheckInflation)) {
        auto moved = MoveUpdatedComponentWith(constrained, rotation, false, nullptr, teleport);
        if (!moved) {
            return moved;
        }

        return Result<bool>::Success(true);
    }

    // 막혔으면 sweep으로 할 수 있는 만큼 나온다(neverIgnoreBlockingOverlaps 없이 — 빠져나가는 시작
    // 겹침은 무시된다).
    HitResult sweepOut;
    auto moved = MoveUpdatedComponentWith(constrained, rotation, true, &sweepOut, teleport);
    if (!moved) {
        return moved;
    }

    bool done = moved.Value();
    if (!done && sweepOut.startPenetrating) {
        // 두 MTD를 합쳐 여러 면에서 나오는 방향을 찾는다.
        const Vec3d second = GetPenetrationAdjustment(sweepOut);
        const Vec3d combined = constrained + second;
        if (!(second == constrained) && combined.LengthSquared() != 0.0) {
            auto retried = MoveUpdatedComponentWith(combined, rotation, true, nullptr, teleport);
            if (!retried) {
                return retried;
            }

            done = retried.Value();
        }
    }

    if (!done) {
        // 조정량 + 원래 이동, 그다음 (같은 쪽이면) 원래 이동만 sweep한다.
        const Vec3d moveDelta = ConstrainDirectionToPlane(hit.traceEnd - hit.traceStart);
        if (moveDelta.LengthSquared() != 0.0) {
            auto adjusted = MoveUpdatedComponentWith(constrained + moveDelta, rotation, true,
                                                     nullptr, teleport);
            if (!adjusted) {
                return adjusted;
            }

            done = adjusted.Value();
            if (!done && Dot(moveDelta, constrained) > 0.0) {
                auto original =
                    MoveUpdatedComponentWith(moveDelta, rotation, true, nullptr, teleport);
                if (!original) {
                    return original;
                }

                done = original.Value();
            }
        }
    }

    return Result<bool>::Success(done);
}

Result<bool> MovementComponent::SafeMoveUpdatedComponent(const Vec3d& delta, const Quatd& rotation,
                                                         bool sweep, HitResult& outHit,
                                                         TeleportMode teleport) noexcept {
    if (updatedComponent_.IsNull() || !HasWorld()) {
        outHit = HitResult{};
        return Result<bool>::Success(false);
    }

    // 막는 시작 겹침을 무시하지 않고 그 hit를 발행하지 않는다(UE CVar
    // p.MoveIgnoreFirstBlockingOverlap 기본 0 — 먼저 밀어낸다).
    MoveOptions first;
    first.teleport = teleport;
    first.neverIgnoreBlockingOverlaps = true;
    first.disableBlockingOverlapDispatch = true;
    auto moved = MoveUpdatedComponentWith(delta, rotation, sweep, &outHit, first);
    if (!moved) {
        return moved;
    }

    if (!outHit.startPenetrating) {
        return moved;
    }

    auto resolved = ResolvePenetration(GetPenetrationAdjustment(outHit), outHit, rotation);
    if (!resolved) {
        return resolved;
    }

    if (!resolved.Value()) {
        return moved;
    }

    // 원래 이동을 다시 한다(기본 표지).
    return MoveUpdatedComponent(delta, rotation, sweep, &outHit, teleport);
}

bool MovementComponent::IsUpdatedMovedByServer() const noexcept {
    if (updatedComponent_.IsNull() || !HasWorld()) {
        return false;
    }

    auto held = GetWorld().With<SceneComponent>(
        updatedComponent_, [](SceneComponent& scene) noexcept { return scene.IsMovedByServer(); });
    return held && held.Value();
}

bool MovementComponent::ShouldSkipUpdate() const noexcept {
    if (updatedComponent_.IsNull() || !HasWorld()) {
        return true;
    }

    auto movable =
        GetWorld().With<SceneComponent>(updatedComponent_, [](SceneComponent& scene) noexcept {
            return scene.Mobility() == ComponentMobility::Movable && !scene.IsMovedByServer();
        });
    return !movable || !movable.Value();
}

uint32 MovementComponent::RemapRegenerationHandles(ActorRegenerationRemap remap,
                                                   void* user) noexcept {
    // 갱신 대상은 구독·Tick 간선이 묶여 있어 setter로 새 대상에 다시 건다(옛 대상의 구독은 옛
    // 객체와 함께 사라졌다 — SetUpdatedComponent의 옛 대상 정리는 끝난 객체에 아무것도 하지
    // 않는다). overlapIgnoreActors_는 OverlapTest마다 다시 채운다.
    uint32 changed = Component::RemapRegenerationHandles(remap, user);
    ObjectHandle updated = updatedComponent_;
    if (RemapRegenerationHandle(updated, remap, user) == 0) {
        return changed;
    }

    RetargetForRegeneration(updated);
    return changed + 1;
}

void MovementComponent::RetargetForRegeneration(ObjectHandle fresh) noexcept {
    // 옛 대상의 구독·간선은 옛 객체와 함께 끝났다(푸는 쪽은 끝난 객체에 아무것도 하지 않는다).
    UnsubscribePhysicsVolume();
    (void)GetWorld().RemoveTickPrerequisite({updatedComponent_}, {Handle()},
                                            TickEdgeSource::Framework);
    updatedComponent_ = fresh;
    // 대상이 OnTick을 켜지 않았으면 InvalidArgument다 — 간선이 필요 없다(SetUpdatedComponent와
    // 같다).
    (void)GetWorld().AddTickPrerequisite({fresh}, {Handle()}, TickEdgeSource::Framework);
    SubscribePhysicsVolume();
#if !ROCKS_WITH_EDITOR_DATA
    // 편집 데이터 없는 빌드는 엔진 필드를 옮기지 않으므로 대상의 볼륨 추적을 이 component의
    // 설정(SetUpdatedComponent가 정한 값)으로 다시 둔다. 편집 데이터 빌드는 옮긴 대상 값(게임이
    // 바꿨으면 그 값)을 둔다 — 볼륨은 새 대상의 시작 overlap 갱신이 고른다(ScriptRuntime 28장
    // 32.70절 c5e3-D2).
    if (autoRegisterPhysicsVolumeUpdates_) {
        const bool track = componentShouldUpdatePhysicsVolume_;
        (void)GetWorld().With<SceneComponent>(fresh, [track](SceneComponent& scene) noexcept {
            scene.SetShouldUpdatePhysicsVolume(track);
        });
    }
#endif
}

#if ROCKS_WITH_EDITOR_DATA
Result<void> MovementComponent::AddLinkedFields(Guid field, EditCompanions& out) const noexcept {
    // 축 설정과 법선은 서로를 바꾼다.
    using Type = GeneratedType<MovementComponent>;
    const Guid axis = Type::NotifyId<&MovementComponent::planeConstraintAxis_>();
    const Guid normal = Type::NotifyId<&MovementComponent::planeConstraintNormal_>();
    if (field == axis || field == normal) {
        if (auto added = out.Add(field == axis ? normal : axis); !added) {
            return added;
        }
    }

    return Component::AddLinkedFields(field, out);
}

Result<void> MovementComponent::SettleEditedField(Guid field) noexcept {
    // UE UMovementComponent::PostEditChangeProperty(MovementComponent.cpp:251)다.
    using Type = GeneratedType<MovementComponent>;
    if (field == Type::NotifyId<&MovementComponent::planeConstraintAxis_>()) {
        return planeConstraintAxis_ == PlaneConstraintAxis::Custom
                   ? Result<void>::Success()
                   : AssignPlaneConstraintNormal(PlaneConstraintNormal());
    }

    if (field == Type::NotifyId<&MovementComponent::planeConstraintNormal_>()) {
        return AssignPlaneConstraintAxis(PlaneConstraintAxis::Custom);
    }

    return Component::SettleEditedField(field);
}
#endif

} // namespace rocks

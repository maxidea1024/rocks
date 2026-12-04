#include "CharacterMovementInternal.h"

#include <Collision/CollisionTypes.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>
#include <Gameplay/Character.generated.h>
#include <Gameplay/Components/CharacterMovementComponent.generated.h>
#include <Gameplay/Components/PawnMovementComponent.generated.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/Controller.h>
#include <Gameplay/Pawn.generated.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/ComponentValueChecks.h>
#include <World/Movement/MovementComponent.generated.h>
#include <World/Movement/NavMovementComponent.generated.h>
#include <World/Physics/MoveOptions.h>
#include <World/Physics/RadialFalloff.h>
#include <World/Physics/WorldCollision.h>
#include <World/Primitives/CapsuleComponent.generated.h>
#include <World/Primitives/CapsuleComponent.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <World/Primitives/ShapeComponent.generated.h>
#include <World/SceneComponent.generated.h>

// CharacterMovementComponent 웅크림·움직이는 바닥·물리 상호작용이다(Docs/Design/EngineRuntime
// 35.12절 CM13b — UE CharacterMovementComponent.cpp Crouch·UnCrouch·SetBase·UpdateBasedMovement·
// ApplyImpactPhysicsForces·ApplyDownwardForce·ApplyRepulsionForce·CapsuleTouched, Character.cpp
// MovementBaseUtility).
namespace rocks {

using character_movement::CallCharacter;
using character_movement::WithCharacter;

namespace {

// UE UnCrouch의 sweep 부풀림(UE_KINDA_SMALL_NUMBER × 10)이다.
constexpr double UnCrouchSweepInflation = 1.0e-3;
// UE JumpOff: 최대 속도 비율이다.
constexpr double JumpOffSpeedFraction = 0.85;
// UE GetBestDirectionOffActor: 방향의 위 성분이다.
constexpr double JumpOffUpComponent = 0.5;
// UE UpdateBasedMovement: base 회전이 같다고 보는 허용 오차, 캐릭터 회전 비교 허용 오차다.
constexpr double BaseRotationTolerance = 1.0e-8;
constexpr double PawnRotationTolerance = 1.0e-6;
// UE ApplyImpactPhysicsForces: 멈춘 body 판정 속도(cm/s)와 처음 힘의 추가 배율(힘으로 줄 때
// 30)이다.
constexpr double PushZeroVelocityTolerance = 1.0;
constexpr double InitialPushExtraForceFactor = 30.0;
// UE ApplyRepulsionForce: 방사 반지름 배율, 멈출 거리(cm)다.
constexpr double RepulsionRadiusScale = 1.2;
constexpr double RepulsionStopBodyDistance = 2.5;
// UE CapsuleTouched: 충격량 방향의 위 성분이다.
constexpr double TouchImpulseUpComponent = 0.25;
constexpr double BigNumber = 3.4e38;
// attach 사슬을 거슬러 볼 최대 깊이다(고리 방어).
constexpr int32 MaxAttachChain = 64;
// UE GetPawnCapsuleExtent의 최소 반 높이(cm)다.
constexpr double ShapeMinExtent = 1.0e-3;

bool QuatEquals(const Quatd& a, const Quatd& b, double tolerance) noexcept {
    // UE FQuat::Equals: q와 −q를 같은 회전으로 본다.
    const bool same = math::Abs(a.x - b.x) <= tolerance && math::Abs(a.y - b.y) <= tolerance &&
                      math::Abs(a.z - b.z) <= tolerance && math::Abs(a.w - b.w) <= tolerance;
    const bool opposite = math::Abs(a.x + b.x) <= tolerance && math::Abs(a.y + b.y) <= tolerance &&
                          math::Abs(a.z + b.z) <= tolerance && math::Abs(a.w + b.w) <= tolerance;
    return same || opposite;
}

// UE UShapeComponent::GetShapeScale: 월드 scale 세 성분 |값|의 최소다.
double ShapeScaleOf(const CapsuleComponent& capsule) noexcept {
    const Vec3d scale = capsule.WorldScale3D();
    return math::Min(math::Abs(scale.x), math::Min(math::Abs(scale.y), math::Abs(scale.z)));
}

} // namespace

// --- 웅크림(UE CMC Crouch·UnCrouch·CanCrouchInCurrentState) ---

bool CharacterMovementComponent::CanCrouchInCurrentState() const noexcept {
    if (!CanEverCrouch()) {
        return false;
    }

    return (IsFalling() || IsMovingOnGround()) && !UpdatedComponent().IsNull() &&
           !IsUpdatedSimulatingPhysics();
}

bool CharacterMovementComponent::CapsuleOverlapBlocked(const Vec3d& location, double radius,
                                                       double halfHeight) noexcept {
    // UE OverlapBlockingTestByChannel(대상 채널·응답 — InitCollisionParams: 소유 Actor·이동 무시
    // 목록 제외). 질의를 못 하면 막힌 것으로 본다.
    if (UpdatedComponent().IsNull() || !HasWorld()) {
        return true;
    }

    World& world = GetWorld();
    bool blocked = true;
    (void)world.With<PrimitiveComponent>(
        UpdatedComponent(), [&](PrimitiveComponent& primitive) noexcept {
            auto collision = primitive.TryResolveCollision();
            if (!collision) {
                return;
            }

            capsuleQueryIgnoreActors_.Clear();
            if (!capsuleQueryIgnoreActors_.TryAppend(primitive.MoveIgnoreActors()) ||
                !capsuleQueryIgnoreActors_.TryPushBack(primitive.GetOwner())) {
                return;
            }

            QueryParams params;
            params.ignoreActors = capsuleQueryIgnoreActors_.View();
            params.ignoreComponents = primitive.MoveIgnoreComponents();
            blocked = OverlapBlocking(
                world, location, worldToGravity_, CollisionShape::Capsule(radius, halfHeight),
                QueryFilter::ByChannel(collision.Value().objectType, collision.Value().responses),
                params);
        });
    return blocked;
}

void CharacterMovementComponent::Crouch() noexcept {
    // UE Crouch(bClientSimulation = false).
    if (!HasValidData() || !CanCrouchInCurrentState()) {
        return;
    }

    World& world = GetWorld();
    const ObjectHandle character = CharacterOwner();
    const ObjectHandle capsuleHandle = UpdatedComponent();
    float oldHalfHeight = 0.0f;
    float oldRadius = 0.0f;
    double componentScale = 1.0;
    if (!world.With<CapsuleComponent>(capsuleHandle, [&](CapsuleComponent& capsule) noexcept {
            oldHalfHeight = capsule.UnscaledCapsuleHalfHeight();
            oldRadius = capsule.UnscaledCapsuleRadius();
            componentScale = ShapeScaleOf(capsule);
        })) {
        return;
    }

    // 이미 웅크린 높이면 표시만 한다.
    if (static_cast<double>(oldHalfHeight) == settings_.crouchedHalfHeight) {
        CallCharacter(world, character, [](Character& value) noexcept {
            value.SetIsCrouched(true);
            value.NotifyStartCrouch(0.0, 0.0);
        });
        return;
    }

    const double clampedCrouched =
        math::Max(0.0, math::Max(static_cast<double>(oldRadius), settings_.crouchedHalfHeight));
    (void)world.With<CapsuleComponent>(capsuleHandle, [&](CapsuleComponent& capsule) noexcept {
        return capsule.SetCapsuleSize(oldRadius, static_cast<float>(clampedCrouched));
    });
    double halfHeightAdjust = static_cast<double>(oldHalfHeight) - clampedCrouched;
    double scaledHalfHeightAdjust = halfHeightAdjust * componentScale;
    // 웅크린 높이가 더 크면 들어갈 자리가 있어야 한다.
    if (clampedCrouched > static_cast<double>(oldHalfHeight)) {
        double radius = 0.0;
        double halfHeight = 0.0;
        (void)CapsuleSize(radius, halfHeight);
        if (CapsuleOverlapBlocked(UpdatedLocation() + gravityDirection_ * scaledHalfHeightAdjust,
                                  radius, halfHeight)) {
            (void)world.With<CapsuleComponent>(
                capsuleHandle, [&](CapsuleComponent& capsule) noexcept {
                    return capsule.SetCapsuleSize(oldRadius, oldHalfHeight);
                });
            return;
        }
    }

    if (crouchMaintainsBaseLocation_) {
        // 발 높이를 지킨다(바닥 쪽으로 teleport sweep — 평면 제약 없이, UE MoveComponent 직접).
        MoveCapsuleDirect(gravityDirection_ * scaledHalfHeightAdjust, true);
    }

    forceNextFloorCheck_ = true;
    // 알림의 높이 변화는 서 있는 기본 크기 기준이다(UE DefaultCharacter).
    const float standing =
        WithCharacter(world, character, oldHalfHeight,
                      [](Character& value) noexcept { return value.StandingCapsuleHalfHeight(); });
    halfHeightAdjust = static_cast<double>(standing) - clampedCrouched;
    scaledHalfHeightAdjust = halfHeightAdjust * componentScale;
    CallCharacter(world, character, [&](Character& value) noexcept {
        value.SetIsCrouched(true);
        value.NotifyStartCrouch(halfHeightAdjust, scaledHalfHeightAdjust);
    });
}

void CharacterMovementComponent::UnCrouch() noexcept {
    // UE UnCrouch(bClientSimulation = false).
    if (!HasValidData()) {
        return;
    }

    World& world = GetWorld();
    const ObjectHandle character = CharacterOwner();
    const ObjectHandle capsuleHandle = UpdatedComponent();
    const float standingRadius =
        WithCharacter(world, character, 0.0f,
                      [](Character& value) noexcept { return value.StandingCapsuleRadius(); });
    const float standingHalfHeight =
        WithCharacter(world, character, 0.0f,
                      [](Character& value) noexcept { return value.StandingCapsuleHalfHeight(); });
    float oldHalfHeight = 0.0f;
    double componentScale = 1.0;
    double currentScaledHalfHeight = 0.0;
    if (!world.With<CapsuleComponent>(capsuleHandle, [&](CapsuleComponent& capsule) noexcept {
            oldHalfHeight = capsule.UnscaledCapsuleHalfHeight();
            componentScale = ShapeScaleOf(capsule);
            currentScaledHalfHeight = static_cast<double>(capsule.ScaledCapsuleHalfHeight());
        })) {
        return;
    }

    // 이미 서 있는 높이면 표시만 한다.
    if (oldHalfHeight == standingHalfHeight) {
        CallCharacter(world, character, [](Character& value) noexcept {
            value.SetIsCrouched(false);
            value.NotifyEndCrouch(0.0, 0.0);
        });
        return;
    }

    const double halfHeightAdjust = static_cast<double>(standingHalfHeight) - oldHalfHeight;
    const double scaledHalfHeightAdjust = halfHeightAdjust * componentScale;
    const Vec3d pawnLocation = UpdatedLocation();
    double radius = 0.0;
    double halfHeight = 0.0;
    (void)CapsuleSize(radius, halfHeight);
    // 서 있는 capsule(조금 부풀림)이다.
    const double standingScaledHalfHeight =
        halfHeight + UnCrouchSweepInflation + scaledHalfHeightAdjust;
    const Vec3d up = -gravityDirection_;
    bool encroached = true;
    if (!crouchMaintainsBaseLocation_) {
        // 공중: 그 자리에서 서 본다. 막히면 아래 바닥을 찾아 그 위로 올려 본다.
        encroached = CapsuleOverlapBlocked(pawnLocation, radius, standingScaledHalfHeight);
        if (encroached && scaledHalfHeightAdjust > 0.0) {
            // UE SHRINK_HeightCustom: 반 높이를 shrinkHalfHeight만큼 줄인 capsule(= 구)이다.
            const double shrinkHalfHeight = halfHeight - radius;
            const double traceDist = halfHeight - shrinkHalfHeight;
            const double shortHalfHeight = math::Max(halfHeight - shrinkHalfHeight, ShapeMinExtent);
            HitResult hit;
            const CollisionShape shortCapsule = CollisionShape::Capsule(radius, shortHalfHeight);
            (void)SweepCapsule(pawnLocation, pawnLocation + gravityDirection_ * traceDist,
                               worldToGravity_, shortCapsule, hit);
            if (hit.startPenetrating) {
                encroached = true;
            } else {
                const double distanceToBase = hit.time * traceDist + shortHalfHeight;
                const Vec3d adjustment = up * (-distanceToBase + standingScaledHalfHeight +
                                               UnCrouchSweepInflation + MinFloorDist / 2.0);
                const Vec3d newLocation = pawnLocation + adjustment;
                encroached = CapsuleOverlapBlocked(newLocation, radius, standingScaledHalfHeight);
                if (!encroached) {
                    MoveCapsuleDirect(newLocation - pawnLocation, false);
                }
            }
        }
    } else {
        // 땅: 발 높이를 지켜 위로 선다. 막히면 바닥 거리만큼 낮춰 본다.
        Vec3d standingLocation =
            pawnLocation + up * (standingScaledHalfHeight - currentScaledHalfHeight);
        encroached = CapsuleOverlapBlocked(standingLocation, radius, standingScaledHalfHeight);
        if (encroached && IsMovingOnGround()) {
            const double minFloorDist = UnCrouchSweepInflation;
            if (currentFloor_.blockingHit && currentFloor_.floorDist > minFloorDist) {
                standingLocation = standingLocation - up * (currentFloor_.floorDist - minFloorDist);
                encroached =
                    CapsuleOverlapBlocked(standingLocation, radius, standingScaledHalfHeight);
            }
        }

        if (!encroached) {
            MoveCapsuleDirect(standingLocation - pawnLocation, false);
            forceNextFloorCheck_ = true;
        }
    }

    if (encroached) {
        return;
    }

    (void)world.With<CapsuleComponent>(capsuleHandle, [&](CapsuleComponent& capsule) noexcept {
        return capsule.SetCapsuleSize(standingRadius, standingHalfHeight);
    });
    CallCharacter(world, character, [&](Character& value) noexcept {
        value.SetIsCrouched(false);
        value.NotifyEndCrouch(halfHeightAdjust, scaledHalfHeightAdjust);
    });
}

void CharacterMovementComponent::UpdateCharacterStateBeforeMovement(double) noexcept {
    // UE UpdateCharacterStateBeforeMovement: 웅크림 바꾸기.
    const bool crouching = IsCrouching();
    if (crouching && (!wantsToCrouch_ || !CanCrouchInCurrentState())) {
        UnCrouch();
    } else if (!crouching && wantsToCrouch_ && CanCrouchInCurrentState()) {
        Crouch();
    }
}

void CharacterMovementComponent::UpdateCharacterStateAfterMovement(double) noexcept {
    // UE UpdateCharacterStateAfterMovement: 더는 못 웅크리면 선다.
    if (IsCrouching() && !CanCrouchInCurrentState()) {
        UnCrouch();
    }
}

// --- 움직이는 바닥(UE SetBase·MovementBaseUtility·UpdateBasedMovement) ---

bool CharacterMovementComponent::MovementBaseTransform(ObjectHandle base, Vec3d& location,
                                                       Quatd& rotation) const noexcept {
    if (base.IsNull() || !HasWorld()) {
        return false;
    }

    auto pose = GetWorld().With<SceneComponent>(base, [&](SceneComponent& scene) noexcept {
        location = scene.WorldLocation();
        rotation = scene.WorldQuaternion();
    });
    return static_cast<bool>(pose);
}

bool CharacterMovementComponent::IsDynamicBase(ObjectHandle base) const noexcept {
    // UE IsDynamicBase(UseRelativeLocation): Movable base.
    if (base.IsNull() || !HasWorld()) {
        return false;
    }

    auto movable = GetWorld().With<SceneComponent>(base, [](SceneComponent& scene) noexcept {
        return scene.Mobility() == ComponentMobility::Movable;
    });
    return movable && movable.Value();
}

bool CharacterMovementComponent::IsSimulatedBase(ObjectHandle base) const noexcept {
    if (base.IsNull() || !HasWorld()) {
        return false;
    }

    // UE MovementBaseUtility::IsSimulatedBase: attach 부모 사슬 어디든 시뮬레이션하면 참이다.
    World& world = GetWorld();
    ObjectHandle current = base;
    for (int32 depth = 0; depth < MaxAttachChain && !current.IsNull(); ++depth) {
        auto simulating =
            world.With<PrimitiveComponent>(current, [](PrimitiveComponent& primitive) noexcept {
                return primitive.IsSimulatingPhysics();
            });
        if (simulating && simulating.Value()) {
            return true;
        }

        auto parent = world.With<SceneComponent>(
            current, [](SceneComponent& scene) noexcept { return scene.Parent(); });
        current = parent ? parent.Value() : ObjectHandle{};
    }

    return false;
}

ObjectHandle CharacterMovementComponent::AttachmentRootOf(ObjectHandle component) const noexcept {
    // UE GetAttachmentRoot: 부모가 없는 조상이다.
    if (component.IsNull() || !HasWorld()) {
        return component;
    }

    World& world = GetWorld();
    ObjectHandle current = component;
    for (int32 depth = 0; depth < MaxAttachChain; ++depth) {
        auto parent = world.With<SceneComponent>(
            current, [](SceneComponent& scene) noexcept { return scene.Parent(); });
        if (!parent || parent.Value().IsNull()) {
            break;
        }

        current = parent.Value();
    }

    return current;
}

void CharacterMovementComponent::MoveCapsuleDirect(const Vec3d& delta, bool sweep) noexcept {
    // UE UpdatedComponent->MoveComponent(..., TeleportPhysics): 평면 제약을 거치지 않는다.
    if (UpdatedComponent().IsNull() || !HasWorld()) {
        return;
    }

    MoveOptions teleport;
    teleport.teleport = TeleportMode::TeleportPhysics;
    (void)GetWorld().With<PrimitiveComponent>(
        UpdatedComponent(), [&](PrimitiveComponent& primitive) noexcept {
            return primitive.MoveComponent(delta, primitive.WorldQuaternion(), sweep, nullptr,
                                           teleport);
        });
}

void CharacterMovementComponent::RemoveBaseTickPrerequisites() noexcept {
    if (HasWorld()) {
        World& world = GetWorld();
        for (const ObjectHandle prerequisite : baseTickPrerequisites_) {
            (void)world.RemoveTickPrerequisite({Handle()}, {prerequisite},
                                               TickEdgeSource::Framework);
        }
    }

    baseTickPrerequisites_.Clear();
}

void CharacterMovementComponent::AddBaseTickPrerequisites(ObjectHandle base) noexcept {
    // UE MovementBaseUtility::AddTickDependency: base 컴포넌트, 소유 Actor, 소유 Actor의 Tick하는
    // 컴포넌트 가운데 이 컴포넌트보다 늦지 않은 단계의 것을 앞에 둔다(늦은 단계를 걸면 이쪽이
    // 그 단계로 밀린다).
    World& world = GetWorld();
    const TickPhase ownPhase = GetTickSettings().phase;
    const ObjectHandle character = CharacterOwner();
    const auto addIfEarlier = [&](ObjectHandle prerequisite, const TickSettings& tick) noexcept {
        if (prerequisite.IsNull() || prerequisite == Handle() || prerequisite == character ||
            !tick.tick || tick.phase > ownPhase) {
            return;
        }

        if (world.AddTickPrerequisite({Handle()}, {prerequisite}, TickEdgeSource::Framework) &&
            !baseTickPrerequisites_.TryPushBack(prerequisite)) {
            // 기록을 못 하면 뗄 수 없으니 걸지 않는다.
            (void)world.RemoveTickPrerequisite({Handle()}, {prerequisite},
                                               TickEdgeSource::Framework);
        }
    };
    (void)world.With<Component>(base, [&](Component& component) noexcept {
        addIfEarlier(base, component.GetTickSettings());
    });
    auto owner = world.With<SceneComponent>(
        base, [](SceneComponent& scene) noexcept { return scene.GetOwner(); });
    if (!owner || owner.Value().IsNull() || owner.Value() == character) {
        return;
    }

    (void)world.With<Actor>(owner.Value(), [&](Actor& actor) noexcept {
        addIfEarlier(owner.Value(), actor.GetTickSettings());
        for (const ObjectHandle sibling : actor.Components()) {
            if (sibling == base) {
                continue;
            }

            (void)world.With<Component>(sibling, [&](Component& component) noexcept {
                addIfEarlier(sibling, component.GetTickSettings());
            });
        }
    });
}

Vec3d CharacterMovementComponent::MovementBaseVelocity(ObjectHandle base) const noexcept {
    // UE GetMovementBaseVelocity: 컴포넌트 속도 → 소유 Actor root 속도 → body 속도.
    if (!IsDynamicBase(base)) {
        return Vec3d();
    }

    World& world = GetWorld();
    Vec3d velocity;
    ObjectHandle owner;
    (void)world.With<SceneComponent>(base, [&](SceneComponent& scene) noexcept {
        velocity = scene.ComponentVelocity();
        owner = scene.GetOwner();
    });
    if (velocity.LengthSquared() == 0.0 && !owner.IsNull()) {
        auto root =
            world.With<Actor>(owner, [](Actor& actor) noexcept { return actor.RootComponent(); });
        if (root && !root.Value().IsNull()) {
            auto rootVelocity =
                world.With<SceneComponent>(root.Value(), [](SceneComponent& scene) noexcept {
                    return scene.ComponentVelocity();
                });
            if (rootVelocity) {
                velocity = rootVelocity.Value();
            }
        }
    }

    if (velocity.LengthSquared() == 0.0) {
        auto bodyVelocity =
            world.With<PrimitiveComponent>(base, [](PrimitiveComponent& primitive) noexcept {
                return primitive.GetPhysicsLinearVelocity();
            });
        if (bodyVelocity) {
            velocity = bodyVelocity.Value();
        }
    }

    return velocity;
}

Vec3d CharacterMovementComponent::MovementBaseTangentialVelocity(
    ObjectHandle base, const Vec3d& worldLocation) const noexcept {
    // UE GetMovementBaseTangentialVelocity: ω × (위치 − base 위치).
    if (!IsDynamicBase(base)) {
        return Vec3d();
    }

    auto angular =
        GetWorld().With<PrimitiveComponent>(base, [](PrimitiveComponent& primitive) noexcept {
            return primitive.GetPhysicsAngularVelocityInRadians();
        });
    if (!angular || angular.Value().IsNearlyZero(KindaSmallNumber)) {
        return Vec3d();
    }

    Vec3d baseLocation;
    Quatd baseRotation;
    if (!MovementBaseTransform(base, baseLocation, baseRotation)) {
        return Vec3d();
    }

    return Cross(angular.Value(), worldLocation - baseLocation);
}

void CharacterMovementComponent::SetBase(ObjectHandle base) noexcept {
    // UE CMC::SetBase → ACharacter::SetBase.
    if (base == movementBase_ || CharacterOwner().IsNull() || !HasWorld()) {
        return;
    }

    World& world = GetWorld();
    const ObjectHandle character = CharacterOwner();
    // 자기 자신이나 자기 위에 선 캐릭터를 base로 삼지 않는다(고리).
    if (!base.IsNull()) {
        auto baseOwner = world.With<SceneComponent>(
            base, [](SceneComponent& scene) noexcept { return scene.GetOwner(); });
        ObjectHandle loop = baseOwner ? baseOwner.Value() : ObjectHandle{};
        constexpr int32 MaxBaseChain = 64;
        for (int32 depth = 0; depth < MaxBaseChain && !loop.IsNull(); ++depth) {
            if (loop == character) {
                return;
            }

            auto next = world.With<Character>(loop, [&world](Character& value) noexcept {
                auto base = world.With<CharacterMovementComponent>(
                    value.CharacterMovementHandle(),
                    [](CharacterMovementComponent& movement) noexcept {
                        return movement.MovementBase();
                    });
                if (!base || base.Value().IsNull()) {
                    return ObjectHandle{};
                }

                auto owner = world.With<SceneComponent>(
                    base.Value(), [](SceneComponent& scene) noexcept { return scene.GetOwner(); });
                return owner ? owner.Value() : ObjectHandle{};
            });
            loop = next ? next.Value() : ObjectHandle{};
        }
    }

    // Tick 간선: 옛 base 쪽 간선을 떼고, 새 base가 Movable이면 다시 건다.
    RemoveBaseTickPrerequisites();
    movementBase_ = base;
    if (!base.IsNull() && IsDynamicBase(base)) {
        AddBaseTickPrerequisites(base);
    }

    if (!movementBase_.IsNull()) {
        SaveBaseLocation();
    } else {
        currentFloor_.Clear();
    }

    CallCharacter(world, character, [](Character& value) noexcept { value.NotifyBaseChanged(); });
}

void CharacterMovementComponent::SaveBaseLocation() noexcept {
    // UE SaveBaseLocation: base 자세를 기억한다(상대 위치 복제는 CR28).
    if (!HasValidData()) {
        return;
    }

    (void)MovementBaseTransform(movementBase_, oldBaseLocation_, oldBaseQuat_);
}

void CharacterMovementComponent::MaybeUpdateBasedMovement(double deltaSeconds) noexcept {
    // UE MaybeUpdateBasedMovement: Movable base만 따라간다(시뮬레이션 base도 여기서 — 35.13절 1).
    if (IsDynamicBase(movementBase_)) {
        UpdateBasedMovement(deltaSeconds);
    }
}

void CharacterMovementComponent::UpdateBasedMovement(double) noexcept {
    // UE UpdateBasedMovement(bFastAttachedMove·bBasedMovementIgnorePhysicsBase 분기 제외).
    if (!HasValidData() || movementBase_.IsNull() || !IsDynamicBase(movementBase_)) {
        return;
    }

    Vec3d newBaseLocation;
    Quatd newBaseQuat;
    if (!MovementBaseTransform(movementBase_, newBaseLocation, newBaseQuat)) {
        // base가 사라졌다.
        SetBase({});
        return;
    }

    World& world = GetWorld();
    const ObjectHandle character = CharacterOwner();
    Quatd deltaQuat = Quatd::Identity();
    const bool rotationChanged = !QuatEquals(oldBaseQuat_, newBaseQuat, BaseRotationTolerance);
    if (rotationChanged) {
        deltaQuat = newBaseQuat * oldBaseQuat_.Conjugate();
    }

    if (rotationChanged || !(oldBaseLocation_ == newBaseLocation)) {
        Quatd finalQuat = UpdatedRotation();
        if (rotationChanged && !settings_.ignoreBaseRotation) {
            // base가 돈 만큼 돈다(FaceRotation — Controller 회전을 쓰는 축이면 그쪽).
            const Quatd pawnOldQuat = UpdatedRotation();
            const Quatd targetQuat = deltaQuat * finalQuat;
            auto targetResult = Rotator<double>::TryFromQuaternion(targetQuat);
            Rotator<double> targetRotator = targetResult ? targetResult.Value() : Rotator<double>();
            CallCharacter(world, character, [&](Character& value) noexcept {
                value.FaceRotation(targetRotator, 0.0);
            });
            finalQuat = UpdatedRotation();
            if (QuatEquals(pawnOldQuat, finalQuat, PawnRotationTolerance)) {
                // FaceRotation이 돌리지 않았으면 이동 방향 회전 규칙대로 직접 돈다.
                if (settings_.orientRotationToMovement ||
                    (settings_.useControllerDesiredRotation && HasController())) {
                    if (!hasCustomGravity_) {
                        targetRotator.pitch = 0.0;
                        targetRotator.roll = 0.0;
                    }

                    (void)MoveUpdatedComponent(Vec3d(), targetRotator.ToQuaternion(), false,
                                               nullptr, TeleportMode::None);
                    finalQuat = UpdatedRotation();
                }
            }

            if (HasController()) {
                const Quatd pawnDelta = finalQuat * pawnOldQuat.Conjugate();
                auto finalResult = Rotator<double>::TryFromQuaternion(finalQuat);
                auto deltaResult = Rotator<double>::TryFromQuaternion(pawnDelta);
                Rotator<double> finalRotation =
                    finalResult ? finalResult.Value() : Rotator<double>();
                UpdateBasedRotation(finalRotation,
                                    deltaResult ? deltaResult.Value() : Rotator<double>());
                finalQuat = UpdatedRotation();
            }
        }

        Vec3d newWorldPosition;
        const Vec3d location = UpdatedLocation();
        if (hasCustomGravity_) {
            const Vec3d rotationRadius = location - newBaseLocation;
            const Vec3d rotationDelta = deltaQuat.RotateVector(rotationRadius) - rotationRadius;
            const Vec3d linearDelta = newBaseLocation - oldBaseLocation_;
            newWorldPosition = ConstrainLocationToPlane(location + rotationDelta + linearDelta);
        } else {
            // capsule 바닥점을 base 공간에서 옮긴다.
            double radius = 0.0;
            double halfHeight = 0.0;
            (void)CapsuleSize(radius, halfHeight);
            const Vec3d baseOffset(0.0, 0.0, halfHeight);
            const Vec3d localBase =
                oldBaseQuat_.Conjugate().RotateVector(location - baseOffset - oldBaseLocation_);
            newWorldPosition = ConstrainLocationToPlane(newBaseQuat.RotateVector(localBase) +
                                                        newBaseLocation + baseOffset);
        }

        Vec3d deltaPosition = ConstrainDirectionToPlane(newWorldPosition - location);
        // base가 위아래로만 움직였으면 수평 오차를 넣지 않는다.
        const Vec3d baseMoveDelta = newBaseLocation - oldBaseLocation_;
        if (!rotationChanged && baseMoveDelta.x == 0.0 && baseMoveDelta.y == 0.0) {
            deltaPosition.x = 0.0;
            deltaPosition.y = 0.0;
        }

        // base Actor와의 충돌은 무시한다(UE MOVECOMP_IgnoreBases — 직접 base Actor만, 35.13절 5).
        HitResult moveOnBaseHit;
        const Vec3d oldLocation = UpdatedLocation();
        auto baseOwner = world.With<SceneComponent>(
            movementBase_, [](SceneComponent& scene) noexcept { return scene.GetOwner(); });
        const ObjectHandle baseActor = baseOwner ? baseOwner.Value() : ObjectHandle{};
        bool addedIgnore = false;
        if (!baseActor.IsNull()) {
            (void)world.With<PrimitiveComponent>(
                UpdatedComponent(), [&](PrimitiveComponent& primitive) noexcept {
                    bool already = false;
                    for (const ObjectHandle ignored : primitive.MoveIgnoreActors()) {
                        already = already || ignored == baseActor;
                    }

                    addedIgnore =
                        !already && primitive.IgnoreActorWhenMoving(baseActor, true).IsOk();
                });
        }

        (void)MoveUpdatedComponent(deltaPosition, finalQuat, true, &moveOnBaseHit,
                                   TeleportMode::None);
        if (addedIgnore) {
            (void)world.With<PrimitiveComponent>(
                UpdatedComponent(), [&](PrimitiveComponent& primitive) noexcept {
                    (void)primitive.IgnoreActorWhenMoving(baseActor, false);
                });
        }

        if (!(UpdatedLocation() - (oldLocation + deltaPosition)).IsNearlyZero(KindaSmallNumber)) {
            OnUnableToFollowBaseMove(deltaPosition, oldLocation, moveOnBaseHit);
        }
    }

    // 떨어지는 동안 base에 머물면 아래에 그 base가 없을 때 떠난다.
    if (IsFalling() && settings_.stayBasedInAir) {
        FindFloorResult floor;
        double radius = 0.0;
        double halfHeight = 0.0;
        (void)CapsuleSize(radius, halfHeight);
        ComputeFloorDist(UpdatedLocation(), settings_.stayBasedInAirHeight,
                         settings_.stayBasedInAirHeight, floor, radius, nullptr);
        // 같은 base인지는 attachment root로 본다(UE).
        if (floor.hitResult.component.IsNull() ||
            !(AttachmentRootOf(floor.hitResult.component) == AttachmentRootOf(movementBase_))) {
            ApplyImpartedMovementBaseVelocity();
            SetBase({});
        }
    }
}

void CharacterMovementComponent::UpdateBasedRotation(
    Rotator<double>& finalRotation, const Rotator<double>& reducedRotation) noexcept {
    // UE UpdateBasedRotation: Controller control rotation에도 base 회전을 더한다(roll은 둔다).
    const ObjectHandle controller = ControllerHandle();
    finalRotation.roll = 0.0;
    if (controller.IsNull() || !HasWorld()) {
        return;
    }

    auto currentRotator = Rotator<double>::TryFromQuaternion(UpdatedRotation());
    finalRotation.roll = currentRotator ? currentRotator.Value().roll : 0.0;
    const bool ignore = settings_.ignoreBaseRotation;
    (void)GetWorld().With<Controller>(controller, [&](Controller& value) noexcept {
        Rotator<double> control = value.ControlRotation();
        const double controllerRoll = control.roll;
        if (!ignore) {
            control = Rotator<double>(control.pitch + reducedRotation.pitch,
                                      control.yaw + reducedRotation.yaw,
                                      control.roll + reducedRotation.roll);
        }

        control.roll = controllerRoll;
        value.SetControlRotation(control);
    });
}

void CharacterMovementComponent::OnUnableToFollowBaseMove(const Vec3d&, const Vec3d&,
                                                          const HitResult&) noexcept {
    // UE OnUnableToFollowBaseMove: 기본은 비었다.
}

Vec3d CharacterMovementComponent::GetImpartedMovementBaseVelocity() const noexcept {
    // UE GetImpartedMovementBaseVelocity.
    Vec3d result;
    if (CharacterOwner().IsNull() || !IsDynamicBase(movementBase_)) {
        return result;
    }

    Vec3d baseVelocity = MovementBaseVelocity(movementBase_);
    if (settings_.impartBaseAngularVelocity) {
        double radius = 0.0;
        double halfHeight = 0.0;
        (void)CapsuleSize(radius, halfHeight);
        const Vec3d characterBase = UpdatedLocation() + gravityDirection_ * halfHeight;
        baseVelocity = baseVelocity + MovementBaseTangentialVelocity(movementBase_, characterBase);
    }

    if (settings_.impartBaseVelocityX) {
        result.x = baseVelocity.x;
    }

    if (settings_.impartBaseVelocityY) {
        result.y = baseVelocity.y;
    }

    if (settings_.impartBaseVelocityZ) {
        result.z = baseVelocity.z;
    }

    return result;
}

void CharacterMovementComponent::ApplyImpartedMovementBaseVelocity() noexcept {
    // UE ApplyImpartedMovementBaseVelocity(감쇠 반감기 0 — 바로 더하고 남기지 않는다).
    velocity_ = velocity_ + GetImpartedMovementBaseVelocity();
}

void CharacterMovementComponent::JumpOff(ObjectHandle) noexcept {
    // UE JumpOff: 무작위 수평 방향으로 최대 속도 0.85까지, 위로 jumpOffJumpZFactor × jumpZVelocity.
    if (performingJumpOff_) {
        return;
    }

    performingJumpOff_ = true;
    if (!CharacterOwner().IsNull()) {
        const double maxSpeed = MaxSpeed() * JumpOffSpeedFraction;
        const double angle = math::DegreesToRadians(random_.NextDouble01() * 360.0);
        const Vec3d direction = RotateWorldToGravity(component_checks::SafeNormal(
            Vec3d(math::Cos(angle), math::Sin(angle), JumpOffUpComponent)));
        velocity_ = velocity_ + direction * maxSpeed;
        if (ProjectToGravityFloor(velocity_).Length() > maxSpeed) {
            velocity_ = component_checks::SafeNormal(velocity_) * maxSpeed;
        }

        SetGravitySpaceZ(velocity_, settings_.jumpOffJumpZFactor * settings_.jumpZVelocity);
        SetMovementMode(MovementMode::Falling);
    }

    performingJumpOff_ = false;
}

// --- 물리 상호작용(UE
// ApplyImpactPhysicsForces·ApplyDownwardForce·ApplyRepulsionForce·CapsuleTouched) ---

void CharacterMovementComponent::ApplyImpactPhysicsForces(const HitResult& impact,
                                                          const Vec3d& impactAcceleration,
                                                          const Vec3d& impactVelocity) noexcept {
    if (!settings_.enablePhysicsInteraction || !impact.blockingHit || impact.component.IsNull() ||
        !HasWorld()) {
        return;
    }

    const double maxSpeed = MaxSpeed();
    const CharacterMovementSettings& s = settings_;
    const Vec3d gravityDirection = gravityDirection_;
    (void)GetWorld().With<PrimitiveComponent>(
        impact.component, [&](PrimitiveComponent& component) noexcept {
            if (!component.IsSimulatingPhysics()) {
                return;
            }

            Vec3d forcePoint = impact.impactPoint;
            const double bodyMass = math::Max(static_cast<double>(component.GetMass()), 1.0);
            if (s.pushForceUsingZOffset) {
                const ComponentBounds& bounds = component.Bounds();
                if (!bounds.boxExtent.IsNearlyZero(KindaSmallNumber)) {
                    // 작용점 높이를 bounds 중심 + 반 높이 × 배율로(중력 공간).
                    const double centerZ = Dot(bounds.origin, -gravityDirection);
                    const double extentZ = Dot(bounds.boxExtent, -gravityDirection);
                    forcePoint =
                        math::VectorPlaneProject(forcePoint, gravityDirection) -
                        gravityDirection * (centerZ + extentZ * s.pushForcePointZOffsetFactor);
                }
            }

            Vec3d force = impact.impactNormal * -1.0;
            double modifier = 1.0;
            const Vec3d componentVelocity = component.GetPhysicsLinearVelocity();
            const Vec3d virtualVelocity =
                impactAcceleration.LengthSquared() == 0.0
                    ? impactVelocity
                    : component_checks::SafeNormal(impactAcceleration) * maxSpeed;
            if (s.scalePushForceToVelocity && !componentVelocity.IsNearlyZero(KindaSmallNumber)) {
                const double dot = Dot(componentVelocity, virtualVelocity);
                if (dot > 0.0 && dot < 1.0) {
                    modifier *= dot;
                }
            }

            if (s.pushForceScaledToMass) {
                modifier *= bodyMass;
            }

            force = force * modifier;
            if (componentVelocity.IsNearlyZero(PushZeroVelocityTolerance)) {
                // 멈춘 body는 처음 미는 힘으로(UE CVar bApplyCharacterCollisionForceAsImpulse 거짓
                // — 힘 × 30).
                force = force * (s.initialPushForceFactor * InitialPushExtraForceFactor);
            } else {
                force = force * s.pushForceFactor;
            }

            component.AddForceAtLocation(force, forcePoint);
        });
}

void CharacterMovementComponent::ApplyDownwardForce(double) noexcept {
    // UE ApplyDownwardForce: 시뮬레이션하는 바닥에 무게를 싣는다.
    if (settings_.standingDownwardForceScale == 0.0 ||
        !currentFloor_.hitResult.IsValidBlockingHit() ||
        currentFloor_.hitResult.component.IsNull() || !HasWorld()) {
        return;
    }

    const Vec3d gravity = -gravityDirection_ * GravityZ();
    if (gravity.LengthSquared() == 0.0) {
        return;
    }

    const Vec3d force = gravity * (settings_.mass * settings_.standingDownwardForceScale);
    const Vec3d point = currentFloor_.hitResult.impactPoint;
    (void)GetWorld().With<PrimitiveComponent>(currentFloor_.hitResult.component,
                                              [&](PrimitiveComponent& base) noexcept {
                                                  if (base.IsSimulatingPhysics()) {
                                                      base.AddForceAtLocation(force, point);
                                                  }
                                              });
}

void CharacterMovementComponent::ApplyRepulsionForce(double deltaSeconds) noexcept {
    // UE ApplyRepulsionForce: 겹친 시뮬레이션 body를 밀거나 세운다.
    if (settings_.repulsionForce <= 0.0 || CharacterOwner().IsNull() ||
        UpdatedComponent().IsNull() || !HasWorld()) {
        return;
    }

    World& world = GetWorld();
    double capsuleRadius = 0.0;
    double capsuleHalfHeight = 0.0;
    if (!CapsuleSize(capsuleRadius, capsuleHalfHeight)) {
        return;
    }

    // 겹친 컴포넌트 목록을 복사한다(힘을 주는 동안 목록이 바뀔 수 있다).
    Array<ObjectHandle>& overlaps = repulsionOverlaps_;
    overlaps.Clear();
    (void)world.With<PrimitiveComponent>(
        UpdatedComponent(), [&](PrimitiveComponent& primitive) noexcept {
            (void)overlaps.TryAppend(primitive.OverlappingComponents());
        });
    if (overlaps.IsEmpty()) {
        return;
    }

    const double repulsionRadius = capsuleRadius * RepulsionRadiusScale;
    const Vec3d myLocation = UpdatedLocation();
    const Vec3d up = -gravityDirection_;
    const double halfCylinder = math::Max(0.0, capsuleHalfHeight - capsuleRadius);
    for (const ObjectHandle other : overlaps) {
        (void)world.With<PrimitiveComponent>(other, [&](PrimitiveComponent& body) noexcept {
            if (body.Mobility() != ComponentMobility::Movable || !body.IsSimulatingPhysics()) {
                return;
            }

            const Vec3d bodyLocation = body.WorldLocation();
            const Vec3d bodyVelocity = body.GetPhysicsLinearVelocity();
            // body에서 내 축(같은 높이)으로 긋는 선이 내 capsule에 닿는 점이다(UE
            // LineTraceComponent — 해석, 35.13절 2).
            const Vec3d target =
                ProjectToGravityFloor(myLocation) + GravitySpaceComponentZ(bodyLocation);
            const Vec3d horizontal = ProjectToGravityFloor(bodyLocation - myLocation);
            const double horizontalLength = horizontal.Length();
            const double height = Dot(bodyLocation - myLocation, up);
            bool hasHit = false;
            bool penetrating = false;
            Vec3d hitLocation = bodyLocation;
            if (math::Abs(height) <= halfCylinder) {
                hasHit = true;
                penetrating = horizontalLength <= capsuleRadius;
                hitLocation =
                    penetrating ? bodyLocation
                                : target + component_checks::SafeNormal(horizontal) * capsuleRadius;
            } else if (math::Abs(height) <= capsuleHalfHeight) {
                // 반구: 축 끝 중심 구와 수평선의 교점이다.
                const double capHeight = height > 0.0 ? halfCylinder : -halfCylinder;
                const double dz = height - capHeight;
                const double ringSquared = capsuleRadius * capsuleRadius - dz * dz;
                if (ringSquared >= 0.0) {
                    hasHit = true;
                    const double ring = math::Sqrt(ringSquared);
                    penetrating = horizontalLength <= ring;
                    hitLocation = penetrating
                                      ? bodyLocation
                                      : target + component_checks::SafeNormal(horizontal) * ring;
                }
            }

            if (!hasHit) {
                hitLocation = bodyLocation;
                penetrating = true;
            }

            const double distanceNow =
                ProjectToGravityFloor(hitLocation - bodyLocation).LengthSquared();
            const double distanceLater =
                ProjectToGravityFloor(hitLocation - (bodyLocation + bodyVelocity * deltaSeconds))
                    .LengthSquared();
            if (hasHit && distanceNow < RepulsionStopBodyDistance && !penetrating) {
                body.SetPhysicsLinearVelocity(Vec3d(), false);
            } else if (distanceLater <= distanceNow || penetrating) {
                Vec3d forceCenter = myLocation;
                if (hasHit) {
                    SetGravitySpaceZ(forceCenter, GravitySpaceZ(hitLocation));
                } else {
                    const double myZ = GravitySpaceZ(myLocation);
                    SetGravitySpaceZ(forceCenter,
                                     math::Clamp(GravitySpaceZ(bodyLocation),
                                                 myZ - capsuleHalfHeight, myZ + capsuleHalfHeight));
                }

                body.AddRadialForce(forceCenter, repulsionRadius,
                                    settings_.repulsionForce * settings_.mass,
                                    RadialFalloff::Constant);
            }
        });
    }
}

void CharacterMovementComponent::CapsuleTouched(ObjectHandle otherComponent) noexcept {
    // UE CapsuleTouched: 닿은 시뮬레이션 상대를 밀어낸다.
    if (!settings_.enablePhysicsInteraction || otherComponent.IsNull() || !HasWorld()) {
        return;
    }

    const Vec3d location = UpdatedLocation();
    const Vec3d horizontalVelocity = ProjectToGravityFloor(velocity_);
    const CharacterMovementSettings& s = settings_;
    (void)GetWorld().With<PrimitiveComponent>(
        otherComponent, [&](PrimitiveComponent& other) noexcept {
            if (!other.IsSimulatingPhysics()) {
                return;
            }

            Vec3d impulseDir = other.WorldLocation() - location;
            SetGravitySpaceZ(impulseDir, TouchImpulseUpComponent);
            impulseDir = (component_checks::SafeNormal(impulseDir) +
                          component_checks::SafeNormal(horizontalVelocity)) *
                         0.5;
            impulseDir = component_checks::SafeNormal(impulseDir);
            double factor = s.touchForceFactor;
            if (s.touchForceScaledToMass) {
                factor *= static_cast<double>(other.GetMass());
            }

            const double strength =
                math::Clamp(horizontalVelocity.Length() * factor,
                            s.minTouchForce > 0.0 ? s.minTouchForce : -BigNumber,
                            s.maxTouchForce > 0.0 ? s.maxTouchForce : BigNumber);
            other.AddImpulse(impulseDir * strength);
        });
}

void CharacterMovementComponent::SubscribeCapsuleTouch() noexcept {
    // 갱신 대상의 componentOverlapBegan을 구독한다(UE OnComponentBeginOverlap.AddUniqueDynamic).
    const ObjectHandle target = UpdatedComponent();
    if (target == touchSubscribedComponent_ || !HasWorld()) {
        return;
    }

    UnsubscribeCapsuleTouch();
    if (target.IsNull()) {
        return;
    }

    World* world = &GetWorld();
    const ObjectHandle self = Handle();
    auto added =
        world->With<PrimitiveComponent>(target, [&](PrimitiveComponent& primitive) noexcept {
            return primitive.componentOverlapBegan.TryAddLambda(
                [world, self](WeakObjectRef<PrimitiveComponent>, WeakObjectRef<Actor>,
                              WeakObjectRef<PrimitiveComponent> otherComponent, bool,
                              const HitResult&) noexcept {
                    const ObjectHandle other = otherComponent.Handle();
                    (void)world->With<CharacterMovementComponent>(
                        self, [other](CharacterMovementComponent& movement) noexcept {
                            movement.CapsuleTouched(other);
                        });
                });
        });
    if (added) {
        touchSubscription_ = added.Value();
        touchSubscribedComponent_ = target;
    }
}

void CharacterMovementComponent::UnsubscribeCapsuleTouch() noexcept {
    if (touchSubscribedComponent_.IsNull() || !HasWorld()) {
        touchSubscribedComponent_ = {};
        touchSubscription_ = {};
        return;
    }

    const DelegateHandle subscription = touchSubscription_;
    (void)GetWorld().With<PrimitiveComponent>(
        touchSubscribedComponent_, [subscription](PrimitiveComponent& primitive) noexcept {
            (void)primitive.componentOverlapBegan.Remove(subscription);
        });
    touchSubscribedComponent_ = {};
    touchSubscription_ = {};
}

} // namespace rocks

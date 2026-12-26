#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Component.generated.h>
#include <World/ComponentValueChecks.h>
#include <World/Movement/MovementComponent.generated.h>
#include <World/Movement/MovementComponent.h>
#include <World/Physics/RadialForceComponent.generated.h>
#include <World/Physics/RadialForceComponent.h>
#include <World/Physics/WorldCollision.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <World/WorldLog.h>

// 방사 힘 컴포넌트다(Docs/Design/EngineRuntime 36.4절 — UE RadialForceComponent.cpp:19–200).
namespace rocks {

namespace {

// UE 기본 대상 object type(RadialForceComponent.cpp:28–33)이다.
constexpr CollisionChannel DefaultObjectTypes[] = {
    CollisionChannel::Pawn, CollisionChannel::PhysicsBody, CollisionChannel::Vehicle,
    CollisionChannel::Destructible};

} // namespace

RadialForceComponent::RadialForceComponent(Allocator& allocator) noexcept
    : SceneComponent(allocator), objectTypesToAffect_(allocator) {
    TickSettings& tick = PrimaryTick();
    tick.tick = true;
    tick.phase = TickPhase::PrePhysics;
    if (!objectTypesToAffect_.TryAppend(Span<const CollisionChannel>(DefaultObjectTypes))) {
        Log::Error(LogWorld, "Radial force component could not allocate its default object types; "
                             "it affects nothing until object types are added");
    }
}

Result<void> RadialForceComponent::SetRadius(float radius) noexcept {
    if (!component_checks::NonNegative(radius)) {
        return component_checks::Invalid();
    }

    return AssignRadius(radius);
}

Result<void> RadialForceComponent::SetImpulseStrength(float strength) noexcept {
    if (!math::IsFinite(strength)) {
        return component_checks::Invalid();
    }

    return AssignImpulseStrength(strength);
}

Result<void> RadialForceComponent::SetForceStrength(float strength) noexcept {
    if (!math::IsFinite(strength)) {
        return component_checks::Invalid();
    }

    return AssignForceStrength(strength);
}

Result<void> RadialForceComponent::AddCollisionChannelToAffect(CollisionChannel channel) noexcept {
    if (objectTypesToAffect_.Contains(channel)) {
        return Result<void>::Success();
    }

    return objectTypesToAffect_.TryPushBack(channel);
}

void RadialForceComponent::RemoveCollisionChannelToAffect(CollisionChannel channel) noexcept {
    // UE TArray::Remove처럼 같은 값을 모두 지운다(편집·Prefab 값으로 중복이 들어올 수 있다).
    for (usize index = objectTypesToAffect_.Find(channel);
         index != Array<CollisionChannel>::NotFound; index = objectTypesToAffect_.Find(channel)) {
        (void)objectTypesToAffect_.TryRemoveAt(index);
    }
}

void RadialForceComponent::FireImpulse() noexcept {
    Apply(Push::Impulse);
}

void RadialForceComponent::OnTick(const TickContext&) noexcept {
    if (IsEnabled()) {
        Apply(Push::Force);
    }
}

void RadialForceComponent::Apply(Push push) noexcept {
    if (!HasWorld()) {
        return;
    }

    // 36.6절 ERD97: 질의할 때 채널 bit 합을 만든다. 비면 대상이 없다(ByObjectTypes(0)은 WorldStatic
    // 질의라 그대로 쓰지 않는다).
    uint64 objectTypes = 0;
    for (const CollisionChannel channel : objectTypesToAffect_) {
        objectTypes |= CollisionObjectTypeBit(channel);
    }

    if (objectTypes == 0) {
        return;
    }

    World& world = GetWorld();
    const Vec3d origin = WorldLocation();
    const double radius = static_cast<double>(radius_);
    const ObjectHandle owner[] = {GetOwner()};
    QueryParams params;
    if (ignoreOwningActor_) {
        params.ignoreActors = owner;
    }

    // 컴포넌트마다 한 번만 민다(UE AffectedComponents.AddUnique). multiBodyOverlap 컴포넌트는
    // OverlapAll이 body(item)마다 결과를 낸다(PhysicsModule 9.4절).
    Array<OverlapResult> overlaps(objectTypesToAffect_.GetAllocator());
    Array<ObjectHandle> affected(objectTypesToAffect_.GetAllocator());
    auto found = OverlapAll(world, origin, Quatd::Identity(), CollisionShape::Sphere(radius),
                            QueryFilter::ByObjectTypes(objectTypes), params, overlaps);
    if (!found) {
        Log::Warning(LogWorld, "Radial force component overlap query failed to allocate results");
        return;
    }

    const double strength =
        static_cast<double>(push == Push::Force ? forceStrength_ : impulseStrength_);
    for (const OverlapResult& overlap : overlaps) {
        if (affected.Contains(overlap.component)) {
            continue;
        }

        if (auto added = affected.TryPushBack(overlap.component); !added) {
            Log::Warning(LogWorld,
                         "Radial force component stopped early: tracking affected components "
                         "failed to allocate");
            return;
        }

        bool forwardToMovement = false;
        auto applied = world.With<PrimitiveComponent>(
            overlap.component, [&](PrimitiveComponent& primitive) noexcept {
                if (push == Push::Force) {
                    primitive.AddRadialForce(origin, radius, strength, falloff_);
                    forwardToMovement = !primitive.GetIgnoreRadialForce();
                } else {
                    primitive.AddRadialImpulse(origin, radius, strength, falloff_,
                                               impulseVelocityChange_);
                    forwardToMovement = !primitive.GetIgnoreRadialImpulse();
                }
            });
        if (!applied || !forwardToMovement || overlap.actor.IsNull()) {
            continue;
        }

        // 그 Primitive를 갱신 대상으로 둔 소유 Actor의 첫 이동 컴포넌트다(UE GetComponents 순회).
        // 찾기는 읽기만 하고, virtual 호출은 Actor 컴포넌트 목록을 빌리지 않은 채 한다(재정의가
        // 컴포넌트를 더하거나 빼도 목록 Span이 무효가 되지 않게).
        ObjectHandle target;
        (void)world.With<Actor>(overlap.actor, [&](Actor& actor) noexcept {
            for (const ObjectHandle component : actor.Components()) {
                auto updates = world.With<MovementComponent>(
                    component, [&](MovementComponent& movement) noexcept {
                        return movement.UpdatedComponent() == overlap.component;
                    });
                if (updates && updates.Value()) {
                    target = component;
                    break;
                }
            }
        });
        if (target.IsNull()) {
            continue;
        }

        (void)world.With<MovementComponent>(target, [&](MovementComponent& movement) noexcept {
            if (push == Push::Force) {
                movement.AddRadialForce(origin, radius, strength, falloff_);
            } else {
                movement.AddRadialImpulse(origin, radius, strength, falloff_,
                                          impulseVelocityChange_);
            }
        });
    }
}

#if ROCKS_WITH_EDITOR_DATA
Result<void> RadialForceComponent::SettleEditedField(Guid field) noexcept {
    using Type = GeneratedType<RadialForceComponent>;
    if (field == Type::NotifyId<&RadialForceComponent::radius_>()) {
        return AssignRadius(math::Max(radius_, 0.0f));
    }

    return SceneComponent::SettleEditedField(field);
}
#endif

} // namespace rocks

#include <Core/Math/MathUtility.h>
#include <World/Component.generated.h>
#include <World/ComponentValueChecks.h>
#include <World/Physics/PhysicsThrusterComponent.generated.h>
#include <World/Physics/PhysicsThrusterComponent.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

// 추력 컴포넌트다(Docs/Design/EngineRuntime 36.2절 — UE PhysicsThruster.cpp:15–55).
namespace rocks {

PhysicsThrusterComponent::PhysicsThrusterComponent(Allocator& allocator) noexcept
    : SceneComponent(allocator) {
    // UE TG_PrePhysics(PhysicsThruster.cpp:19).
    TickSettings& tick = PrimaryTick();
    tick.tick = true;
    tick.phase = TickPhase::PrePhysics;
}

Result<void> PhysicsThrusterComponent::SetThrustStrength(float strength) noexcept {
    if (!math::IsFinite(strength)) {
        return component_checks::Invalid();
    }

    thrustStrength_ = strength;
    return Result<void>::Success();
}

void PhysicsThrusterComponent::OnTick(const TickContext&) noexcept {
    const ObjectHandle parent = Parent();
    if (!IsEnabled() || parent.IsNull()) {
        return;
    }

    // UE TransformVectorNoScale(−X): 회전만 쓴다.
    const Vec3d force = WorldQuaternion().RotateVector(Vec3d(-1.0, 0.0, 0.0)) *
                        static_cast<double>(thrustStrength_);
    const Vec3d location = WorldLocation();
    // 부모가 Primitive가 아니면 With가 실패하고 아무것도 하지 않는다(UE Cast 실패).
    (void)GetWorld().With<PrimitiveComponent>(parent, [&](PrimitiveComponent& base) noexcept {
        base.AddForceAtLocation(force, location);
    });
}

} // namespace rocks

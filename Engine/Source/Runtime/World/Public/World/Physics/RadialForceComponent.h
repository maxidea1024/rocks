#pragma once

#include <Base/Compiler.h>
#include <Collision/CollisionTypes.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <World/Physics/RadialFalloff.h>
#include <World/SceneComponent.h>

namespace rocks {

// 반경 안 body와 그 이동 컴포넌트를 바깥으로 미는 컴포넌트다(UE URadialForceComponent —
// Docs/Design/EngineRuntime 36.4절). 대상은 자기 위치의 반경 구와 겹치는 컴포넌트 가운데 object
// type이 objectTypesToAffect에 있는 것이다.
// - 켜져 있으면 PrePhysics Tick마다 대상 Primitive에 AddRadialForce(forceStrength)를 주고, 소유
//   Actor의 이동 컴포넌트 가운데 그 Primitive를 갱신 대상으로 둔 첫 것에도 AddRadialForce를 준다
//   (Primitive가 ignoreRadialForce면 이동 컴포넌트는 건너뛴다 — 36.8절 3항).
// - FireImpulse는 켜짐과 무관하게 같은 대상에 AddRadialImpulse(impulseStrength)를 한 번 준다.
// 거리 감쇠·질량 중심 기준·Static·Kinematic 무시는 PrimitiveComponent가 한다.
//
// 사용 예:
//   world.With<RadialForceComponent>(blast, [](RadialForceComponent& value) {
//       (void)value.SetRadius(500.0f);
//       value.SetFalloff(RadialFalloff::Linear);
//       value.FireImpulse();
//   });
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Radial Force", Category = "Physics")
class ROCKS_WORLD_API RadialForceComponent : public SceneComponent {
    ROCKS_GENERATED_BODY()

public:
    // UE RadialForceComponent.cpp:19–33 기본값이다.
    static constexpr float DefaultRadius = 200.0f; // cm
    static constexpr float DefaultImpulseStrength = 1000.0f;
    static constexpr float DefaultForceStrength = 10.0f;

    explicit RadialForceComponent(Allocator& allocator) noexcept;

    float Radius() const noexcept {
        return radius_;
    }

    // 오류: 비유한·음수.
    Result<void> SetRadius(float radius) noexcept;

    RadialFalloff Falloff() const noexcept {
        return falloff_;
    }

    void SetFalloff(RadialFalloff falloff) noexcept {
        ChangeField(&RadialForceComponent::AssignFalloff, falloff);
    }

    float ImpulseStrength() const noexcept {
        return impulseStrength_;
    }

    // 충격량 크기(kg·cm/s, impulseVelocityChange면 cm/s)다. 오류: 비유한.
    Result<void> SetImpulseStrength(float strength) noexcept;

    bool IsImpulseVelocityChange() const noexcept {
        return impulseVelocityChange_;
    }

    void SetImpulseVelocityChange(bool velocityChange) noexcept {
        ChangeField(&RadialForceComponent::AssignImpulseVelocityChange, velocityChange);
    }

    bool IgnoresOwningActor() const noexcept {
        return ignoreOwningActor_;
    }

    void SetIgnoreOwningActor(bool ignore) noexcept {
        ChangeField(&RadialForceComponent::AssignIgnoreOwningActor, ignore);
    }

    float ForceStrength() const noexcept {
        return forceStrength_;
    }

    // 지속 힘 크기(kg·cm/s²)다. 오류: 비유한.
    Result<void> SetForceStrength(float strength) noexcept;

    Span<const CollisionChannel> ObjectTypesToAffect() const noexcept {
        return objectTypesToAffect_.View();
    }

    // 대상 object type을 더한다(이미 있으면 그대로 — UE AddUnique). 오류: 할당 실패.
    Result<void> AddCollisionChannelToAffect(CollisionChannel channel) noexcept;
    // 대상 object type을 뺀다(없으면 그대로).
    void RemoveCollisionChannelToAffect(CollisionChannel channel) noexcept;

    // 반경 안 대상에 충격량을 한 번 준다(UE FireImpulse). World에 물리 장면이 없으면 아무것도 하지
    // 않는다.
    void FireImpulse() noexcept;

protected:
    void OnTick(const TickContext& context) noexcept override;

#if ROCKS_WITH_EDITOR_DATA
    Result<void> SettleEditedField(Guid field) noexcept override;
#endif

private:
    enum class Push : uint8 {
        Force,
        Impulse
    };

    void Apply(Push push) noexcept;

    ROCKS_PROPERTY(ReadOnly, Notify, Name = "radius", Edit, Category = "RadialForceComponent",
                   Min = 0, Units = "Centimeters", Help = "Radius of the affected sphere.")
    float radius_ = DefaultRadius;
    ROCKS_SETTER(AssignRadius, radius_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "falloff", Edit, Category = "RadialForceComponent",
                   Help = "How the strength falls off with distance.")
    RadialFalloff falloff_ = RadialFalloff::Constant;
    ROCKS_SETTER(AssignFalloff, falloff_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "impulseStrength", Edit, Category = "Impulse",
                   Help = "Impulse applied by FireImpulse.")
    float impulseStrength_ = DefaultImpulseStrength;
    ROCKS_SETTER(AssignImpulseStrength, impulseStrength_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "impulseVelocityChange", Edit, Category = "Impulse",
                   Help = "Treat the impulse strength as a velocity change.")
    bool impulseVelocityChange_ = false;
    ROCKS_SETTER(AssignImpulseVelocityChange, impulseVelocityChange_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "ignoreOwningActor", Edit, Category = "Impulse",
                   Help = "Do not affect components of the owning actor.")
    bool ignoreOwningActor_ = false;
    ROCKS_SETTER(AssignIgnoreOwningActor, ignoreOwningActor_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "forceStrength", Edit, Category = "Force",
                   Help = "Force applied every tick while enabled.")
    float forceStrength_ = DefaultForceStrength;
    ROCKS_SETTER(AssignForceStrength, forceStrength_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "objectTypesToAffect", Edit,
                   Category = "RadialForceComponent",
                   Help = "Object types affected by the force and the impulse.")
    Array<CollisionChannel> objectTypesToAffect_;
    ROCKS_SETTER(AssignObjectTypesToAffect, objectTypesToAffect_)
};

} // namespace rocks

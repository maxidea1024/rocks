#pragma once

#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <World/SceneComponent.h>

namespace rocks {

// 부착 부모 Primitive에 자기 −X 방향 추력을 주는 컴포넌트다(UE UPhysicsThrusterComponent —
// Docs/Design/EngineRuntime 36.2절). 켜져 있고(IsEnabled) 부착 부모가 PrimitiveComponent면
// PrePhysics Tick마다 thrustStrength × (월드 회전 · −X) 힘을 자기 월드 위치에 준다(scale은 보지
// 않는다). 부모가 없거나 Primitive가 아니면 아무것도 하지 않는다. 힘은 그 프레임의 모든 고정 스텝에
// 작용한다.
//
// 사용 예:
//   auto thruster = world.AddComponent<PhysicsThrusterComponent>(rocket);
//   world.With<PhysicsThrusterComponent>(thruster.Value(), [&](PhysicsThrusterComponent& value) {
//       (void)value.AttachTo(hull);              // 시뮬레이션하는 Primitive
//       (void)value.SetThrustStrength(5.0e5f);   // kg·cm/s²
//   });
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Physics Thruster", Category = "Physics")
class ROCKS_WORLD_API PhysicsThrusterComponent : public SceneComponent {
    ROCKS_GENERATED_BODY()

public:
    // 기본 추력(kg·cm/s² — UE PhysicsThruster.cpp:20)이다.
    static constexpr float DefaultThrustStrength = 100.0f;

    explicit PhysicsThrusterComponent(Allocator& allocator) noexcept;

    float ThrustStrength() const noexcept {
        return thrustStrength_;
    }

    // 추력 크기(kg·cm/s²)다. 음수는 +X로 민다(UE와 같다). 오류: 비유한.
    Result<void> SetThrustStrength(float strength) noexcept;

protected:
    void OnTick(const TickContext& context) noexcept override;

private:
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "thrustStrength", Edit, Category = "Physics",
                   Help = "Thrust force along -X applied to the attach parent (kg cm/s^2).")
    float thrustStrength_ = DefaultThrustStrength;
    ROCKS_SETTER(AssignThrustStrength, thrustStrength_)
};

} // namespace rocks

#pragma once

#include <Base/Compiler.h>
#include <Collision/CollisionTypes.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <World/SceneComponent.h>

namespace rocks {

// 자기 +X로 구를 쓸어 닿은 거리만큼 부착 부모 Primitive를 되미는 ray 스프링이다(UE
// UPhysicsSpringComponent — Docs/Design/EngineRuntime 36.3절). PostPhysics Tick마다 켜져 있고 부착
// 부모가 PrimitiveComponent면 시작(자기 위치)에서 쉬는 점까지 springRadius 구를 springChannel로
// 쓸고, 닿으면 방향 × (−stiffness × 압축 − damping × 압축 속도) × 부모 질량의 힘을 시작점에
// 준다(stiffness는 질량당 값이다). 닿지 않으면 압축은 0이다. 그다음 자식 컴포넌트를 모두 현재
// 끝점으로 옮긴다(바퀴 표시 등).
//
// 사용 예:
//   world.With<PhysicsSpringComponent>(spring, [&](PhysicsSpringComponent& value) {
//       (void)value.AttachTo(chassis);
//       (void)value.SetRelativeRotation(Rotator<double>(-90.0, 0.0, 0.0).ToQuaternion()); // 아래로
//       (void)value.SetSpringLengthAtRest(60.0f);
//   });
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Physics Spring", HiddenInPicker)
class ROCKS_WORLD_API PhysicsSpringComponent : public SceneComponent {
    ROCKS_GENERATED_BODY()

public:
    // UE PhysicsSpring 생성자 기본값과 ClampMin(PhysicsSpringComponent.h:32·36)이다.
    static constexpr float DefaultSpringStiffness = 25.0f;
    static constexpr float DefaultSpringDamping = 3.0f;
    static constexpr float DefaultSpringLengthAtRest = 100.0f; // cm
    static constexpr float DefaultSpringRadius = 10.0f;        // cm
    static constexpr float MinSpringLength = 0.01f;            // cm(쉬는 길이·반지름 하한)

    explicit PhysicsSpringComponent(Allocator& allocator) noexcept;

    float SpringStiffness() const noexcept {
        return springStiffness_;
    }

    // 오류: 비유한.
    Result<void> SetSpringStiffness(float stiffness) noexcept;

    float SpringDamping() const noexcept {
        return springDamping_;
    }

    // 오류: 비유한.
    Result<void> SetSpringDamping(float damping) noexcept;

    float SpringLengthAtRest() const noexcept {
        return springLengthAtRest_;
    }

    // 오류: 비유한·MinSpringLength 미만.
    Result<void> SetSpringLengthAtRest(float length) noexcept;

    float SpringRadius() const noexcept {
        return springRadius_;
    }

    // 오류: 비유한·MinSpringLength 미만.
    Result<void> SetSpringRadius(float radius) noexcept;

    CollisionChannel SpringChannel() const noexcept {
        return springChannel_;
    }

    void SetSpringChannel(CollisionChannel channel) noexcept {
        ChangeField(&PhysicsSpringComponent::AssignSpringChannel, channel);
    }

    // 참이면 쓸 때 소유 Actor의 body를 무시한다.
    bool IgnoresSelf() const noexcept {
        return ignoreSelf_;
    }

    void SetIgnoreSelf(bool ignore) noexcept {
        ChangeField(&PhysicsSpringComponent::AssignIgnoreSelf, ignore);
    }

    // 지금 압축(cm, 닿지 않으면 0)이다.
    float SpringCompression() const noexcept {
        return springCompression_;
    }

    // 월드 회전 · +X다(UE GetSpringDirection — scale은 보지 않는다).
    Vec3d GetSpringDirection() const noexcept;
    // 시작 + 방향 × 쉬는 길이다.
    Vec3d GetSpringRestingPoint() const noexcept;
    // 압축이 0이면 쉬는 점, 아니면 마지막 Tick의 끝점이다.
    Vec3d GetSpringCurrentEndPoint() const noexcept;
    // 압축 / 쉬는 길이를 [0, 1]로 자른 값이다.
    float GetNormalizedCompressionScalar() const noexcept;

protected:
    void OnTick(const TickContext& context) noexcept override;

#if ROCKS_WITH_EDITOR_DATA
    Result<void> SettleEditedField(Guid field) noexcept override;
#endif

private:
    Vec3d SpringPositionFromLength(double length) const noexcept;

    ROCKS_PROPERTY(ReadOnly, Notify, Name = "springStiffness", Edit, Category = "Physics",
                   Help = "Spring stiffness per unit mass of the attach parent.")
    float springStiffness_ = DefaultSpringStiffness;
    ROCKS_SETTER(AssignSpringStiffness, springStiffness_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "springDamping", Edit, Category = "Physics",
                   Help = "Spring damping per unit mass of the attach parent.")
    float springDamping_ = DefaultSpringDamping;
    ROCKS_SETTER(AssignSpringDamping, springDamping_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "springLengthAtRest", Edit, Category = "Physics",
                   Min = 0.01, Units = "Centimeters", Help = "Length of the spring at rest.")
    float springLengthAtRest_ = DefaultSpringLengthAtRest;
    ROCKS_SETTER(AssignSpringLengthAtRest, springLengthAtRest_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "springRadius", Edit, Category = "Physics", Min = 0.01,
                   Units = "Centimeters", Help = "Radius of the swept sphere.")
    float springRadius_ = DefaultSpringRadius;
    ROCKS_SETTER(AssignSpringRadius, springRadius_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "springChannel", Edit, Category = "Physics",
                   Help = "Trace channel of the spring sweep.")
    CollisionChannel springChannel_ = CollisionChannel::WorldDynamic;
    ROCKS_SETTER(AssignSpringChannel, springChannel_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "ignoreSelf", Edit, Category = "Physics",
                   Help = "Ignore bodies of the owning actor.")
    bool ignoreSelf_ = true;
    ROCKS_SETTER(AssignIgnoreSelf, ignoreSelf_)
    // 실행 상태(영속하지 않는다 — UE Transient SpringCompression·CurrentEndPoint).
    ROCKS_NATIVE() float springCompression_ = 0.0f;
    ROCKS_NATIVE() Vec3d currentEndPoint_;
    // 자식 이동 때 쓰는 자식 handle 복사본이다(Tick마다 다시 할당하지 않게 둔다).
    ROCKS_NATIVE() Array<ObjectHandle> childrenScratch_;
};

} // namespace rocks

#pragma once

#include <Base/Compiler.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <World/Component.h>
#include <World/Physics/PhysicsBodyHandle.h>
#include <World/Physics/PhysicsConstraintHandle.h>

namespace rocks {

class PrimitiveComponent;
struct ConstraintDrives;
struct ConstraintLimits;

// 시뮬레이션 body 하나를 숨은 kinematic 끝점(anchor body)에 drive constraint로 묶어 목표
// transform으로 끌고 다니는 컴포넌트다(물건 집기 — UE UPhysicsHandleComponent,
// Docs/Design/EngineRuntime 36.10절, 물리 장면 API는 PhysicsModule 8장).
// - 잡기: 잡은 지점(location)에 anchor를 만들고, 잡은 body 공간의 그 지점을 anchor에 drive로
//   끈다. 회전 잡기면 목표 회전도 따른다. 잡자마자 constraint를 만든다(UE는 다음 Tick).
//   skeletal 메시는 뼈 이름으로 그 뼈의 body를 잡는다(None이면 루트 body).
// - PrePhysics Tick마다 현재 transform을 목표 쪽으로 보간하고(interpolateTarget) anchor를 옮긴다.
// - 놓으면 잡은 body를 깨운다(뼈를 잡았으면 그 뼈 body — UE는 루트 body만). 잡은 body가
// 지워지면(물리 상태 재생성·파괴) 다음 Tick에 놓는다
//   (꺼져 있는 동안은 Tick이 없어 다시 켜지거나 해제될 때까지 놓지 않는다).
// - Static body도 잡는다(UE와 같다 — 끌리지 않을 뿐이다).
// - drive 값은 Chaos solver 값 그대로다(UE와 같은 750·200·1500·500).
//
// 사용 예:
//   world.With<PhysicsHandleComponent>(handle, [&](PhysicsHandleComponent& value) {
//       if (value.GrabComponentAtLocation(crate, Name(), hitLocation)) {
//           value.SetTargetLocation(hitLocation + Vec3d(0.0, 0.0, 100.0));   // 1 m 들어 올린다
//       }
//   });
//   ... 매 프레임 SetTargetLocation(손 위치) ... value.ReleaseComponent();
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Physics Handle", Category = "Physics")
class ROCKS_WORLD_API PhysicsHandleComponent : public Component {
    ROCKS_GENERATED_BODY()

public:
    // UE 기본값이다(PhysicsHandleComponent.cpp:25–29).
    static constexpr double DefaultLinearStiffness = 750.0;
    static constexpr double DefaultLinearDamping = 200.0;
    static constexpr double DefaultAngularStiffness = 1500.0;
    static constexpr double DefaultAngularDamping = 500.0;
    static constexpr double DefaultInterpolationSpeed = 50.0;
    // 현재 transform이 바뀌었다고 보는 허용 오차다(UE FTransform::Equals 기본 KINDA_SMALL_NUMBER).
    static constexpr double TransformChangeTolerance = 1.0e-4;

    explicit PhysicsHandleComponent(Allocator& allocator) noexcept;

    // --- 잡기·놓기 ---

    // component의 body를 location에서 잡는다. 회전은 잡지 않는다(UE GrabComponentAtLocation).
    // body는 component.GetBodyHandle(bone)이다(UE GetBodyInstance(InBoneName)): skeletal 메시는
    // 그 뼈의 body(None이면 루트 body), 다른 Primitive는 이름과 상관없이 자기 body(weld면 weld
    // 루트)다. 잡고 있던 것은 먼저 놓는다. 잡았으면 참이다. body가 없거나(물리 상태 없음·장면
    // 없음·없는 뼈·body 없는 뼈) anchor·constraint를 만들지 못하면 거짓이다(만들지 못한 원인은
    // Warning 로그).
    //
    // 사용 예:
    //   value.GrabComponentAtLocation(ragdoll, handBone, hit.location);   // 래그돌 손을 잡는다
    bool GrabComponentAtLocation(ObjectHandle component, rocks::Name bone,
                                 const Vec3d& location) noexcept;

    // 회전도 잡는다(UE GrabComponentAtLocationWithRotation): 잡은 body는 rotation 기준으로 목표
    // 회전을 따른다(softAngularConstraint면 drive, 아니면 고정).
    bool GrabComponentAtLocationWithRotation(ObjectHandle component, rocks::Name bone,
                                             const Vec3d& location,
                                             const Rotator<double>& rotation) noexcept;

    // 놓는다(UE ReleaseComponent): constraint·anchor를 지우고 잡은 body를 깨운다(뼈를 잡았으면
    // 그 뼈 body, 아니면 WakeRigidBody — 36.10절 차이 4항). 잡지 않았으면
    // 아무것도 하지 않는다.
    void ReleaseComponent() noexcept;

    // 잡은 컴포넌트다(없으면 null — UE GetGrabbedComponent).
    ObjectHandle GetGrabbedComponent() const noexcept;

    // 잡은 뼈 이름이다(잡지 않았거나 이름 없이 잡았으면 None — UE GrabbedBoneName).
    rocks::Name GrabbedBoneName() const noexcept {
        return grabbedBone_;
    }

    // --- 목표 ---

    // 목표 위치·회전이다(UE SetTargetLocation·SetTargetRotation·SetTargetLocationAndRotation).
    // 오류: 비유한(InvalidArgument — 값은 그대로).
    Result<void> SetTargetLocation(const Vec3d& location) noexcept;
    Result<void> SetTargetRotation(const Rotator<double>& rotation) noexcept;
    Result<void> SetTargetLocationAndRotation(const Vec3d& location,
                                              const Rotator<double>& rotation) noexcept;
    void GetTargetLocationAndRotation(Vec3d& location, Rotator<double>& rotation) const noexcept;

    // --- 설정 ---

    double LinearStiffness() const noexcept {
        return linearStiffness_;
    }

    double LinearDamping() const noexcept {
        return linearDamping_;
    }

    double AngularStiffness() const noexcept {
        return angularStiffness_;
    }

    double AngularDamping() const noexcept {
        return angularDamping_;
    }

    double InterpolationSpeed() const noexcept {
        return interpolationSpeed_;
    }

    // drive 값을 바꾸고 잡고 있으면 constraint에 넘긴다(UE SetLinearStiffness 등). 오류:
    // 음수·비유한 (InvalidArgument — 값은 그대로), 물리 장면이 거부한 값(그 오류 — 값은 그대로).
    Result<void> SetLinearStiffness(double stiffness) noexcept;
    Result<void> SetLinearDamping(double damping) noexcept;
    Result<void> SetAngularStiffness(double stiffness) noexcept;
    Result<void> SetAngularDamping(double damping) noexcept;
    // 초당 보간 속도다(UE SetInterpolationSpeed). 오류: 음수·비유한.
    Result<void> SetInterpolationSpeed(double speed) noexcept;

    bool SoftLinearConstraint() const noexcept {
        return softLinearConstraint_;
    }

    bool SoftAngularConstraint() const noexcept {
        return softAngularConstraint_;
    }

    bool InterpolatesTarget() const noexcept {
        return interpolateTarget_;
    }

    // 거짓이면 그 축을 drive 대신 Locked로 묶는다(UE 편집 속성). 잡고 있으면 바로 constraint에
    // 넘긴다. 오류: 물리 장면이 거부한 값(그 오류 — 값은 그대로).
    Result<void> SetSoftLinearConstraint(bool soft) noexcept;
    Result<void> SetSoftAngularConstraint(bool soft) noexcept;

    // 바로 쓴다(UE BlueprintReadWrite).
    void SetInterpolateTarget(bool interpolate) noexcept {
        ChangeField(&PhysicsHandleComponent::AssignInterpolateTarget, interpolate);
    }

    void OnTick(const TickContext& context) noexcept override;

protected:
    // 재생성 뒤 native handle 옮기기(ScriptRuntime 31장 32.65절 c5d2-D2 표).
    uint32 RemapRegenerationHandles(ActorRegenerationRemap remap, void* user) noexcept override;

    void OnUnregister() noexcept override;

#if ROCKS_WITH_EDITOR_DATA
    Result<void> SettleEditedField(Guid field) noexcept override;
#endif

private:
    bool Grab(ObjectHandle component, rocks::Name bone, const Vec3d& location,
              const Rotator<double>& rotation, bool constrainRotation) noexcept;
    void BuildSettings(ConstraintLimits& limits, ConstraintDrives& drives) const noexcept;
    Result<void> UpdateDriveSettings() noexcept;
    // drive 필드 setter다. 장면이 받는지 먼저 보고, 거부하면 이전 값으로 돌려놓고 그 오류를
    // 돌려준다.
    template <typename Value>
    Result<void> ApplyDriveField(Value& field,
                                 Result<void> (PhysicsHandleComponent::*assign)(Value) noexcept,
                                 Value value) noexcept {
        const Value previous = field;
        field = value;
        auto applied = UpdateDriveSettings();
        field = previous;
        if (!applied) {
            // 한계만 바뀌고 drive가 빠진 상태로 두지 않는다.
            (void)UpdateDriveSettings();
            return applied;
        }

        ChangeFieldNow(EditEffect::Rebuild, assign, value);
        return Result<void>::Success();
    }

    // drive 필드의 Apply다. 잡고 있는 constraint에 새 값을 넘긴다(잡지 않았으면 다음에 잡을 때
    // 쓴다).
    void OnDriveFieldAssigned() noexcept;
    void UpdateHandleTransform() noexcept;
    bool IsConstraintAttached() const noexcept;

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnDriveFieldAssigned", Name = "softLinearConstraint",
                   Edit, Category = "PhysicsHandle",
                   Help = "Pull the grabbed body with a linear drive instead of locking it.")
    bool softLinearConstraint_ = true;
    ROCKS_SETTER(AssignSoftLinearConstraint, softLinearConstraint_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnDriveFieldAssigned", Name = "softAngularConstraint",
                   Edit, Category = "PhysicsHandle",
                   Help = "Turn the grabbed body with an angular drive instead of locking it.")
    bool softAngularConstraint_ = true;
    ROCKS_SETTER(AssignSoftAngularConstraint, softAngularConstraint_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "interpolateTarget", Edit, Category = "PhysicsHandle",
                   Help = "Move the handle toward the target over time instead of jumping.")
    bool interpolateTarget_ = true;
    ROCKS_SETTER(AssignInterpolateTarget, interpolateTarget_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnDriveFieldAssigned", Name = "linearDamping", Edit,
                   Category = "PhysicsHandle", Min = 0, Help = "Damping of the linear drive.")
    double linearDamping_ = DefaultLinearDamping;
    ROCKS_SETTER(AssignLinearDamping, linearDamping_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnDriveFieldAssigned", Name = "linearStiffness", Edit,
                   Category = "PhysicsHandle", Min = 0, Help = "Stiffness of the linear drive.")
    double linearStiffness_ = DefaultLinearStiffness;
    ROCKS_SETTER(AssignLinearStiffness, linearStiffness_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnDriveFieldAssigned", Name = "angularDamping", Edit,
                   Category = "PhysicsHandle", Min = 0, Help = "Damping of the angular drive.")
    double angularDamping_ = DefaultAngularDamping;
    ROCKS_SETTER(AssignAngularDamping, angularDamping_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnDriveFieldAssigned", Name = "angularStiffness",
                   Edit, Category = "PhysicsHandle", Min = 0,
                   Help = "Stiffness of the angular drive.")
    double angularStiffness_ = DefaultAngularStiffness;
    ROCKS_SETTER(AssignAngularStiffness, angularStiffness_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "interpolationSpeed", Edit, Category = "PhysicsHandle",
                   Min = 0, Help = "How fast the handle moves toward the target (per second).")
    double interpolationSpeed_ = DefaultInterpolationSpeed;
    ROCKS_SETTER(AssignInterpolationSpeed, interpolationSpeed_)

    // 실행 상태(영속하지 않는다).
    ROCKS_NATIVE() WeakObjectRef<PrimitiveComponent> grabbedComponent_;
    ROCKS_NATIVE() rocks::Name grabbedBone_;
    ROCKS_NATIVE() PhysicsBodyHandle grabbedBody_;
    ROCKS_NATIVE() PhysicsBodyHandle anchorBody_;
    ROCKS_NATIVE() PhysicsConstraintHandle constraint_;
    ROCKS_NATIVE() Transform targetTransform_;
    ROCKS_NATIVE() Transform currentTransform_;
    ROCKS_NATIVE() Transform previousTransform_;
    // 잡은 body 원점 공간의 constraint 위치·회전이다(UE ConstraintLocalPosition·Rotation).
    ROCKS_NATIVE() Transform constraintLocal_;
    ROCKS_NATIVE() bool rotationConstrained_ = false;
};

} // namespace rocks

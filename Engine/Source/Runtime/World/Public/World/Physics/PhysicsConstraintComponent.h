#pragma once

#include <Base/Compiler.h>
#include <Core/Delegate.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Object/Event.h>
#include <Object/ObjectRefs.h>
#include <Collision/AngularDriveMode.h>
#include <Collision/ConstraintBreakSettings.h>
#include <Collision/ConstraintDrives.h>
#include <Collision/ConstraintLimits.h>
#include <Collision/ConstraintMotion.h>
#include <World/Physics/PhysicsBodyHandle.h>
#include <World/Physics/PhysicsConstraintHandle.h>
#include <World/SceneComponent.h>

namespace rocks {

class Actor;
class PhysicsScene;

// constraint frame 쪽이다(UE EConstraintFrame — Child = Frame1·body 1, Parent = Frame2·body 2).
enum class ConstraintFrame : uint8 {
    Child,
    Parent
};

// 두 Primitive body(한쪽은 월드)를 자기 위치·축의 constraint로 묶는 컴포넌트다(UE
// UPhysicsConstraintComponent — Docs/Design/EngineRuntime 36.7절, 물리 장면 API는 PhysicsModule
// 8장).
// - 대상: constraintActor1·componentName1이 자식(body 1), constraintActor2·componentName2가
// 부모(body
//   2)다. Actor·이름이 둘 다 비면 그쪽은 월드다. Actor만 비면 소유 Actor, 이름이 비면 그 Actor의
//   Primitive root다. SetConstrainedComponents가 대상을 직접 덮어쓴다. 대상이 skeletal 메시면
//   constraintBone1·constraintBone2가 그 뼈의 body를 고른다(None이면 루트 body).
// - frame: OnAwake(UE InitializeComponent — Spawn Transform 적용 뒤)에 자기 월드 위치·축을 각 body
//   원점 공간(weld된 대상은 weld 루트 body)으로 옮겨 만든다. 부모 축은 angularRotationOffset만큼 더
//   돈다.
// - 대상 body가 아직 없으면 생길 때까지 기다리고, body가 다시 만들어지면 처음 frame으로 다시
// 묶는다.
// - OnUnregister에 constraint를 지운다. 활성(IsEnabled)은 보지 않는다(UE와 같다). 지우거나 끊어도
//   잠든 body를 깨우지 않는다(UE와 같다 — 떨어뜨리려면 WakeRigidBody).
//
// 사용 예:
//   world.With<PhysicsConstraintComponent>(hinge, [&](PhysicsConstraintComponent& value) {
//       (void)value.SetRelativeLocation(Vec3d(0.0, 0.0, 200.0));   // 경첩 위치
//       ConstraintLimits limits;
//       limits.twist = ConstraintMotion::Free;                     // X축으로 돈다
//       limits.swing1 = ConstraintMotion::Locked;
//       limits.swing2 = ConstraintMotion::Locked;
//       (void)value.SetConstraintLimits(limits);
//       value.SetConstrainedComponents(door, Name(), frame, Name()); // door가 frame에 매달린다
//   });
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Physics Constraint", Category = "Physics")
class ROCKS_WORLD_API PhysicsConstraintComponent : public SceneComponent {
    ROCKS_GENERATED_BODY()

public:
    explicit PhysicsConstraintComponent(Allocator& allocator) noexcept
        : SceneComponent(allocator), constraintBroken(allocator), allocator_(&allocator) {
    }

    // --- 대상 ---

    const WeakObjectRef<Actor>& ConstraintActor1() const noexcept {
        return constraintActor1_;
    }

    const WeakObjectRef<Actor>& ConstraintActor2() const noexcept {
        return constraintActor2_;
    }

    // 다음 InitComponentConstraint부터 쓴다.
    void SetConstraintActor1(const WeakObjectRef<Actor>& actor) noexcept {
        ChangeFieldNow(EditEffect::Rebuild, &PhysicsConstraintComponent::AssignConstraintActor1,
                       actor);
    }

    void SetConstraintActor2(const WeakObjectRef<Actor>& actor) noexcept {
        ChangeFieldNow(EditEffect::Rebuild, &PhysicsConstraintComponent::AssignConstraintActor2,
                       actor);
    }

    rocks::Name ComponentName1() const noexcept {
        return componentName1_;
    }

    rocks::Name ComponentName2() const noexcept {
        return componentName2_;
    }

    void SetComponentName1(rocks::Name name) noexcept {
        ChangeFieldNow(EditEffect::Rebuild, &PhysicsConstraintComponent::AssignComponentName1,
                       name);
    }

    void SetComponentName2(rocks::Name name) noexcept {
        ChangeFieldNow(EditEffect::Rebuild, &PhysicsConstraintComponent::AssignComponentName2,
                       name);
    }

    // 대상이 skeletal 메시일 때 묶을 뼈다(UE ConstraintBone1/2 — None이면 루트 body, 다른
    // Primitive는 보지 않는다). setter는 다음 InitComponentConstraint부터 쓴다.
    rocks::Name ConstraintBone1() const noexcept {
        return constraintBone1_;
    }

    rocks::Name ConstraintBone2() const noexcept {
        return constraintBone2_;
    }

    void SetConstraintBone1(rocks::Name bone) noexcept {
        ChangeFieldNow(EditEffect::Rebuild, &PhysicsConstraintComponent::AssignConstraintBone1,
                       bone);
    }

    void SetConstraintBone2(rocks::Name bone) noexcept {
        ChangeFieldNow(EditEffect::Rebuild, &PhysicsConstraintComponent::AssignConstraintBone2,
                       bone);
    }

    // null이 아닌 쪽의 대상을 그 컴포넌트·뼈로 덮어쓰고 다시 묶는다(UE SetConstrainedComponents —
    // componentName은 바꾸지 않는다, 36.8절 12항). null 쪽은 대상·뼈를 그대로 쓴다. 스스로 끊음
    // 표지를 지운다. 뼈 body가 없으면 Warning 뒤 묶지 않고 기다린다(36.8절 11항).
    //
    // 사용 예:
    //   value.SetConstrainedComponents(ragdoll, handBone, {}, Name());   // 손을 월드에 묶는다
    void SetConstrainedComponents(ObjectHandle component1, rocks::Name bone1,
                                  ObjectHandle component2, rocks::Name bone2) noexcept;

    // 지금 해석한 대상(월드면 null)과 저장된 뼈 이름이다(UE GetConstrainedComponents).
    void GetConstrainedComponents(ObjectHandle& component1, rocks::Name& bone1,
                                  ObjectHandle& component2, rocks::Name& bone2) noexcept;

    // --- 수명 ---

    // 있던 constraint를 지우고, 대상을 해석하고, frame을 계산해 다시 묶는다(UE
    // InitComponentConstraint). 스스로 끊음 표지를 지운다. 등록 전이나 물리 장면이 없으면 아무것도
    // 하지 않는다.
    void InitComponentConstraint() noexcept;

    // constraint를 지우고 대상 body 구독을 푼다(UE TermComponentConstraint).
    void TermComponentConstraint() noexcept;

    // constraint를 지우고 스스로 끊음으로 둔다(UE BreakConstraint). 다시 등록되거나 대상 body가
    // 다시 만들어져도 묶지 않는다.
    void BreakConstraint() noexcept;

    // BreakConstraint로 끊었거나 물리 장면이 끊김 문턱을 넘어 끊었는지다(UE IsBroken). 물리 끊김은
    // 통지(constraintBroken) 전에도 장면 상태로 본다. InitComponentConstraint·
    // SetConstrainedComponents만 지운다 — 대상 body가 다시 만들어져도 다시 묶지 않는다(36.8절
    // 17항).
    bool IsBroken() const noexcept;

    // 물리 장면의 constraint handle이다(없으면 null).
    PhysicsConstraintHandle ConstraintHandle() const noexcept {
        return constraint_;
    }

    // --- 한계·설정 ---

    const ConstraintLimits& Limits() const noexcept {
        return constraintLimits_;
    }

    // 한계 묶음을 바꾼다. 오류: 비유한·음수 한계·각 0–180 밖·음수 stiffness·damping·restitution 0–1
    // 밖(InvalidArgument), 물리 장면이 거부한 값(그 오류 — 너무 큰 값 등). 실패하면 값은 그대로다.
    Result<void> SetConstraintLimits(const ConstraintLimits& limits) noexcept;

    // 선형 축 하나의 운동 방식과 세 축이 함께 쓰는 한계(cm)다(UE SetLinear*Limit).
    Result<void> SetLinearXLimit(ConstraintMotion motion, double limit) noexcept;
    Result<void> SetLinearYLimit(ConstraintMotion motion, double limit) noexcept;
    Result<void> SetLinearZLimit(ConstraintMotion motion, double limit) noexcept;
    // 각 축 하나의 운동 방식과 대칭 한계(도)다(UE SetAngular*Limit).
    Result<void> SetAngularSwing1Limit(ConstraintMotion motion, double degrees) noexcept;
    Result<void> SetAngularSwing2Limit(ConstraintMotion motion, double degrees) noexcept;
    Result<void> SetAngularTwistLimit(ConstraintMotion motion, double degrees) noexcept;

    bool IsCollisionDisabled() const noexcept {
        return disableCollision_;
    }

    // 두 body 사이 충돌을 끈다(UE SetDisableCollision).
    void SetDisableCollision(bool disable) noexcept;

    bool ScalesLinearLimits() const noexcept {
        return scaleLinearLimits_;
    }

    // 다음 InitComponentConstraint부터 쓴다.
    void SetScaleLinearLimits(bool scale) noexcept {
        ChangeFieldNow(EditEffect::Rebuild, &PhysicsConstraintComponent::AssignScaleLinearLimits,
                       scale);
    }

    const Rotator<double>& AngularRotationOffset() const noexcept {
        return angularRotationOffset_;
    }

    // 다음 InitComponentConstraint부터 쓴다. 오류: 비유한.
    Result<void> SetAngularRotationOffset(const Rotator<double>& offset) noexcept;

    // --- 끊김(CM14b3 — 36.7절) ---

    const ConstraintBreakSettings& BreakSettings() const noexcept {
        return constraintBreak_;
    }

    // 끊김 문턱을 바꾼다(UE SetLinearBreakable·SetAngularBreakable). 값을 검사하고 constraint가
    // 있으면 장면에 넘긴 뒤 저장한다. 다음 고정 스텝부터 보고 body를 깨우지 않는다. 문턱을 넘으면
    // 장면이 constraint를 끊고 constraintBroken을 낸다. 오류: 음수·비유한 문턱(InvalidArgument),
    // 물리 장면이 거부한 값(그 오류). 실패하면 값은 그대로다.
    //
    // 사용 예(500 N보다 세게 당기면 떨어지는 문짝):
    //   (void)value.SetLinearBreakable(true, 50000.0); // kg·cm/s²
    Result<void> SetConstraintBreak(const ConstraintBreakSettings& breaking) noexcept;
    Result<void> SetLinearBreakable(bool breakable, double threshold) noexcept;
    Result<void> SetAngularBreakable(bool breakable, double threshold) noexcept;

    // --- drive(CM14b2 — 36.7절) ---

    const ConstraintDrives& Drives() const noexcept {
        return constraintDrives_;
    }

    // drive 묶음을 바꾼다(UE FConstraintProfileProperties LinearDrive·AngularDrive). 아래 setter도
    // 모두 이 규칙이다: 값을 검사하고 constraint가 있으면 장면에 넘긴 뒤 저장한다. body를 깨우지
    // 않는다(UE — 잠든 body에 바로 걸려면 WakeRigidBody). 오류: 음수·비유한 stiffness·damping·
    // maxForce, 비유한 목표(InvalidArgument), 물리 장면이 거부한 값(그 오류). 실패하면 값은
    // 그대로다.
    //
    // 사용 예(경첩 모터 — twist로 초당 반 바퀴):
    //   (void)value.SetAngularDriveMode(AngularDriveMode::TwistAndSwing);
    //   (void)value.SetAngularVelocityDriveTwistAndSwing(true, false);
    //   (void)value.SetAngularVelocityTarget(Vec3d(0.5, 0.0, 0.0));
    Result<void> SetConstraintDrives(const ConstraintDrives& drives) noexcept;

    // 축마다 위치·속도 drive 표지다(UE SetLinearPositionDrive·SetLinearVelocityDrive).
    Result<void> SetLinearPositionDrive(bool x, bool y, bool z) noexcept;
    Result<void> SetLinearVelocityDrive(bool x, bool y, bool z) noexcept;
    // 각 위치·속도 drive 표지다(UE SetOrientationDriveTwistAndSwing·SetOrientationDriveSLERP·
    // SetAngularVelocityDriveTwistAndSwing·SetAngularVelocityDriveSLERP).
    Result<void> SetOrientationDriveTwistAndSwing(bool twist, bool swing) noexcept;
    Result<void> SetOrientationDriveSLERP(bool enable) noexcept;
    Result<void> SetAngularVelocityDriveTwistAndSwing(bool twist, bool swing) noexcept;
    Result<void> SetAngularVelocityDriveSLERP(bool enable) noexcept;
    Result<void> SetAngularDriveMode(AngularDriveMode mode) noexcept;
    Result<void> SetLinearDriveAccelerationMode(bool accelerationMode) noexcept;
    Result<void> SetAngularDriveAccelerationMode(bool accelerationMode) noexcept;
    // 목표다: 부모 frame에서 본 자식 frame 위치(cm)·속도(cm/s)·자세, 각속도(rev/s — UE 값).
    Result<void> SetLinearPositionTarget(const Vec3d& target) noexcept;
    Result<void> SetLinearVelocityTarget(const Vec3d& target) noexcept;
    Result<void> SetAngularOrientationTarget(const Rotator<double>& target) noexcept;
    Result<void> SetAngularVelocityTarget(const Vec3d& revolutionsPerSecond) noexcept;
    // 선형 X·Y·Z(각은 twist·swing·slerp) 셋에 같은 stiffness·damping·최대 힘을 둔다(UE
    // SetLinearDriveParams·SetAngularDriveParams).
    Result<void> SetLinearDriveParams(double stiffness, double damping, double forceLimit) noexcept;
    Result<void> SetAngularDriveParams(double stiffness, double damping,
                                       double forceLimit) noexcept;

    // --- frame ---

    // 계산한 frame(그 body 원점 공간, 월드 쪽은 월드 공간)이다. 아직 계산 전(대상 body 대기·묶기
    // 전)이면 단위 transform이다.
    Transform ConstraintReferenceFrame(ConstraintFrame frame) const noexcept;

    // frame을 바꾸고 constraint에 넘긴다(UE SetConstraintReferenceFrame·Position·Orientation). 다음
    // InitComponentConstraint는 다시 계산한다. 오류: frame 계산 전(WrongContext — 대상 body를
    // 기다리는 중이면 묶을 때 계산한 frame이 덮으므로 받지 않는다), 비유한, 축이 0이거나 나란함
    // (InvalidArgument).
    Result<void> SetConstraintReferenceFrame(ConstraintFrame frame,
                                             const Transform& reference) noexcept;
    Result<void> SetConstraintReferencePosition(ConstraintFrame frame,
                                                const Vec3d& position) noexcept;
    Result<void> SetConstraintReferenceOrientation(ConstraintFrame frame, const Vec3d& primaryAxis,
                                                   const Vec3d& secondaryAxis) noexcept;

    // --- 상태 ---

    // 자식 frame의 부모 frame 기준 비틂 각(도)이다(UE GetCurrentTwist·Swing1·Swing2). constraint가
    // 없거나 떨어졌으면 0이다.
    double GetCurrentTwist() const noexcept;
    double GetCurrentSwing1() const noexcept;
    double GetCurrentSwing2() const noexcept;

    // 마지막 고정 스텝에서 구속이 자식 body에 준 힘(kg·cm/s²)·각 구속 토크(kg·cm²/s²)다(UE
    // GetConstraintForce — 월드 축, 매단 무게면 위쪽 m·g). UE와 달리 충격량이 아니라 힘이다(36.8절
    // 20항). constraint가 없거나 떨어졌으면 0, 끊겼으면 끊긴 스텝 값이다(끊긴 뒤 대상 body
    // 재생성·TermComponentConstraint로 handle을 지웠으면 0).
    void GetConstraintForce(Vec3d& linearForce, Vec3d& angularTorque) const noexcept;

    // 물리 장면이 constraint를 끊었다(UE OnConstraintBroken — 36.7절). BreakConstraint는 내지
    // 않는다. 결과 반영 중 자세 반영 전에 나며 받는 쪽은 constraint·컴포넌트를 지워도 된다.
    //
    // 사용 예:
    //   (void)value.constraintBroken.TryAddLambda(
    //       [](WeakObjectRef<PhysicsConstraintComponent> broken) noexcept { ... });
    ROCKS_PROPERTY(Category = "Physics", Params = "brokenComponent")
    Event<WeakObjectRef<PhysicsConstraintComponent>> constraintBroken;

protected:
    // 재생성 뒤 native handle 옮기기(ScriptRuntime 31장 32.65절 c5d2-D2 표).
    uint32 RemapRegenerationHandles(ActorRegenerationRemap remap, void* user) noexcept override;

    Result<void> OnAwake() noexcept override;
    void OnUnregister() noexcept override;

    void ApplyEditEffects(uint16 effects) noexcept override;

#if ROCKS_WITH_EDITOR_DATA
    Result<void> SettleEditedField(Guid field) noexcept override;
#endif

private:
    // 필드의 Apply다. 다시 묶기는 두 대상을 부르므로 미룬다.
    void OnConstraintFieldAssigned() noexcept;

    enum class Angle : uint8 {
        Twist,
        Swing1,
        Swing2
    };

    ObjectHandle ResolveTarget(ConstraintFrame frame) noexcept;
    PhysicsBodyHandle TargetBody(ObjectHandle target, uint32 slot) noexcept;
    bool UpdateConstraintFrames(ObjectHandle child, ObjectHandle parent) noexcept;
    void TryCreate() noexcept;
    void DestroyConstraint() noexcept;
    void Subscribe(ObjectHandle target, uint32 slot) noexcept;
    void Unsubscribe() noexcept;
    void OnTargetPhysicsStateChanged(bool created) noexcept;
    Result<void> ApplyLimits(const ConstraintLimits& limits) noexcept;
    Result<void> ApplyDrives(const ConstraintDrives& drives) noexcept;
    void ApplyFrames() noexcept;
    PhysicsScene* LiveScene() noexcept;
    static void OnPhysicsBroken(World& world, ObjectHandle owner,
                                PhysicsConstraintHandle constraint) noexcept;
    double CurrentAngle(Angle angle) const noexcept;

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnConstraintFieldAssigned", Name = "constraintActor1",
                   Edit, Category = "Constraint",
                   Help = "Actor of the child body. Empty with an empty component name means the "
                          "world.")
    WeakObjectRef<Actor> constraintActor1_;
    ROCKS_SETTER(AssignConstraintActor1, constraintActor1_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnConstraintFieldAssigned", Name = "componentName1",
                   Edit, Category = "Constraint",
                   Help = "Name of the child primitive component. Empty means the root.")
    rocks::Name componentName1_;
    ROCKS_SETTER(AssignComponentName1, componentName1_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnConstraintFieldAssigned", Name = "constraintBone1",
                   Edit, Category = "Constraint",
                   Help = "Bone of the child body on a skeletal mesh. Empty means the root body.")
    rocks::Name constraintBone1_;
    ROCKS_SETTER(AssignConstraintBone1, constraintBone1_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnConstraintFieldAssigned", Name = "constraintActor2",
                   Edit, Category = "Constraint",
                   Help = "Actor of the parent body. Empty with an empty component name means the "
                          "world.")
    WeakObjectRef<Actor> constraintActor2_;
    ROCKS_SETTER(AssignConstraintActor2, constraintActor2_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnConstraintFieldAssigned", Name = "componentName2",
                   Edit, Category = "Constraint",
                   Help = "Name of the parent primitive component. Empty means the root.")
    rocks::Name componentName2_;
    ROCKS_SETTER(AssignComponentName2, componentName2_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnConstraintFieldAssigned", Name = "constraintBone2",
                   Edit, Category = "Constraint",
                   Help = "Bone of the parent body on a skeletal mesh. Empty means the root "
                          "body.")
    rocks::Name constraintBone2_;
    ROCKS_SETTER(AssignConstraintBone2, constraintBone2_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnConstraintFieldAssigned", Name = "constraintLimits",
                   Edit, Category = "Constraint",
                   Help = "Linear and angular limits of the constraint.")
    ConstraintLimits constraintLimits_;
    ROCKS_SETTER(AssignConstraintLimits, constraintLimits_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnConstraintFieldAssigned", Name = "constraintDrives",
                   Edit, Category = "Constraint",
                   Help = "Linear and angular drives of the constraint.")
    ConstraintDrives constraintDrives_;
    ROCKS_SETTER(AssignConstraintDrives, constraintDrives_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnConstraintFieldAssigned", Name = "constraintBreak",
                   Edit, Category = "Constraint",
                   Help = "Linear and angular break thresholds of the constraint.")
    ConstraintBreakSettings constraintBreak_;
    ROCKS_SETTER(AssignConstraintBreak, constraintBreak_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnConstraintFieldAssigned", Name = "disableCollision",
                   Edit, Category = "Constraint",
                   Help = "Disable collision between the two constrained bodies.")
    bool disableCollision_ = false;
    ROCKS_SETTER(AssignDisableCollision, disableCollision_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnConstraintFieldAssigned",
                   Name = "scaleLinearLimits", Edit, Category = "Constraint",
                   Help = "Scale the linear limit by the component scale.")
    bool scaleLinearLimits_ = true;
    ROCKS_SETTER(AssignScaleLinearLimits, scaleLinearLimits_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnConstraintFieldAssigned",
                   Name = "angularRotationOffset", Edit, Category = "Constraint", Units = "Degrees",
                   Help = "Extra rotation of the parent frame.")
    Rotator<double> angularRotationOffset_;
    ROCKS_SETTER(AssignAngularRotationOffset, angularRotationOffset_)

    // 실행 상태(영속하지 않는다).
    static constexpr uint32 TargetCount = 2;
    ROCKS_NATIVE() ObjectHandle overrideComponents_[TargetCount];
    ROCKS_NATIVE() ObjectHandle targets_[TargetCount];
    ROCKS_NATIVE() ObjectHandle subscribed_[TargetCount];
    ROCKS_NATIVE() DelegateHandle subscriptions_[TargetCount];
    ROCKS_NATIVE() Transform frames_[TargetCount];
    ROCKS_NATIVE() PhysicsConstraintHandle constraint_;
    // 마지막 frame 계산 때의 constraint scale이다(UE LastKnownScale).
    ROCKS_NATIVE() double constraintScale_ = 1.0;
    // 이름 비교용 문자열 할당자다.
    ROCKS_NATIVE() Allocator* allocator_ = nullptr;
    ROCKS_NATIVE() bool framesValid_ = false;
    // InitComponentConstraint 뒤 TermComponentConstraint 전이다.
    ROCKS_NATIVE() bool initialized_ = false;
    // 칸마다 뼈 body 없음 Warning을 냈다(InitComponentConstraint까지 한 번 — 36.7절).
    ROCKS_NATIVE() bool boneWarned_[TargetCount] = { false, false };
    ROCKS_NATIVE() bool brokenLocal_ = false;
    // 물리 장면이 끊었다(UE ConstraintInstance.IsBroken — InitComponentConstraint가 지운다).
    ROCKS_NATIVE() bool physicsBroken_ = false;
};

} // namespace rocks

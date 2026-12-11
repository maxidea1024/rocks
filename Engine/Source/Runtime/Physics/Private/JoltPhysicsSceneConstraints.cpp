// JoltPhysicsScene의 constraint다(Docs/Design/PhysicsModule 8장 — PH8b·PH8c): 두 body(한쪽은 월드)
// 사이 Jolt SixDOFConstraint 생성·파괴, frame·한계(UE FConstraintInstance 값 — 강등·승격·Chaos
// 배율), drive(위치·속도·자세, SLERP·TwistAndSwing, 가속도·힘 방식), 충돌 끔 쌍(GroupFilter), body
// 삭제·질량 중심 이동 처리, 상대 각도 읽기, PhysicsHandle anchor body.
#include "JoltPhysicsScene.h"

#include "JoltConversions.h"
#include "PhysicsLog.h"

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Collision/ConstraintValidation.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <World/Physics/BodyCreateDesc.h>
#include <World/Physics/BodyShapeElement.h>

// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Body/BodyInterface.h>
#include <Jolt/Physics/Collision/CollisionGroup.h>
// clang-format on

namespace rocks::physics {

namespace {

// UE RB_MinSizeToLockDOF(cm — E/Classes/PhysicsEngine/ConstraintTypes.h:117)다. 이보다 작은 Limited
// 선형 한계는 Locked다(ConstraintTypes.cpp:79–80).
constexpr double ConstraintMinLinearLimit = 0.1;
// UE 각 한계 하한(rad — CH/Private/Chaos/PBDJointConstraints.cpp:452–470)이다. hard면 Locked,
// soft면 이 값으로 올린다.
constexpr double ConstraintMinAngularLimitRadians = 0.01;
// Chaos soft 선형 한계 배율이다(PC/Private/ChaosConstraintSettings.cpp:13–24).
constexpr double SoftLinearStiffnessScale = 1.5;
constexpr double SoftLinearDampingScale = 1.2;
// Chaos soft 각 한계 배율이다(같은 파일 — 가속도 방식 1/s²·1/s).
constexpr double SoftAngularStiffnessScale = 100000.0;
constexpr double SoftAngularDampingScale = 1000.0;
// 한계 restitution을 적용하는 접근 속도 문턱이다(UE
// Chaos_Joint_LinearVelocityThresholdToApplyRestitution 0.01
// cm/s·Chaos_Joint_AngularVelocityThresholdToApplyRestitution 0.01 rad/s —
// CH/Private/Chaos/Joint/JointConstraintsCVars.cpp:22–25).
constexpr double LinearRestitutionVelocityThreshold = 0.01;  // cm/s
constexpr double AngularRestitutionVelocityThreshold = 0.01; // rad/s
// UE는 Limited 선형 축이 이 수 이상이면 반지름 한계(원기둥·구)다(8.1절 — Jolt 반경 한계 mask, 8.4절
// PH8e2).
constexpr int RadialLinearMinAxes = 2;
// Chaos 각 drive 배율이다(선형 drive는 1 — PC/Private/ChaosConstraintSettings.cpp:13–16).
constexpr double AngularDriveScale = 1.5;
// cm → m, cm² → m²(힘 방식 각 drive 값·토크 한도 kg·cm² → kg·m², 선형 힘 한도 kg·cm/s² → N)다.
constexpr double MetersPerCentimeter = 0.01;
constexpr double SquareMetersPerSquareCentimeter = 1.0e-4;
// PhysicsHandle anchor body 구 반지름(cm)이다. Kinematic이라 질량은 쓰이지 않고 충돌도 없다(8.4절).
constexpr double AnchorSphereRadius = 1.0;
constexpr int JointTranslationAxes = 3;
constexpr int JointRotationAxes = 3;
constexpr int JointAxes = static_cast<int>(JPH::SixDOFConstraintSettings::EAxis::Num);
// Jolt 축 번호다(SixDOFConstraint EAxis): Twist = 회전 X, Swing2(UE Y축 회전) = 회전 Y, Swing1(UE
// Z축 회전) = 회전 Z(8.4절 — 축 재배치는 행렬식 +1이라 constraint 공간 축이 그대로 대응한다).
constexpr int JointTwistAxis = static_cast<int>(JPH::SixDOFConstraintSettings::EAxis::RotationX);
constexpr int JointSwing2Axis = static_cast<int>(JPH::SixDOFConstraintSettings::EAxis::RotationY);
constexpr int JointSwing1Axis = static_cast<int>(JPH::SixDOFConstraintSettings::EAxis::RotationZ);

// soft인데 stiffness·damping이 모두 0이면 Free다(UE ConstraintTypes.cpp:72–75 — 평균 질량을 곱해
// 보지만 질량은 양수라 같은 뜻). 강등이 Locked 승격보다 앞선다(:16–30).
bool SkipsSoftLimit(const ConstraintSoftLimit& soft) noexcept {
    return soft.soft && soft.stiffness == 0.0 && soft.damping == 0.0;
}

ConstraintMotion EffectiveLinearMotion(ConstraintMotion motion,
                                       const ConstraintLimits& limits) noexcept {
    if (motion != ConstraintMotion::Limited) {
        return motion;
    }

    if (SkipsSoftLimit(limits.linearSoft)) {
        return ConstraintMotion::Free;
    }

    return limits.linearLimit < ConstraintMinLinearLimit ? ConstraintMotion::Locked
                                                         : ConstraintMotion::Limited;
}

// 각 자유도 하나의 실효 값이다(라디안).
struct AngularAxis {
    ConstraintMotion motion = ConstraintMotion::Free;
    double radians = 0.0;
};

AngularAxis EffectiveAngularAxis(ConstraintMotion motion, double degrees,
                                 const ConstraintSoftLimit& soft) noexcept {
    AngularAxis axis;
    axis.motion = motion;
    if (motion != ConstraintMotion::Limited) {
        return axis;
    }

    if (SkipsSoftLimit(soft)) {
        axis.motion = ConstraintMotion::Free;
        return axis;
    }

    axis.radians = math::DegreesToRadians(degrees);
    if (axis.radians < ConstraintMinAngularLimitRadians) {
        if (!soft.soft) {
            axis.motion = ConstraintMotion::Locked;
            return axis;
        }

        axis.radians = ConstraintMinAngularLimitRadians;
    }

    return axis;
}

// Jolt 축마다의 한계와 한계 spring, 반경 한계 축 mask다(8.4절 — 회전은 swing 둘이 spring 하나를
// 같이 쓴다, UE).
struct JointLimits {
    float min[JointAxes] = {};
    float max[JointAxes] = {};
    JPH::SpringSettings springs[JointTranslationAxes];
    JPH::SpringSettings swingSpring;
    JPH::SpringSettings twistSpring;
    // Limited 선형 축이 둘 이상이면 그 축들(bit 0 = X)이 반경 한계 하나다(UE 원기둥·구 — Jolt
    // SixDOFConstraint::SetRadialTranslationLimit, 0이면 축별).
    uint32 radialAxes = 0;
    // hard 한계의 restitution이다(UE — soft 한계는 되튀지 않는다, 8.4절 PH8e3).
    float linearRestitution = 0.0f;
    float swingRestitution = 0.0f;
    float twistRestitution = 0.0f;
};

// soft 한계는 restitution을 쓰지 않는다(UE 속도 단계가 soft 축을 건너뛴다 — 8.4절).
float HardLimitRestitution(const ConstraintSoftLimit& soft) noexcept {
    return soft.soft ? 0.0f : static_cast<float>(soft.restitution);
}

// soft 각 한계 spring이다(UE 가속도 방식 — PBDJointCachedSolverGaussSeidel.cpp:1290–1297).
JPH::SpringSettings MakeAngularLimitSpring(const ConstraintSoftLimit& soft) noexcept {
    return JPH::SpringSettings(JPH::ESpringMode::MassNormalizedStiffnessAndDamping,
                               static_cast<float>(soft.stiffness * SoftAngularStiffnessScale),
                               static_cast<float>(soft.damping * SoftAngularDampingScale));
}

void SetFree(JointLimits& out, int axis, float range) noexcept {
    out.min[axis] = -range;
    out.max[axis] = range;
}

JointLimits MakeJointLimits(const ConstraintLimits& limits) noexcept {
    JointLimits out;
    const ConstraintMotion linear[JointTranslationAxes] = {
        EffectiveLinearMotion(limits.linearX, limits),
        EffectiveLinearMotion(limits.linearY, limits),
        EffectiveLinearMotion(limits.linearZ, limits)};
    const float linearMeters = ToJoltLength(limits.linearLimit);
    int limitedLinear = 0;
    uint32 limitedLinearAxes = 0;
    for (int axis = 0; axis < JointTranslationAxes; ++axis) {
        switch (linear[axis]) {
        case ConstraintMotion::Free:
            SetFree(out, axis, NumericLimits<float>::Max());
            break;
        case ConstraintMotion::Locked:
            break;
        case ConstraintMotion::Limited:
            SetFree(out, axis, linearMeters);
            ++limitedLinear;
            limitedLinearAxes |= 1u << axis;
            // spring은 Limited 축에만 둔다(Jolt는 고정 축에도 spring을 걸고 점 구속을 끈다 —
            // SixDOFConstraint.cpp:389–412). 가속도 방식(UE soft 한계 —
            // PBDJointConstraints.cpp:369–370). 반경 한계는 가장 낮은 축 spring을 쓴다(축마다 같은
            // 값). 감쇠만 있으면 damper, 스텝이 풀 수 없는 강성은 hard다(Jolt 수정 — 8.4절).
            if (limits.linearSoft.soft) {
                out.springs[axis] = JPH::SpringSettings(
                    JPH::ESpringMode::MassNormalizedStiffnessAndDamping,
                    static_cast<float>(limits.linearSoft.stiffness * SoftLinearStiffnessScale),
                    static_cast<float>(limits.linearSoft.damping * SoftLinearDampingScale));
            }
            break;
        }
    }

    if (limitedLinear >= RadialLinearMinAxes) {
        out.radialAxes = limitedLinearAxes;
    }

    // Locked·Free 축은 Jolt가 되튀기지 않으므로 값을 그대로 넘긴다.
    out.linearRestitution = HardLimitRestitution(limits.linearSoft);
    out.swingRestitution = HardLimitRestitution(limits.swingSoft);
    out.twistRestitution = HardLimitRestitution(limits.twistSoft);

    struct AngularInput {
        int axis;
        ConstraintMotion motion;
        double degrees;
        const ConstraintSoftLimit* soft;
        JPH::SpringSettings* spring;
    };
    const AngularInput angular[] = {{JointTwistAxis, limits.twist, limits.twistLimitDegrees,
                                     &limits.twistSoft, &out.twistSpring},
                                    {JointSwing2Axis, limits.swing2, limits.swing2LimitDegrees,
                                     &limits.swingSoft, &out.swingSpring},
                                    {JointSwing1Axis, limits.swing1, limits.swing1LimitDegrees,
                                     &limits.swingSoft, &out.swingSpring}};
    for (const AngularInput& input : angular) {
        const AngularAxis axis = EffectiveAngularAxis(input.motion, input.degrees, *input.soft);
        switch (axis.motion) {
        case ConstraintMotion::Free:
            // Jolt는 ±π를 덮는 회전 축을 자유로 본다(SixDOFConstraint.cpp:106–136).
            SetFree(out, input.axis, JPH::JPH_PI);
            break;
        case ConstraintMotion::Locked:
            break;
        case ConstraintMotion::Limited:
            SetFree(out, input.axis, static_cast<float>(axis.radians));
            // spring은 Limited 축에만 둔다(Locked는 soft가 없다 — UE). Jolt는 swing 한 축만
            // Limited여도 그 축에만 spring을 쓴다(SwingTwistConstraintPart Rocks 수정).
            if (input.soft->soft) {
                *input.spring = MakeAngularLimitSpring(*input.soft);
            }

            break;
        }
    }

    return out;
}

// 한계 restitution과 문턱(cm/s → m/s)을 넣는다(Jolt 수정 — settings에 칸이 없다, 8.4절 PH8e3).
void SetJointRestitution(JPH::SixDOFConstraint& joint, const JointLimits& limits) noexcept {
    joint.SetLimitsRestitution(limits.linearRestitution, limits.swingRestitution,
                               limits.twistRestitution,
                               ToJoltLength(LinearRestitutionVelocityThreshold),
                               static_cast<float>(AngularRestitutionVelocityThreshold));
}

// ---- drive(8.4절 PH8c) ----

// UE는 stiffness를 위치 drive에서만, damping을 속도 drive에서만
// 쓴다(PBDJointConstraintUtilities.cpp :482–515). 위치만 → Position(damping 0), 속도만 →
// PositionAndVelocity(stiffness 0 — Jolt Velocity는 hard라 쓰지 않는다), 둘 다 →
// PositionAndVelocity, 없음 → Off(8.4절).
JPH::EMotorState MotorStateOf(const ConstraintDrive& drive) noexcept {
    if (drive.positionDrive && !drive.velocityDrive) {
        return JPH::EMotorState::Position;
    }

    return drive.positionDrive || drive.velocityDrive ? JPH::EMotorState::PositionAndVelocity
                                                      : JPH::EMotorState::Off;
}

// drive 하나의 Jolt motor 값이다. 가속도 방식은 질량 정규화 spring과 질량 정규화 한도(Rocks Jolt
// 수정 — PMD28), 힘 방식은 SI 값이다(선형 kg/s²·kg/s는 같은 값, 각은 kg·cm² → kg·m²).
JPH::MotorSettings MakeMotorSettings(const ConstraintDrive& drive, bool accelerationMode,
                                     bool angular, double driveScale) noexcept {
    const double unit = !accelerationMode && angular ? SquareMetersPerSquareCentimeter : 1.0;
    const double stiffness = drive.positionDrive ? drive.stiffness * driveScale * unit : 0.0;
    const double damping = drive.velocityDrive ? drive.damping * driveScale * unit : 0.0;
    JPH::MotorSettings settings;
    settings.mSpringSettings =
        JPH::SpringSettings(accelerationMode ? JPH::ESpringMode::MassNormalizedStiffnessAndDamping
                                             : JPH::ESpringMode::StiffnessAndDamping,
                            static_cast<float>(stiffness), static_cast<float>(damping));
    // 0은 무제한이다(UE MaxForce 0 — 기본 ±FLT_MAX를 둔다).
    if (drive.maxForce > 0.0) {
        // 가속도 방식: 선형 cm/s² → m/s², 각 rad/s² 그대로. 힘 방식: kg·cm/s² → N,
        // kg·cm²/s² → N·m.
        if (angular) {
            settings.SetTorqueLimit(static_cast<float>(
                accelerationMode ? drive.maxForce
                                 : drive.maxForce * SquareMetersPerSquareCentimeter));
        } else {
            settings.SetForceLimit(static_cast<float>(drive.maxForce * MetersPerCentimeter));
        }

        settings.mMassNormalizedLimits = accelerationMode;
    }

    return settings;
}

// Jolt 축마다의 motor 상태·값이다(8.4절).
struct JointMotors {
    JPH::EMotorState states[JointAxes] = {JPH::EMotorState::Off, JPH::EMotorState::Off,
                                          JPH::EMotorState::Off, JPH::EMotorState::Off,
                                          JPH::EMotorState::Off, JPH::EMotorState::Off};
    JPH::MotorSettings settings[JointAxes];
    // SLERP 각속도 drive가 켜졌는지다(목표는 부모 frame — 스텝마다 자식 축으로 돌린다).
    bool slerpVelocity = false;
};

// 실효 Locked 축(강등·승격 뒤)의 drive는 끈다. SLERP는 회전 축 하나라도 Locked면 세 회전 motor를
// 모두 끈다(UE PBDJointCachedSolverGaussSeidel.cpp:1829–1831, 2497, 2504–2507 — Jolt는 고정 축에도
// motor를 걸어 잠금과 싸운다).
JointMotors MakeJointMotors(const ConstraintLimits& limits,
                            const ConstraintDrives& drives) noexcept {
    JointMotors out;
    const ConstraintMotion linear[JointTranslationAxes] = {
        EffectiveLinearMotion(limits.linearX, limits),
        EffectiveLinearMotion(limits.linearY, limits),
        EffectiveLinearMotion(limits.linearZ, limits)};
    const ConstraintDrive* linearDrives[JointTranslationAxes] = {&drives.linearX, &drives.linearY,
                                                                 &drives.linearZ};
    for (int axis = 0; axis < JointTranslationAxes; ++axis) {
        if (linear[axis] == ConstraintMotion::Locked) {
            continue;
        }

        out.states[axis] = MotorStateOf(*linearDrives[axis]);
        out.settings[axis] =
            MakeMotorSettings(*linearDrives[axis], drives.linearAccelerationMode, false, 1.0);
    }

    // Jolt 회전 축 X·Y·Z = Twist·Swing2·Swing1(8.4절).
    const bool locked[JointRotationAxes] = {
        EffectiveAngularAxis(limits.twist, limits.twistLimitDegrees, limits.twistSoft).motion ==
            ConstraintMotion::Locked,
        EffectiveAngularAxis(limits.swing2, limits.swing2LimitDegrees, limits.swingSoft).motion ==
            ConstraintMotion::Locked,
        EffectiveAngularAxis(limits.swing1, limits.swing1LimitDegrees, limits.swingSoft).motion ==
            ConstraintMotion::Locked};
    const int rotationAxes[JointRotationAxes] = {JointTwistAxis, JointSwing2Axis, JointSwing1Axis};
    const double driveScale = drives.solverValues ? 1.0 : AngularDriveScale;
    const bool slerp = drives.angularMode == AngularDriveMode::Slerp;
    if (slerp && (locked[0] || locked[1] || locked[2])) {
        return out;
    }

    for (int index = 0; index < JointRotationAxes; ++index) {
        if (locked[index]) {
            continue;
        }

        const ConstraintDrive& drive =
            slerp ? drives.slerp : (index == 0 ? drives.twist : drives.swing);
        out.states[rotationAxes[index]] = MotorStateOf(drive);
        out.settings[rotationAxes[index]] =
            MakeMotorSettings(drive, drives.angularAccelerationMode, true, driveScale);
    }

    out.slerpVelocity = slerp && drives.slerp.velocityDrive;
    return out;
}

// constraint 공간 cm 값의 성분을 m로 바꾼다(목표는 축 재배치를 하지 않는다 — 8.4절).
JPH::Vec3 ToJoltConstraintSpaceLength(const Vec3d& centimeters) noexcept {
    return JPH::Vec3(ToJoltLength(centimeters.x), ToJoltLength(centimeters.y),
                     ToJoltLength(centimeters.z));
}

// UE 각속도 목표(rev/s)의 rad/s 성분이다(PhysInterface_Chaos.cpp:480).
JPH::Vec3 AngularVelocityTargetRadians(const ConstraintDrives& drives) noexcept {
    const Vec3d radians = drives.angularVelocityTarget * math::TwoPi<double>;
    return JPH::Vec3(static_cast<float>(radians.x), static_cast<float>(radians.y),
                     static_cast<float>(radians.z));
}

// 쌍 키다(낮은 칸, 높은 칸).
uint64 IgnorePairKey(uint32 first, uint32 second) noexcept {
    const uint32 low = first < second ? first : second;
    const uint32 high = first < second ? second : first;
    return (static_cast<uint64>(low) << 32u) | static_cast<uint64>(high);
}

usize LowerBound(const Array<uint64>& keys, uint64 key) noexcept {
    usize low = 0;
    usize high = keys.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (keys[middle] < key) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low;
}

// 상대 회전을 축 하나로 비튼 각이다(UE FQuat::GetTwistAngle — 라디안, 감은 값).
double TwistAngleAbout(const Quatd& rotation, const Vec3d& axis) noexcept {
    const double along = axis.x * rotation.x + axis.y * rotation.y + axis.z * rotation.z;
    return math::UnwindRadians(2.0 * math::Atan2(along, rotation.w));
}

} // namespace

bool JoltPhysicsScene::IgnorePairFilter::CanCollide(const JPH::CollisionGroup& first,
                                                    const JPH::CollisionGroup& second) const {
    const JPH::CollisionGroup::GroupID a = first.GetGroupID();
    const JPH::CollisionGroup::GroupID b = second.GetGroupID();
    if (a == JPH::CollisionGroup::cInvalidGroup || b == JPH::CollisionGroup::cInvalidGroup) {
        return true;
    }

    return !scene_.IsIgnoredPair(a, b);
}

const JoltPhysicsScene::ConstraintSlot*
JoltPhysicsScene::FindConstraint(PhysicsConstraintHandle constraint) const noexcept {
    if (constraint.IsNull() || constraint.index >= constraints_.Size()) {
        return nullptr;
    }

    const ConstraintSlot& slot = constraints_[constraint.index];
    return slot.live && slot.generation == constraint.generation ? &slot : nullptr;
}

Result<PhysicsConstraintHandle>
JoltPhysicsScene::CreateConstraint(const PhysicsConstraintDesc& desc) noexcept {
    AssertNotStepping();
    PhysicsBodyHandle child = desc.child;
    PhysicsBodyHandle parent = desc.parent;
    Transform childFrame = desc.childFrame;
    Transform parentFrame = desc.parentFrame;
    // 자식이 없으면 UE처럼 바꿔 있는 body를 자식으로 둔다(ChaosEngineInterface.cpp:1397–1462).
    if (child.IsNull()) {
        child = parent;
        parent = PhysicsBodyHandle{};
        const Transform frame = childFrame;
        childFrame = parentFrame;
        parentFrame = frame;
    }

    if (child.IsNull() || child == parent || !IsValidConstraintFrame(childFrame) ||
        !IsValidConstraintFrame(parentFrame) || !IsValidConstraintLimits(desc.limits) ||
        !IsValidConstraintDrives(desc.drives) || !IsValidConstraintBreakSettings(desc.breaking)) {
        return Result<PhysicsConstraintHandle>::Failure(ErrorCode::InvalidArgument);
    }

    if (FindSlot(child) == nullptr || (!parent.IsNull() && FindSlot(parent) == nullptr)) {
        return Result<PhysicsConstraintHandle>::Failure(ErrorCode::StaleHandle);
    }

    // 둘 다 Static이면 만들지 않는다(UE ConstraintInstance.cpp:473–482 — 월드는 Static과 같다).
    const bool childStatic = slots_[child.index].motion == BodyMotion::Static;
    const bool parentStatic = parent.IsNull() || slots_[parent.index].motion == BodyMotion::Static;
    if (childStatic && parentStatic) {
        return Result<PhysicsConstraintHandle>::Failure(ErrorCode::InvalidArgument);
    }

    uint32 index = 0;
    if (!freeConstraints_.IsEmpty()) {
        index = freeConstraints_.TryPopBack().Value();
    } else {
        // 빈 칸 목록도 칸 수만큼 미리 잡아 DestroyConstraint의 반납이 실패하지 않게 한다.
        if (auto reserved = freeConstraints_.TryReserve(constraints_.Size() + 1); !reserved) {
            return Result<PhysicsConstraintHandle>::Failure(reserved.Error());
        }

        if (auto pushed = constraints_.TryPushBack(ConstraintSlot()); !pushed) {
            return Result<PhysicsConstraintHandle>::Failure(pushed.Error());
        }

        index = static_cast<uint32>(constraints_.Size() - 1);
    }

    ConstraintSlot& slot = constraints_[index];
    slot.live = true;
    slot.child = child;
    slot.parent = parent;
    slot.childFrame = childFrame;
    slot.parentFrame = parentFrame;
    slot.limits = desc.limits;
    slot.drives = desc.drives;
    slot.breaking = desc.breaking;
    slot.disableCollision = desc.disableCollision;
    slot.owner = desc.owner;
    slot.onBroken = desc.onBroken;
    if (desc.disableCollision) {
        if (auto added = AddIgnorePair(slot); !added) {
            slot.live = false;
            (void)freeConstraints_.TryPushBack(index);
            return Result<PhysicsConstraintHandle>::Failure(added.Error());
        }
    }

    SetSlerpVelocity(slot, MakeJointMotors(slot.limits, slot.drives).slerpVelocity);
    AttachJoint(slot);

    // 생성은 두 body를 깨우고, 둘 다 잠든 Dynamic body였을 때만 다시 재운다(UE
    // ConstraintInstance.cpp:631–663 — AreAllSleeping은 월드·Static·Kinematic에 거짓이라 그 상대와
    // 묶인 body는 깨어난다). 그래서 둘 다 잠든 Dynamic이면 그대로 두고 아니면 깨운다. 물리 끈
    // body는 broadphase 밖이라 깨우지 않는다(9.9.5절).
    JPH::BodyInterface& bodies = system_.GetBodyInterface();
    const BodySlot& childSlot = slots_[child.index];
    const BodySlot* parentSlot = parent.IsNull() ? nullptr : &slots_[parent.index];
    // 물리 끈 Dynamic은 깨어 있다고 본다(ReadKinematics와 같다 — 9.9.5절).
    const auto sleepingDynamic = [&](const BodySlot* body) noexcept {
        return body != nullptr && body->motion == BodyMotion::Dynamic && !body->physicsDisabled &&
               !bodies.IsActive(body->body);
    };
    if (!sleepingDynamic(&childSlot) || !sleepingDynamic(parentSlot)) {
        if (childSlot.motion != BodyMotion::Static && !childSlot.physicsDisabled) {
            bodies.ActivateBody(childSlot.body);
        }

        if (parentSlot != nullptr && parentSlot->motion != BodyMotion::Static &&
            !parentSlot->physicsDisabled) {
            bodies.ActivateBody(parentSlot->body);
        }
    }

    return Result<PhysicsConstraintHandle>::Success(
        PhysicsConstraintHandle{index, slot.generation});
}

void JoltPhysicsScene::DestroyConstraint(PhysicsConstraintHandle constraint) noexcept {
    AssertNotStepping();
    if (FindConstraint(constraint) == nullptr) {
        return;
    }

    ConstraintSlot& slot = constraints_[constraint.index];
    DetachJoint(slot);
    RemoveIgnorePair(slot);
    SetSlerpVelocity(slot, false);
    const uint32 generation = slot.generation + 1 == 0 ? 1 : slot.generation + 1;
    slot = ConstraintSlot();
    slot.generation = generation;
    (void)freeConstraints_.TryPushBack(constraint.index);
}

Result<void> JoltPhysicsScene::SetConstraintLimits(PhysicsConstraintHandle constraint,
                                                   const ConstraintLimits& limits) noexcept {
    AssertNotStepping();
    if (FindConstraint(constraint) == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (constraints_[constraint.index].broken) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    if (!IsValidConstraintLimits(limits)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ConstraintSlot& slot = constraints_[constraint.index];
    slot.limits = limits;
    ApplyJointLimits(slot);
    // 실효 Locked 축이 바뀌면 drive도 바뀐다(8.4절).
    SetSlerpVelocity(slot, MakeJointMotors(slot.limits, slot.drives).slerpVelocity);
    ApplyJointMotors(slot);
    return Result<void>::Success();
}

Result<void> JoltPhysicsScene::SetConstraintDrives(PhysicsConstraintHandle constraint,
                                                   const ConstraintDrives& drives) noexcept {
    AssertNotStepping();
    if (FindConstraint(constraint) == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (constraints_[constraint.index].broken) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    if (!IsValidConstraintDrives(drives)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // body를 깨우지 않는다(UE setter — 8.3절 PMU7).
    ConstraintSlot& slot = constraints_[constraint.index];
    slot.drives = drives;
    SetSlerpVelocity(slot, MakeJointMotors(slot.limits, slot.drives).slerpVelocity);
    ApplyJointMotors(slot);
    return Result<void>::Success();
}

Result<void>
JoltPhysicsScene::SetConstraintBreak(PhysicsConstraintHandle constraint,
                                     const ConstraintBreakSettings& breaking) noexcept {
    AssertNotStepping();
    if (FindConstraint(constraint) == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (constraints_[constraint.index].broken) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    if (!IsValidConstraintBreakSettings(breaking)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 다음 고정 스텝 뒤부터 본다. body를 깨우지 않는다(UE setter — 8.3절).
    constraints_[constraint.index].breaking = breaking;
    return Result<void>::Success();
}

Result<PhysicsBodyHandle>
JoltPhysicsScene::CreateAnchorBody(const Transform& worldTransform) noexcept {
    AssertNotStepping();
    if (!worldTransform.IsValid() ||
        !worldTransform.scale.Equals(Vec3d::One(), ConstraintFrameScaleTolerance)) {
        return Result<PhysicsBodyHandle>::Failure(ErrorCode::InvalidArgument);
    }

    // 충돌 없음(ResolvedCollision 기본)이라 참여 bit가 없어 QueryOnly broadphase 층이다 — 쌍·질의가
    // 없다(6.1절). 컴포넌트가 없어 결과 반영·통지에도 나오지 않는다.
    const BodyShapeElement sphere = BodyShapeElement::Sphere(AnchorSphereRadius);
    BodyCreateDesc desc;
    desc.geometry = Span<const BodyShapeElement>(&sphere, 1);
    desc.worldTransform = worldTransform;
    desc.motion = BodyMotion::Kinematic;
    return CreateBody(desc);
}

Result<void> JoltPhysicsScene::SetConstraintFrames(PhysicsConstraintHandle constraint,
                                                   const Transform& childFrame,
                                                   const Transform& parentFrame) noexcept {
    AssertNotStepping();
    if (FindConstraint(constraint) == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (constraints_[constraint.index].broken) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    if (!IsValidConstraintFrame(childFrame) || !IsValidConstraintFrame(parentFrame)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ConstraintSlot& slot = constraints_[constraint.index];
    slot.childFrame = childFrame;
    slot.parentFrame = parentFrame;
    // Jolt SixDOF는 frame setter가 없어 다시 만든다(UE SetRefFrame도 joint 설정 전체를 다시
    // 넣는다).
    if (slot.joint != nullptr) {
        DetachJoint(slot);
        AttachJoint(slot);
    }

    return Result<void>::Success();
}

Result<void> JoltPhysicsScene::SetConstraintDisableCollision(PhysicsConstraintHandle constraint,
                                                             bool disable) noexcept {
    AssertNotStepping();
    if (FindConstraint(constraint) == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (constraints_[constraint.index].broken) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    ConstraintSlot& slot = constraints_[constraint.index];
    // 떨어진 constraint(body 없음)는 값만 저장한다(8.3절).
    if (slot.joint != nullptr) {
        if (disable) {
            if (auto added = AddIgnorePair(slot); !added) {
                return added;
            }
        } else {
            RemoveIgnorePair(slot);
        }
    }

    slot.disableCollision = disable;
    return Result<void>::Success();
}

Result<ConstraintState>
JoltPhysicsScene::ReadConstraint(PhysicsConstraintHandle constraint) const noexcept {
    const ConstraintSlot* slot = FindConstraint(constraint);
    if (slot == nullptr) {
        return Result<ConstraintState>::Failure(ErrorCode::StaleHandle);
    }

    ConstraintState state;
    state.broken = slot->broken;
    if (slot->joint == nullptr) {
        return Result<ConstraintState>::Success(state);
    }

    // 자식 frame의 부모 frame 기준 상대 회전을 축마다 비튼다(UE
    // GetConstraintBodiesRelativeTransform — ChaosEngineInterface.cpp:1681–1701). Rocks 좌표에서
    // 계산한다.
    const JPH::BodyInterface& bodies = system_.GetBodyInterface();
    const Quatd childWorld = FromJoltRotation(bodies.GetRotation(slots_[slot->child.index].body)) *
                             slot->childFrame.rotation;
    Quatd parentWorld = slot->parentFrame.rotation;
    if (!slot->parent.IsNull()) {
        parentWorld =
            FromJoltRotation(bodies.GetRotation(slots_[slot->parent.index].body)) * parentWorld;
    }

    const Quatd relative = parentWorld.Conjugate() * childWorld;
    state.attached = true;
    state.linearForce = slot->linearForce;
    state.angularTorque = slot->angularTorque;
    state.twistRadians = TwistAngleAbout(relative, Vec3d(1.0, 0.0, 0.0));
    state.swing1Radians = TwistAngleAbout(relative, Vec3d(0.0, 0.0, 1.0));
    state.swing2Radians = TwistAngleAbout(relative, Vec3d(0.0, 1.0, 0.0));
    return Result<ConstraintState>::Success(state);
}

void JoltPhysicsScene::AttachJoint(ConstraintSlot& slot) noexcept {
    JPH::BodyInterface& bodies = system_.GetBodyInterface();
    BodySlot& child = slots_[slot.child.index];
    BodySlot* parent = slot.parent.IsNull() ? nullptr : &slots_[slot.parent.index];
    // 처음 constraint가 붙는 body는 지금 질량 중심을 기준으로 둔다(뒤 변경은
    // SyncConstraintCenters).
    const auto prepare = [&](BodySlot& body) noexcept {
        if (body.constraints == 0) {
            body.constraintCenter = bodies.GetShape(body.body)->GetCenterOfMass();
        }

        ++body.constraints;
    };
    prepare(child);
    if (parent != nullptr) {
        prepare(*parent);
    }

    // body 1 = 부모(없으면 Jolt 월드 고정 body — 위치는 월드), body 2 = 자식(PMD23). 위치는 질량
    // 중심 기준 body 공간(m), 축은 축 재배치 A로 옮긴 frame X·Y다(8.4절).
    JPH::SixDOFConstraintSettings settings;
    settings.mSpace = JPH::EConstraintSpace::LocalToBodyCOM;
    settings.mSwingType = JPH::ESwingType::Pyramid;
    if (parent != nullptr) {
        settings.mPosition1 =
            JPH::RVec3(ToJoltDisplacement(slot.parentFrame.translation) - parent->constraintCenter);
    } else {
        settings.mPosition1 = ToJoltPosition(slot.parentFrame.translation, origin_);
    }

    settings.mAxisX1 = AxisToJolt(slot.parentFrame.rotation.GetAxisX()).Normalized();
    settings.mAxisY1 = AxisToJolt(slot.parentFrame.rotation.GetAxisY()).Normalized();
    settings.mPosition2 =
        JPH::RVec3(ToJoltDisplacement(slot.childFrame.translation) - child.constraintCenter);
    settings.mAxisX2 = AxisToJolt(slot.childFrame.rotation.GetAxisX()).Normalized();
    settings.mAxisY2 = AxisToJolt(slot.childFrame.rotation.GetAxisY()).Normalized();
    const JointLimits limits = MakeJointLimits(slot.limits);
    for (int axis = 0; axis < JointAxes; ++axis) {
        settings.mLimitMin[axis] = limits.min[axis];
        settings.mLimitMax[axis] = limits.max[axis];
    }

    for (int axis = 0; axis < JointTranslationAxes; ++axis) {
        settings.mLimitsSpringSettings[axis] = limits.springs[axis];
    }

    // 두 body는 살아 있고 잠그지 않은 상태라 Jolt가 늘 만든다(null은 body 잠금 실패뿐).
    JPH::TwoBodyConstraint* created = bodies.CreateConstraint(
        &settings, parent != nullptr ? parent->body : JPH::BodyID(), child.body);
    ROCKS_ASSERT(created != nullptr);
    slot.joint = static_cast<JPH::SixDOFConstraint*>(created);
    // 회전 한계 spring·반경 한계 mask는 Jolt settings에 칸이 없어 만든 뒤 넣는다(Rocks 수정).
    slot.joint->SetRotationLimitsSpringSettings(limits.swingSpring, limits.twistSpring);
    slot.joint->SetRadialTranslationLimit(limits.radialAxes);
    SetJointRestitution(*slot.joint, limits);
    system_.AddConstraint(created);
    ApplyJointMotors(slot);
    // 물리 끈 body에 붙은 구속은 꺼진 채 둔다(다시 켜면 SyncBodyJoints — 9.9.5절).
    if (!JointRuns(slot)) {
        slot.joint->SetEnabled(false);
    }
}

bool JoltPhysicsScene::JointRuns(const ConstraintSlot& slot) const noexcept {
    if (slot.broken || slots_[slot.child.index].physicsDisabled) {
        return false;
    }

    return slot.parent.IsNull() || !slots_[slot.parent.index].physicsDisabled;
}

void JoltPhysicsScene::SyncBodyJoints(PhysicsBodyHandle body, bool wakePartners) noexcept {
    if (slots_[body.index].constraints == 0) {
        return;
    }

    JPH::BodyInterface& bodies = system_.GetBodyInterface();
    for (ConstraintSlot& slot : constraints_) {
        if (!slot.live || slot.joint == nullptr || (slot.child != body && slot.parent != body)) {
            continue;
        }

        // Jolt 구속은 켜짐만 바꾼다(칸 값·충돌 끔 쌍·SLERP 표지는 둔다 — 꺼진 구속은 활성이 아니라
        // MarkSolvingConstraints가 풀지 않는다).
        slot.joint->SetEnabled(JointRuns(slot));
        const PhysicsBodyHandle partner = slot.child == body ? slot.parent : slot.child;
        if (!wakePartners || partner.IsNull()) {
            continue;
        }

        // 상대 body를 깨운다(Chaos island 깨움 — 잠든 상대가 풀린 구속에 매달린 채 남지 않게).
        const BodySlot& other = slots_[partner.index];
        if (other.motion != BodyMotion::Static && !other.physicsDisabled) {
            bodies.ActivateBody(other.body);
        }
    }
}

void JoltPhysicsScene::DetachJoint(ConstraintSlot& slot) noexcept {
    if (slot.joint == nullptr) {
        return;
    }

    system_.RemoveConstraint(slot.joint.GetPtr());
    slot.joint = nullptr;
    slot.linearForce = Vec3d::Zero();
    slot.angularTorque = Vec3d::Zero();
    --slots_[slot.child.index].constraints;
    if (!slot.parent.IsNull()) {
        --slots_[slot.parent.index].constraints;
    }
}

void JoltPhysicsScene::DetachBodyConstraints(uint32 bodyIndex) noexcept {
    const BodySlot& body = slots_[bodyIndex];
    if (body.constraints == 0 && body.ignorePairs == 0) {
        return;
    }

    const PhysicsBodyHandle handle{bodyIndex, body.generation};
    for (ConstraintSlot& slot : constraints_) {
        if (!slot.live || (slot.child != handle && slot.parent != handle)) {
            continue;
        }

        DetachJoint(slot);
        RemoveIgnorePair(slot);
    }

    // API 몫 쌍도 뺀다(칸이 다시 쓰여도 다음 body가 무시 쌍을 물려받지 않게 — 9.4절).
    RemoveApiIgnorePairs(bodyIndex);
}

void JoltPhysicsScene::SyncConstraintCenters(uint32 bodyIndex) noexcept {
    BodySlot& body = slots_[bodyIndex];
    if (body.constraints == 0) {
        return;
    }

    const JPH::Vec3 center = system_.GetBodyInterface().GetShape(body.body)->GetCenterOfMass();
    const JPH::Vec3 delta = center - body.constraintCenter;
    if (delta == JPH::Vec3::sZero()) {
        return;
    }

    // Jolt frame은 질량 중심 기준이라 차이만 알린다(warm start·상태 유지 — Constraint.h:162–166).
    const PhysicsBodyHandle handle{bodyIndex, body.generation};
    for (ConstraintSlot& slot : constraints_) {
        if (slot.live && slot.joint != nullptr && (slot.child == handle || slot.parent == handle)) {
            slot.joint->NotifyShapeChanged(body.body, delta);
        }
    }

    body.constraintCenter = center;
}

bool JoltPhysicsScene::IsIgnoredPair(uint32 first, uint32 second) const noexcept {
    if (ignoreKeys_.IsEmpty()) {
        return false;
    }

    const uint64 key = IgnorePairKey(first, second);
    const usize at = LowerBound(ignoreKeys_, key);
    return at < ignoreKeys_.Size() && ignoreKeys_[at] == key;
}

Result<void> JoltPhysicsScene::AddIgnoreCount(uint32 first, uint32 second) noexcept {
    const uint64 key = IgnorePairKey(first, second);
    const usize at = LowerBound(ignoreKeys_, key);
    if (at < ignoreKeys_.Size() && ignoreKeys_[at] == key) {
        ++ignoreCounts_[at];
    } else {
        if (auto reserved = ignoreKeys_.TryReserve(ignoreKeys_.Size() + 1); !reserved) {
            return reserved;
        }

        if (auto reserved = ignoreCounts_.TryReserve(ignoreCounts_.Size() + 1); !reserved) {
            return reserved;
        }

        (void)ignoreKeys_.TryInsert(key, at);
        (void)ignoreCounts_.TryInsert(1u, at);
    }

    for (const uint32 index : {first, second}) {
        if (slots_[index].ignorePairs++ == 0) {
            SetIgnoreGroup(index, true);
        }
    }

    return Result<void>::Success();
}

void JoltPhysicsScene::RemoveIgnoreCount(uint32 first, uint32 second) noexcept {
    const uint64 key = IgnorePairKey(first, second);
    const usize at = LowerBound(ignoreKeys_, key);
    ROCKS_ASSERT(at < ignoreKeys_.Size() && ignoreKeys_[at] == key);
    if (--ignoreCounts_[at] == 0) {
        (void)ignoreKeys_.TryRemoveAt(at);
        (void)ignoreCounts_.TryRemoveAt(at);
    }

    for (const uint32 index : {first, second}) {
        if (--slots_[index].ignorePairs == 0) {
            SetIgnoreGroup(index, false);
        }
    }
}

Result<void> JoltPhysicsScene::AddIgnorePair(ConstraintSlot& slot) noexcept {
    // 월드 고정은 상대 body가 없어 뜻이 없다.
    if (slot.ignoring || slot.parent.IsNull()) {
        return Result<void>::Success();
    }

    if (auto added = AddIgnoreCount(slot.child.index, slot.parent.index); !added) {
        return added;
    }

    slot.ignoring = true;
    return Result<void>::Success();
}

void JoltPhysicsScene::RemoveIgnorePair(ConstraintSlot& slot) noexcept {
    if (!slot.ignoring) {
        return;
    }

    RemoveIgnoreCount(slot.child.index, slot.parent.index);
    slot.ignoring = false;
}

Result<void> JoltPhysicsScene::DisableBodyPairCollision(PhysicsBodyHandle first,
                                                        PhysicsBodyHandle second) noexcept {
    AssertNotStepping();
    if (FindSlot(first) == nullptr || FindSlot(second) == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (first.index == second.index) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 이미 끈 쌍은 무동작이다(API 몫은 쌍마다 하나 — 9.4절).
    const uint64 key = IgnorePairKey(first.index, second.index);
    const usize at = LowerBound(apiIgnoreKeys_, key);
    if (at < apiIgnoreKeys_.Size() && apiIgnoreKeys_[at] == key) {
        return Result<void>::Success();
    }

    if (auto reserved = apiIgnoreKeys_.TryReserve(apiIgnoreKeys_.Size() + 1); !reserved) {
        return reserved;
    }

    if (auto added = AddIgnoreCount(first.index, second.index); !added) {
        return added;
    }

    (void)apiIgnoreKeys_.TryInsert(key, at);
    return Result<void>::Success();
}

void JoltPhysicsScene::EnableBodyPairCollision(PhysicsBodyHandle first,
                                               PhysicsBodyHandle second) noexcept {
    AssertNotStepping();
    if (FindSlot(first) == nullptr || FindSlot(second) == nullptr) {
        return;
    }

    const uint64 key = IgnorePairKey(first.index, second.index);
    const usize at = LowerBound(apiIgnoreKeys_, key);
    if (at >= apiIgnoreKeys_.Size() || apiIgnoreKeys_[at] != key) {
        return;
    }

    (void)apiIgnoreKeys_.TryRemoveAt(at);
    RemoveIgnoreCount(first.index, second.index);
}

void JoltPhysicsScene::RemoveApiIgnorePairs(uint32 bodyIndex) noexcept {
    usize kept = 0;
    for (usize at = 0; at < apiIgnoreKeys_.Size(); ++at) {
        const uint64 key = apiIgnoreKeys_[at];
        const uint32 low = static_cast<uint32>(key >> 32u);
        const uint32 high = static_cast<uint32>(key);
        if (low == bodyIndex || high == bodyIndex) {
            RemoveIgnoreCount(low, high);
            continue;
        }

        apiIgnoreKeys_[kept++] = key;
    }

    (void)apiIgnoreKeys_.TryResize(kept);
}

void JoltPhysicsScene::SetIgnoreGroup(uint32 bodyIndex, bool enabled) noexcept {
    const JPH::CollisionGroup group =
        enabled
            ? JPH::CollisionGroup(&ignoreFilter_, bodyIndex, JPH::CollisionGroup::cInvalidSubGroup)
            : JPH::CollisionGroup();
    system_.GetBodyInterface().SetCollisionGroup(slots_[bodyIndex].body, group);
}

void JoltPhysicsScene::ApplyJointLimits(ConstraintSlot& slot) noexcept {
    if (slot.joint == nullptr) {
        return;
    }

    const JointLimits limits = MakeJointLimits(slot.limits);
    slot.joint->SetTranslationLimits(JPH::Vec3(limits.min[0], limits.min[1], limits.min[2]),
                                     JPH::Vec3(limits.max[0], limits.max[1], limits.max[2]));
    slot.joint->SetRotationLimits(JPH::Vec3(limits.min[JointTwistAxis], limits.min[JointSwing2Axis],
                                            limits.min[JointSwing1Axis]),
                                  JPH::Vec3(limits.max[JointTwistAxis], limits.max[JointSwing2Axis],
                                            limits.max[JointSwing1Axis]));
    // 반경 mask는 새 한계 뒤에 넣는다(Jolt가 그 축들의 한계가 대칭·같은 값인지 본다).
    slot.joint->SetRadialTranslationLimit(limits.radialAxes);
    SetJointRestitution(*slot.joint, limits);
    for (int axis = 0; axis < JointTranslationAxes; ++axis) {
        slot.joint->SetLimitsSpringSettings(static_cast<JPH::SixDOFConstraintSettings::EAxis>(axis),
                                            limits.springs[axis]);
    }

    slot.joint->SetRotationLimitsSpringSettings(limits.swingSpring, limits.twistSpring);
}

void JoltPhysicsScene::ApplyJointMotors(ConstraintSlot& slot) noexcept {
    if (slot.joint == nullptr) {
        return;
    }

    using JointAxis = JPH::SixDOFConstraintSettings::EAxis;
    const JointMotors motors = MakeJointMotors(slot.limits, slot.drives);
    for (int axis = 0; axis < JointAxes; ++axis) {
        // 값을 먼저 넣는다(SetMotorState가 켜는 motor 값을 검사한다).
        slot.joint->GetMotorSettings(static_cast<JointAxis>(axis)) = motors.settings[axis];
        slot.joint->SetMotorState(static_cast<JointAxis>(axis), motors.states[axis]);
    }

    // 목표는 constraint 공간 성분 그대로다(8.4절): 선형은 부모(Jolt body 1) frame, 자세는 부모
    // frame에서 본 자식 frame(Jolt가 한계로 자른다 — 한계 뒤에 넣는다).
    const ConstraintDrives& drives = slot.drives;
    slot.joint->SetTargetPositionCS(ToJoltConstraintSpaceLength(drives.positionTarget));
    slot.joint->SetTargetVelocityCS(ToJoltConstraintSpaceLength(drives.velocityTarget));
    const Quatd orientation = drives.orientationTarget.ToQuaternion();
    slot.joint->SetTargetOrientationCS(
        JPH::Quat(static_cast<float>(orientation.x), static_cast<float>(orientation.y),
                  static_cast<float>(orientation.z), static_cast<float>(orientation.w))
            .Normalized());
    // Jolt 회전 motor는 자식(body 2) frame이다: TwistAndSwing 각속도(자식 축)는 그대로, SLERP
    // 각속도(부모 frame)는 지금 상대 자세로 돌린다(스텝마다 다시 — UpdateSlerpVelocityTargets).
    const JPH::Vec3 angularVelocity = AngularVelocityTargetRadians(drives);
    slot.joint->SetTargetAngularVelocityCS(
        motors.slerpVelocity
            ? slot.joint->GetRotationInConstraintSpace().Conjugated() * angularVelocity
            : angularVelocity);
}

void JoltPhysicsScene::SetSlerpVelocity(ConstraintSlot& slot, bool enabled) noexcept {
    if (slot.slerpVelocity == enabled) {
        return;
    }

    slot.slerpVelocity = enabled;
    if (enabled) {
        ++slerpVelocityConstraints_;
    } else {
        --slerpVelocityConstraints_;
    }
}

void JoltPhysicsScene::UpdateSlerpVelocityTargets() noexcept {
    if (slerpVelocityConstraints_ == 0) {
        return;
    }

    for (ConstraintSlot& slot : constraints_) {
        if (!slot.live || !slot.slerpVelocity || slot.joint == nullptr) {
            continue;
        }

        // ω자식 = q⁻¹ ω부모(q = 부모 frame에서 본 자식 frame — Jolt GetRotationInConstraintSpace).
        slot.joint->SetTargetAngularVelocityCS(
            slot.joint->GetRotationInConstraintSpace().Conjugated() *
            AngularVelocityTargetRadians(slot.drives));
    }
}

void JoltPhysicsScene::MarkSolvingConstraints() noexcept {
    if (constraints_.Size() == freeConstraints_.Size()) {
        return;
    }

    for (ConstraintSlot& slot : constraints_) {
        slot.solving = slot.live && slot.joint != nullptr && slot.joint->IsActive();
    }
}

void JoltPhysicsScene::CollectConstraintForces(float seconds) noexcept {
    if (constraints_.Size() == freeConstraints_.Size()) {
        return;
    }

    const double stepSeconds = static_cast<double>(seconds);
    for (uint32 index = 0; index < constraints_.Size(); ++index) {
        ConstraintSlot& slot = constraints_[index];
        // 꺼진(끊긴)·잠든 구속은 이번 step에 풀지 않았다 — 마지막 값을 두고 끊김도 보지 않는다(UE도
        // 잠든 island는 풀지 않는다). step 중 접촉으로 깨어난 구속도 이번 step에는 풀지 않았다.
        if (!slot.solving || slot.joint == nullptr) {
            continue;
        }

        slot.solving = false;

        // 자식(Jolt body 2)이 받은 충격량 합 / dt다(UE 출력 — 8.4절). collision step이 1이라
        // substep dt = 스텝 dt다.
        JPH::Vec3 linear;
        JPH::Vec3 angular;
        slot.joint->GetTotalWorldSpaceImpulse(linear, angular);
        slot.linearForce =
            math::NewtonsToKilogramCentimetersPerSecondSquared(AxisFromJolt(linear) / stepSeconds);
        slot.angularTorque = math::NewtonMetersToKilogramCentimetersSquaredPerSecondSquared(
            AxisFromJolt(angular) / stepSeconds);
        // UE GetJointShouldBreak처럼 크기가 문턱보다 클 때
        // 끊는다(PBDJointContainerSolver.cpp:63–84).
        const bool linearBreak = slot.breaking.linearBreakable &&
                                 slot.linearForce.Length() > slot.breaking.linearThreshold;
        const bool angularBreak = slot.breaking.angularBreakable &&
                                  slot.angularTorque.Length() > slot.breaking.angularThreshold;
        if (!linearBreak && !angularBreak) {
            continue;
        }

        // 끊는다: 구속은 꺼 두고 칸·충돌 끔 쌍은 남긴다(UE BreakConstraint — 8.3절). 끊긴 step의
        // 힘은 그대로 둔다.
        slot.broken = true;
        slot.joint->SetEnabled(false);
        SetSlerpVelocity(slot, false);
        if (slot.onBroken == nullptr) {
            continue;
        }

        const ConstraintBrokenNotice notice{PhysicsConstraintHandle{index, slot.generation},
                                            slot.owner, slot.onBroken};
        if (!brokenNotices_.TryPushBack(notice)) {
            Log::Error(LogPhysics,
                       "Physics step {Step} could not store the break notification of constraint "
                       "{Constraint} (out of memory); its owner is not notified",
                       steps_ + 1, index);
        }
    }
}

Span<const ConstraintBrokenNotice> JoltPhysicsScene::TakeBrokenConstraints() noexcept {
    AssertNotStepping();
    // 두 버퍼를 바꿔 쥐어 쌓는 쪽이 지난 프레임 용량을 다시 쓴다.
    Array<ConstraintBrokenNotice> previous = Move(takenBrokenNotices_);
    takenBrokenNotices_ = Move(brokenNotices_);
    brokenNotices_ = Move(previous);
    brokenNotices_.Clear();
    return takenBrokenNotices_.View();
}

} // namespace rocks::physics

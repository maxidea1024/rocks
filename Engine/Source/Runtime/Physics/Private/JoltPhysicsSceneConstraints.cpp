// JoltPhysicsScene의 constraint다(Docs/Design/PhysicsModule 8장 — PH8b): 두 body(한쪽은 월드) 사이
// Jolt SixDOFConstraint 생성·파괴, frame·한계(UE FConstraintInstance 값 — 강등·승격·Chaos 배율),
// 충돌 끔 쌍(GroupFilter), body 삭제·질량 중심 이동 처리, 상대 각도 읽기.
#include "JoltPhysicsScene.h"

#include "JoltConversions.h"
#include "PhysicsLog.h"

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Atomics.h>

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
// UE 각 한계 범위 상한(도 — FConeConstraint·FTwistConstraint ClampMax)이다.
constexpr double ConstraintMaxAngularLimitDegrees = 180.0;
// Chaos soft 선형 한계 배율이다(PC/Private/ChaosConstraintSettings.cpp:13–24).
constexpr double SoftLinearStiffnessScale = 1.5;
constexpr double SoftLinearDampingScale = 1.2;
// frame 회전 정규화 허용 오차다(Transform::IsValid 기본과 같다).
constexpr double ConstraintFrameRotationTolerance = 1.0e-4;
// frame scale이 1로 보이는 허용 오차다.
constexpr double ConstraintFrameScaleTolerance = 1.0e-6;
// 값 상한이다: Chaos 배율(최대 ×1.5)·cm → m를 거쳐 Jolt float에 넣어도 유한하게 남는다.
constexpr double ConstraintMaxValue = 1.0e30;
// UE는 Limited 선형 축이 이 수 이상이면 반지름 한계(원기둥·구)다(8.1절).
constexpr int RadialLinearMinAxes = 2;
constexpr int JointTranslationAxes = 3;
constexpr int JointAxes = static_cast<int>(JPH::SixDOFConstraintSettings::EAxis::Num);
// Jolt 축 번호다(SixDOFConstraint EAxis): Twist = 회전 X, Swing2(UE Y축 회전) = 회전 Y, Swing1(UE
// Z축 회전) = 회전 Z(8.4절 — 축 재배치는 행렬식 +1이라 constraint 공간 축이 그대로 대응한다).
constexpr int JointTwistAxis = static_cast<int>(JPH::SixDOFConstraintSettings::EAxis::RotationX);
constexpr int JointSwing2Axis = static_cast<int>(JPH::SixDOFConstraintSettings::EAxis::RotationY);
constexpr int JointSwing1Axis = static_cast<int>(JPH::SixDOFConstraintSettings::EAxis::RotationZ);

// UE 모양과 다른 근사의 종류다(8.4절 PH8e 전 — 종류마다 프로세스에서 한 번 Warning).
enum class LimitApproximation : uint32 {
    AngularSoft,
    RadialLinear,
    Restitution,
    Count
};

void WarnApproximation(LimitApproximation kind) noexcept {
    static uint32 reported[static_cast<usize>(LimitApproximation::Count)] = {};
    if (platform::AtomicExchange(&reported[static_cast<usize>(kind)], 1u) != 0) {
        return;
    }

    switch (kind) {
    case LimitApproximation::AngularSoft:
        Log::Warning(
            LogPhysics,
            "Soft angular constraint limits are not supported yet; they are solved as hard "
            "limits ({Code}, reported once)",
            DiagConstraintLimitApproximated);
        break;
    case LimitApproximation::RadialLinear:
        Log::Warning(LogPhysics,
                     "Radial linear constraint limits (two or more limited axes) are not supported "
                     "yet; each axis is limited separately ({Code}, reported once)",
                     DiagConstraintLimitApproximated);
        break;
    case LimitApproximation::Restitution:
        Log::Warning(LogPhysics,
                     "Constraint limit restitution is not supported yet and is ignored ({Code}, "
                     "reported once)",
                     DiagConstraintLimitApproximated);
        break;
    case LimitApproximation::Count:
        break;
    }
}

// 0 이상이고 Jolt float로 넘쳐도(배율 포함) 무한이 되지 않는 값이다.
bool IsNonNegativeFinite(double value) noexcept {
    return math::IsFinite(value) && value >= 0.0 && value <= ConstraintMaxValue;
}

bool IsValidMotion(ConstraintMotion motion) noexcept {
    return motion == ConstraintMotion::Free || motion == ConstraintMotion::Limited ||
           motion == ConstraintMotion::Locked;
}

bool IsValidSoftLimit(const ConstraintSoftLimit& soft) noexcept {
    return IsNonNegativeFinite(soft.stiffness) && IsNonNegativeFinite(soft.damping) &&
           IsNonNegativeFinite(soft.restitution) && soft.restitution <= 1.0;
}

bool IsValidAngle(double degrees) noexcept {
    return IsNonNegativeFinite(degrees) && degrees <= ConstraintMaxAngularLimitDegrees;
}

bool AreValidLimits(const ConstraintLimits& limits) noexcept {
    return IsValidMotion(limits.linearX) && IsValidMotion(limits.linearY) &&
           IsValidMotion(limits.linearZ) && IsNonNegativeFinite(limits.linearLimit) &&
           IsValidSoftLimit(limits.linearSoft) && IsValidMotion(limits.swing1) &&
           IsValidMotion(limits.swing2) && IsValidMotion(limits.twist) &&
           IsValidAngle(limits.swing1LimitDegrees) && IsValidAngle(limits.swing2LimitDegrees) &&
           IsValidAngle(limits.twistLimitDegrees) && IsValidSoftLimit(limits.swingSoft) &&
           IsValidSoftLimit(limits.twistSoft);
}

// frame은 위치·회전만 쓴다. scale은 호출자가 위치·한계에 곱해 넘기므로 1이어야 한다(8.2절 — 곱하지
// 않은 scale을 조용히 버리지 않는다).
bool IsValidFrame(const Transform& frame) noexcept {
    return frame.translation.IsFinite() && frame.rotation.IsFinite() &&
           frame.rotation.IsNormalized(ConstraintFrameRotationTolerance) &&
           frame.scale.IsFinite() &&
           frame.scale.Equals(Vec3d::One(), ConstraintFrameScaleTolerance) &&
           math::Abs(frame.translation.x) <= ConstraintMaxValue &&
           math::Abs(frame.translation.y) <= ConstraintMaxValue &&
           math::Abs(frame.translation.z) <= ConstraintMaxValue;
}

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

// Jolt 축마다의 한계와 이동 축 spring이다(8.4절).
struct JointLimits {
    float min[JointAxes] = {};
    float max[JointAxes] = {};
    JPH::SpringSettings springs[JointTranslationAxes];
};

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
    bool restitution = false;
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
            restitution = restitution || limits.linearSoft.restitution > 0.0;
            // spring은 Limited 축에만 둔다(Jolt는 고정 축에도 spring을 걸고 점 구속을 끈다 —
            // SixDOFConstraint.cpp:389–412). 가속도 방식(UE soft 한계 —
            // PBDJointConstraints.cpp:369–370).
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
        WarnApproximation(LimitApproximation::RadialLinear);
    }

    struct AngularInput {
        int axis;
        ConstraintMotion motion;
        double degrees;
        const ConstraintSoftLimit* soft;
    };
    const AngularInput angular[] = {
        {JointTwistAxis, limits.twist, limits.twistLimitDegrees, &limits.twistSoft},
        {JointSwing2Axis, limits.swing2, limits.swing2LimitDegrees, &limits.swingSoft},
        {JointSwing1Axis, limits.swing1, limits.swing1LimitDegrees, &limits.swingSoft}};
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
            if (input.soft->soft) {
                WarnApproximation(LimitApproximation::AngularSoft);
            }

            restitution = restitution || input.soft->restitution > 0.0;
            break;
        }
    }

    if (restitution) {
        WarnApproximation(LimitApproximation::Restitution);
    }

    return out;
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

    if (child.IsNull() || child == parent || !IsValidFrame(childFrame) ||
        !IsValidFrame(parentFrame) || !AreValidLimits(desc.limits)) {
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
    slot.disableCollision = desc.disableCollision;
    if (desc.disableCollision) {
        if (auto added = AddIgnorePair(slot); !added) {
            slot.live = false;
            (void)freeConstraints_.TryPushBack(index);
            return Result<PhysicsConstraintHandle>::Failure(added.Error());
        }
    }

    AttachJoint(slot);

    // 생성은 두 body를 깨우고, 둘 다 잠든 Dynamic body였을 때만 다시 재운다(UE
    // ConstraintInstance.cpp:631–663 — AreAllSleeping은 월드·Static·Kinematic에 거짓이라 그 상대와
    // 묶인 body는 깨어난다). 그래서 둘 다 잠든 Dynamic이면 그대로 두고 아니면 깨운다.
    JPH::BodyInterface& bodies = system_.GetBodyInterface();
    const BodySlot& childSlot = slots_[child.index];
    const BodySlot* parentSlot = parent.IsNull() ? nullptr : &slots_[parent.index];
    const auto sleepingDynamic = [&](const BodySlot* body) noexcept {
        return body != nullptr && body->motion == BodyMotion::Dynamic &&
               !bodies.IsActive(body->body);
    };
    if (!sleepingDynamic(&childSlot) || !sleepingDynamic(parentSlot)) {
        if (childSlot.motion != BodyMotion::Static) {
            bodies.ActivateBody(childSlot.body);
        }

        if (parentSlot != nullptr && parentSlot->motion != BodyMotion::Static) {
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

    if (!AreValidLimits(limits)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ConstraintSlot& slot = constraints_[constraint.index];
    slot.limits = limits;
    ApplyJointLimits(slot);
    return Result<void>::Success();
}

Result<void> JoltPhysicsScene::SetConstraintFrames(PhysicsConstraintHandle constraint,
                                                   const Transform& childFrame,
                                                   const Transform& parentFrame) noexcept {
    AssertNotStepping();
    if (FindConstraint(constraint) == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (!IsValidFrame(childFrame) || !IsValidFrame(parentFrame)) {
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
    system_.AddConstraint(created);
}

void JoltPhysicsScene::DetachJoint(ConstraintSlot& slot) noexcept {
    if (slot.joint == nullptr) {
        return;
    }

    system_.RemoveConstraint(slot.joint.GetPtr());
    slot.joint = nullptr;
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

Result<void> JoltPhysicsScene::AddIgnorePair(ConstraintSlot& slot) noexcept {
    // 월드 고정은 상대 body가 없어 뜻이 없다.
    if (slot.ignoring || slot.parent.IsNull()) {
        return Result<void>::Success();
    }

    const uint64 key = IgnorePairKey(slot.child.index, slot.parent.index);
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

    for (const uint32 index : {slot.child.index, slot.parent.index}) {
        if (slots_[index].ignorePairs++ == 0) {
            SetIgnoreGroup(index, true);
        }
    }

    slot.ignoring = true;
    return Result<void>::Success();
}

void JoltPhysicsScene::RemoveIgnorePair(ConstraintSlot& slot) noexcept {
    if (!slot.ignoring) {
        return;
    }

    const uint64 key = IgnorePairKey(slot.child.index, slot.parent.index);
    const usize at = LowerBound(ignoreKeys_, key);
    ROCKS_ASSERT(at < ignoreKeys_.Size() && ignoreKeys_[at] == key);
    if (--ignoreCounts_[at] == 0) {
        (void)ignoreKeys_.TryRemoveAt(at);
        (void)ignoreCounts_.TryRemoveAt(at);
    }

    for (const uint32 index : {slot.child.index, slot.parent.index}) {
        if (--slots_[index].ignorePairs == 0) {
            SetIgnoreGroup(index, false);
        }
    }

    slot.ignoring = false;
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
    for (int axis = 0; axis < JointTranslationAxes; ++axis) {
        slot.joint->SetLimitsSpringSettings(static_cast<JPH::SixDOFConstraintSettings::EAxis>(axis),
                                            limits.springs[axis]);
    }
}

} // namespace rocks::physics

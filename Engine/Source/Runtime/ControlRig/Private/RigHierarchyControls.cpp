#include "RigControlTransform.h"

#include <ControlRig/RigHierarchy.h>
#include <Core/Math/MathUtility.h>

// 컨트롤의 값, 제한, 오프셋이다(Docs/Design/ControlRig 2.4절).
namespace rocks {

void RigHierarchy::ComputeLocal(uint32 element, uint32 pose) const noexcept {
    Element& entry = elements_[element];
    ElementPose& state = entry.poses[pose];
    ROCKS_ASSERT(state.isGlobalValid);
    state.local = LocalFromGlobal(element, pose, state.global);
    state.isLocalValid = true;
    if (entry.key.kind == RigElementKind::Control) {
        // 제자리에 두기로 한 것이므로 제한으로 자르지 않는다. 각도만 다시 기억한다.
        Control& control = controls_[entry.detail];
        const RigControlType type = control.settings.type;
        if (HasRigControlAngles(type)) {
            control.angles[pose] =
                RigControlFromTransform(control.settings, state.local, control.angles[pose])
                    .AsRotator(RigControlAngleIndex(type));
        }
    }
}

RigControlValue RigHierarchy::ControlValue(uint32 element, RigPoseKind pose) const noexcept {
    const uint32 index = IndexOf(pose);
    UpdateLocal(element, index);
    const Control& control = ControlOf(element);
    return RigControlFromAngles(control.settings, elements_[element].poses[index].local,
                                control.angles[index]);
}

bool RigHierarchy::SetControlValue(uint32 element, const RigControlValue& value, RigPoseKind pose,
                                   RigChildMotion children) noexcept {
    const RigControlSettings& settings = ControlOf(element).settings;
    const uint32 count = RigControlNumberCount(settings.type);
    for (uint32 index = 0; index < count; ++index) {
        if (!math::IsFinite(value.numbers[index])) {
            return false;
        }
    }

    WriteControlValue(element, IndexOf(pose), settings.ApplyLimits(value), children);
    return true;
}

void RigHierarchy::WriteControlValue(uint32 element, uint32 pose, const RigControlValue& value,
                                     RigChildMotion children) noexcept {
    Control& control = ControlOf(element);
    WriteLocal(element, pose, RigControlToTransform(control.settings, value), children);
    if (HasRigControlAngles(control.settings.type)) {
        control.angles[pose] = value.AsRotator(RigControlAngleIndex(control.settings.type));
    }
}

void RigHierarchy::WriteControlLocal(uint32 element, uint32 pose, const Transform3d& local,
                                     RigChildMotion children) noexcept {
    // 앞 각도를 읽기 전에 맞춘다.
    UpdateLocal(element, pose);
    const Control& control = ControlOf(element);
    const RigControlValue value =
        RigControlFromTransform(control.settings, local, control.angles[pose]);
    const RigControlValue limited = control.settings.ApplyLimits(value);
    WriteControlValue(element, pose, limited, children);
}

bool RigHierarchy::SetControlSettings(uint32 element, const RigControlSettings& settings) noexcept {
    Control& control = ControlOf(element);
    if (!settings.IsValid() || settings.type != control.settings.type ||
        settings.role != control.settings.role ||
        settings.primaryAxis != control.settings.primaryAxis ||
        settings.rotationOrder != control.settings.rotationOrder) {
        return false;
    }

    control.settings = settings;
    constexpr RigPoseKind Poses[] = {RigPoseKind::Initial, RigPoseKind::Current};
    for (const RigPoseKind pose : Poses) {
        const RigControlValue value = ControlValue(element, pose);
        const RigControlValue limited = settings.ApplyLimits(value);
        if (!(limited == value)) {
            WriteControlValue(element, IndexOf(pose), limited, RigChildMotion::Follow);
        }
    }

    return true;
}

bool RigHierarchy::SetControlShape(uint32 element, const RigControlShape& shape) noexcept {
    if (!shape.transform.IsValid()) {
        return false;
    }

    ControlOf(element).settings.shape = shape;
    return true;
}

Transform3d RigHierarchy::ControlOffset(uint32 element, RigSpace space,
                                        RigPoseKind pose) const noexcept {
    const uint32 index = IndexOf(pose);
    const Transform3d& offset = ControlOf(element).offsets[index];
    if (space == RigSpace::Local) {
        return offset;
    }

    UpdateParents(element, index);
    return ApplyParents(element, index, offset);
}

bool RigHierarchy::SetControlOffset(uint32 element, const Transform3d& value, RigSpace space,
                                    RigPoseKind pose, RigChildMotion children) noexcept {
    const auto rotation = value.rotation.TryNormalize();
    if (!rotation || !value.translation.IsFinite() || !value.scale.IsFinite()) {
        return false;
    }

    const uint32 index = IndexOf(pose);
    UpdateLocal(element, index);
    Transform3d offset = value;
    offset.rotation = rotation.Value();
    Transform3d& stored = ControlOf(element).offsets[index];
    if (space == RigSpace::Global) {
        UpdateParents(element, index);
        offset = RemoveParents(element, index, offset, stored);
    }

    if (IsSameTransform(stored, offset)) {
        return true;
    }

    if (children == RigChildMotion::Stay) {
        HoldChildren(element, index);
    } else {
        InvalidateFollowers(element, index);
    }

    stored = offset;
    elements_[element].poses[index].isGlobalValid = false;
    if (children == RigChildMotion::Stay) {
        UpdateGlobal(element, index);
    }

    return true;
}

} // namespace rocks

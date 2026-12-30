#include "ControlRigVariableWriter.h"

#include <ControlRig/RigValueTraits.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>

namespace rocks::detail {

namespace control_rig_variable_writer {

bool IsFinite(double value) noexcept {
    return math::IsFinite(value);
}

bool IsFinite(const Vec2d& value) noexcept {
    return value.IsFinite();
}

bool IsFinite(const Vec3d& value) noexcept {
    return value.IsFinite();
}

bool IsFinite(const Rotator<double>& value) noexcept {
    return math::IsFinite(value.pitch) && math::IsFinite(value.yaw) && math::IsFinite(value.roll);
}

bool IsFinite(const Quatd& value) noexcept {
    return value.IsFinite();
}

bool IsFinite(const Transform3d& value) noexcept {
    return value.rotation.IsFinite() && value.translation.IsFinite() && value.scale.IsFinite();
}

bool IsFinite(const LinearColor& value) noexcept {
    return math::IsFinite(value.r) && math::IsFinite(value.g) && math::IsFinite(value.b) &&
           math::IsFinite(value.a);
}

template <class T>
bool AreFinite(const RigValueView& value) noexcept {
    if (!value.IsArray()) {
        return IsFinite(value.Get<T>());
    }

    for (const T& item : value.Values<T>()) {
        if (!IsFinite(item)) {
            return false;
        }
    }

    return true;
}

} // namespace control_rig_variable_writer

bool IsUsableRigValue(const RigValueView& value) noexcept {
    switch (value.Type()) {
    case RigValueType::Float:
        return control_rig_variable_writer::AreFinite<double>(value);
    case RigValueType::Vec2:
        return control_rig_variable_writer::AreFinite<Vec2d>(value);
    case RigValueType::Vec3:
        return control_rig_variable_writer::AreFinite<Vec3d>(value);
    case RigValueType::Rotator:
        return control_rig_variable_writer::AreFinite<Rotator<double>>(value);
    case RigValueType::Quaternion:
        return control_rig_variable_writer::AreFinite<Quatd>(value);
    case RigValueType::Transform:
        return control_rig_variable_writer::AreFinite<Transform3d>(value);
    case RigValueType::Color:
        return control_rig_variable_writer::AreFinite<LinearColor>(value);
    case RigValueType::Bool:
    case RigValueType::Int:
    case RigValueType::Name:
    case RigValueType::Element:
    case RigValueType::Enum:
    case RigValueType::PoseItem:
        break;
    }

    return true;
}

Result<void> WriteRigVariable(const RigValueView& from, const RigValueSlot& to) noexcept {
    if (from.Type() != to.Type() || from.IsArray() != to.IsArray()) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    if (!IsUsableRigValue(from)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (from.IsArray()) {
        return to.CopyFrom(from.AsArray());
    }

    platform::MemoryCopy(to.Data(), from.Data(), RigValueLayoutOf(to.Type()).size);
    return Result<void>::Success();
}

} // namespace rocks::detail

#include "RigValueEquality.h"

#include <ControlRig/RigValueTraits.h>

namespace rocks::rig_nodes {

namespace {

template <typename T>
bool AreEqual(const void* left, const void* right) noexcept {
    return *static_cast<const T*>(left) == *static_cast<const T*>(right);
}

} // namespace

bool AreRigValuesEqual(RigValueType type, const void* left, const void* right) noexcept {
    switch (type) {
    case RigValueType::Bool:
        return AreEqual<bool>(left, right);
    case RigValueType::Int:
    case RigValueType::Enum:
        return AreEqual<int32>(left, right);
    case RigValueType::Float:
        return AreEqual<double>(left, right);
    case RigValueType::Name:
        return AreEqual<Name>(left, right);
    case RigValueType::Vec2:
        return AreEqual<Vec2d>(left, right);
    case RigValueType::Vec3:
        return AreEqual<Vec3d>(left, right);
    case RigValueType::Rotator:
        return AreEqual<Rotator<double>>(left, right);
    case RigValueType::Quaternion:
        return AreEqual<Quatd>(left, right);
    case RigValueType::Transform: {
        const auto& first = *static_cast<const Transform3d*>(left);
        const auto& second = *static_cast<const Transform3d*>(right);
        return first.rotation == second.rotation && first.translation == second.translation &&
               first.scale == second.scale;
    }
    case RigValueType::Color:
        return AreEqual<LinearColor>(left, right);
    case RigValueType::Element:
        return AreEqual<RigElementRef>(left, right);
    }

    return false;
}

} // namespace rocks::rig_nodes

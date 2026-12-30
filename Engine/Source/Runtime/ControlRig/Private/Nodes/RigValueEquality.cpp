#include "RigValueEquality.h"

#include <ControlRig/RigValueTraits.h>

namespace rocks::rig_nodes {

namespace {

template <typename T>
bool AreEqual(const void* left, const void* right) noexcept {
    return *static_cast<const T*>(left) == *static_cast<const T*>(right);
}

bool AreTransformsEqual(const Transform3d& left, const Transform3d& right) noexcept {
    return left.rotation == right.rotation && left.translation == right.translation &&
           left.scale == right.scale;
}

bool AreElementsEqual(const RigNodeContext& context, const RigElementRef& left,
                      const RigElementRef& right) noexcept {
    // 모듈에서는 키가 같아도 바탕의 것과 자기 것일 수 있다.
    return context.NeedsResolve() ? context.Resolve(left) == context.Resolve(right) : left == right;
}

bool ArePoseItemsEqual(const RigNodeContext& context, const RigPoseItem& left,
                       const RigPoseItem& right) noexcept {
    return AreElementsEqual(context, left.element, right.element) &&
           AreTransformsEqual(left.local, right.local) &&
           AreTransformsEqual(left.global, right.global) && left.angles == right.angles &&
           left.curveValue == right.curveValue && left.hasCurveValue == right.hasCurveValue;
}

} // namespace

bool AreRigValuesEqual(const RigNodeContext& context, RigValueType type, const void* left,
                       const void* right) noexcept {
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
    case RigValueType::Transform:
        return AreTransformsEqual(*static_cast<const Transform3d*>(left),
                                  *static_cast<const Transform3d*>(right));
    case RigValueType::Color:
        return AreEqual<LinearColor>(left, right);
    case RigValueType::Element:
        return AreElementsEqual(context, *static_cast<const RigElementRef*>(left),
                                *static_cast<const RigElementRef*>(right));
    case RigValueType::PoseItem:
        return ArePoseItemsEqual(context, *static_cast<const RigPoseItem*>(left),
                                 *static_cast<const RigPoseItem*>(right));
    }

    return false;
}

} // namespace rocks::rig_nodes

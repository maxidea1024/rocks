#include "RigElementAccess.h"

#include "../RigControlTransform.h"
#include "RigNumbers.h"
#include "RigSpatialMath.h"

#include <Core/Math/MathUtility.h>

namespace rocks::rig_nodes {

namespace {

uint32 RequirePlace(RigNodeContext& context, uint32 element) noexcept {
    if (element == RigHierarchy::NoElement || HasRigTransform(context.Hierarchy().Kind(element))) {
        return element;
    }

    context.Fail(RigNodeError::WrongElementKind, context.Hierarchy().Key(element));
    return RigHierarchy::NoElement;
}

Vec3d BlendVectors(const Vec3d& from, const Vec3d& to, double weight) noexcept {
    return Vec3d(math::Lerp(from.x, to.x, weight), math::Lerp(from.y, to.y, weight),
                 math::Lerp(from.z, to.z, weight));
}

} // namespace

uint32 FindPlacedElement(RigNodeContext& context, const RigValueView& element) noexcept {
    return RequirePlace(context, context.FindElement(element));
}

uint32 FindPlacedElement(RigNodeContext& context, const RigElementRef& element) noexcept {
    return RequirePlace(context, context.FindElement(element));
}

RigSpace ReadSpace(const RigValueView& value) noexcept {
    return value.Get<int32>() == static_cast<int32>(RigSpace::Local) ? RigSpace::Local
                                                                     : RigSpace::Global;
}

bool ReadWeight(RigNodeContext& context, const RigValueView& value, double& out) noexcept {
    const double weight = value.Get<double>();
    if (!math::IsFinite(weight)) {
        context.Fail(RigNodeError::NotFinite);
        return false;
    }

    out = weight >= 1.0 - NearlyZeroNumber ? 1.0 : weight;
    return weight > NearlyZeroNumber;
}

bool ReadWeightOrZero(RigNodeContext& context, const RigValueView& value, double& out) noexcept {
    if (!math::IsFinite(value.Get<double>())) {
        context.Fail(RigNodeError::NotFinite);
        return false;
    }

    if (!ReadWeight(context, value, out)) {
        out = 0.0;
    }

    return true;
}

Transform3d ReadElement(const RigHierarchy& hierarchy, uint32 element, RigSpace space,
                        RigPoseKind pose) noexcept {
    const bool isPlaced = pose == RigPoseKind::Initial && space == RigSpace::Local;
    return isPlaced ? hierarchy.PlacedLocal(element, pose)
                    : hierarchy.Transform(element, space, pose);
}

Rotator<double> ReadControlAngles(const RigHierarchy& hierarchy, uint32 element,
                                  RigPoseKind pose) noexcept {
    if (hierarchy.Kind(element) != RigElementKind::Control) {
        return Rotator<double>();
    }

    const RigControlType type = hierarchy.ControlSettings(element).type;
    return HasRigControlAngles(type)
               ? hierarchy.ControlValue(element, pose).AsRotator(RigControlAngleIndex(type))
               : Rotator<double>();
}

bool NormalizeTarget(RigNodeContext& context, uint32 element, Transform3d& target) noexcept {
    return NormalizeTarget(context, context.Hierarchy().Key(element), target);
}

bool NormalizeTarget(RigNodeContext& context, const RigElementKey& key,
                     Transform3d& target) noexcept {
    const auto rotation = target.rotation.TryNormalize();
    if (!rotation || !target.translation.IsFinite() || !target.scale.IsFinite()) {
        context.Fail(RigNodeError::NotFinite, key);
        return false;
    }

    target.rotation = rotation.Value();
    return true;
}

Transform3d BlendTransforms(const Transform3d& from, const Transform3d& to,
                            double weight) noexcept {
    if (weight >= 1.0) {
        return to;
    }

    return Transform3d(from.rotation == to.rotation
                           ? to.rotation
                           : MixedRotation(from.rotation, to.rotation, weight),
                       BlendVectors(from.translation, to.translation, weight),
                       BlendVectors(from.scale, to.scale, weight));
}

} // namespace rocks::rig_nodes

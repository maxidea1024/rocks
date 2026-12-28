#include "ControlRigLinkMath.h"

#include <ControlRig/RigTransformMath.h>

namespace rocks::detail {

Transform3d ElementPlaceFrom(const Transform3d& place, const Transform3d& offset,
                             const Transform3d& rigToWorld, ControlRigLinkSpace space) noexcept {
    const Transform3d placed = PlaceRigTransform(offset, place);
    return space == ControlRigLinkSpace::World
               ? RemoveRigTransform(placed, rigToWorld, Transform3d::Identity())
               : placed;
}

Transform3d ComponentPlaceFrom(const Transform3d& element, const Transform3d& offset,
                               const Transform3d& rigToWorld, ControlRigLinkSpace space) noexcept {
    const Transform3d placed = PlaceRigTransform(offset, element);
    return space == ControlRigLinkSpace::World ? PlaceRigTransform(placed, rigToWorld) : placed;
}

} // namespace rocks::detail

#pragma once

#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>

namespace rocks {
struct RootMotionModifierContext;
} // namespace rocks

namespace rocks::detail {

// 메시와 Actor의 World 자리다. root motion을 하나씩 반영하며 나아간다.
struct MotionWarpPlacement {
    // 메시의 자리다.
    Transform component;
    // Actor의 root의 자리다.
    Transform actor;

    // motion은 이동 배율을 곱한 뒤의 것이다.
    void Move(const Transform3f& motion, const RootMotionModifierContext& context) noexcept;

    Vec3d MeshLocation() const noexcept;
};

} // namespace rocks::detail

#pragma once

#include <Core/Math/Transform.h>

// 변환을 쓰는 노드가 정하는 성분이다. 나머지 성분은 그대로 둔다.
namespace rocks::rig_nodes {

struct WholePart {
    using Value = Transform3d;

    static Transform3d& Of(Transform3d& transform) noexcept {
        return transform;
    }
};

struct TranslationPart {
    using Value = Vec3d;

    static Vec3d& Of(Transform3d& transform) noexcept {
        return transform.translation;
    }
};

struct RotationPart {
    using Value = Quatd;

    static Quatd& Of(Transform3d& transform) noexcept {
        return transform.rotation;
    }
};

struct ScalePart {
    using Value = Vec3d;

    static Vec3d& Of(Transform3d& transform) noexcept {
        return transform.scale;
    }
};

} // namespace rocks::rig_nodes

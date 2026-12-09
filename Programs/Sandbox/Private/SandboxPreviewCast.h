#pragma once

#include <Core/Math/Transform.h>
#include <Object/AssetId.h>

namespace sandbox {

inline constexpr rocks::usize PreviewCompanionCount = 3;

struct PreviewCompanion {
    rocks::AssetId mesh;
    rocks::AssetId animation;
    rocks::Transform placement;
    float animationStartSeconds = 0.0f;
};

} // namespace sandbox

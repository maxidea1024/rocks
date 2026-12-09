#pragma once

#include <Core/Math/Transform.h>
#include <Object/AssetId.h>

namespace sandbox {

inline constexpr rocks::usize MaxPreviewCompanions = 12;
inline constexpr rocks::usize AtriumCastMinCompanions = 2;
inline constexpr rocks::usize AtriumCastStandardCompanions = 3;

struct PreviewCompanion {
    rocks::AssetId mesh;
    rocks::AssetId animation; // 비어 있으면 정적 메시로 배치한다.
    rocks::Transform placement;
    float animationStartSeconds = 0.0f;
};

} // namespace sandbox

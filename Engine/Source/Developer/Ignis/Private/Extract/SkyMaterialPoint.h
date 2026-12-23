#pragma once

#include <Core/Math/Vector2.h>
#include <IgnisCore/Sky/BakeSkyBackdrop.h>

namespace rocks::bake_extract {

// 하늘 표본 하나가 닿은 sky 재질의 자리와, 그 표본의 cube 면 안 자리(texel 단위)다.
struct SkyMaterialPoint {
    ignis::BakeSkyBackdrop backdrop;
    Vec2d position;
};

} // namespace rocks::bake_extract

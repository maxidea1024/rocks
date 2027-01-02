// 가상 그림자 시각화의 종류다(Docs/Design/VirtualShadows 13.6절). C++와 셰이더가 함께 쓴다.
#pragma once

#include "VirtualShadowLayout.h"

#if defined(ROCKS_SHADER_MODEL_MAJOR)
#define ROCKS_VIRTUAL_SHADOW_VISUALIZE_CONSTANT static const uint
#else
#include <Base/Types.h>
namespace rocks::render::virtual_shadow_layout {
#define ROCKS_VIRTUAL_SHADOW_VISUALIZE_CONSTANT inline constexpr rocks::uint32
#endif

// VirtualShadowVisualization과 같은 값이다.
ROCKS_VIRTUAL_SHADOW_VISUALIZE_CONSTANT VirtualShadowVisualizeDetail = 1u;
ROCKS_VIRTUAL_SHADOW_VISUALIZE_CONSTANT VirtualShadowVisualizeCache = 2u;
// Detail이 되풀이하는 색의 수와, 페이지에서 어둡게 하는 가장자리의 폭(texel)이다.
ROCKS_VIRTUAL_SHADOW_VISUALIZE_CONSTANT VirtualShadowVisualizeColors = 8u;
ROCKS_VIRTUAL_SHADOW_VISUALIZE_CONSTANT VirtualShadowVisualizeEdgeTexels = 4u;

#undef ROCKS_VIRTUAL_SHADOW_VISUALIZE_CONSTANT
#if !defined(ROCKS_SHADER_MODEL_MAJOR)
} // namespace rocks::render::virtual_shadow_layout
#endif

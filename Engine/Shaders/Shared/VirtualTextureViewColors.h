// 보기 모드 Virtual Texture Residency와 Virtual Texture Pages의 색이다(선형 —
// Docs/Design/VirtualTexture 9.1.5절). 셰이더 VirtualTexture/VirtualTextureViewMode.rsh와 C++
// Renderer/VirtualTextureViewColors.h가 함께 쓴다.
#pragma once

#if defined(ROCKS_SHADER_MODEL_MAJOR)
#define ROCKS_VIEW_COLOR_COUNT static const uint
#define ROCKS_VIEW_COLOR static const float
#else
#include <Base/Types.h>
namespace rocks::render::virtual_texture_view_colors {
#define ROCKS_VIEW_COLOR_COUNT inline constexpr rocks::uint32
#define ROCKS_VIEW_COLOR inline constexpr float
#endif

// 요청한 level과 읽은 level의 차이 0, 1, 2와 3 이상의 색이다: 초록, 노랑, 주황, 빨강.
ROCKS_VIEW_COLOR_COUNT VirtualTextureResidencyColorCount = 4;
ROCKS_VIEW_COLOR VirtualTextureResidencyColors[4][3] = {
    {0.0f, 1.0f, 0.0f}, {1.0f, 1.0f, 0.0f}, {1.0f, 0.35f, 0.0f}, {1.0f, 0.0f, 0.0f}};

// 읽은 level의 색이다. 여섯마다 되풀이한다: 빨강, 주황, 노랑, 초록, 파랑, 보라.
ROCKS_VIEW_COLOR_COUNT VirtualTextureLevelColorCount = 6;
ROCKS_VIEW_COLOR VirtualTextureLevelColors[6][3] = {{1.0f, 0.1f, 0.1f},   {1.0f, 0.4f, 0.03f},
                                                    {0.85f, 0.85f, 0.1f}, {0.1f, 0.75f, 0.2f},
                                                    {0.12f, 0.35f, 1.0f}, {0.6f, 0.15f, 0.9f}};

// 페이지의 경계선에서 level의 색에 곱하는 값이다.
ROCKS_VIEW_COLOR VirtualTexturePageBorderScale = 0.1f;

// 가상 텍스처를 읽지 않는 면이다.
ROCKS_VIEW_COLOR VirtualTextureUnreadColor[3] = {0.05f, 0.05f, 0.05f};

#undef ROCKS_VIEW_COLOR_COUNT
#undef ROCKS_VIEW_COLOR
#if !defined(ROCKS_SHADER_MODEL_MAJOR)
} // namespace rocks::render::virtual_texture_view_colors
#endif

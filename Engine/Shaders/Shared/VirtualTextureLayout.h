// 가상 텍스처의 요청과 페이지 테이블 항목의 배치다(Docs/Design/VirtualTexture 3.1절). C++은
// Renderer/VirtualTexturePage.h의 같은 이름 상수를 쓰고, VirtualTexturePageMap.cpp가 두 값이 같은지
// 컴파일할 때 확인한다.
#pragma once

#if defined(ROCKS_SHADER_MODEL_MAJOR)
#define ROCKS_VIRTUAL_TEXTURE_CONSTANT static const uint
#else
#include <Base/Types.h>
namespace rocks::render::virtual_texture_layout {
#define ROCKS_VIRTUAL_TEXTURE_CONSTANT inline constexpr rocks::uint32
#endif

// 요청: x | y << 12 | (mip + 3) << 24 | 공간 << 28이다. x와 y는 페이지 테이블 텍스처의 그 mip의
// 좌표다.
ROCKS_VIRTUAL_TEXTURE_CONSTANT VirtualTextureRequestCoordinateBits = 12;
ROCKS_VIRTUAL_TEXTURE_CONSTANT VirtualTextureRequestCoordinateMask = 0xFFFu;
ROCKS_VIRTUAL_TEXTURE_CONSTANT VirtualTextureRequestLevelShift = 24;
ROCKS_VIRTUAL_TEXTURE_CONSTANT VirtualTextureRequestLevelMask = 0xFu;
ROCKS_VIRTUAL_TEXTURE_CONSTANT VirtualTextureRequestSpaceShift = 28;
// level에 더해 적는 값이다. 이보다 작으면 있는 것보다 더 자세한 level을 원한다는 뜻이다.
ROCKS_VIRTUAL_TEXTURE_CONSTANT VirtualTextureRequestLevelBias = 3;
// 아무것도 적지 않은 칸이다. 공간 15, mip 12, 좌표 4095인 자리는 없으므로 겹치지 않는다.
ROCKS_VIRTUAL_TEXTURE_CONSTANT VirtualTextureRequestNone = ~0u;

// 페이지 테이블 항목: 타일 x | 타일 y << 10 | level << 20이다. 0은 페이지가 없다는 뜻이고, 그래서
// 풀의 타일 (0, 0)은 쓰지 않는다.
ROCKS_VIRTUAL_TEXTURE_CONSTANT VirtualTextureEntryTileBits = 10;
ROCKS_VIRTUAL_TEXTURE_CONSTANT VirtualTextureEntryTileMask = 0x3FFu;
ROCKS_VIRTUAL_TEXTURE_CONSTANT VirtualTextureEntryLevelShift = 20;
ROCKS_VIRTUAL_TEXTURE_CONSTANT VirtualTextureEntryLevelMask = 0x1Fu;

// 칸의 간접 값(11.3절): 테이블의 x | y << 12 | 한 변의 log2 << 24 | 1 << 28이다. 0은 자리가 없는
// 칸이다.
ROCKS_VIRTUAL_TEXTURE_CONSTANT VirtualTextureCellCoordinateBits = 12;
ROCKS_VIRTUAL_TEXTURE_CONSTANT VirtualTextureCellCoordinateMask = 0xFFFu;
ROCKS_VIRTUAL_TEXTURE_CONSTANT VirtualTextureCellSizeShift = 24;
ROCKS_VIRTUAL_TEXTURE_CONSTANT VirtualTextureCellSizeMask = 0xFu;
ROCKS_VIRTUAL_TEXTURE_CONSTANT VirtualTextureCellValid = 0x10000000u;

// 피드백 판에서 화면 타일 하나가 옆으로 쓰는 칸 수와, 불투명한 물체의 칸이다. 나머지는 덧그리는
// 것의 칸이다.
ROCKS_VIRTUAL_TEXTURE_CONSTANT VirtualTextureFeedbackColumns = 5;
ROCKS_VIRTUAL_TEXTURE_CONSTANT VirtualTextureFeedbackOpaqueColumn = 0;

#undef ROCKS_VIRTUAL_TEXTURE_CONSTANT
#if !defined(ROCKS_SHADER_MODEL_MAJOR)
} // namespace rocks::render::virtual_texture_layout
#endif

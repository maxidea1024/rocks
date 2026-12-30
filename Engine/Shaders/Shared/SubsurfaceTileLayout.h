// 화면 공간 산란 타일 분류의 상수다(Docs/Design/Renderer 32.8.3절 RS9b3a — UE SubsurfaceTiles.h
// FSubsurfaceTiles·PostProcessSubsurfaceTile.usf, SubsurfaceProfile.h SUBSURFACE_KERNEL_SIZE,
// SubsurfaceProfileCommon.ush BURLEY_CM_2_MM). C++ CPU 분류(Renderer SubsurfaceTiles)와 HLSL
// 분류 CS가 같은 값을 쓴다.
#pragma once

#include "ShaderStaticAssert.h"

#if defined(ROCKS_SHADER_MODEL_MAJOR)
#define ROCKS_SUBSURFACE_TILE_UINT static const uint
#define ROCKS_SUBSURFACE_TILE_FLOAT static const float
#else
#include <Base/Types.h>
namespace rocks::render {
#define ROCKS_SUBSURFACE_TILE_UINT inline constexpr rocks::uint32
#define ROCKS_SUBSURFACE_TILE_FLOAT inline constexpr float
#endif

// 타일 한 변(픽셀 — UE FSubsurfaceTiles::TileSize)이다. mark CS는 타일당 한 그룹(한 변 × 한
// 변)이다.
ROCKS_SUBSURFACE_TILE_UINT SubsurfaceTileSize = 8;
// compaction 블록 한 변(타일)과 그 log2다. 블록 안은 Z-order(UE ZOrder2D), 블록은 행 우선이다.
ROCKS_SUBSURFACE_TILE_UINT SubsurfaceTileBlockSize = 8;
ROCKS_SUBSURFACE_TILE_UINT SubsurfaceTileBlockSizeLog2 = 3;
// 타일 종류(UE ETileType 순)다. 목록 버퍼는 종류마다 타일 수 칸을 이 순서로 잇는다. RS9b3은
// Passthrough·AllNonPassthrough·All만 채우고 AFIS·Separable은 0이다(RS9b4).
ROCKS_SUBSURFACE_TILE_UINT SubsurfaceTileTypeAfis = 0;
ROCKS_SUBSURFACE_TILE_UINT SubsurfaceTileTypeSeparable = 1;
ROCKS_SUBSURFACE_TILE_UINT SubsurfaceTileTypePassthrough = 2;
ROCKS_SUBSURFACE_TILE_UINT SubsurfaceTileTypeAllNonPassthrough = 3;
ROCKS_SUBSURFACE_TILE_UINT SubsurfaceTileTypeAll = 4;
ROCKS_SUBSURFACE_TILE_UINT SubsurfaceTileTypeCount = 5;
// 타일 표지 비트다: 산란 픽셀이 있다, 산란 픽셀이 모두 passthrough다(효과 있는 산란이 없다).
ROCKS_SUBSURFACE_TILE_UINT SubsurfaceTileFlagScatter = 1;
ROCKS_SUBSURFACE_TILE_UINT SubsurfaceTileFlagPassthrough = 2;
// 목록 원소 = x | y << 12(UE PackTileCoord12bits)다.
ROCKS_SUBSURFACE_TILE_UINT SubsurfaceTileCoordBits = 12;
ROCKS_SUBSURFACE_TILE_UINT SubsurfaceTileCoordMask = 0xFFF;
// compaction CS 한 그룹의 스레드 수다(블록 구간을 나눠 센다).
ROCKS_SUBSURFACE_TILE_UINT SubsurfaceTileListThreads = 256;
// 간접 dispatch 인자 한 칸의 uint 수(x, y, z)다. 종류 t의 인자는 uint t × 3(byte t × 12)에 있다.
ROCKS_SUBSURFACE_TILE_UINT SubsurfaceTileDispatchUints = 3;
// Burley 척도 상수다(UE SUBSURFACE_KERNEL_SIZE·BURLEY_CM_2_MM).
ROCKS_SUBSURFACE_TILE_FLOAT SubsurfaceKernelSize = 3.0f;
ROCKS_SUBSURFACE_TILE_FLOAT SubsurfaceBurleyCmToMm = 10.0f;

ROCKS_SHADER_STATIC_ASSERT(SubsurfaceTileBlockSize == (1u << SubsurfaceTileBlockSizeLog2),
                           "the compaction block size is a power of two");
ROCKS_SHADER_STATIC_ASSERT(SubsurfaceTileCoordMask == (1u << SubsurfaceTileCoordBits) - 1u,
                           "the tile coordinate mask matches its bit count");

#undef ROCKS_SUBSURFACE_TILE_UINT
#undef ROCKS_SUBSURFACE_TILE_FLOAT

#if !defined(ROCKS_SHADER_MODEL_MAJOR)
} // namespace rocks::render
#endif

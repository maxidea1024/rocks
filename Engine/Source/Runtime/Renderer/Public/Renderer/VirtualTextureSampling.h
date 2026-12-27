#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector2.h>
#include <Renderer/VirtualTexturePool.h>
#include <Renderer/VirtualTextureProducer.h>
#include <ShaderCore/ShaderParameterTypes.h>

// 셰이더가 가상 텍스처를 읽고 피드백을 적는 데 쓰는
// 상수다(Docs/Design/VirtualTexture 4.4절, 7.2절). 푸는 쪽은
// /Engine/Private/VirtualTexture/VirtualTextureCommon.rsh와 VirtualTextureFeedback.rsh다.
namespace rocks::render {

// VirtualTextureLookup의 원본이다. 0으로 채우면 꺼진 가상 텍스처다.
struct alignas(16) VirtualTextureLookupConstants {
    // level 0의 페이지 수 xy, 가장 높은 level, mip bias다.
    shader::ShaderFloat4 pages;
    // 타일 크기, 테두리를 더한 타일 크기, 공간 번호, 켜짐(0·1)이다.
    shader::ShaderFloat4 tile;
    // 풀 텍스처 크기의 역수 xy, 비등방의 상한, 0이다.
    shader::ShaderFloat4 pool;
};

// VirtualTextureFeedback의 원본이다. 0으로 채우면 적지 않는다.
struct alignas(16) VirtualTextureFeedbackConstants {
    // 화면 타일의 한 변, 이 프레임에 적는 픽셀의 타일 안 자리 xy, 모든 자리를 지난 횟수다.
    shader::ShaderUint4 selection;
    // view의 첫 줄, 프레임 번호의 아래 32 bit, 0, 0이다.
    shader::ShaderUint4 board;
};

// 화면 타일의 한 변의 상한이다. 더 크면 모든 픽셀을 지나는 데 너무 오래 걸린다.
inline constexpr uint32 VirtualTextureMaxFeedbackTileSize = 64;

// 준비된 가상 텍스처의 읽기 상수다. poolTiles는 풀의 가로·세로 타일 수, mipBias는 풀의 것과 설정의
// 합이다.
ROCKS_RENDERER_API VirtualTextureLookupConstants MakeVirtualTextureLookupConstants(
    const VirtualTextureDesc& desc, const VirtualTexturePoolLayout& layout, IntVec2 poolTiles,
    uint32 space, float mipBias, uint32 maxAnisotropy) noexcept;

// frame에 적는 픽셀의 타일 안 자리다. tileSize는 2의 거듭제곱이다. tileSize² 프레임 동안 모든
// 자리를 한 번씩 지나고, 이어지는 프레임은 서로 멀다(UE SampleVirtualTextureFeedbackSequence).
ROCKS_RENDERER_API IntVec2 VirtualTextureFeedbackOffset(uint64 frame, uint32 tileSize) noexcept;

// view의 렌더 크기를 덮는 화면 타일 수다.
ROCKS_RENDERER_API IntVec2 VirtualTextureFeedbackTiles(IntVec2 renderSize,
                                                       uint32 tileSize) noexcept;

ROCKS_RENDERER_API VirtualTextureFeedbackConstants
MakeVirtualTextureFeedbackConstants(uint64 frame, uint32 tileSize, uint32 firstRow) noexcept;

} // namespace rocks::render

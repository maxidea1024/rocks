#pragma once

#include <Base/Types.h>
#include <GraphicsTypes/PixelFormat.h>
#include <World/Terrain/TerrainHeightChannels.h>

// 지형의 높이와 weight를 담는 render target 형식이다(Docs/Design/Terrain 17.4절). 에디터가 내보내고
// 가져올 때와 게임이 그릴 때(TerrainWorldSubsystem::RenderHeightmap) 같은 규칙을 쓴다.
//
// 사용 예:
//   if (!CanHoldTerrainHeights(desc.format, TerrainHeightChannels::RedGreen)) {
//       // 이 대상에는 높이를 담을 수 없다.
//   }
//   const uint32 layersPerSlice = TerrainWeightChannels(desc.format);
namespace rocks {

// format에 channels로 높이를 담을 수 있는지다. R32Float은 채널이 하나라 channels와 상관없이 R만
// 쓴다.
ROCKS_WORLDINTEGRATION_API bool CanHoldTerrainHeights(graphics::PixelFormat format,
                                                      TerrainHeightChannels channels) noexcept;

// 담을 수 있는 형식에서 높이를 R 하나로 담는지다. 거짓이면 R과 G로 나눈다.
ROCKS_WORLDINTEGRATION_API bool StoresTerrainHeightInRed(graphics::PixelFormat format,
                                                         TerrainHeightChannels channels) noexcept;

// GPU로 weight를 그릴 수 있는 형식의 채널 수(1, 2, 4)다. 채널마다 layer 하나를 담는다. 그릴 수 없는
// 형식이면 0이다.
ROCKS_WORLDINTEGRATION_API uint32 TerrainWeightChannels(graphics::PixelFormat format) noexcept;

} // namespace rocks

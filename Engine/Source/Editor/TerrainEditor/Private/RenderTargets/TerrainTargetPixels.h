#pragma once

#include "TerrainHeightChannels.h"
#include "TerrainTargetReading.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <GraphicsTypes/PixelFormat.h>
#include <TerrainTools/Files/TerrainFileSize.h>
#include <TerrainTools/Files/TerrainSampleImage.h>

namespace rocks {

struct TerrainTargetImage;

// 지형의 높이와 weight를 render target의 픽셀로 바꾸고 되돌린다(Docs/Design/Terrain 17.4절). 쓰는
// 채널 밖은 B가 0, 알파가 1이다. 순수 함수라 어느 스레드에서나 부른다.
//
// 사용 예:
//   Array<uint8> bytes(allocator);
//   EncodeTerrainHeights(heights, graphics::PixelFormat::RGBA8Unorm,
//                        TerrainHeightChannels::RedGreen, bytes);
//   TerrainHeightImage back;
//   auto reading = DecodeTerrainHeights({graphics::PixelFormat::RGBA8Unorm, heights.size,
//                                        bytes.View()}, heights.size,
//                                       TerrainHeightChannels::RedGreen, back);
//   if (reading && !reading.Value().invalid) { ... back ... }

// format에 channels로 높이를 담을 수 있는지다. R32Float은 채널이 하나라 channels와 상관없이 R만
// 쓴다.
bool CanHoldTerrainHeights(graphics::PixelFormat format, TerrainHeightChannels channels) noexcept;
// format에 weight를 내보낼 수 있는지다.
bool CanExportTerrainWeights(graphics::PixelFormat format) noexcept;
// format에서 weight를 가져올 수 있는지다(render target의 정수가 아닌 모든 형식).
bool CanImportTerrainWeights(graphics::PixelFormat format) noexcept;
// 담은 높이가 정확하지 않을 수 있는지다(RGBA16Float의 R만).
bool RoundsTerrainHeights(graphics::PixelFormat format, TerrainHeightChannels channels) noexcept;

// image를 빈 곳 없이 이은 픽셀로 out에 담는다(앞 내용은 지운다). 오류(out은 빈다): 담을 수 없는
// 형식 Unsupported, 크기와 값의 수가 맞지 않는 image InvalidArgument, 할당 실패 OutOfMemory.
Result<void> EncodeTerrainHeights(const TerrainHeightImage& image, graphics::PixelFormat format,
                                  TerrainHeightChannels channels, Array<uint8>& out) noexcept;
Result<void> EncodeTerrainWeights(const TerrainWeightImage& image, graphics::PixelFormat format,
                                  Array<uint8>& out) noexcept;

// source의 왼쪽 위 size만큼을 image로 푼다. 반올림하고, 범위를 벗어난 값은 가장 가까운 값으로
// 바꾸고 센다. 수가 아닌 값을 만나면 그 자리를 주고 멈춘다. 오류(image는 빈다): 담을 수 없는 형식
// Unsupported, size가 source보다 크거나 byte의 수가 맞지 않으면 InvalidArgument, 할당 실패
// OutOfMemory.
Result<TerrainTargetReading> DecodeTerrainHeights(const TerrainTargetImage& source,
                                                  const TerrainFileSize& size,
                                                  TerrainHeightChannels channels,
                                                  TerrainHeightImage& image) noexcept;
Result<TerrainTargetReading> DecodeTerrainWeights(const TerrainTargetImage& source,
                                                  const TerrainFileSize& size,
                                                  TerrainWeightImage& image) noexcept;

} // namespace rocks

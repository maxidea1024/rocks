#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::raster {

struct RasterImage;

} // namespace rocks::raster

// 에이전트에게 보내는 그림이다(Docs/Design/EditorAgent/01-AssistantPanel.ko.md 1.3절). 늘 PNG다.
namespace rocks::editor {

// 긴 변의 상한이다. 모델은 이보다 큰 그림을 줄여서 본다.
inline constexpr uint32 AgentPictureMaxSide = 1568;
// PNG의 상한이다. base64로 적으면 5 MB를 넘지 않는다(그보다 크면 모델이 거절한다).
inline constexpr usize AgentPictureMaxBytes = usize{7} << 19;

// 이름이 그림 파일인지다. HDR과 EXR은 파일로 보낸다.
bool IsAgentPicturePath(StringView path) noexcept;

// 그림 파일(PNG, JPEG, BMP, TGA, TIFF, PSD, 무손실 WebP)을 RGBA8로 읽는다. 오류: 받지 않는 형식은
// Unsupported, 깨진 파일은 CorruptData, 할당 실패.
Result<void> ReadAgentPicture(Allocator& allocator, Span<const uint8> file, StringView path,
                              raster::RasterImage& out) noexcept;

// 긴 변이 maxSide를 넘지 않게 줄여 PNG로 만든다. PNG가 AgentPictureMaxBytes보다 크면 더 줄인다.
// 오류: 빈 그림이거나 RGBA8이 아니면 InvalidArgument, 할당 실패.
//
// 사용 예:
//   raster::RasterImage image(allocator);
//   if (ReadAgentPicture(allocator, bytes.View(), path, image)) {
//       auto made = WriteAgentPicture(allocator, image, AgentPictureMaxSide, attachment.image);
//   }
Result<void> WriteAgentPicture(Allocator& allocator, const raster::RasterImage& image,
                               uint32 maxSide, Array<uint8>& png) noexcept;

// RGBA8 그림에 보이는 것이 하나도 없는지다. 비치는 물체가 없는 레벨은 온통 검게 나온다.
bool IsBlackAgentPicture(const raster::RasterImage& image) noexcept;

// 긴 변이 maxSide 이하가 되게 줄인다. 작으면 그대로 복사한다.
Result<void> ShrinkAgentPicture(Allocator& allocator, const raster::RasterImage& image,
                                uint32 maxSide, raster::RasterImage& out) noexcept;

} // namespace rocks::editor

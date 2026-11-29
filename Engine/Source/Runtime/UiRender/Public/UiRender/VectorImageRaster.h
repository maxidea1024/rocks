#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>

namespace rocks::ui {

// SVG 하나를 size × size straight alpha RGBA(첫 줄이 위)로 래스터화한다(Docs/Design/UiToolkit
// 19.6절 — OS 창 아이콘처럼 atlas 밖에서 화소가 필요할 때). 비율을 지켜 가운데에 둔다. 빈 SVG·
// 파싱 실패·크기 0인 그림·size 0이나 MaxVectorImagePixels 초과는 InvalidArgument, byte 수가
// MaxVectorImageFileBytes를 넘으면 Overflow, 메모리가 모자라면 OutOfMemory다.
//
// 사용 예:
//   Array<uint8> pixels(allocator);
//   auto drawn = RasterizeVectorImage(allocator, svg.View(), 32, pixels);
ROCKS_UIRENDER_API Result<void> RasterizeVectorImage(Allocator& allocator, Span<const uint8> svg,
                                                     uint32 size, Array<uint8>& rgba) noexcept;

} // namespace rocks::ui

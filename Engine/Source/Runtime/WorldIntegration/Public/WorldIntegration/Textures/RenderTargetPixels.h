#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Result.h>
#include <GraphicsTypes/PixelFormat.h>

namespace rocks {

// render target에서 읽어 온 byte를 선형 색으로 푼다(Docs/Design/RenderTargetTexture.ko.md 5.5절).
// 셰이더가 읽는 값과 같다: 없는 채널은 G와 B가 0, 알파가 1이고 sRGB는 선형으로 푼다. bytes는 빈 곳
// 없이 이은 픽셀이고 out은 픽셀 수만큼이다.
// 오류: 정수 형식이거나 render target의 형식이 아님 Unsupported(정수는 byte를 그대로 쓴다), bytes와
// out의 픽셀 수가 다름 InvalidArgument.
//
// 사용 예:
//   auto image = cache.TakeRenderTargetRead(number);
//   Array<LinearColor> colors(allocator);
//   colors.TryResize(image.Value().width * image.Value().height);
//   RenderTargetToLinear(image.Value().format, image.Value().pixels.View(),
//                        Span<LinearColor>(colors.Data(), colors.Size()));
//
// 스레드: 순수 변환이라 어느 스레드에서나 부를 수 있다.
ROCKS_WORLDINTEGRATION_API Result<void> RenderTargetToLinear(graphics::PixelFormat format,
                                                             Span<const uint8> bytes,
                                                             Span<LinearColor> out) noexcept;

} // namespace rocks

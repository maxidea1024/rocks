#pragma once

#include <UiCore/Rendering/UiRenderer.h>

namespace rocks::ui {

// 텍스처를 곱한 둥근 상자를 실제 장치에서 오프스크린으로 그려 픽셀을 본다(Docs/Design/UiToolkit
// 9장 UW3a — UE FSlateRoundedBoxBrush의 브러시 텍스처). 상자 안은 텍스처 색 그대로이고 모서리 밖은
// 바탕이다. brush uv 일부와 뒤집기는 텍스처만 바꾸고 모양은 그대로다. 감마 렌더 타깃도 원래 값으로
// 읽는다. 실패하면 RoundedImagePixelsFailed(309), 성공하면 0이다.
int VerifyRoundedImagePixels(Allocator& allocator, UiRenderer& renderer) noexcept;

} // namespace rocks::ui

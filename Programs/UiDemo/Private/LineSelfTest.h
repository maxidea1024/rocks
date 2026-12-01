#pragma once

#include <UiCore/Rendering/UiRenderer.h>

namespace rocks::ui {

// 선·삼각형 그리기를 실제 장치에서 오프스크린으로 그려 픽셀을 본다(Docs/Design/UiToolkit 30.6절
// UV6): 안티에일리어싱 선 가운데는 덮이고 바깥은 비며 가장자리는 부분 덮임, 점선 틈은 비고, 삼각형
// 안은 채운다. 실패하면 LinePixelsFailed(248), 성공하면 0이다.
int VerifyLinePixels(Allocator& allocator, UiRenderer& renderer) noexcept;

} // namespace rocks::ui

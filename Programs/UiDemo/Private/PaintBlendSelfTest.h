#pragma once

#include <UiCore/Rendering/UiRenderer.h>

namespace rocks::ui {

// 섞는 방법 여섯을 실제 장치에서 오프스크린으로 그려 화소와 대상 알파를
// 본다(Docs/Design/ScreenCanvas 5.3절). 단색 상자, 텍스처 상자, 감마 렌더 타깃을 읽는 상자,
// 텍스처를 입힌 삼각형을 감마 대상과 선형 대상에 그리고, 문서의 식으로 따로 구한 값과 견준다.
// 실패하면 318–319, 성공하면 0이다.
int VerifyPaintBlendPixels(Allocator& allocator, UiRenderer& renderer) noexcept;

} // namespace rocks::ui

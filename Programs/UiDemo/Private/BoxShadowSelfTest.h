#pragma once

#include <UiCore/Rendering/UiRenderer.h>

namespace rocks::ui {

// 상자 그림자를 실제 장치에서 오프스크린으로 그려 픽셀을 본다(Docs/Design/UiToolkit 45.3절 9항).
// 원래 상자 안은 바탕 그대로이고(그림자를 빼 반투명 패널 아래로 비치지 않음), 그림자는 가장자리에서
// 멀어질수록 옅어져 3σ 밖에서 바탕이 된다. 실패하면 BoxShadowPixelsFailed(298), 성공하면 0이다.
int VerifyBoxShadowPixels(Allocator& allocator, UiRenderer& renderer) noexcept;

// 모양 그림자(ShadowBox Content)를 SurfaceRecorder·실제 장치로 배율 1·2에서 그려 픽셀을 본다
// (Docs/Design/UiToolkit 45.6절 11항). 자식은 그대로 그려지고, 그림자는 자식 모양(원)을 따라
// 멀어질수록 옅어진다. 실패하면 ContentShadowPixelsFailed(299), 성공하면 0이다.
int VerifyContentShadowPixels(Allocator& allocator, UiRenderer& renderer) noexcept;

} // namespace rocks::ui

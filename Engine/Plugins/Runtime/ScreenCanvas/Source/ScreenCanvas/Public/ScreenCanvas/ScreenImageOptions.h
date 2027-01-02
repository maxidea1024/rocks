#pragma once

#include <Core/Math/Color.h>
#include <Core/Math/Vector2.h>
#include <UiCore/PaintBlend.h>

namespace rocks {

// ScreenCanvas가 그리는 텍스처와 머티리얼의 모양이다(UE UCanvas::K2_DrawTexture의 인자).
//
// 사용 예(가운데를 축으로 45도 돌린 그림):
//   canvas.DrawTexture(icon, rect, {.rotation = 45.0f});
struct ScreenImageOptions {
    // 그림에서 쓸 부분이다. start가 end보다 크면 그 축으로 뒤집는다.
    Vec2 uvStart{0.0f, 0.0f};
    Vec2 uvEnd{1.0f, 1.0f};
    LinearColor color{1.0f, 1.0f, 1.0f, 1.0f};
    // 시계 방향 각도(도)와 축이다. 축은 사각형 크기에 대한 비율이다.
    float rotation = 0.0f;
    Vec2 pivot{0.5f, 0.5f};
    // 뒤의 화면과 섞는 방법이다. 머티리얼은 자기 블렌드로 그리므로 Translucent여야 한다.
    ui::PaintBlend blend = ui::PaintBlend::Translucent;
};

} // namespace rocks

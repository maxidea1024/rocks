#pragma once

#include <Core/Math/Color.h>
#include <Core/Math/Vector2.h>
#include <UiCore/Styles/FontStyle.h>

namespace rocks {

// ScreenCanvas가 그리는 글자의 모양이다(UE UCanvas::K2_DrawText의 인자).
//
// 사용 예:
//   canvas.DrawText("Target", at, {.scale = 1.5f, .centerX = true, .shadow = true});
struct ScreenTextOptions {
    // 글꼴, typeface, 크기(96 DPI 포인트), 자간, 외곽선이다. 글꼴을 비우면 게임의 기본 글꼴이다.
    // 용도별 엔진 글꼴은 EngineFontStyle(EngineFontKind::Medium)처럼 구해 준다. 미리 구운 글꼴도
    // 된다. 그때 typeface와 skew는 쓰지 않고, 외곽선은 거리장으로 구운 글꼴에서만 그리며 두께는
    // 구운 거리까지다.
    ui::FontStyle font{};
    // 크기에 곱한다. 그린 글자를 늘리는 것이 아니라 그 크기로 만든다.
    float scale = 1.0f;
    LinearColor color{1.0f, 1.0f, 1.0f, 1.0f};
    // 자리가 글자의 왼쪽 위가 아니라 가운데다.
    bool centerX = false;
    bool centerY = false;
    // 그림자다. 거리는 픽셀이다.
    bool shadow = false;
    Vec2 shadowOffset{1.0f, 1.0f};
    LinearColor shadowColor{0.0f, 0.0f, 0.0f, 1.0f};
    // 이 폭(픽셀)에서 줄을 바꾼다. 0이면 바꾸지 않는다. 미리 구운 글꼴은 줄을 바꾸지 않는다.
    float wrapWidth = 0.0f;
};

} // namespace rocks

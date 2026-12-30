#pragma once

#include <Core/Math/Rect.h>
#include <Core/Math/Vector2.h>

namespace rocks::ui {

// 축 정렬이 아닌 clip 사각형 하나다(Docs/Design/UiToolkit 45.7절 SH-F4 — UE FSlateClippingZone).
// 꼭짓점은 기록 공간 좌표(창에서는 창 화소, 보관 표면 안에서는 표면 화소)이고, 렌더러가 stencil로
// 그린다. clip 상태는 이 zone 목록이 모두 겹친 화소만 그린다.
struct ClipZone {
    Vec2 topLeft;
    Vec2 topRight;
    Vec2 bottomLeft;
    Vec2 bottomRight;

    // 네 꼭짓점의 경계 상자다(scissor·화면 밖 생략 판정에 쓴다). 꼭짓점이 유한하지 않으면 결과도
    // 유한하지 않다(IsValid 거짓).
    Box2<float> Bounds() const noexcept {
        return {
            ComponentMin(ComponentMin(topLeft, topRight), ComponentMin(bottomLeft, bottomRight)),
            ComponentMax(ComponentMax(topLeft, topRight), ComponentMax(bottomLeft, bottomRight))};
    }

    bool operator==(const ClipZone&) const noexcept = default;
};

// clip 사각형을 축 정렬로 보는 허용치(화소)다(UE FSlateClippingZone::InitializeFromArbitraryPoints
// Tolerance .1f — 두 변의 끝점 좌표 차가 이 안이면 축 정렬 사각형으로 바꾼다).
inline constexpr float ClipAxisTolerancePixels = 0.1f;

// clip 상태 하나가 쌓을 수 있는 zone 수의 상한이다(45.7절 1항). 렌더러는 zone 목록을 8 bit
// stencil 값(maskingId + zone 수 ≤ 255)으로 그리므로 목록 하나가 그 안에 들어가야 한다. 넘으면
// PushClip이 Overflow다.
inline constexpr usize MaxClipZones = 64;

} // namespace rocks::ui

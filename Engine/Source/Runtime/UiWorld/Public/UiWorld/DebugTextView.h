#pragma once

#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector2.h>

namespace rocks::ui {

// 디버그 글자를 얹을 화면 하나의 시점이다(Docs/Design/EngineRuntime 45.3절). 화면이 여러 개면
// 화면마다 하나씩 만든다. 장면을 그린 값과 같게 준다(흔들기(jitter)는 뺀다).
//
// 사용 예:
//   DebugTextView view;
//   view.viewProjection = camera.viewProjection;
//   view.rectSize = {1920, 1080};
//   view.uiScale = viewport.Scale();
struct ROCKS_UIWORLD_API DebugTextView {
    Mat4d viewProjection = Mat4d::Identity();
    // 장면이 차지하는 자리다. Element 왼쪽 위에서 잰 픽셀이다.
    Vec2 rectMin{};
    Vec2 rectSize{};
    // Element 좌표 1의 픽셀 수다(GameViewportUi::Scale). 글자는 이 값과 상관없이 같은 픽셀로
    // 보인다.
    float uiScale = 1.0f;
    // 글자 크기에 곱하는 값이다. 모니터 배율을 따라야 하는 편집 화면이 쓴다.
    float textScale = 1.0f;

    // 값이 모두 유한하고 크기와 배율이 0보다 크다.
    bool IsValid() const noexcept;
};

} // namespace rocks::ui

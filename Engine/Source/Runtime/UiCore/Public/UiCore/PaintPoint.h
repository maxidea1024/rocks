#pragma once

#include <Core/Math/Color.h>
#include <Core/Math/Vector2.h>

namespace rocks::ui {

// 선·삼각형 기록의 점이다(PaintList 점 풀 — Docs/Design/UiToolkit 30.2절). 위치는 기록 geometry의
// 로컬 좌표이고, 색은 점별 색(기록 tint와 곱한다 — 점별 색이 없으면 흰색)이다. uv는 삼각형의
// 텍스처나 머티리얼을 읽는 자리이고 선은 쓰지 않는다.
struct PaintPoint {
    Vec2 position;
    LinearColor color{1, 1, 1, 1};
    Vec2 uv{};
    bool operator==(const PaintPoint&) const noexcept = default;
};

} // namespace rocks::ui

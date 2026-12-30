#pragma once

#include <Core/Math/Color.h>
#include <ToolElements/Charts/FlameBoxKind.h>

namespace rocks::ui {

// 그린 상자 하나다(진단·시험 — 그림 영역 로컬 x, 행은 트랙·깊이).
struct FlameDrawBox {
    float x = 0;
    float width = 0;
    usize track = 0;
    usize depth = 0;
    LinearColor color{};
    FlameBoxKind kind = FlameBoxKind::Inside;
};

} // namespace rocks::ui

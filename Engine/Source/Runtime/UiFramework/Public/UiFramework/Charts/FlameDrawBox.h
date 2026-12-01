#pragma once

#include <Core/Math/Color.h>

namespace rocks::ui {

// flame chart가 그린 상자 종류다(UE FTimingEventsTrackDrawState — Boxes·Borders·InsideBoxes).
enum class FlameBoxKind : uint8 {
    // 폭 ≤ 2 px 구간을 같은 깊이·같은 색끼리 이은 상자(색 = 채움 × 1.25)다.
    Merged,
    // 폭 > 2 px 구간의 테두리(채움 × 1.25)다.
    Border,
    // 폭 > 2 px 구간의 안쪽 채움이다.
    Inside
};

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

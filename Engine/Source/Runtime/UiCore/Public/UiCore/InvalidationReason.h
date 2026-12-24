#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 요소를 무효로 만든 원인이다(Docs/Design/UiToolkit 53.10.4절). 처음 부른 함수로 나누므로 배치
// 무효화가 안에서 부르는 그리기 무효화는 따로 세지 않는다.
enum class InvalidationReason : uint8 {
    // InvalidateLayout·InvalidateStyles — 다시 측정한다.
    Layout,
    // InvalidateArrangement — 크기는 그대로 두고 자식을 다시 놓는다.
    Arrangement,
    // InvalidatePaint — 이 요소만 다시 기록한다.
    Paint,
    // 활성·clip·층 순서처럼 물려받는 그리기 상태가 바뀌어 창 기록 순서를 다시 만든다.
    PaintPlan,
    // 매 프레임 그릴지가 바뀌었다.
    Volatility,
    Count,
};

inline constexpr usize InvalidationReasonCount = static_cast<usize>(InvalidationReason::Count);

// 이유별 무효화 수다(호스트가 생긴 뒤 누계 — 늘기만 한다).
struct InvalidationCounts {
    uint64 values[InvalidationReasonCount]{};

    uint64 Of(InvalidationReason reason) const noexcept {
        return values[static_cast<usize>(reason)];
    }
};

} // namespace rocks::ui

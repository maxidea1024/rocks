#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 값을 정하는 형태다(Docs/Design/UiToolkit 53.12.7절).
enum class DistributionForm : uint8 {
    // 늘 같은 값이다.
    Constant,
    // 최소와 최대 사이에서 고른다.
    Range,
    // 시간에 따라 바뀐다.
    Curve,
    // 도메인이 정한다(배열, 매개변수 연결, 식). DistributionCustomContent가 내용을 만든다.
    Custom,
};

} // namespace rocks::ui

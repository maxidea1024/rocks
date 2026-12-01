#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 분할 막대 칸의 크기 규칙이다(UE SSplitter::ESizeRule — Docs/Design/UiToolkit 26.4절).
enum class SplitterSizeRule : uint8 {
    // 남은 공간을 값의 비율로 나눈다(끌어 바꿀 수 있다).
    FractionOfParent,
    // 자식이 원하는 크기다(끌 수 없다).
    SizeToContent
};

} // namespace rocks::ui

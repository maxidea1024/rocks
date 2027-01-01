#pragma once

#include <Base/Types.h>
#include <UiCore/ColorRef.h>

namespace rocks::ui {

// 원문 byte 구간 [begin, end)의 글자색이다(RichText::SetColorRanges —
// Docs/Design/UiToolkit 27.8b절).
struct RichTextColorRange {
    usize begin = 0;
    usize end = 0;
    ColorRef color{};

    bool operator==(const RichTextColorRange&) const noexcept = default;
};

} // namespace rocks::ui

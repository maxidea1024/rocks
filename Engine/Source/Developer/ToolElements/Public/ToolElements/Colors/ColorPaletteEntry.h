#pragma once

#include <Core/Math/Color.h>
#include <Core/Text/String.h>

namespace rocks::ui {

// 앱이 정해진 색 콤보에 주는 이름 있는 색이다(Docs/Design/UiToolkit 25.9절). group이 같은 색은
// 한 묶음(머리글 = group)으로 보인다. 색은 선형 RGB다.
struct ColorPaletteEntry {
    explicit ColorPaletteEntry(Allocator& allocator) noexcept : name(allocator), group(allocator) {
    }

    String name;
    String group;
    LinearColor color{1, 1, 1, 1};
};

} // namespace rocks::ui

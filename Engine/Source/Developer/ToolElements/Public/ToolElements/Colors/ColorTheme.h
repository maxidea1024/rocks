#pragma once

#include <Core/Containers/Array.h>
#include <ToolElements/Colors/ColorThemeColor.h>

namespace rocks::ui {

// 이름 있는 색 묶음이다(Docs/Design/UiToolkit 25.7절 — UE FColorTheme). 맨 앞이 가장 최근에 더한
// 색이다.
struct ColorTheme {
    explicit ColorTheme(Allocator& allocator) noexcept : name(allocator), colors(allocator) {
    }

    String name;
    Array<ColorThemeColor> colors;
};

} // namespace rocks::ui

#pragma once

#include <UiCore/ColorRef.h>
#include <ToolElements/Colors/ColorPaletteSource.h>

namespace rocks::ui {

// 정해진 색 콤보에서 고른 결과다(Docs/Design/UiToolkit 25.9절). color는 고른 때의 선형 RGB다.
// 테마 slot이면 slot과 ref(ColorRef::FromTheme — 테마가 바뀌면 따라간다, UE에 없는 이점), 그 밖은
// ref가 Specified(color)다. index는 팔레트·최근 색 번호다(그 밖은 0).
struct ColorPaletteChoice {
    LinearColor color{1, 1, 1, 1};
    ColorPaletteSource source = ColorPaletteSource::Picker;
    ThemeSlot slot = ThemeSlot::White;
    usize index = 0;
    ColorRef ref = ColorRef::Specified({1, 1, 1, 1});
};

} // namespace rocks::ui

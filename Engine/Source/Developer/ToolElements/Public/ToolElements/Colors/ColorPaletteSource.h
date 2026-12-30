#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 정해진 색 콤보에서 고른 색의 출처다(Docs/Design/UiToolkit 25.9절).
enum class ColorPaletteSource : uint8 {
    // 테마 slot(Accent·Status·Base·User) — 테마가 바뀌면 따라가는 ColorRef를 함께 준다.
    ThemeSlot,
    // 앱이 준 팔레트 항목이다.
    Palette,
    // 테마 저장소의 최근 색이다.
    Recent,
    // "More..."로 연 고급 선택기다.
    Picker
};

} // namespace rocks::ui

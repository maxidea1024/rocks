#pragma once

#include <ToolElements/Colors/ColorPickerHexMode.h>
#include <ToolElements/Colors/ColorPickerMode.h>

namespace rocks::ui {

// 선택기가 기억하는 화면 설정이다(Docs/Design/UiToolkit 25.6절 — UE ini [ColorPickerUI] bWheelMode·
// bHexSRGB·bIsThemePanelVisible·bSRGBEnabled). 앱이 저장·복원한다(선택기는 바뀔 때 알린다).
struct ColorPickerSettings {
    ColorPickerMode mode = ColorPickerMode::Wheel;
    ColorPickerHexMode hexMode = ColorPickerHexMode::Srgb;
    bool showThemes = true;
    // 견본·막대를 sRGB로 인코딩해 보일지다(값은 그대로 — 설정이 없으면 끔, UE 헤더 기본).
    bool srgbPreview = false;
    bool operator==(const ColorPickerSettings&) const noexcept = default;
};

} // namespace rocks::ui

#pragma once

#include <Core/Delegate.h>
#include <Core/Math/Color.h>
#include <ToolElements/Colors/ColorPickerSettings.h>

namespace rocks::ui {

class ColorThemeStore;

// 선택기 설정이다(Docs/Design/UiToolkit 25.6절 — UE FColorPickerArgs·SColorPicker 인자). 콜백은
// 끌기 한 번에 상호작용 시작 → 반영 0번 이상 → 끝 순서이고, 취소는 취소 콜백(없으면 처음 색 반영) →
// 닫힘 순서다.
struct ColorPickerArgs {
    // 처음 색(선형 RGB)이다.
    LinearColor initialColor{1, 1, 1, 1};
    // 알파를 쓸지다(UE 위젯 기본 켬 — FColorPickerArgs는 끔).
    bool useAlpha = true;
    // 놓을 때만·확인 때만 반영할지다(UE bOnlyRefreshOnMouseUp·bOnlyRefreshOnOk).
    bool onlyRefreshOnMouseUp = false;
    bool onlyRefreshOnOk = false;
    // 값을 0..1로 자를지다(UE bClampValue).
    bool clampValue = false;
    // 인라인 형태(색 영역과 세로 막대만 — UE DisplayInlineVersion)다.
    bool inlineForm = false;
    ColorPickerSettings settings{};
    // 테마·최근 색 저장소다(없으면 테마 막대·테마 표시 버튼·견본 "+"를 두지 않고 최근 색도 쌓지
    // 않는다). 선택기보다 오래 살아야 한다.
    ColorThemeStore* themes = nullptr;
    Delegate<void(LinearColor)> onCommitted{};
    Delegate<void(LinearColor)> onCancelled{};
    Delegate<void()> onInteractiveBegin{};
    Delegate<void()> onInteractiveEnd{};
    Delegate<void()> onClosed{};
    Delegate<void(const ColorPickerSettings&)> onSettingsChanged{};
};

} // namespace rocks::ui

#pragma once

#include <Core/Math/Color.h>
#include <Core/Text/StringView.h>

namespace rocks::ui {

// 색 선택 부품이 함께 쓰는 수치다(Docs/Design/UiToolkit 25.2·25.11절).
// 같은 색으로 보는 오차다(UE KINDA_SMALL_NUMBER).
inline constexpr float ColorEqualTolerance = 1.0e-4f;
// 색상 막대 스톱 수(60°마다 — 선형 혼합에서 정확하다)와 sRGB 미리보기를 끈 막대의 스톱 수(UE 11)다.
inline constexpr usize HueGradientStops = 7;
inline constexpr usize NonSrgbGradientStops = 11;
// 색상 한 바퀴(도)다.
inline constexpr float HueDegreesPerTurn = 360.0f;

// HSV(UE 규약 — R = H 도, G = S, B = V, A)를 선형 RGB로 바꾼다. H는 [0, 360)으로 감고 S는 [0, 1]로
// 자른다(UE HSVToLinearRGB는 S를 자르고 Core는 자르지 않는다 — 25.2절). V(HDR)는 그대로다.
ROCKS_UIFRAMEWORK_API LinearColor HsvToLinearColor(LinearColor hsv) noexcept;
// H를 [0, 360)으로 감는다.
ROCKS_UIFRAMEWORK_API float WrapHue(float hue) noexcept;
// 견본·막대에 보일 색이다(25.3절). useSrgb면 값 그대로(선형 → 화면은 렌더 타깃이 sRGB로 바꾼다),
// 아니면 값을 sRGB로 인코딩된 수로 보고 디코딩한다(UE ToFColor(false) — 0..1로 자른다). 알파는
// 그대로다.
ROCKS_UIFRAMEWORK_API LinearColor ColorForDisplay(LinearColor value, bool useSrgb) noexcept;
// 두 색의 채널 차이가 모두 ColorEqualTolerance 안인지다(UE FLinearColor::Equals).
ROCKS_UIFRAMEWORK_API bool AreColorsNearlyEqual(LinearColor a, LinearColor b) noexcept;

// 테마 견본 툴팁 숫자 글자 칸 크기다(정수부 39자리 + 소수점 + 소수 3자리 + 끝 0).
inline constexpr usize ColorToolTipNumberCapacity = 48;
// 테마 견본 툴팁의 숫자다(Docs/Design/UiToolkit 25.7절 — UE SThemeColorBlock::FormatToolTipText).
// 소수는 최대 3자리(UE FText::AsNumber 기본, 반올림은 짝수 쪽)이고 최소 자릿수는 max(0, 2 −
// PreRadix), PreRadix = max(0, trunc(log10(v + 1e-4)))다. 끝 0은 최소 자릿수까지만 지운다. 음수·
// 비유한은 빈 글자다(UE는 음수를 비운다). 자릿수 묶음 쉼표는 두지 않는다(언어 중립 — 1000 이상은
// HDR에서만 나온다). 반환값은 output 안의 글자다.
//
// 사용 예: WriteColorToolTipNumber(0.5f, digits) → "0.50", 12.25f → "12.25", 359.6f → "359.6"
ROCKS_UIFRAMEWORK_API StringView
WriteColorToolTipNumber(float value, char (&output)[ColorToolTipNumberCapacity]) noexcept;

} // namespace rocks::ui

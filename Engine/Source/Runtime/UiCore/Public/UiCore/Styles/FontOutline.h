#pragma once

#include <UiCore/ColorRef.h>

namespace rocks::ui {

// 글자 외곽선 두께 상한이다(UI 단위 — UE FFontOutlineSettings::OutlineSize ClampMax 1024).
inline constexpr float MaxFontOutlineSize = 1024.0f;

// 글자 외곽선이다(UE FFontOutlineSettings — Docs/Design/UiToolkit 45.2절). 글꼴 지정(FontStyle)의
// 일부라 글꼴 지정으로 셰이핑하면 레이블에 함께 들어간다.
//
// 사용 예(2 단위 검정 외곽선, 그림자에도 외곽선):
//   FontStyle font{Typeface::Bold, 24};
//   font.outline = {.size = 2, .applyToDropShadows = true};
//   (void)label->BindText(Loc("Hud.Score", "Score"), shaper, font);
struct FontOutline {
    // 외곽선 두께(UI 단위, 배율 전)다. 0이면 외곽선이 없다. 0–MaxFontOutlineSize다.
    float size = 0.0f;
    // 참이면 모서리를 각지게, 거짓이면 둥글게 한다(UE bMiteredCorners).
    bool mitered = false;
    // 참이면 외곽선에서 채움 영역을 빼 반투명 채움 아래로 외곽선이 비치지 않게 한다(UE
    // bSeparateFillAlpha — 채움이 불투명하면 안쪽 경계가 조금 거칠어진다).
    bool separateFillAlpha = false;
    // 참이면 글자 그림자도 외곽선 모양으로 그린다(UE bApplyOutlineToDropShadows).
    bool applyToDropShadows = false;
    // 외곽선 색이다. 글자색 알파는 곱하지 않는다(UE와 같다 — 채움만 반투명하게 해도 외곽선은
    // 남아야 separateFillAlpha가 뜻이 있다). 상속 불투명도는 곱한다(45.2절 8항).
    ColorRef color{ColorSource::Specified, ThemeSlot::White, LinearColor{0, 0, 0, 1}};

    // 외곽선을 그리는지다(두께 > 0).
    constexpr bool IsVisible() const noexcept {
        return size > 0.0f;
    }

    // 값이 그릴 수 있는 범위인지다(두께 유한·0–MaxFontOutlineSize, 색 유효).
    bool IsValid() const noexcept {
        return size >= 0.0f && size <= MaxFontOutlineSize && color.IsValid();
    }

    bool operator==(const FontOutline&) const noexcept = default;
};

} // namespace rocks::ui

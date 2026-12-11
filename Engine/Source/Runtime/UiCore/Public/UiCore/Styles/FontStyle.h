#pragma once

#include <UiCore/Styles/FontOutline.h>
#include <UiCore/Styles/Typeface.h>

namespace rocks::ui {

// 글꼴 지정이다(UE FSlateFontInfo의 typeface·크기·자간·외곽선). size는 96 DPI 포인트다.
struct FontStyle {
    Typeface typeface = Typeface::Regular;
    float size = 10.0f;
    // 1/1000 em 자간이다(UE FSlateFontInfo::LetterSpacing).
    int32 letterSpacing = 0;
    // 글자 외곽선이다(UE FSlateFontInfo::OutlineSettings — Docs/Design/UiToolkit 45.2절).
    // 셰이핑에는 쓰지 않고, 글꼴 지정으로 셰이핑한 레이블에 함께 넣는다.
    FontOutline outline{};
    bool operator==(const FontStyle&) const noexcept = default;

    // 셰이핑 결과가 같은 지정인지다(외곽선처럼 셰이핑 뒤 넣는 그리기 값은 빼고 본다 — UE
    // FSlateFontInfo::IsIdenticalToForCaching). 셰이핑에 쓰는 필드를 더하면 여기에도 더한다.
    constexpr bool SameShaping(const FontStyle& other) const noexcept {
        return typeface == other.typeface && size == other.size &&
               letterSpacing == other.letterSpacing;
    }
};

} // namespace rocks::ui

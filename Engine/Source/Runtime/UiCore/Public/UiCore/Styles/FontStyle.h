#pragma once

#include <UiCore/Styles/FontOutline.h>
#include <UiCore/Styles/Typeface.h>
#include <UiCore/UiAssetKey.h>

namespace rocks::ui {

// 글꼴 지정이다(UE FSlateFontInfo의 글꼴·typeface·크기·자간·외곽선). size는 96 DPI 포인트다.
struct FontStyle {
    Typeface typeface = Typeface::Regular;
    float size = 10.0f;
    // 1/1000 em 자간이다(UE FSlateFontInfo::LetterSpacing).
    int32 letterSpacing = 0;
    // 글자 외곽선이다(UE FSlateFontInfo::OutlineSettings — Docs/Design/UiToolkit 45.2절).
    // 셰이핑에는 쓰지 않고, 글꼴 지정으로 셰이핑한 레이블에 함께 넣는다.
    FontOutline outline{};
    // 가짜 기울임 양이다(UE FSlateFontInfo::SkewAmount — x += skew × 기준선 위 높이). 0이면
    // 기울이지 않는다. 글자 쪽이 UE처럼 ±5로 자른다. 셰이핑한 글리프가 이 값으로 래스터되므로
    // 바뀌면 다시 셰이핑한다(Docs/Design/UiToolkit 49.2절 UO1b3). 유한해야 한다.
    float skew = 0.0f;
    // 글꼴 에셋의 키다(UE FSlateFontInfo::FontObject). 0이면 호스트의 기본 글꼴이다. 에셋을 읽는
    // 동안 글자는 준비 중이고 그리지 않는다(Docs/Design/UiToolkit 53.21절).
    UiAssetKey font{};
    bool operator==(const FontStyle&) const noexcept = default;

    // 셰이핑 결과가 같은 지정인지다(외곽선처럼 셰이핑 뒤 넣는 그리기 값은 빼고 본다 — UE
    // FSlateFontInfo::IsIdenticalToForCaching). 셰이핑에 쓰는 필드를 더하면 여기에도 더한다.
    // skew는 셰이핑한 글리프가 들고 가므로 넣는다(UE FShapedGlyphFaceData::FontSkew).
    constexpr bool SameShaping(const FontStyle& other) const noexcept {
        return typeface == other.typeface && size == other.size &&
               letterSpacing == other.letterSpacing && skew == other.skew && font == other.font;
    }
};

} // namespace rocks::ui

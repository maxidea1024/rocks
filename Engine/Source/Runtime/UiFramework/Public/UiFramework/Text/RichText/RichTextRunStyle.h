#pragma once

#include <Core/Optional.h>
#include <UiCore/ColorRef.h>
#include <UiCore/Styles/Typeface.h>
#include <UiCore/UiAssetKey.h>

namespace rocks::ui {

// 리치 텍스트 run 스타일이다(Docs/Design/UiToolkit 27.3절). 바꾸는 항목만 값이 있다. typeface는
// 굵기 쪽, italic은 기울임 — 합성은 ItalicTypeface로 한다. size는 96 DPI 포인트, letterSpacing은
// 1/1000 em이다. skew는 가짜 기울임 양이다(FontStyle::skew — 49.2절 UO1b3). color는 글자색
// (레이블 색 대신), highlight는 글자 뒤 바탕이다. highlightRadius가 0보다 크면 그 바탕은 글자
// 높이만 덮는 둥근 상자다(문장 안의 코드 — 27.8c절). font는 글꼴 에셋의 키다(FontStyle::font — 0은
// 호스트 기본 글꼴로 되돌린다).
struct ROCKS_UIFRAMEWORK_API RichTextRunStyle {
    Optional<Typeface> typeface{};
    Optional<bool> italic{};
    Optional<float> size{};
    Optional<int32> letterSpacing{};
    Optional<float> skew{};
    Optional<ColorRef> color{};
    Optional<bool> underline{};
    Optional<bool> strikeThrough{};
    Optional<ColorRef> highlight{};
    Optional<float> highlightRadius{};
    Optional<UiAssetKey> font{};

    // inner의 값 있는 항목으로 덮은 결과다(중첩은 바깥에서 안쪽으로 차례로 덮는다).
    RichTextRunStyle Overlaid(const RichTextRunStyle& inner) const noexcept;
    bool operator==(const RichTextRunStyle&) const noexcept = default;
};

// typeface의 기울임 짝이다(Regular→Italic, Bold→BoldItalic, Black→BlackItalic,
// BoldCondensed→BoldCondensedItalic, 이미 기울임이면 그대로). 짝이
// 없으면(Medium·Light·VeryLight·Mono) 비어 있다.
ROCKS_UIFRAMEWORK_API Optional<Typeface> ItalicTypeface(Typeface typeface) noexcept;

} // namespace rocks::ui

#pragma once

#include <TextLayout/TextShaper.h>

namespace rocks::text::detail {

// 한 방향 구간 utf8[start, end)를 face 묶음(조합 글꼴 선택 — 공백은 앞 face를 잇는다)으로 나눠
// shaping하고 시각 순서 글리프를 out 뒤에 붙인다(UE FSlateTextShaper — Docs/Design/Font 6.4절).
// ShapeText와 ShapeParagraphRuns(Docs/Design/UiToolkit 27.6절)가 같이 쓴다. graphemeEnds는 utf8
// 전체의 grapheme 끝(오름차순)이다. withContext면 HarfBuzz에 utf8 전체를 문맥으로 넘긴다(글꼴 경계
// 양쪽의 연결형). language는 HarfBuzz 언어 태그다. 자간·고정폭은 options대로 적용한다.
Result<void> ShapeDirectionalRun(TextBackend& backend, ResolvedCompositeFont& font, StringView utf8,
                                 usize start, usize end, bool rightToLeft,
                                 Span<const usize> graphemeEnds, const ShapeOptions& options,
                                 StringView language, bool withContext,
                                 Array<ShapedGlyph>& out) noexcept;

} // namespace rocks::text::detail

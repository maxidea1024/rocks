#pragma once

#include <TextLayout/TextShaping.h>

namespace rocks::text {

// 문단 셰이핑 결과 글리프 하나다(Docs/Design/UiToolkit 27.6절). cluster는 ShapedParagraph::clusters
// 번호, run은 그 글리프를 낸 ParagraphRun 번호(래스터 크기·글꼴 metrics), penX는 클러스터 안에서
// 앞선 글리프 advance의 합(시각 순서)이다.
struct ParagraphGlyph {
    usize cluster = 0;
    usize run = 0;
    float penX = 0;
    ShapedGlyph glyph{};
};

} // namespace rocks::text

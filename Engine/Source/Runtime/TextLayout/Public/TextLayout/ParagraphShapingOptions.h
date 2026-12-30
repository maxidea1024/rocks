#pragma once

#include <TextLayout/CompositeFont.h>
#include <TextLayout/LineBreaks.h>
#include <TextLayout/TextShaping.h>

namespace rocks::text {

// 문단 셰이핑 설정이다(Docs/Design/UiToolkit 27.6절). culture가 비면 조합 글꼴의 culture를 경계
// 규칙·HarfBuzz 언어로 쓴다. defaultTypeface·defaultSize는 문단 기준선·빈 줄 값의 글꼴이다.
struct ParagraphShapingOptions {
    float scale = 1.0f;
    StringView culture = {};
    TextBaseDirection direction = TextBaseDirection::Auto;
    TextShapingMethod method = TextShapingMethod::Auto;
    FontFallback fallback = FontFallback::All;
    StringView defaultTypeface = {};
    float defaultSize = 0;
    // 한글 줄바꿈 방식이다(기본은 UE처럼 단어 단위).
    HangulWrapping hangulWrapping = HangulWrapping::Word;
};

} // namespace rocks::text

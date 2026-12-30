#pragma once

#include <Core/Text/StringView.h>
#include <TextLayout/TextShaping.h>
#include <UiCore/Styles/FontStyle.h>

namespace rocks::ui {

// TextShaper::ShapeRuns의 문단 설정이다(Docs/Design/UiToolkit 27.6절). culture가 비면 셰이퍼 기본
// culture다. defaultFont는 문단 기준선·빈 줄 값의 글꼴(리치 텍스트의 기본 스타일 글꼴)이다.
struct ParagraphShapeOptions {
    StringView culture = {};
    text::TextBaseDirection direction = text::TextBaseDirection::Auto;
    FontStyle defaultFont{};
};

} // namespace rocks::ui

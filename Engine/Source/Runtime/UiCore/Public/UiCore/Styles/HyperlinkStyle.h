#pragma once

#include <UiCore/Styles/ButtonStyle.h>
#include <UiCore/Styles/LabelUnderline.h>

namespace rocks::ui {

// 링크 스타일이다(Docs/Design/UiToolkit 31.10절 — UE FHyperlinkStyle "Hyperlink",
// StarshipCoreStyle.cpp 527–538행): 버튼(바탕 없음·여백 0·전경 상속)과 상태별 밑줄(평소 점선·올림
// 실선·눌림 없음), 밑줄 두께와 점선 무늬(칠 dotLength·간격 dotStep — 화소).
struct HyperlinkStyle {
    ButtonStyle button{};
    LabelUnderline normal = LabelUnderline::Dotted;
    LabelUnderline hovered = LabelUnderline::Solid;
    LabelUnderline pressed = LabelUnderline::None;
    float underlineThickness = 1.0f;
    float dotLength = 1.0f;
    float dotStep = 2.0f;
    bool operator==(const HyperlinkStyle&) const noexcept = default;
};

} // namespace rocks::ui

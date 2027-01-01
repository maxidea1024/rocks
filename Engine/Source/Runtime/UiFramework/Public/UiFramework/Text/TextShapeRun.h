#pragma once

#include <UiCore/Styles/FontStyle.h>

namespace rocks::ui {

// TextShaper::ShapeRuns의 run 하나다(Docs/Design/UiToolkit 27.6절). run은 원문 앞에서부터 차례로
// byteEnd까지다. 글자 run은 font(typeface·96 DPI 포인트 크기·자간)로 셰이핑한다. object면 인라인
// 객체 자리(원문은 U+FFFC 하나)이고 셰이핑하지 않는다 — objectAdvance·objectAscent·objectDescent가
// 그 클러스터의 폭·기준선 위·아래(px)다. spaceBefore·spaceAfter는 글자 run의 앞과 뒤에 비우는
// 폭(px)이다(text::ParagraphRun과 같다).
struct TextShapeRun {
    usize byteEnd = 0;
    bool object = false;
    FontStyle font{};
    float objectAdvance = 0;
    float objectAscent = 0;
    float objectDescent = 0;
    float spaceBefore = 0;
    float spaceAfter = 0;
};

} // namespace rocks::ui

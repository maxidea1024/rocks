#pragma once

#include <Core/Text/StringView.h>

namespace rocks::text {

// 문단 셰이핑의 run 하나다(Docs/Design/UiToolkit 27.6절). run은 원문 앞에서부터 차례로
// byteEnd까지다. 글자 run은 typeface·size(96 DPI 포인트)·letterSpacing(1/1000 em)으로 셰이핑한다.
// object면 인라인 객체 자리(원문은 U+FFFC 하나)이고 셰이핑하지 않는다 —
// objectAdvance·objectAscent·objectDescent가 그 클러스터의 폭·기준선 위·아래(px)다.
struct ParagraphRun {
    usize byteEnd = 0;
    bool object = false;
    StringView typeface = {};
    float size = 0;
    int32 letterSpacing = 0;
    float objectAdvance = 0;
    float objectAscent = 0;
    float objectDescent = 0;
};

} // namespace rocks::text

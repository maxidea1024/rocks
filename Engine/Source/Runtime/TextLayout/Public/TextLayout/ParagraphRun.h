#pragma once

#include <Core/Text/StringView.h>

namespace rocks::text {

class ResolvedCompositeFont;

// 문단 셰이핑의 run 하나다(Docs/Design/UiToolkit 27.6절). run은 원문 앞에서부터 차례로
// byteEnd까지다. 글자 run은 typeface·size(96 DPI 포인트)·letterSpacing(1/1000 em)으로 셰이핑한다.
// object면 인라인 객체 자리(원문은 U+FFFC 하나)이고 셰이핑하지 않는다 —
// objectAdvance·objectAscent·objectDescent가 그 클러스터의 폭·기준선 위·아래(px)다. font는 글자
// run의 조합 글꼴이다. nullptr이면 문단의 글꼴이고, 아니면 문단의 글꼴과 같은 FontFaceCache의
// 것이어야 한다(셰이핑하는 동안 살아 있어야 한다). spaceBefore·spaceAfter는 글자 run의 첫 글자
// 앞과 마지막 글자 뒤에 비우는 폭(px)이다. RTL 글자면 앞이 오른쪽이다. 강제 줄바꿈에는 두지
// 않는다.
struct ParagraphRun {
    usize byteEnd = 0;
    bool object = false;
    StringView typeface = {};
    float size = 0;
    int32 letterSpacing = 0;
    float objectAdvance = 0;
    float objectAscent = 0;
    float objectDescent = 0;
    ResolvedCompositeFont* font = nullptr;
    float spaceBefore = 0;
    float spaceAfter = 0;
};

} // namespace rocks::text

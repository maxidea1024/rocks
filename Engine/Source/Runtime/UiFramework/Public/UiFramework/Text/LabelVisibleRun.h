#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 말줄임으로 자른 레이블에서 그리는 시각 클러스터 구간 하나다(Docs/Design/UiToolkit 27.9절).
// line은 TextLayoutModel 줄 번호, first·count는 그 줄 안 시각 순서 구간, shift는 그 구간을 그릴
// 때 더하는 x 이동량(px)이다. opacity는 그 구간의 글자와 장식에 곱하는 불투명도다
// (TextOverflow::Fade). 레이블의 그리기·히트·리치 텍스트의 객체 배치가 같은 표를 쓴다.
struct LabelVisibleRun {
    usize line = 0;
    usize first = 0;
    usize count = 0;
    float shift = 0;
    float opacity = 1;
};

} // namespace rocks::ui

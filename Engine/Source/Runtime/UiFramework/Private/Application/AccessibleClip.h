#pragma once

#include <Core/Math/Rect.h>
#include <UiCore/Element.h>

namespace rocks::ui {

// 접근성 노드의 보이는 영역을 정하는 조상 clip이다(AccessibleTreeBuilder만 쓴다). hit 판정과 같은
// 규칙이다(HitGrid::Record — Docs/Design/UiToolkit 48.2.4절). 창 좌표의 사각형으로만 자르므로
// 기울어진 clip은 그 바깥 사각형이다.
struct AccessibleClip {
    // 지금 clip이다. limited가 거짓이면 자르지 않는다. empty면 아무것도 보이지 않는다.
    struct Area {
        Box2<float> box{};
        bool limited = false;
        bool empty = false;
    };

    Area area{};
    // 가장 가까운 ClipToBoundsAlways 조상의 clip이다. 교차 없이 자르는 요소가 여기에만 잘린다.
    Area barrier{};

    // bounds 가운데 보이는 부분을 visible에 담는다. 넓이가 남지 않으면 거짓이다.
    bool Cut(const Box2<float>& bounds, Box2<float>& visible) const noexcept;
    // element 아래에서 쓸 clip이다. 오류: element의 자르는 사각형이 유효하지 않으면 그 오류.
    Result<AccessibleClip> Below(const Element& element) const noexcept;
};

} // namespace rocks::ui

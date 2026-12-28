#pragma once

#include <Core/Move.h>

namespace rocks::ui {

// 요소의 처리기(Delegate)를 바꾼다. 빈 것이면 그 처리기가 실행되는 동안에도 뗄 수 있다. 실행 중인
// Delegate에는 대입할 수 없으므로(치명적 오류), 처리기 안에서 창을 닫을 수 있는 요소의 setter가
// 쓴다. 실행 중인 처리기를 다른 것으로 바꾸는 것은 여전히 할 수 없다.
//
// 사용 예:
//   void TrackLaneView::SetOnRightClick(ClickHandler&& handler) noexcept {
//       ReplaceHandler(onRightClick_, Move(handler));
//   }
//   // 처리기 안에서 불러도 된다.
//   lanes.SetOnRightClick({});
template <class Handler>
void ReplaceHandler(Handler& target, Handler&& handler) noexcept {
    if (handler.IsBound()) {
        target = Move(handler);
    } else {
        target.Unbind();
    }
}

} // namespace rocks::ui

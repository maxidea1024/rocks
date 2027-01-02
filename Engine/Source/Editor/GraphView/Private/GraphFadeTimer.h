#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>

namespace rocks::ui {

class Element;
class UiTimer;

} // namespace rocks::ui

namespace rocks::editor {

// owner가 바래는 동안 프레임마다 step(지난 시간, 초)을 부르는 타이머를 시작한다. 토큰을 놓으면
// 멈춘다. owner가 창의 트리 밖이거나 타이머를 만들지 못하면 null이다(뒤의 것은 Warning). 그때
// 부르는 쪽은 다 바랜 모양이나 다음 그리기에 맡긴다.
SharedPtr<ui::UiTimer> StartGraphFadeTimer(ui::Element& owner,
                                           Delegate<void(double)>&& step) noexcept;

} // namespace rocks::editor

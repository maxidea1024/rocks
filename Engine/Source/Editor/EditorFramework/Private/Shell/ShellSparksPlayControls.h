#pragma once

#include <Base/Types.h>

namespace rocks::ui {

class Element;
class ToolBar;

} // namespace rocks::ui

namespace rocks::editor {

// 스크립트가 멈춰 있는 동안 누를 수 있는 것이다(Docs/Design/SparksDebugger.ko.md 7절 DB-D18). 값은
// UiWindowSet::HeldFrameActions의 동작 번호다(0은 누를 수 없음).
enum class StoppedControl : uint32 {
    None,
    Resume,
    Stop
};

// element가 owner이거나 그 안에 있는지다. owner가 null이면 거짓이다.
bool IsInsideElement(const ui::Element& element, const ui::Element* owner) noexcept;

// bar에서 element를 담은 단추가 Tryout을 이어 가거나 끝내는 명령(Resume·Stop)이면 그것이다. 다른
// 단추나 빈 자리면 None이다.
StoppedControl FindStoppedControl(const ui::ToolBar& bar, const ui::Element& element) noexcept;

} // namespace rocks::editor

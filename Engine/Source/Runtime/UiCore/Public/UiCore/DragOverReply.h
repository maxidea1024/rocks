#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 놓을 곳 위 이동(OnDragOver)의 응답이다(Docs/Design/UiToolkit 29.2절). Accept·Reject는 bubble을
// 멈추고 커서·장식이 그 결과를 보인다. Unhandled는 부모로 올라간다.
enum class DragOverReply : uint8 {
    Unhandled,
    // 여기에 놓을 수 있다.
    Accept,
    // 여기에 놓을 수 없다(부모가 받더라도 막는다).
    Reject
};

} // namespace rocks::ui

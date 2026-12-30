#pragma once

#include <UiCore/Element.h>

namespace rocks::ui {

// 끌기를 시작한 포인터다. 다른 손가락이나 마우스의 사건이 그 끌기를 움직이거나 끝내지 않게
// 비교한다.
//
// 사용 예:
//   grip_ = PointerGrip::Of(event);          // 누를 때
//   if (!grip_.IsFrom(event)) { ... }        // 움직임·놓기
struct PointerGrip {
    PointerSource source = PointerSource::Mouse;
    uint32 user = 0;
    uint32 pointer = 0;

    static PointerGrip Of(const PointerEvent& event) noexcept {
        return {event.source, event.userId, event.pointerId};
    }

    bool IsFrom(const PointerEvent& event) const noexcept {
        return Is(event.source, event.userId, event.pointerId);
    }

    bool Is(PointerSource otherSource, uint32 otherUser, uint32 otherPointer) const noexcept {
        return source == otherSource && user == otherUser && pointer == otherPointer;
    }
};

} // namespace rocks::ui

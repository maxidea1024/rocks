#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <PlatformWindow/Accessibility/AccessibilityAction.h>
#include <PlatformWindow/Accessibility/AccessibilityTextSpan.h>

namespace rocks::platform {

// 도구가 부탁한 동작 하나다(Docs/Design/UiToolkit 53.14.4절). OS 스레드가 창의 큐에 넣고 UI
// 스레드가 Window::TakeAccessibilityRequests로 꺼내 실행한다. 꺼낼 때는 노드가 이미 사라졌거나
// 꺼졌을 수 있으므로 실행하는 쪽이 다시 확인한다.
struct AccessibilityRequest {
    explicit AccessibilityRequest(Allocator& allocator) noexcept : text(allocator) {
    }

    // 대상 노드의 번호다(AccessibilityNode::id).
    uint32 node = 0;
    AccessibilityAction action = AccessibilityAction::Focus;
    // SetText의 새 글자다(UTF-8).
    String text;
    // SetNumber의 새 수다. 큐에 넣을 때의 범위 안이다.
    double number = 0.0;
    // SelectText와 RevealText의 구간이다.
    AccessibilityTextSpan span{};
};

} // namespace rocks::platform

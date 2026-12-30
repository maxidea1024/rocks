#pragma once

#include <PlatformWindow/Accessibility/AccessibilityAction.h>
#include <PlatformWindow/Accessibility/AccessibilityTextSpan.h>

#include <Platform/Win64/WideString.h>

namespace rocks::platform {

// OS 스레드가 큐에 넣는 동작 하나다(Docs/Design/UiToolkit 53.14.4절). UI 스레드가 꺼낼 때 플랫폼
// 중립 AccessibilityRequest로 바꾼다. 글자를 프로세스 힙으로 쥐므로 OS 스레드가 엔진 할당자를 쓰지
// 않는다.
struct Win64AccessibilityCall {
    uint32 node = 0;
    AccessibilityAction action = AccessibilityAction::Focus;
    windows::Utf8String text{};
    double number = 0.0;
    AccessibilityTextSpan span{};
};

} // namespace rocks::platform

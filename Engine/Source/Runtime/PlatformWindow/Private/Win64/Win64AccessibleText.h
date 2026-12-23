#pragma once

#include "../Common/AccessibilityTextView.h"

#include <Platform/Sync.h>
#include <PlatformWindow/Accessibility/AccessibilityText.h>

namespace rocks::platform {

// 글 범위(Win64AccessibleTextRange)들이 나눠 쥐는 글의 사본이다(Docs/Design/UiToolkit 53.14.6절).
// 도구가 엔진 할당자보다 오래 쥘 수 있어 COM 할당 한 덩어리에 모두 담는다. 만든 뒤 바뀌지 않으므로
// 어느 스레드에서나 읽는다. 참조 계수로 푼다.
class Win64AccessibleText {
public:
    // 참조 1로 만든다. 메모리가 모자라면 null이다. source는 IsValid여야 한다.
    static Win64AccessibleText* Create(const AccessibilityText& source) noexcept;

    Win64AccessibleText(const Win64AccessibleText&) = delete;
    Win64AccessibleText& operator=(const Win64AccessibleText&) = delete;

    void AddRef() noexcept;
    void Release() noexcept;

    const AccessibilityTextView& View() const noexcept;
    // 고른 구간이다. caret만 있으면 비어 있는 구간이다.
    AccessibilityTextRange Selection() const noexcept;
    uint32 Caret() const noexcept;

private:
    Win64AccessibleText() noexcept = default;
    ~Win64AccessibleText() = default;

    AccessibilityTextView view_{};
    uint32 anchor_ = 0;
    uint32 caret_ = 0;
    Atomic<uint32> references_{1};
};

} // namespace rocks::platform

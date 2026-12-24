#pragma once

#include <PlatformWindow/Accessibility/AccessibilityAction.h>

namespace rocks::platform {

// 노드가 받는 동작의 모음이다. 값 형식이고 처음은 비어 있다.
//
// 사용 예:
//   node.actions.Add(AccessibilityAction::Focus);
//   node.actions.Add(AccessibilityAction::Invoke);
//   if (node.actions.Contains(AccessibilityAction::Invoke)) { ... }
class AccessibilityActions {
public:
    constexpr void Add(AccessibilityAction action) noexcept {
        bits_ = static_cast<uint16>(bits_ | Bit(action));
    }

    constexpr bool Contains(AccessibilityAction action) const noexcept {
        return (bits_ & Bit(action)) != 0;
    }

    constexpr bool IsEmpty() const noexcept {
        return bits_ == 0;
    }

    friend constexpr bool operator==(const AccessibilityActions&,
                                     const AccessibilityActions&) noexcept = default;

private:
    static constexpr uint16 Bit(AccessibilityAction action) noexcept {
        return static_cast<uint16>(1u << static_cast<uint32>(action));
    }

    uint16 bits_ = 0;
};

} // namespace rocks::platform

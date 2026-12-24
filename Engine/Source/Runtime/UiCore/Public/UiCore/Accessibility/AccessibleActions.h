#pragma once

#include <UiCore/Accessibility/AccessibleAction.h>

namespace rocks::ui {

// 요소가 받는 동작의 모음이다. 값 형식이고 처음은 비어 있다.
//
// 사용 예:
//   AccessibleActions actions;
//   actions.Add(AccessibleAction::Expand);
//   actions.Add(AccessibleAction::Collapse);
//   return actions;
class AccessibleActions {
public:
    constexpr AccessibleActions() noexcept = default;

    // 동작 하나만 받는 모음이다.
    constexpr explicit AccessibleActions(AccessibleAction action) noexcept : bits_(Bit(action)) {
    }

    constexpr void Add(AccessibleAction action) noexcept {
        bits_ = static_cast<uint16>(bits_ | Bit(action));
    }

    constexpr void Add(const AccessibleActions& other) noexcept {
        bits_ = static_cast<uint16>(bits_ | other.bits_);
    }

    constexpr bool Contains(AccessibleAction action) const noexcept {
        return (bits_ & Bit(action)) != 0;
    }

    constexpr bool IsEmpty() const noexcept {
        return bits_ == 0;
    }

    friend constexpr bool operator==(const AccessibleActions&,
                                     const AccessibleActions&) noexcept = default;

private:
    static constexpr uint16 Bit(AccessibleAction action) noexcept {
        return static_cast<uint16>(1u << static_cast<uint32>(action));
    }

    uint16 bits_ = 0;
};

} // namespace rocks::ui

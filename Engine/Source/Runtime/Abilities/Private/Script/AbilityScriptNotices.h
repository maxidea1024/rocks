#pragma once

namespace rocks {

class AbilitySystemComponent;
struct AbilityEffectEvent;
struct AbilityEvent;

namespace detail {

// 능력과 효과의 알림을 컴포넌트의 Sparks event로 보낸다(Docs/Design/Abilities 9.4절). 듣는 쪽이
// 없으면 값을 만들지 않는다.
struct AbilityScriptNotices {
    static void Send(AbilitySystemComponent& component, const AbilityEvent& event) noexcept;
    static void Send(AbilitySystemComponent& component, const AbilityEffectEvent& event) noexcept;
};

} // namespace detail
} // namespace rocks

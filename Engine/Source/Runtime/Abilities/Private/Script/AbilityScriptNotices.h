#pragma once

#include <Abilities/Script/AbilityEffectNotice.h>
#include <Abilities/Script/AbilityUse.h>

namespace rocks {

class AbilitySystemComponent;
class World;
struct AbilityEffectEvent;
struct AbilityEvent;

namespace detail {

// 능력과 효과의 알림을 컴포넌트의 Sparks event로 보낸다(Docs/Design/Abilities 9.4절). 듣는 쪽이
// 없으면 값을 만들지 않는다.
struct AbilityScriptNotices {
    static void Send(AbilitySystemComponent& component, const AbilityEvent& event) noexcept;
    static void Send(AbilitySystemComponent& component, const AbilityEffectEvent& event) noexcept;

    // 알림을 Sparks의 모양으로 옮긴다. 할당하지 않는다.
    static AbilityEffectNotice Make(World& world, const AbilityEffectEvent& event) noexcept;
    static AbilityUse Make(World& world, const AbilityEvent& event) noexcept;

    static AbilityEffectNotice Copy(World& world, const AbilityEffectNotice& notice) noexcept;
    static AbilityUse Copy(World& world, const AbilityUse& use) noexcept;
};

} // namespace detail
} // namespace rocks

#pragma once

#include <Base/Types.h>

namespace rocks {

// 연출 신호의 종류다(UE EGameplayCueEvent — Docs/Design/Abilities 8.2절).
enum class AbilityCueEvent : uint8 {
    // 붙은 순간이다(UE OnActive). 한 번 나는 불꽃이나 소리에 쓴다.
    Started,
    // 붙어 있다(UE WhileActive). 이어지는 연출을 켠다. 붙은 뒤에 온 사람도 받는다.
    Active,
    // 즉시 효과나 주기 효과가 한 번 실행되었다. 코드가 보낸 한 번짜리도 이것이다.
    Executed,
    // 이 신호를 켜 둔 것이 모두 사라졌다.
    Removed,
};

} // namespace rocks

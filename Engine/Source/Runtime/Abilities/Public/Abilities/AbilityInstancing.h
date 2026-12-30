#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 능력 객체를 만드는 방식이다(UE EGameplayAbilityInstancingPolicy — Docs/Design/Abilities 6.2절).
ROCKS_ENUM()
enum class AbilityInstancing : uint8 {
    // 받을 때 하나를 만들어 계속 쓴다. 필드가 다음 시작에도 남는다. 한 번에 하나만 돈다.
    PerActor,
    // 시작할 때마다 새로 만들고 끝나면 없앤다. 여럿이 함께 돌 수 있다.
    PerExecution,
};

} // namespace rocks

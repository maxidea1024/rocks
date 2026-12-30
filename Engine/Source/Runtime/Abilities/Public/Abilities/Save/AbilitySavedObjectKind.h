#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 저장한 능력 상태가 객체를 적은 법이다(Docs/Design/Abilities 10.1절).
ROCKS_ENUM()
enum class AbilitySavedObjectKind : uint8 {
    // 없었거나 World의 객체가 아니다.
    None,
    // 저장한 AbilitySystemComponent 자신이다.
    System,
    // 그 컴포넌트의 OwnerActor였다.
    Owner,
    // 그 컴포넌트의 AvatarActor였다.
    Avatar,
    // World의 다른 Actor나 그 아래 객체다.
    World,
};

} // namespace rocks

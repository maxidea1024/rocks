#pragma once

#include <Base/Types.h>

namespace rocks::abilities_fixture {

// TestAbility가 받은 호출의 종류다.
enum class TestAbilityCall : uint8 {
    CanActivate,
    Activate,
    End,
    Granted,
    Removed,
    AvatarSet,
    InputPressed,
    InputReleased,
};

} // namespace rocks::abilities_fixture

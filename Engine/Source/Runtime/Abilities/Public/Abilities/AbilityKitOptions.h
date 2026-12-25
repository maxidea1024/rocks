#pragma once

#include <Object/ObjectHandle.h>

namespace rocks {

// AbilityKit을 줄 때 정하는 것이다(Docs/Design/Abilities 11.2.1절).
struct AbilityKitOptions {
    // AbilityKit을 준 물건이다. 예: 무기. 받은 효과와 능력의 원본 물건이 된다.
    ObjectHandle sourceObject{};
};

} // namespace rocks

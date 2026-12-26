#pragma once

#include <Object/ObjectHandle.h>

namespace rocks {

// AbilityKit을 줄 때 정하는 것이다(Docs/Design/Abilities 11.2.1절).
struct AbilityKitOptions {
    // AbilityKit을 준 물건이다. 예: 무기. 받은 효과와 능력의 원본 물건이 된다.
    ObjectHandle sourceObject{};
    // 상태와 함께 저장한다. 불러온 뒤 스스로 다시 주는 쪽(게임 기능의 action 등)은 끈다. 끄면
    // 저장하지 않고, 상태를 복구해도 그대로 남는다(10.3절).
    bool savable = true;
};

} // namespace rocks

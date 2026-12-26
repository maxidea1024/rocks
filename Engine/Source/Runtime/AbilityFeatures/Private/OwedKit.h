#pragma once

#include <Abilities/AbilityKitHandle.h>
#include <Object/ObjectHandle.h>

namespace rocks::detail {

// ActorKitGiver가 거두려 했지만 받은 컴포넌트가 바꿀 수 없는 때라 아직 거두지 못한 AbilityKit이다.
struct OwedKit {
    // 진단에 적는, 받은 Actor다. 이미 사라졌을 수 있다.
    ObjectHandle actor{};
    AbilityKitHandle kit{};
};

} // namespace rocks::detail

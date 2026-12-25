#pragma once

#include <Abilities/AbilityKitHandle.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Object/ObjectHandle.h>

namespace rocks::detail {

// ActorKitGiver가 Actor 하나에 준 것이다.
struct ActorKitGrant {
    explicit ActorKitGrant(Allocator& allocator) noexcept : kits(allocator) {
    }

    // 준 순서다. 거두고 다시 준 것과 가른다.
    uint64 serial = 0;
    // 받은 AbilitySystemComponent다. Pawn이 받을 때 PlayerState의 것일 수 있다.
    ObjectHandle component{};
    // 받은 것이다. 받은 순서다.
    Array<AbilityKitHandle> kits;
    // 다음에 줄, 항목의 AbilityKit이다. 항목의 수와 같으면 다 주었다.
    usize nextKit = 0;
    // 컴포넌트가 스크립트를 다시 읽어 새 객체가 되었다. 새 객체에는 받은 것이 없다.
    bool isLost = false;
};

} // namespace rocks::detail

#pragma once

#include <Abilities/IAbilitySystemOwner.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <World/Actor.h>

namespace rocks::abilities_fixture {

// 다른 곳에 있는 능력 컴포넌트를 가리키는 Actor다(Docs/Design/Abilities 2.7절).
ROCKS_CLASS()
class ROCKS_ABILITIESTESTFIXTURES_API TestAbilityOwnerActor final : public Actor,
                                                                    public IAbilitySystemOwner {
    ROCKS_GENERATED_BODY()

public:
    explicit TestAbilityOwnerActor(Allocator& allocator) noexcept : Actor(allocator) {
    }

    ObjectHandle AbilitySystemHandle() const noexcept override {
        return abilities;
    }

    ROCKS_NATIVE() ObjectHandle abilities;
};

} // namespace rocks::abilities_fixture

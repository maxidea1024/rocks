#pragma once

#include <Abilities/AbilityKit.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/ClassRef.h>
#include <Object/SoftObjectRef.h>

namespace rocks {

class Actor;

// GameFeatureActionAddAbilities의 항목 하나다(Lyra FGameFeatureAbilitiesEntry —
// Docs/Design/Abilities 11.2.2절).
ROCKS_STRUCT()
struct GameFeatureAbilityEntry {
    ROCKS_GENERATED_BODY()

    explicit GameFeatureAbilityEntry(Allocator& allocator) noexcept : kits(allocator) {
    }

    // 받을 Actor의 클래스다(파생 포함). 확장을 받겠다고 알린 Actor만 받는다.
    ROCKS_PROPERTY(Edit, Category = "Abilities") ClassRef<Actor> actorClass;
    // 줄 AbilityKit이다. 적은 순서로 준다. 기능을 켜기 전에 메모리에 올린다.
    ROCKS_PROPERTY(Edit, Category = "Abilities", AssetBundles = "Client,Server")
    Array<SoftObjectRef<AbilityKit>> kits;
};

} // namespace rocks

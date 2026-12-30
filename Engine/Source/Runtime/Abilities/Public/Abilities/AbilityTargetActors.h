#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <World/Actor.h>

namespace rocks {

// AbilityTargetData의 항목이다. 맞은 자리 없이 고른 Actor들이다(UE
// FGameplayAbilityTargetData_ActorArray — Docs/Design/Abilities 7.3절).
ROCKS_STRUCT()
struct AbilityTargetActors {
    ROCKS_GENERATED_BODY()

    explicit AbilityTargetActors(Allocator& allocator) noexcept : actors(allocator) {
    }

    // 사라진 Actor가 있을 수 있다.
    ROCKS_PROPERTY() Array<WeakObjectRef<Actor>> actors;
    // 고르기 시작한 곳이다(cm). 폭발의 가운데가 그렇다.
    ROCKS_PROPERTY() Optional<Vec3d> origin;
};

} // namespace rocks

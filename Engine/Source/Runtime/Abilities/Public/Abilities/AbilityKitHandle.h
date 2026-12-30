#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRefs.h>

namespace rocks {

// 받은 AbilityKit 하나를 가리킨다(Lyra FLyraAbilitySet_GrantedHandles — Docs/Design/Abilities
// 11.2.1절). 번호는 다시 쓰지 않으므로 뺀 뒤의 handle은 아무것도 가리키지 않는다. 살아 있는지는
// AbilitySystemComponent::HasKit으로 본다. Sparks에는 멤버가 보이지 않는다.
ROCKS_STRUCT(ScriptType)
struct AbilityKitHandle {
    ROCKS_GENERATED_BODY()

    AbilityKitHandle() noexcept = default;

    AbilityKitHandle(ObjectHandle owner, uint64 number) noexcept
        : component(owner), serial(number) {
    }

    friend bool operator==(const AbilityKitHandle& left, const AbilityKitHandle& right) noexcept {
        return left.serial == right.serial && left.Component() == right.Component();
    }

    // 한 번도 정하지 않은 handle이다.
    bool IsNull() const noexcept {
        return serial == 0;
    }

    // AbilityKit을 받은 AbilitySystemComponent다.
    ObjectHandle Component() const noexcept {
        return component.Handle();
    }

    ROCKS_PROPERTY(Transient) WeakObjectRef<Object> component;
    ROCKS_PROPERTY(Transient) uint64 serial = 0;
};

} // namespace rocks

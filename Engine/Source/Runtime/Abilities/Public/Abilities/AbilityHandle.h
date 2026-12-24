#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRefs.h>

namespace rocks {

// 받은 능력 하나를 가리킨다(UE FGameplayAbilitySpecHandle — Docs/Design/Abilities 6.3절). 번호는
// 다시 쓰지 않으므로 뺀 능력의 handle은 아무것도 가리키지 않는다. 살아 있는지는
// AbilitySystemComponent::HasAbility로 본다. Sparks에는 멤버가 보이지 않는다.
ROCKS_STRUCT(ScriptType)
struct AbilityHandle {
    ROCKS_GENERATED_BODY()

    AbilityHandle() noexcept = default;

    AbilityHandle(ObjectHandle owner, uint64 number) noexcept : component(owner), serial(number) {
    }

    friend bool operator==(const AbilityHandle& left, const AbilityHandle& right) noexcept {
        return left.serial == right.serial && left.Component() == right.Component();
    }

    // 한 번도 정하지 않은 handle이다.
    bool IsNull() const noexcept {
        return serial == 0;
    }

    // 능력을 받은 AbilitySystemComponent다.
    ObjectHandle Component() const noexcept {
        return component.Handle();
    }

    ROCKS_PROPERTY(Transient) WeakObjectRef<Object> component;
    ROCKS_PROPERTY(Transient) uint64 serial = 0;
};

} // namespace rocks

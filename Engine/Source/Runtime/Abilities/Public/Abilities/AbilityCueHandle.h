#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRefs.h>

namespace rocks {

// AbilitySystemComponent::AddCue로 켠 신호 하나를 가리킨다. 번호는 다시 쓰지 않는다. Sparks에는
// 멤버가 보이지 않는다.
ROCKS_STRUCT(ScriptType)
struct AbilityCueHandle {
    ROCKS_GENERATED_BODY()

    AbilityCueHandle() noexcept = default;

    AbilityCueHandle(ObjectHandle owner, uint64 number) noexcept
        : component(owner), serial(number) {
    }

    friend bool operator==(const AbilityCueHandle& left, const AbilityCueHandle& right) noexcept {
        return left.serial == right.serial && left.Component() == right.Component();
    }

    // 한 번도 정하지 않은 handle이다.
    bool IsNull() const noexcept {
        return serial == 0;
    }

    // 신호를 켠 AbilitySystemComponent다.
    ObjectHandle Component() const noexcept {
        return component.Handle();
    }

    ROCKS_PROPERTY(Transient) WeakObjectRef<Object> component;
    ROCKS_PROPERTY(Transient) uint64 serial = 0;
};

} // namespace rocks

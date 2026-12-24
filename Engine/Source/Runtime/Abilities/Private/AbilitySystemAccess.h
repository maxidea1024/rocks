#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class AbilitySystemComponent;
class World;

namespace detail {

class AbilitySystemState;

// 시험과 이 모듈의 안쪽 코드가 컴포넌트의 상태에 닿는 길이다.
struct ROCKS_ABILITIES_API AbilitySystemAccess {
    // 등록되지 않은 컴포넌트면 null이다.
    static AbilitySystemState* State(AbilitySystemComponent& component) noexcept;

    // component가 가리키는 AbilitySystemComponent의 상태다. 사라졌거나 등록되지 않았으면 null이다.
    static SharedPtr<AbilitySystemState> StateOf(World& world, ObjectHandle component) noexcept;
};

} // namespace detail
} // namespace rocks

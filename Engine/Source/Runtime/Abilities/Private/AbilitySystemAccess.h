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

    // 없어지는 중이면 참이다. 파괴는 프레임 끝에 끝나므로 등록은 그때까지 남아 있다.
    static bool IsLeaving(const AbilitySystemComponent& component) noexcept;
};

} // namespace detail
} // namespace rocks

#pragma once

#include <Gameplay/Character.h>
#include <Gameplay/Components/CharacterMovementComponent.h>
#include <World/World.h>

// CharacterMovementComponent 구현 파일들이 함께 쓰는 도우미다(Docs/Design/EngineRuntime 35장).
namespace rocks::character_movement {

// 소유 Character에 function을 부른다(소유가 없거나 빌리지 못하면 fallback).
template <class Result, class Function>
Result WithCharacter(World& world, ObjectHandle character, Result fallback,
                     Function&& function) noexcept {
    if (character.IsNull()) {
        return fallback;
    }

    auto called = world.With<Character>(character, static_cast<Function&&>(function));
    return called ? called.Value() : fallback;
}

// 소유 Character에 반환 값 없는 function을 부른다.
template <class Function>
void CallCharacter(World& world, ObjectHandle character, Function&& function) noexcept {
    if (!character.IsNull()) {
        (void)world.With<Character>(character, static_cast<Function&&>(function));
    }
}

} // namespace rocks::character_movement

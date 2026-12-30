#pragma once

#include <Abilities/MovementModeChange.h>
#include <Base/InitializerList.h>
#include <Core/Optional.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

namespace detail {

// character의 CharacterMovementComponent다. Character가 아니거나 없으면 null이다.
ObjectHandle CharacterMovementOf(World& world, ObjectHandle character) noexcept;

// movement를 mode로 바꾼다. onlyFrom이 있으면 지금 그 모드일 때만 바꾼다. 게임 코드를 부른다.
void ChangeMovementMode(World& world, ObjectHandle movement, MovementMode mode,
                        const Optional<MovementMode>& onlyFrom = {}) noexcept;

// movement의 지금 모드를 now에 담은 값이다. 사라졌으면 비었다.
Optional<MovementModeChange> CurrentMovementMode(World& world, ObjectHandle movement) noexcept;

} // namespace detail

} // namespace rocks

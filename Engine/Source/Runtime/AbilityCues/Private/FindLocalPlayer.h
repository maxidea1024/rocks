#pragma once

#include <Object/ObjectHandle.h>

namespace rocks {

class World;

namespace detail {

// 이 컴퓨터의 플레이어 가운데 actor를 조종하는 이의 PlayerController다. 없으면 null이다. actor
// 자신, Pawn, 그것을 일으킨 Pawn, PlayerState의 차례로 찾는다(UE GameplayCueNotifyTypes.cpp
// FindPlayerControllerFromActor — Docs/Design/Abilities 8.4절).
ObjectHandle FindLocalPlayer(World& world, ObjectHandle actor) noexcept;

} // namespace detail
} // namespace rocks

#pragma once

#include <Object/ObjectHandle.h>

namespace rocks {

class World;

// object의 능력 컴포넌트다(UE GetAbilitySystemComponentFromActor — Docs/Design/Abilities 2.7절).
// 차례로 본다:
// 1. object가 IAbilitySystemOwner면 그 답이다. null이면 더 찾지 않는다. 컴포넌트를 직접 주면 그
//    컴포넌트다.
// 2. object가 Actor면 거기 붙은 AbilitySystemComponent다.
// 3. object가 Pawn이면 그 PlayerState에서 1과 2를 다시 본다.
// 없으면 null이다. 파괴됐거나 곧 파괴될 객체와 컴포넌트는 없는 것으로 본다.
//
// 사용 예:
//   const ObjectHandle abilities = FindAbilitySystem(world, hitActor);
//   if (abilities.IsNull()) { return; }
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_ABILITIES_API ObjectHandle FindAbilitySystem(World& world, ObjectHandle object) noexcept;

} // namespace rocks

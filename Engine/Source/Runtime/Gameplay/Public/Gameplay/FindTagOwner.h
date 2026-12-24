#pragma once

#include <Object/ObjectHandle.h>

namespace rocks {

class World;

// object의 태그를 가진 객체다(Docs/Design/Abilities 2.7절). 답은 tags::ITagOwner를 구현한 객체다.
// 차례로 본다:
// 1. object 자신.
// 2. object가 Actor면 거기 붙은 컴포넌트.
// 3. object가 Pawn이면 그 PlayerState와 거기 붙은 컴포넌트. 플레이어의 태그는 Pawn이 바뀌어도
//    남도록 PlayerState에 있을 수 있다.
// 없으면 null이다. 파괴된 객체도 null이다.
//
// 사용 예:
//   auto borrow = world.Resolve<Object>(FindTagOwner(world, actor));
//   if (borrow) {
//       const auto owner = ObjectCast<tags::ITagOwner>(borrow.Value());
//       ...
//   }
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_GAMEPLAY_API ObjectHandle FindTagOwner(World& world, ObjectHandle object) noexcept;

} // namespace rocks

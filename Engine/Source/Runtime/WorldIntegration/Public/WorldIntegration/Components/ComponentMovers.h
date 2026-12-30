#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

// 컴포넌트의 자리를 읽는 쪽이 그것을 옮기는 쪽보다 뒤에 Tick하려고 쓰는
// 함수들이다(Docs/Design/ControlRig 12.2절, MotionWarping 2.2절). World의 게임 스레드에서 부른다.

// scene을 옮길 수 있는 컴포넌트를 out 뒤에 덧붙인다: scene을 갱신 대상으로 갖는 이동 컴포넌트와,
// scene이 root이고 Actor가 root motion을 스스로 가져가지 않으면(또는 그런 이동 컴포넌트가 없으면)
// 스켈레탈 메시다. 부착 부모의 것은 부르는 쪽이 부모마다 부른다. Actor의 OnTick이 옮기는 것은 알 수
// 없다. 오류: 할당 실패. 그때 out에는 일부만 있을 수 있다.
//
// 사용 예:
//   for (ObjectHandle at = target; !at.IsNull(); at = ParentOf(world, at)) {
//       if (auto found = CollectComponentMovers(world, at, movers); !found) { return found; }
//   }
//
//   for (const ObjectHandle mover : movers) {
//       if (CanTickBefore(world, mover, reader)) {
//           (void)world.AddTickPrerequisite({reader}, {mover}, TickEdgeSource::Target);
//       }
//   }
ROCKS_WORLDINTEGRATION_API Result<void> CollectComponentMovers(World& world, ObjectHandle scene,
                                                               Array<ObjectHandle>& out) noexcept;

// before의 OnTick이 after의 OnTick보다 먼저 돌게 순서를 걸 만한지다. 둘 가운데 하나라도 Tick하지
// 않거나 before가 더 늦은 단계에 있으면 거짓이다. 뒤의 것을 걸면 after가 그 단계로 밀린다. Actor와
// Component 어느 쪽이든 된다.
ROCKS_WORLDINTEGRATION_API bool CanTickBefore(World& world, ObjectHandle before,
                                              ObjectHandle after) noexcept;

} // namespace rocks

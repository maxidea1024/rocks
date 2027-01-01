#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 게임 중에 만드는 Actor의 자리가 막혔을 때 할 일이다(Docs/Design/PhysicsModule 5.7절 — UE
// ESpawnActorCollisionHandlingMethod). 막혔다는 것은 루트와 그 아래의 충돌체가 막는 것과 겹친다는
// 뜻이다.
//
// 사용 예:
//   SpawnParams params = SpawnParams::At(muzzle);
//   params.spawnCollision = SpawnCollisionMethod::AdjustOrFail;
//   auto crate = world.SpawnActor<Crate>(params);
//   if (!crate && crate.Error() == ErrorCode::NotFound) { ... }   // 놓을 자리가 없다
ROCKS_ENUM(ScriptType)
enum class SpawnCollisionMethod : uint8 {
    // 정하지 않는다. Spawn 인자면 Actor의 값을 따르고, Actor의 값이면 AlwaysSpawn과 같다.
    Default,
    // 검사하지 않고 그 자리에 만든다.
    AlwaysSpawn,
    // 가까운 빈자리로 옮긴다. 없으면 그 자리에 만든다.
    AdjustOrSpawn,
    // 가까운 빈자리로 옮긴다. 없으면 만들지 않는다.
    AdjustOrFail,
    // 만들지 않는다.
    FailIfBlocked
};

} // namespace rocks

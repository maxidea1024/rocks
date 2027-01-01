#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Foliage/FoliageAllocator.h>
#include <FoliageTools/Spawn/FoliageSpawnBlocker.h>
#include <FoliageTools/Spawn/FoliageSpawnBox.h>
#include <FoliageTools/Surface/FoliageSurfaceFilter.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

// 심을 볼륨(FoliageVolume) 하나와 그것을 막는 볼륨들의 값이다(Docs/Design/Foliage 13.7절). 단추를
// 누른 때의 사본이라, 뿌리는 동안 볼륨을 옮기거나 고쳐도 바뀌지 않는다.
//
// 사용 예:
//   auto volume = FoliageSpawnVolume::Read(world, actor);
//   auto spots = JoinFoliageTiles(tiles, volume.Value().box.Area(), cancel);
//
// 스레드: Read는 World의 게임 스레드 전용이다. 만든 뒤에는 아무 스레드에서나 읽는다.
struct ROCKS_FOLIAGETOOLS_API FoliageSpawnVolume {
    // actor는 FoliageVolume이다. 대상을 정한 막는 볼륨이 그 대상을 찾지 못하면 Warning을 남기고
    // 아무것도 막지 않는다. 오류: 볼륨이 아님(World::With의 오류), 할당 실패.
    static Result<FoliageSpawnVolume> Read(World& world, ObjectHandle actor) noexcept;

    ObjectHandle actor;
    // 볼륨의 엔티티 번호다.
    Guid entity;
    FoliageSpawnBox box;
    FoliageSurfaceFilter filter;
    Array<FoliageSpawnBlocker> blockers{FoliageAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

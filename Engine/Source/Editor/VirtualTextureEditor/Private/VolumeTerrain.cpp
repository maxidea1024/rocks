// 볼륨을 맞출 지형을 찾는 일(Docs/Design/VirtualTexture 9.1.1절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "ComponentMeasure.h"
#include "VolumeTerrain.h"

#include <Object/NativeClass.h>
#include <Object/ObjectAccessContext.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Actors/TerrainProxy.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <World/World.h>

namespace rocks::editor {

Result<Optional<VolumeTerrain>> FindVolumeTerrain(World& world, ObjectHandle actor) noexcept {
    using FoundResult = Result<Optional<VolumeTerrain>>;
    ObjectAccessScope scope(world.Access());
    auto isTerrain = IsWorldObjectOf(world, actor, ObjectTypeIdOf<TerrainProxy>());
    if (!isTerrain) {
        return FoundResult::Failure(isTerrain.Error());
    }

    auto* subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    if (!isTerrain.Value() || subsystem == nullptr) {
        return FoundResult::Success(Optional<VolumeTerrain>());
    }

    auto guid = world.With<TerrainProxy>(actor, [](TerrainProxy& proxy) noexcept {
        return Result<Guid>::Success(proxy.terrainGuid);
    });
    if (!guid) {
        return FoundResult::Failure(guid.Error());
    }

    const TerrainInfo* info = subsystem->FindInfo(guid.Value());
    const Optional<Transform> frame = subsystem->TerrainToWorld(guid.Value());
    IntVec2 first;
    IntVec2 last;
    if (info == nullptr || !frame || !info->ComponentBounds(first, last)) {
        return FoundResult::Success(Optional<VolumeTerrain>());
    }

    VolumeTerrain terrain;
    terrain.guid = guid.Value();
    terrain.frame = *frame;
    terrain.firstVertex =
        IntVec2(first.x * info->ComponentSizeQuads(), first.y * info->ComponentSizeQuads());
    terrain.quadCount = IntVec2((last.x - first.x + 1) * info->ComponentSizeQuads(),
                                (last.y - first.y + 1) * info->ComponentSizeQuads());
    return FoundResult::Success(Optional<VolumeTerrain>(terrain));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA

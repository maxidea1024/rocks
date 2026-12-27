// 편집할 수 있는 지형들(Docs/Design/Terrain 7.9.6절).
#include "TerrainEditChoice.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Move.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Actors/TerrainProxy.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <World/World.h>

namespace rocks {

Result<void> CollectTerrainChoices(World& world, Array<TerrainEditChoice>& out) noexcept {
    out.Clear();
    const TerrainWorldSubsystem* subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    const usize count = subsystem != nullptr ? subsystem->InfoCount() : 0;
    for (usize index = 0; index < count; ++index) {
        const TerrainInfo& info = subsystem->InfoAt(index);
        TerrainEditChoice choice;
        choice.terrainGuid = info.TerrainGuid();
        const ObjectHandle actor = !info.Owner().IsNull()   ? info.Owner()
                                   : info.RegionCount() > 0 ? info.RegionAt(0)
                                                            : ObjectHandle{};
        // 사라지는 중인 Actor면 label이 비어 있다.
        auto copied = Result<void>::Success();
        (void)world.With<TerrainProxy>(actor, [&](TerrainProxy& proxy) noexcept {
            copied = choice.label.TryAssign(proxy.Label());
            return true;
        });
        if (copied) {
            copied = out.TryPushBack(Move(choice));
        }

        if (!copied) {
            return copied;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

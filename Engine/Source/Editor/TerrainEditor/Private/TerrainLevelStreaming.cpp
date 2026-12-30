// 레벨이 월드 스트리밍을 켰는지(Docs/Design/Terrain 9.8.5절).
#include "TerrainLevelStreaming.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <World/World.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>

namespace rocks {

bool IsStreamingTerrainLevel(World& world, ObjectHandle level) noexcept {
    bool isStreaming = false;
    (void)world.With<WorldSettings>(
        world.LevelWorldSettings(level),
        [&](const WorldSettings& settings) noexcept { isStreaming = settings.streaming.enabled; });
    return isStreaming;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

#include "TerrainLevelCookTestSupport.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <AssetCooker/AssetCooker.module.generated.h>

namespace rocks::test::terrain_level_cook {

bool LevelRegisterTypes(AssetEnv& env) noexcept {
    return env.Ready() && RegisterWorldTypes(env.modules).IsOk() &&
           RegisterLevelAssetsTypes(env.modules).IsOk() &&
           RegisterTerrainTypes(env.modules).IsOk() &&
           generated::AssetCooker::RegisterModuleTypes(env.modules).IsOk();
}

} // namespace rocks::test::terrain_level_cook

#endif // ROCKS_WITH_EDITOR_DATA

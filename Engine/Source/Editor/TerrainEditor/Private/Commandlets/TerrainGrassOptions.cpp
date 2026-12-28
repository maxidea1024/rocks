// terrain-grass의 인자(Docs/Design/Terrain 6.8.2절 "명령 terrain-grass").
#include "TerrainGrassOptions.h"

#include "TerrainCommandOptions.h"

namespace rocks {

Result<Optional<TerrainCommandUsage>> TerrainGrassOptions::Read(Span<const StringView> args,
                                                                TerrainGrassOptions& out) noexcept {
    TerrainCommandOption options[] = {{.name = "--level", .value = &out.level, .isRequired = true},
                                      {.name = "--rebuild", .flag = &out.isRebuild}};
    return ReadTerrainCommandOptions(args, Span<TerrainCommandOption>(options));
}

} // namespace rocks

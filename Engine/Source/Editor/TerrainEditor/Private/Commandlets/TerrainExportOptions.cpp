// terrain-export의 인자(Docs/Design/Terrain 8.9.8절 명령줄).
#include "TerrainExportOptions.h"

#include "TerrainCommandOptions.h"

namespace rocks {

namespace {

constexpr StringView ExportOptionMerged("--merged");

} // namespace

Optional<TerrainCommandUsage> TerrainExportOptions::Read(Span<const StringView> args,
                                                         TerrainExportOptions& out) noexcept {
    TerrainCommandOption options[] = {{.name = "--level", .value = &out.level, .isRequired = true},
                                      {.name = "--file", .value = &out.file, .isRequired = true},
                                      {.name = "--terrain", .value = &out.terrain},
                                      {.name = "--layer", .value = &out.layer},
                                      {.name = ExportOptionMerged, .flag = &out.isMerged}};
    if (const auto wrong = ReadTerrainCommandOptions(args, Span<TerrainCommandOption>(options))) {
        return wrong;
    }

    return out.isMerged && !out.layer.IsEmpty()
               ? Optional<TerrainCommandUsage>(TerrainCommandUsage{
                     .reason = "cannot be used with --layer", .argument = ExportOptionMerged})
               : Optional<TerrainCommandUsage>();
}

} // namespace rocks

// terrain-export의 인자(Docs/Design/Terrain 8.9.8절 명령줄).
#include "TerrainExportOptions.h"

#include "TerrainCommandOptions.h"

#include <Core/Move.h>

namespace rocks {

namespace {

constexpr StringView ExportOptionFile("--file");
constexpr StringView ExportOptionMerged("--merged");
constexpr StringView ExportOptionFlipY("--flip-y");

} // namespace

Result<Optional<TerrainCommandUsage>>
TerrainExportOptions::Read(Span<const StringView> args, TerrainExportOptions& out) noexcept {
    using Read = Result<Optional<TerrainCommandUsage>>;
    TerrainCommandOption options[] = {{.name = "--level", .value = &out.level, .isRequired = true},
                                      {.name = ExportOptionFile, .value = &out.file},
                                      {.name = "--weight", .pairs = &out.weights},
                                      {.name = "--terrain", .value = &out.terrain},
                                      {.name = "--layer", .value = &out.layer},
                                      {.name = ExportOptionMerged, .flag = &out.isMerged},
                                      {.name = "--per-region", .flag = &out.isPerRegion},
                                      {.name = ExportOptionFlipY, .flag = &out.flipY}};
    auto read = ReadTerrainCommandOptions(args, Span<TerrainCommandOption>(options));
    if (!read || read.Value()) {
        return read;
    }

    if (out.file.IsEmpty() && out.weights.IsEmpty()) {
        return Read::Success(
            TerrainCommandUsage{.reason = "missing argument", .argument = ExportOptionFile});
    }

    if (out.flipY && !out.isPerRegion) {
        return Read::Success(TerrainCommandUsage{.reason = "is only used with --per-region",
                                                 .argument = ExportOptionFlipY});
    }

    return out.isMerged && !out.layer.IsEmpty()
               ? Read::Success(TerrainCommandUsage{.reason = "cannot be used with --layer",
                                                   .argument = ExportOptionMerged})
               : Move(read);
}

} // namespace rocks

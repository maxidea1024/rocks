// terrain-import의 인자(Docs/Design/Terrain 8.9.8절 명령줄).
#include "TerrainImportOptions.h"

#include "TerrainCommandOptions.h"

#include <Core/Text/NumberText.h>
#include <TerrainEditor/Tools/TerrainToolSettings.h>

namespace rocks {

namespace {

constexpr StringView ImportOptionType("--type");
constexpr StringView ImportOptionPosition("--position");

struct ImportTypeName {
    StringView name;
    TerrainImportTransform transform;
};

constexpr ImportTypeName ImportTypeNames[] = {
    {.name = "original", .transform = TerrainImportTransform::Original},
    {.name = "expand", .transform = TerrainImportTransform::Expand},
    {.name = "resample", .transform = TerrainImportTransform::Resample},
    {.name = "subregion", .transform = TerrainImportTransform::Subregion}};

bool ParseImportType(StringView text, TerrainImportTransform& out) noexcept {
    for (const ImportTypeName& type : ImportTypeNames) {
        if (type.name == text) {
            out = type.transform;
            return true;
        }
    }

    return false;
}

// "X,Y"다. 두 값은 부호 있는 정수이고 편집기의 도구와 같은 범위다.
bool ParseImportPosition(StringView text, IntVec2& out) noexcept {
    StringView left;
    StringView right;
    if (!text.Split(",", left, right)) {
        return false;
    }

    const auto x = TryParseInt32(left);
    const auto y = TryParseInt32(right);
    if (!x || !y) {
        return false;
    }

    constexpr int32 Max = TerrainToolSettings::MaxImportOffset;
    out = IntVec2(x.Value(), y.Value());
    return out.x >= -Max && out.x <= Max && out.y >= -Max && out.y <= Max;
}

} // namespace

Optional<TerrainCommandUsage> TerrainImportOptions::Read(Span<const StringView> args,
                                                         TerrainImportOptions& out) noexcept {
    StringView type;
    StringView position;
    TerrainCommandOption options[] = {{.name = "--level", .value = &out.level, .isRequired = true},
                                      {.name = "--file", .value = &out.file, .isRequired = true},
                                      {.name = "--terrain", .value = &out.terrain},
                                      {.name = "--layer", .value = &out.layer},
                                      {.name = ImportOptionType, .value = &type},
                                      {.name = ImportOptionPosition, .value = &position},
                                      {.name = "--flip-y", .flag = &out.flipY}};
    if (const auto wrong = ReadTerrainCommandOptions(args, Span<TerrainCommandOption>(options))) {
        return wrong;
    }

    if (!type.IsEmpty() && !ParseImportType(type, out.placement.transform)) {
        return TerrainCommandUsage{.reason = "must be original, expand, resample or subregion",
                                   .argument = ImportOptionType};
    }

    if (position.IsEmpty()) {
        return {};
    }

    if (!ParseImportPosition(position, out.placement.position)) {
        return TerrainCommandUsage{.reason = "must be two whole numbers within 1048576 such as 0,0",
                                   .argument = ImportOptionPosition};
    }

    return out.placement.transform == TerrainImportTransform::Resample
               ? Optional<TerrainCommandUsage>(TerrainCommandUsage{
                     .reason = "is not used by --type=resample", .argument = ImportOptionPosition})
               : Optional<TerrainCommandUsage>();
}

} // namespace rocks

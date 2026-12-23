// terrain-import의 인자(Docs/Design/Terrain 8.9.8절 명령줄).
#include "TerrainImportOptions.h"

#include "TerrainCommandOptions.h"

#include <Core/Move.h>
#include <Core/Text/NumberText.h>
#include <TerrainEditor/Tools/TerrainToolSettings.h>

namespace rocks {

namespace {

constexpr StringView ImportOptionFile("--file");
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

Result<Optional<TerrainCommandUsage>>
TerrainImportOptions::Read(Span<const StringView> args, TerrainImportOptions& out) noexcept {
    using Read = Result<Optional<TerrainCommandUsage>>;
    const auto refuse = [](StringView reason, StringView argument) noexcept {
        return Read::Success(TerrainCommandUsage{.reason = reason, .argument = argument});
    };
    StringView type;
    StringView position;
    TerrainCommandOption options[] = {{.name = "--level", .value = &out.level, .isRequired = true},
                                      {.name = ImportOptionFile, .value = &out.file},
                                      {.name = "--weight", .pairs = &out.weights},
                                      {.name = "--terrain", .value = &out.terrain},
                                      {.name = "--layer", .value = &out.layer},
                                      {.name = ImportOptionType, .value = &type},
                                      {.name = ImportOptionPosition, .value = &position},
                                      {.name = "--flip-y", .flag = &out.flipY}};
    auto read = ReadTerrainCommandOptions(args, Span<TerrainCommandOption>(options));
    if (!read || read.Value()) {
        return read;
    }

    if (out.file.IsEmpty() && out.weights.IsEmpty()) {
        return refuse("missing argument", ImportOptionFile);
    }

    if (!type.IsEmpty() && !ParseImportType(type, out.placement.transform)) {
        return refuse("must be original, expand, resample or subregion", ImportOptionType);
    }

    if (position.IsEmpty()) {
        return read;
    }

    if (!ParseImportPosition(position, out.placement.position)) {
        return refuse("must be two whole numbers within 1048576 such as 0,0", ImportOptionPosition);
    }

    return out.placement.transform == TerrainImportTransform::Resample
               ? refuse("is not used by --type=resample", ImportOptionPosition)
               : Move(read);
}

} // namespace rocks

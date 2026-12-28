// 지형 Polyte 메시의 레시피 글(Docs/Design/Terrain 16.3절).
#include <Terrain/Polyte/TerrainPolyteGroup.h>
#include <Terrain/Polyte/TerrainPolyteRecipe.h>

#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Text/NumberText.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringSplit.h>

namespace rocks {

namespace {

constexpr StringView PolyteRecipePartSeparator = "|";
constexpr StringView PolyteRecipeValueSeparator = ",";
constexpr StringView PolyteRecipeNoSkirt = "-";

// 글의 네 부분과 그 안의 자리다.
constexpr usize PolyteRecipeParts = 4;
constexpr usize PolyteRecipeCellValues = 2;
constexpr usize PolyteRecipeSettingValues = 5;

Result<void> SplitPolyteRecipe(StringView text, StringView separator, usize expected,
                               Array<StringView>& out) noexcept {
    SplitOptions options;
    options.cullEmpty = false;
    auto count = TrySplitIntoArray(text, separator, out, options);
    if (!count) {
        return Result<void>::Failure(count.Error());
    }

    return count.Value() == expected ? Result<void>::Success()
                                     : Result<void>::Failure(ErrorCode::InvalidArgument);
}

// 수 하나를 읽는다. 범위를 넘은 수도 틀린 글이다.
bool ReadPolyteInt(StringView text, int32& out) noexcept {
    auto value = TryParseInt32(text);
    if (value) {
        out = value.Value();
    }

    return value.IsOk();
}

bool ReadPolyteFloat(StringView text, float& out) noexcept {
    auto value = TryParseFloat(text);
    if (value) {
        out = value.Value();
    }

    return value.IsOk();
}

bool ReadPolyteSettings(Span<const StringView> values, TerrainPolyteSettings& out) noexcept {
    out.hasSkirt = values[4] != PolyteRecipeNoSkirt;
    return ReadPolyteInt(values[0], out.numSubsections) && ReadPolyteInt(values[1], out.lodIndex) &&
           ReadPolyteInt(values[2], out.positionPrecision) &&
           ReadPolyteFloat(values[3], out.maxEdgeLengthFactor) &&
           (!out.hasSkirt || ReadPolyteFloat(values[4], out.skirtDepth));
}

} // namespace

TerrainPolyteRecipe TerrainPolyteRecipe::Of(const Guid& terrainGuid,
                                            const TerrainPolyteGroup& group) noexcept {
    TerrainPolyteRecipe recipe;
    recipe.terrainGuid = terrainGuid;
    recipe.firstCell = group.firstCell;
    recipe.settings = group.settings;
    recipe.contentHash = group.contentHash;
    return recipe;
}

Result<void> TerrainPolyteRecipe::Encode(Allocator& allocator, String& out) const noexcept {
    if (terrainGuid == Guid{}) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto valid = TerrainPolyteSettings::Validate(settings); !valid) {
        return valid;
    }

    char hash[ContentHash::HexBytes + 1];
    contentHash.ToHex(hash);
    StringBuilder<> text(allocator);
    text.AppendFormat("{}|{},{}|{},{},{},{},", terrainGuid, firstCell.x, firstCell.y,
                      settings.numSubsections, settings.lodIndex, settings.positionPrecision,
                      settings.maxEdgeLengthFactor);
    if (settings.hasSkirt) {
        text << settings.skirtDepth;
    } else {
        text << PolyteRecipeNoSkirt;
    }

    text << PolyteRecipePartSeparator << StringView(hash, ContentHash::HexBytes);
    if (auto status = text.Status(); !status) {
        return status;
    }

    return out.TryAssign(text.View());
}

Result<TerrainPolyteRecipe> TerrainPolyteRecipe::Parse(Allocator& allocator,
                                                       StringView text) noexcept {
    using ParseResult = Result<TerrainPolyteRecipe>;
    Array<StringView> parts(allocator);
    Array<StringView> cell(allocator);
    Array<StringView> values(allocator);
    if (auto split = SplitPolyteRecipe(text, PolyteRecipePartSeparator, PolyteRecipeParts, parts);
        !split) {
        return ParseResult::Failure(split.Error());
    }

    if (auto split =
            SplitPolyteRecipe(parts[1], PolyteRecipeValueSeparator, PolyteRecipeCellValues, cell);
        !split) {
        return ParseResult::Failure(split.Error());
    }

    if (auto split = SplitPolyteRecipe(parts[2], PolyteRecipeValueSeparator,
                                       PolyteRecipeSettingValues, values);
        !split) {
        return ParseResult::Failure(split.Error());
    }

    TerrainPolyteRecipe recipe;
    auto guid = TryParseGuid(parts[0]);
    auto hash = ContentHash::ParseHex(parts[3]);
    if (!guid || !hash || !ReadPolyteInt(cell[0], recipe.firstCell.x) ||
        !ReadPolyteInt(cell[1], recipe.firstCell.y) ||
        !ReadPolyteSettings(values.View(), recipe.settings)) {
        return ParseResult::Failure(ErrorCode::InvalidArgument);
    }

    recipe.terrainGuid = guid.Value();
    recipe.contentHash = hash.Value();
    // 같은 값을 다르게 적은 글("+1", "016", 대문자 해시)은 다른 파생 에셋이 되므로 받지 않는다.
    String again(allocator);
    if (auto encoded = recipe.Encode(allocator, again); !encoded) {
        return ParseResult::Failure(encoded.Error());
    }

    return again.View() == text ? ParseResult::Success(recipe)
                                : ParseResult::Failure(ErrorCode::InvalidArgument);
}

} // namespace rocks

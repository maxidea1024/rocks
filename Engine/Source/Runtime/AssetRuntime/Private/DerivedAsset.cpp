#include <AssetRuntime/AssetTypeHooks.h>
#include <AssetRuntime/DerivedAsset.h>
#include <ContentHashing/DeriveGuid.h>
#include <Core/Text/StringBuilder.h>

// 파생 에셋의 레시피·id·저장 태그 구현이다(Docs/Design/AssetSystem 23.1·23.2절).
namespace rocks {

namespace {

// id 계산의 도메인이다(형식을 바꾸면 판을 올린다).
constexpr StringView DerivedAssetIdDomain = "Rocks.DerivedAsset.v1";
// AssetId 표준 글의 byte 수다.
constexpr usize DerivedAssetIdTextBytes = 36;
// 태그 키·값을 만드는 inline 버퍼다(넘치면 할당한다).
constexpr usize DerivedAssetTagInlineBytes = 256;

bool IsDerivedGeneratorCharacter(char character) noexcept {
    return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') ||
           (character >= '0' && character <= '9');
}

Span<const uint8> DerivedTextBytes(StringView text) noexcept {
    return Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount());
}

} // namespace

bool IsDerivedAssetGeneratorName(StringView name) noexcept {
    if (name.IsEmpty() || name.ByteCount() > MaxDerivedAssetGeneratorBytes) {
        return false;
    }

    for (usize index = 0; index < name.ByteCount(); ++index) {
        if (!IsDerivedGeneratorCharacter(name.Data()[index])) {
            return false;
        }
    }

    return true;
}

Result<void> DerivedAssetRecipe::TryAssign(const DerivedAssetRecipeView& from) noexcept {
    source = from.source;
    if (auto assigned = generator.TryAssign(from.generator); !assigned) {
        return assigned;
    }

    return value.TryAssign(from.value);
}

Result<void> CheckDerivedAssetRecipe(const DerivedAssetRecipeView& recipe) noexcept {
    return IsDerivedAssetGeneratorName(recipe.generator) && !recipe.source.IsNull() &&
                   recipe.value.IsValidUtf8()
               ? Result<void>::Success()
               : Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<AssetId> DerivedAssetId(const DerivedAssetRecipeView& recipe) noexcept {
    if (auto checked = CheckDerivedAssetRecipe(recipe); !checked) {
        return Result<AssetId>::Failure(checked.Error());
    }

    const GuidByteArray source = GuidBytes(recipe.source.value);
    const Span<const uint8> parts[] = {DerivedTextBytes(recipe.generator), source.View(),
                                       DerivedTextBytes(recipe.value)};
    return Result<AssetId>::Success(AssetId{DeriveGuid(DerivedAssetIdDomain, parts)});
}

bool IsDerivedAssetTagKey(StringView key) noexcept {
    return key.StartsWith(DerivedAssetTagPrefix, StringComparison::CaseSensitive);
}

Result<void> WriteDerivedAssetTag(const DerivedAssetRecipeView& recipe, StringBuilderBase& key,
                                  StringBuilderBase& value) noexcept {
    if (auto checked = CheckDerivedAssetRecipe(recipe); !checked) {
        return checked;
    }

    if (auto written = key.TryAppendFormat("{}{}", DerivedAssetTagPrefix, recipe.generator);
        !written) {
        return written;
    }

    return value.TryAppendFormat("{}{}{}", recipe.source, DerivedAssetTagSeparator, recipe.value);
}

Result<bool> ReadDerivedAssetTag(StringView key, StringView value,
                                 DerivedAssetRecipe& out) noexcept {
    if (!IsDerivedAssetTagKey(key)) {
        return Result<bool>::Success(false);
    }

    if (value.ByteCount() <= DerivedAssetIdTextBytes ||
        value.Data()[DerivedAssetIdTextBytes] != DerivedAssetTagSeparator) {
        return Result<bool>::Failure(ErrorCode::CorruptData);
    }

    auto source = AssetId::TryParse(StringView(value.Data(), DerivedAssetIdTextBytes));
    if (!source) {
        return Result<bool>::Failure(ErrorCode::CorruptData);
    }

    constexpr usize ValueBegin = DerivedAssetIdTextBytes + 1;
    const usize prefix = DerivedAssetTagPrefix.ByteCount();
    const DerivedAssetRecipeView recipe{
        StringView(key.Data() + prefix, key.ByteCount() - prefix), source.Value(),
        StringView(value.Data() + ValueBegin, value.ByteCount() - ValueBegin)};
    if (!CheckDerivedAssetRecipe(recipe)) {
        return Result<bool>::Failure(ErrorCode::CorruptData);
    }

    if (auto assigned = out.TryAssign(recipe); !assigned) {
        return Result<bool>::Failure(assigned.Error());
    }

    return Result<bool>::Success(true);
}

Result<void> AssetTagSink::AddDerivedAsset(const DerivedAssetRecipeView& recipe) noexcept {
    Allocator& allocator = tags_.GetAllocator();
    StringBuilder<DerivedAssetTagInlineBytes> key(allocator);
    StringBuilder<DerivedAssetTagInlineBytes> value(allocator);
    const DerivedAssetRecipeView shown{recipe.generator, Shown(recipe.source), recipe.value};
    if (auto written = WriteDerivedAssetTag(shown, key, value); !written) {
        return written;
    }

    return Insert(key.View(), value.View());
}

} // namespace rocks

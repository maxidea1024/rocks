#include "ExchangeImporterCommon.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Terrain/Grass/TerrainGrassType.generated.h>
#include <Terrain/Grass/TerrainGrassType.h>
#include <UnrealExchange/ExchangeGrassTypeSettings.h>
#include <UnrealExchange/UnrealExchangeFormat.h>
#include <UnrealExchange/UnrealExchangeImportOptions.generated.h>
#include <UnrealExchange/UnrealGrassTypeImporter.h>

// 교환 지형 grass 종류 A2f 임포터다(Docs/Design/UnrealExchange 24.2절, 10.6절 5–8번).

namespace rocks {

namespace unreal_grass_type_import {

// 임포터 id·버전이다(24.2절 1번 — 명세에 적은 값).
constexpr Guid ImporterId{0x3f6c1c5e8a274d0bull, 0x9e5371b4d2a8c960ull};
constexpr uint32 ImporterVersion = 2;
constexpr StringView AssetRoles[] = {UnrealExchangeAssetRole};
constexpr StringView BlobRolePrefixes[] = {UnrealExchangeBlobRolePrefix};
// UE가 품질 수준별 필드를 쓰는지다(24.1절 3번).
constexpr StringView UsesQualityLevelsKey = "usesQualityLevels";

// 출력의 TerrainGrassType을 쓰기로 빌려 action을 부른다.
template <typename Action>
Result<void> WithGrassType(AssetImportContext& context, ObjectHandle output,
                           Action&& action) noexcept {
    auto borrowed = context.Registry().ResolveForWrite<TerrainGrassType>(context.Access(), output);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    action(*value.Value());
    return Result<void>::Success();
}

// 범위를 벗어난 첫 variety의 번호다(없으면 variety 수).
usize FirstInvalidVariety(const TerrainGrassType& type) noexcept {
    usize index = 0;
    while (index < type.varieties.Size() && type.varieties[index].ValidateValues()) {
        ++index;
    }

    return index;
}

} // namespace unreal_grass_type_import

UnrealGrassTypeImporter::UnrealGrassTypeImporter() noexcept {
    using namespace unreal_grass_type_import;
    info_.id = ImporterId;
    info_.name = UnrealGrassTypeImporterName;
    info_.version = ImporterVersion;
    info_.outputType = TypeIdOf<TerrainGrassType>();
    info_.roles = Span<const StringView>(AssetRoles);
    info_.rolePrefixes = Span<const StringView>(BlobRolePrefixes);
    info_.tagPrefix = UnrealExchangeTagPrefix;
    info_.optionsType = TypeIdOf<UnrealExchangeImportOptions>();
}

Result<void> UnrealGrassTypeImporter::Import(AssetImportContext& context) noexcept {
    using namespace unreal_grass_type_import;
    Allocator& allocator = context.Registry().ObjectAllocator();
    ExchangeAsset asset(allocator);
    const UnrealExchangeImportOptions* options = nullptr;
    if (auto read = exchange_detail::ReadImportDocument(context, ExchangeClass::LandscapeGrassType,
                                                        asset, options);
        !read) {
        return read;
    }

    // grass 종류 문서는 blob이 없다. 쓰지 않는 blob 원본을 거부하려고 모은다.
    Array<Span<const uint8>> blobs(allocator);
    if (auto collected = exchange_detail::CollectImportBlobs(context, asset, blobs); !collected) {
        return collected;
    }

    const JsonValue usesQualityLevels = asset.data.Find(UsesQualityLevelsKey);
    if (!usesQualityLevels.IsValid() || !usesQualityLevels.IsBool()) {
        return context.Fail(AssetDiagnosticCode::CorruptBundle, ErrorCode::CorruptData);
    }

    auto output = context.Output({}, info_.outputType);
    if (!output) {
        return Result<void>::Failure(output.Error());
    }

    // 재임포트도 새 임포트와 같은 결과가 되게 앞의 값을 지운다.
    if (auto reset = WithGrassType(context, output.Value(),
                                   [](TerrainGrassType& type) noexcept {
                                       type.varieties.Clear();
                                       type.enableDensityScaling = true;
                                   });
        !reset) {
        return reset;
    }

    if (auto applied = exchange_detail::ApplyExchangeSettings(
            context, asset, *options, ExchangeGrassTypeSettingRows(usesQualityLevels.GetBool()),
            output.Value(), allocator);
        !applied) {
        return applied;
    }

    usize invalid = 0;
    bool isValid = false;
    if (auto checked = WithGrassType(context, output.Value(),
                                     [&](TerrainGrassType& type) noexcept {
                                         invalid = FirstInvalidVariety(type);
                                         isValid = invalid == type.varieties.Size();
                                     });
        !checked) {
        return checked;
    }

    if (!isValid) {
        return context.Fail(AssetDiagnosticCode::InvalidSource, ErrorCode::CorruptData, invalid);
    }

    return exchange_detail::AddExchangeTags(context, *options);
}

} // namespace rocks

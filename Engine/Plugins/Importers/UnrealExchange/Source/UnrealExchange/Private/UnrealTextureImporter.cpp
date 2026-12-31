#include "ExchangeImporterCommon.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <UnrealExchange/ExchangeTextureSettings.h>
#include <UnrealExchange/ExchangeTextureSource.h>
#include <UnrealExchange/UnrealExchangeFormat.h>
#include <UnrealExchange/UnrealExchangeImportOptions.generated.h>
#include <UnrealExchange/UnrealExchangeImportOptions.h>
#include <UnrealExchange/UnrealTextureImporter.h>

// 교환 텍스처 A2f 임포터다(Docs/Design/UnrealExchange 4.6절, 10.6절 5–8번).

namespace rocks {

namespace unreal_texture_import {

using exchange_detail::FailImport;

// 임포터 정보 하나다(4.6절 1번 표).
struct ImporterEntry {
    ExchangeClass type;
    StringView name;
    Guid id;
};

constexpr ImporterEntry Importers[] = {
    {ExchangeClass::Texture2D, "unreal_texture_2d",
     Guid{0x337d13db1df44802ull, 0xba4755da35a5b39dull}},
    {ExchangeClass::TextureCube, "unreal_texture_cube",
     Guid{0x93f7e0e111764305ull, 0xa63e6497472c9260ull}},
    {ExchangeClass::Texture2DArray, "unreal_texture_2d_array",
     Guid{0x12ee1fb95e5241a5ull, 0x9405dfe8d9406ca1ull}},
    {ExchangeClass::TextureCubeArray, "unreal_texture_cube_array",
     Guid{0xa49f013e97bc4fe4ull, 0xb46dfb6b0f126a37ull}},
    {ExchangeClass::VolumeTexture, "unreal_volume_texture",
     Guid{0xbabb45b27cbe49c3ull, 0xac8a9bad95195d23ull}},
};

// 임포터 버전이다(4.6절 1번 — 2는 원본 mip 사슬, 개정 33).
constexpr uint32 ImporterVersion = 2;
constexpr StringView AssetRoles[] = {UnrealExchangeAssetRole};
constexpr StringView BlobRolePrefixes[] = {UnrealExchangeBlobRolePrefix};

const ImporterEntry* FindEntry(ExchangeClass type) noexcept {
    for (const ImporterEntry& entry : Importers) {
        if (entry.type == type) {
            return &entry;
        }
    }

    return nullptr;
}

TypeId OutputType(ExchangeClass type) noexcept {
    switch (type) {
    case ExchangeClass::Texture2D:
        return TypeIdOf<Texture2D>();
    case ExchangeClass::TextureCube:
        return TypeIdOf<TextureCube>();
    case ExchangeClass::Texture2DArray:
        return TypeIdOf<Texture2DArray>();
    case ExchangeClass::TextureCubeArray:
        return TypeIdOf<TextureCubeArray>();
    case ExchangeClass::VolumeTexture:
        return TypeIdOf<VolumeTexture>();
    default:
        return TypeId{};
    }
}

// 층 감마와 SRGB·bUseLegacyGamma 설정이 맞는지다(4.6절 4번).
bool GammaMatches(ExchangeGammaSpace gamma, const Texture& texture) noexcept {
    switch (gamma) {
    case ExchangeGammaSpace::Linear:
        return texture.srgb == 0;
    case ExchangeGammaSpace::Pow22:
        return texture.srgb != 0 && texture.useLegacyGamma != 0;
    case ExchangeGammaSpace::Srgb:
        return texture.srgb != 0 && texture.useLegacyGamma == 0;
    }

    return false;
}

// 원본을 쓰고 감마를 대조한다.
Result<void> WriteSource(AssetImportContext& context, ObjectHandle output,
                         ExchangeTextureSource& converted) noexcept {
    const uint32 sizeX = converted.sizeX;
    const uint32 sizeY = converted.sizeY;
    const uint32 slices = converted.numSlices;
    const uint32 mips = converted.numMips;
    auto bulk = context.AddBulk(output, rocks::Move(converted.pixels));
    if (!bulk) {
        return Result<void>::Failure(bulk.Error());
    }

    auto borrowed = context.Registry().ResolveForWrite<Texture>(context.Access(), output);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    Texture& texture = *value.Value();
    texture.source.format = converted.format;
    texture.source.sizeX = sizeX;
    texture.source.sizeY = sizeY;
    texture.source.numSlices = slices;
    texture.source.numMips = mips;
    texture.source.numLayers = 1;
    texture.source.bulk = bulk.Value();
    if (!GammaMatches(converted.gamma, texture)) {
        return context.Warn(AssetDiagnosticCode::GammaMismatch,
                            static_cast<uint64>(converted.gamma));
    }

    return Result<void>::Success();
}

} // namespace unreal_texture_import

StringView UnrealTextureImporterName(ExchangeClass type) noexcept {
    using namespace unreal_texture_import;
    const ImporterEntry* entry = FindEntry(type);
    return entry != nullptr ? entry->name : StringView();
}

UnrealTextureImporter::UnrealTextureImporter(ExchangeClass type) noexcept : type_(type) {
    using namespace unreal_texture_import;
    const ImporterEntry* entry = FindEntry(type);
    if (entry != nullptr) {
        info_.id = entry->id;
        info_.name = entry->name;
    }

    info_.version = ImporterVersion;
    info_.outputType = OutputType(type);
    info_.roles = Span<const StringView>(AssetRoles);
    info_.rolePrefixes = Span<const StringView>(BlobRolePrefixes);
    info_.tagPrefix = UnrealExchangeTagPrefix;
    info_.optionsType = TypeIdOf<UnrealExchangeImportOptions>();
}

Result<void> UnrealTextureImporter::Import(AssetImportContext& context) noexcept {
    using namespace unreal_texture_import;
    Allocator& allocator = context.Registry().ObjectAllocator();

    // 1–3. 문서·클래스·옵션 objectPath.
    ExchangeAsset asset(allocator);
    const UnrealExchangeImportOptions* options = nullptr;
    if (auto read = exchange_detail::ReadImportDocument(context, type_, asset, options); !read) {
        return read;
    }

    // 4·5. blob 원본.
    Array<Span<const uint8>> blobs(allocator);
    if (auto collected = exchange_detail::CollectImportBlobs(context, asset, blobs); !collected) {
        return collected;
    }

    // 원본 변환(4.6절 2번).
    ExchangeTextureSource converted(allocator);
    ExchangeTextureFailure failure;
    if (auto made = ConvertExchangeTextureSource(asset, blobs.View(), converted, failure); !made) {
        return failure.code == AssetDiagnosticCode::None ? Result<void>::Failure(made.Error())
                                                         : context.Fail(failure.code, made.Error());
    }

    auto output = context.Output({}, info_.outputType);
    if (!output) {
        return Result<void>::Failure(output.Error());
    }

    if (auto applied = exchange_detail::ApplyExchangeSettings(
            context, asset, *options, ExchangeTextureSettingRows(), output.Value(), allocator);
        !applied) {
        return applied;
    }

    if (auto written = WriteSource(context, output.Value(), converted); !written) {
        return written;
    }

    return exchange_detail::AddExchangeTags(context, *options);
}

} // namespace rocks

#include "ExchangeImporterCommon.h"

#include <Mesh/SkeletalMesh/SkeletalMeshLodSettings.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMeshLodSettings.h>
#include <UnrealExchange/ExchangeSkeletalMeshLodSettings.h>
#include <UnrealExchange/UnrealExchangeFormat.h>
#include <UnrealExchange/UnrealExchangeImportOptions.generated.h>
#include <UnrealExchange/UnrealSkeletalMeshLodSettingsImporter.h>

// 교환 스킨 메시 LOD 설정 A2f 임포터다(Docs/Design/UnrealExchange 27.2절, 10.6절 5–8번).

namespace rocks {

namespace unreal_skeletal_mesh_lod_settings_import {

// 임포터 id·버전이다(27.2절 1번).
constexpr Guid ImporterId{0xc6027b3506fa415cull, 0x9f631ce05f75f38full};
constexpr uint32 ImporterVersion = 1;
constexpr StringView AssetRoles[] = {UnrealExchangeAssetRole};
constexpr StringView BlobRolePrefixes[] = {UnrealExchangeBlobRolePrefix};

// 출력을 빈 에셋으로 되돌린다. 재임포트가 옛 값을 남기지 않는다.
Result<void> Reset(AssetImportContext& context, ObjectHandle output,
                   Allocator& allocator) noexcept {
    auto borrowed =
        context.Registry().ResolveForWrite<SkeletalMeshLodSettings>(context.Access(), output);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    PerPlatformInt32 minLod(allocator);
    value.Value()->minLod = Move(minLod);
    value.Value()->lods.Clear();
    return Result<void>::Success();
}

} // namespace unreal_skeletal_mesh_lod_settings_import

UnrealSkeletalMeshLodSettingsImporter::UnrealSkeletalMeshLodSettingsImporter() noexcept {
    using namespace unreal_skeletal_mesh_lod_settings_import;
    info_.id = ImporterId;
    info_.name = UnrealSkeletalMeshLodSettingsImporterName;
    info_.version = ImporterVersion;
    info_.outputType = TypeIdOf<SkeletalMeshLodSettings>();
    info_.roles = Span<const StringView>(AssetRoles);
    info_.rolePrefixes = Span<const StringView>(BlobRolePrefixes);
    info_.tagPrefix = UnrealExchangeTagPrefix;
    info_.optionsType = TypeIdOf<UnrealExchangeImportOptions>();
}

Result<void> UnrealSkeletalMeshLodSettingsImporter::Import(AssetImportContext& context) noexcept {
    using namespace unreal_skeletal_mesh_lod_settings_import;
    Allocator& allocator = context.Registry().ObjectAllocator();

    // 1–3. 문서·클래스·옵션 objectPath.
    ExchangeAsset asset(allocator);
    const UnrealExchangeImportOptions* options = nullptr;
    if (auto read = exchange_detail::ReadImportDocument(
            context, ExchangeClass::SkeletalMeshLodSettings, asset, options);
        !read) {
        return read;
    }

    // 4·5. LOD 설정 문서는 blob이 없다. 쓰지 않는 blob 원본을 거부하려고 모은다.
    Array<Span<const uint8>> blobs(allocator);
    if (auto collected = exchange_detail::CollectImportBlobs(context, asset, blobs); !collected) {
        return collected;
    }

    auto output = context.Output({}, info_.outputType);
    if (!output) {
        return Result<void>::Failure(output.Error());
    }

    if (auto reset = Reset(context, output.Value(), allocator); !reset) {
        return reset;
    }

    if (auto applied = exchange_detail::ApplyExchangeSettings(context, asset, *options,
                                                              ExchangeSkeletalMeshLodSettingRows(),
                                                              output.Value(), allocator);
        !applied) {
        return applied;
    }

    return exchange_detail::AddExchangeTags(context, *options);
}

} // namespace rocks

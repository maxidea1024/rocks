#include <UnrealExchange/UnrealExchangeImporterSet.h>

// 교환 A2f 임포터 묶음이다(Docs/Design/UnrealExchange 4.6절 1번, 5.5절 10번).

namespace rocks {

UnrealExchangeImporterSet::UnrealExchangeImporterSet() noexcept
    : textures_{UnrealTextureImporter(ExchangeClass::Texture2D),
                UnrealTextureImporter(ExchangeClass::TextureCube),
                UnrealTextureImporter(ExchangeClass::Texture2DArray),
                UnrealTextureImporter(ExchangeClass::TextureCubeArray),
                UnrealTextureImporter(ExchangeClass::VolumeTexture)} {
}

Result<void> RegisterUnrealExchangeImporters(void* state, AssetImporterTable& table,
                                             Array<AssetImporterRegistration>& tokens) noexcept {
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto& importers = *static_cast<UnrealExchangeImporterSet*>(state);
    if (auto reserved = tokens.TryReserve(tokens.Size() + UnrealExchangeImporterCount); !reserved) {
        return reserved;
    }

    AssetImporter* all[UnrealExchangeImporterCount] = {};
    for (usize index = 0; index < UnrealTextureImporterCount; ++index) {
        all[index] = &importers.TextureImporter(UnrealTextureClasses[index]);
    }

    all[UnrealTextureImporterCount] = &importers.StaticMeshImporter();
    all[UnrealTextureImporterCount + 1] = &importers.SkeletonImporter();
    all[UnrealTextureImporterCount + 2] = &importers.SkeletalMeshImporter();
    all[UnrealTextureImporterCount + 3] = &importers.AnimSequenceImporter();
    all[UnrealTextureImporterCount + 4] = &importers.MaterialImporter();
    all[UnrealTextureImporterCount + 5] = &importers.PhysicalMaterialImporter();
    all[UnrealTextureImporterCount + 6] = &importers.MaterialFunctionImporter();
    all[UnrealTextureImporterCount + 7] = &importers.ParameterCollectionImporter();
    all[UnrealTextureImporterCount + 8] = &importers.MaterialFunctionInstanceImporter();
    all[UnrealTextureImporterCount + 9] = &importers.MaterialInstanceImporter();
    all[UnrealTextureImporterCount + 10] = &importers.PhysicsAssetImporter();
    all[UnrealTextureImporterCount + 11] = &importers.GrassTypeImporter();
    all[UnrealTextureImporterCount + 12] = &importers.CurveFloatImporter();
    all[UnrealTextureImporterCount + 13] = &importers.AnimMontageImporter();
    all[UnrealTextureImporterCount + 14] = &importers.BlendSpaceImporter();
    all[UnrealTextureImporterCount + 15] = &importers.IkRigImporter();
    all[UnrealTextureImporterCount + 16] = &importers.IkRetargeterImporter();
    all[UnrealTextureImporterCount + 17] = &importers.SkeletalMeshLodSettingsImporter();
    all[UnrealTextureImporterCount + 18] = &importers.PhysicalMaterialMaskImporter();
    all[UnrealTextureImporterCount + 19] = &importers.ControlRigImporter();
    for (AssetImporter* importer : all) {
        auto registered = table.Register(*importer);
        if (!registered) {
            return Result<void>::Failure(registered.Error());
        }

        (void)tokens.TryPushBack(rocks::Move(registered.Value()));
    }

    return Result<void>::Success();
}

} // namespace rocks

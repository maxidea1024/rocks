#include <ProductAssetImporters/ProductImporterSet.h>

#include <Core/Module/ModuleEntry.h>

// 제품 임포터 묶음이다(Docs/Design/RocksStrata 23장 STD50 — Programs/Commandlet에서 옮김).
namespace rocks {

Result<void> RegisterProductImporters(void* state, AssetImporterTable& table,
                                      Array<AssetImporterRegistration>& tokens) noexcept {
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto& importers = *static_cast<ProductImporterSet*>(state);
    if (auto textures = RegisterTextureImporters(&importers.textures, table, tokens); !textures) {
        return textures;
    }

    if (auto volumes =
            RegisterSparseVolumeTextureImporters(&importers.sparseVolumeTextures, table, tokens);
        !volumes) {
        return volumes;
    }

    if (auto sound = RegisterSoundClipImporter(&importers.sound, table, tokens); !sound) {
        return sound;
    }

    if (auto impulse = RegisterImpulseResponseImporter(&importers.impulse, table, tokens);
        !impulse) {
        return impulse;
    }

    if (auto bank = RegisterWaveTableBankImporter(&importers.waveTableBank, table, tokens); !bank) {
        return bank;
    }

    if (auto curves = RegisterCurveAssetImporters(&importers.curves, table, tokens); !curves) {
        return curves;
    }

    if (auto font = RegisterFontFaceImporter(&importers.font, table, tokens); !font) {
        return font;
    }

    if (auto prebaked = RegisterPrebakedFontImporter(&importers.prebakedFont, table, tokens);
        !prebaked) {
        return prebaked;
    }

    if (auto material = RegisterMaterialSourceImporter(&importers.material, table, tokens);
        !material) {
        return material;
    }

    if (auto plume = RegisterPlumeScriptSourceImporter(&importers.plume, table, tokens); !plume) {
        return plume;
    }

    if (auto shapes = RegisterBasicShapeImporter(&importers.shapes, table, tokens); !shapes) {
        return shapes;
    }

    return RegisterPhysicalMaterialMaskImporter(&importers.masks, table, tokens);
}

} // namespace rocks

// ProductAssetImporters 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, ProductAssetImporters)

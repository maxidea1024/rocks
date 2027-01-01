#include "ExtractKeys.h"

#include <AssetNugget/NuggetKey.h>

namespace rocks::bake_extract {

Result<ContentHash> BentMeshKey(AssetId mesh, const ContentHash& shapeKey) noexcept {
    NuggetKeyWriter writer;
    writer.WriteGuid(mesh.value);
    writer.WriteDigest(shapeKey);
    return writer.Finish();
}

Result<ContentHash> MaterialBuildKey(AssetId material, bake_material::BakeMaterialUse use,
                                     bool isStaticSky) noexcept {
    NuggetKeyWriter writer;
    writer.WriteGuid(material.value);
    writer.WriteU32(static_cast<uint32>(use));
    writer.WriteBool(isStaticSky);
    return writer.Finish();
}

Result<ContentHash> TranslationKey(const ContentHash& variantHash,
                                   bake_material::BakeMaterialUse use, bool isStaticSky) noexcept {
    NuggetKeyWriter writer;
    writer.WriteDigest(variantHash);
    writer.WriteU32(static_cast<uint32>(use));
    writer.WriteBool(isStaticSky);
    return writer.Finish();
}

} // namespace rocks::bake_extract

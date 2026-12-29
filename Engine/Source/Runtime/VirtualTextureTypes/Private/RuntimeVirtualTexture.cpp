#include <VirtualTextureTypes/RuntimeVirtualTexture.h>
#include <VirtualTextureTypes/RuntimeVirtualTexture.generated.h>

namespace rocks {

RuntimeVirtualTextureValues RuntimeVirtualTexture::Values() const noexcept {
    RuntimeVirtualTextureValues values;
    values.content = content;
    values.tileCountLog2 = tileCountLog2;
    values.tileSize = tileSize;
    values.tileBorder = tileBorder;
    values.removeLowMips = removeLowMips;
    values.continuousUpdate = continuousUpdate;
    values.compressTextures = compressTextures;
    values.useLowQualityCompression = useLowQualityCompression;
    values.clearTextures = clearTextures;
    values.useCustomPriority = useCustomPriority;
    values.customPriority = customPriority;
    values.customMaterialData = customMaterialData;
    return values;
}

} // namespace rocks

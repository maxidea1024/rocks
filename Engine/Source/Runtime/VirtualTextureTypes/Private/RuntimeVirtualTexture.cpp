#include <Core/Math/MathUtility.h>
#include <VirtualTextureTypes/RuntimeVirtualTexture.h>
#include <VirtualTextureTypes/RuntimeVirtualTexture.generated.h>

namespace rocks {

RuntimeVirtualTextureValues RuntimeVirtualTexture::Values() const noexcept {
    RuntimeVirtualTextureValues values;
    values.content = content;
    values.isAdaptive = isAdaptive;
    values.tileCountLog2 =
        tileCountLog2 <= VirtualTextureMaxAdaptiveTileCountLog2
            ? math::Min(tileCountLog2, RuntimeVirtualTextureMaxTileCountLog2(values))
            : tileCountLog2;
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

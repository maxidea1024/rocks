#include "RecordedTextureImport.h"

#include <Core/Math/MathUtility.h>

namespace rocks::render {

Result<GraphTexture> ImportRecordedTexture(RenderGraph& graph, const RenderTextureRef& texture,
                                           uint32 mips, uint32 slices, const char* name) noexcept {
    GraphImportOptions options;
    options.mipLevels = math::Max(mips, 1u);
    options.slices = slices;
    options.mipLevelsFromDevice = true;
    return graph.ImportTexture(RenderHandle{texture.slot}, name, options);
}

RenderProfileTexture WithDeviceMips(const RenderProfileTexture& recorded, uint32 mips) noexcept {
    RenderProfileTexture texture = recorded;
    if (mips == 0 || recorded.mips == 0) {
        return texture;
    }

    // mip 하나마다 크기가 두 배다.
    if (mips > recorded.mips) {
        texture.width <<= mips - recorded.mips;
        texture.height <<= mips - recorded.mips;
    } else {
        texture.width = math::Max(recorded.width >> (recorded.mips - mips), 1u);
        texture.height = math::Max(recorded.height >> (recorded.mips - mips), 1u);
    }

    texture.mips = mips;
    return texture;
}

} // namespace rocks::render

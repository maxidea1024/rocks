#include "FireflyDenoiser.h"

#include <IgnisCore/Lightmap/RemoveLightmapFireflies.h>

namespace rocks::ignis {

StringView FireflyDenoiser::Identity() const noexcept {
    return "firefly 1";
}

ErrorCode FireflyDenoiser::Denoise(const BakeDenoiseImage& image, BakeWorkSplitter& splitter,
                                   Allocator& scratch) noexcept {
    Array<LightmapTexelValue> out(scratch);
    if (!out.TryResize(image.texels.Size())) {
        return ErrorCode::OutOfMemory;
    }

    const ErrorCode error = splitter.ForEach(image.height, [&](usize row) noexcept {
        const uint32 y = static_cast<uint32>(row);
        auto done = RemoveLightmapFireflies(image.texels.View(), image.width, image.height,
                                            BakeRowRange{y, y + 1}, image.layers, out.View());
        return done ? ErrorCode::None : done.Error();
    });
    if (error == ErrorCode::None) {
        image.texels = static_cast<Array<LightmapTexelValue>&&>(out);
    }

    return error;
}

} // namespace rocks::ignis

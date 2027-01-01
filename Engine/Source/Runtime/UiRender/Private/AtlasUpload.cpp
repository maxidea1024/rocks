#include "AtlasUpload.h"

namespace rocks::ui {

Result<void> UploadAtlasRegion(UiRenderer& renderer, UiTextureId texture, const AtlasPixels& source,
                               const text::AtlasRect& changed) noexcept {
    const usize rowPitch = static_cast<usize>(source.width) * source.bytesPerPixel;
    if (source.pixels.Size() != rowPitch * source.height || changed.x > source.width ||
        changed.width > source.width - changed.x || changed.y > source.height ||
        changed.height > source.height - changed.y) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (changed.width == source.width && changed.height == source.height) {
        return renderer.UpdateTexture(texture, source.pixels);
    }

    const usize start = changed.y * rowPitch + static_cast<usize>(changed.x) * source.bytesPerPixel;
    return renderer.UpdateTextureRegion(
        texture, {changed.x, changed.y, changed.width, changed.height}, rowPitch,
        Span<const uint8>(source.pixels.Data() + start, source.pixels.Size() - start));
}

} // namespace rocks::ui

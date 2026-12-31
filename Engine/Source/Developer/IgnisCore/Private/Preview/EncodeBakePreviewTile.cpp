#include <IgnisCore/Preview/EncodeBakePreviewTile.h>

#include <IgnisCore/Backend/BakeWorkUnit.h>
#include <IgnisCore/Lightmap/FindLightmapHoleSources.h>
#include <IgnisCore/Lightmap/LightmapEncode.h>

namespace rocks::ignis {

namespace EncodeBakePreviewTile_cpp {

void Store(const Vec4& value, Float16* out) noexcept {
    out[0] = Float16::FromFloatClamped(value.x);
    out[1] = Float16::FromFloatClamped(value.y);
    out[2] = Float16::FromFloatClamped(value.z);
    out[3] = Float16::FromFloatClamped(value.w);
}

} // namespace EncodeBakePreviewTile_cpp

ErrorCode EncodeBakePreviewTile(Span<const LightmapTexelValue> texels, bool hasSkyOcclusion,
                                BakeWorkSplitter& splitter, BakePreviewTile& out) noexcept {
    using namespace EncodeBakePreviewTile_cpp;
    const usize count = out.rect.TexelCount();
    if (texels.Size() != count) {
        return ErrorCode::InvalidArgument;
    }

    Array<uint32> sources(out.color.GetAllocator());
    if (const ErrorCode error =
            FindLightmapHoleSources(texels, out.rect.width, out.rect.height, splitter, sources);
        error != ErrorCode::None) {
        return error;
    }

    if (!out.color.TryResize(count * BakePreviewChannels) ||
        !out.direction.TryResize(count * BakePreviewChannels) ||
        !out.skyOcclusion.TryResize(hasSkyOcclusion ? count : 0)) {
        return ErrorCode::OutOfMemory;
    }

    const LightmapTexelValue black;
    return splitter.ForEach(out.rect.height, [&](usize row) noexcept {
        for (usize texel = row * out.rect.width; texel < (row + 1) * out.rect.width; ++texel) {
            const uint32 source = sources[texel];
            const LightmapTexelValue& value = source == BakeNoIndex ? black : texels[source];
            const LightmapPreviewTexel encoded = EncodeLightmapPreviewTexel(value);
            Store(encoded.color, &out.color[texel * BakePreviewChannels]);
            Store(encoded.direction, &out.direction[texel * BakePreviewChannels]);
            if (hasSkyOcclusion) {
                out.skyOcclusion[texel] = EncodeSkyOcclusion(value.skyOcclusion);
            }
        }

        return ErrorCode::None;
    });
}

} // namespace rocks::ignis

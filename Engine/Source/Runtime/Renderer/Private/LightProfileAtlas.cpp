#include <Renderer/LightProfileAtlas.h>

#include <Core/Math/Float16.h>
#include <GraphicsTypes/PixelFormat.h>
#include <Platform/Memory.h>
#include <Renderer/RectLightLtc.h>

// 광원 profile atlas 배치다(Docs/Design/Renderer 32.14.6절 RS9e3).
namespace rocks::render {

Result<uint32> AddLightProfileAtlasSource(LightProfileAtlasLayout& layout,
                                          const LightProfileAtlasSource& source,
                                          uint32 maxProfiles) noexcept {
    if (source.texture.IsNull()) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize index = 0; index < layout.sources.Size(); ++index) {
        if (layout.sources[index].texture == source.texture) {
            return Result<uint32>::Success(LightProfileAtlasFirstProfileSlice +
                                           static_cast<uint32>(index));
        }
    }

    if (layout.sources.Size() >= maxProfiles) {
        return Result<uint32>::Success(LightProfileAtlasNoSlice);
    }

    if (auto pushed = layout.sources.TryPushBack(source); !pushed) {
        return Result<uint32>::Failure(pushed.Error());
    }

    return Result<uint32>::Success(LightProfileAtlasFirstProfileSlice +
                                   static_cast<uint32>(layout.sources.Size() - 1));
}

usize LightProfileAtlasSliceBytes(uint32 resolution) noexcept {
    return usize{resolution} * resolution *
           graphics::GetPixelFormatInfo(LightProfileAtlasFormat).blockBytes;
}

Result<void> BuildLightProfileAtlasLtcSlice(Span<const uint8> ltc, uint32 resolution,
                                            Span<uint8> out) noexcept {
    const usize texel = graphics::GetPixelFormatInfo(LightProfileAtlasFormat).blockBytes;
    if (resolution < LtcTableTextureHeight ||
        ltc.Size() != usize{LtcTableSize} * LtcTableTextureHeight * texel ||
        out.Size() != LightProfileAtlasSliceBytes(resolution)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (uint32 y = 0; y < resolution; ++y) {
        const uint32 row = y < LtcTableTextureHeight ? y : LtcTableTextureHeight - 1;
        for (uint32 x = 0; x < resolution; ++x) {
            const uint32 column = x < LtcTableSize ? x : LtcTableSize - 1;
            platform::MemoryCopy(out.Data() + (usize{y} * resolution + x) * texel,
                                 ltc.Data() + (usize{row} * LtcTableSize + column) * texel, texel);
        }
    }

    return Result<void>::Success();
}

Result<void> BuildLightProfileAtlasUnitSlice(uint32 resolution, Span<uint8> out) noexcept {
    if (out.Size() != LightProfileAtlasSliceBytes(resolution)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const uint16 one = Float16::FromFloat(1.0f).bits;
    const uint16 texel[4] = {one, 0, 0, 0};
    for (usize offset = 0; offset < out.Size(); offset += sizeof(texel)) {
        platform::MemoryCopy(out.Data() + offset, texel, sizeof(texel));
    }

    return Result<void>::Success();
}

bool SameLightProfileAtlasLayout(const LightProfileAtlasLayout& left,
                                 const LightProfileAtlasLayout& right) noexcept {
    if (left.resolution != right.resolution || left.sources.Size() != right.sources.Size() ||
        left.lightFunctions != right.lightFunctions) {
        return false;
    }

    for (usize index = 0; index < left.sources.Size(); ++index) {
        if (!(left.sources[index] == right.sources[index])) {
            return false;
        }
    }

    return true;
}

} // namespace rocks::render

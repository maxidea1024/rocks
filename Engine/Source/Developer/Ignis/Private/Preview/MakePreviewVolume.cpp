#include "MakePreviewVolume.h"

#include "../IgnisAllocator.h"
#include "../Lightmap/WriteVolumeBrick.h"

#include <IgnisCore/Volume/BakedVolume.h>
#include <StaticLighting/Volume/VolumeBrickAtlas.h>

namespace rocks::bake_preview {

namespace MakePreviewVolume_cpp {

// bytes를 앞에서부터 나눠 준다.
struct ByteCursor {
    uint8* Take(usize count) noexcept {
        uint8* const taken = next;
        next += count;
        return taken;
    }

    uint8* next = nullptr;
};

} // namespace MakePreviewVolume_cpp

Result<SharedPtr<const LightmapPreviewVolume>>
MakePreviewVolume(const ignis::BakedVolume& baked) noexcept {
    using Made = Result<SharedPtr<const LightmapPreviewVolume>>;
    using graphics::PixelFormat;
    constexpr usize ColorBytes = bake_publish::VolumeColorBytes;
    Allocator& allocator = detail::IgnisAllocator();
    auto made = SharedPtr<LightmapPreviewVolume>::TryMake(allocator, allocator);
    if (!made) {
        return Made::Failure(made.Error());
    }

    const auto brickCount = static_cast<uint32>(baked.bricks.Size());
    const IntVec3 atlas = VolumeBrickAtlasSize(brickCount);
    const usize cellBytes = bake_publish::VolumeCellCount(baked.indexCells) * ColorBytes;
    const usize texels = bake_publish::VolumeCellCount(atlas * ignis::BakedVolumeBrickSize);
    const usize colorBytes = texels * ColorBytes;
    // 색 층은 ambient와 SH, 있으면 하늘이다. directional 가림만 texel마다 1 byte다.
    const usize colorLayers = 1 + VolumeLightmapShLayerCount + (baked.hasSkyLayer ? 1 : 0);
    LightmapPreviewVolume& volume = *made.Value();
    if (!volume.bytes.TryResize(cellBytes + colorLayers * colorBytes + texels)) {
        return Made::Failure(ErrorCode::OutOfMemory);
    }

    MakePreviewVolume_cpp::ByteCursor cursor{volume.bytes.Data()};
    uint8* const indirection = cursor.Take(cellBytes);
    bake_publish::VolumeBrickBytes bricks;
    const auto takeLayer = [&](VolumeLightmapLayerView& layer, PixelFormat format,
                               usize bytes) noexcept {
        uint8* const taken = cursor.Take(bytes);
        layer = VolumeLightmapLayerView{format, Span<const uint8>(taken, bytes)};
        return taken;
    };
    VolumeLightmapView& view = volume.view;
    bricks.ambientVector = takeLayer(view.ambientVector, PixelFormat::RG11B10Ufloat, colorBytes);
    for (uint32 layer = 0; layer < VolumeLightmapShLayerCount; ++layer) {
        bricks.shCoefficients[layer] =
            takeLayer(view.shCoefficients[layer], PixelFormat::RGBA8Unorm, colorBytes);
    }

    if (baked.hasSkyLayer) {
        bricks.skyBentNormal = takeLayer(view.skyBentNormal, PixelFormat::RGBA8Unorm, colorBytes);
    }

    bricks.directionalLightShadowing =
        takeLayer(view.directionalLightShadowing, PixelFormat::R8Unorm, texels);
    view.bounds.min = baked.WorldMinimum();
    view.bounds.max = baked.WorldMaximum();
    view.indirectionDimensions = baked.indexCells;
    view.indirection = Span<const uint8>(indirection, cellBytes);
    view.brickSize = ignis::BakeVolumeBrickSize;
    view.brickDataDimensions = atlas * ignis::BakedVolumeBrickSize;
    for (uint32 brick = 0; brick < brickCount; ++brick) {
        const IntVec3 slot = VolumeBrickAtlasSlot(atlas, brick);
        bake_publish::WriteVolumeBrickCells(baked, baked.bricks[brick], slot, indirection);
        bake_publish::WriteVolumeBrickTexels(baked, brick, atlas, slot, bricks);
    }

    return Made::Success(Move(made.Value()));
}

} // namespace rocks::bake_preview

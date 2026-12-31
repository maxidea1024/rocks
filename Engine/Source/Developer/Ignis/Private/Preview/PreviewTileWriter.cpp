#include "PreviewTileWriter.h"

#include "../IgnisAllocator.h"

#include <Core/Math/MathUtility.h>
#include <StaticLightingWorld/Preview/LightmapPreview.h>

namespace rocks::bake_preview {

namespace PreviewTileWriter_cpp {

namespace {

// 테두리 양쪽의 texel 수다. 한 변이 이 이하면 안쪽이 없다(PadLightmapBorder와 같다).
constexpr uint32 BorderTexels = 2;
constexpr uint32 BarHeight = 2;
// 할당의 안쪽이 이보다 좁으면 막대가 그림을 가리기만 한다.
constexpr uint32 MinimumBarWidth = 16;

// 한 축에서 tile의 안쪽 texel [first, end)와, 테두리까지 쓸 texel [writeFirst, writeEnd)다.
struct TileSpan {
    TileSpan(uint32 start, uint32 length, uint32 side) noexcept
        : first(start), end(start + length), writeFirst(start), writeEnd(start + length) {
        if (side <= BorderTexels) {
            return;
        }

        first = math::Max(start, 1u);
        end = math::Min(start + length, side - 1);
        writeFirst = first == 1 ? 0 : first;
        writeEnd = end == side - 1 ? side : end;
    }

    bool IsEmpty() const noexcept {
        return first >= end;
    }

    uint32 Source(uint32 texel) const noexcept {
        return math::Clamp(texel, first, end - 1);
    }

    uint32 first;
    uint32 end;
    uint32 writeFirst;
    uint32 writeEnd;
};

uint32 FilledWidth(uint32 width, uint32 samples, uint32 target) noexcept {
    return samples >= target ? 0u
                             : static_cast<uint32>(static_cast<uint64>(width) * samples / target);
}

} // namespace

} // namespace PreviewTileWriter_cpp

PreviewTileWriter::PreviewTileWriter() noexcept
    : color_(detail::IgnisAllocator()), direction_(detail::IgnisAllocator()),
      skyOcclusion_(detail::IgnisAllocator()) {
}

Result<void> PreviewTileWriter::Write(const ignis::BakePreviewTile& tile,
                                      const ignis::LightmapAtlasPlacement& placement, uint32 side,
                                      uint32 targetSamples, LightmapPreview& preview) noexcept {
    using namespace PreviewTileWriter_cpp;
    constexpr usize Channels = ignis::BakePreviewChannels;
    static_assert(Channels == LightmapPreview::CoefficientChannels);
    const usize tileTexels = tile.rect.TexelCount();
    const bool hasSkyOcclusion = !tile.skyOcclusion.IsEmpty();
    if (tile.color.Size() != tileTexels * Channels || tile.direction.Size() != tile.color.Size() ||
        (hasSkyOcclusion && tile.skyOcclusion.Size() != tileTexels)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const TileSpan columns(tile.rect.x, tile.rect.width, side);
    const TileSpan rows(tile.rect.y, tile.rect.height, side);
    if (columns.IsEmpty() || rows.IsEmpty()) {
        return Result<void>::Success();
    }

    LightmapPreviewRegion region;
    region.atlas = placement.atlas;
    region.x = placement.x + columns.writeFirst;
    region.y = placement.y + rows.writeFirst;
    region.width = columns.writeEnd - columns.writeFirst;
    region.height = rows.writeEnd - rows.writeFirst;
    const usize texels = region.TexelCount();
    if (!color_.TryResize(texels * Channels) || !direction_.TryResize(texels * Channels) ||
        !skyOcclusion_.TryResize(hasSkyOcclusion ? texels : 0)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    usize out = 0;
    for (uint32 y = rows.writeFirst; y < rows.writeEnd; ++y) {
        const usize line = static_cast<usize>(rows.Source(y) - tile.rect.y) * tile.rect.width;
        for (uint32 x = columns.writeFirst; x < columns.writeEnd; ++x, ++out) {
            const usize source = line + (columns.Source(x) - tile.rect.x);
            for (usize channel = 0; channel < Channels; ++channel) {
                color_[out * Channels + channel] = tile.color[source * Channels + channel];
                direction_[out * Channels + channel] = tile.direction[source * Channels + channel];
            }

            if (hasSkyOcclusion) {
                skyOcclusion_[out] = tile.skyOcclusion[source];
            }
        }
    }

    if (auto written =
            preview.Write(region, color_.View(), direction_.View(), skyOcclusion_.View());
        !written) {
        return written;
    }

    if (side < MinimumBarWidth + BorderTexels) {
        return Result<void>::Success();
    }

    LightmapPreviewRegion bar = region;
    bar.x = placement.x + columns.first;
    bar.width = columns.end - columns.first;
    bar.height = math::Min(rows.end - rows.first, BarHeight);
    bar.y = placement.y + rows.end - bar.height;
    return preview.SetBar(bar, FilledWidth(bar.width, tile.sampleCount, targetSamples));
}

} // namespace rocks::bake_preview

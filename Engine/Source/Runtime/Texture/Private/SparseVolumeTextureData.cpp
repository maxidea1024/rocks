#include <Texture/SparseVolumeTextureData.h>

// SVT 쿠킹 데이터 함수다(Docs/Design/Renderer 48.7절 2 — UE SparseVolumeTexture.cpp의 FHeader·
// GetTileInfo). 형식 함수와 배열 검사는 GraphicsTypes/SparseVolumeTextureFormat.h다(48.8절 1).
namespace rocks {

using graphics::PixelFormat;

namespace {

int32 SvtRoundUpToPowerOfTwo(int32 value) noexcept {
    int32 result = 1;
    while (result < value) {
        result <<= 1;
    }

    return result;
}

IntVec3 SvtRoundUpToPowerOfTwo(const IntVec3& value) noexcept {
    return IntVec3(SvtRoundUpToPowerOfTwo(value.x), SvtRoundUpToPowerOfTwo(value.y),
                   SvtRoundUpToPowerOfTwo(value.z));
}

IntVec3 SvtPageAabbMax(const IntVec3& virtualMax) noexcept {
    constexpr int32 tile = graphics::SparseVolumeTileSize;
    const IntVec3 round(tile - 1, tile - 1, tile - 1);
    return (virtualMax + round) / tile;
}

} // namespace

PixelFormat SparseVolumeAttributeFormat(const SparseVolumeTextureHeader& header,
                                        int32 attribute) noexcept {
    auto format = graphics::PixelFormatFromNumber(attribute == 0 ? header.formatA : header.formatB);
    return format ? format.Value() : PixelFormat::Unknown;
}

const Vec4& SparseVolumeAttributeFallback(const SparseVolumeTextureHeader& header,
                                          int32 attribute) noexcept {
    return attribute == 0 ? header.fallbackA : header.fallbackB;
}

SparseVolumeTextureHeader MakeSparseVolumeTextureHeader(const IntVec3& aabbMin,
                                                        const IntVec3& aabbMax, PixelFormat formatA,
                                                        PixelFormat formatB, const Vec4& fallbackA,
                                                        const Vec4& fallbackB) noexcept {
    SparseVolumeTextureHeader header;
    header.virtualAabbMin = aabbMin;
    header.virtualAabbMax = aabbMax;
    header.virtualResolution = aabbMax - aabbMin;
    header.pageTableAabbMin = aabbMin / graphics::SparseVolumeTileSize;
    header.pageTableResolution =
        SvtRoundUpToPowerOfTwo(SvtPageAabbMax(aabbMax) - header.pageTableAabbMin);
    header.pageTableAabbMax = header.pageTableAabbMin + header.pageTableResolution;
    header.formatA = uint8(graphics::PixelFormatNumber(formatA));
    header.formatB = uint8(graphics::PixelFormatNumber(formatB));
    header.fallbackA = fallbackA;
    header.fallbackB = fallbackB;
    return header;
}

Result<void> AlignSparseVolumeTextureHeader(SparseVolumeTextureHeader& header,
                                            int32 globalMipCount) noexcept {
    if (globalMipCount < 1 || globalMipCount > 31) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const int32 alignment = 1 << (globalMipCount - 1);
    header.pageTableAabbMin =
        ((header.virtualAabbMin / graphics::SparseVolumeTileSize) / alignment) * alignment;
    header.pageTableResolution =
        SvtRoundUpToPowerOfTwo(SvtPageAabbMax(header.virtualAabbMax) - header.pageTableAabbMin);
    header.pageTableAabbMax = header.pageTableAabbMin + header.pageTableResolution;
    return Result<void>::Success();
}

Result<void> ValidateSparseVolumeTextureHeader(const SparseVolumeTextureHeader& header) noexcept {
    for (int32 attribute = 0; attribute < graphics::SparseVolumeAttributeCount; ++attribute) {
        // 0은 Unknown(속성 없음 — UE PF_Unknown)이다. PixelFormatFromNumber는 0을 받지 않는다.
        const uint8 number = attribute == 0 ? header.formatA : header.formatB;
        if (number == 0) {
            continue;
        }

        auto format = graphics::PixelFormatFromNumber(number);
        if (!format || !graphics::IsSparseVolumeTextureFormat(format.Value())) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    const IntVec3& resolution = header.pageTableResolution;
    constexpr int32 maxDim = graphics::SparseVolumeMaxPageTableDim;
    if (resolution.x < 1 || resolution.y < 1 || resolution.z < 1 || resolution.x > maxDim ||
        resolution.y > maxDim || resolution.z > maxDim) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const int64 bytes = int64(resolution.x) * int64(resolution.y) * int64(resolution.z) * 4;
    if (bytes > graphics::SparseVolumeMaxResourceBytes) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

int32 SparseVolumeTextureMipCount(const IntVec3& aabbMin, const IntVec3& aabbMax) noexcept {
    const SparseVolumeTextureHeader header = MakeSparseVolumeTextureHeader(
        aabbMin, aabbMax, PixelFormat::Unknown, PixelFormat::Unknown, Vec4(), Vec4());
    return SparseVolumePageTableMipCount(header.pageTableResolution);
}

int32 SparseVolumePageTableMipCount(const IntVec3& pageTableResolution) noexcept {
    IntVec3 resolution = pageTableResolution;
    int32 levels = 1;
    while (resolution.x > 1 || resolution.y > 1 || resolution.z > 1) {
        resolution = resolution / 2;
        ++levels;
    }

    return levels;
}

uint32 SparseVolumeRootTileBytes(const SparseVolumeTextureTileStreaming& streaming) noexcept {
    return graphics::SparseVolumeRootTileBytes(streaming.tileDataOffsets.View(),
                                               streaming.firstStreamingTile);
}

graphics::SparseVolumeTextureTileLayout
SparseVolumeTileLayoutOf(const SparseVolumeTextureTileStreaming& streaming, uint32 tile,
                         uint32 voxelBytesA, uint32 voxelBytesB) noexcept {
    return graphics::SparseVolumeTileLayoutOf(
        streaming.tileDataOffsets.View(), streaming.voxelCountsA.View(),
        streaming.firstStreamingTile, tile, voxelBytesA, voxelBytesB);
}

Result<void> ValidateSparseVolumeTextureFrame(const SparseVolumeTextureFrameData& frame) noexcept {
    auto header = ValidateSparseVolumeTextureHeader(frame.header);
    if (!header) {
        return header;
    }

    const usize mipCount = frame.topology.mips.Size();
    if (frame.mipCount < 1 || usize(frame.mipCount) != mipCount ||
        mipCount > usize(graphics::SparseVolumeMaxMipCount) ||
        frame.mipCount != SparseVolumePageTableMipCount(frame.header.pageTableResolution)) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    uint32 offsets[graphics::SparseVolumeMaxMipCount] = {};
    uint32 counts[graphics::SparseVolumeMaxMipCount] = {};
    for (usize level = 0; level < mipCount; ++level) {
        offsets[level] = frame.topology.mips[level].pageOffset;
        counts[level] = frame.topology.mips[level].pageCount;
    }

    graphics::SparseVolumeTextureFrameView view;
    view.formatA = SparseVolumeAttributeFormat(frame.header, 0);
    view.formatB = SparseVolumeAttributeFormat(frame.header, 1);
    view.pageTableResolution = frame.header.pageTableResolution;
    view.mipPageOffsets = Span<const uint32>(offsets, mipCount);
    view.mipPageCounts = Span<const uint32>(counts, mipCount);
    view.pageCoords = frame.topology.pageCoords.View();
    view.tileIndices = frame.topology.tileIndices.View();
    view.parentIndices = frame.topology.parentIndices.View();
    view.tileDataOffsets = frame.streaming.tileDataOffsets.View();
    view.voxelCountsA = frame.streaming.voxelCountsA.View();
    view.firstStreamingTile = frame.streaming.firstStreamingTile;
    view.rootBytes = frame.rootData.Size();
    view.streamableBytes = frame.streamableBytes;
    return graphics::ValidateSparseVolumeTextureFrameLayout(view);
}

} // namespace rocks

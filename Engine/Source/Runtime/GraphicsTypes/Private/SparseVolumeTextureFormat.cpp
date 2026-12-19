#include <GraphicsTypes/SparseVolumeTextureFormat.h>

#include <Core/Math/Float16.h>

// SVT 형식 함수다(Docs/Design/Renderer 48.7절 1·48.8절 1 — UE SparseVolumeTextureUtility.cpp의
// ReadVoxel·WriteVoxel, SparseVolumeTexture.h의 GetTileInfo).
namespace rocks::graphics {

namespace {

float SvtClampUnit(float value) noexcept {
    return value < 0.0f ? 0.0f : (value > 1.0f ? 1.0f : value);
}

// UE uint8(Clamp(v, 0, 1) × 255) — 버림이다.
uint8 SvtToUnorm8(float value) noexcept {
    return uint8(SvtClampUnit(value) * 255.0f);
}

uint16 SvtToHalf(float value) noexcept {
    return Float16::FromFloat(value).bits;
}

float SvtFromHalf(uint16 bits) noexcept {
    return Float16::FromBits(bits).ToFloat();
}

bool SvtWrites(int32 component, int32 index) noexcept {
    return component == -1 || component == index;
}

// 32 bit 묶음의 mask bit를 field로 바꾼다.
void SvtSetBits(uint32& packed, uint32 field, uint32 mask) noexcept {
    packed = (packed & ~mask) | (field & mask);
}

Result<void> SvtCorrupt() noexcept {
    return Result<void>::Failure(ErrorCode::CorruptData);
}

int32 SvtMipExtent(int32 resolution, usize mip) noexcept {
    const int32 extent = resolution >> mip;
    return extent > 0 ? extent : 1;
}

} // namespace

bool IsSparseVolumeTextureFormat(PixelFormat format) noexcept {
    switch (format) {
    case PixelFormat::Unknown:
    case PixelFormat::R8Unorm:
    case PixelFormat::RG8Unorm:
    case PixelFormat::RGBA8Unorm:
    case PixelFormat::BGRA8Unorm:
    case PixelFormat::R16Float:
    case PixelFormat::RG16Float:
    case PixelFormat::RGBA16Float:
    case PixelFormat::R32Float:
    case PixelFormat::RG32Float:
    case PixelFormat::RGBA32Float:
    case PixelFormat::RGB10A2Unorm:
    case PixelFormat::RG11B10Ufloat:
        return true;
    default:
        return false;
    }
}

uint32 SparseVolumeVoxelBytes(PixelFormat format) noexcept {
    if (format == PixelFormat::Unknown || !IsSparseVolumeTextureFormat(format)) {
        return 0;
    }

    return GetPixelFormatInfo(format).blockBytes;
}

Vec4 ReadSparseVolumeVoxel(const uint8* bytes, int64 index, PixelFormat format) noexcept {
    const uint16* halves = reinterpret_cast<const uint16*>(bytes);
    const float* floats = reinterpret_cast<const float*>(bytes);
    const uint32* words = reinterpret_cast<const uint32*>(bytes);
    switch (format) {
    case PixelFormat::R8Unorm:
        return Vec4(bytes[index] / 255.0f, 0.0f, 0.0f, 0.0f);
    case PixelFormat::RG8Unorm:
        return Vec4(bytes[index * 2] / 255.0f, bytes[index * 2 + 1] / 255.0f, 0.0f, 0.0f);
    case PixelFormat::RGBA8Unorm:
        return Vec4(bytes[index * 4] / 255.0f, bytes[index * 4 + 1] / 255.0f,
                    bytes[index * 4 + 2] / 255.0f, bytes[index * 4 + 3] / 255.0f);
    case PixelFormat::BGRA8Unorm:
        return Vec4(bytes[index * 4 + 2] / 255.0f, bytes[index * 4 + 1] / 255.0f,
                    bytes[index * 4] / 255.0f, bytes[index * 4 + 3] / 255.0f);
    case PixelFormat::R16Float:
        return Vec4(SvtFromHalf(halves[index]), 0.0f, 0.0f, 0.0f);
    case PixelFormat::RG16Float:
        return Vec4(SvtFromHalf(halves[index * 2]), SvtFromHalf(halves[index * 2 + 1]), 0.0f, 0.0f);
    case PixelFormat::RGBA16Float:
        return Vec4(SvtFromHalf(halves[index * 4]), SvtFromHalf(halves[index * 4 + 1]),
                    SvtFromHalf(halves[index * 4 + 2]), SvtFromHalf(halves[index * 4 + 3]));
    case PixelFormat::R32Float:
        return Vec4(floats[index], 0.0f, 0.0f, 0.0f);
    case PixelFormat::RG32Float:
        return Vec4(floats[index * 2], floats[index * 2 + 1], 0.0f, 0.0f);
    case PixelFormat::RGBA32Float:
        return Vec4(floats[index * 4], floats[index * 4 + 1], floats[index * 4 + 2],
                    floats[index * 4 + 3]);
    case PixelFormat::RGB10A2Unorm: {
        const uint32 packed = words[index];
        return Vec4(float(packed & 0x3FFu) / 1023.0f, float((packed >> 10u) & 0x3FFu) / 1023.0f,
                    float((packed >> 20u) & 0x3FFu) / 1023.0f,
                    float((packed >> 30u) & 0x3u) / 3.0f);
    }
    case PixelFormat::RG11B10Ufloat: {
        // 성분마다 half의 지수 5 bit와 위 가수(R·G 6 bit, B 5 bit)다(UE ReadVoxel).
        const uint32 packed = words[index];
        return Vec4(SvtFromHalf(uint16((packed >> 17u) & 0x7FF0u)),
                    SvtFromHalf(uint16((packed >> 6u) & 0x7FF0u)),
                    SvtFromHalf(uint16((packed << 5u) & 0x7FE0u)), 0.0f);
    }
    default:
        return Vec4();
    }
}

void WriteSparseVolumeVoxel(uint8* bytes, int64 index, PixelFormat format, const Vec4& value,
                            int32 component) noexcept {
    uint16* halves = reinterpret_cast<uint16*>(bytes);
    float* floats = reinterpret_cast<float*>(bytes);
    uint32* words = reinterpret_cast<uint32*>(bytes);
    const float values[4] = {value.x, value.y, value.z, value.w};
    switch (format) {
    case PixelFormat::R8Unorm:
        if (SvtWrites(component, 0)) {
            bytes[index] = SvtToUnorm8(values[0]);
        }

        break;
    case PixelFormat::RG8Unorm:
        for (int32 channel = 0; channel < 2; ++channel) {
            if (SvtWrites(component, channel)) {
                bytes[index * 2 + channel] = SvtToUnorm8(values[channel]);
            }
        }

        break;
    case PixelFormat::RGBA8Unorm:
        for (int32 channel = 0; channel < 4; ++channel) {
            if (SvtWrites(component, channel)) {
                bytes[index * 4 + channel] = SvtToUnorm8(values[channel]);
            }
        }

        break;
    case PixelFormat::BGRA8Unorm: {
        // 메모리 순서 B·G·R·A다.
        const int32 offsets[4] = {2, 1, 0, 3};
        for (int32 channel = 0; channel < 4; ++channel) {
            if (SvtWrites(component, channel)) {
                bytes[index * 4 + offsets[channel]] = SvtToUnorm8(values[channel]);
            }
        }

        break;
    }
    case PixelFormat::R16Float:
    case PixelFormat::RG16Float:
    case PixelFormat::RGBA16Float: {
        const int32 count =
            format == PixelFormat::R16Float ? 1 : (format == PixelFormat::RG16Float ? 2 : 4);
        for (int32 channel = 0; channel < count; ++channel) {
            if (SvtWrites(component, channel)) {
                halves[index * count + channel] = SvtToHalf(values[channel]);
            }
        }

        break;
    }
    case PixelFormat::R32Float:
    case PixelFormat::RG32Float:
    case PixelFormat::RGBA32Float: {
        const int32 count =
            format == PixelFormat::R32Float ? 1 : (format == PixelFormat::RG32Float ? 2 : 4);
        for (int32 channel = 0; channel < count; ++channel) {
            if (SvtWrites(component, channel)) {
                floats[index * count + channel] = values[channel];
            }
        }

        break;
    }
    case PixelFormat::RGB10A2Unorm: {
        uint32& packed = words[index];
        for (int32 channel = 0; channel < 3; ++channel) {
            if (SvtWrites(component, channel)) {
                const uint32 field = uint32(SvtClampUnit(values[channel]) * 1023.0f) & 0x3FFu;
                const uint32 shift = uint32(channel) * 10u;
                SvtSetBits(packed, field << shift, 0x3FFu << shift);
            }
        }

        if (SvtWrites(component, 3)) {
            const uint32 field = uint32(SvtClampUnit(values[3]) * 3.0f) & 0x3u;
            SvtSetBits(packed, field << 30u, 0x3u << 30u);
        }

        break;
    }
    case PixelFormat::RG11B10Ufloat: {
        uint32& packed = words[index];
        if (SvtWrites(component, 0)) {
            SvtSetBits(packed, uint32(SvtToHalf(values[0])) << 17u, 0xFFE00000u);
        }

        if (SvtWrites(component, 1)) {
            SvtSetBits(packed, uint32(SvtToHalf(values[1])) << 6u, 0x001FFC00u);
        }

        if (SvtWrites(component, 2)) {
            SvtSetBits(packed, uint32(SvtToHalf(values[2])) >> 5u, 0x000003FFu);
        }

        break;
    }
    default:
        break;
    }
}

Vec4 QuantizeSparseVolumeVoxel(PixelFormat format, const Vec4& value) noexcept {
    uint8 bytes[16] = {};
    WriteSparseVolumeVoxel(bytes, 0, format, value);
    return ReadSparseVolumeVoxel(bytes, 0, format);
}

uint32 SparseVolumeRootTileBytes(Span<const uint32> tileDataOffsets,
                                 uint32 firstStreamingTile) noexcept {
    if (tileDataOffsets.IsEmpty()) {
        return 0;
    }

    return tileDataOffsets[firstStreamingTile] - tileDataOffsets[0];
}

SparseVolumeTextureTileLayout SparseVolumeTileLayoutOf(Span<const uint32> tileDataOffsets,
                                                       Span<const uint16> voxelCountsA,
                                                       uint32 firstStreamingTile, uint32 tile,
                                                       uint32 voxelBytesA,
                                                       uint32 voxelBytesB) noexcept {
    const uint32 countA = voxelCountsA[tile];
    const uint32 occupancy = SparseVolumeOccupancyBytesPerPaddedTile;
    SparseVolumeTextureTileLayout layout;
    layout.offset = tileDataOffsets[tile];
    layout.size = tileDataOffsets[tile + 1] - layout.offset;
    layout.occupancyOffsets[0] = 0;
    layout.occupancyOffsets[1] = voxelBytesA > 0 ? occupancy : 0;
    layout.occupancySizes[0] = voxelBytesA > 0 ? occupancy : 0;
    layout.occupancySizes[1] = voxelBytesB > 0 ? occupancy : 0;
    layout.voxelOffsets[0] = layout.occupancyOffsets[1] + layout.occupancySizes[1];
    layout.voxelSizes[0] = countA * voxelBytesA;
    layout.voxelOffsets[1] = layout.voxelOffsets[0] + layout.voxelSizes[0];
    layout.voxelSizes[1] = layout.size - layout.voxelOffsets[1];
    layout.voxelCounts[0] = countA;
    layout.voxelCounts[1] = voxelBytesB > 0 ? layout.voxelSizes[1] / voxelBytesB : 0;
    if (tile >= firstStreamingTile) {
        layout.offset -= tileDataOffsets[firstStreamingTile];
    }

    return layout;
}

Result<void>
ValidateSparseVolumeTextureFrameLayout(const SparseVolumeTextureFrameView& frame) noexcept {
    if (!IsSparseVolumeTextureFormat(frame.formatA) ||
        !IsSparseVolumeTextureFormat(frame.formatB) ||
        (frame.formatA == PixelFormat::Unknown && frame.formatB == PixelFormat::Unknown)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const IntVec3& resolution = frame.pageTableResolution;
    if (resolution.x < 1 || resolution.y < 1 || resolution.z < 1 ||
        resolution.x > SparseVolumeMaxPageTableDim || resolution.y > SparseVolumeMaxPageTableDim ||
        resolution.z > SparseVolumeMaxPageTableDim) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const usize mipCount = frame.mipPageOffsets.Size();
    if (mipCount < 1 || mipCount > usize(SparseVolumeMaxMipCount) ||
        frame.mipPageCounts.Size() != mipCount) {
        return SvtCorrupt();
    }

    const usize pageCount = frame.pageCoords.Size();
    if (frame.tileIndices.Size() != pageCount || frame.parentIndices.Size() != pageCount) {
        return SvtCorrupt();
    }

    // page는 맨 위 mip부터 빈틈없이 이어진다.
    uint64 expectedOffset = 0;
    for (usize level = mipCount; level-- > 0;) {
        if (frame.mipPageOffsets[level] != expectedOffset) {
            return SvtCorrupt();
        }

        expectedOffset += frame.mipPageCounts[level];
    }

    if (expectedOffset != pageCount) {
        return SvtCorrupt();
    }

    const uint32 topCount = frame.mipPageCounts[mipCount - 1];
    if (topCount > 1) {
        return SvtCorrupt();
    }

    const uint32 tileCount = uint32(frame.voxelCountsA.Size());
    if (topCount == 1 && frame.tileIndices[0] != 0) {
        return SvtCorrupt();
    }

    for (usize level = 0; level < mipCount; ++level) {
        const uint32 first = frame.mipPageOffsets[level];
        const uint32 last = first + frame.mipPageCounts[level];
        const IntVec3 extent(SvtMipExtent(resolution.x, level), SvtMipExtent(resolution.y, level),
                             SvtMipExtent(resolution.z, level));
        for (uint32 page = first; page < last; ++page) {
            if (frame.tileIndices[page] >= tileCount) {
                return SvtCorrupt();
            }

            const IntVec3 coord = UnpackSparseVolumePageCoord(frame.pageCoords[page]);
            if (coord.x >= extent.x || coord.y >= extent.y || coord.z >= extent.z) {
                return SvtCorrupt();
            }

            const uint32 parent = frame.parentIndices[page];
            if (level + 1 == mipCount) {
                if (parent != SparseVolumeNoParent) {
                    return SvtCorrupt();
                }

                continue;
            }

            const uint32 aboveFirst = frame.mipPageOffsets[level + 1];
            if (parent < aboveFirst || parent >= aboveFirst + frame.mipPageCounts[level + 1]) {
                return SvtCorrupt();
            }
        }
    }

    if (frame.tileDataOffsets.Size() != usize(tileCount) + 1 || frame.tileDataOffsets[0] != 0) {
        return SvtCorrupt();
    }

    for (uint32 tile = 0; tile < tileCount; ++tile) {
        if (frame.tileDataOffsets[tile + 1] < frame.tileDataOffsets[tile]) {
            return SvtCorrupt();
        }
    }

    if (frame.firstStreamingTile != topCount || frame.firstStreamingTile > tileCount) {
        return SvtCorrupt();
    }

    const uint32 rootBytes =
        SparseVolumeRootTileBytes(frame.tileDataOffsets, frame.firstStreamingTile);
    if (frame.rootBytes != rootBytes ||
        frame.streamableBytes != uint64(frame.tileDataOffsets[tileCount]) - rootBytes) {
        return SvtCorrupt();
    }

    const uint32 bytesA = SparseVolumeVoxelBytes(frame.formatA);
    const uint32 bytesB = SparseVolumeVoxelBytes(frame.formatB);
    const uint32 occupancy = (bytesA > 0 ? SparseVolumeOccupancyBytesPerPaddedTile : 0) +
                             (bytesB > 0 ? SparseVolumeOccupancyBytesPerPaddedTile : 0);
    for (uint32 tile = 0; tile < tileCount; ++tile) {
        const uint64 size = uint64(frame.tileDataOffsets[tile + 1]) - frame.tileDataOffsets[tile];
        const uint64 used = uint64(occupancy) + uint64(frame.voxelCountsA[tile]) * bytesA;
        if (used > size || (bytesA == 0 && frame.voxelCountsA[tile] != 0)) {
            return SvtCorrupt();
        }

        const uint64 rest = size - used;
        if ((bytesB == 0 && rest != 0) || (bytesB > 0 && rest % bytesB != 0)) {
            return SvtCorrupt();
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::graphics

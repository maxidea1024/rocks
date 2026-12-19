#include <Texture/SparseVolumeTextureData.h>

#include <Core/Math/Float16.h>

// SVT 쿠킹 데이터 함수다(Docs/Design/Renderer 48.7절 1·2 — UE SparseVolumeTextureUtility.cpp·
// SparseVolumeTexture.cpp의 FHeader·GetTileInfo).
namespace rocks {

using graphics::PixelFormat;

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

// 32 bit 묶음의 [shift, shift + width) bit를 field로 바꾼다.
void SvtSetBits(uint32& packed, uint32 field, uint32 mask) noexcept {
    packed = (packed & ~mask) | (field & mask);
}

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
    const IntVec3 round(SparseVolumeTileSize - 1, SparseVolumeTileSize - 1,
                        SparseVolumeTileSize - 1);
    return (virtualMax + round) / SparseVolumeTileSize;
}

Result<void> SvtCorrupt() noexcept {
    return Result<void>::Failure(ErrorCode::CorruptData);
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

    return graphics::GetPixelFormatInfo(format).blockBytes;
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
    header.pageTableAabbMin = aabbMin / SparseVolumeTileSize;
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
        ((header.virtualAabbMin / SparseVolumeTileSize) / alignment) * alignment;
    header.pageTableResolution =
        SvtRoundUpToPowerOfTwo(SvtPageAabbMax(header.virtualAabbMax) - header.pageTableAabbMin);
    header.pageTableAabbMax = header.pageTableAabbMin + header.pageTableResolution;
    return Result<void>::Success();
}

Result<void> ValidateSparseVolumeTextureHeader(const SparseVolumeTextureHeader& header) noexcept {
    for (int32 attribute = 0; attribute < SparseVolumeAttributeCount; ++attribute) {
        const uint8 number = attribute == 0 ? header.formatA : header.formatB;
        auto format = graphics::PixelFormatFromNumber(number);
        if (!format || !IsSparseVolumeTextureFormat(format.Value())) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    const IntVec3& resolution = header.pageTableResolution;
    if (resolution.x < 1 || resolution.y < 1 || resolution.z < 1 ||
        resolution.x > SparseVolumeMaxPageTableDim || resolution.y > SparseVolumeMaxPageTableDim ||
        resolution.z > SparseVolumeMaxPageTableDim) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const int64 bytes = int64(resolution.x) * int64(resolution.y) * int64(resolution.z) * 4;
    if (bytes > SparseVolumeMaxResourceBytes) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

int32 SparseVolumeTextureMipCount(const IntVec3& aabbMin, const IntVec3& aabbMax) noexcept {
    const SparseVolumeTextureHeader header = MakeSparseVolumeTextureHeader(
        aabbMin, aabbMax, PixelFormat::Unknown, PixelFormat::Unknown, Vec4(), Vec4());
    IntVec3 resolution = header.pageTableResolution;
    int32 levels = 1;
    while (resolution.x > 1 || resolution.y > 1 || resolution.z > 1) {
        resolution = resolution / 2;
        ++levels;
    }
    return levels;
}

uint32 SparseVolumeRootTileBytes(const SparseVolumeTextureTileStreaming& streaming) noexcept {
    if (streaming.tileDataOffsets.IsEmpty()) {
        return 0;
    }

    return streaming.tileDataOffsets[streaming.firstStreamingTile] - streaming.tileDataOffsets[0];
}

SparseVolumeTextureTileLayout
SparseVolumeTileLayoutOf(const SparseVolumeTextureTileStreaming& streaming, uint32 tile,
                         uint32 voxelBytesA, uint32 voxelBytesB) noexcept {
    const uint32 countA = streaming.voxelCountsA[tile];
    const uint32 occupancy = SparseVolumeOccupancyBytesPerPaddedTile;
    SparseVolumeTextureTileLayout layout;
    layout.offset = streaming.tileDataOffsets[tile];
    layout.size = streaming.tileDataOffsets[tile + 1] - layout.offset;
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
    if (tile >= streaming.firstStreamingTile) {
        layout.offset -= streaming.tileDataOffsets[streaming.firstStreamingTile];
    }
    return layout;
}

Result<void> ValidateSparseVolumeTextureFrame(const SparseVolumeTextureFrameData& frame) noexcept {
    auto header = ValidateSparseVolumeTextureHeader(frame.header);
    if (!header) {
        return header;
    }

    const SparseVolumeTexturePageTopology& topology = frame.topology;
    const usize mipCount = topology.mips.Size();
    if (frame.mipCount < 1 || usize(frame.mipCount) != mipCount) {
        return SvtCorrupt();
    }

    const usize pageCount = topology.pageCoords.Size();
    if (topology.tileIndices.Size() != pageCount || topology.parentIndices.Size() != pageCount) {
        return SvtCorrupt();
    }

    // page는 맨 위 mip부터 빈틈없이 이어진다.
    uint64 expectedOffset = 0;
    for (usize level = mipCount; level-- > 0;) {
        const SparseVolumeTextureMipPages& mip = topology.mips[level];
        if (mip.pageOffset != expectedOffset) {
            return SvtCorrupt();
        }
        expectedOffset += mip.pageCount;
    }
    if (expectedOffset != pageCount) {
        return SvtCorrupt();
    }

    const SparseVolumeTextureMipPages& top = topology.mips[mipCount - 1];
    if (top.pageCount > 1) {
        return SvtCorrupt();
    }

    const SparseVolumeTextureTileStreaming& streaming = frame.streaming;
    const uint32 tileCount = SparseVolumeTileCount(streaming);
    if (top.pageCount == 1 && topology.tileIndices[0] != 0) {
        return SvtCorrupt();
    }

    for (usize level = 0; level < mipCount; ++level) {
        const SparseVolumeTextureMipPages& mip = topology.mips[level];
        for (uint32 page = mip.pageOffset; page < mip.pageOffset + mip.pageCount; ++page) {
            if (topology.tileIndices[page] >= tileCount) {
                return SvtCorrupt();
            }

            const uint32 parent = topology.parentIndices[page];
            if (level + 1 == mipCount) {
                if (parent != SparseVolumeNoParent) {
                    return SvtCorrupt();
                }
                continue;
            }

            const SparseVolumeTextureMipPages& above = topology.mips[level + 1];
            if (parent < above.pageOffset || parent >= above.pageOffset + above.pageCount) {
                return SvtCorrupt();
            }
        }
    }

    if (streaming.tileDataOffsets.Size() != usize(tileCount) + 1 ||
        streaming.tileDataOffsets[0] != 0) {
        return SvtCorrupt();
    }
    for (uint32 tile = 0; tile < tileCount; ++tile) {
        if (streaming.tileDataOffsets[tile + 1] < streaming.tileDataOffsets[tile]) {
            return SvtCorrupt();
        }
    }
    if (streaming.firstStreamingTile != top.pageCount || streaming.firstStreamingTile > tileCount) {
        return SvtCorrupt();
    }

    const uint32 rootBytes = SparseVolumeRootTileBytes(streaming);
    if (frame.rootData.Size() != rootBytes ||
        frame.streamableBytes != uint64(streaming.tileDataOffsets[tileCount]) - rootBytes) {
        return SvtCorrupt();
    }

    const uint32 bytesA = SparseVolumeVoxelBytes(SparseVolumeAttributeFormat(frame.header, 0));
    const uint32 bytesB = SparseVolumeVoxelBytes(SparseVolumeAttributeFormat(frame.header, 1));
    const uint32 occupancy = (bytesA > 0 ? SparseVolumeOccupancyBytesPerPaddedTile : 0) +
                             (bytesB > 0 ? SparseVolumeOccupancyBytesPerPaddedTile : 0);
    for (uint32 tile = 0; tile < tileCount; ++tile) {
        const uint64 size =
            uint64(streaming.tileDataOffsets[tile + 1]) - streaming.tileDataOffsets[tile];
        const uint64 used = uint64(occupancy) + uint64(streaming.voxelCountsA[tile]) * bytesA;
        if (used > size || (bytesA == 0 && streaming.voxelCountsA[tile] != 0)) {
            return SvtCorrupt();
        }
        const uint64 rest = size - used;
        if ((bytesB == 0 && rest != 0) || (bytesB > 0 && rest % bytesB != 0)) {
            return SvtCorrupt();
        }
    }

    return Result<void>::Success();
}

} // namespace rocks

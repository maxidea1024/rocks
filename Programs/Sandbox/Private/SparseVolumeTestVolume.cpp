#include "SparseVolumeTestVolume.h"

#include <Core/Math/MathUtility.h>
#include <string.h>

namespace sandbox {

namespace {

using namespace rocks;

constexpr int32 TileSize = graphics::SparseVolumeTileSize;
constexpr int32 PaddedSize = graphics::SparseVolumeTilePaddedSize;
constexpr int32 PaddedVoxels = graphics::SparseVolumeVoxelsPerPaddedTile;
constexpr uint32 OccupancyBytes = graphics::SparseVolumeOccupancyBytesPerPaddedTile;
constexpr usize MaxVoxelBytes = 16;

uint32 Mix(uint32 hash, int32 value) noexcept {
    hash ^= static_cast<uint32>(value);
    hash *= 16777619u;
    return hash ^ (hash >> 15u);
}

uint32 VoxelHash(const IntVec3& coord, int32 mip, int32 salt) noexcept {
    return Mix(Mix(Mix(Mix(Mix(2166136261u, coord.x), coord.y), coord.z), mip), salt);
}

int32 AddressAxis(int32 value, int32 size, uint32 mode) noexcept {
    if (mode == 0) {
        return math::Clamp(value, 0, size - 1);
    }

    const int32 period = mode == 1 ? size : 2 * size;
    const int32 wrapped = ((value % period) + period) % period;
    return wrapped < size ? wrapped : period - 1 - wrapped;
}

double AddressAxis(double value, uint32 mode) noexcept {
    if (mode == 0) {
        // 셰이더와 같은 끝이다(SparseVolumeTextureCommon.rsh).
        return math::Clamp(value, 0.0, 1.0 - 1.0 / 65536.0);
    }

    if (mode == 1) {
        return value - math::Floor(value);
    }

    const double half = value * 0.5;
    return 1.0 - math::Abs((half - math::Floor(half)) * 2.0 - 1.0);
}

int32 PageIndex(const IntVec3& page) noexcept {
    return page.x +
           SparseVolumeTestVolume::PageSide * (page.y + SparseVolumeTestVolume::PageSide * page.z);
}

int32 PaddedIndex(int32 x, int32 y, int32 z) noexcept {
    return x + PaddedSize * (y + PaddedSize * z);
}

} // namespace

SparseVolumeTestVolume::SparseVolumeTestVolume(Allocator& allocator) noexcept
    : pageCoords_(allocator), tileIndices_(allocator), parentIndices_(allocator),
      tileDataOffsets_(allocator), voxelCountsA_(allocator), root_(allocator),
      streamable_(allocator), tiles_{Array<uint8>(allocator), Array<uint8>(allocator)} {
}

graphics::PixelFormat SparseVolumeTestVolume::Format(int32 attribute) const noexcept {
    return attribute == 0 ? shape_.formatA : shape_.formatB;
}

IntVec3 SparseVolumeTestVolume::MipResolution(int32 mip) const noexcept {
    return IntVec3(math::Max(1, shape_.resolution.x >> mip),
                   math::Max(1, shape_.resolution.y >> mip),
                   math::Max(1, shape_.resolution.z >> mip));
}

IntVec3 SparseVolumeTestVolume::Address(const IntVec3& coord, int32 mip) const noexcept {
    const IntVec3 size = MipResolution(mip);
    return IntVec3(AddressAxis(coord.x, size.x, shape_.addressModes[0]),
                   AddressAxis(coord.y, size.y, shape_.addressModes[1]),
                   AddressAxis(coord.z, size.z, shape_.addressModes[2]));
}

// page는 그 mip page table 안 좌표다. root 아래 page는 부모가 있을 때만, 넷 중 셋 정도 있다.
bool SparseVolumeTestVolume::PagePresent(int32 mip, const IntVec3& page) const noexcept {
    if (mip == RootMip) {
        return true;
    }

    const IntVec3 size = MipResolution(mip);
    const IntVec3 first((shape_.pageOffset.x >> mip) + page.x,
                        (shape_.pageOffset.y >> mip) + page.y,
                        (shape_.pageOffset.z >> mip) + page.z);
    if (first.x * TileSize >= size.x || first.y * TileSize >= size.y ||
        first.z * TileSize >= size.z) {
        return false;
    }

    return VoxelHash(page, mip, 77) % 4u != 0 &&
           PagePresent(mip + 1, IntVec3(page.x >> 1, page.y >> 1, page.z >> 1));
}

void SparseVolumeTestVolume::WriteVoxel(uint8* bytes, int64 index, const IntVec3& coord, int32 mip,
                                        int32 attribute) const noexcept {
    const Vec4& fallback = attribute == 0 ? shape_.fallbackA : shape_.fallbackB;
    const IntVec3 voxel = Address(coord, mip);
    const IntVec3 page(voxel.x / TileSize - (shape_.pageOffset.x >> mip),
                       voxel.y / TileSize - (shape_.pageOffset.y >> mip),
                       voxel.z / TileSize - (shape_.pageOffset.z >> mip));
    const int32 side = PageSide >> mip;
    const bool inside = page.x >= 0 && page.y >= 0 && page.z >= 0 && page.x < side &&
                        page.y < side && page.z < side && PagePresent(mip, page);
    const uint32 hash = VoxelHash(voxel, mip, attribute);
    // 다섯에 하나는 빈 voxel(fallback)이다.
    if (!inside || hash % 5u == 0) {
        graphics::WriteSparseVolumeVoxel(bytes, index, Format(attribute), fallback);
        return;
    }

    constexpr float ByteScale = 1.0f / 255.0f;
    const Vec4 value(static_cast<float>(hash & 0xFFu) * ByteScale,
                     static_cast<float>((hash >> 8u) & 0xFFu) * ByteScale,
                     static_cast<float>((hash >> 16u) & 0xFFu) * ByteScale,
                     static_cast<float>(hash >> 24u) * ByteScale);
    graphics::WriteSparseVolumeVoxel(bytes, index, Format(attribute), value);
}

bool SparseVolumeTestVolume::Build(const SparseVolumeTestShape& shape) noexcept {
    shape_ = shape;
    if (!tileDataOffsets_.TryPushBack(0)) {
        return false;
    }

    // page는 root부터 아래 mip 순서이고 page마다 tile 하나다.
    for (int32 mip = RootMip; mip >= 0; --mip) {
        const int32 side = PageSide >> mip;
        mips_[mip].pageOffset = static_cast<uint32>(pageCoords_.Size());
        for (int32 z = 0; z < side; ++z) {
            for (int32 y = 0; y < side; ++y) {
                for (int32 x = 0; x < side; ++x) {
                    const IntVec3 page(x, y, z);
                    tileOfPage_[mip][PageIndex(page)] = -1;
                    if (!PagePresent(mip, page)) {
                        continue;
                    }

                    const int32 tile = static_cast<int32>(pageCoords_.Size());
                    tileOfPage_[mip][PageIndex(page)] = tile;
                    const uint32 parent =
                        mip == RootMip
                            ? graphics::SparseVolumeNoParent
                            : static_cast<uint32>(
                                  tileOfPage_[mip + 1][PageIndex(IntVec3(x >> 1, y >> 1, z >> 1))]);
                    if (!pageCoords_.TryPushBack(graphics::PackSparseVolumePageCoord(page)) ||
                        !tileIndices_.TryPushBack(static_cast<uint32>(tile)) ||
                        !parentIndices_.TryPushBack(parent)) {
                        return false;
                    }
                }
            }
        }

        mips_[mip].pageCount = static_cast<uint32>(pageCoords_.Size()) - mips_[mip].pageOffset;
    }

    for (int32 mip = RootMip; mip >= 0; --mip) {
        for (uint32 page = 0; page < mips_[mip].pageCount; ++page) {
            const uint32 tile = mips_[mip].pageOffset + page;
            const IntVec3 coord = graphics::UnpackSparseVolumePageCoord(pageCoords_[tile]);
            const IntVec3 first(((shape_.pageOffset.x >> mip) + coord.x) * TileSize - 1,
                                ((shape_.pageOffset.y >> mip) + coord.y) * TileSize - 1,
                                ((shape_.pageOffset.z >> mip) + coord.z) * TileSize - 1);
            Array<uint8>& stream = tile == 0 ? root_ : streamable_;
            uint32 counts[graphics::SparseVolumeAttributeCount] = {};
            const usize start = stream.Size();
            usize voxelStart = start;
            for (int32 attribute = 0; attribute < graphics::SparseVolumeAttributeCount;
                 ++attribute) {
                voxelStart +=
                    Format(attribute) == graphics::PixelFormat::Unknown ? 0u : OccupancyBytes;
            }

            if (!stream.TryResize(voxelStart)) {
                return false;
            }

            memset(stream.Data() + start, 0, voxelStart - start);
            usize occupancyStart = start;
            for (int32 attribute = 0; attribute < graphics::SparseVolumeAttributeCount;
                 ++attribute) {
                const usize voxelBytes = graphics::SparseVolumeVoxelBytes(Format(attribute));
                if (voxelBytes == 0) {
                    continue;
                }

                uint8 empty[MaxVoxelBytes] = {};
                graphics::WriteSparseVolumeVoxel(empty, 0, Format(attribute),
                                                 attribute == 0 ? shape_.fallbackA
                                                                : shape_.fallbackB);
                const usize tileStart = tiles_[attribute].Size();
                if (!tiles_[attribute].TryResize(tileStart + PaddedVoxels * voxelBytes)) {
                    return false;
                }

                uint8* padded = tiles_[attribute].Data() + tileStart;
                memset(padded, 0, PaddedVoxels * voxelBytes);
                for (int32 index = 0; index < PaddedVoxels; ++index) {
                    const IntVec3 offset(index % PaddedSize, index / PaddedSize % PaddedSize,
                                         index / (PaddedSize * PaddedSize));
                    WriteVoxel(padded, index, first + offset, mip, attribute);
                    const uint8* voxel = padded + static_cast<usize>(index) * voxelBytes;
                    if (memcmp(voxel, empty, voxelBytes) == 0) {
                        continue;
                    }

                    stream[occupancyStart + static_cast<usize>(index) / 8u] |=
                        static_cast<uint8>(1u << (static_cast<uint32>(index) % 8u));
                    ++counts[attribute];
                    for (usize byte = 0; byte < voxelBytes; ++byte) {
                        if (!stream.TryPushBack(voxel[byte])) {
                            return false;
                        }
                    }
                }

                occupancyStart += OccupancyBytes;
            }

            if (!voxelCountsA_.TryPushBack(static_cast<uint16>(counts[0])) ||
                !tileDataOffsets_.TryPushBack(
                    static_cast<uint32>(root_.Size() + streamable_.Size()))) {
                return false;
            }
        }
    }

    render::RenderSparseVolumeTextureFrameDesc& frame = rootOnlyFrame_;
    frame.pageTableResolution = IntVec3(PageSide, PageSide, PageSide);
    frame.pageTableAabbMin = shape_.pageOffset;
    frame.mips = mips_;
    frame.pageCoords = pageCoords_.View();
    frame.tileIndices = tileIndices_.View();
    frame.parentIndices = parentIndices_.View();
    frame.tileDataOffsets = tileDataOffsets_.View();
    frame.voxelCountsA = voxelCountsA_.View();
    frame.firstStreamingTile = 1;
    frame.rootData = root_.View();
    frame.streamableBytes = streamable_.Size();
    allMipsFrame_ = frame;
    allMipsFrame_.streamable = streamable_.View();
    return true;
}

render::RenderSparseVolumeTextureDesc
SparseVolumeTestVolume::Desc(render::RenderSparseVolumeTextureResidency residency) const noexcept {
    render::RenderSparseVolumeTextureDesc desc;
    desc.volumeResolution = shape_.resolution;
    desc.formatA = shape_.formatA;
    desc.formatB = shape_.formatB;
    desc.fallbackA = shape_.fallbackA;
    desc.fallbackB = shape_.fallbackB;
    desc.residency = residency;
    const bool rootOnly = residency == render::RenderSparseVolumeTextureResidency::RootOnly;
    desc.frames = Span<const render::RenderSparseVolumeTextureFrameDesc>(
        rootOnly ? &rootOnlyFrame_ : &allMipsFrame_, 1);
    return desc;
}

int32 SparseVolumeTestVolume::TileAt(int32 mip, const IntVec3& page) const noexcept {
    const int32 side = PageSide >> mip;
    const bool inside = page.x >= 0 && page.y >= 0 && page.z >= 0 && page.x < side &&
                        page.y < side && page.z < side;
    return inside ? tileOfPage_[mip][PageIndex(page)] : -1;
}

Span<const uint8> SparseVolumeTestVolume::TileBytes(int32 tile, int32 attribute) const noexcept {
    const usize bytes = PaddedVoxels * graphics::SparseVolumeVoxelBytes(Format(attribute));
    return Span<const uint8>(tiles_[attribute].Data() + static_cast<usize>(tile) * bytes, bytes);
}

Vec4 SparseVolumeTestVolume::Load(const IntVec3& coord, int32 mip, int32 attribute) const noexcept {
    if (Format(attribute) == graphics::PixelFormat::Unknown) {
        return Vec4{};
    }

    const IntVec3 voxel = Address(coord, mip);
    const IntVec3 page(voxel.x / TileSize - (shape_.pageOffset.x >> mip),
                       voxel.y / TileSize - (shape_.pageOffset.y >> mip),
                       voxel.z / TileSize - (shape_.pageOffset.z >> mip));
    const int32 tile = TileAt(mip, page);
    if (tile < 0) {
        return graphics::QuantizeSparseVolumeVoxel(
            Format(attribute), attribute == 0 ? shape_.fallbackA : shape_.fallbackB);
    }

    return graphics::ReadSparseVolumeVoxel(
        TileBytes(tile, attribute).Data(),
        PaddedIndex(voxel.x % TileSize + 1, voxel.y % TileSize + 1, voxel.z % TileSize + 1),
        Format(attribute));
}

// position은 덧댄 tile 안 연속 voxel 좌표다(voxel i의 중심은 i + 0.5).
Vec4 SparseVolumeTestVolume::Filter(int32 tile, const Vec3d& position,
                                    int32 attribute) const noexcept {
    const Vec3d corner = position - Vec3d(0.5, 0.5, 0.5);
    const IntVec3 low(static_cast<int32>(math::Floor(corner.x)),
                      static_cast<int32>(math::Floor(corner.y)),
                      static_cast<int32>(math::Floor(corner.z)));
    const Vec3d fraction = corner - Vec3d(low.x, low.y, low.z);
    const Span<const uint8> bytes = TileBytes(tile, attribute);
    double sum[4] = {};
    for (int32 index = 0; index < 8; ++index) {
        const int32 x = index & 1;
        const int32 y = (index >> 1) & 1;
        const int32 z = index >> 2;
        const double weight = (x != 0 ? fraction.x : 1.0 - fraction.x) *
                              (y != 0 ? fraction.y : 1.0 - fraction.y) *
                              (z != 0 ? fraction.z : 1.0 - fraction.z);
        const int32 voxel = PaddedIndex(math::Clamp(low.x + x, 0, PaddedSize - 1),
                                        math::Clamp(low.y + y, 0, PaddedSize - 1),
                                        math::Clamp(low.z + z, 0, PaddedSize - 1));
        const Vec4 value = graphics::ReadSparseVolumeVoxel(bytes.Data(), voxel, Format(attribute));
        sum[0] += weight * value.x;
        sum[1] += weight * value.y;
        sum[2] += weight * value.z;
        sum[3] += weight * value.w;
    }

    return Vec4(static_cast<float>(sum[0]), static_cast<float>(sum[1]), static_cast<float>(sum[2]),
                static_cast<float>(sum[3]));
}

Vec4 SparseVolumeTestVolume::Sample(const Vec3d& uvw, int32 mip, int32 residentMip,
                                    int32 attribute) const noexcept {
    if (Format(attribute) == graphics::PixelFormat::Unknown) {
        return Vec4{};
    }

    const Vec3d position(AddressAxis(uvw.x, shape_.addressModes[0]) * shape_.resolution.x,
                         AddressAxis(uvw.y, shape_.addressModes[1]) * shape_.resolution.y,
                         AddressAxis(uvw.z, shape_.addressModes[2]) * shape_.resolution.z);
    const auto pageAt = [&](int32 level) noexcept {
        const double scale = 1.0 / static_cast<double>(TileSize << level);
        return Vec3d(position.x * scale - (shape_.pageOffset.x >> level),
                     position.y * scale - (shape_.pageOffset.y >> level),
                     position.z * scale - (shape_.pageOffset.z >> level));
    };
    const auto cell = [](const Vec3d& page) noexcept {
        return IntVec3(static_cast<int32>(math::Floor(page.x)),
                       static_cast<int32>(math::Floor(page.y)),
                       static_cast<int32>(math::Floor(page.z)));
    };
    if (TileAt(mip, cell(pageAt(mip))) < 0) {
        return graphics::QuantizeSparseVolumeVoxel(
            Format(attribute), attribute == 0 ? shape_.fallbackA : shape_.fallbackB);
    }

    const Vec3d page = pageAt(residentMip);
    const IntVec3 index = cell(page);
    const Vec3d inside = (page - Vec3d(index.x, index.y, index.z)) * static_cast<double>(TileSize);
    return Filter(TileAt(residentMip, index), inside + Vec3d(1.0, 1.0, 1.0), attribute);
}

} // namespace sandbox

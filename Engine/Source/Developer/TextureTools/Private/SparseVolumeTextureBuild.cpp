#include "SparseVolumeTextureBuildInternal.h"

#include <Base/NumericLimits.h>
#include <TextureTools/SparseVolumeTextureBuild.h>

#include <Core/Containers/HashMap.h>
#include <Core/Hash/TypeHash.h>

#include <string.h>

// sparse volume texture 빌더다(Docs/Design/Renderer 48.7절 4 — UE SparseVolumeTextureData.cpp
// Create·CreateFromDense·Load·GenerateMipMaps·GenerateBorderVoxels·BuildDerivedData·
// FDerivedTextureData::Build, SparseVolumeTexture.cpp FResources::Build·CompressTiles).
namespace rocks {

using graphics::PixelFormat;

namespace {

constexpr int32 SvtbTile = graphics::SparseVolumeTileSize;
constexpr int32 SvtbBorder = graphics::SparseVolumeTileBorder;
constexpr int32 SvtbPadded = graphics::SparseVolumeTilePaddedSize;
constexpr int64 SvtbPaddedVoxels = graphics::SparseVolumeVoxelsPerPaddedTile;
constexpr uint32 SvtbNone = NumericLimits<uint32>::Max();

// 속성 둘의 형식·voxel byte·양자화 fallback 바이트다.
struct SvtbFormats {
    PixelFormat format[graphics::SparseVolumeAttributeCount] = {};
    uint32 bytes[graphics::SparseVolumeAttributeCount] = {};
    uint8 nullValue[graphics::SparseVolumeAttributeCount][16] = {};
};

SvtbFormats SvtbFormatsOf(const SparseVolumeTextureHeader& header) noexcept {
    SvtbFormats formats;
    for (int32 attribute = 0; attribute < graphics::SparseVolumeAttributeCount; ++attribute) {
        formats.format[attribute] = SparseVolumeAttributeFormat(header, attribute);
        formats.bytes[attribute] = graphics::SparseVolumeVoxelBytes(formats.format[attribute]);
        graphics::WriteSparseVolumeVoxel(formats.nullValue[attribute], 0, formats.format[attribute],
                                         SparseVolumeAttributeFallback(header, attribute));
    }

    return formats;
}

bool SvtbInBounds(const IntVec3& point, const IntVec3& minimum, const IntVec3& maximum) noexcept {
    return point.x >= minimum.x && point.y >= minimum.y && point.z >= minimum.z &&
           point.x < maximum.x && point.y < maximum.y && point.z < maximum.z;
}

IntVec3 SvtbShift(const IntVec3& value, int32 shift) noexcept {
    return IntVec3(value.x >> shift, value.y >> shift, value.z >> shift);
}

// max(1, value >> shift)이다(UE ShiftRightAndMax).
IntVec3 SvtbShiftMax(const IntVec3& value, int32 shift) noexcept {
    const IntVec3 shifted = SvtbShift(value, shift);
    return IntVec3(shifted.x > 1 ? shifted.x : 1, shifted.y > 1 ? shifted.y : 1,
                   shifted.z > 1 ? shifted.z : 1);
}

int64 SvtbLinear(const IntVec3& coord, const IntVec3& resolution) noexcept {
    return (int64(coord.z) * resolution.y + coord.y) * resolution.x + coord.x;
}

int64 SvtbVolume(const IntVec3& resolution) noexcept {
    return int64(resolution.x) * resolution.y * resolution.z;
}

// 덧댄 tile 안 voxel index다(local은 −1..16).
int64 SvtbPaddedIndex(uint32 tile, const IntVec3& local) noexcept {
    const IntVec3 padded(local.x + SvtbBorder, local.y + SvtbBorder, local.z + SvtbBorder);
    return int64(tile) * SvtbPaddedVoxels + (int64(padded.z) * SvtbPadded + padded.y) * SvtbPadded +
           padded.x;
}

IntVec3 SvtbModTile(const IntVec3& coord) noexcept {
    return IntVec3(coord.x % SvtbTile, coord.y % SvtbTile, coord.z % SvtbTile);
}

int32 SvtbAddress(int32 value, int32 width, TextureAddress mode) noexcept {
    switch (mode) {
    case TextureAddress::Wrap:
        return (value % width + width) % width;
    case TextureAddress::Clamp:
        return value < 0 ? 0 : (value >= width ? width - 1 : value);
    case TextureAddress::Mirror: {
        const int32 twice = width + width;
        const int32 wrapped = (value % twice + twice) % twice;
        return wrapped < width ? wrapped : (width - 1) - (wrapped - width);
    }
    default:
        return value;
    }
}

// mip의 page table AABB다. 최소는 mip 0 최소 >> mip, 해상도는 max(1, 해상도 >> mip)다(UE는 최대도
// max(1, 최대 >> mip)로 따로 잡아 최소가 0이 아닐 때 해상도와 어긋날 수 있다 — 같은 해상도로
// 맞춘다).
struct SvtbMipBox {
    IntVec3 minimum;
    IntVec3 resolution;
};

SvtbMipBox SvtbMipBoxOf(const SparseVolumeTextureHeader& header, int32 mip) noexcept {
    return SvtbMipBox{SvtbShift(header.pageTableAabbMin, mip),
                      SvtbShiftMax(header.pageTableResolution, mip)};
}

// 전역 page 좌표의 page table 항목이다(범위 밖이면 SvtbNone — UE ReadPageTable).
uint32 SvtbReadPageTable(const SparseVolumeTextureSource& source, const IntVec3& page,
                         int32 mip) noexcept {
    if (mip < 0 || usize(mip) >= source.mips.Size()) {
        return SvtbNone;
    }

    const SvtbMipBox box = SvtbMipBoxOf(source.header, mip);
    const IntVec3 maximum = box.minimum + box.resolution;
    if (!SvtbInBounds(page, box.minimum, maximum)) {
        return SvtbNone;
    }

    const int64 index = SvtbLinear(page - box.minimum, box.resolution);
    const Array<uint32>& table = source.mips[usize(mip)].pageTable;
    return usize(index) < table.Size() ? table[usize(index)] : SvtbNone;
}

Vec4 SvtbReadTileVoxel(const SparseVolumeTextureSource& source, uint32 tile, const IntVec3& local,
                       int32 mip, int32 attribute) noexcept {
    const SparseVolumeTextureSourceMip& level = source.mips[usize(mip)];
    const PixelFormat format = SparseVolumeAttributeFormat(source.header, attribute);
    if (tile >= level.tileCount || level.tileData[attribute].IsEmpty()) {
        return source.quantizedFallback[attribute];
    }

    return graphics::ReadSparseVolumeVoxel(level.tileData[attribute].Data(),
                                           SvtbPaddedIndex(tile, local), format);
}

void SvtbWriteTileVoxel(SparseVolumeTextureSource& source, uint32 tile, const IntVec3& local,
                        int32 mip, int32 attribute, const Vec4& value, int32 component) noexcept {
    SparseVolumeTextureSourceMip& level = source.mips[usize(mip)];
    if (tile >= level.tileCount || level.tileData[attribute].IsEmpty()) {
        return;
    }

    const PixelFormat format = SparseVolumeAttributeFormat(source.header, attribute);
    graphics::WriteSparseVolumeVoxel(level.tileData[attribute].Data(), SvtbPaddedIndex(tile, local),
                                     format, value, component);
}

// mip에 tileCount개 tile 바이트를 잡고 양자화 fallback으로 채운다.
Result<void> SvtbAllocateTiles(SparseVolumeTextureSourceMip& level, uint32 tileCount,
                               const SvtbFormats& formats) noexcept {
    level.tileCount = tileCount;
    for (int32 attribute = 0; attribute < graphics::SparseVolumeAttributeCount; ++attribute) {
        const uint32 bytes = formats.bytes[attribute];
        Array<uint8>& data = level.tileData[attribute];
        data.Clear();
        if (bytes == 0 || tileCount == 0) {
            continue;
        }

        auto resized = data.TryResize(usize(tileCount) * usize(SvtbPaddedVoxels) * bytes);
        if (!resized) {
            return resized;
        }

        for (usize voxel = 0; voxel < usize(tileCount) * usize(SvtbPaddedVoxels); ++voxel) {
            memcpy(data.Data() + voxel * bytes, formats.nullValue[attribute], bytes);
        }
    }

    return Result<void>::Success();
}

// page table의 표시(0이 아닌 값)를 선형 순서 번호 1..n으로 바꾸고 n을 돌려준다.
uint32 SvtbNumberPages(Array<uint32>& table) noexcept {
    uint32 next = 0;
    for (uint32& entry : table) {
        if (entry != 0) {
            entry = ++next;
        }
    }

    return next;
}

// 입력 검사·header·양자화 fallback·빈 mip 0 page table을 준비한다.
Result<void> SvtbBeginSource(const SparseVolumeTextureCreateInfo& info,
                             SparseVolumeTextureSource& out, SvtbFormats& formats) noexcept {
    out.mips.Clear();
    const IntVec3& minimum = info.aabbMin;
    const IntVec3& maximum = info.aabbMax;
    const bool emptyBox = minimum.x < 0 || minimum.y < 0 || minimum.z < 0 ||
                          minimum.x >= maximum.x || minimum.y >= maximum.y ||
                          minimum.z >= maximum.z;
    const bool noAttribute =
        info.formatA == PixelFormat::Unknown && info.formatB == PixelFormat::Unknown;
    if (emptyBox || noAttribute) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    out.header = MakeSparseVolumeTextureHeader(minimum, maximum, info.formatA, info.formatB,
                                               info.fallbackA, info.fallbackB);
    auto valid = ValidateSparseVolumeTextureHeader(out.header);
    if (!valid) {
        return valid;
    }

    formats = SvtbFormatsOf(out.header);
    for (int32 attribute = 0; attribute < graphics::SparseVolumeAttributeCount; ++attribute) {
        out.quantizedFallback[attribute] = graphics::ReadSparseVolumeVoxel(
            formats.nullValue[attribute], 0, formats.format[attribute]);
    }

    auto level = out.mips.TryEmplaceBack(out.mips.GetAllocator());
    if (!level) {
        return Result<void>::Failure(level.Error());
    }

    return level.Value()->pageTable.TryResize(usize(SvtbVolume(out.header.pageTableResolution)));
}

int64 SvtbPageOf(const SparseVolumeTextureHeader& header, const IntVec3& coord) noexcept {
    const IntVec3 page = coord / SvtbTile - header.pageTableAabbMin;
    return SvtbLinear(page, header.pageTableResolution);
}

// provider 방문 둘(표시·쓰기)이다.
class SvtbMarkVisitor final : public SparseVolumeTextureVoxelVisitor {
public:
    explicit SvtbMarkVisitor(SparseVolumeTextureSource& source) noexcept : source_(source) {
    }

    void OnVoxel(const IntVec3& coord, int32 attribute, int32 component,
                 float value) noexcept override {
        const SparseVolumeTextureHeader& header = source_.header;
        if (attribute < 0 || attribute >= graphics::SparseVolumeAttributeCount || component < 0 ||
            component > 3 || !SvtbInBounds(coord, header.virtualAabbMin, header.virtualAabbMax)) {
            invalid = true;
            return;
        }

        const Vec4& fallback = SparseVolumeAttributeFallback(header, attribute);
        const float values[4] = {fallback.x, fallback.y, fallback.z, fallback.w};
        if (value != values[component]) {
            source_.mips[0].pageTable[usize(SvtbPageOf(header, coord))] = 1;
        }
    }

    bool invalid = false;

private:
    SparseVolumeTextureSource& source_;
};

class SvtbWriteVisitor final : public SparseVolumeTextureVoxelVisitor {
public:
    explicit SvtbWriteVisitor(SparseVolumeTextureSource& source) noexcept : source_(source) {
    }

    void OnVoxel(const IntVec3& coord, int32 attribute, int32 component,
                 float value) noexcept override {
        const SparseVolumeTextureHeader& header = source_.header;
        if (attribute < 0 || attribute >= graphics::SparseVolumeAttributeCount || component < 0 ||
            component > 3 || !SvtbInBounds(coord, header.virtualAabbMin, header.virtualAabbMax)) {
            invalid = true;
            return;
        }

        const uint32 entry = source_.mips[0].pageTable[usize(SvtbPageOf(header, coord))];
        if (entry != 0) {
            SvtbWriteTileVoxel(source_, entry - 1, SvtbModTile(coord), 0, attribute,
                               Vec4(value, value, value, value), component);
        }
    }

    bool invalid = false;

private:
    SparseVolumeTextureSource& source_;
};

Result<void> SvtbInvalid(SparseVolumeTextureSource& out) noexcept {
    out.mips.Clear();
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

template <typename T>
Result<void> SvtbFail(SparseVolumeTextureSource& out, const Result<T>& failed) noexcept {
    out.mips.Clear();
    return Result<void>::Failure(failed.Error());
}

// mip의 할당된 page(로컬 좌표) 목록이다.
Result<void> SvtbCollectPages(const SparseVolumeTextureSource& source, int32 mip,
                              Array<IntVec3>& pages) noexcept {
    pages.Clear();
    const SvtbMipBox box = SvtbMipBoxOf(source.header, mip);
    const Array<uint32>& table = source.mips[usize(mip)].pageTable;
    for (int32 z = 0; z < box.resolution.z; ++z) {
        for (int32 y = 0; y < box.resolution.y; ++y) {
            for (int32 x = 0; x < box.resolution.x; ++x) {
                const IntVec3 page(x, y, z);
                if (table[usize(SvtbLinear(page, box.resolution))] == 0) {
                    continue;
                }

                auto pushed = pages.TryPushBack(page);
                if (!pushed) {
                    return pushed;
                }
            }
        }
    }

    return Result<void>::Success();
}

// mip의 page 테두리를 주소 방식으로 읽은 이웃 voxel로 채운다(UE GenerateBorderVoxels).
void SvtbWriteBorders(SparseVolumeTextureSource& source, int32 mip, Span<const IntVec3> pages,
                      const SparseVolumeTextureAddressing& addressing) noexcept {
    const SvtbMipBox box = SvtbMipBoxOf(source.header, mip);
    const IntVec3 inner(SvtbTile, SvtbTile, SvtbTile);
    for (const IntVec3& page : pages) {
        const uint32 tile =
            source.mips[usize(mip)].pageTable[usize(SvtbLinear(page, box.resolution))] - 1;
        const IntVec3 base = (box.minimum + page) * SvtbTile;
        for (int32 z = -SvtbBorder; z < SvtbTile + SvtbBorder; ++z) {
            for (int32 y = -SvtbBorder; y < SvtbTile + SvtbBorder; ++y) {
                for (int32 x = -SvtbBorder; x < SvtbTile + SvtbBorder; ++x) {
                    const IntVec3 local(x, y, z);
                    if (SvtbInBounds(local, IntVec3(), inner)) {
                        continue;
                    }

                    for (int32 attribute = 0; attribute < graphics::SparseVolumeAttributeCount;
                         ++attribute) {
                        const Vec4 value = LoadSparseVolumeTextureVoxel(source, base + local, mip,
                                                                        attribute, addressing);
                        SvtbWriteTileVoxel(source, tile, local, mip, attribute, value, -1);
                    }
                }
            }
        }
    }
}

// mip 1..부터 위 mip을 만든다(UE GenerateMipMaps): 아래 2×2×2 page 중 데이터 있는 것이 있으면
// page를 할당하고 voxel은 아래 mip 8개 평균, 그 뒤 테두리다.
Result<void> SvtbGenerateMips(SparseVolumeTextureSource& source, int32 mipCount,
                              const SparseVolumeTextureAddressing& addressing,
                              const SvtbFormats& formats, Array<IntVec3>& pages) noexcept {
    for (int32 mip = 1; mip < mipCount; ++mip) {
        auto level = source.mips.TryEmplaceBack(source.mips.GetAllocator());
        if (!level) {
            return Result<void>::Failure(level.Error());
        }

        const SvtbMipBox box = SvtbMipBoxOf(source.header, mip);
        Array<uint32>& table = source.mips[usize(mip)].pageTable;
        auto resized = table.TryResize(usize(SvtbVolume(box.resolution)));
        if (!resized) {
            return resized;
        }

        for (int32 z = 0; z < box.resolution.z; ++z) {
            for (int32 y = 0; y < box.resolution.y; ++y) {
                for (int32 x = 0; x < box.resolution.x; ++x) {
                    const IntVec3 page(x, y, z);
                    bool hasData = false;
                    for (int32 offset = 0; offset < 8 && !hasData; ++offset) {
                        const IntVec3 child((offset & 1), (offset >> 1) & 1, (offset >> 2) & 1);
                        const uint32 entry =
                            SvtbReadPageTable(source, (box.minimum + page) * 2 + child, mip - 1);
                        hasData = entry != SvtbNone && entry != 0;
                    }

                    if (hasData) {
                        table[usize(SvtbLinear(page, box.resolution))] = 1;
                    }
                }
            }
        }

        const uint32 tileCount = SvtbNumberPages(table);
        auto allocated = SvtbAllocateTiles(source.mips[usize(mip)], tileCount, formats);
        if (!allocated) {
            return allocated;
        }

        auto collected = SvtbCollectPages(source, mip, pages);
        if (!collected) {
            return collected;
        }

        for (const IntVec3& page : pages) {
            const uint32 tile = table[usize(SvtbLinear(page, box.resolution))] - 1;
            const IntVec3 parentBase = (box.minimum + page) * (SvtbTile * 2);
            for (int32 attribute = 0; attribute < graphics::SparseVolumeAttributeCount;
                 ++attribute) {
                if (formats.bytes[attribute] == 0) {
                    continue;
                }

                for (int32 z = 0; z < SvtbTile; ++z) {
                    for (int32 y = 0; y < SvtbTile; ++y) {
                        for (int32 x = 0; x < SvtbTile; ++x) {
                            Vec4 sum;
                            for (int32 offset = 0; offset < 8; ++offset) {
                                const IntVec3 child((offset & 1), (offset >> 1) & 1,
                                                    (offset >> 2) & 1);
                                const IntVec3 coord = parentBase + IntVec3(x, y, z) * 2 + child;
                                const Vec4 value = LoadSparseVolumeTextureVoxel(
                                    source, coord, mip - 1, attribute, addressing);
                                sum = Vec4(sum.x + value.x, sum.y + value.y, sum.z + value.z,
                                           sum.w + value.w);
                            }

                            const Vec4 average(sum.x / 8.0f, sum.y / 8.0f, sum.z / 8.0f,
                                               sum.w / 8.0f);
                            SvtbWriteTileVoxel(source, tile, IntVec3(x, y, z), mip, attribute,
                                               average, -1);
                        }
                    }
                }
            }
        }

        SvtbWriteBorders(source, mip, pages.View(), addressing);
    }

    return Result<void>::Success();
}

bool SvtbSameTile(const SparseVolumeTextureSource& source, int32 mipA, uint32 tileA,
                  const Array<uint8> (&derived)[graphics::SparseVolumeAttributeCount], uint32 tileB,
                  const SvtbFormats& formats) noexcept {
    for (int32 attribute = 0; attribute < graphics::SparseVolumeAttributeCount; ++attribute) {
        const usize bytes = usize(formats.bytes[attribute]) * usize(SvtbPaddedVoxels);
        if (bytes == 0) {
            continue;
        }

        const uint8* left = source.mips[usize(mipA)].tileData[attribute].Data() + tileA * bytes;
        const uint8* right = derived[attribute].Data() + tileB * bytes;
        if (memcmp(left, right, bytes) != 0) {
            return false;
        }
    }

    return true;
}

} // namespace

namespace svt_build {

Result<void> BeginSource(const SparseVolumeTextureCreateInfo& info,
                         SparseVolumeTextureSource& out) noexcept {
    SvtbFormats formats;
    return SvtbBeginSource(info, out, formats);
}

Result<void> AllocateSourceTiles(SparseVolumeTextureSource& source, uint32 tileCount) noexcept {
    return SvtbAllocateTiles(source.mips[0], tileCount, SvtbFormatsOf(source.header));
}

int64 PaddedRowStart(uint32 tile, int32 y, int32 z) noexcept {
    return SvtbPaddedIndex(tile, IntVec3(0, y, z));
}

} // namespace svt_build

Result<void> CreateSparseVolumeTextureSource(const SparseVolumeTextureVoxelProvider& provider,
                                             SparseVolumeTextureSource& out) noexcept {
    SvtbFormats formats;
    auto begun = SvtbBeginSource(provider.CreateInfo(), out, formats);
    if (!begun) {
        out.mips.Clear();
        return begun;
    }

    SvtbMarkVisitor mark(out);
    provider.Visit(mark);
    if (mark.invalid) {
        return SvtbInvalid(out);
    }

    SparseVolumeTextureSourceMip& level = out.mips[0];
    const uint32 tileCount = SvtbNumberPages(level.pageTable);
    auto allocated = SvtbAllocateTiles(level, tileCount, formats);
    if (!allocated) {
        return SvtbFail(out, allocated);
    }

    SvtbWriteVisitor write(out);
    provider.Visit(write);
    if (write.invalid) {
        return SvtbInvalid(out);
    }

    return Result<void>::Success();
}

Result<void> CreateSparseVolumeTextureSourceFromDense(const SparseVolumeTextureCreateInfo& info,
                                                      Span<const uint8> a, Span<const uint8> b,
                                                      SparseVolumeTextureSource& out) noexcept {
    SvtbFormats formats;
    auto begun = SvtbBeginSource(info, out, formats);
    if (!begun) {
        out.mips.Clear();
        return begun;
    }

    const SparseVolumeTextureHeader& header = out.header;
    const usize voxels = usize(SvtbVolume(header.virtualResolution));
    const Span<const uint8> inputs[graphics::SparseVolumeAttributeCount] = {a, b};
    for (int32 attribute = 0; attribute < graphics::SparseVolumeAttributeCount; ++attribute) {
        if (inputs[attribute].Size() != voxels * formats.bytes[attribute]) {
            return SvtbInvalid(out);
        }
    }

    // 1. fallback과 바이트가 다른 voxel이 있는 page를 표시한다.
    SparseVolumeTextureSourceMip& level = out.mips[0];
    const IntVec3 resolution = header.virtualResolution;
    for (int32 z = 0; z < resolution.z; ++z) {
        for (int32 y = 0; y < resolution.y; ++y) {
            for (int32 x = 0; x < resolution.x; ++x) {
                const usize source = usize(SvtbLinear(IntVec3(x, y, z), resolution));
                bool differs = false;
                for (int32 attribute = 0; attribute < graphics::SparseVolumeAttributeCount;
                     ++attribute) {
                    const uint32 bytes = formats.bytes[attribute];
                    differs =
                        differs || (bytes > 0 && memcmp(inputs[attribute].Data() + source * bytes,
                                                        formats.nullValue[attribute], bytes) != 0);
                }

                if (differs) {
                    const IntVec3 coord = header.virtualAabbMin + IntVec3(x, y, z);
                    level.pageTable[usize(SvtbPageOf(header, coord))] = 1;
                }
            }
        }
    }

    // 2. 번호를 매기고 tile을 fallback으로 채운 뒤 voxel 바이트를 자기 page tile에 복사한다.
    const uint32 tileCount = SvtbNumberPages(level.pageTable);
    auto allocated = SvtbAllocateTiles(level, tileCount, formats);
    if (!allocated) {
        return SvtbFail(out, allocated);
    }

    for (int32 z = 0; z < resolution.z; ++z) {
        for (int32 y = 0; y < resolution.y; ++y) {
            for (int32 x = 0; x < resolution.x; ++x) {
                const IntVec3 coord = header.virtualAabbMin + IntVec3(x, y, z);
                const uint32 entry = level.pageTable[usize(SvtbPageOf(header, coord))];
                if (entry == 0) {
                    continue;
                }

                const usize source = usize(SvtbLinear(IntVec3(x, y, z), resolution));
                const int64 destination = SvtbPaddedIndex(entry - 1, SvtbModTile(coord));
                for (int32 attribute = 0; attribute < graphics::SparseVolumeAttributeCount;
                     ++attribute) {
                    const uint32 bytes = formats.bytes[attribute];
                    if (bytes > 0) {
                        memcpy(level.tileData[attribute].Data() + usize(destination) * bytes,
                               inputs[attribute].Data() + source * bytes, bytes);
                    }
                }
            }
        }
    }

    return Result<void>::Success();
}

Vec4 LoadSparseVolumeTextureVoxel(const SparseVolumeTextureSource& source, const IntVec3& coord,
                                  int32 mip, int32 attribute,
                                  const SparseVolumeTextureAddressing& addressing) noexcept {
    if (attribute < 0 || attribute >= graphics::SparseVolumeAttributeCount || mip < 0 ||
        usize(mip) >= source.mips.Size()) {
        return attribute == 1 ? source.quantizedFallback[1] : source.quantizedFallback[0];
    }

    const IntVec3 extent = SvtbShiftMax(addressing.volumeResolution, mip);
    const IntVec3 addressed(SvtbAddress(coord.x, extent.x, addressing.addressX),
                            SvtbAddress(coord.y, extent.y, addressing.addressY),
                            SvtbAddress(coord.z, extent.z, addressing.addressZ));
    const uint32 entry = SvtbReadPageTable(source, addressed / SvtbTile, mip);
    if (entry == SvtbNone || entry == 0) {
        return source.quantizedFallback[attribute];
    }

    return SvtbReadTileVoxel(source, entry - 1, SvtbModTile(addressed), mip, attribute);
}

Result<void> BuildSparseVolumeTextureFrame(const SparseVolumeTextureSource& source,
                                           const SparseVolumeTextureAddressing& addressing,
                                           int32 globalMipCount, SparseVolumeTextureFrameData& out,
                                           Array<uint8>& streamable) noexcept {
    const bool border = addressing.addressX == TextureAddress::Border ||
                        addressing.addressY == TextureAddress::Border ||
                        addressing.addressZ == TextureAddress::Border;
    if (border || source.mips.IsEmpty() || globalMipCount > 31 ||
        globalMipCount < SparseVolumeTextureMipCount(source.header.virtualAabbMin,
                                                     source.header.virtualAabbMax)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = out.rootData.GetAllocator();
    const SparseVolumeTextureSourceMip& sourceMip0 = source.mips[0];

    // 1. page AABB를 전역 mip 수에 맞추고 mip 0 page table을 새 AABB로 옮긴다.
    SparseVolumeTextureSource mipped(allocator);
    mipped.header = source.header;
    mipped.quantizedFallback[0] = source.quantizedFallback[0];
    mipped.quantizedFallback[1] = source.quantizedFallback[1];
    auto aligned = AlignSparseVolumeTextureHeader(mipped.header, globalMipCount);
    if (!aligned) {
        return aligned;
    }

    auto valid = ValidateSparseVolumeTextureHeader(mipped.header);
    if (!valid) {
        return valid;
    }

    auto level = mipped.mips.TryEmplaceBack(allocator);
    if (!level) {
        return Result<void>::Failure(level.Error());
    }

    SparseVolumeTextureSourceMip& mip0 = mipped.mips[0];
    mip0.tileCount = sourceMip0.tileCount;
    for (int32 attribute = 0; attribute < graphics::SparseVolumeAttributeCount; ++attribute) {
        auto copied = mip0.tileData[attribute].TryAppend(sourceMip0.tileData[attribute].View());
        if (!copied) {
            return copied;
        }
    }

    auto tableSized =
        mip0.pageTable.TryResize(usize(SvtbVolume(mipped.header.pageTableResolution)));
    if (!tableSized) {
        return tableSized;
    }

    const SparseVolumeTextureHeader& oldHeader = source.header;
    const SparseVolumeTextureHeader& newHeader = mipped.header;
    for (int32 z = newHeader.pageTableAabbMin.z; z < newHeader.pageTableAabbMax.z; ++z) {
        for (int32 y = newHeader.pageTableAabbMin.y; y < newHeader.pageTableAabbMax.y; ++y) {
            for (int32 x = newHeader.pageTableAabbMin.x; x < newHeader.pageTableAabbMax.x; ++x) {
                const IntVec3 page(x, y, z);
                if (!SvtbInBounds(page, oldHeader.pageTableAabbMin, oldHeader.pageTableAabbMax)) {
                    continue;
                }

                const int64 from =
                    SvtbLinear(page - oldHeader.pageTableAabbMin, oldHeader.pageTableResolution);
                const int64 to =
                    SvtbLinear(page - newHeader.pageTableAabbMin, newHeader.pageTableResolution);
                mip0.pageTable[usize(to)] = sourceMip0.pageTable[usize(from)];
            }
        }
    }

    // 2. mip 0 테두리, 3. 위 mip(테두리 포함).
    const SvtbFormats formats = SvtbFormatsOf(newHeader);
    Array<IntVec3> pages(allocator);
    auto collected = SvtbCollectPages(mipped, 0, pages);
    if (!collected) {
        return collected;
    }

    SvtbWriteBorders(mipped, 0, pages.View(), addressing);

    int32 mipCount = 1;
    for (IntVec3 resolution = newHeader.pageTableResolution;
         resolution.x > 1 || resolution.y > 1 || resolution.z > 1; resolution = resolution / 2) {
        ++mipCount;
    }

    auto generated = SvtbGenerateMips(mipped, mipCount, addressing, formats, pages);
    if (!generated) {
        return generated;
    }

    // 4. 위 mip부터 page를 한 줄로 잇고 같은 tile 바이트는 하나로 합친다(UE
    // FDerivedTextureData::Build — 해시가 같으면 바이트까지 비교한다).
    out.header = newHeader;
    out.mipCount = mipCount;
    out.topology.mips.Clear();
    out.topology.pageCoords.Clear();
    out.topology.tileIndices.Clear();
    out.topology.parentIndices.Clear();
    auto mipsSized = out.topology.mips.TryResize(usize(mipCount));
    if (!mipsSized) {
        return mipsSized;
    }

    Array<uint8> derived[graphics::SparseVolumeAttributeCount] = {Array<uint8>(allocator),
                                                                  Array<uint8>(allocator)};
    HashMap<uint64, uint32> firstByHash(allocator);
    Array<uint32> nextSameHash(allocator);
    Array<HashMap<uint32, uint32>> pageIndexByCoord(allocator);
    for (int32 mip = 0; mip < mipCount; ++mip) {
        auto map = pageIndexByCoord.TryEmplaceBack(allocator);
        if (!map) {
            return Result<void>::Failure(map.Error());
        }
    }

    const HashSeed seed = ProcessHashSeed();
    uint32 writtenTiles = 0;
    for (int32 mip = mipCount - 1; mip >= 0; --mip) {
        SparseVolumeTextureMipPages& range = out.topology.mips[usize(mip)];
        range.pageOffset = uint32(out.topology.pageCoords.Size());
        const SvtbMipBox box = SvtbMipBoxOf(newHeader, mip);
        const SparseVolumeTextureSourceMip& sourceLevel = mipped.mips[usize(mip)];
        for (int32 z = 0; z < box.resolution.z; ++z) {
            for (int32 y = 0; y < box.resolution.y; ++y) {
                for (int32 x = 0; x < box.resolution.x; ++x) {
                    const IntVec3 page(x, y, z);
                    const uint32 entry =
                        sourceLevel.pageTable[usize(SvtbLinear(page, box.resolution))];
                    if (entry == 0) {
                        continue;
                    }

                    const uint32 sourceTile = entry - 1;
                    uint64 hash = 0;
                    for (int32 attribute = 0; attribute < graphics::SparseVolumeAttributeCount;
                         ++attribute) {
                        const usize bytes =
                            usize(formats.bytes[attribute]) * usize(SvtbPaddedVoxels);
                        if (bytes > 0) {
                            const uint8* data =
                                sourceLevel.tileData[attribute].Data() + sourceTile * bytes;
                            hash = HashCombine(hash, SipHash24(seed, data, bytes));
                        }
                    }

                    uint32 tile = SvtbNone;
                    if (const uint32* first = firstByHash.Find(hash)) {
                        for (uint32 candidate = *first; candidate != SvtbNone;
                             candidate = nextSameHash[candidate]) {
                            if (SvtbSameTile(mipped, mip, sourceTile, derived, candidate,
                                             formats)) {
                                tile = candidate;
                                break;
                            }
                        }
                    }

                    if (tile == SvtbNone) {
                        tile = writtenTiles++;
                        for (int32 attribute = 0; attribute < graphics::SparseVolumeAttributeCount;
                             ++attribute) {
                            const usize bytes =
                                usize(formats.bytes[attribute]) * usize(SvtbPaddedVoxels);
                            if (bytes == 0) {
                                continue;
                            }

                            const uint8* data =
                                sourceLevel.tileData[attribute].Data() + sourceTile * bytes;
                            auto appended =
                                derived[attribute].TryAppend(Span<const uint8>(data, bytes));
                            if (!appended) {
                                return appended;
                            }
                        }

                        uint32 previous = SvtbNone;
                        if (const uint32* first = firstByHash.Find(hash)) {
                            previous = *first;
                        }

                        auto chained = nextSameHash.TryPushBack(previous);
                        if (!chained) {
                            return chained;
                        }

                        auto inserted = firstByHash.InsertOrAssign(hash, tile);
                        if (!inserted) {
                            return Result<void>::Failure(inserted.Error());
                        }
                    }

                    const uint32 packed = graphics::PackSparseVolumePageCoord(page);
                    const uint32 pageIndex = uint32(out.topology.pageCoords.Size());
                    auto indexed = pageIndexByCoord[usize(mip)].Insert(packed, pageIndex);
                    if (!indexed) {
                        return Result<void>::Failure(indexed.Error());
                    }

                    uint32 parent = graphics::SparseVolumeNoParent;
                    if (mip + 1 < mipCount) {
                        const IntVec3 parentPage(x / 2, y / 2, z / 2);
                        const uint32* found = pageIndexByCoord[usize(mip + 1)].Find(
                            graphics::PackSparseVolumePageCoord(parentPage));
                        if (found == nullptr) {
                            return Result<void>::Failure(ErrorCode::CorruptData);
                        }

                        parent = *found;
                    }

                    auto coordPushed = out.topology.pageCoords.TryPushBack(packed);
                    auto tilePushed = out.topology.tileIndices.TryPushBack(tile);
                    auto parentPushed = out.topology.parentIndices.TryPushBack(parent);
                    if (!coordPushed || !tilePushed || !parentPushed) {
                        return Result<void>::Failure(ErrorCode::OutOfMemory);
                    }
                }
            }
        }

        range.pageCount = uint32(out.topology.pageCoords.Size()) - range.pageOffset;
    }

    // 5. tile 압축(UE CompressTiles): occupancy bit와 fallback이 아닌 voxel만 담는다.
    const uint32 tileCount = writtenTiles;
    const int32 textureCount = (formats.bytes[0] > 0 ? 1 : 0) + (formats.bytes[1] > 0 ? 1 : 0);
    Array<uint32> occupancy[graphics::SparseVolumeAttributeCount] = {Array<uint32>(allocator),
                                                                     Array<uint32>(allocator)};
    Array<uint16> voxelCounts[graphics::SparseVolumeAttributeCount] = {Array<uint16>(allocator),
                                                                       Array<uint16>(allocator)};
    for (int32 attribute = 0; attribute < graphics::SparseVolumeAttributeCount; ++attribute) {
        auto counted = voxelCounts[attribute].TryResize(tileCount);
        if (!counted) {
            return counted;
        }

        const uint32 bytes = formats.bytes[attribute];
        if (bytes == 0) {
            continue;
        }

        auto words = occupancy[attribute].TryResize(
            usize(tileCount) * graphics::SparseVolumeOccupancyWordsPerPaddedTile);
        if (!words) {
            return words;
        }

        for (uint32 tile = 0; tile < tileCount; ++tile) {
            uint32* bits = occupancy[attribute].Data() +
                           usize(tile) * graphics::SparseVolumeOccupancyWordsPerPaddedTile;
            for (int64 voxel = 0; voxel < SvtbPaddedVoxels; ++voxel) {
                const uint8* data = derived[attribute].Data() +
                                    (usize(tile) * SvtbPaddedVoxels + usize(voxel)) * bytes;
                if (memcmp(data, formats.nullValue[attribute], bytes) != 0) {
                    bits[voxel / 32] |= 1u << uint32(voxel % 32);
                    ++voxelCounts[attribute][tile];
                }
            }
        }
    }

    SparseVolumeTextureTileStreaming& streaming = out.streaming;
    streaming.tileDataOffsets.Clear();
    streaming.voxelCountsA.Clear();
    auto offsetsSized = streaming.tileDataOffsets.TryResize(usize(tileCount) + 1);
    if (!offsetsSized) {
        return offsetsSized;
    }

    auto countsCopied = streaming.voxelCountsA.TryAppend(voxelCounts[0].View());
    if (!countsCopied) {
        return countsCopied;
    }

    uint64 offset = 0;
    for (uint32 tile = 0; tile < tileCount; ++tile) {
        streaming.tileDataOffsets[tile] = uint32(offset);
        offset += uint64(graphics::SparseVolumeOccupancyBytesPerPaddedTile) * uint64(textureCount);
        for (int32 attribute = 0; attribute < graphics::SparseVolumeAttributeCount; ++attribute) {
            offset += uint64(voxelCounts[attribute][tile]) * formats.bytes[attribute];
        }

        if (offset > uint64(NumericLimits<uint32>::Max())) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }
    }

    streaming.tileDataOffsets[tileCount] = uint32(offset);

    const SparseVolumeTextureMipPages& top = out.topology.mips[usize(mipCount - 1)];
    streaming.firstStreamingTile = top.pageOffset + top.pageCount;
    const uint32 rootBytes = SparseVolumeRootTileBytes(streaming);
    out.rootData.Clear();
    streamable.Clear();
    auto rootSized = out.rootData.TryResize(rootBytes);
    auto streamSized = streamable.TryResize(usize(offset - rootBytes));
    if (!rootSized || !streamSized) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (uint32 tile = 0; tile < tileCount; ++tile) {
        const bool streamed = tile >= streaming.firstStreamingTile;
        uint8* write = streamed ? streamable.Data() + (streaming.tileDataOffsets[tile] - rootBytes)
                                : out.rootData.Data() + streaming.tileDataOffsets[tile];
        for (int32 attribute = 0; attribute < graphics::SparseVolumeAttributeCount; ++attribute) {
            if (formats.bytes[attribute] == 0) {
                continue;
            }

            const uint32* bits = occupancy[attribute].Data() +
                                 usize(tile) * graphics::SparseVolumeOccupancyWordsPerPaddedTile;
            memcpy(write, bits, graphics::SparseVolumeOccupancyBytesPerPaddedTile);
            write += graphics::SparseVolumeOccupancyBytesPerPaddedTile;
        }

        for (int32 attribute = 0; attribute < graphics::SparseVolumeAttributeCount; ++attribute) {
            const uint32 bytes = formats.bytes[attribute];
            if (bytes == 0) {
                continue;
            }

            const uint32* bits = occupancy[attribute].Data() +
                                 usize(tile) * graphics::SparseVolumeOccupancyWordsPerPaddedTile;
            for (int64 voxel = 0; voxel < SvtbPaddedVoxels; ++voxel) {
                if ((bits[voxel / 32] & (1u << uint32(voxel % 32))) == 0) {
                    continue;
                }

                memcpy(write,
                       derived[attribute].Data() +
                           (usize(tile) * SvtbPaddedVoxels + usize(voxel)) * bytes,
                       bytes);
                write += bytes;
            }
        }
    }

    out.streamableMips = BulkDataRef{};
    out.streamableBytes = uint64(streamable.Size());
    return Result<void>::Success();
}

Result<void> DecompressSparseVolumeTextureTile(const SparseVolumeTextureFrameData& frame,
                                               Span<const uint8> root, Span<const uint8> streamable,
                                               uint32 tile, int32 attribute,
                                               Array<uint8>& out) noexcept {
    const SvtbFormats formats = SvtbFormatsOf(frame.header);
    if (attribute < 0 || attribute >= graphics::SparseVolumeAttributeCount ||
        tile >= SparseVolumeTileCount(frame.streaming) || formats.bytes[attribute] == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const graphics::SparseVolumeTextureTileLayout layout =
        SparseVolumeTileLayoutOf(frame.streaming, tile, formats.bytes[0], formats.bytes[1]);
    const Span<const uint8> bytes = tile < frame.streaming.firstStreamingTile ? root : streamable;
    if (uint64(layout.offset) + layout.size > bytes.Size()) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    const uint32 voxelBytes = formats.bytes[attribute];
    out.Clear();
    auto sized = out.TryResize(usize(SvtbPaddedVoxels) * voxelBytes);
    if (!sized) {
        return sized;
    }

    const uint8* tileBytes = bytes.Data() + layout.offset;
    uint32 bits[graphics::SparseVolumeOccupancyWordsPerPaddedTile];
    memcpy(bits, tileBytes + layout.occupancyOffsets[attribute], sizeof(bits));
    const uint8* voxels = tileBytes + layout.voxelOffsets[attribute];
    uint32 read = 0;
    for (int64 voxel = 0; voxel < SvtbPaddedVoxels; ++voxel) {
        uint8* write = out.Data() + usize(voxel) * voxelBytes;
        if ((bits[voxel / 32] & (1u << uint32(voxel % 32))) == 0) {
            memcpy(write, formats.nullValue[attribute], voxelBytes);
            continue;
        }

        if (read >= layout.voxelCounts[attribute]) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        memcpy(write, voxels + usize(read) * voxelBytes, voxelBytes);
        ++read;
    }

    return read == layout.voxelCounts[attribute] ? Result<void>::Success()
                                                 : Result<void>::Failure(ErrorCode::CorruptData);
}

} // namespace rocks

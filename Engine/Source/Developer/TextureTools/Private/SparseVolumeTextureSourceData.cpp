#include "SparseVolumeTextureBuildInternal.h"

#include <Base/NumericLimits.h>
#include <Core/Math/Vector4.h>
#include <Core/Move.h>
#include <Platform/Memory.h>
#include <TextureTools/SparseVolumeTextureSourceData.h>

// sparse volume texture 원본 bulk의 쓰기와 풀기다(Docs/Design/Renderer 48.11절 4).
namespace rocks {

namespace {

constexpr int32 SvtSourceTile = graphics::SparseVolumeTileSize;
constexpr usize SvtSourceWordBytes = sizeof(uint32);
// 판과 page 수다.
constexpr usize SvtSourceHeaderBytes = 2 * SvtSourceWordBytes;

void PutSourceWord(uint8* at, uint32 value) noexcept {
    for (usize index = 0; index < SvtSourceWordBytes; ++index) {
        at[index] = static_cast<uint8>(value >> (index * 8));
    }
}

uint32 GetSourceWord(const uint8* at) noexcept {
    uint32 value = 0;
    for (usize index = 0; index < SvtSourceWordBytes; ++index) {
        value |= static_cast<uint32>(at[index]) << (index * 8);
    }

    return value;
}

// page 안 voxel 번호다(x가 가장 빠르다).
int64 PageVoxelIndex(const IntVec3& coord) noexcept {
    return (int64(coord.z % SvtSourceTile) * SvtSourceTile + coord.y % SvtSourceTile) *
               SvtSourceTile +
           coord.x % SvtSourceTile;
}

usize PageTableIndex(const SparseVolumeTextureHeader& header, const IntVec3& coord) noexcept {
    const IntVec3 page = coord / SvtSourceTile - header.pageTableAabbMin;
    return static_cast<usize>((int64(page.z) * header.pageTableResolution.y + page.y) *
                                  header.pageTableResolution.x +
                              page.x);
}

bool Contains(const SparseVolumeTextureHeader& header, const IntVec3& coord) noexcept {
    const IntVec3& minimum = header.virtualAabbMin;
    const IntVec3& maximum = header.virtualAabbMax;
    return coord.x >= minimum.x && coord.y >= minimum.y && coord.z >= minimum.z &&
           coord.x < maximum.x && coord.y < maximum.y && coord.z < maximum.z;
}

// 배치의 머리를 쓰고 page마다 번호를 넣을 자리와 속성마다 voxel을 넣을 자리를 정한다.
struct SourceLayout {
    SourceLayout(uint32 pages, uint32 bytesA, uint32 bytesB) noexcept
        : indices(SvtSourceHeaderBytes), voxels{indices + usize{pages} * SvtSourceWordBytes,
                                                indices + usize{pages} * SvtSourceWordBytes +
                                                    usize{pages} * SparseVolumePageVoxels * bytesA},
          size(voxels[1] + usize{pages} * SparseVolumePageVoxels * bytesB) {
    }

    usize indices;
    usize voxels[graphics::SparseVolumeAttributeCount];
    usize size;
};

Result<void> BeginSourceBytes(Array<uint8>& out, const SourceLayout& layout,
                              uint32 pages) noexcept {
    out.Clear();
    if (auto sized = out.TryResize(layout.size); !sized) {
        return sized;
    }

    PutSourceWord(out.Data(), SparseVolumeTextureSourceVersion);
    PutSourceWord(out.Data() + SvtSourceWordBytes, pages);
    return Result<void>::Success();
}

} // namespace

SparseVolumeTextureSourceWriter::SparseVolumeTextureSourceWriter(Allocator& allocator,
                                                                 uint64 maxBytes) noexcept
    : allocator_(&allocator), maxBytes_(maxBytes), pageTable_(allocator),
      chunks_{Array<Array<uint8>>(allocator), Array<Array<uint8>>(allocator)} {
}

Result<void>
SparseVolumeTextureSourceWriter::Begin(const SparseVolumeTextureCreateInfo& info) noexcept {
    pageTable_.Clear();
    chunks_[0].Clear();
    chunks_[1].Clear();
    pageCount_ = 0;

    SparseVolumeTextureSource source(*allocator_);
    if (auto begun = svt_build::BeginSource(info, source); !begun) {
        return begun;
    }

    header_ = source.header;
    pageTable_ = Move(source.mips[0].pageTable);
    for (int32 attribute = 0; attribute < graphics::SparseVolumeAttributeCount; ++attribute) {
        formats_[attribute] = SparseVolumeAttributeFormat(header_, attribute);
        voxelBytes_[attribute] = graphics::SparseVolumeVoxelBytes(formats_[attribute]);
    }

    return Result<void>::Success();
}

bool SparseVolumeTextureSourceWriter::Accepts(int32 attribute, int32 component) const noexcept {
    return attribute >= 0 && attribute < graphics::SparseVolumeAttributeCount && component >= 0 &&
           component < 4 && voxelBytes_[attribute] != 0;
}

float SparseVolumeTextureSourceWriter::FallbackOf(int32 attribute, int32 component) const noexcept {
    const Vec4& fallback = SparseVolumeAttributeFallback(header_, attribute);
    const float values[4] = {fallback.x, fallback.y, fallback.z, fallback.w};
    return values[component];
}

uint8* SparseVolumeTextureSourceWriter::PageVoxels(uint32 page, int32 attribute) noexcept {
    return chunks_[attribute][page / PagesPerChunk].Data() +
           (page % PagesPerChunk) * SparseVolumePageVoxels * voxelBytes_[attribute];
}

Result<void> SparseVolumeTextureSourceWriter::RequirePage(uint32& entry) noexcept {
    if (entry != 0) {
        return Result<void>::Success();
    }

    const uint64 pageBytes = SparseVolumePageVoxels * uint64{voxelBytes_[0] + voxelBytes_[1]};
    if ((uint64{pageCount_} + 1) * pageBytes > maxBytes_) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    const usize chunk = pageCount_ / PagesPerChunk;
    for (int32 attribute = 0; attribute < graphics::SparseVolumeAttributeCount; ++attribute) {
        const uint32 bytes = voxelBytes_[attribute];
        if (bytes == 0) {
            continue;
        }

        // 앞서 A만 잡고 B에서 실패했을 수 있으므로 속성마다 따로 본다.
        if (chunks_[attribute].Size() == chunk) {
            Array<uint8> added(*allocator_);
            if (auto sized = added.TryResize(PagesPerChunk * SparseVolumePageVoxels * bytes);
                !sized) {
                return sized;
            }

            if (auto pushed = chunks_[attribute].TryPushBack(Move(added)); !pushed) {
                return pushed;
            }
        }

        uint8* voxels = PageVoxels(pageCount_, attribute);
        graphics::WriteSparseVolumeVoxel(voxels, 0, formats_[attribute],
                                         SparseVolumeAttributeFallback(header_, attribute));
        for (usize voxel = 1; voxel < SparseVolumePageVoxels; ++voxel) {
            platform::MemoryCopy(voxels + voxel * bytes, voxels, bytes);
        }
    }

    entry = ++pageCount_;
    return Result<void>::Success();
}

Result<void> SparseVolumeTextureSourceWriter::Write(const IntVec3& coord, int32 attribute,
                                                    int32 component, float value) noexcept {
    if (pageTable_.IsEmpty() || !Accepts(attribute, component) || !Contains(header_, coord)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    uint32& entry = pageTable_[PageTableIndex(header_, coord)];
    if (entry == 0 && value == FallbackOf(attribute, component)) {
        return Result<void>::Success();
    }

    if (auto ready = RequirePage(entry); !ready) {
        return ready;
    }

    graphics::WriteSparseVolumeVoxel(PageVoxels(entry - 1, attribute), PageVoxelIndex(coord),
                                     formats_[attribute], Vec4(value, value, value, value),
                                     component);
    return Result<void>::Success();
}

Result<void> SparseVolumeTextureSourceWriter::Fill(const IntVec3& minimum, const IntVec3& maximum,
                                                   int32 attribute, int32 component,
                                                   float value) noexcept {
    if (minimum.x >= maximum.x || minimum.y >= maximum.y || minimum.z >= maximum.z) {
        return Result<void>::Success();
    }

    const IntVec3 last(maximum.x - 1, maximum.y - 1, maximum.z - 1);
    if (pageTable_.IsEmpty() || !Accepts(attribute, component) || !Contains(header_, minimum) ||
        !Contains(header_, last)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const bool isFallback = value == FallbackOf(attribute, component);
    const Vec4 written(value, value, value, value);
    const auto clip = [](int32 page, int32 low, int32 high, int32& from, int32& to) noexcept {
        from = page * SvtSourceTile > low ? page * SvtSourceTile : low;
        to = (page + 1) * SvtSourceTile < high ? (page + 1) * SvtSourceTile : high;
    };
    for (int32 pageZ = minimum.z / SvtSourceTile; pageZ <= last.z / SvtSourceTile; ++pageZ) {
        for (int32 pageY = minimum.y / SvtSourceTile; pageY <= last.y / SvtSourceTile; ++pageY) {
            for (int32 pageX = minimum.x / SvtSourceTile; pageX <= last.x / SvtSourceTile;
                 ++pageX) {
                IntVec3 from;
                IntVec3 to;
                clip(pageX, minimum.x, maximum.x, from.x, to.x);
                clip(pageY, minimum.y, maximum.y, from.y, to.y);
                clip(pageZ, minimum.z, maximum.z, from.z, to.z);
                uint32& entry = pageTable_[PageTableIndex(header_, from)];
                if (entry == 0 && isFallback) {
                    continue;
                }

                if (auto ready = RequirePage(entry); !ready) {
                    return ready;
                }

                uint8* voxels = PageVoxels(entry - 1, attribute);
                for (int32 z = from.z; z < to.z; ++z) {
                    for (int32 y = from.y; y < to.y; ++y) {
                        const int64 row = PageVoxelIndex(IntVec3(from.x, y, z));
                        for (int32 x = 0; x < to.x - from.x; ++x) {
                            graphics::WriteSparseVolumeVoxel(voxels, row + x, formats_[attribute],
                                                             written, component);
                        }
                    }
                }
            }
        }
    }

    return Result<void>::Success();
}

Result<void> SparseVolumeTextureSourceWriter::Encode(Array<uint8>& out) const noexcept {
    const SourceLayout layout(pageCount_, voxelBytes_[0], voxelBytes_[1]);
    if (auto begun = BeginSourceBytes(out, layout, pageCount_); !begun) {
        return begun;
    }

    usize written = 0;
    for (usize index = 0; index < pageTable_.Size() && written < pageCount_; ++index) {
        if (pageTable_[index] == 0) {
            continue;
        }

        const usize page = pageTable_[index] - 1;
        PutSourceWord(out.Data() + layout.indices + written * SvtSourceWordBytes,
                      static_cast<uint32>(index));
        for (int32 attribute = 0; attribute < graphics::SparseVolumeAttributeCount; ++attribute) {
            const usize bytes = SparseVolumePageVoxels * voxelBytes_[attribute];
            if (bytes != 0) {
                platform::MemoryCopy(out.Data() + layout.voxels[attribute] + written * bytes,
                                     chunks_[attribute][page / PagesPerChunk].Data() +
                                         (page % PagesPerChunk) * bytes,
                                     bytes);
            }
        }

        ++written;
    }

    return Result<void>::Success();
}

Result<void> EncodeSparseVolumeTextureSource(const SparseVolumeTextureSource& source,
                                             Array<uint8>& out) noexcept {
    out.Clear();
    if (source.mips.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const SparseVolumeTextureSourceMip& level = source.mips[0];
    uint32 voxelBytes[graphics::SparseVolumeAttributeCount] = {};
    for (int32 attribute = 0; attribute < graphics::SparseVolumeAttributeCount; ++attribute) {
        voxelBytes[attribute] =
            graphics::SparseVolumeVoxelBytes(SparseVolumeAttributeFormat(source.header, attribute));
    }

    const SourceLayout layout(level.tileCount, voxelBytes[0], voxelBytes[1]);
    if (auto begun = BeginSourceBytes(out, layout, level.tileCount); !begun) {
        return begun;
    }

    usize written = 0;
    for (usize index = 0; index < level.pageTable.Size() && written < level.tileCount; ++index) {
        if (level.pageTable[index] == 0) {
            continue;
        }

        const uint32 tile = level.pageTable[index] - 1;
        PutSourceWord(out.Data() + layout.indices + written * SvtSourceWordBytes,
                      static_cast<uint32>(index));
        for (int32 attribute = 0; attribute < graphics::SparseVolumeAttributeCount; ++attribute) {
            const usize row = usize{voxelBytes[attribute]} * SvtSourceTile;
            uint8* at = out.Data() + layout.voxels[attribute] +
                        written * SparseVolumePageVoxels * voxelBytes[attribute];
            for (int32 z = 0; z < SvtSourceTile && row != 0; ++z) {
                for (int32 y = 0; y < SvtSourceTile; ++y) {
                    platform::MemoryCopy(at,
                                         level.tileData[attribute].Data() +
                                             usize(svt_build::PaddedRowStart(tile, y, z)) *
                                                 voxelBytes[attribute],
                                         row);
                    at += row;
                }
            }
        }

        ++written;
    }

    return Result<void>::Success();
}

Result<void> DecodeSparseVolumeTextureSource(const SparseVolumeTextureCreateInfo& info,
                                             Span<const uint8> bytes,
                                             SparseVolumeTextureSource& out) noexcept {
    if (auto begun = svt_build::BeginSource(info, out); !begun) {
        out.mips.Clear();
        return begun;
    }

    const auto corrupt = [&out]() noexcept {
        out.mips.Clear();
        return Result<void>::Failure(ErrorCode::CorruptData);
    };
    if (bytes.Size() < SvtSourceHeaderBytes ||
        GetSourceWord(bytes.Data()) != SparseVolumeTextureSourceVersion) {
        return corrupt();
    }

    Array<uint32>& table = out.mips[0].pageTable;
    const uint32 pages = GetSourceWord(bytes.Data() + SvtSourceWordBytes);
    const uint32 voxelBytes[graphics::SparseVolumeAttributeCount] = {
        graphics::SparseVolumeVoxelBytes(info.formatA),
        graphics::SparseVolumeVoxelBytes(info.formatB)};
    if (pages > table.Size()) {
        return corrupt();
    }

    const SourceLayout layout(pages, voxelBytes[0], voxelBytes[1]);
    if (bytes.Size() != layout.size) {
        return corrupt();
    }

    uint32 previous = 0;
    for (uint32 page = 0; page < pages; ++page) {
        const uint32 index =
            GetSourceWord(bytes.Data() + layout.indices + usize{page} * SvtSourceWordBytes);
        if (index >= table.Size() || (page != 0 && index <= previous)) {
            return corrupt();
        }

        // page table은 2의 거듭제곱으로 올린 크기라 프레임 AABB 밖 자리가 있다. 최소 쪽은 AABB의
        // 최소가 든 page부터 시작하므로 최대 쪽만 본다.
        const IntVec3& resolution = out.header.pageTableResolution;
        const uint32 row = index / static_cast<uint32>(resolution.x);
        const IntVec3 local(static_cast<int32>(index % static_cast<uint32>(resolution.x)),
                            static_cast<int32>(row % static_cast<uint32>(resolution.y)),
                            static_cast<int32>(row / static_cast<uint32>(resolution.y)));
        const IntVec3 first = (out.header.pageTableAabbMin + local) * SvtSourceTile;
        if (first.x >= out.header.virtualAabbMax.x || first.y >= out.header.virtualAabbMax.y ||
            first.z >= out.header.virtualAabbMax.z) {
            return corrupt();
        }

        table[index] = page + 1;
        previous = index;
    }

    if (auto allocated = svt_build::AllocateSourceTiles(out, pages); !allocated) {
        out.mips.Clear();
        return allocated;
    }

    for (int32 attribute = 0; attribute < graphics::SparseVolumeAttributeCount; ++attribute) {
        const usize row = usize{voxelBytes[attribute]} * SvtSourceTile;
        const uint8* at = bytes.Data() + layout.voxels[attribute];
        for (uint32 page = 0; page < pages && row != 0; ++page) {
            for (int32 z = 0; z < SvtSourceTile; ++z) {
                for (int32 y = 0; y < SvtSourceTile; ++y) {
                    platform::MemoryCopy(out.mips[0].tileData[attribute].Data() +
                                             usize(svt_build::PaddedRowStart(page, y, z)) *
                                                 voxelBytes[attribute],
                                         at, row);
                    at += row;
                }
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks

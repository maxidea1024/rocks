#include <Base/NumericLimits.h>
#include <Renderer/SparseVolumeTexturePool.h>

#include <Core/Math/MathUtility.h>

#include <string.h>

// sparse volume texture GPU 자원의 CPU 계획이다(Docs/Design/Renderer 48.8절 5–7·9).
namespace rocks::render {

using graphics::PixelFormat;

namespace {

uint32 SvtPoolFloatBits(float value) noexcept {
    uint32 bits = 0;
    memcpy(&bits, &value, sizeof(bits));
    return bits;
}

uint64 SvtPoolVolume(const IntVec3& tiles) noexcept {
    return uint64(tiles.x) * uint64(tiles.y) * uint64(tiles.z);
}

// UE GetLargestPossibleVolumeResolutionInTiles(reserved resource 없이 — 48.3절 D7).
IntVec3 SvtPoolLargestTiles(uint32 maxVoxelBytes) noexcept {
    const uint64 voxelBytes = maxVoxelBytes > 0 ? maxVoxelBytes : 1;
    const uint64 tileBytes = uint64(graphics::SparseVolumeVoxelsPerPaddedTile) * voxelBytes;
    const uint64 maxTiles = uint64(graphics::SparseVolumeMaxResourceBytes) / tileBytes;
    const uint64 maxDim = uint64(SparseVolumeMaxTilesPerAxis);
    uint64 cube = 1;
    while ((cube + 1) * (cube + 1) * (cube + 1) <= maxTiles && cube + 1 <= maxDim) {
        ++cube;
    }

    uint64 x = cube;
    uint64 y = cube;
    uint64 z = cube;
    if ((x + 1) * y * z <= maxTiles && x + 1 <= maxDim) {
        ++x;
    }

    if (x * (y + 1) * z <= maxTiles && y + 1 <= maxDim) {
        ++y;
    }

    if (x * y * (z + 1) <= maxTiles && z + 1 <= maxDim) {
        ++z;
    }

    return IntVec3(int32(x), int32(y), int32(z));
}

} // namespace

uint32 SparseVolumeTileCapacity(uint32 rootTiles, uint32 maxFrameTiles, uint32 frameCount,
                                float poolSizeFactor) noexcept {
    float factor = 1.0f;
    if (frameCount > 1 && math::IsFinite(poolSizeFactor)) {
        const float frames = float(frameCount);
        factor = poolSizeFactor < 1.0f ? 1.0f : (poolSizeFactor > frames ? frames : poolSizeFactor);
    }

    // UE FMath::CeilToInt32(TileFactor × MaxNumPhysicalTiles) — float 곱이다.
    const float scaled = factor * float(maxFrameTiles);
    uint64 extra = uint64(scaled);
    if (float(extra) < scaled) {
        ++extra;
    }

    const uint64 capacity = uint64(rootTiles) + extra;
    if (capacity < 1) {
        return 1;
    }

    return capacity > uint64(NumericLimits<uint32>::Max()) ? NumericLimits<uint32>::Max()
                                                           : uint32(capacity);
}

SparseVolumeTileTextureSize SparseVolumeTileTextureResolution(uint32 capacity,
                                                              uint32 maxVoxelBytes) noexcept {
    const uint64 required = capacity > 0 ? capacity : 1;
    uint64 cube = 1;
    while (cube * cube * cube < required) {
        ++cube;
    }

    uint64 x = cube;
    uint64 y = cube;
    uint64 z = cube;
    while (x * y * (z - 1) > required) {
        --z;
    }
    while (x * (y - 1) * z > required) {
        --y;
    }
    while ((x - 1) * y * z > required) {
        --x;
    }

    SparseVolumeTileTextureSize size;
    const IntVec3 largest = SvtPoolLargestTiles(maxVoxelBytes);
    const uint64 maxDim = uint64(SparseVolumeMaxTilesPerAxis);
    if (x * y * z > SvtPoolVolume(largest) || x > maxDim || y > maxDim || z > maxDim) {
        size.tiles = largest;
        size.clamped = true;
        return size;
    }

    size.tiles = IntVec3(int32(x), int32(y), int32(z));
    return size;
}

IntVec3 SparseVolumeTileSlotCoord(uint32 slot, const IntVec3& tiles) noexcept {
    const uint32 width = uint32(tiles.x);
    const uint32 slice = uint32(tiles.x) * uint32(tiles.y);
    return IntVec3(int32(slot % width), int32((slot / width) % uint32(tiles.y)),
                   int32(slot / slice));
}

PixelFormat SparseVolumeTileTextureFormat(PixelFormat attributeFormat) noexcept {
    return attributeFormat == PixelFormat::BGRA8Unorm ? PixelFormat::RGBA8Unorm : attributeFormat;
}

Result<void> BuildSparseVolumePageTableUpdates(const graphics::SparseVolumeTextureFrameView& frame,
                                               Span<const uint8> residentTiles,
                                               Span<const uint32> tileEntries,
                                               Array<uint8>& residentPages,
                                               Array<SparseVolumePageTableUpdate>& out) noexcept {
    out.Clear();
    const usize pageCount = frame.pageCoords.Size();
    const usize tileCount = frame.voxelCountsA.Size();
    if (residentTiles.Size() != tileCount || tileEntries.Size() != tileCount ||
        residentPages.Size() != pageCount) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<uint8> resident(out.GetAllocator());
    Array<uint8> invalidated(out.GetAllocator());
    if (auto sized = resident.TryResize(pageCount); !sized) {
        return sized;
    }

    if (auto sized = invalidated.TryResize(pageCount); !sized) {
        return sized;
    }

    // page는 위 mip부터라 부모가 먼저 정해진다(UE와 같은 한 번 훑기).
    for (usize page = 0; page < pageCount; ++page) {
        const uint32 parent = frame.parentIndices[page];
        const bool parentResident =
            parent == graphics::SparseVolumeNoParent || resident[parent] != 0;
        resident[page] = parentResident && residentTiles[frame.tileIndices[page]] != 0 ? 1 : 0;
        invalidated[page] = resident[page] != residentPages[page] ? 1 : 0;
    }

    // 바뀌지 않은 비상주 page는 조상 중 바뀐 것이 있으면 다시 쓴다(새 부모 tile을 가리켜야 한다).
    usize updateCount = 0;
    for (usize page = 0; page < pageCount; ++page) {
        if (invalidated[page] == 0 && residentPages[page] == 0) {
            uint32 parent = frame.parentIndices[page];
            while (parent != graphics::SparseVolumeNoParent) {
                if (invalidated[parent] != 0) {
                    invalidated[page] = 1;
                    break;
                }

                parent = frame.parentIndices[parent];
            }
        }

        updateCount += invalidated[page];
    }

    for (usize page = 0; page < pageCount; ++page) {
        residentPages[page] = resident[page];
    }

    if (auto reserved = out.TryReserve(updateCount); !reserved) {
        return reserved;
    }

    const usize mipCount = frame.mipPageOffsets.Size();
    for (usize level = mipCount; level-- > 0;) {
        const uint32 first = frame.mipPageOffsets[level];
        const uint32 last = first + frame.mipPageCounts[level];
        for (uint32 page = first; page < last; ++page) {
            if (invalidated[page] == 0) {
                continue;
            }

            uint32 entry = 0;
            if (resident[page] != 0) {
                entry = tileEntries[frame.tileIndices[page]] |
                        (uint32(level) << SparseVolumePageEntryMipShift);
            } else {
                uint32 parent = frame.parentIndices[page];
                uint32 parentMip = uint32(level) + 1;
                while (parent != graphics::SparseVolumeNoParent) {
                    if (resident[parent] != 0) {
                        entry = tileEntries[frame.tileIndices[parent]] |
                                (parentMip << SparseVolumePageEntryMipShift);
                        break;
                    }

                    parent = frame.parentIndices[parent];
                    ++parentMip;
                }
            }

            SparseVolumePageTableUpdate update;
            update.mip = uint32(level);
            update.coord = frame.pageCoords[page];
            update.entry = entry;
            (void)out.TryPushBack(update);
        }
    }

    return Result<void>::Success();
}

SparseVolumeTileUploadBatch::SparseVolumeTileUploadBatch(Allocator& allocator) noexcept
    : dstCoords_(allocator), occupancy_{Array<uint32>(allocator), Array<uint32>(allocator)},
      voxelStarts_{Array<uint32>(allocator), Array<uint32>(allocator)},
      voxels_{Array<uint8>(allocator), Array<uint8>(allocator)} {
}

void SparseVolumeTileUploadBatch::Reset(PixelFormat formatA, PixelFormat formatB) noexcept {
    formats_[0] = formatA;
    formats_[1] = formatB;
    dstCoords_.Clear();
    for (int32 attribute = 0; attribute < graphics::SparseVolumeAttributeCount; ++attribute) {
        voxelCounts_[attribute] = 0;
        occupancy_[attribute].Clear();
        voxelStarts_[attribute].Clear();
        voxels_[attribute].Clear();
    }

    finished_ = false;
}

Result<void> SparseVolumeTileUploadBatch::AddNullTile(uint32 slotCoord) noexcept {
    for (int32 attribute = 0; attribute < graphics::SparseVolumeAttributeCount; ++attribute) {
        if (graphics::SparseVolumeVoxelBytes(formats_[attribute]) == 0) {
            continue;
        }

        Array<uint32>& words = occupancy_[attribute];
        if (auto sized =
                words.TryResize(words.Size() + graphics::SparseVolumeOccupancyWordsPerPaddedTile);
            !sized) {
            return sized;
        }

        if (auto pushed = voxelStarts_[attribute].TryPushBack(voxelCounts_[attribute]); !pushed) {
            return pushed;
        }
    }

    return dstCoords_.TryPushBack(slotCoord);
}

Result<void> SparseVolumeTileUploadBatch::AddTile(
    uint32 slotCoord, const graphics::SparseVolumeTextureFrameView& frame, Span<const uint8> root,
    Span<const uint8> streamable, uint32 tile) noexcept {
    return AddTileAt(slotCoord, frame, tile, tile < frame.firstStreamingTile ? root : streamable,
                     0);
}

Result<void> SparseVolumeTileUploadBatch::AddTileAt(
    uint32 slotCoord, const graphics::SparseVolumeTextureFrameView& frame, uint32 tile,
    Span<const uint8> bytes, uint64 bytesOffset) noexcept {
    if (tile >= frame.voxelCountsA.Size() || usize(tile) + 1 >= frame.tileDataOffsets.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const uint32 bytesA = graphics::SparseVolumeVoxelBytes(formats_[0]);
    const uint32 bytesB = graphics::SparseVolumeVoxelBytes(formats_[1]);
    const graphics::SparseVolumeTextureTileLayout layout = graphics::SparseVolumeTileLayoutOf(
        frame.tileDataOffsets, frame.voxelCountsA, frame.firstStreamingTile, tile, bytesA, bytesB);
    if (uint64(layout.offset) < bytesOffset ||
        uint64(layout.offset) - bytesOffset + layout.size > bytes.Size()) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    const uint8* base = bytes.Data() + (uint64(layout.offset) - bytesOffset);
    for (int32 attribute = 0; attribute < graphics::SparseVolumeAttributeCount; ++attribute) {
        if ((attribute == 0 ? bytesA : bytesB) == 0) {
            continue;
        }

        const uint64 total = uint64(voxelCounts_[attribute]) + layout.voxelCounts[attribute];
        if (total > uint64(NumericLimits<uint32>::Max())) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        Array<uint32>& words = occupancy_[attribute];
        const usize firstWord = words.Size();
        if (auto sized =
                words.TryResize(firstWord + graphics::SparseVolumeOccupancyWordsPerPaddedTile);
            !sized) {
            return sized;
        }

        memcpy(words.Data() + firstWord, base + layout.occupancyOffsets[attribute],
               layout.occupancySizes[attribute]);

        if (auto pushed = voxelStarts_[attribute].TryPushBack(voxelCounts_[attribute]); !pushed) {
            return pushed;
        }

        Array<uint8>& voxels = voxels_[attribute];
        if (auto appended = voxels.TryAppend(Span<const uint8>(
                base + layout.voxelOffsets[attribute], layout.voxelSizes[attribute]));
            !appended) {
            return appended;
        }

        voxelCounts_[attribute] = uint32(total);
    }

    return dstCoords_.TryPushBack(slotCoord);
}

Result<void> SparseVolumeTileUploadBatch::Finish() noexcept {
    if (finished_) {
        return Result<void>::Success();
    }

    for (int32 attribute = 0; attribute < graphics::SparseVolumeAttributeCount; ++attribute) {
        if (graphics::SparseVolumeVoxelBytes(formats_[attribute]) == 0) {
            continue;
        }

        // CS는 tile 마지막 64 voxel에서 word 183을 읽는다(UE는 다음 tile·버퍼 밖을 읽는다).
        if (auto pushed = occupancy_[attribute].TryPushBack(0u); !pushed) {
            return pushed;
        }

        // raw view는 4 byte 배수·비어 있지 않아야 한다.
        Array<uint8>& voxels = voxels_[attribute];
        const usize padded = voxels.IsEmpty() ? 4 : (voxels.Size() + 3) & ~usize(3);
        if (auto sized = voxels.TryResize(padded); !sized) {
            return sized;
        }
    }

    finished_ = true;
    return Result<void>::Success();
}

SparseVolumeTexturePackedUniforms MakeSparseVolumeTexturePackedUniforms(
    const IntVec3& volumeResolution, const IntVec3& pageTableAabbMin,
    const IntVec3& tileTextureVoxels, uint32 frameIndex, uint32 mipCount) noexcept {
    SparseVolumeTexturePackedUniforms packed;
    const float tile = float(graphics::SparseVolumeTileSize);
    packed.packed0[0] = SvtPoolFloatBits(float(volumeResolution.x) / tile);
    packed.packed0[1] = SvtPoolFloatBits(float(volumeResolution.y) / tile);
    packed.packed0[2] = SvtPoolFloatBits(float(volumeResolution.z) / tile);
    packed.packed0[3] = graphics::PackSparseVolumePageCoord(pageTableAabbMin);
    packed.packed1[0] = SvtPoolFloatBits(1.0f / float(tileTextureVoxels.x));
    packed.packed1[1] = SvtPoolFloatBits(1.0f / float(tileTextureVoxels.y));
    packed.packed1[2] = SvtPoolFloatBits(1.0f / float(tileTextureVoxels.z));
    packed.packed1[3] = (frameIndex & 0xFFFFu) | (((mipCount - 1u) & 0xFFFFu) << 16u);
    return packed;
}

} // namespace rocks::render

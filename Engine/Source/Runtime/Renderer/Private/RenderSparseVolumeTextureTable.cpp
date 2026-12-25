#include <Renderer/RenderSparseVolumeTextureTable.h>

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>

namespace rocks::render {

namespace {

// page table offset이 11|11|10 bit(PackX11Y11Z10)에 담기는가다.
bool FitsPageTableAabbMin(const IntVec3& offset) noexcept {
    return offset.x >= 0 && offset.y >= 0 && offset.z >= 0 && offset.x < (1 << 11) &&
           offset.y < (1 << 11) && offset.z < (1 << 10);
}

bool IsValidSvtFormat(graphics::PixelFormat format) noexcept {
    return format == graphics::PixelFormat::Unknown ||
           graphics::IsSparseVolumeTextureFormat(format);
}

// desc 프레임의 view다(mip 배열은 호출자의 고정 배열에 푼다).
graphics::SparseVolumeTextureFrameView
MakeDescFrameView(const RenderSparseVolumeTextureDesc& desc,
                  const RenderSparseVolumeTextureFrameDesc& frame, uint32* offsets,
                  uint32* counts) noexcept {
    for (usize mip = 0; mip < frame.mips.Size(); ++mip) {
        offsets[mip] = frame.mips[mip].pageOffset;
        counts[mip] = frame.mips[mip].pageCount;
    }

    graphics::SparseVolumeTextureFrameView view;
    view.formatA = desc.formatA;
    view.formatB = desc.formatB;
    view.pageTableResolution = frame.pageTableResolution;
    view.mipPageOffsets = Span<const uint32>(offsets, frame.mips.Size());
    view.mipPageCounts = Span<const uint32>(counts, frame.mips.Size());
    view.pageCoords = frame.pageCoords;
    view.tileIndices = frame.tileIndices;
    view.parentIndices = frame.parentIndices;
    view.tileDataOffsets = frame.tileDataOffsets;
    view.voxelCountsA = frame.voxelCountsA;
    view.firstStreamingTile = frame.firstStreamingTile;
    view.rootBytes = frame.rootData.Size();
    view.streamableBytes = frame.streamableBytes;
    return view;
}

Result<void> ValidateDesc(const RenderSparseVolumeTextureDesc& desc) noexcept {
    if (desc.frames.IsEmpty() || desc.volumeResolution.x < 1 || desc.volumeResolution.y < 1 ||
        desc.volumeResolution.z < 1 || !math::IsFinite(desc.streamingPoolSizeFactor) ||
        !math::IsFinite(desc.prefetchPercentageStepSize) ||
        !math::IsFinite(desc.prefetchPercentageBias) || desc.prefetchFrameCount < 0 ||
        !IsValidSvtFormat(desc.formatA) || !IsValidSvtFormat(desc.formatB) ||
        (desc.formatA == graphics::PixelFormat::Unknown &&
         desc.formatB == graphics::PixelFormat::Unknown)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const bool allMips = desc.residency == RenderSparseVolumeTextureResidency::AllMips;
    if (allMips && desc.streamSource != nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const RenderSparseVolumeTextureFrameDesc& frame : desc.frames) {
        if (!allMips && frame.streamableBytes > 0 && desc.streamSource == nullptr) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // mip 수 상한은 view 검사도 보지만 고정 배열에 풀기 전에 막는다.
        if (frame.mips.Size() > usize(graphics::SparseVolumeMaxMipCount)) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        uint32 offsets[graphics::SparseVolumeMaxMipCount];
        uint32 counts[graphics::SparseVolumeMaxMipCount];
        const graphics::SparseVolumeTextureFrameView view =
            MakeDescFrameView(desc, frame, offsets, counts);
        if (auto valid = graphics::ValidateSparseVolumeTextureFrameLayout(view); !valid) {
            return valid;
        }

        if (!FitsPageTableAabbMin(frame.pageTableAabbMin) ||
            (allMips && frame.streamable.Size() != frame.streamableBytes)) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }
    }

    return Result<void>::Success();
}

template <typename T>
Result<void> CopySpan(Array<T>& to, Span<const T> from) noexcept {
    return to.TryAppend(from);
}

Result<void> CopyFrame(const RenderSparseVolumeTextureFrameDesc& from, bool allMips,
                       RenderSparseVolumeTextureFrame& to) noexcept {
    to.pageTableResolution = from.pageTableResolution;
    to.pageTableAabbMin = from.pageTableAabbMin;
    to.firstStreamingTile = from.firstStreamingTile;
    to.streamableBytes = from.streamableBytes;
    if (auto reserved = to.mipPageOffsets.TryReserve(from.mips.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = to.mipPageCounts.TryReserve(from.mips.Size()); !reserved) {
        return reserved;
    }

    for (const RenderSparseVolumeMipPages& mip : from.mips) {
        (void)to.mipPageOffsets.TryPushBack(mip.pageOffset);
        (void)to.mipPageCounts.TryPushBack(mip.pageCount);
    }

    if (auto copied = CopySpan(to.pageCoords, from.pageCoords); !copied) {
        return copied;
    }

    if (auto copied = CopySpan(to.tileIndices, from.tileIndices); !copied) {
        return copied;
    }

    if (auto copied = CopySpan(to.parentIndices, from.parentIndices); !copied) {
        return copied;
    }

    if (auto copied = CopySpan(to.tileDataOffsets, from.tileDataOffsets); !copied) {
        return copied;
    }

    if (auto copied = CopySpan(to.voxelCountsA, from.voxelCountsA); !copied) {
        return copied;
    }

    if (auto copied = CopySpan(to.rootData, from.rootData); !copied) {
        return copied;
    }

    return allMips ? CopySpan(to.streamable, from.streamable) : Result<void>::Success();
}

} // namespace

RenderSparseVolumeTextureFrame::RenderSparseVolumeTextureFrame(Allocator& allocator) noexcept
    : mipPageOffsets(allocator), mipPageCounts(allocator), pageCoords(allocator),
      tileIndices(allocator), parentIndices(allocator), tileDataOffsets(allocator),
      voxelCountsA(allocator), rootData(allocator), streamable(allocator) {
}

graphics::SparseVolumeTextureFrameView
RenderSparseVolumeTextureFrame::View(graphics::PixelFormat formatA,
                                     graphics::PixelFormat formatB) const noexcept {
    graphics::SparseVolumeTextureFrameView view;
    view.formatA = formatA;
    view.formatB = formatB;
    view.pageTableResolution = pageTableResolution;
    view.mipPageOffsets = mipPageOffsets.View();
    view.mipPageCounts = mipPageCounts.View();
    view.pageCoords = pageCoords.View();
    view.tileIndices = tileIndices.View();
    view.parentIndices = parentIndices.View();
    view.tileDataOffsets = tileDataOffsets.View();
    view.voxelCountsA = voxelCountsA.View();
    view.firstStreamingTile = firstStreamingTile;
    view.rootBytes = rootData.Size();
    view.streamableBytes = streamableBytes;
    return view;
}

RenderSparseVolumeTexture::RenderSparseVolumeTexture(Allocator& allocator) noexcept
    : frames(allocator) {
}

RenderSparseVolumeTextureTable::RenderSparseVolumeTextureTable(Allocator& allocator) noexcept
    : allocator_(&allocator), generations_(allocator), refusedGenerations_(allocator),
      rows_(allocator) {
}

Result<void>
RenderSparseVolumeTextureTable::Reserve(Span<const RenderSparseVolumeTextureAdd> adds) noexcept {
    usize ids = rows_.Size();
    for (const RenderSparseVolumeTextureAdd& add : adds) {
        if (!add.id.IsNull() && add.id.slot.index < RenderIdIndexLimit &&
            add.id.slot.index >= ids) {
            ids = usize(add.id.slot.index) + 1;
        }
    }

    return ReserveIds(ids);
}

Result<void> RenderSparseVolumeTextureTable::ReserveIds(usize ids) noexcept {
    if (auto reserved = generations_.TryEnsureCapacity(ids); !reserved) {
        return reserved;
    }

    if (auto reserved = refusedGenerations_.TryEnsureCapacity(ids); !reserved) {
        return reserved;
    }

    if (auto reserved = rows_.TryEnsureCapacity(ids); !reserved) {
        return reserved;
    }

    while (rows_.Size() < ids) {
        (void)generations_.TryPushBack(0);
        (void)refusedGenerations_.TryPushBack(0);
        (void)rows_.TryPushBack(UniquePtr<RenderSparseVolumeTexture>());
    }

    return Result<void>::Success();
}

Result<void>
RenderSparseVolumeTextureTable::Add(RenderSparseVolumeTextureId id,
                                    const RenderSparseVolumeTextureDesc& desc) noexcept {
    if (id.IsNull() || id.slot.index >= RenderIdIndexLimit) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto valid = ValidateDesc(desc); !valid) {
        return valid;
    }

    // 렌더러는 packet 전체를 먼저 Reserve한다. 따로 부른 Add는 여기서 늘린다.
    const RenderSparseVolumeTextureAdd one{id, desc};
    if (auto reserved = Reserve(Span<const RenderSparseVolumeTextureAdd>(&one, 1)); !reserved) {
        return reserved;
    }

    const uint32 index = id.slot.index;
    if (rows_[index]) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (id.slot.generation <= generations_[index]) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    auto made = UniquePtr<RenderSparseVolumeTexture>::TryMake(*allocator_, *allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    RenderSparseVolumeTexture& row = *made.Value();
    row.id = id;
    row.volumeResolution = desc.volumeResolution;
    row.formatA = desc.formatA;
    row.formatB = desc.formatB;
    row.fallbackA = desc.fallbackA;
    row.fallbackB = desc.fallbackB;
    row.streamingPoolSizeFactor = desc.streamingPoolSizeFactor;
    row.prefetchFrameCount = desc.prefetchFrameCount;
    row.prefetchPercentageStepSize = desc.prefetchPercentageStepSize;
    row.prefetchPercentageBias = desc.prefetchPercentageBias;
    row.streamSource = desc.streamSource;
    row.residency = desc.residency;
    if (auto reserved = row.frames.TryReserve(desc.frames.Size()); !reserved) {
        return reserved;
    }

    const bool allMips = desc.residency == RenderSparseVolumeTextureResidency::AllMips;
    for (const RenderSparseVolumeTextureFrameDesc& frame : desc.frames) {
        RenderSparseVolumeTextureFrame copy(*allocator_);
        if (auto copied = CopyFrame(frame, allMips, copy); !copied) {
            return copied;
        }

        (void)row.frames.TryPushBack(Move(copy));
    }

    row.revision = nextRevision_++;
    generations_[index] = id.slot.generation;
    refusedGenerations_[index] = 0;
    rows_[index] = Move(made.Value());
    ++liveCount_;
    return Result<void>::Success();
}

Result<void> RenderSparseVolumeTextureTable::Refuse(RenderSparseVolumeTextureId id) noexcept {
    const uint32 index = id.slot.index;
    if (id.IsNull() || index >= RenderIdIndexLimit) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (index >= rows_.Size()) {
        if (auto reserved = ReserveIds(usize(index) + 1); !reserved) {
            return reserved;
        }
    }

    if (rows_[index]) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (id.slot.generation < generations_[index]) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    generations_[index] = id.slot.generation;
    refusedGenerations_[index] = id.slot.generation;
    return Result<void>::Success();
}

bool RenderSparseVolumeTextureTable::IsKnown(RenderSparseVolumeTextureId id) const noexcept {
    return Find(id) != nullptr || (!id.IsNull() && id.slot.index < refusedGenerations_.Size() &&
                                   refusedGenerations_[id.slot.index] == id.slot.generation);
}

Result<void> RenderSparseVolumeTextureTable::Remove(RenderSparseVolumeTextureId id) noexcept {
    if (Find(id) == nullptr) {
        if (!IsKnown(id)) {
            return Result<void>::Failure(ErrorCode::StaleHandle);
        }

        refusedGenerations_[id.slot.index] = 0;
        return Result<void>::Success();
    }

    rows_[id.slot.index] = UniquePtr<RenderSparseVolumeTexture>();
    --liveCount_;
    return Result<void>::Success();
}

const RenderSparseVolumeTexture*
RenderSparseVolumeTextureTable::Find(RenderSparseVolumeTextureId id) const noexcept {
    if (id.IsNull() || id.slot.index >= rows_.Size() || !rows_[id.slot.index] ||
        generations_[id.slot.index] != id.slot.generation) {
        return nullptr;
    }

    return rows_[id.slot.index].Get();
}

const RenderSparseVolumeTexture*
RenderSparseVolumeTextureTable::AtIndex(uint32 index) const noexcept {
    return index < rows_.Size() ? rows_[index].Get() : nullptr;
}

} // namespace rocks::render

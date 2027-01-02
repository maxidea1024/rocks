#include "D3D12DeviceImpl.h"

namespace rocks::graphics::d3d12 {

namespace {

// CheckTextureMipCopy에 줄 텍스처 모양이다. arraySize는 slice 수를 그대로 둔다: 차원이 같은 두
// 텍스처의 slice 수 비교만 하므로 cube의 6배수도 같은 결과다.
TextureDesc MipCopyDescOf(const TextureRecord& record) noexcept {
    TextureDesc desc;
    desc.dimension = record.dimension;
    desc.width = record.width;
    desc.height = record.height;
    desc.depth = record.depth;
    desc.arraySize = record.slices;
    desc.format = record.format;
    desc.usage = record.usage;
    desc.mipLevels = record.mipLevels;
    desc.sampleCount = record.sampleCount;
    return desc;
}

// CopyTextureMips의 상태 전이를 모아 한 번에 낸다. 가득 차면 나눠 낸다.
class MipCopyBarriers {
public:
    explicit MipCopyBarriers(ID3D12GraphicsCommandList& list) noexcept : list_(list) {
    }

    // subresource 하나를 제출한 상태에서 copy로(toResting이면 거꾸로) 바꾼다. 이미 같은 상태면
    // 넣지 않는다.
    void Add(const TextureRecord& record, uint32 mipLevel, uint32 slice, D3D12_RESOURCE_STATES copy,
             bool toResting) noexcept {
        const D3D12_RESOURCE_STATES resting = record.committed.At(mipLevel, slice);
        if (resting == copy) {
            return;
        }

        if (count_ == Capacity) {
            Flush();
        }

        const uint32 subresource =
            d3d12::SubresourceIndex(mipLevel, slice, 0, record.mipLevels, record.slices);
        barriers_[count_] =
            TransitionSubresource(record.resource.Get(), subresource, toResting ? copy : resting,
                                  toResting ? resting : copy);
        ++count_;
    }

    void Flush() noexcept {
        if (count_ != 0) {
            list_.ResourceBarrier(count_, barriers_);
            count_ = 0;
        }
    }

private:
    static constexpr uint32 Capacity = 32;

    ID3D12GraphicsCommandList& list_;
    D3D12_RESOURCE_BARRIER barriers_[Capacity] = {};
    uint32 count_ = 0;
};

} // namespace

// 버퍼 구간을 동기로 읽는다(시험·캡처용). 업로드 기록 뒤에 복사를 붙여 앞선 갱신 뒤의 내용을
// 본다. 버퍼는 COMMON에서 복사 원본으로 암묵 승격된다.
Result<void> D3D12Device::ReadBuffer(BufferHandle handle, uint64 offset, Span<uint8> out) noexcept {
    auto owner = ownership_.Check();
    if (!owner) {
        return owner;
    }

    platform::LockGuard lock(gate_);
    const BufferRecord* record = buffers_.Find(handle.slot);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (recording_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (out.Size() == 0 || !AllowsBufferTransfer(record->desc.usage) || offset > record->size ||
        out.Size() > record->size - offset) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ReadbackRecord readback;
    readback.rowBytes = out.Size();
    readback.rows = 1;
    readback.total = out.Size();
    readback.footprint.Footprint.RowPitch = static_cast<UINT>(out.Size());
    if (auto acquired = AcquireReadbackBuffer(readback); !acquired) {
        return acquired;
    }

    auto reserved = ReserveRetireCapacity(1);
    if (!reserved) {
        return reserved;
    }

    // 버퍼는 암묵 승격으로 상태가 바뀐다. 같은 업로드 기록에서 이미 복사 대상으로 승격됐으면
    // 복사 원본으로 다시 승격할 수 없으므로 쌓인 업로드를 먼저 제출한다(제출 끝에 COMMON으로
    // 돌아온다).
    auto pending = FlushUploadsLocked();
    if (!pending) {
        return Result<void>::Failure(pending.Error());
    }

    auto opened = OpenUploadList();
    if (!opened) {
        return opened;
    }

    uploadList_->CopyBufferRegion(readback.resource.Get(), 0, record->resource.Get(), offset,
                                  out.Size());
    auto flushed = FlushUploadsLocked();
    if (!flushed) {
        KeepUntilDestruction(Move(readback.resource));
        return Result<void>::Failure(flushed.Error());
    }

    readback.fenceValue = flushed.Value();
    auto added = readbacks_.TryAdd(Move(readback));
    if (!added) {
        // 제출한 복사가 아직 쓰는 자원이다. 완료를 기다리지 않고 놓지 않도록 소멸 때까지 둔다.
        KeepUntilDestruction(Move(readback.resource));
        return Result<void>::Failure(added.Error());
    }

    const ReadbackHandle readbackHandle{added.Value()};
    auto waited = WaitFenceOwner(flushed.Value());
    Result<void> outcome = Result<void>::Success();
    if (!waited) {
        outcome = Move(waited);
    } else {
        auto copied = TryReadbackLocked(readbackHandle, out);
        if (!copied || !copied.Value()) {
            outcome = Fail("buffer readback did not complete");
        }
    }

    ReleaseReadbackLocked(readbackHandle);
    return outcome;
}

// 텍스처 mip·plane 하나를 동기로 읽는다(시험·캡처용). ReadPixels와 같은 경로다.
Result<void> D3D12Device::ReadTexture(TextureHandle handle, uint32 mipLevel, uint32 plane,
                                      Span<uint8> out) noexcept {
    auto owner = ownership_.Check();
    if (!owner) {
        return owner;
    }
    platform::LockGuard lock(gate_);
    const TextureRecord* record = textures_.Find(handle.slot);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }
    if (recording_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }
    const uint64 image =
        PixelFormatPlaneImageBytes(record->format, plane, MipExtent(record->width, mipLevel),
                                   MipExtent(record->height, mipLevel));
    const uint32 depth =
        record->dimension == TextureDimension::Texture3D ? MipExtent(record->depth, mipLevel) : 1u;
    if (record->view || mipLevel >= record->mipLevels || image == 0 ||
        out.Size() != image * depth * record->slices) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }
    // 초기 데이터·갱신 업로드가 먼저 실행되도록 같은 업로드 기록 뒤에 복사를 붙인다. slice마다
    // subresource 하나를 읽어 초기 픽셀과 같은 순서로 잇는다(3D는 subresource 하나가 모든 깊이 면).
    const usize sliceBytes = static_cast<usize>(image * depth);
    for (uint32 slice = 0; slice < record->slices; ++slice) {
        auto requested =
            RequestReadbackLocked(handle, mipLevel, slice, ReadbackSource::MipSlice, plane);
        if (!requested) {
            return Result<void>::Failure(requested.Error());
        }
        const ReadbackHandle readback = requested.Value().handle;
        auto waited = WaitFenceOwner(requested.Value().completion.value);
        Result<void> outcome = Result<void>::Success();
        if (!waited) {
            outcome = Move(waited);
        } else {
            auto copied = TryReadbackLocked(readback, out.Slice(slice * sliceBytes, sliceBytes));
            if (!copied || !copied.Value()) {
                outcome = Fail("readback did not complete");
            }
        }
        ReleaseReadbackLocked(readback);
        if (!outcome) {
            return outcome;
        }
    }
    return Result<void>::Success();
}

Result<void> D3D12Device::ReadPixels(TextureHandle handle, Span<uint8> out) noexcept {
    auto owner = ownership_.Check();
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }
    platform::LockGuard lock(gate_);

    const TextureRecord* record = textures_.Find(handle.slot);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }
    const usize size =
        static_cast<usize>(PixelFormatImageBytes(record->format, record->width, record->height));
    if (!record->renderTarget || record->sampleCount > 1 || out.Size() != size || recording_) {
        return Result<void>::Failure(recording_ ? ErrorCode::Busy : ErrorCode::InvalidArgument);
    }
    // 비동기 readback과 같은 경로로 복사를 제출하고 그 fence를 기다린다(시험·캡처용 동기 경로).
    auto requested = RequestReadbackLocked(handle, 0, 0, ReadbackSource::TargetImage);
    if (!requested) {
        return Result<void>::Failure(requested.Error());
    }
    const ReadbackHandle readback = requested.Value().handle;
    auto waited = WaitFenceOwner(requested.Value().completion.value);
    Result<void> outcome = Result<void>::Success();
    if (!waited) {
        outcome = Move(waited);
    } else {
        auto copied = TryReadbackLocked(readback, out);
        if (!copied || !copied.Value()) {
            outcome = Fail("readback did not complete");
        }
    }
    ReleaseReadbackLocked(readback);
    return outcome;
}

Result<void> D3D12Device::UpdateBuffer(BufferHandle handle, uint64 offset,
                                       Span<const uint8> data) noexcept {
    platform::LockGuard lock(gate_);
    BufferRecord* record = buffers_.Find(handle.slot);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (data.Size() == 0 || !AllowsBufferTransfer(record->desc.usage) || offset > record->size ||
        data.Size() > record->size - offset) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return RecordBufferUpload(*record, offset, data);
}

Result<void> D3D12Device::UpdateTexture(TextureHandle handle, uint32 mipLevel,
                                        Span<const uint8> pixels) noexcept {
    platform::LockGuard lock(gate_);
    TextureRecord* record = textures_.Find(handle.slot);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }
    if (record->view || record->depthTarget || record->sampleCount > 1 || !record->heap.IsNull() ||
        mipLevel >= record->mipLevels || pixels.Size() != MipBytes(*record, mipLevel)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }
    return RecordTextureUpload(*record, mipLevel, 1, pixels, true);
}

// 사각형 footprint를 직접 만든다(mip 전체로 GetCopyableFootprints를 쓰지 않는다): 크기는 사각형을
// 블록 끝까지 올린 값, 행 간격은 행 byte를 D3D12_TEXTURE_DATA_PITCH_ALIGNMENT로 올린 값, 시작은
// 배치 정렬이다. ring에 그 간격으로 옮기고 대상 (x, y)로 CopyTextureRegion한다.
Result<void> D3D12Device::UpdateTextureRegion(TextureHandle handle, uint32 mipLevel,
                                              const TextureRegion2D& region, uint64 sourceRowPitch,
                                              Span<const uint8> pixels) noexcept {
    platform::LockGuard lock(gate_);
    TextureRecord* record = textures_.Find(handle.slot);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }
    if (record->view || record->depthTarget || !record->heap.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }
    auto layout = CheckTextureRegion(DescribeRecord(*record), mipLevel, region, sourceRowPitch,
                                     pixels.Size());
    if (!layout) {
        return Result<void>::Failure(layout.Error());
    }
    const TextureRegionLayout& shape = layout.Value();
    const uint64 rowPitch = (shape.rowBytes + D3D12_TEXTURE_DATA_PITCH_ALIGNMENT - 1) /
                            D3D12_TEXTURE_DATA_PITCH_ALIGNMENT * D3D12_TEXTURE_DATA_PITCH_ALIGNMENT;
    auto space = StageUpload(rowPitch * shape.blockRows, TexturePlacementAlignment);
    if (!space) {
        return Result<void>::Failure(space.Error());
    }
    auto opened = OpenUploadList();
    if (!opened) {
        return opened;
    }
    CopyTextureRegionRows(shape, pixels.Data(), sourceRowPitch, space.Value().data, rowPitch);
    const PixelFormatInfo& info = GetPixelFormatInfo(record->format);
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint = {};
    footprint.Offset = space.Value().offset;
    footprint.Footprint.Format = record->resource->GetDesc().Format;
    footprint.Footprint.Width = shape.blockColumns * info.blockWidth;
    footprint.Footprint.Height = shape.blockRows * info.blockHeight;
    footprint.Footprint.Depth = 1;
    footprint.Footprint.RowPitch = static_cast<UINT>(rowPitch);
    // 3D의 layer는 mip subresource 하나 안의 깊이 면이고, 나머지 차원은 배열 slice다.
    const bool volume = record->dimension == TextureDimension::Texture3D;
    const uint32 slice = volume ? 0u : region.layer;
    const uint32 subresource =
        d3d12::SubresourceIndex(mipLevel, slice, 0, record->mipLevels, record->slices);
    CopyTextureFrom(*record, mipLevel, slice, subresource, space.Value().resource, footprint, true,
                    region.x, region.y, volume ? region.layer : 0u);
    return Result<void>::Success();
}

// 업로드 기록에 지우기를 쌓는다. 제출한 상태에서 render target 상태로 바꿨다가 되돌린다(상태
// 중립). RTV는 mip마다 모든 층(3D는 깊이 면)을 담고, 기록 중이 아니라 비어 있는 패스용 칸을
// 쓴다(RTV는 기록할 때 읽힌다).
Result<void> D3D12Device::ClearRenderTexture(TextureHandle handle,
                                             const ClearColor& color) noexcept {
    auto owner = ownership_.Check();
    if (!owner) {
        return owner;
    }

    platform::LockGuard lock(gate_);
    const TextureRecord* record = textures_.Find(handle.slot);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (recording_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (record->view || !record->renderTarget || record->sampleCount > 1 ||
        !record->heap.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto opened = OpenUploadList();
    if (!opened) {
        return opened;
    }

    const D3D12_RESOURCE_STATES first = record->committed.At(0, 0);
    bool uniform = true;
    for (uint32 index = 1; index < record->committed.Count(); ++index) {
        uniform = uniform && record->committed[index] == first;
    }

    const auto transition = [&](bool toTarget) noexcept {
        const auto move = [&](uint32 subresource, D3D12_RESOURCE_STATES resting) noexcept {
            if (resting == D3D12_RESOURCE_STATE_RENDER_TARGET) {
                return;
            }

            const D3D12_RESOURCE_BARRIER barrier =
                TransitionSubresource(record->resource.Get(), subresource,
                                      toTarget ? resting : D3D12_RESOURCE_STATE_RENDER_TARGET,
                                      toTarget ? D3D12_RESOURCE_STATE_RENDER_TARGET : resting);
            uploadList_->ResourceBarrier(1, &barrier);
        };
        if (uniform) {
            move(D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, first);
            return;
        }

        for (uint32 slice = 0; slice < record->slices; ++slice) {
            for (uint32 level = 0; level < record->mipLevels; ++level) {
                move(d3d12::SubresourceIndex(level, slice, 0, record->mipLevels, record->slices),
                     record->committed.At(level, slice));
            }
        }
    };
    transition(true);
    const bool volume = record->dimension == TextureDimension::Texture3D;
    const ClearColor clear = ResolveClearColor(record->format, color);
    const float values[4] = {clear.r, clear.g, clear.b, clear.a};
    const D3D12_CPU_DESCRIPTOR_HANDLE view = rtvs_.Cpu(scratchRtvs_[0]);
    for (uint32 level = 0; level < record->mipLevels; ++level) {
        WriteRenderTargetView(*record, level, 0, view,
                              volume ? MipExtent(record->depth, level) : record->slices);
        uploadList_->ClearRenderTargetView(view, values, 0, nullptr);
    }

    transition(false);
    return Result<void>::Success();
}

Result<GpuFencePoint> D3D12Device::SubmitUploads() noexcept {
    auto owner = ownership_.Check();
    if (!owner) {
        return Result<GpuFencePoint>::Failure(owner.Error());
    }
    platform::LockGuard lock(gate_);
    if (recording_) {
        return Result<GpuFencePoint>::Failure(ErrorCode::Busy);
    }
    auto flushed = FlushUploadsLocked();
    if (!flushed) {
        return Result<GpuFencePoint>::Failure(flushed.Error());
    }
    return Result<GpuFencePoint>::Success(timeline_.Point(flushed.Value()));
}

UploadStats D3D12Device::UploadStatistics() const noexcept {
    platform::LockGuard lock(gate_);
    UploadStats stats;
    stats.ringCapacity = ring_.Capacity();
    stats.ringUsed = ring_.UsedBytes();
    stats.ringWraps = ring_.Wraps();
    stats.dedicatedUploads = dedicatedUploads_;
    stats.readbackBuffersCreated = readbackBuffersCreated_;
    stats.readbackBuffersReused = readbackBuffersReused_;
    stats.pending = uploadOpen_;
    return stats;
}

Result<StagingBuffer> D3D12Device::AcquireStaging(uint64 bytes) noexcept {
    return staging_->Acquire(bytes);
}

Result<void> D3D12Device::UploadTextureFromStaging(TextureHandle handle, uint32 mipLevel,
                                                   StagingHandle staging, uint64 offset) noexcept {
    platform::LockGuard lock(gate_);
    TextureRecord* record = textures_.Find(handle.slot);
    auto memory = staging_->Find(staging);
    if (record == nullptr || !memory) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }
    const uint32 width = MipExtent(record->width, mipLevel);
    const uint64 rowBytes = PixelFormatRowBytes(record->format, width);
    const uint64 bytes = mipLevel < record->mipLevels ? MipBytes(*record, mipLevel) : 0u;
    if (record->view || record->renderTarget || record->depthTarget ||
        mipLevel >= record->mipLevels || bytes == 0 || offset > memory.Value().size ||
        bytes > memory.Value().size - offset) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint = {};
    UINT64 total = 0;
    const D3D12_RESOURCE_DESC resourceDesc = record->resource->GetDesc();
    device_->GetCopyableFootprints(&resourceDesc, mipLevel, 1, 0, &footprint, nullptr, nullptr,
                                   &total);
    // 행 간격이 장치 정렬과 같고 slice마다의 시작이 배치 정렬이면 staging에서 바로 복사한다(3D 깊이
    // 면은 RowPitch × 행 수 간격으로 이어진다). 아니면 ring에 장치 정렬로 다시 옮긴다(RenderBase
    // 6.5절: 장치 정렬은 렌더 업로드가 맞춘다). 다중 plane은 plane마다 footprint가 달라 늘 옮긴다.
    const uint64 sliceBytes = bytes / record->slices;
    const bool placed = offset % TexturePlacementAlignment == 0 &&
                        (record->slices == 1 || sliceBytes % TexturePlacementAlignment == 0);
    if (PixelFormatPlaneCount(record->format) != 1 || footprint.Footprint.RowPitch != rowBytes ||
        !placed) {
        return RecordTextureUpload(
            *record, mipLevel, 1,
            Span<const uint8>(memory.Value().data + offset, static_cast<usize>(bytes)), true);
    }
    auto opened = OpenUploadList();
    if (!opened) {
        return opened;
    }
    auto marked = staging_->MarkPending(staging);
    if (!marked) {
        return marked;
    }
    // 같은 mip의 slice는 footprint의 모양이 같고 시작만 다르다.
    for (uint32 slice = 0; slice < record->slices; ++slice) {
        footprint.Offset = offset + sliceBytes * slice;
        CopyTextureFrom(
            *record, mipLevel, slice,
            d3d12::SubresourceIndex(mipLevel, slice, 0, record->mipLevels, record->slices),
            static_cast<ID3D12Resource*>(memory.Value().resource), footprint, true);
    }
    return Result<void>::Success();
}

Result<void> D3D12Device::UploadBufferFromStaging(BufferHandle handle, uint64 destinationOffset,
                                                  StagingHandle staging, uint64 sourceOffset,
                                                  uint64 size) noexcept {
    platform::LockGuard lock(gate_);
    BufferRecord* record = buffers_.Find(handle.slot);
    auto memory = staging_->Find(staging);
    if (record == nullptr || !memory) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (size == 0 || !AllowsBufferTransfer(record->desc.usage) ||
        destinationOffset > record->size || size > record->size - destinationOffset ||
        sourceOffset > memory.Value().size || size > memory.Value().size - sourceOffset) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }
    auto opened = OpenUploadList();
    if (!opened) {
        return opened;
    }
    auto marked = staging_->MarkPending(staging);
    if (!marked) {
        return marked;
    }
    UseBufferInUpload(*record, D3D12_RESOURCE_STATE_COPY_DEST);
    uploadList_->CopyBufferRegion(record->resource.Get(), destinationOffset,
                                  static_cast<ID3D12Resource*>(memory.Value().resource),
                                  sourceOffset, size);
    return Result<void>::Success();
}

Result<void> D3D12Device::UploadBufferFromBuffer(BufferHandle destination, uint64 destinationOffset,
                                                 BufferHandle source, uint64 sourceOffset,
                                                 uint64 size) noexcept {
    platform::LockGuard lock(gate_);
    BufferRecord* to = buffers_.Find(destination.slot);
    BufferRecord* from = buffers_.Find(source.slot);
    if (to == nullptr || from == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (destination == source) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto valid = CheckBufferCopy(to->desc, destinationOffset, from->desc, sourceOffset, size);
    if (!valid) {
        return valid;
    }

    auto opened = OpenUploadList();
    if (!opened) {
        return opened;
    }

    UseBufferInUpload(*from, D3D12_RESOURCE_STATE_COPY_SOURCE);
    UseBufferInUpload(*to, D3D12_RESOURCE_STATE_COPY_DEST);
    uploadList_->CopyBufferRegion(to->resource.Get(), destinationOffset, from->resource.Get(),
                                  sourceOffset, size);
    return Result<void>::Success();
}

Result<void> D3D12Device::CopyTextureMips(TextureHandle destination, uint32 destinationMip,
                                          TextureHandle source, uint32 sourceMip,
                                          uint32 mipCount) noexcept {
    platform::LockGuard lock(gate_);
    const TextureRecord* to = textures_.Find(destination.slot);
    const TextureRecord* from = textures_.Find(source.slot);
    if (to == nullptr || from == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (destination == source || to->view || from->view) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto valid = CheckTextureMipCopy(MipCopyDescOf(*to), destinationMip, MipCopyDescOf(*from),
                                     sourceMip, mipCount);
    if (!valid) {
        return valid;
    }

    auto opened = OpenUploadList();
    if (!opened) {
        return opened;
    }

    // 업로드 기록은 프레임 기록보다 먼저 실행되므로 제출한 상태(committed)에서 복사 상태로
    // 바꿨다가 되돌린다(CopyTextureFrom과 같은 규칙). barrier를 한데 모아 복사끼리 기다리지 않게
    // 한다.
    MipCopyBarriers barriers(*uploadList_.Get());
    const auto transition = [&](bool toResting) noexcept {
        for (uint32 index = 0; index < mipCount; ++index) {
            for (uint32 slice = 0; slice < from->slices; ++slice) {
                barriers.Add(*to, destinationMip + index, slice, D3D12_RESOURCE_STATE_COPY_DEST,
                             toResting);
                barriers.Add(*from, sourceMip + index, slice, D3D12_RESOURCE_STATE_COPY_SOURCE,
                             toResting);
            }
        }

        barriers.Flush();
    };
    transition(false);
    for (uint32 index = 0; index < mipCount; ++index) {
        for (uint32 slice = 0; slice < from->slices; ++slice) {
            // 3D는 subresource 하나가 모든 깊이 면이다.
            D3D12_TEXTURE_COPY_LOCATION target = {};
            target.pResource = to->resource.Get();
            target.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            target.SubresourceIndex = d3d12::SubresourceIndex(destinationMip + index, slice, 0,
                                                              to->mipLevels, to->slices);
            D3D12_TEXTURE_COPY_LOCATION origin = {};
            origin.pResource = from->resource.Get();
            origin.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            origin.SubresourceIndex =
                d3d12::SubresourceIndex(sourceMip + index, slice, 0, from->mipLevels, from->slices);
            uploadList_->CopyTextureRegion(&target, 0, 0, 0, &origin, nullptr);
        }
    }

    transition(true);
    return Result<void>::Success();
}

void D3D12Device::ReleaseStaging(StagingHandle staging) noexcept {
    staging_->Release(staging);
}

StagingStats D3D12Device::StagingStatistics() const noexcept {
    return staging_->Stats();
}

Result<ReadbackRequest> D3D12Device::RequestReadback(TextureHandle target, uint32 mipLevel,
                                                     uint32 layer) noexcept {
    auto owner = ownership_.Check();
    if (!owner) {
        return Result<ReadbackRequest>::Failure(owner.Error());
    }
    platform::LockGuard lock(gate_);
    if (recording_) {
        return Result<ReadbackRequest>::Failure(ErrorCode::Busy);
    }
    return RequestReadbackLocked(target, mipLevel, layer, ReadbackSource::TargetImage);
}

Result<bool> D3D12Device::TryReadback(ReadbackHandle handle, Span<uint8> out) noexcept {
    auto owner = ownership_.Check();
    if (!owner) {
        return Result<bool>::Failure(owner.Error());
    }
    platform::LockGuard lock(gate_);
    return TryReadbackLocked(handle, out);
}

void D3D12Device::ReleaseReadback(ReadbackHandle handle) noexcept {
    if (!ownership_.Check()) {
        return;
    }
    platform::LockGuard lock(gate_);
    ReleaseReadbackLocked(handle);
}

// 업로드 기록 list를 연다(잠금 안). 이미 열려 있으면 그대로 쓴다.
Result<void> D3D12Device::OpenUploadList() noexcept {
    if (uploadOpen_) {
        return Result<void>::Success();
    }
    auto picked = PickCommandAllocator();
    if (!picked) {
        return Result<void>::Failure(picked.Error());
    }
    AllocatorRecord& record = allocators_[picked.Value()];
    if (FAILED(record.allocator->Reset()) ||
        FAILED(uploadList_->Reset(record.allocator.Get(), nullptr))) {
        return Fail("upload command list reset failed");
    }
    record.inUse = true;
    uploadAllocator_ = picked.Value();
    uploadOpen_ = true;
    return Result<void>::Success();
}

// 업로드 ring의 크기가 모자라면 기다리는 대신 키운다. 기다리면 소유 스레드가 GPU의 앞 프레임이 끝날
// 때까지 멈춘다. 상한(MaxUploadRingBytes)에 닿은 뒤에만 기다린다.
bool D3D12Device::GrowUploadRing(uint64 size) noexcept {
    const uint64 bytes = ring_.GrownCapacity(size);
    if (bytes == 0 || !retired_.TryEnsureCapacity(retired_.Size() + 1)) {
        return false;
    }

    ComRef<ID3D12Resource> grown;
    const D3D12_HEAP_PROPERTIES heap = HeapProperties(D3D12_HEAP_TYPE_UPLOAD);
    const D3D12_RESOURCE_DESC buffer = BufferResource(bytes);
    void* mapped = nullptr;
    const D3D12_RANGE noRead = {0, 0};
    if (FAILED(device_->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &buffer,
                                                D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                IID_PPV_ARGS(grown.Out()))) ||
        FAILED(grown->Map(0, &noRead, &mapped))) {
        return false;
    }

    Retired entry;
    entry.object.Attach(ringBuffer_.Detach());
    entry.fenceValue = ring_.NewestFence();
    entry.uploadPending = ring_.HasOpenAllocations();
    auto pushed = retired_.TryPushBack(Move(entry));
    (void)pushed;
    ringBuffer_ = Move(grown);
    ringData_ = static_cast<uint8*>(mapped);
    ring_.Grow(bytes);
    return true;
}

// size byte 업로드 공간을 잡는다(잠금 안). ring에 자리가 없으면 키운다. 더 키울 수 없으면 소유
// 스레드는 쌓인 업로드를 제출하고 가장 오래된 묶음의 fence를 기다려 비운다. 다른 스레드이거나
// 그래도 없으면 전용 staging을 만들고 그 업로드 묶음의 fence 뒤에 놓는다.
Result<D3D12Device::UploadSpace> D3D12Device::StageUpload(uint64 size, uint64 alignment) noexcept {
    for (;;) {
        ring_.Reclaim(fence_->GetCompletedValue());
        auto offset = ring_.Allocate(size, alignment);
        if (offset) {
            return Result<UploadSpace>::Success(
                UploadSpace{ringBuffer_.Get(), offset.Value(), ringData_ + offset.Value()});
        }
        if (offset.Error() == ErrorCode::CapacityExceeded && GrowUploadRing(size)) {
            continue;
        }
        // ring보다 크면 비워도 들어가지 않는다.
        if (offset.Error() != ErrorCode::CapacityExceeded || size > ring_.Capacity() ||
            !ownership_.IsOwner()) {
            break;
        }
        if (ring_.HasOpenAllocations()) {
            auto flushed = FlushUploadsLocked();
            if (!flushed) {
                return Result<UploadSpace>::Failure(flushed.Error());
            }

            // 열린 기록 없이 ring에만 남은 할당이다(장치를 잃어 기록을 열지 못한 뒤 등). 제출할
            // 것이 없어 더 비지 않으므로 전용 공간으로 간다.
            if (flushed.Value() == 0) {
                break;
            }

            continue;
        }
        const uint64 oldest = ring_.OldestFence();
        if (oldest == 0 || oldest == RetainUntilDestructionFence) {
            break;
        }
        auto waited = WaitFenceOwner(oldest);
        if (!waited) {
            return Result<UploadSpace>::Failure(waited.Error());
        }
    }

    ComRef<ID3D12Resource> dedicated;
    const D3D12_HEAP_PROPERTIES heap = HeapProperties(D3D12_HEAP_TYPE_UPLOAD);
    const D3D12_RESOURCE_DESC buffer = BufferResource(size);
    void* mapped = nullptr;
    const D3D12_RANGE noRead = {0, 0};
    if (FAILED(device_->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &buffer,
                                                D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                IID_PPV_ARGS(dedicated.Out()))) ||
        FAILED(dedicated->Map(0, &noRead, &mapped))) {
        return FailWith<UploadSpace>("upload staging creation failed");
    }
    ID3D12Resource* resource = dedicated.Get();
    Retired entry;
    entry.object.Attach(dedicated.Detach());
    entry.uploadPending = true;
    auto pushed = retired_.TryPushBack(Move(entry));
    if (!pushed) {
        return Result<UploadSpace>::Failure(pushed.Error());
    }
    ++dedicatedUploads_;
    return Result<UploadSpace>::Success(UploadSpace{resource, 0, static_cast<uint8*>(mapped)});
}

void D3D12Device::UseBufferInUpload(BufferRecord& record, D3D12_RESOURCE_STATES state) noexcept {
    // 승격된 버퍼는 같은 기록에서 다른 상태로 다시 승격되지 않는다.
    if (record.uploadBatch == uploadBatch_ && record.uploadState != state) {
        const D3D12_RESOURCE_BARRIER barrier =
            TransitionBarrier(record.resource.Get(), record.uploadState, state);
        uploadList_->ResourceBarrier(1, &barrier);
    }

    record.uploadBatch = uploadBatch_;
    record.uploadState = state;
}

// 버퍼 구간 복사를 업로드 기록에 쌓는다(잠금 안).
Result<void> D3D12Device::RecordBufferUpload(BufferRecord& target, uint64 offset,
                                             Span<const uint8> data) noexcept {
    auto space = StageUpload(data.Size(), BufferUploadAlignment);
    if (!space) {
        return Result<void>::Failure(space.Error());
    }
    platform::MemoryCopy(space.Value().data, data.Data(), data.Size());
    auto opened = OpenUploadList();
    if (!opened) {
        return opened;
    }
    // StageUpload가 쌓인 기록을 제출할 수 있으므로 상태는 여기서 정한다.
    UseBufferInUpload(target, D3D12_RESOURCE_STATE_COPY_DEST);
    uploadList_->CopyBufferRegion(target.resource.Get(), offset, space.Value().resource,
                                  space.Value().offset, data.Size());
    return Result<void>::Success();
}

// footprint 배치의 원본에서 mip·slice 하나의 plane 하나(subresource)로 복사를 기록한다. restore면
// 제출한 상태(committed)에서 복사 대상으로 바꿨다가 되돌린다(업로드 기록은 프레임 기록보다 먼저
// 실행되므로 상태 중립이어야 한다). 처음 생성(COPY_DEST)이면 복사 뒤 셰이더 읽기 상태로 바꾸고
// 그것을 추적 상태로 삼는다. 상태는 mip × slice 단위로 추적하고 그 plane들이 함께 따른다.
void D3D12Device::CopyTextureFrom(TextureRecord& record, uint32 mipLevel, uint32 slice,
                                  uint32 subresource, ID3D12Resource* source,
                                  const D3D12_PLACED_SUBRESOURCE_FOOTPRINT& footprint, bool restore,
                                  uint32 destinationX, uint32 destinationY,
                                  uint32 destinationZ) noexcept {
    const D3D12_RESOURCE_STATES resting =
        restore ? record.committed.At(mipLevel, slice) : ShaderReadStates;
    if (restore && resting != D3D12_RESOURCE_STATE_COPY_DEST) {
        const D3D12_RESOURCE_BARRIER toCopy = TransitionSubresource(
            record.resource.Get(), subresource, resting, D3D12_RESOURCE_STATE_COPY_DEST);
        uploadList_->ResourceBarrier(1, &toCopy);
    }
    D3D12_TEXTURE_COPY_LOCATION destination = {};
    destination.pResource = record.resource.Get();
    destination.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    destination.SubresourceIndex = subresource;
    D3D12_TEXTURE_COPY_LOCATION from = {};
    from.pResource = source;
    from.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    from.PlacedFootprint = footprint;
    uploadList_->CopyTextureRegion(&destination, destinationX, destinationY, destinationZ, &from,
                                   nullptr);
    if (resting != D3D12_RESOURCE_STATE_COPY_DEST) {
        const D3D12_RESOURCE_BARRIER back = TransitionSubresource(
            record.resource.Get(), subresource, D3D12_RESOURCE_STATE_COPY_DEST, resting);
        uploadList_->ResourceBarrier(1, &back);
    }
    if (!restore) {
        record.committed.At(mipLevel, slice) = resting;
        record.current.At(mipLevel, slice) = resting;
    }
}

// 빈틈 없는 행의 픽셀(mip firstMip부터 count개, mip 안은 plane 순서)을 장치 행 정렬로 ring에
// 옮기고 복사를 기록한다. 블록 압축 형식의 행은 블록 행이다.
Result<void> D3D12Device::RecordTextureUpload(TextureRecord& record, uint32 firstMip, uint32 count,
                                              Span<const uint8> pixels, bool restore) noexcept {
    const uint32 planes = PixelFormatPlaneCount(record.format);
    const D3D12_RESOURCE_DESC resourceDesc = record.resource->GetDesc();
    // 두 번 훑는다: 처음에는 subresource마다 배치 정렬된 위치에 이어 놓을 전체 크기를 재고,
    // 자리를 잡은 뒤 같은 순서로 다시 footprint를 구해 행을 옮기고 복사를 기록한다(slice 수가
    // 커도 고정 배열이 필요 없다).
    uint64 total = 0;
    for (uint32 index = 0; index < count; ++index) {
        for (uint32 slice = 0; slice < record.slices; ++slice) {
            for (uint32 plane = 0; plane < planes; ++plane) {
                const uint32 subresource = d3d12::SubresourceIndex(firstMip + index, slice, plane,
                                                                   record.mipLevels, record.slices);
                UINT64 bytes = 0;
                device_->GetCopyableFootprints(&resourceDesc, subresource, 1, 0, nullptr, nullptr,
                                               nullptr, &bytes);
                total = (total + TexturePlacementAlignment - 1) / TexturePlacementAlignment *
                            TexturePlacementAlignment +
                        bytes;
            }
        }
    }
    auto space = StageUpload(total, TexturePlacementAlignment);
    if (!space) {
        return Result<void>::Failure(space.Error());
    }
    auto opened = OpenUploadList();
    if (!opened) {
        return opened;
    }
    usize sourceOffset = 0;
    uint64 placed = 0;
    for (uint32 index = 0; index < count; ++index) {
        const uint32 level = firstMip + index;
        const uint32 width = MipExtent(record.width, level);
        const uint32 height = MipExtent(record.height, level);
        const uint32 depth =
            record.dimension == TextureDimension::Texture3D ? MipExtent(record.depth, level) : 1u;
        for (uint32 slice = 0; slice < record.slices; ++slice) {
            for (uint32 plane = 0; plane < planes; ++plane) {
                const uint32 subresource =
                    d3d12::SubresourceIndex(level, slice, plane, record.mipLevels, record.slices);
                D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint = {};
                UINT64 bytes = 0;
                device_->GetCopyableFootprints(&resourceDesc, subresource, 1, 0, &footprint,
                                               nullptr, nullptr, &bytes);
                placed = (placed + TexturePlacementAlignment - 1) / TexturePlacementAlignment *
                         TexturePlacementAlignment;
                const usize rowBytes =
                    static_cast<usize>(PixelFormatPlaneRowBytes(record.format, plane, width));
                const uint32 rows = PixelFormatPlaneRows(record.format, plane, height);
                // 3D 깊이 면은 footprint 안에서 RowPitch × 행 수 간격으로 이어진다.
                const usize slicePitch = static_cast<usize>(footprint.Footprint.RowPitch) * rows;
                uint8* destination = space.Value().data + placed;
                for (uint32 z = 0; z < depth; ++z) {
                    for (uint32 row = 0; row < rows; ++row) {
                        platform::MemoryCopy(
                            destination + z * slicePitch +
                                static_cast<usize>(row) * footprint.Footprint.RowPitch,
                            pixels.Data() + sourceOffset + row * rowBytes, rowBytes);
                    }
                    sourceOffset += rowBytes * rows;
                }
                footprint.Offset = space.Value().offset + placed;
                CopyTextureFrom(record, level, slice, subresource, space.Value().resource,
                                footprint, restore);
                placed += bytes;
            }
        }
    }
    return Result<void>::Success();
}

// 쌓인 업로드 기록을 제출하고 그 fence 값을 돌려준다(잠금 안, 소유 스레드). 없으면 0이다.
Result<uint64> D3D12Device::FlushUploadsLocked() noexcept {
    if (!uploadOpen_) {
        return Result<uint64>::Success(0);
    }
    uploadOpen_ = false;
    ++uploadBatch_;
    AllocatorRecord& record = allocators_[uploadAllocator_];
    record.inUse = false;
    if (FAILED(uploadList_->Close())) {
        // 아무것도 제출하지 않았다. 기록이 쓰던 공간은 지금까지의 제출 뒤에 다시 쓴다.
        record.fenceValue = fenceValue_;
        ring_.CloseBatch(fenceValue_);
        staging_->AssignPending(fenceValue_);
        AssignPendingUploads(fenceValue_);
        return FailWith<uint64>("upload command list close failed");
    }
    ID3D12CommandList* lists[] = {uploadList_.Get()};
    queue_->ExecuteCommandLists(1, lists);
    auto signaled = SignalQueue();
    const uint64 value = signaled ? signaled.Value() : RetainUntilDestructionFence;
    record.fenceValue = value;
    ring_.CloseBatch(value);
    staging_->AssignPending(value);
    AssignPendingUploads(value);
    if (!signaled) {
        return Result<uint64>::Failure(signaled.Error());
    }
    return Result<uint64>::Success(value);
}

void D3D12Device::AssignPendingUploads(uint64 value) noexcept {
    for (Retired& entry : retired_) {
        if (entry.uploadPending) {
            entry.uploadPending = false;
            entry.fenceValue = value;
        }
    }
}

// 텍스처 mip 하나의 plane 하나를 readback 버퍼로 복사하는 기록을 쌓고 바로 제출한다(잠금 안).
// TargetImage면 3D의 깊이 면 하나를 원본 box로 고른다.
Result<ReadbackRequest> D3D12Device::RequestReadbackLocked(TextureHandle target, uint32 mipLevel,
                                                           uint32 layer, ReadbackSource from,
                                                           uint32 plane) noexcept {
    const TextureRecord* record = textures_.Find(target.slot);
    if (record == nullptr) {
        return Result<ReadbackRequest>::Failure(ErrorCode::StaleHandle);
    }
    // MSAA는 resolve한 뒤 읽는다(텍스처 GX2 B부).
    if ((from == ReadbackSource::TargetImage && !record->renderTarget) || record->view ||
        record->sampleCount > 1 || mipLevel >= record->mipLevels ||
        plane >= PixelFormatPlaneCount(record->format)) {
        return Result<ReadbackRequest>::Failure(ErrorCode::InvalidArgument);
    }
    const uint32 depth =
        record->dimension == TextureDimension::Texture3D ? MipExtent(record->depth, mipLevel) : 1u;
    // 3D의 깊이 면 하나를 고르면 subresource는 mip 하나(slice 0)이고 layer가 깊이다.
    const bool depthSlice =
        from == ReadbackSource::TargetImage && record->dimension == TextureDimension::Texture3D;
    const uint32 slice = depthSlice ? 0u : layer;
    if (layer >= (depthSlice ? depth : record->slices)) {
        return Result<ReadbackRequest>::Failure(ErrorCode::InvalidArgument);
    }
    ReadbackRecord readback;
    const uint32 width = MipExtent(record->width, mipLevel);
    const uint32 height = MipExtent(record->height, mipLevel);
    readback.rowBytes = PixelFormatPlaneRowBytes(record->format, plane, width);
    readback.rows = PixelFormatPlaneRows(record->format, plane, height);
    readback.images = depthSlice ? 1u : depth;
    const uint32 subresource =
        d3d12::SubresourceIndex(mipLevel, slice, plane, record->mipLevels, record->slices);
    const D3D12_RESOURCE_DESC resourceDesc = record->resource->GetDesc();
    UINT64 total = 0;
    device_->GetCopyableFootprints(&resourceDesc, subresource, 1, 0, &readback.footprint, nullptr,
                                   nullptr, &total);
    if (depthSlice) {
        readback.footprint.Footprint.Depth = 1;
        total = UINT64{readback.footprint.Footprint.RowPitch} * readback.rows;
    }
    readback.total = total;
    if (auto acquired = AcquireReadbackBuffer(readback); !acquired) {
        return Result<ReadbackRequest>::Failure(acquired.Error());
    }
    auto reserved = ReserveRetireCapacity(1);
    if (!reserved) {
        return Result<ReadbackRequest>::Failure(reserved.Error());
    }
    auto opened = OpenUploadList();
    if (!opened) {
        return Result<ReadbackRequest>::Failure(opened.Error());
    }
    // 업로드 기록은 상태 중립이다: 제출한 상태에서 복사 원본으로 바꿨다가 되돌린다.
    // 이미 복사 원본 상태면(그래프가 CopySource로 끝냈다) barrier를 내지 않는다.
    const D3D12_RESOURCE_STATES resting = record->committed.At(mipLevel, slice);
    const bool move = resting != D3D12_RESOURCE_STATE_COPY_SOURCE;
    if (move) {
        const D3D12_RESOURCE_BARRIER toCopy = TransitionSubresource(
            record->resource.Get(), subresource, resting, D3D12_RESOURCE_STATE_COPY_SOURCE);
        uploadList_->ResourceBarrier(1, &toCopy);
    }
    D3D12_TEXTURE_COPY_LOCATION destination = {};
    destination.pResource = readback.resource.Get();
    destination.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    destination.PlacedFootprint = readback.footprint;
    D3D12_TEXTURE_COPY_LOCATION source = {};
    source.pResource = record->resource.Get();
    source.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    source.SubresourceIndex = subresource;
    const D3D12_BOX box = {0, 0, layer, width, height, layer + 1};
    uploadList_->CopyTextureRegion(&destination, 0, 0, 0, &source, depthSlice ? &box : nullptr);
    if (move) {
        const D3D12_RESOURCE_BARRIER back = TransitionSubresource(
            record->resource.Get(), subresource, D3D12_RESOURCE_STATE_COPY_SOURCE, resting);
        uploadList_->ResourceBarrier(1, &back);
    }
    auto flushed = FlushUploadsLocked();
    if (!flushed) {
        KeepUntilDestruction(Move(readback.resource));
        return Result<ReadbackRequest>::Failure(flushed.Error());
    }
    readback.fenceValue = flushed.Value();
    const uint64 bytes = readback.rowBytes * readback.rows * readback.images;
    auto added = readbacks_.TryAdd(Move(readback));
    if (!added) {
        // 제출한 복사가 아직 쓰는 자원이다. 완료를 기다리지 않고 놓지 않도록 소멸 때까지 둔다.
        KeepUntilDestruction(Move(readback.resource));
        return Result<ReadbackRequest>::Failure(added.Error());
    }
    ReadbackRequest request;
    request.handle = ReadbackHandle{added.Value()};
    request.completion = timeline_.Point(flushed.Value());
    request.bytes = bytes;
    return Result<ReadbackRequest>::Success(request);
}

Result<void> D3D12Device::AcquireReadbackBuffer(ReadbackRecord& readback) noexcept {
    readback.capacity = ReadbackBufferPool::SizeFor(readback.total);
    readback.resource = readbackPool_.Take(readback.capacity, fence_->GetCompletedValue());
    if (readback.resource) {
        ++readbackBuffersReused_;
        return Result<void>::Success();
    }

    const D3D12_HEAP_PROPERTIES heap = HeapProperties(D3D12_HEAP_TYPE_READBACK);
    const D3D12_RESOURCE_DESC buffer = BufferResource(readback.capacity);
    if (FAILED(device_->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &buffer,
                                                D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                IID_PPV_ARGS(readback.resource.Out())))) {
        return Fail("readback buffer creation failed");
    }

    ++readbackBuffersCreated_;
    return Result<void>::Success();
}

Result<bool> D3D12Device::TryReadbackLocked(ReadbackHandle handle, Span<uint8> out) noexcept {
    ReadbackRecord* record = readbacks_.Find(handle.slot);
    if (record == nullptr) {
        return Result<bool>::Failure(ErrorCode::StaleHandle);
    }
    const usize rowBytes = static_cast<usize>(record->rowBytes);
    if (out.Size() != rowBytes * record->rows * record->images) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }
    const uint64 completed = fence_->GetCompletedValue();
    if (completed == D3D12FenceSource::RemovedFenceValue) {
        DetectRemovedFence();
        return Result<bool>::Failure(ErrorCode::Destroyed);
    }
    if (completed < record->fenceValue) {
        return Result<bool>::Success(false);
    }
    void* mapped = nullptr;
    const D3D12_RANGE whole = {0, static_cast<SIZE_T>(record->total)};
    if (FAILED(record->resource->Map(0, &whole, &mapped))) {
        return FailWith<bool>("readback map failed");
    }
    const uint8* rows = static_cast<const uint8*>(mapped) + record->footprint.Offset;
    const usize pitch = record->footprint.Footprint.RowPitch;
    for (uint32 image = 0; image < record->images; ++image) {
        for (uint32 row = 0; row < record->rows; ++row) {
            const usize line = static_cast<usize>(image) * record->rows + row;
            platform::MemoryCopy(out.Data() + line * rowBytes, rows + line * pitch, rowBytes);
        }
    }
    const D3D12_RANGE noWrite = {0, 0};
    record->resource->Unmap(0, &noWrite);
    return Result<bool>::Success(true);
}

void D3D12Device::ReleaseReadbackLocked(ReadbackHandle handle) noexcept {
    ReadbackRecord* record = readbacks_.Find(handle.slot);
    if (record == nullptr) {
        return;
    }
    if (!readbackPool_.Give(record->resource, record->capacity, record->fenceValue)) {
        Defer(Move(record->resource), -1, -1);
    }

    auto removed = readbacks_.TryRemove(handle.slot);
    (void)removed;
}

} // namespace rocks::graphics::d3d12

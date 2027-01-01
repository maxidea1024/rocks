#include "D3D11DeviceImpl.h"

#include <Platform/Memory.h>

namespace rocks::graphics::d3d11 {

namespace {

// staging 텍스처의 한 변이다. 블록 압축 형식은 블록 배수여야 만들 수 있으므로(debug layer 101)
// mip 끝의 부분 블록(예: BC1 2×2 mip)을 블록 끝까지 올린다. 다른 형식은 그대로다.
uint32 D3D11StagingExtent(PixelFormat format, uint32 extent, bool horizontal) noexcept {
    const PixelFormatInfo& info = GetPixelFormatInfo(format);
    const uint32 block = horizontal ? info.blockWidth : info.blockHeight;
    if (info.kind != PixelFormatKind::Compressed || block <= 1) {
        return extent;
    }

    return (extent + block - 1) / block * block;
}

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

} // namespace

Result<void> D3D11Device::UpdateBuffer(BufferHandle handle, uint64 offset,
                                       Span<const uint8> data) noexcept {
    platform::LockGuard lock(gate_);
    const BufferRecord* record = buffers_.Find(handle.slot);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (data.Size() == 0 || offset > record->size || data.Size() > record->size - offset) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto whole = CheckConstantUpdate(*record, offset, data.Size());
    if (!whole) {
        return whole;
    }

    return RecordBufferUpload(record->buffer.Get(), offset, data);
}

// D3D11 상수 버퍼는 UpdateSubresource의 대상 구간을 받지 않는다(부분 갱신 불가, debug layer
// 288). 상수 버퍼는 전체 갱신만 받고 부분 갱신은 Unsupported다(D3D11 backend 제약).
Result<void> D3D11Device::CheckConstantUpdate(const BufferRecord& record, uint64 offset,
                                              uint64 size) noexcept {
    if (!HasAnyBufferUsage(record.desc.usage, BufferUsage::Constant) ||
        (offset == 0 && size == record.size)) {
        return Result<void>::Success();
    }

    auto assigned =
        lastError_.TryAssign(StringView("D3D11 constant buffers accept only whole-buffer updates"));
    (void)assigned;
    return Result<void>::Failure(ErrorCode::Unsupported);
}

Result<void> D3D11Device::UpdateTexture(TextureHandle handle, uint32 mipLevel,
                                        Span<const uint8> pixels) noexcept {
    platform::LockGuard lock(gate_);
    const TextureRecord* record = textures_.Find(handle.slot);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (record->view || record->depthTarget || record->sampleCount > 1 ||
        mipLevel >= record->mipLevels || pixels.Size() != MipBytes(*record, mipLevel)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto space = StageUpload(pixels.Size());
    if (!space) {
        return Result<void>::Failure(space.Error());
    }

    platform::MemoryCopy(space.Value().data, pixels.Data(), pixels.Size());
    return RecordAnyUpload(*record, mipLevel, space.Value().data);
}

// 사각형은 ring에 꽉 찬 블록 행으로 옮겨 담고(호출자 버퍼는 반환 뒤 사라져도 된다) 다음 제출에서
// UpdateSubresource(box)로 올린다. box는 texel 좌표이고 블록 압축이면 블록 끝까지 올린 값이다.
Result<void> D3D11Device::UpdateTextureRegion(TextureHandle handle, uint32 mipLevel,
                                              const TextureRegion2D& region, uint64 sourceRowPitch,
                                              Span<const uint8> pixels) noexcept {
    platform::LockGuard lock(gate_);
    const TextureRecord* record = textures_.Find(handle.slot);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (record->view || record->depthTarget) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto layout = CheckTextureRegion(DescribeRecord(*record), mipLevel, region, sourceRowPitch,
                                     pixels.Size());
    if (!layout) {
        return Result<void>::Failure(layout.Error());
    }

    const TextureRegionLayout& shape = layout.Value();
    auto space = StageUpload(shape.rowBytes * shape.blockRows);
    if (!space) {
        return Result<void>::Failure(space.Error());
    }

    CopyTextureRegionRows(shape, pixels.Data(), sourceRowPitch, space.Value().data, shape.rowBytes);
    const PixelFormatInfo& info = GetPixelFormatInfo(record->format);
    UploadOp op;
    op.destination = record->texture.Get();
    // 3D의 layer는 mip subresource 하나 안의 깊이 면이고, 나머지 차원은 배열 slice다.
    const bool volume = record->dimension == TextureDimension::Texture3D;
    const uint32 front = volume ? region.layer : 0u;
    op.subresource = D3D11CalcSubresource(mipLevel, volume ? 0u : region.layer, record->mipLevels);
    op.hasBox = true;
    op.box = {region.x,
              region.y,
              front,
              region.x + shape.blockColumns * info.blockWidth,
              region.y + shape.blockRows * info.blockHeight,
              front + 1};
    op.source = space.Value().data;
    op.rowPitch = static_cast<uint32>(shape.rowBytes);
    op.depthPitch = static_cast<uint32>(shape.rowBytes * shape.blockRows);
    return PushUpload(op);
}

// 기록 중이 아니므로 쌓인 업로드를 먼저 실행하고 immediate context에서 바로 지운다. view는 mip마다
// 모든 층(3D는 깊이 면)을 담는다.
Result<void> D3D11Device::ClearRenderTexture(TextureHandle handle,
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

    if (record->view || !record->renderTarget || record->sampleCount > 1) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto uploads = FlushUploadsLocked();
    if (!uploads) {
        return Result<void>::Failure(uploads.Error());
    }

    const bool volume = record->dimension == TextureDimension::Texture3D;
    const ClearColor clear = ResolveClearColor(record->format, color);
    const float values[4] = {clear.r, clear.g, clear.b, clear.a};
    for (uint32 level = 0; level < record->mipLevels; ++level) {
        ComRef<ID3D11RenderTargetView> view;
        const uint32 count = volume ? MipExtent(record->depth, level) : record->slices;
        const HRESULT created = CreateAttachmentView(*record, level, 0, view, count);
        if (FAILED(created)) {
            return Fail("CreateRenderTargetView (clear)", created);
        }

        immediate_->ClearRenderTargetView(view.Get(), values);
    }

    return Result<void>::Success();
}

Result<GpuFencePoint> D3D11Device::SubmitUploads() noexcept {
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

UploadStats D3D11Device::UploadStatistics() const noexcept {
    platform::LockGuard lock(gate_);
    UploadStats stats;
    stats.ringCapacity = ring_.Capacity();
    stats.ringUsed = ring_.UsedBytes();
    stats.ringWraps = ring_.Wraps();
    stats.dedicatedUploads = dedicatedUploads_;
    stats.pending = uploadOps_.Size() != 0;
    return stats;
}

Result<StagingBuffer> D3D11Device::AcquireStaging(uint64 bytes) noexcept {
    return staging_->Acquire(bytes);
}

// staging은 시스템 메모리이고 UpdateSubresource는 원본 정렬을 요구하지 않으므로 언제나 그 자리에서
// 올린다(D3D12처럼 ring으로 다시 옮기는 경로가 없다).
Result<void> D3D11Device::UploadTextureFromStaging(TextureHandle handle, uint32 mipLevel,
                                                   StagingHandle staging, uint64 offset) noexcept {
    platform::LockGuard lock(gate_);
    const TextureRecord* record = textures_.Find(handle.slot);
    auto memory = staging_->Find(staging);
    if (record == nullptr || !memory) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    const uint64 bytes = mipLevel < record->mipLevels ? MipBytes(*record, mipLevel) : 0u;
    if (record->view || record->renderTarget || record->depthTarget ||
        mipLevel >= record->mipLevels || bytes == 0 || offset > memory.Value().size ||
        bytes > memory.Value().size - offset) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto marked = staging_->MarkPending(staging);
    if (!marked) {
        return marked;
    }

    auto recorded = RecordAnyUpload(*record, mipLevel, memory.Value().data + offset);
    if (!recorded) {
        DropPendingWithoutRecords();
    }

    return recorded;
}

// 쌓인 기록이 하나도 없으면 staging의 제출 전 표시를 지운다(잠금 안). 기록에 실패한 뒤 그대로 두면
// 다른 업로드가 제출될 때까지 staging이 돌아오지 않는다.
void D3D11Device::DropPendingWithoutRecords() noexcept {
    if (uploadOps_.IsEmpty()) {
        staging_->ClearPending();
    }
}

Result<void> D3D11Device::UploadBufferFromStaging(BufferHandle handle, uint64 destinationOffset,
                                                  StagingHandle staging, uint64 sourceOffset,
                                                  uint64 size) noexcept {
    platform::LockGuard lock(gate_);
    const BufferRecord* record = buffers_.Find(handle.slot);
    auto memory = staging_->Find(staging);
    if (record == nullptr || !memory) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (size == 0 || destinationOffset > record->size || size > record->size - destinationOffset ||
        sourceOffset > memory.Value().size || size > memory.Value().size - sourceOffset) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto whole = CheckConstantUpdate(*record, destinationOffset, size);
    if (!whole) {
        return whole;
    }

    auto marked = staging_->MarkPending(staging);
    if (!marked) {
        return marked;
    }

    UploadOp op;
    op.destination = record->buffer.Get();
    op.hasBox = !HasAnyBufferUsage(record->desc.usage, BufferUsage::Constant);
    op.box = {static_cast<UINT>(destinationOffset),        0, 0,
              static_cast<UINT>(destinationOffset + size), 1, 1};
    op.source = memory.Value().data + sourceOffset;
    auto pushed = PushUpload(op);
    if (!pushed) {
        DropPendingWithoutRecords();
    }

    return pushed;
}

Result<void> D3D11Device::UploadBufferFromBuffer(BufferHandle destination, uint64 destinationOffset,
                                                 BufferHandle source, uint64 sourceOffset,
                                                 uint64 size) noexcept {
    platform::LockGuard lock(gate_);
    const BufferRecord* to = buffers_.Find(destination.slot);
    const BufferRecord* from = buffers_.Find(source.slot);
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

    UploadOp op;
    op.kind = UploadOp::Kind::CopyRegion;
    op.destination = to->buffer.Get();
    op.destinationX = static_cast<uint32>(destinationOffset);
    op.copySource = from->buffer.Get();
    op.hasBox = true;
    op.box = {static_cast<UINT>(sourceOffset), 0, 0, static_cast<UINT>(sourceOffset + size), 1, 1};
    return PushUpload(op);
}

Result<void> D3D11Device::CopyTextureMips(TextureHandle destination, uint32 destinationMip,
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

    // 자리를 먼저 잡아 일부 mip만 쌓이는 일이 없게 한다.
    auto reserved = uploadOps_.TryEnsureCapacity(uploadOps_.Size() +
                                                 static_cast<usize>(mipCount) * from->slices);
    if (!reserved) {
        return Result<void>::Failure(reserved.Error());
    }

    for (uint32 index = 0; index < mipCount; ++index) {
        for (uint32 slice = 0; slice < from->slices; ++slice) {
            // 3D는 subresource 하나가 모든 깊이 면이다.
            UploadOp op;
            op.kind = UploadOp::Kind::CopyRegion;
            op.destination = to->texture.Get();
            op.subresource = D3D11CalcSubresource(destinationMip + index, slice, to->mipLevels);
            op.copySource = from->texture.Get();
            op.sourceSubresource = D3D11CalcSubresource(sourceMip + index, slice, from->mipLevels);
            auto pushed = PushUpload(op);
            if (!pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

void D3D11Device::ReleaseStaging(StagingHandle staging) noexcept {
    staging_->Release(staging);
}

StagingStats D3D11Device::StagingStatistics() const noexcept {
    return staging_->Stats();
}

// 업로드 ring의 크기가 모자라면 기다리는 대신 키운다. 기다리면 소유 스레드가 GPU의 앞 프레임이 끝날
// 때까지 멈춘다. 상한(MaxUploadRingBytes)에 닿은 뒤에만 기다린다.
bool D3D11Device::GrowUploadRing(uint64 size) noexcept {
    const uint64 bytes = ring_.GrownCapacity(size);
    if (bytes == 0 || !dedicated_.TryEnsureCapacity(dedicated_.Size() + 1)) {
        return false;
    }

    auto memory = allocator_.Allocate(static_cast<usize>(bytes), UploadAlignment);
    if (!memory) {
        return false;
    }

    DedicatedUpload old;
    old.memory = ringData_;
    old.fenceValue = ring_.NewestFence();
    old.uploadPending = ring_.HasOpenAllocations();
    auto pushed = dedicated_.TryPushBack(old);
    (void)pushed;
    ringData_ = static_cast<uint8*>(memory.Value());
    ring_.Grow(bytes);
    return true;
}

// size byte 업로드 원본 공간을 잡는다(잠금 안). ring에 자리가 없으면 키운다. 더 키울 수 없으면 소유
// 스레드는 쌓인 업로드를 제출하고 가장 오래된 묶음의 fence를 기다려 비운다. 다른 스레드이거나
// 그래도 없으면 전용 메모리를 잡고 그 업로드 묶음의 fence 뒤에 놓는다.
Result<D3D11Device::UploadSpace> D3D11Device::StageUpload(uint64 size) noexcept {
    for (;;) {
        ring_.Reclaim(fence_->GetCompletedValue());
        auto offset = ring_.Allocate(size, UploadAlignment);
        if (offset) {
            return Result<UploadSpace>::Success(UploadSpace{ringData_ + offset.Value()});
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

    auto reserved = dedicated_.TryEnsureCapacity(dedicated_.Size() + 1);
    if (!reserved) {
        return Result<UploadSpace>::Failure(reserved.Error());
    }

    auto memory = allocator_.Allocate(static_cast<usize>(size), UploadAlignment);
    if (!memory) {
        return Result<UploadSpace>::Failure(memory.Error());
    }

    DedicatedUpload upload;
    upload.memory = memory.Value();
    auto pushed = dedicated_.TryPushBack(upload);
    (void)pushed;
    ++dedicatedUploads_;
    return Result<UploadSpace>::Success(UploadSpace{static_cast<uint8*>(memory.Value())});
}

Result<void> D3D11Device::PushUpload(const UploadOp& op) noexcept {
    auto pushed = uploadOps_.TryPushBack(op);
    if (!pushed) {
        return Result<void>::Failure(pushed.Error());
    }

    return Result<void>::Success();
}

// 버퍼 구간 갱신을 업로드 기록에 쌓는다(잠금 안).
Result<void> D3D11Device::RecordBufferUpload(ID3D11Buffer* target, uint64 offset,
                                             Span<const uint8> data) noexcept {
    auto space = StageUpload(data.Size());
    if (!space) {
        return Result<void>::Failure(space.Error());
    }

    platform::MemoryCopy(space.Value().data, data.Data(), data.Size());
    UploadOp op;
    op.destination = target;
    // 상수 버퍼(전체 갱신만 온다, CheckConstantUpdate)는 대상 구간 없이 올린다.
    D3D11_BUFFER_DESC desc = {};
    target->GetDesc(&desc);
    op.hasBox = (desc.BindFlags & D3D11_BIND_CONSTANT_BUFFER) == 0;
    op.box = {static_cast<UINT>(offset), 0, 0, static_cast<UINT>(offset + data.Size()), 1, 1};
    op.source = space.Value().data;
    return PushUpload(op);
}

// 빈틈 없는 행의 mip 하나 갱신을 업로드 기록에 쌓는다(잠금 안). pixels는 제출 때까지 살아 있는
// ring·staging 메모리다.
Result<void> D3D11Device::RecordTextureUpload(const TextureRecord& record, uint32 mipLevel,
                                              const uint8* pixels) noexcept {
    const uint32 rowBytes =
        static_cast<uint32>(PixelFormatRowBytes(record.format, MipExtent(record.width, mipLevel)));
    const uint32 image =
        rowBytes * PixelFormatBlockRows(record.format, MipExtent(record.height, mipLevel));
    // slice마다 subresource 하나다. 3D는 subresource 하나가 모든 깊이 면(depthPitch 간격)이다.
    const usize sliceBytes = static_cast<usize>(image) * MipDepth(record, mipLevel);
    for (uint32 slice = 0; slice < record.slices; ++slice) {
        UploadOp op;
        op.destination = record.texture.Get();
        op.subresource = D3D11CalcSubresource(mipLevel, slice, record.mipLevels);
        op.source = pixels + slice * sliceBytes;
        op.rowPitch = rowBytes;
        op.depthPitch = image;
        auto pushed = PushUpload(op);
        if (!pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> D3D11Device::RecordAnyUpload(const TextureRecord& record, uint32 mipLevel,
                                          const uint8* pixels) noexcept {
    const PixelFormatKind kind = GetPixelFormatInfo(record.format).kind;
    if (kind == PixelFormatKind::Color || kind == PixelFormatKind::Compressed) {
        return RecordTextureUpload(record, mipLevel, pixels);
    }

    return RecordStagedUpload(record, mipLevel, pixels);
}

Result<void> D3D11Device::RecordStagedUpload(const TextureRecord& record, uint32 mipLevel,
                                             const uint8* pixels) noexcept {
    const uint32 width = MipExtent(record.width, mipLevel);
    const uint32 height = MipExtent(record.height, mipLevel);
    const usize image = static_cast<usize>(PixelFormatImageBytes(record.format, width, height));
    // 깊이·스텐실·비디오는 3D가 아니다(ValidateTextureDesc·형식 능력). slice마다 올린다.
    for (uint32 slice = 0; slice < record.slices; ++slice) {
        auto uploaded = RecordStagedSlice(record, mipLevel, slice, pixels + slice * image);
        if (!uploaded) {
            return uploaded;
        }
    }

    return Result<void>::Success();
}

Result<void> D3D11Device::RecordStagedSlice(const TextureRecord& record, uint32 mipLevel,
                                            uint32 slice, const uint8* pixels) noexcept {
    const uint32 width = MipExtent(record.width, mipLevel);
    const uint32 height = MipExtent(record.height, mipLevel);
    const DeviceLayout layout = DeviceLayoutOf(record.format, width, height);
    Array<uint8> converted(allocator_);
    if (!converted.TryResize(static_cast<usize>(layout.rowBytes * layout.rows))) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    ToDeviceLayout(record.format, width, height, pixels, converted.Data());
    D3D11_TEXTURE2D_DESC stagingDesc = {};
    stagingDesc.Width = D3D11StagingExtent(record.format, width, true);
    stagingDesc.Height = D3D11StagingExtent(record.format, height, false);
    stagingDesc.MipLevels = 1;
    stagingDesc.ArraySize = 1;
    stagingDesc.Format = MappingOf(record.format).resource;
    stagingDesc.SampleDesc.Count = 1;
    stagingDesc.Usage = D3D11_USAGE_STAGING;
    stagingDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    D3D11_SUBRESOURCE_DATA initial = {};
    initial.pSysMem = converted.Data();
    initial.SysMemPitch = static_cast<UINT>(layout.rowBytes);
    ComRef<ID3D11Texture2D> staging;
    const HRESULT created = device_->CreateTexture2D(&stagingDesc, &initial, staging.Out());
    if (FAILED(created)) {
        return Fail("CreateTexture2D (upload staging)", created);
    }

    auto reserved = ReserveRetireCapacity(1);
    if (!reserved) {
        return reserved;
    }

    UploadOp op;
    op.kind = UploadOp::Kind::CopyRegion;
    op.destination = record.texture.Get();
    op.subresource = D3D11CalcSubresource(mipLevel, slice, record.mipLevels);
    op.copySource = staging.Get();
    op.sourceSubresource = 0;
    auto pushed = PushUpload(op);
    if (!pushed) {
        return pushed;
    }

    // 업로드 기록이 실행될 때까지 회수 대기 항목이 staging을 붙든다(uploadPending).
    Defer(Move(staging));
    return Result<void>::Success();
}

Result<void> D3D11Device::ReadTexture(TextureHandle handle, uint32 mipLevel, uint32 plane,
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

    // MSAA는 resolve한 뒤 읽는다(텍스처 GX2 B부).
    if (record->sampleCount > 1) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const uint32 width = MipExtent(record->width, mipLevel);
    const uint32 height = MipExtent(record->height, mipLevel);
    const uint64 image = PixelFormatPlaneImageBytes(record->format, plane, width, height);
    const uint32 depthSlices = mipLevel < record->mipLevels ? MipDepth(*record, mipLevel) : 1u;
    if (record->view || mipLevel >= record->mipLevels || image == 0 ||
        out.Size() != image * depthSlices * record->slices) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // slice마다 subresource 하나를 읽어 초기 픽셀과 같은 순서로 잇는다.
    const usize sliceBytes = static_cast<usize>(image * depthSlices);
    for (uint32 slice = 0; slice < record->slices; ++slice) {
        auto read = ReadSubresource(*record, mipLevel, slice, plane,
                                    out.Slice(slice * sliceBytes, sliceBytes));
        if (!read) {
            return read;
        }
    }

    return Result<void>::Success();
}

// subresource(mip, slice) 하나의 plane 하나를 staging으로 복사해 읽는다(잠금 안, 소유 스레드).
// 3D면 그 mip의 모든 깊이 면이다.
Result<void> D3D11Device::ReadSubresource(const TextureRecord& source, uint32 mipLevel,
                                          uint32 slice, uint32 plane, Span<uint8> out) noexcept {
    const TextureRecord* record = &source;
    const uint32 width = MipExtent(record->width, mipLevel);
    const uint32 height = MipExtent(record->height, mipLevel);
    const uint32 depthSlices = MipDepth(*record, mipLevel);
    ComRef<ID3D11Resource> staging;
    HRESULT created = S_OK;
    if (record->dimension == TextureDimension::Texture3D) {
        D3D11_TEXTURE3D_DESC volumeDesc = {};
        volumeDesc.Width = D3D11StagingExtent(record->format, width, true);
        volumeDesc.Height = D3D11StagingExtent(record->format, height, false);
        volumeDesc.Depth = depthSlices;
        volumeDesc.MipLevels = 1;
        volumeDesc.Format = MappingOf(record->format).resource;
        volumeDesc.Usage = D3D11_USAGE_STAGING;
        volumeDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        ComRef<ID3D11Texture3D> volume;
        created = device_->CreateTexture3D(&volumeDesc, nullptr, volume.Out());
        staging.Attach(volume.Detach());
    } else {
        D3D11_TEXTURE2D_DESC stagingDesc = {};
        stagingDesc.Width = D3D11StagingExtent(record->format, width, true);
        stagingDesc.Height = D3D11StagingExtent(record->format, height, false);
        stagingDesc.MipLevels = 1;
        stagingDesc.ArraySize = 1;
        stagingDesc.Format = MappingOf(record->format).resource;
        stagingDesc.SampleDesc.Count = 1;
        stagingDesc.Usage = D3D11_USAGE_STAGING;
        stagingDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        ComRef<ID3D11Texture2D> flat;
        created = device_->CreateTexture2D(&stagingDesc, nullptr, flat.Out());
        staging.Attach(flat.Detach());
    }

    if (FAILED(created)) {
        return Fail("CreateTexture (readback staging)", created);
    }

    auto reserved = ReserveRetireCapacity(1);
    if (!reserved) {
        return reserved;
    }

    // 쌓인 초기 데이터·갱신 업로드 뒤에 복사를 붙인다.
    UploadOp op;
    op.kind = UploadOp::Kind::CopyRegion;
    op.destination = staging.Get();
    op.subresource = 0;
    op.copySource = record->texture.Get();
    op.sourceSubresource = D3D11CalcSubresource(mipLevel, slice, record->mipLevels);
    auto pushed = PushUpload(op);
    if (!pushed) {
        return pushed;
    }

    auto flushed = FlushUploadsLocked();
    if (!flushed) {
        ComRef<IUnknown> object;
        object.Attach(staging.Detach());
        KeepUntilDestruction(Move(object));
        return Result<void>::Failure(flushed.Error());
    }

    Result<void> outcome = WaitFenceOwner(flushed.Value());
    if (outcome) {
        D3D11_MAPPED_SUBRESOURCE mapped = {};
        const HRESULT result = immediate_->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped);
        if (FAILED(result)) {
            outcome = Fail("ID3D11DeviceContext::Map (texture readback)", result);
        } else {
            const usize planeImage = static_cast<usize>(
                PixelFormatPlaneImageBytes(record->format, plane, width, height));
            for (uint32 z = 0; z < depthSlices; ++z) {
                FromDeviceLayout(record->format, plane, width, height,
                                 static_cast<const uint8*>(mapped.pData) +
                                     static_cast<usize>(z) * mapped.DepthPitch,
                                 mapped.RowPitch, out.Data() + z * planeImage);
            }
            immediate_->Unmap(staging.Get(), 0);
        }
    }

    Defer(Move(staging));
    return outcome;
}

// 쌓인 업로드를 immediate context에서 실행하고 신호한 fence 값을 돌려준다(잠금 안, 소유 스레드).
// 없으면 0이다.
Result<uint64> D3D11Device::FlushUploadsLocked() noexcept {
    if (uploadOps_.Size() == 0) {
        return Result<uint64>::Success(0);
    }

    for (const UploadOp& op : uploadOps_) {
        if (op.kind == UploadOp::Kind::CopyRegion) {
            immediate_->CopySubresourceRegion(op.destination, op.subresource, op.destinationX, 0, 0,
                                              op.copySource, op.sourceSubresource,
                                              op.hasBox ? &op.box : nullptr);
        } else {
            immediate_->UpdateSubresource(op.destination, op.subresource,
                                          op.hasBox ? &op.box : nullptr, op.source, op.rowPitch,
                                          op.depthPitch);
        }
    }

    uploadOps_.Clear();
    auto signaled = SignalQueue();
    const uint64 value = signaled ? signaled.Value() : RetainUntilDestructionFence;
    ring_.CloseBatch(value);
    staging_->AssignPending(value);
    AssignPendingUploads(value);
    if (!signaled) {
        return Result<uint64>::Failure(signaled.Error());
    }

    return Result<uint64>::Success(value);
}

Result<void> D3D11Device::WaitIdle() noexcept {
    auto owner = ownership_.Check();
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    platform::LockGuard lock(gate_);
    return WaitIdleLocked();
}

Result<void> D3D11Device::WaitIdleLocked() noexcept {
    // 쌓인 업로드도 제출해 함께 기다린다.
    auto uploads = FlushUploadsLocked();
    if (!uploads) {
        ProcessRetired();
        return Result<void>::Failure(uploads.Error());
    }

    auto signaled = SignalQueue();
    if (!signaled) {
        // 장치가 제거되었으면 fence 완료 값이 최대라 회수 대기 항목을 모두 놓을 수 있다.
        ProcessRetired();
        return Result<void>::Failure(signaled.Error());
    }

    auto waited = WaitFenceOwner(signaled.Value());
    // 기록 중인 프레임의 보류 항목은 아직 제출되지 않았으므로 남긴다.
    ProcessRetired();
    if (!waited) {
        return waited;
    }

    return Result<void>::Success();
}

Result<void> D3D11Device::ReadPixels(TextureHandle handle, Span<uint8> out) noexcept {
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
    auto requested = RequestReadbackLocked(handle, 0, 0);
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
        if (!copied) {
            outcome = Result<void>::Failure(copied.Error());
        } else if (!copied.Value()) {
            outcome = Fail("readback did not complete");
        }
    }

    ReleaseReadbackLocked(readback);
    return outcome;
}

Result<ReadbackRequest> D3D11Device::RequestReadback(TextureHandle target, uint32 mipLevel,
                                                     uint32 layer) noexcept {
    auto owner = ownership_.Check();
    if (!owner) {
        return Result<ReadbackRequest>::Failure(owner.Error());
    }

    platform::LockGuard lock(gate_);
    if (recording_) {
        return Result<ReadbackRequest>::Failure(ErrorCode::Busy);
    }

    return RequestReadbackLocked(target, mipLevel, layer);
}

Result<bool> D3D11Device::TryReadback(ReadbackHandle handle, Span<uint8> out) noexcept {
    auto owner = ownership_.Check();
    if (!owner) {
        return Result<bool>::Failure(owner.Error());
    }

    platform::LockGuard lock(gate_);
    return TryReadbackLocked(handle, out);
}

void D3D11Device::ReleaseReadback(ReadbackHandle handle) noexcept {
    if (!ownership_.Check()) {
        return;
    }

    platform::LockGuard lock(gate_);
    ReleaseReadbackLocked(handle);
}

// RenderTarget 텍스처의 이미지 한 장을 staging 텍스처로 복사하는 기록을 쌓고 바로 제출한다(잠금
// 안).
Result<ReadbackRequest> D3D11Device::RequestReadbackLocked(TextureHandle target, uint32 mipLevel,
                                                           uint32 layer) noexcept {
    const TextureRecord* record = textures_.Find(target.slot);
    if (record == nullptr) {
        return Result<ReadbackRequest>::Failure(ErrorCode::StaleHandle);
    }

    const bool volume = record->dimension == TextureDimension::Texture3D;
    if (!record->renderTarget || record->view || record->sampleCount > 1 ||
        mipLevel >= record->mipLevels ||
        layer >= (volume ? MipExtent(record->depth, mipLevel) : record->slices)) {
        return Result<ReadbackRequest>::Failure(ErrorCode::InvalidArgument);
    }

    ReadbackRecord readback;
    readback.width = MipExtent(record->width, mipLevel);
    readback.height = MipExtent(record->height, mipLevel);
    readback.bytesPerPixel = GetPixelFormatInfo(record->format).blockBytes;
    D3D11_TEXTURE2D_DESC stagingDesc = {};
    stagingDesc.Width = readback.width;
    stagingDesc.Height = readback.height;
    stagingDesc.MipLevels = 1;
    stagingDesc.ArraySize = 1;
    stagingDesc.Format = MappingOf(record->format).resource;
    stagingDesc.SampleDesc.Count = 1;
    stagingDesc.Usage = D3D11_USAGE_STAGING;
    stagingDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    const HRESULT created = device_->CreateTexture2D(&stagingDesc, nullptr, readback.staging.Out());
    if (FAILED(created)) {
        return FailWith<ReadbackRequest>("CreateTexture2D (readback staging)", created);
    }

    auto reserved = ReserveRetireCapacity(1);
    if (!reserved) {
        return Result<ReadbackRequest>::Failure(reserved.Error());
    }

    UploadOp op;
    op.kind = UploadOp::Kind::CopyRegion;
    op.destination = readback.staging.Get();
    op.copySource = record->texture.Get();
    op.sourceSubresource = D3D11CalcSubresource(mipLevel, volume ? 0u : layer, record->mipLevels);
    if (volume) {
        op.hasBox = true;
        op.box = {0, 0, layer, readback.width, readback.height, layer + 1};
    }

    auto pushed = PushUpload(op);
    if (!pushed) {
        return Result<ReadbackRequest>::Failure(pushed.Error());
    }

    auto flushed = FlushUploadsLocked();
    if (!flushed) {
        ComRef<IUnknown> object;
        object.Attach(readback.staging.Detach());
        KeepUntilDestruction(Move(object));
        return Result<ReadbackRequest>::Failure(flushed.Error());
    }

    readback.fenceValue = flushed.Value();
    const uint64 bytes =
        static_cast<uint64>(readback.width) * readback.height * readback.bytesPerPixel;
    auto added = readbacks_.TryAdd(Move(readback));
    if (!added) {
        // 제출한 복사가 아직 쓰는 staging이다. 완료를 기다리지 않고 놓지 않도록 소멸 때까지 둔다.
        ComRef<IUnknown> object;
        object.Attach(readback.staging.Detach());
        KeepUntilDestruction(Move(object));
        return Result<ReadbackRequest>::Failure(added.Error());
    }

    ReadbackRequest request;
    request.handle = ReadbackHandle{added.Value()};
    request.completion = timeline_.Point(flushed.Value());
    request.bytes = bytes;
    return Result<ReadbackRequest>::Success(request);
}

// fence가 끝났으면 staging을 map해 빈틈 없는 행으로 옮긴다. 끝나지 않았으면 false다(기다리지
// 않는다).
Result<bool> D3D11Device::TryReadbackLocked(ReadbackHandle handle, Span<uint8> out) noexcept {
    ReadbackRecord* record = readbacks_.Find(handle.slot);
    if (record == nullptr) {
        return Result<bool>::Failure(ErrorCode::StaleHandle);
    }

    const usize rowBytes = static_cast<usize>(record->width) * record->bytesPerPixel;
    if (out.Size() != rowBytes * record->height) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    const uint64 completed = CompletedFence();
    if (completed == RemovedFenceValue) {
        return Result<bool>::Failure(ErrorCode::Destroyed);
    }

    if (completed < record->fenceValue) {
        return Result<bool>::Success(false);
    }

    // fence가 끝났으므로 GPU 복사는 끝났다. DO_NOT_WAIT은 쓰지 않는다: runtime의 자원 사용
    // 추적이 fence보다 늦게 풀려(하드웨어 드라이버에서 확인) 끝난 복사에도 WAS_STILL_DRAWING을
    // 돌려줄 수 있기 때문이다. 이 map은 runtime 장부만 맞추고 GPU를 기다리지 않는다.
    D3D11_MAPPED_SUBRESOURCE mapped = {};
    const HRESULT result = immediate_->Map(record->staging.Get(), 0, D3D11_MAP_READ, 0, &mapped);
    if (FAILED(result)) {
        return FailWith<bool>("ID3D11DeviceContext::Map (readback)", result);
    }

    const uint8* rows = static_cast<const uint8*>(mapped.pData);
    for (uint32 row = 0; row < record->height; ++row) {
        platform::MemoryCopy(out.Data() + row * rowBytes,
                             rows + static_cast<usize>(row) * mapped.RowPitch, rowBytes);
    }

    immediate_->Unmap(record->staging.Get(), 0);
    return Result<bool>::Success(true);
}

void D3D11Device::ReleaseReadbackLocked(ReadbackHandle handle) noexcept {
    ReadbackRecord* record = readbacks_.Find(handle.slot);
    if (record == nullptr) {
        return;
    }

    Defer(Move(record->staging));
    auto removed = readbacks_.TryRemove(handle.slot);
    (void)removed;
}

} // namespace rocks::graphics::d3d11

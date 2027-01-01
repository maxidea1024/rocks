#include "MetalDeviceImpl.h"

#include <Platform/Memory.h>

// 업로드 기록·ring·staging·readback·WaitIdle이다. 갱신은 ring(Shared MTLBuffer)에 복사하고 blit
// 명령(UploadOp)으로 쌓는다. 소유 스레드의 다음 제출(EndFrame·SubmitUploads·읽기)이 쌓인 명령을
// 업로드 command buffer 하나로 프레임보다 먼저 commit한다(같은 queue라 순서대로 실행된다).
namespace rocks::graphics::metal {

namespace {

// 색·압축·깊이·깊이 스텐실 형식을 blit으로 올리고 읽는다. 비디오(2-plane) 형식의 CPU 데이터
// 경로는 아직 없다.
bool HasBlitLayout(PixelFormat format) noexcept {
    const PixelFormatKind kind = GetPixelFormatInfo(format).kind;
    return kind == PixelFormatKind::Color || kind == PixelFormatKind::Compressed ||
           kind == PixelFormatKind::Depth || kind == PixelFormatKind::DepthStencil;
}

// plane 하나를 고르는 blit 선택이다(깊이 스텐실의 plane 0은 깊이, 1은 스텐실).
MTLBlitOption PlaneBlitOption(PixelFormat format, uint32 plane) noexcept {
    if (GetPixelFormatInfo(format).kind != PixelFormatKind::DepthStencil) {
        return MTLBlitOptionNone;
    }

    return plane == 0 ? MTLBlitOptionDepthFromDepthStencil : MTLBlitOptionStencilFromDepthStencil;
}

// blit 원본 offset이 맞춰야 하는 byte다(블록 byte, 다중 plane은 깊이 texel 4).
uint32 BlitAlignment(PixelFormat format) noexcept {
    const PixelFormatInfo& info = GetPixelFormatInfo(format);
    return info.planeCount > 1 ? 4u : info.blockBytes;
}

// slice 하나씩 올리는 blit의 원본 image 간격이다(3D·배열 텍스처만 0이 아니다).
uint64 BytesPerImageOf(const TextureRecord& record, uint64 image) noexcept {
    switch (record.dimension) {
    case TextureDimension::Texture3D:
    case TextureDimension::Texture2DArray:
    case TextureDimension::TextureCubeArray:
        return image;
    default:
        return 0;
    }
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

Result<void> MetalDevice::UpdateBuffer(BufferHandle handle, uint64 offset,
                                       Span<const uint8> data) noexcept {
    platform::LockGuard lock(gate_);
    const BufferRecord* record = buffers_.Find(handle.slot);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (data.Size() == 0 || offset > record->size || data.Size() > record->size - offset) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return RecordBufferUpload(record->buffer.Get(), offset, data);
}

Result<void> MetalDevice::UpdateTexture(TextureHandle handle, uint32 mipLevel,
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
    return RecordTextureUpload(*record, mipLevel, space.Value().buffer, space.Value().offset);
}

// 사각형은 ring에 꽉 찬 블록 행으로 옮기고(시작은 블록 byte 배수 — BlitAlignment) 대상 원점
// (x, y)로 blit한다. sourceSize는 texel 사각형이다(CheckTextureRegion이 블록 배수이거나 mip 끝에
// 닿는 것만 받는다).
Result<void> MetalDevice::UpdateTextureRegion(TextureHandle handle, uint32 mipLevel,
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
    const uint64 alignment = BlitAlignment(record->format);
    auto space = StageUpload(shape.rowBytes * shape.blockRows + alignment);
    if (!space) {
        return Result<void>::Failure(space.Error());
    }

    const uint64 base = space.Value().offset;
    const uint64 start = (base + alignment - 1) / alignment * alignment;
    CopyTextureRegionRows(shape, pixels.Data(), sourceRowPitch, space.Value().data + (start - base),
                          shape.rowBytes);
    UploadOp op;
    op.kind = UploadOp::Kind::BufferToTexture;
    op.buffer = space.Value().buffer;
    op.bufferOffset = start;
    op.bytesPerRow = shape.rowBytes;
    op.bytesPerImage = BytesPerImageOf(*record, shape.rowBytes * shape.blockRows);
    op.texture = record->texture.Get();
    // 3D의 layer는 깊이 면이고, 나머지 차원은 배열 slice다.
    const bool volume = record->dimension == TextureDimension::Texture3D;
    op.slice = volume ? 0u : region.layer;
    op.level = mipLevel;
    op.origin = MTLOriginMake(region.x, region.y, volume ? region.layer : 0u);
    op.extent = MTLSizeMake(region.width, region.height, 1);
    return PushUpload(op);
}

// 쌓인 업로드를 먼저 commit하고, (mip, 층)마다 비어 있는 render pass의 load clear로 지운다. pass는
// command buffer 하나에 담는다.
Result<void> MetalDevice::ClearRenderTexture(TextureHandle handle,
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
    @autoreleasepool {
        id<MTLCommandBuffer> commands = [queue_.Get() commandBuffer];
        if (commands == nil) {
            return Fail("MTLCommandQueue commandBuffer (clear)");
        }

        for (uint32 level = 0; level < record->mipLevels; ++level) {
            const uint32 layers = volume ? MipDepth(*record, level) : record->slices;
            for (uint32 layer = 0; layer < layers; ++layer) {
                MTLRenderPassDescriptor* pass = [MTLRenderPassDescriptor renderPassDescriptor];
                MTLRenderPassColorAttachmentDescriptor* target =
                    [[pass colorAttachments] objectAtIndexedSubscript:0];
                [target setTexture:record->texture.Get()];
                [target setLevel:level];
                if (volume) {
                    [target setDepthPlane:layer];
                } else {
                    [target setSlice:layer];
                }

                [target setLoadAction:MTLLoadActionClear];
                [target setStoreAction:MTLStoreActionStore];
                [target setClearColor:MTLClearColorMake(clear.r, clear.g, clear.b, clear.a)];
                id<MTLRenderCommandEncoder> encoder =
                    [commands renderCommandEncoderWithDescriptor:pass];
                if (encoder == nil) {
                    return Fail("MTLCommandBuffer renderCommandEncoder (clear)");
                }

                [encoder endEncoding];
            }
        }

        auto committed = CommitCommands(commands);
        if (!committed) {
            return Result<void>::Failure(committed.Error());
        }
    }

    return Result<void>::Success();
}

Result<GpuFencePoint> MetalDevice::SubmitUploads() noexcept {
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

UploadStats MetalDevice::UploadStatistics() const noexcept {
    platform::LockGuard lock(gate_);
    UploadStats stats;
    stats.ringCapacity = ring_.Capacity();
    stats.ringUsed = ring_.UsedBytes();
    stats.ringWraps = ring_.Wraps();
    stats.dedicatedUploads = dedicatedUploads_;
    stats.pending = uploadOps_.Size() != 0;
    return stats;
}

Result<StagingBuffer> MetalDevice::AcquireStaging(uint64 bytes) noexcept {
    return staging_->Acquire(bytes);
}

// staging은 Shared MTLBuffer라 그 자리에서 blit 원본이 된다(정렬이 맞지 않으면 ring으로 옮긴다).
Result<void> MetalDevice::UploadTextureFromStaging(TextureHandle handle, uint32 mipLevel,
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

    auto recorded = RecordTextureUpload(
        *record, mipLevel, static_cast<id<MTLBuffer>>(memory.Value().resource), offset);
    if (!recorded) {
        DropPendingWithoutRecords();
    }

    return recorded;
}

// 쌓인 기록이 하나도 없으면 staging의 제출 전 표시를 지운다(잠금 안). 기록에 실패한 뒤 그대로 두면
// 다른 업로드가 제출될 때까지 staging이 돌아오지 않는다.
void MetalDevice::DropPendingWithoutRecords() noexcept {
    if (uploadOps_.IsEmpty()) {
        staging_->ClearPending();
    }
}

Result<void> MetalDevice::UploadBufferFromStaging(BufferHandle handle, uint64 destinationOffset,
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

    auto marked = staging_->MarkPending(staging);
    if (!marked) {
        return marked;
    }

    UploadOp op;
    op.kind = UploadOp::Kind::BufferToBuffer;
    op.buffer = static_cast<id<MTLBuffer>>(memory.Value().resource);
    op.bufferOffset = sourceOffset;
    op.target = record->buffer.Get();
    op.targetOffset = destinationOffset;
    op.size = size;
    auto pushed = PushUpload(op);
    if (!pushed) {
        DropPendingWithoutRecords();
    }

    return pushed;
}

Result<void> MetalDevice::UploadBufferFromBuffer(BufferHandle destination, uint64 destinationOffset,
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
    op.kind = UploadOp::Kind::BufferToBuffer;
    op.buffer = from->buffer.Get();
    op.bufferOffset = sourceOffset;
    op.target = to->buffer.Get();
    op.targetOffset = destinationOffset;
    op.size = size;
    return PushUpload(op);
}

Result<void> MetalDevice::CopyTextureMips(TextureHandle destination, uint32 destinationMip,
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

    // 3D의 slice 수는 1이고 blit 하나가 모든 깊이 면이다.
    UploadOp op;
    op.kind = UploadOp::Kind::TextureToTexture;
    op.texture = from->texture.Get();
    op.level = sourceMip;
    op.targetTexture = to->texture.Get();
    op.targetLevel = destinationMip;
    op.sliceCount = from->slices;
    op.mipCount = mipCount;
    return PushUpload(op);
}

void MetalDevice::ReleaseStaging(StagingHandle staging) noexcept {
    staging_->Release(staging);
}

StagingStats MetalDevice::StagingStatistics() const noexcept {
    return staging_->Stats();
}

// 업로드 ring의 크기가 모자라면 기다리는 대신 키운다. 기다리면 소유 스레드가 GPU의 앞 프레임이 끝날
// 때까지 멈춘다. 상한(MaxUploadRingBytes)에 닿은 뒤에만 기다린다.
bool MetalDevice::GrowUploadRing(uint64 size) noexcept {
    const uint64 bytes = ring_.GrownCapacity(size);
    if (bytes == 0 || !dedicated_.TryEnsureCapacity(dedicated_.Size() + 1)) {
        return false;
    }

    auto grown = ObjRef<id<MTLBuffer>>::Adopt([device_.Get()
        newBufferWithLength:static_cast<NSUInteger>(bytes)
                    options:MTLResourceStorageModeShared]);
    if (!grown) {
        return false;
    }

    DedicatedUpload old;
    old.buffer = Move(ringBuffer_);
    old.fenceValue = ring_.NewestFence();
    old.uploadPending = ring_.HasOpenAllocations();
    auto pushed = dedicated_.TryPushBack(Move(old));
    (void)pushed;
    ringBuffer_ = Move(grown);
    ringData_ = static_cast<uint8*>([ringBuffer_.Get() contents]);
    ring_.Grow(bytes);
    return true;
}

// size byte 업로드 원본 공간을 잡는다(잠금 안). ring에 자리가 없으면 키운다. 더 키울 수 없으면 소유
// 스레드는 쌓인 업로드를 제출하고 가장 오래된 묶음의 fence를 기다려 비운다. 다른 스레드이거나
// 그래도 없으면 전용 Shared 버퍼를 잡고 그 업로드 묶음의 fence 뒤에 놓는다.
Result<MetalDevice::UploadSpace> MetalDevice::StageUpload(uint64 size) noexcept {
    for (;;) {
        ring_.Reclaim(CompletedFence());
        auto offset = ring_.Allocate(size, UploadAlignment);
        if (offset) {
            return Result<UploadSpace>::Success(
                UploadSpace{ringData_ + offset.Value(), ringBuffer_.Get(), offset.Value()});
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

            // 기록 없이 ring에만 남은 할당이다(기록을 쌓지 못한 뒤). 제출할 것이 없어 더 비지
            // 않으므로 전용 공간으로 간다.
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

    DedicatedUpload upload;
    upload.buffer = ObjRef<id<MTLBuffer>>::Adopt([device_.Get()
        newBufferWithLength:static_cast<NSUInteger>(size)
                    options:MTLResourceStorageModeShared]);
    if (!upload.buffer) {
        return Result<UploadSpace>::Failure(ErrorCode::OutOfMemory);
    }

    id<MTLBuffer> buffer = upload.buffer.Get();
    auto pushed = dedicated_.TryPushBack(Move(upload));
    (void)pushed;
    ++dedicatedUploads_;
    return Result<UploadSpace>::Success(
        UploadSpace{static_cast<uint8*>([buffer contents]), buffer, 0});
}

Result<void> MetalDevice::PushUpload(const UploadOp& op) noexcept {
    auto pushed = uploadOps_.TryPushBack(op);
    if (!pushed) {
        return Result<void>::Failure(pushed.Error());
    }

    return Result<void>::Success();
}

Result<void> MetalDevice::RecordBufferZero(id<MTLBuffer> target, uint64 size) noexcept {
    // macOS의 fillBuffer는 4 byte 단위다. 끝에 남는 것은 복사로 채운다.
    const uint64 filled = size - size % 4;
    if (filled != 0) {
        UploadOp op;
        op.kind = UploadOp::Kind::BufferZero;
        op.target = target;
        op.size = filled;
        if (auto pushed = PushUpload(op); !pushed) {
            return pushed;
        }
    }

    if (filled == size) {
        return Result<void>::Success();
    }

    const uint8 zeros[4] = {};
    return RecordBufferUpload(target, filled,
                              Span<const uint8>(zeros, static_cast<usize>(size - filled)));
}

// 버퍼 구간 갱신을 업로드 기록에 쌓는다(잠금 안).
Result<void> MetalDevice::RecordBufferUpload(id<MTLBuffer> target, uint64 offset,
                                             Span<const uint8> data) noexcept {
    auto space = StageUpload(data.Size());
    if (!space) {
        return Result<void>::Failure(space.Error());
    }

    platform::MemoryCopy(space.Value().data, data.Data(), data.Size());
    UploadOp op;
    op.kind = UploadOp::Kind::BufferToBuffer;
    op.buffer = space.Value().buffer;
    op.bufferOffset = space.Value().offset;
    op.target = target;
    op.targetOffset = offset;
    op.size = data.Size();
    return PushUpload(op);
}

// 빈틈 없는 행의 mip 하나를 slice마다 blit 하나로 올리는 기록을 쌓는다(잠금 안). 3D는 blit 하나가
// 모든 깊이 면이다. 원본 offset이 블록 byte의 배수가 아니면 ring으로 옮긴다(Metal blit 규칙).
Result<void> MetalDevice::RecordTextureUpload(const TextureRecord& record, uint32 mipLevel,
                                              id<MTLBuffer> source, uint64 offset) noexcept {
    if (!HasBlitLayout(record.format)) {
        auto assigned = lastError_.TryAssign(
            StringView("video texture data uploads are not supported on Metal yet"));
        (void)assigned;
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    const uint32 width = MipExtent(record.width, mipLevel);
    const uint32 height = MipExtent(record.height, mipLevel);
    const uint32 depth = MipDepth(record, mipLevel);
    // 이미지마다 plane 0 전체 다음 plane 1이다(PixelFormatImageBytes 배치).
    const uint32 planes = PixelFormatPlaneCount(record.format);
    const uint64 sliceBytes = PixelFormatImageBytes(record.format, width, height) * depth;
    const uint32 alignment = BlitAlignment(record.format);
    if (alignment != 0 && offset % alignment != 0) {
        auto space = StageUpload(sliceBytes * record.slices);
        if (!space) {
            return Result<void>::Failure(space.Error());
        }

        platform::MemoryCopy(space.Value().data,
                             static_cast<const uint8*>([source contents]) + offset,
                             static_cast<usize>(sliceBytes * record.slices));
        source = space.Value().buffer;
        offset = space.Value().offset;
    }

    for (uint32 slice = 0; slice < record.slices; ++slice) {
        uint64 planeOffset = offset + slice * sliceBytes;
        for (uint32 plane = 0; plane < planes; ++plane) {
            const uint64 rowBytes = PixelFormatPlaneRowBytes(record.format, plane, width);
            const uint64 image = rowBytes * PixelFormatPlaneRows(record.format, plane, height);
            UploadOp op;
            op.kind = UploadOp::Kind::BufferToTexture;
            op.buffer = source;
            op.bufferOffset = planeOffset;
            op.bytesPerRow = rowBytes;
            op.bytesPerImage = BytesPerImageOf(record, image);
            op.texture = record.texture.Get();
            op.slice = slice;
            op.level = mipLevel;
            op.extent = MTLSizeMake(width, height, depth);
            op.options = PlaneBlitOption(record.format, plane);
            auto pushed = PushUpload(op);
            if (!pushed) {
                return pushed;
            }

            planeOffset += image * depth;
        }
    }

    return Result<void>::Success();
}

Result<void> MetalDevice::ReadTexture(TextureHandle handle, uint32 mipLevel, uint32 plane,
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

// subresource(mip, slice) 하나를 Shared 버퍼로 복사해 읽는다(잠금 안, 소유 스레드). 3D면 그 mip의
// 모든 깊이 면이다.
Result<void> MetalDevice::ReadSubresource(const TextureRecord& record, uint32 mipLevel,
                                          uint32 slice, uint32 plane, Span<uint8> out) noexcept {
    if (!HasBlitLayout(record.format) || plane >= PixelFormatPlaneCount(record.format)) {
        auto assigned =
            lastError_.TryAssign(StringView("video texture reads are not supported on Metal yet"));
        (void)assigned;
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    const uint32 width = MipExtent(record.width, mipLevel);
    const uint32 height = MipExtent(record.height, mipLevel);
    const uint32 depth = MipDepth(record, mipLevel);
    const uint64 rowBytes = PixelFormatPlaneRowBytes(record.format, plane, width);
    const uint64 image = rowBytes * PixelFormatPlaneRows(record.format, plane, height);
    auto staging = ObjRef<id<MTLBuffer>>::Adopt([device_.Get()
        newBufferWithLength:static_cast<NSUInteger>(image * depth)
                    options:MTLResourceStorageModeShared]);
    if (!staging) {
        return Fail("newBufferWithLength (texture readback)");
    }

    auto reserved = ReserveRetireCapacity(1);
    if (!reserved) {
        return reserved;
    }

    // 쌓인 초기 데이터·갱신 업로드 뒤에 복사를 붙인다.
    UploadOp op;
    op.kind = UploadOp::Kind::TextureToBuffer;
    op.buffer = staging.Get();
    op.bytesPerRow = rowBytes;
    op.bytesPerImage = depth > 1 ? image : 0u;
    op.texture = record.texture.Get();
    op.slice = record.dimension == TextureDimension::Texture3D ? 0u : slice;
    op.level = mipLevel;
    op.extent = MTLSizeMake(width, height, depth);
    op.options = PlaneBlitOption(record.format, plane);
    auto pushed = PushUpload(op);
    if (!pushed) {
        return pushed;
    }

    auto flushed = FlushUploadsLocked();
    if (!flushed) {
        KeepUntilDestruction(ObjRef<id>::Adopt(staging.Detach()));
        return Result<void>::Failure(flushed.Error());
    }

    Result<void> outcome = WaitFenceOwner(flushed.Value());
    if (outcome) {
        platform::MemoryCopy(out.Data(), [staging.Get() contents], out.Size());
    }

    Defer(Move(staging));
    return outcome;
}

Result<void> MetalDevice::ReadBuffer(BufferHandle handle, uint64 offset, Span<uint8> out) noexcept {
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

    if (out.Size() == 0 || offset > record->size || out.Size() > record->size - offset) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // Shared 버퍼라 GPU가 끝나면 그대로 읽는다. 쌓인 업로드와 모든 제출을 기다린다.
    auto waited = WaitIdleLocked();
    if (!waited) {
        return waited;
    }

    if (!record->privateStorage) {
        platform::MemoryCopy(out.Data(),
                             static_cast<const uint8*>([record->buffer.Get() contents]) + offset,
                             out.Size());
        return Result<void>::Success();
    }

    // Private 버퍼(시뮬레이터 셰이더 버퍼)는 Shared 버퍼로 복사해 읽는다.
    auto staging = ObjRef<id<MTLBuffer>>::Adopt([device_.Get()
        newBufferWithLength:static_cast<NSUInteger>(out.Size())
                    options:MTLResourceStorageModeShared]);
    if (!staging) {
        return Fail("newBufferWithLength (buffer readback)");
    }

    auto reserved = ReserveRetireCapacity(1);
    if (!reserved) {
        return reserved;
    }

    UploadOp op;
    op.kind = UploadOp::Kind::BufferToBuffer;
    op.buffer = record->buffer.Get();
    op.bufferOffset = offset;
    op.target = staging.Get();
    op.targetOffset = 0;
    op.size = out.Size();
    auto pushed = PushUpload(op);
    if (!pushed) {
        return pushed;
    }

    auto flushed = FlushUploadsLocked();
    if (!flushed) {
        KeepUntilDestruction(ObjRef<id>::Adopt(staging.Detach()));
        return Result<void>::Failure(flushed.Error());
    }

    Result<void> outcome = WaitFenceOwner(flushed.Value());
    if (outcome) {
        platform::MemoryCopy(out.Data(), [staging.Get() contents], out.Size());
    }

    Defer(Move(staging));
    return outcome;
}

// 쌓인 업로드를 업로드 command buffer의 blit으로 실행하고 신호한 fence 값을 돌려준다(잠금 안, 소유
// 스레드). 없으면 0이다.
Result<uint64> MetalDevice::FlushUploadsLocked() noexcept {
    if (uploadOps_.Size() == 0) {
        return Result<uint64>::Success(0);
    }

    Result<uint64> committed = Result<uint64>::Failure(ErrorCode::Destroyed);
    @autoreleasepool {
        id<MTLCommandBuffer> commands = [queue_.Get() commandBuffer];
        id<MTLBlitCommandEncoder> blit = commands != nil ? [commands blitCommandEncoder] : nil;
        if (blit != nil) {
            [blit pushDebugGroup:@"Rocks uploads"];
            for (const UploadOp& op : uploadOps_) {
                switch (op.kind) {
                case UploadOp::Kind::BufferToBuffer:
                    [blit copyFromBuffer:op.buffer
                             sourceOffset:static_cast<NSUInteger>(op.bufferOffset)
                                 toBuffer:op.target
                        destinationOffset:static_cast<NSUInteger>(op.targetOffset)
                                     size:static_cast<NSUInteger>(op.size)];
                    break;
                case UploadOp::Kind::BufferZero:
                    [blit fillBuffer:op.target
                               range:NSMakeRange(static_cast<NSUInteger>(op.targetOffset),
                                                 static_cast<NSUInteger>(op.size))
                               value:0];
                    break;
                case UploadOp::Kind::BufferToTexture:
                    [blit copyFromBuffer:op.buffer
                               sourceOffset:static_cast<NSUInteger>(op.bufferOffset)
                          sourceBytesPerRow:static_cast<NSUInteger>(op.bytesPerRow)
                        sourceBytesPerImage:static_cast<NSUInteger>(op.bytesPerImage)
                                 sourceSize:op.extent
                                  toTexture:op.texture
                           destinationSlice:op.slice
                           destinationLevel:op.level
                          destinationOrigin:op.origin
                                    options:op.options];
                    break;
                case UploadOp::Kind::TextureToBuffer:
                    [blit copyFromTexture:op.texture
                                     sourceSlice:op.slice
                                     sourceLevel:op.level
                                    sourceOrigin:op.origin
                                      sourceSize:op.extent
                                        toBuffer:op.buffer
                               destinationOffset:static_cast<NSUInteger>(op.bufferOffset)
                          destinationBytesPerRow:static_cast<NSUInteger>(op.bytesPerRow)
                        destinationBytesPerImage:static_cast<NSUInteger>(op.bytesPerImage)
                                         options:op.options];
                    break;
                case UploadOp::Kind::TextureToTexture:
                    [blit copyFromTexture:op.texture
                              sourceSlice:0
                              sourceLevel:op.level
                                toTexture:op.targetTexture
                         destinationSlice:0
                         destinationLevel:op.targetLevel
                               sliceCount:op.sliceCount
                               levelCount:op.mipCount];
                    break;
                }
            }

            [blit popDebugGroup];
            [blit endEncoding];
            committed = CommitCommands(commands);
        }
    }

    uploadOps_.Clear();
    const uint64 value = committed ? committed.Value() : RetainUntilDestructionFence;
    ring_.CloseBatch(value);
    staging_->AssignPending(value);
    AssignPendingUploads(value);
    if (!committed) {
        if (committed.Error() != ErrorCode::Destroyed) {
            return Result<uint64>::Failure(committed.Error());
        }

        return timeline_.IsLost() ? Result<uint64>::Failure(ErrorCode::Destroyed)
                                  : FailWith<uint64>("MTLCommandQueue commandBuffer (uploads)");
    }

    return committed;
}

Result<void> MetalDevice::WaitIdle() noexcept {
    auto owner = ownership_.Check();
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    platform::LockGuard lock(gate_);
    return WaitIdleLocked();
}

Result<void> MetalDevice::WaitIdleLocked() noexcept {
    // 쌓인 업로드도 제출해 함께 기다린다.
    auto uploads = FlushUploadsLocked();
    if (!uploads) {
        ProcessRetired();
        return Result<void>::Failure(uploads.Error());
    }

    // 모든 제출은 fenceValue_ 이하를 신호한다(기록 중인 프레임은 아직 제출하지 않았다).
    Result<void> waited = Result<void>::Success();
    if (fenceValue_ != 0) {
        waited = WaitFenceOwner(fenceValue_);
    }

    ProcessRetired();
    return waited;
}

Result<void> MetalDevice::ReadPixels(TextureHandle handle, Span<uint8> out) noexcept {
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

Result<ReadbackRequest> MetalDevice::RequestReadback(TextureHandle target, uint32 mipLevel,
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

Result<bool> MetalDevice::TryReadback(ReadbackHandle handle, Span<uint8> out) noexcept {
    auto owner = ownership_.Check();
    if (!owner) {
        return Result<bool>::Failure(owner.Error());
    }

    platform::LockGuard lock(gate_);
    return TryReadbackLocked(handle, out);
}

void MetalDevice::ReleaseReadback(ReadbackHandle handle) noexcept {
    if (!ownership_.Check()) {
        return;
    }

    platform::LockGuard lock(gate_);
    ReleaseReadbackLocked(handle);
}

// RenderTarget 텍스처의 이미지 한 장을 Shared 버퍼(빈틈 없는 행)로 복사하는 기록을 쌓고 바로
// 제출한다(잠금 안).
Result<ReadbackRequest> MetalDevice::RequestReadbackLocked(TextureHandle target, uint32 mipLevel,
                                                           uint32 layer) noexcept {
    const TextureRecord* record = textures_.Find(target.slot);
    if (record == nullptr) {
        return Result<ReadbackRequest>::Failure(ErrorCode::StaleHandle);
    }

    const bool volume = record->dimension == TextureDimension::Texture3D;
    if (!record->renderTarget || record->view || record->sampleCount > 1 ||
        !HasBlitLayout(record->format) || mipLevel >= record->mipLevels ||
        layer >= (volume ? MipDepth(*record, mipLevel) : record->slices)) {
        return Result<ReadbackRequest>::Failure(ErrorCode::InvalidArgument);
    }

    ReadbackRecord readback;
    readback.width = MipExtent(record->width, mipLevel);
    readback.height = MipExtent(record->height, mipLevel);
    readback.bytesPerPixel = GetPixelFormatInfo(record->format).blockBytes;
    const uint64 rowBytes = static_cast<uint64>(readback.width) * readback.bytesPerPixel;
    const uint64 bytes = rowBytes * readback.height;
    readback.staging = ObjRef<id<MTLBuffer>>::Adopt([device_.Get()
        newBufferWithLength:static_cast<NSUInteger>(bytes)
                    options:MTLResourceStorageModeShared]);
    if (!readback.staging) {
        return FailWith<ReadbackRequest>("newBufferWithLength (readback)");
    }

    auto reserved = ReserveRetireCapacity(1);
    if (!reserved) {
        return Result<ReadbackRequest>::Failure(reserved.Error());
    }

    UploadOp op;
    op.kind = UploadOp::Kind::TextureToBuffer;
    op.buffer = readback.staging.Get();
    op.bytesPerRow = rowBytes;
    op.bytesPerImage = BytesPerImageOf(*record, bytes);
    op.texture = record->texture.Get();
    op.slice = volume ? 0u : layer;
    op.level = mipLevel;
    op.origin = MTLOriginMake(0, 0, volume ? layer : 0u);
    op.extent = MTLSizeMake(readback.width, readback.height, 1);
    auto pushed = PushUpload(op);
    if (!pushed) {
        return Result<ReadbackRequest>::Failure(pushed.Error());
    }

    auto flushed = FlushUploadsLocked();
    if (!flushed) {
        KeepUntilDestruction(ObjRef<id>::Adopt(readback.staging.Detach()));
        return Result<ReadbackRequest>::Failure(flushed.Error());
    }

    readback.fenceValue = flushed.Value();
    auto added = readbacks_.TryAdd(Move(readback));
    if (!added) {
        // 제출한 복사가 아직 쓰는 버퍼다. 완료를 기다리지 않고 놓지 않도록 소멸 때까지 둔다.
        KeepUntilDestruction(ObjRef<id>::Adopt(readback.staging.Detach()));
        return Result<ReadbackRequest>::Failure(added.Error());
    }

    ReadbackRequest request;
    request.handle = ReadbackHandle{added.Value()};
    request.completion = timeline_.Point(flushed.Value());
    request.bytes = bytes;
    return Result<ReadbackRequest>::Success(request);
}

// fence가 끝났으면 버퍼 내용을 옮긴다. 끝나지 않았으면 false다(기다리지 않는다).
Result<bool> MetalDevice::TryReadbackLocked(ReadbackHandle handle, Span<uint8> out) noexcept {
    ReadbackRecord* record = readbacks_.Find(handle.slot);
    if (record == nullptr) {
        return Result<bool>::Failure(ErrorCode::StaleHandle);
    }

    const usize rowBytes = static_cast<usize>(record->width) * record->bytesPerPixel;
    if (out.Size() != rowBytes * record->height) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    const uint64 completed = CompletedFence();
    if (completed == LostFenceValue) {
        return Result<bool>::Failure(ErrorCode::Destroyed);
    }

    if (completed < record->fenceValue) {
        return Result<bool>::Success(false);
    }

    platform::MemoryCopy(out.Data(), [record->staging.Get() contents], out.Size());
    return Result<bool>::Success(true);
}

void MetalDevice::ReleaseReadbackLocked(ReadbackHandle handle) noexcept {
    ReadbackRecord* record = readbacks_.Find(handle.slot);
    if (record == nullptr) {
        return;
    }

    Defer(Move(record->staging));
    auto removed = readbacks_.TryRemove(handle.slot);
    (void)removed;
}

} // namespace rocks::graphics::metal

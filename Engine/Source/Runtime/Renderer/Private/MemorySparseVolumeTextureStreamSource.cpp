#include <Renderer/MemorySparseVolumeTextureStreamSource.h>

#include <Core/Error.h>
#include <string.h>

// 메모리 sparse volume texture 스트리밍 소스다(Docs/Design/Renderer 48.9절 1).
namespace rocks::render {

MemorySparseVolumeTextureStreamSource::MemorySparseVolumeTextureStreamSource(
    Allocator& allocator) noexcept
    : frames_(allocator) {
}

Result<void>
MemorySparseVolumeTextureStreamSource::SetFrames(Span<const Span<const uint8>> frames) noexcept {
    if (auto reserved = frames_.TryReserve(frames.Size()); !reserved) {
        return reserved;
    }

    frames_.Clear();
    (void)frames_.TryAppend(frames);
    return Result<void>::Success();
}

Result<void> MemorySparseVolumeTextureStreamSource::Read(RenderSparseVolumeTextureStreamRead& read,
                                                         bool critical) noexcept {
    ++readCount_;
    criticalReadCount_ += critical ? 1u : 0u;
    const uint64 size = read.destination.Size();
    if (read.frame >= frames_.Size() || read.offset > frames_[read.frame].Size() ||
        size > frames_[read.frame].Size() - read.offset) {
        read.complete(read, ErrorCode::CorruptData);
        return Result<void>::Success();
    }

    if (size != 0) {
        memcpy(read.destination.Data(), frames_[read.frame].Data() + read.offset, usize(size));
    }

    read.complete(read, ErrorCode::None);
    return Result<void>::Success();
}

void MemorySparseVolumeTextureStreamSource::Cancel(RenderSparseVolumeTextureStreamRead&) noexcept {
}

void MemorySparseVolumeTextureStreamSource::OnRendererReleased() noexcept {
    released_ = true;
}

} // namespace rocks::render

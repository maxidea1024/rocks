#include <Renderer/MemoryRenderStreamSource.h>

#include <Core/Error.h>
#include <string.h>

// 메모리 스트리밍 소스다(Docs/Design/Renderer 48.9절 1).
namespace rocks::render {

MemoryRenderStreamSource::MemoryRenderStreamSource(Allocator& allocator) noexcept
    : parts_(allocator) {
}

Result<void> MemoryRenderStreamSource::SetParts(Span<const Span<const uint8>> parts) noexcept {
    if (auto reserved = parts_.TryReserve(parts.Size()); !reserved) {
        return reserved;
    }

    parts_.Clear();
    (void)parts_.TryAppend(parts);
    return Result<void>::Success();
}

Result<void> MemoryRenderStreamSource::Read(RenderStreamRead& read,
                                            RenderStreamPriority priority) noexcept {
    ++readCount_;
    criticalReadCount_ += priority == RenderStreamPriority::Critical ? 1u : 0u;
    const uint64 size = read.destination.Size();
    if (read.part >= parts_.Size() || read.offset > parts_[read.part].Size() ||
        size > parts_[read.part].Size() - read.offset) {
        read.complete(read, ErrorCode::CorruptData);
        return Result<void>::Success();
    }

    if (size != 0) {
        memcpy(read.destination.Data(), parts_[read.part].Data() + read.offset, usize(size));
    }

    read.complete(read, ErrorCode::None);
    return Result<void>::Success();
}

void MemoryRenderStreamSource::Cancel(RenderStreamRead&) noexcept {
}

void MemoryRenderStreamSource::OnRendererReleased() noexcept {
    released_ = true;
}

} // namespace rocks::render

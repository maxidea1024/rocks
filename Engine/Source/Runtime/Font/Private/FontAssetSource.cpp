#include "FontAssetSource.h"

#include <AssetRuntime/AssetManager.h>

namespace rocks {

text::FontByteRange FontAssetSource::Block(uint64 offset) const noexcept {
    const BulkByteRange block = bulk_.HashBlock(offset);
    return {.offset = block.offset, .size = block.size};
}

Result<void> FontAssetSource::Read(uint64 offset, Span<uint8> destination) noexcept {
    if (!bulk_.IsValid()) {
        return Result<void>::Failure(ErrorCode::ShuttingDown);
    }

    auto read =
        assets_.ReadStreamedBlocking(bulk_, offset, destination, face_, "FontAssetSource::Read");
    // 로더 callback 안이거나 작업 큐가 찼으면 지금만 읽지 못한다. 글꼴이 잃은 것으로 기억하지 않게
    // 다시 시도할 수 있는 오류로 바꾼다(IsRetryableFontError).
    const bool passes = !read && (read.Error() == ErrorCode::WrongContext ||
                                  read.Error() == ErrorCode::CapacityExceeded);
    return passes ? Result<void>::Failure(ErrorCode::Cancelled) : Move(read);
}

void FontAssetSource::Close() noexcept {
    bulk_ = StreamedBulk();
}

} // namespace rocks

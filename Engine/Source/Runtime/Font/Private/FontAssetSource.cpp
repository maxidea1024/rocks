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
    // 로더 callback 안이라 지금만 기다릴 수 없는 것이다. 글꼴이 잃은 것으로 기억하지 않게 다시
    // 시도할 수 있는 오류로 바꾼다(IsRetryableFontError).
    return !read && read.Error() == ErrorCode::WrongContext
               ? Result<void>::Failure(ErrorCode::Cancelled)
               : Move(read);
}

void FontAssetSource::Close() noexcept {
    bulk_ = StreamedBulk();
}

} // namespace rocks

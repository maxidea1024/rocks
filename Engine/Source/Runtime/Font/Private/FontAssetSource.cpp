#include "FontAssetSource.h"

#include <AssetRuntime/AssetManager.h>
#include <Platform/Atomics.h>

namespace rocks {

namespace {

// 로더 callback 안이거나 작업 큐가 찼으면 지금만 읽지 못한다. 글꼴이 잃은 것으로 기억하지 않게
// 다시 시도할 수 있는 오류로 바꾼다(IsRetryableFontError).
ErrorCode ToFontReadError(ErrorCode error) noexcept {
    return error == ErrorCode::WrongContext || error == ErrorCode::CapacityExceeded
               ? ErrorCode::Cancelled
               : error;
}

} // namespace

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
    return read ? Move(read) : Result<void>::Failure(ToFontReadError(read.Error()));
}

void FontAssetSource::PendingRead::OnRead(void* context, const BulkReadResult& result) noexcept {
    PendingRead& read = *static_cast<PendingRead*>(context);
    const text::FontReadDone done = read.done;
    void* const target = read.context;
    // 이 뒤로는 소스가 read를 없앨 수 있다.
    platform::AtomicStore<platform::MemoryOrder::Release>(&read.finished, 1);
    done(target, ToFontReadError(result.error));
}

Result<void> FontAssetSource::BeginRead(uint64 offset, Span<uint8> destination,
                                        text::FontReadDone done, void* context) noexcept {
    if (!bulk_.IsValid()) {
        return Result<void>::Failure(ErrorCode::ShuttingDown);
    }

    // 끝난 읽기의 자리를 치운다.
    for (usize index = reads_.Size(); index > 0; --index) {
        const uint32* const finished = &reads_[index - 1]->finished;
        if (platform::AtomicLoad<platform::MemoryOrder::Acquire>(finished) != 0) {
            (void)reads_.TryRemoveAtSwap(index - 1);
        }
    }

    auto made = UniquePtr<PendingRead>::TryMake(allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    // 자리를 먼저 잡는다. 시작한 읽기를 기록하지 못하면 손잡이를 놓을 수 없다.
    if (auto reserved = reads_.TryEnsureCapacity(reads_.Size() + 1); !reserved) {
        return reserved;
    }

    PendingRead& read = *made.Value();
    read.done = done;
    read.context = context;
    // 화면에 보일 글자가 기다린다.
    auto handle =
        bulk_.Read(offset, destination, BulkReadPriority::High, &PendingRead::OnRead, &read);
    if (!handle) {
        return Result<void>::Failure(ToFontReadError(handle.Error()));
    }

    read.handle = Move(handle.Value());
    (void)reads_.TryPushBack(Move(made.Value()));
    return Result<void>::Success();
}

void FontAssetSource::Close() noexcept {
    for (const UniquePtr<PendingRead>& read : reads_) {
        read->handle.Cancel();
    }

    bulk_ = StreamedBulk();
}

} // namespace rocks

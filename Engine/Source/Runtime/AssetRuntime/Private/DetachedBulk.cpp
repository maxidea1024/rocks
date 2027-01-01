#include <AssetRuntime/DetachedBulk.h>
#include <AssetRuntime/FilePackageBulkStore.h>

// Docs/Design/AssetSystem 7.1절 15.
namespace rocks {

DetachedBulk::DetachedBulk(Allocator& allocator) noexcept : where_(allocator), bytes_(allocator) {
}

Result<void> DetachedBulk::Take(FilePackageBulkStore& store, const BulkDataRef& ref) noexcept {
    isInFile_ = false;
    bytes_.Clear();
    const auto located = store.LocateFile(ref, where_);
    if (!located) {
        return Result<void>::Failure(located.Error());
    }

    if (located.Value()) {
        isInFile_ = true;
        return Result<void>::Success();
    }

    Array<uint8> scratch(bytes_.GetAllocator());
    const auto read = store.ReadTransientBulk(ref, scratch);
    return read ? bytes_.TryAppend(read.Value()) : Result<void>::Failure(read.Error());
}

Result<Span<const uint8>> DetachedBulk::Read(platform::FileSystem& files,
                                             Array<uint8>& scratch) const noexcept {
    using Bytes = Result<Span<const uint8>>;
    if (!isInFile_) {
        // 빈 bulk는 떼어 낼 수 없으므로 비었으면 쥔 것이 없다.
        return bytes_.IsEmpty() ? Bytes::Failure(ErrorCode::NotFound)
                                : Bytes::Success(bytes_.View());
    }

    const auto read = ReadPackageBulkFile(scratch.GetAllocator(), files, where_, scratch);
    return read ? Bytes::Success(scratch.View()) : Bytes::Failure(read.Error());
}

} // namespace rocks

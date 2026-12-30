#include <ContentHashing/ContentHasher.h>

#include <Core/FileError.h>

namespace rocks {

void ContentHasher::Reset() noexcept {
    algorithm_.Reset();
}

void ContentHasher::Update(Span<const uint8> data) noexcept {
    algorithm_.Update(data);
}

ContentHash ContentHasher::Finish() noexcept {
    return algorithm_.Finish();
}

Result<void> HashFileContent(platform::File& file, Span<uint8> buffer, ContentHash& hash,
                             uint64& bytes) noexcept {
    if (buffer.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ContentHasher hasher;
    bytes = 0;
    for (;;) {
        const platform::FileTransfer read = file.Read(buffer.Data(), buffer.Size());
        if (!read.status) {
            return Result<void>::Failure(FileErrorCode(read.status));
        }

        if (read.bytes == 0) {
            break;
        }

        hasher.Update(Span<const uint8>(buffer.Data(), read.bytes));
        bytes += read.bytes;
    }

    hash = hasher.Finish();
    return Result<void>::Success();
}

} // namespace rocks

#include <ContentHashing/ContentHasher.h>

#include <Core/FileError.h>
#include <Platform/Memory.h>

namespace rocks {

static_assert(Sha256Digest::Bytes == ContentHash::Bytes,
              "ContentHasher keeps the 32-byte content hash during switch batch A");

void ContentHasher::Reset() noexcept {
    algorithm_.Reset();
}

void ContentHasher::Update(Span<const uint8> data) noexcept {
    algorithm_.Update(data);
}

ContentHash ContentHasher::Finish() noexcept {
    const Sha256Digest digest = algorithm_.Finish();
    ContentHash hash;
    platform::MemoryCopy(hash.bytes, digest.bytes, ContentHash::Bytes);
    return hash;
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

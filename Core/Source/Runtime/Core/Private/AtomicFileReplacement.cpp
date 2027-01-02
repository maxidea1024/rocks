#include <Core/AtomicFileReplacement.h>

#include <Core/FileError.h>
#include <Core/Guid.h>
#include <Core/Text/Path.h>

// 나누어 하는 원자 교체다(Docs/Design/AssetSystem 7.1절 16·17·10.2절 A4d).
namespace rocks {

AtomicFileReplacement::~AtomicFileReplacement() {
    if (isWritten_) {
        Discard();
    }
}

Result<void> AtomicFileReplacement::Write(StringView directory, StringView fileName,
                                          Span<const uint8> bytes) noexcept {
    if (IsUsed()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto made = platform::MakeDirectoryTree(files_, directory.Data(), directory.ByteCount());
        !made) {
        return Result<void>::Failure(FileErrorCode(made));
    }

    if (auto built = target_.TryAppendFormat("{}/{}", directory, fileName); !built) {
        return Result<void>::Failure(built.Error());
    }

    return WriteTemporary(bytes);
}

Result<void> AtomicFileReplacement::Write(StringView path, Span<const uint8> bytes) noexcept {
    const char last = path.IsEmpty() ? '/' : path.Data()[path.ByteCount() - 1];
    if (IsUsed() || last == '/' || last == platform::NativePathSeparator()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto built = target_.TryAppend(path); !built) {
        return Result<void>::Failure(built.Error());
    }

    return WriteTemporary(bytes);
}

platform::FileStatus AtomicFileReplacement::CreateTemporary(platform::File& file) noexcept {
    const auto open = [&]() noexcept {
        return file.Open(files_, temp_.View().Data(), temp_.View().ByteCount(),
                         platform::FileOpenMode::CreateNew);
    };
    const platform::FileStatus opened = open();
    if (opened.code != platform::FileCode::NotFound) {
        return opened;
    }

    const auto folder = Path::Parent(temp_.View());
    if (!folder || folder.Value().IsEmpty() ||
        !platform::MakeDirectoryTree(files_, folder.Value().Data(), folder.Value().ByteCount())) {
        return opened;
    }

    return open();
}

Result<void> AtomicFileReplacement::WriteTemporary(Span<const uint8> bytes) noexcept {
    auto guid = TryNewGuid();
    if (!guid) {
        return Result<void>::Failure(guid.Error());
    }

    if (auto built =
            temp_.TryAppendFormat("{}.{}{}", target_.View(), guid.Value(), AtomicTempSuffix);
        !built) {
        return Result<void>::Failure(built.Error());
    }

    platform::File file;
    if (auto opened = CreateTemporary(file); !opened) {
        return Result<void>::Failure(FileErrorCode(opened));
    }

    const platform::FileTransfer written = file.WriteAll(bytes.Data(), bytes.Size());
    if (!written.status) {
        (void)file.Close();
        Discard();
        return Result<void>::Failure(FileErrorCode(written.status));
    }

    if (auto flushed = file.Flush(); !flushed) {
        (void)file.Close();
        Discard();
        return Result<void>::Failure(FileErrorCode(flushed));
    }

    if (auto closed = file.Close(); !closed) {
        Discard();
        return Result<void>::Failure(FileErrorCode(closed));
    }

    isWritten_ = true;
    return Result<void>::Success();
}

Result<AtomicWriteOutcome> AtomicFileReplacement::Commit() noexcept {
    using CommitResult = Result<AtomicWriteOutcome>;
    if (!isWritten_) {
        return CommitResult::Failure(ErrorCode::InvalidArgument);
    }

    const platform::FileStatus replaced =
        files_.Replace(temp_.View().Data(), temp_.View().ByteCount(), target_.View().Data(),
                       target_.View().ByteCount());
    isWritten_ = false;
    if (!replaced && replaced.code != platform::FileCode::NotDurable) {
        Discard();
        return CommitResult::Failure(FileErrorCode(replaced));
    }

    AtomicWriteOutcome outcome;
    outcome.notDurable = !replaced;
    return CommitResult::Success(outcome);
}

void AtomicFileReplacement::Discard() noexcept {
    (void)files_.Delete(temp_.View().Data(), temp_.View().ByteCount());
}

} // namespace rocks

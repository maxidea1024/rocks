#include <Core/AtomicFileWrite.h>

#include <Core/FileError.h>
#include <Core/Guid.h>
#include <Core/Text/Path.h>
#include <Core/Text/StringBuilder.h>

// 작은 파일의 원자 교체 쓰기다(Docs/Design/AssetSystem 7.1절 16·17·10.2절 A4d).
namespace rocks {

namespace {

// 경로 글자 예상 크기다(보통 경로는 할당 없이 만든다).
constexpr usize AtomicPathTextBytes = 256;

// 임시 파일을 만든다. 폴더가 없으면 만들고 다시 한다.
platform::FileStatus CreateTemporary(platform::File& file, platform::FileSystem& files,
                                     StringView temp) noexcept {
    const auto open = [&]() noexcept {
        return file.Open(files, temp.Data(), temp.ByteCount(), platform::FileOpenMode::CreateNew);
    };
    const platform::FileStatus opened = open();
    if (opened.code != platform::FileCode::NotFound) {
        return opened;
    }

    const auto folder = Path::Parent(temp);
    if (!folder || folder.Value().IsEmpty() ||
        !platform::MakeDirectoryTree(files, folder.Value().Data(), folder.Value().ByteCount())) {
        return opened;
    }

    return open();
}

} // namespace

Result<AtomicWriteOutcome> WriteFileAtomically(platform::FileSystem& files, Allocator& allocator,
                                               StringView directory, StringView fileName,
                                               Span<const uint8> bytes) noexcept {
    using Out = AtomicWriteOutcome;
    if (auto made = platform::MakeDirectoryTree(files, directory.Data(), directory.ByteCount());
        !made) {
        return Result<Out>::Failure(FileErrorCode(made));
    }

    StringBuilder<AtomicPathTextBytes> target(allocator);
    if (auto built = target.TryAppendFormat("{}/{}", directory, fileName); !built) {
        return Result<Out>::Failure(built.Error());
    }

    return WriteFileAtomically(files, allocator, target.View(), bytes);
}

Result<AtomicWriteOutcome> WriteFileAtomically(platform::FileSystem& files, Allocator& allocator,
                                               StringView path, Span<const uint8> bytes) noexcept {
    using Out = AtomicWriteOutcome;
    const char last = path.IsEmpty() ? '/' : path.Data()[path.ByteCount() - 1];
    if (last == '/' || last == platform::NativePathSeparator()) {
        return Result<Out>::Failure(ErrorCode::InvalidArgument);
    }

    auto guid = TryNewGuid();
    if (!guid) {
        return Result<Out>::Failure(guid.Error());
    }

    StringBuilder<AtomicPathTextBytes> temp(allocator);
    if (auto built = temp.TryAppendFormat("{}.{}{}", path, guid.Value(), AtomicTempSuffix);
        !built) {
        return Result<Out>::Failure(built.Error());
    }

    auto discard = [&]() noexcept {
        (void)files.Delete(temp.View().Data(), temp.View().ByteCount());
    };
    {
        platform::File file;
        if (auto opened = CreateTemporary(file, files, temp.View()); !opened) {
            return Result<Out>::Failure(FileErrorCode(opened));
        }

        const platform::FileTransfer written = file.WriteAll(bytes.Data(), bytes.Size());
        if (!written.status) {
            (void)file.Close();
            discard();
            return Result<Out>::Failure(FileErrorCode(written.status));
        }

        if (auto flushed = file.Flush(); !flushed) {
            (void)file.Close();
            discard();
            return Result<Out>::Failure(FileErrorCode(flushed));
        }

        if (auto closed = file.Close(); !closed) {
            discard();
            return Result<Out>::Failure(FileErrorCode(closed));
        }
    }

    const platform::FileStatus replaced =
        files.Replace(temp.View().Data(), temp.View().ByteCount(), path.Data(), path.ByteCount());
    if (!replaced && replaced.code != platform::FileCode::NotDurable) {
        discard();
        return Result<Out>::Failure(FileErrorCode(replaced));
    }

    Out outcome;
    outcome.notDurable = !replaced;
    return Result<Out>::Success(outcome);
}

} // namespace rocks

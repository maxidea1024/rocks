#include <AssetRuntime/UnsavedBulkSpill.h>
#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/FileError.h>

// 저장하지 않은 bulk의 임시 파일이다(Docs/Design/AssetSystem 7.1절 28 — A2m).
namespace rocks {

namespace {

constexpr LogCategory LogUnsavedBulk{"UnsavedBulk"};
// 십진 uint64를 담는 버퍼 크기다.
constexpr usize SpillNumberBytes = 24;

// out = pieces[0] + '/' + number + suffix.
Result<void> NumberedSpillPath(StringView directory, uint64 number, StringView suffix,
                               String& out) noexcept {
    char digits[SpillNumberBytes];
    usize start = SpillNumberBytes;
    do {
        digits[--start] = static_cast<char>('0' + number % 10);
        number /= 10;
    } while (number != 0);

    out.Clear();
    const StringView pieces[] = {directory, "/",
                                 StringView(digits + start, SpillNumberBytes - start), suffix};
    for (StringView piece : pieces) {
        if (auto appended = out.TryAppend(piece); !appended) {
            return appended;
        }
    }

    return Result<void>::Success();
}

// 자리의 폴더와 그 안의 파일을 지운다(잠금을 쥔 쪽이 부른다). 없으면 성공이다.
platform::FileStatus DeleteSpillSession(platform::FileSystem& files,
                                        const String& session) noexcept {
    const platform::FileStatus deleted =
        platform::DeleteDirectoryTree(files, session.View().Data(), session.View().ByteCount());
    if (deleted.code == platform::FileCode::NotFound) {
        return {};
    }

    return deleted;
}

} // namespace

UnsavedBulkSpill::UnsavedBulkSpill(Allocator& allocator, platform::FileSystem& files,
                                   uint64 residentLimit) noexcept
    : allocator_(&allocator), files_(&files), residentLimit_(residentLimit), directory_(allocator),
      session_(allocator) {
}

UnsavedBulkSpill::~UnsavedBulkSpill() {
    if (session_.IsEmpty()) {
        return;
    }

    // 저장소가 모두 사라진 뒤라 남은 파일은 지우지 못했던 것뿐이다.
    if (const platform::FileStatus deleted = DeleteSpillSession(*files_, session_); !deleted) {
        Log::Warning(LogUnsavedBulk, "Could not delete the unsaved bulk folder '{Path}': {Error}",
                     session_.View(), StringView(ErrorCodeName(FileErrorCode(deleted))));
    }
}

Result<void> UnsavedBulkSpill::SetDirectory(StringView directory) noexcept {
    if (directory.IsEmpty() || !session_.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return directory_.TryAssign(directory);
}

void UnsavedBulkSpill::Unhold(uint64 bytes) noexcept {
    ROCKS_ASSERT(bytes <= resident_);
    resident_ -= bytes;
}

Result<void> UnsavedBulkSpill::Open() noexcept {
    if (!session_.IsEmpty()) {
        return Result<void>::Success();
    }

    if (directory_.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto made = platform::MakeDirectoryTree(*files_, directory_.View().Data(),
                                                directory_.View().ByteCount());
        !made) {
        return Result<void>::Failure(FileErrorCode(made));
    }

    String path(*allocator_);
    for (uint32 slot = 0; slot < MaxUnsavedBulkSessions; ++slot) {
        if (auto named = NumberedSpillPath(directory_.View(), slot, ".lock", path); !named) {
            return named;
        }

        const platform::FileStatus locked =
            lock_.Acquire(path.View().Data(), path.View().ByteCount(), 0);
        if (locked.code == platform::FileCode::Busy) {
            continue;
        }

        if (!locked) {
            return Result<void>::Failure(FileErrorCode(locked));
        }

        // 앞 프로그램이 남긴 파일이 있으면 지우고 빈 폴더로 시작한다.
        if (auto named = NumberedSpillPath(directory_.View(), slot, "", path); !named) {
            lock_.Release();
            return named;
        }

        platform::FileStatus ready = DeleteSpillSession(*files_, path);
        if (ready) {
            ready = files_->MakeDirectory(path.View().Data(), path.View().ByteCount());
        }

        if (!ready) {
            lock_.Release();
            return Result<void>::Failure(FileErrorCode(ready));
        }

        session_ = Move(path);
        return Result<void>::Success();
    }

    return Result<void>::Failure(ErrorCode::Busy);
}

Result<void> UnsavedBulkSpill::FilePath(uint64 number, String& out) const noexcept {
    return NumberedSpillPath(session_.View(), number, ".bulk", out);
}

Result<uint64> UnsavedBulkSpill::Write(Span<const uint8> bytes) noexcept {
    if (auto opened = Open(); !opened) {
        return Result<uint64>::Failure(opened.Error());
    }

    const uint64 number = nextNumber_;
    String path(*allocator_);
    if (auto named = FilePath(number, path); !named) {
        return Result<uint64>::Failure(named.Error());
    }

    platform::File file;
    if (auto opened = file.Open(*files_, path.View().Data(), path.View().ByteCount(),
                                platform::FileOpenMode::CreateNew);
        !opened) {
        return Result<uint64>::Failure(FileErrorCode(opened));
    }

    // 전원이 끊겨도 되찾을 파일이 아니므로 Flush하지 않는다.
    platform::FileStatus status = file.WriteAll(bytes.Data(), bytes.Size()).status;
    const platform::FileStatus closed = file.Close();
    status = status ? closed : status;
    // 실패해도 번호를 다시 쓰지 않는다(지우지 못한 파일과 겹치지 않게).
    ++nextNumber_;
    ++fileCount_;
    if (!status) {
        Remove(number);
        return Result<uint64>::Failure(FileErrorCode(status));
    }

    return Result<uint64>::Success(number);
}

Result<void> UnsavedBulkSpill::Read(uint64 number, uint64 expectedBytes,
                                    Array<uint8>& out) noexcept {
    String path(*allocator_);
    if (auto named = FilePath(number, path); !named) {
        return named;
    }

    platform::File file;
    if (auto opened = file.Open(*files_, path.View().Data(), path.View().ByteCount(),
                                platform::FileOpenMode::ReadExisting);
        !opened) {
        return Result<void>::Failure(FileErrorCode(opened));
    }

    uint64 size = 0;
    platform::FileStatus status = file.Size(size);
    ErrorCode error = status ? ErrorCode::None : FileErrorCode(status);
    if (error == ErrorCode::None && size != expectedBytes) {
        error = ErrorCode::CorruptData;
    }

    if (error == ErrorCode::None) {
        out.Clear();
        auto room = out.TryAppendUninitialized(static_cast<usize>(expectedBytes));
        error = room ? ErrorCode::None : room.Error();
        if (room) {
            status = file.ReadExact(room.Value().Data(), room.Value().Size()).status;
            error = status ? ErrorCode::None : FileErrorCode(status);
        }
    }

    const platform::FileStatus closed = file.Close();
    if (error == ErrorCode::None && !closed) {
        error = FileErrorCode(closed);
    }

    return error == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error);
}

void UnsavedBulkSpill::Remove(uint64 number) noexcept {
    ROCKS_ASSERT(fileCount_ > 0);
    --fileCount_;
    String path(*allocator_);
    if (auto named = FilePath(number, path); !named) {
        Log::Warning(LogUnsavedBulk, "Could not delete unsaved bulk file {Number} in '{Path}'",
                     number, session_.View());
        return;
    }

    const platform::FileStatus deleted =
        files_->Delete(path.View().Data(), path.View().ByteCount());
    if (!deleted && deleted.code != platform::FileCode::NotFound) {
        Log::Warning(LogUnsavedBulk, "Could not delete the unsaved bulk file '{Path}': {Error}",
                     path.View(), StringView(ErrorCodeName(FileErrorCode(deleted))));
    }
}

Result<uint32> UnsavedBulkSpill::RemoveLeftovers(Allocator& allocator, platform::FileSystem& files,
                                                 StringView directory) noexcept {
    bool exists = false;
    if (auto found = files.DirectoryExists(directory.Data(), directory.ByteCount(), exists);
        !found) {
        return Result<uint32>::Failure(FileErrorCode(found));
    }

    uint32 removed = 0;
    String session(allocator);
    String lockPath(allocator);
    for (uint32 slot = 0; exists && slot < MaxUnsavedBulkSessions; ++slot) {
        if (auto named = NumberedSpillPath(directory, slot, "", session); !named) {
            return Result<uint32>::Failure(named.Error());
        }

        bool used = false;
        platform::FileStatus status =
            files.DirectoryExists(session.View().Data(), session.View().ByteCount(), used);
        if (status && !used) {
            continue;
        }

        if (auto named = NumberedSpillPath(directory, slot, ".lock", lockPath); !named) {
            return Result<uint32>::Failure(named.Error());
        }

        platform::FileLock lock;
        if (status) {
            status = lock.Acquire(lockPath.View().Data(), lockPath.View().ByteCount(), 0);
            if (status.code == platform::FileCode::Busy) {
                continue;
            }
        }

        if (status) {
            status = DeleteSpillSession(files, session);
        }

        if (!status) {
            Log::Warning(LogUnsavedBulk,
                         "Could not delete the leftover unsaved bulk folder '{Path}': {Error}",
                         session.View(), StringView(ErrorCodeName(FileErrorCode(status))));
            continue;
        }

        ++removed;
    }

    return Result<uint32>::Success(removed);
}

} // namespace rocks

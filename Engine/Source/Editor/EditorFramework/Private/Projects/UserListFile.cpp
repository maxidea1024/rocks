#include "UserListFile.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/AtomicFileWrite.h>
#include <Core/Diagnostics/Log.h>
#include <Core/FileRead.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/File.h>

namespace rocks::editor {

UserListFile::UserListFile(Allocator& allocator, const UserListFileNames& names) noexcept
    : allocator_(allocator), names_(names), directory_(allocator), rejected_(allocator) {
}

Result<UserListState> UserListFile::Read(StringView directory, Array<uint8>& bytes) noexcept {
    if (directory.IsEmpty()) {
        return Result<UserListState>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto assigned = directory_.TryAssign(directory); !assigned) {
        return Result<UserListState>::Failure(assigned.Error());
    }

    bytes.Clear();
    rejected_.Clear();
    hasRejected_ = false;
    unreadable_ = false;
    unreadableReported_ = false;
    read_ = true;
    StringBuilder<> path(allocator_);
    if (auto made = path.TryAppendFormat("{}/{}", directory, names_.file); !made) {
        return Result<UserListState>::Failure(made.Error());
    }

    bool existed = false;
    auto read =
        ReadWholeFile(platform::PhysicalFileSystem(), path.View(), names_.maxBytes, bytes, existed);
    if (!read) {
        if (read.Error() == ErrorCode::OutOfMemory) {
            return Result<UserListState>::Failure(read.Error());
        }

        // 읽지 못한 파일은 덮어쓰지 않는다(배치 파일과 같다 — 사용자의 목록을 잃지 않는다).
        unreadable_ = true;
        Log::Error(LogEditorFramework,
                   "The {Label} '{Path}' could not be read ({Error}); starting with an empty list "
                   "and not saving over that file",
                   names_.label, path.View(), ErrorCodeName(read.Error()));
        return Result<UserListState>::Success(UserListState::Unreadable);
    }

    return Result<UserListState>::Success(existed ? UserListState::Loaded : UserListState::Missing);
}

void UserListFile::Reject(Array<uint8>&& bytes) noexcept {
    rejected_ = Move(bytes);
    hasRejected_ = true;
    Log::Warning(LogEditorFramework,
                 "The {Label} '{Directory}/{File}' was rejected; starting with an empty list. The "
                 "rejected file is kept as {Rejected} on the next save",
                 names_.label, directory_.View(), names_.file, names_.rejected);
}

Result<void> UserListFile::CheckWritable() noexcept {
    if (!read_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!unreadable_) {
        return Result<void>::Success();
    }

    if (!unreadableReported_) {
        unreadableReported_ = true;
        Log::Error(LogEditorFramework,
                   "The {Label} is not saved: its existing file could not be read", names_.label);
    }

    return Result<void>::Failure(ErrorCode::Unsupported);
}

Result<void> UserListFile::Write(StringView json) noexcept {
    if (auto writable = CheckWritable(); !writable) {
        return writable;
    }

    auto& files = platform::PhysicalFileSystem();
    if (hasRejected_) {
        auto kept = WriteFileAtomically(files, allocator_, directory_.View(), names_.rejected,
                                        rejected_.View());
        if (!kept) {
            Log::Error(LogEditorFramework,
                       "The rejected {Label} could not be kept as '{Directory}/{File}' ({Error}); "
                       "the list is not saved",
                       names_.label, directory_.View(), names_.rejected,
                       ErrorCodeName(kept.Error()));
            return Result<void>::Failure(kept.Error());
        }

        Log::Warning(LogEditorFramework, "The rejected {Label} was kept as '{Directory}/{File}'",
                     names_.label, directory_.View(), names_.rejected);
        rejected_.Clear();
        hasRejected_ = false;
    }

    auto saved = WriteFileAtomically(
        files, allocator_, directory_.View(), names_.file,
        Span<const uint8>(reinterpret_cast<const uint8*>(json.Data()), json.ByteCount()));
    if (!saved) {
        Log::Error(LogEditorFramework,
                   "The {Label} '{Directory}/{File}' could not be saved ({Error})", names_.label,
                   directory_.View(), names_.file, ErrorCodeName(saved.Error()));
        return Result<void>::Failure(saved.Error());
    }

    if (saved.Value().notDurable) {
        Log::Warning(LogEditorFramework,
                     "The {Label} '{Directory}/{File}' was saved but the directory sync was not "
                     "confirmed",
                     names_.label, directory_.View(), names_.file);
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
